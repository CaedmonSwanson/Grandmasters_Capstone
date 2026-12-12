/*
 * chessboard.c - the chessboard as the Pi 5 sees it, through the input board.
 *
 * Reads the chessboard's messages (board_link_take_chessboard) and keeps the
 * board: BOARD_STATE replaces all 64 squares, EVT_SQUARE changes one, and the
 * idle STATUS says which RFID boards have a working reader. Sends the commands
 * the game needs: square events on and the whole board after the chessboard
 * comes online or restarts, the whole board again every two seconds, and the LED
 * picture whenever it changes (and once a second, in case the board restarted).
 *
 * The pieces are named in rounds, one at a time. A round asks GET_SQUARE for its
 * squares (three requests waiting at most, so the link is never flooded), looks
 * each UID up in the piece table, then binds the UIDs the table knows with one
 * CALIBRATE: those squares = their pieces, every other square 7 (left alone). When
 * the chessboard comes online or restarts, and for READ TAGS, a round covers every
 * tag on the board and its CALIBRATE first clears every binding; otherwise a round
 * covers the squares that read 7 and whose tag has not been asked since the square
 * last changed. A UID the table does not know is remembered for its square
 * (foreign) until the square changes, so it is asked once, not again and again.
 *
 * The chessboard sends its messages in the order it makes them, so an answer is
 * stale exactly when a change of its square arrives after it: the change cancels
 * the answer and the square is asked again. A change that arrives between the
 * CALIBRATE and its answer may have put another tag under the binding: then every
 * tag is read again. Once the CALIBRATE is answered, the next whole board must
 * show every bound square as its table piece. See chessboard.h.
 */
#include "chessboard.h"
#include "piece_tags.h"
#include "../board_io/board_link.h"

#include <stdio.h>
#include <string.h>

/* The chessboard's commands and messages used here (software/chessboard/docs/packet.md) */
enum {
    CMD_GET_INFO = 0x01, CMD_GET_BOARD = 0x02, CMD_SET_LEDS = 0x03,
    CMD_CALIBRATE = 0x06, CMD_SET_CONFIG = 0x08, CMD_GET_SQUARE = 0x09,
    MSG_STATUS = 0x80, MSG_INFO = 0x81, MSG_BOARD_STATE = 0x82,
    MSG_CALIBRATE = 0x84, MSG_SQUARE_INFO = 0x85, MSG_SQUARE = 0x86, MSG_NACK = 0x8F,
};
#define STATUS_JUST_BOOTED 0x80
#define CONFIG_SQUARE_EVENTS 0x01
#define CALIBRATE_CLEAR 0x02  /* CALIBRATE's flag: forget every binding first */
#define SQUARE_TAG 1          /* RSP_SQUARE's status: a tag is read */
#define BOARD_EVERY 2.0   /* seconds between requests for the whole board */
#define LEDS_EVERY 1.0    /* seconds between repeats of an unchanged LED picture */
#define ASK_AT_ONCE 3     /* GET_SQUARE requests waiting for their answers, at most */
#define ASK_AGAIN 1.0     /* seconds before an unanswered GET_SQUARE is sent again */
#define BIND_WAIT 2.0     /* seconds before an unanswered CALIBRATE counts as lost */
#define RETRIES 3         /* times in a row the board may fail a round before it is left alone */

static struct {
    Chessboard board;
    bool link_up;            /* the input board's last @CBLINK */
    bool have_board;         /* a whole board arrived since the link came up */
    bool want_setup;         /* square events on, then the whole board */
    double next_board;       /* when to ask for the whole board again */
    uint64_t red, green;     /* the LED picture the game wants */
    uint64_t sent_red, sent_green;
    double next_leds;        /* when the picture is sent again even if unchanged */

    /* Naming the pieces (see the top of this file) */
    bool fresh_board;        /* a whole board arrived since the last setup: rounds may begin */
    bool want_all;           /* a round over every tag is due */
    int retries;             /* rounds the board failed (no answer, a wrong binding) in a row */
    bool round, round_all;   /* a round is under way; it covers every tag (CLEAR) */
    uint64_t to_ask;         /* its squares not asked yet */
    uint64_t asked;          /* asked, the answer not in yet... */
    double asked_at[64];     /* ...since then */
    uint64_t answered;       /* answered, and unchanged since */
    uint8_t found[64];       /* the table's piece for each answer's UID (0: none, or no tag) */
    uint8_t uid[64][PIECE_TAG_UID_MAX], uid_length[64];
    uint64_t checked;        /* squares whose tag was asked since the square last changed */
    bool binding;            /* the round's CALIBRATE is sent, its answer not in yet */
    double binding_since;
    uint64_t bound;          /* the squares it binds... */
    uint8_t bound_piece[64]; /* ...to these pieces */
    bool moved;              /* one of them changed before the CALIBRATE was answered */
    uint64_t verify;         /* bound squares the next whole board must show bound */
} C;

static void send_command(uint8_t type, const uint8_t *payload, int len, double now)
{
    char line[160];
    int n = snprintf(line, sizeof line, "CB %02X", type);
    if (len > 0) line[n++] = ' ';
    for (int i = 0; i < len; i++) n += snprintf(line + n, sizeof line - n, "%02X", payload[i]);
    board_link_send(line, now);
}

static uint64_t read_u64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

/* Squares covered by the RFID boards whose bit is set: board chain * 4 + slot
 * covers files 2*slot..2*slot+1 of ranks 2*chain..2*chain+1. */
static uint64_t squares_of_boards(uint16_t boards)
{
    uint64_t squares = 0;
    for (int b = 0; b < 16; b++) {
        if (!(boards >> b & 1)) continue;
        int rank = (b / 4) * 2, file = (b % 4) * 2;
        for (int r = rank; r < rank + 2; r++)
            for (int f = file; f < file + 2; f++) squares |= 1ull << (r * 8 + f);
    }
    return squares;
}

static void set_square(int square, uint8_t piece)
{
    if (C.board.piece[square] == piece) return;
    C.board.piece[square] = piece;
    C.board.changes++;
}

/* ---- naming the pieces ------------------------------------------------------------ */

/* "e4 f5 (04A1B2C3D4E5F6)" for the log */
static size_t add_square(char *out, size_t size, size_t n, int square, const uint8_t *uid, int length)
{
    if (n >= size) return n;
    n += (size_t)snprintf(out + n, size - n, "%s%c%c", n ? " " : "", 'a' + (square & 7), '1' + (square >> 3));
    for (int i = 0; i < length && n < size; i++) n += (size_t)snprintf(out + n, size - n, "%s%02X", i ? "" : " (", uid[i]);
    if (length && n < size) n += (size_t)snprintf(out + n, size - n, ")");
    return n;
}

/* Read every tag again. When the board failed (no answer, a binding it did not
 * make), only a few times in a row: then READ TAGS has to. A piece moved during a
 * binding is no failure, and its binding may be wrong: always read again. */
static void read_all_again(const char *why, bool failed)
{
    if (failed && ++C.retries > RETRIES) {
        printf("Chessboard: %s; the tags are not read again by themselves (READ TAGS does)\n", why);
        return;
    }
    printf("Chessboard: %s; reading every tag again\n", why);
    C.want_all = true;
}

/* The chessboard (re)starts, or comes back: nothing known about its tags holds. */
static void forget_tags(void)
{
    C.fresh_board = C.round = C.binding = false;
    C.to_ask = C.asked = C.answered = C.checked = C.verify = 0;
    C.board.foreign = 0;
    C.board.changes++;
    C.want_all = true;
    C.retries = 0;
}

/* A square changed (an event, or a whole board that differs): what was learned
 * about its tag no longer holds, and an answer already in is stale. A request still
 * waiting is kept: its answer will be made after the change. */
static void square_changed(int square, uint8_t piece)
{
    uint64_t bit = 1ull << square;
    C.checked &= ~bit;
    C.verify &= ~bit;
    if (C.board.foreign & bit) { C.board.foreign &= ~bit; C.board.changes++; }
    if (C.binding && (C.bound & bit)) C.moved = true;
    if (C.round && (C.answered & bit)) { C.answered &= ~bit; C.to_ask |= bit; }
    if (piece == 0) C.to_ask &= ~bit;                         /* no tag left to ask about */
}

static void start_round(bool all)
{
    uint64_t squares = 0;
    for (int s = 0; s < 64; s++) {
        uint8_t p = C.board.piece[s];
        if (all ? p != 0 : (C.board.sensed >> s & 1) && p == CHESSBOARD_UNKNOWN) squares |= 1ull << s;
    }
    if (!all) squares &= ~C.checked;
    if (!all && !squares) return;
    C.round = true;
    C.round_all = all;
    C.to_ask = squares;
    C.asked = C.answered = 0;
    if (all) {
        C.want_all = false;
        C.checked = 0;
        if (C.board.foreign) { C.board.foreign = 0; C.board.changes++; }
    }
}

/* Every square of the round is answered: bind the UIDs the table knows. */
static void finish_round(double now)
{
    uint8_t payload[65];
    payload[0] = C.round_all ? CALIBRATE_CLEAR : 0;
    memset(payload + 1, CHESSBOARD_UNKNOWN, 64);                  /* 7: the square is left alone */
    char named[200] = "", foreign[400] = "";
    size_t n_named = 0, n_foreign = 0;
    int count = 0;
    C.bound = 0;
    for (int s = 0; s < 64; s++) {
        uint64_t bit = 1ull << s;
        if (!(C.answered & bit)) continue;
        if (C.found[s]) {
            payload[1 + s] = C.bound_piece[s] = C.found[s];
            C.bound |= bit;
            count++;
            n_named = add_square(named, sizeof named, n_named, s, NULL, 0);
        } else if (C.uid_length[s]) {
            C.board.foreign |= bit;
            n_foreign = add_square(foreign, sizeof foreign, n_foreign, s, C.uid[s], C.uid_length[s]);
        }
    }
    C.checked |= C.answered;
    C.board.changes++;
    C.round = false;
    if (!C.round_all && !C.answered) return;                    /* every answer was cancelled: nothing learned */
    char which[220] = "";                                        /* a round over some squares names them */
    if (!C.round_all && count) snprintf(which, sizeof which, " (%s)", named);
    printf("Chessboard: identified %d tag%s from the piece table%s; not in the table: %s\n",
           count, count == 1 ? "" : "s", which, foreign[0] ? foreign : "none");
    fflush(stdout);
    if (!C.round_all && !C.bound) return;                       /* nothing to bind */
    send_command(CMD_CALIBRATE, payload, sizeof payload, now);
    C.binding = true;
    C.binding_since = now;
    C.moved = false;
}

static void ask(int square, double now)
{
    uint8_t s = (uint8_t)square;
    send_command(CMD_GET_SQUARE, &s, 1, now);
    C.asked_at[square] = now;
}

/* Once a frame: begin a round when one is due, keep its requests going, finish it. */
static void identify(double now)
{
    if (!C.link_up || !C.fresh_board) return;
    if (C.binding) {
        if (now - C.binding_since < BIND_WAIT) return;
        C.binding = false;
        read_all_again("the binding (CALIBRATE) was not answered", !C.moved);
    }
    if (!C.round) {
        if (C.want_all) start_round(true);
        else start_round(false);
        if (!C.round) return;
    }
    for (int s = 0; s < 64; s++)                                  /* an answer that never came */
        if ((C.asked >> s & 1) && now - C.asked_at[s] >= ASK_AGAIN) ask(s, now);
    while (C.to_ask && __builtin_popcountll(C.asked) < ASK_AT_ONCE) {
        int s = __builtin_ctzll(C.to_ask);
        C.to_ask &= ~(1ull << s);
        C.asked |= 1ull << s;
        ask(s, now);
    }
    if (!C.to_ask && !C.asked) finish_round(now);
}

/* RSP_SQUARE: square, status, piece, uid_len, uid[10], last_error. Taken while the
 * round wants that square; any other answer is one that was cancelled. */
static void square_answer(const uint8_t *p, uint8_t len)
{
    if (len < 14 || p[0] >= 64) return;
    int s = p[0];
    uint64_t bit = 1ull << s;
    if (!C.round || !((C.asked | C.to_ask) & bit)) return;
    C.asked &= ~bit;
    C.to_ask &= ~bit;
    C.answered |= bit;
    int length = p[1] == SQUARE_TAG ? p[3] : 0;
    if (length > PIECE_TAG_UID_MAX) length = PIECE_TAG_UID_MAX;
    C.uid_length[s] = (uint8_t)length;
    memcpy(C.uid[s], p + 4, (size_t)length);
    C.found[s] = length ? piece_tags_find(p + 4, length) : 0;
}

/* RSP_CALIBRATE: bound, duplicates, missing (u64), unexpected (u64), state_seq. */
static void binding_answer(const uint8_t *p, uint8_t len)
{
    if (len < 18 || !C.binding) return;
    C.binding = false;
    C.next_board = 0;                                             /* the pieces now read differently */
    uint64_t missing = read_u64(p + 2) & C.bound;
    if (C.moved || missing) read_all_again("a piece moved while its tag was being bound", false);
    else C.verify = C.bound;
}

/* BOARD_STATE: state_seq, flags, pieces[64]. The first one after a binding shows it. */
static void whole_board(const uint8_t *p, uint8_t len)
{
    if (len < 67) return;
    uint64_t wrong = 0;
    for (int s = 0; s < 64; s++) {
        uint8_t piece = p[3 + s];
        if (C.verify >> s & 1) { if (piece != C.bound_piece[s]) wrong |= 1ull << s; }
        else if (piece != C.board.piece[s]) square_changed(s, piece);
        set_square(s, piece);
    }
    if (C.verify) {
        C.verify = 0;
        if (!wrong) C.retries = 0;
        else {
            char squares[200] = "";
            size_t n = 0;
            for (int s = 0; s < 64; s++) if (wrong >> s & 1) n = add_square(squares, sizeof squares, n, s, NULL, 0);
            char why[260];
            snprintf(why, sizeof why, "after the binding %s did not read the table's piece", squares);
            read_all_again(why, true);
        }
    }
    C.have_board = C.fresh_board = true;
}

/* ---- the messages ----------------------------------------------------------------- */

static void handle_message(uint8_t type, const uint8_t *p, uint8_t len)
{
    switch (type) {
    case MSG_STATUS: {                /* flags, pending, state_seq, occupancy, present, readers_ok */
        if (len < 16) return;
        if (p[0] & STATUS_JUST_BOOTED) C.want_setup = true;
        uint64_t sensed = squares_of_boards((uint16_t)(p[14] | p[15] << 8));
        if (sensed != C.board.sensed) { C.board.sensed = sensed; C.board.changes++; }
        break;
    }
    case MSG_BOARD_STATE:
        whole_board(p, len);
        break;
    case MSG_SQUARE:                  /* square, kind (0 removed, 1 placed, 2 replaced), piece */
        if (len < 3 || p[0] >= 64) return;
        square_changed(p[0], p[1] == 0 ? 0 : p[2]);             /* even with the same piece: another tag */
        set_square(p[0], p[1] == 0 ? 0 : p[2]);
        break;
    case MSG_SQUARE_INFO:
        square_answer(p, len);
        break;
    case MSG_CALIBRATE:
        binding_answer(p, len);
        break;
    case MSG_INFO:
        if (len >= 4) printf("Chessboard: firmware %u.%u.%u, protocol %u\n", p[1], p[2], p[3], p[0]);
        break;
    case MSG_NACK:
        if (len >= 3) printf("Chessboard: refused command %02X (error %u)\n", p[1], p[2]);
        break;
    default:                          /* EVT_MOVE and the rest: the game does its own comparing */
        break;
    }
    fflush(stdout);
}

/* ---- the calls -------------------------------------------------------------------- */

void chessboard_poll(double now)
{
    /* The link: coming up (or a restarted chessboard) means starting over. */
    bool up = board_link_chessboard_up();
    if (up && !C.link_up) C.want_setup = true;
    if (!up) C.have_board = false;
    C.link_up = up;

    uint8_t type, len, payload[72];
    while (board_link_take_chessboard(&type, payload, &len)) handle_message(type, payload, len);

    if (C.link_up && C.want_setup) {
        static const uint8_t config[6] = { CONFIG_SQUARE_EVENTS, 0, 0, 0, 0, 0 };  /* timings unchanged */
        send_command(CMD_GET_INFO, NULL, 0, now);
        send_command(CMD_SET_CONFIG, config, sizeof config, now);
        C.want_setup = false;
        C.next_board = C.next_leds = now;          /* the board and the LEDs now */
        forget_tags();                             /* every tag is read once the board is in */
    }
    if (C.link_up && now >= C.next_board) {
        send_command(CMD_GET_BOARD, NULL, 0, now);
        C.next_board = now + BOARD_EVERY;
    }
    if (C.link_up && (C.red != C.sent_red || C.green != C.sent_green || now >= C.next_leds)) {
        uint8_t leds[16];
        for (int i = 0; i < 8; i++) {
            leds[i] = (uint8_t)(C.red >> (8 * i));
            leds[8 + i] = (uint8_t)(C.green >> (8 * i));
        }
        send_command(CMD_SET_LEDS, leds, sizeof leds, now);
        C.sent_red = C.red;
        C.sent_green = C.green;
        C.next_leds = now + LEDS_EVERY;
    }
    identify(now);

    bool online = C.link_up && C.have_board;
    if (online != C.board.online) { C.board.online = online; C.board.changes++; }
    /* Still reading: a round due or under way, a binding not yet shown, or a square that reads 7 not asked yet */
    bool unknown = false;
    for (int s = 0; s < 64; s++)
        if ((C.board.sensed >> s & 1) && C.board.piece[s] == CHESSBOARD_UNKNOWN && !(C.checked >> s & 1)) unknown = true;
    bool reading = C.link_up && (!C.fresh_board || C.want_all || C.round || C.binding || C.verify || unknown);
    if (reading != C.board.reading) { C.board.reading = reading; C.board.changes++; }
}

const Chessboard *chessboard(void) { return &C.board; }

void chessboard_set_leds(uint64_t red, uint64_t green)
{
    C.red = red;
    C.green = green;
}

void chessboard_read_tags(void)
{
    C.want_all = true;
    C.retries = 0;
}

void chessboard_reset(void) { memset(&C, 0, sizeof C); }

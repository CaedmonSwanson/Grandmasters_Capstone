/*
 * play_game.c - a person plays the bot on the real chessboard (V1). See play_game.h.
 *
 * Each frame play_update() compares what the chessboard reads with the position
 * (play_check_board): unchanged, one legal move made, pieces lifted, a wrong move,
 * or a board that needs restoring. The phase decides what that means and what the
 * LEDs, the lamp beside GO and the digits show. A move counts only when GO is
 * pressed; the bot's move counts once the board shows it; after UNDO the game
 * waits until the board shows the earlier position again.
 *
 * START plays whatever the board shows: the start position as a new game (White
 * first), any other position that can be played with the player to move
 * (play_position.c says which can). Every piece is named by the fixed piece table
 * (chessboard.c, piece_tags.c), never taught from a position, so START stays off
 * while tags are still being read or a tag is not in the table; a position close
 * to the start has its differences named on the CRT (a swapped king and queen is
 * seen before the game begins). Squares without a reader always agree with the
 * position, so a partly built board still plays on the squares it can see. The
 * engine's Zobrist keys must be set up once by the caller before play_init()
 * (main.c does it; the tests too).
 *
 * The talk (play_run.c) adds the visitor's flow, off in --play: GO also starts a
 * game from the exact start position (never from one a few pieces off it, which is
 * a set-up mistake), goes back to set-up after a game or when the pieces stand on
 * their start squares again, and tries a failed search again; the words are a
 * visitor's (game.md 2.5). The talk can stop the player's clock (a take-over of the
 * second CRT) and borrow the input board (the live input board slide), and the view
 * gets the player view's numbers: the evaluation, the bot's search, the captured
 * pieces, check and the result (game.md 2.4, 2.7, 2.8). In the visitor's set-up the
 * input board alone sets the game up: the dial turns the lit setting, the left-hand
 * button lights the next, GO starts. The game can be written as a record and rebuilt
 * from one (play_store.h): a restart of the talk, and BACK TO GAME after NEW GAME.
 */
#include "play_game.h"
#include "play_rules.h"
#include "play_position.h"
#include "play_bots.h"
#include "play_store.h"
#include "chessboard.h"
#include "piece_tags.h"
#include "../board_io/board_link.h"
#include "../board_io/speaker.h"
#include "../../bot_fight/rules.h"
#include "../../piece_tables.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FLASH_HZ 2.5        /* wrong squares flash this often a second */
#define DIGITS_EVERY 0.033  /* the digits change at most 30 times a second */
#define RESEND_EVERY 2.0    /* digits and lamps are sent again this often, unchanged */
#define NEAR_START 6        /* up to this many squares off the start position: name them */
#define DETAIL_FITS 140     /* characters of the detail text sure to fit its three lines (measured) */
#define LAMP_GO 0x02u       /* the lamp beside GO (D900) */
#define LAMP_LEFT 0x01u     /* the lamp beside the left-hand button (D401) */
#define LAMP_DIAL 0x04u     /* the lamp beside the dial (D510) */
#define SETUP_GO_AFTER 1.0  /* the visitor's GO starts a game this long after set-up began, not sooner */
#define GO_PLAYS_POSITIONS 1   /* the visitor's GO also starts a position far from the start (OPEN.md 47) */
#define NPS_AFTER 0.05      /* positions a second are shown once the search has run this long */

enum { HOLD_TAKEOVER = 1, HOLD_INPUT = 2 };   /* why the player's clock waits (bits) */

static uint8_t start_board[64];      /* the standard start position */

static struct {
    PlayPhase phase;
    PlayOptions options;
    chess_state_t start;              /* the position the game began from... */
    bool custom;                      /* ...when it is not the standard start position */
    FightBoard game;                  /* the moves so far and the position */
    int on_board;                     /* how many of them are made on the real board */
    double clock;                     /* the player's seconds left when the clock last stopped */
    double clock_started;             /* when it last started (it runs in PLAY_YOUR_TURN) */
    bool out_of_time;
    bool go;                          /* GO from the keyboard, for the next update */
    unsigned search_id;               /* the bot's current search */
    double search_started;
    char search_error[160];
    chess_move_t bot_move;            /* the bot's move, while it waits to be made... */
    uint8_t before_bot[64];           /* ...and the position before it */
    uint64_t promoted, promoted_before_bot;   /* promoted pieces still standing as their pawn's tag (the game, before_bot) */
    uint64_t promoted_at[FIGHT_MAX_PLIES + 1];   /* ...after each ply made on the board (for UNDO) */
    PlayAnimation undo;               /* after UNDO: the moves going back */
    PlayCheck check;                  /* the board against the position, this frame */
    uint8_t setup_board[64];          /* SETUP: what the board reads (no reader: empty) */
    uint64_t setup_marks;             /* SETUP: squares to point out on the diagram */
    bool setup_standard;              /* SETUP: the start position, every piece named */
    bool setup_playable;              /* SETUP: START plays what the board shows */
    bool setup_near;                  /* SETUP: playable, but only a few squares off the start position */
    char setup_title[48], setup_text[160];   /* SETUP: what the CRT says */
    char visitor_title[48], visitor_text[160];   /* SETUP: what it says to a visitor */
    chess_move_t pending;             /* CHECK_MOVE on the player's turn: their move */
    PlayAnimation shown;              /* the paths on the LEDs (none: count 0)... */
    double shown_since;               /* ...and when they began */
    double intro_started;             /* when NEW GAME began the light show (-1: none) */
    double now;                       /* this update's time (for the calls that have none) */
    char sent_seg[8];
    double seg_sent_at;
    unsigned sent_lamps;
    double lamps_sent_at;
    /* the talk */
    bool visitor;                     /* the visitor's flow: GO also starts, ends and retries */
    double setup_since;               /* when set-up began */
    int hold;                         /* HOLD_* bits: the player's clock waits */
    double resumed_at;                /* when the last hold ended during a game (-1: no mark) */
    bool lent_value_sent;             /* the input board is lent: "V n" has gone out... */
    unsigned lent_lamps;              /* ...and the lamps last sent for the held buttons */
    double lent_sent_at;
    int game_id;                      /* +1 each time a game starts */
    unsigned changes;                 /* +1 whenever the game, its phase or its options change */
    PlayBotReport report;             /* the bot's search, as last reported... */
    unsigned report_id;               /* ...for this search (0: none) */
    int report_root;                  /* ...which began at this length of the game */
    bool report_done;                 /* ...and whose move was played */
    double bot_used, bot_total;       /* seconds the bot took: its last move, all its moves */
    unsigned facts_changes;           /* the facts below were worked out for these values */
    uint32_t facts_board;
    int facts_phase;
    int static_cp;                    /* the position shown: its static evaluation... */
    bool static_known, in_check;      /* ...whether there is one, and check on the side to move */
    uint8_t taken[2][PLAY_TAKEN_MAX]; /* the captured pieces, by the side that took them */
    /* the game on disk, and BACK TO GAME */
    bool restored;                    /* the game came back from its record: PUT_BACK waits for the board */
    PlayRecord kept;                  /* NEW GAME ended this game: BACK TO GAME takes it up again... */
    bool has_kept;                    /* ...until another game starts */
    /* the visitor's set-up with the input board */
    int row;                          /* the setting the dial turns (PLAY_ROW_*) */
    bool dial_primed, dial_lent;      /* the dial's events are being followed; the PCB window has the dial */
    uint32_t dial_seen;               /* the newest board event looked at */
    PlayLocal local;
    PlayView view;
} G = { .options = { PLAY_WHITE, 30, 10, PLAY_BOT_DEFAULT, PLAY_DEPTH_MAX }, .resumed_at = -1, .facts_phase = -1, .row = PLAY_ROW_BOT };

const int play_clock_steps[PLAY_CLOCK_STEPS] = { 5, 10, 15, 30, 60, 0 };
const int play_think_steps[PLAY_THINK_STEPS] = { 1, 3, 5, 10, 20, 30, 60, 99 };

/* ---- the game -------------------------------------------------------------------- */

static bool players_ply(int ply) { return ((G.start.turn + ply) & 1) == G.options.color; }

/* A promotion leaves the pawn's tag on the board (there is one queen tag a side): the
 * game remembers where such pieces stand, and compares the board with them as pawns. */
static uint64_t promoted_after(uint64_t promoted, chess_move_t m, const uint8_t read[64])
{
    bool moved = promoted >> m.from & 1, pawn_left = m.type >= 1 && m.type <= 4 && (read[m.to] & 7) == PAWN;
    promoted &= ~(1ull << m.from | 1ull << m.to);
    return moved || pawn_left ? promoted | 1ull << m.to : promoted;
}
static const uint8_t *as_on_board(const uint8_t position[64], uint64_t promoted, uint8_t out[64])
{
    memcpy(out, position, 64);
    for (int s = 0; s < 64; s++) if (promoted >> s & 1) out[s] = (uint8_t)((position[s] & 8) | PAWN);
    return out;
}

static bool in_game(void)
{
    return G.phase == PLAY_YOUR_TURN || G.phase == PLAY_BOT_THINKING || G.phase == PLAY_BOT_MOVE || G.phase == PLAY_PUT_BACK;
}

/* A game record at the position the game began from. */
static void game_from_start(FightBoard *game)
{
    fight_board_init(game);
    game->state = G.start;
}

/* The player's clock runs on their turn, and never while the talk holds it. */
static double clock_left(double now)
{
    double left = G.clock;
    if (G.phase == PLAY_YOUR_TURN && !G.hold) left -= now - G.clock_started;
    return left > 0 ? left : 0;
}

static void start_clock(double now) { G.clock_started = now; }
static void stop_clock(double now) { G.clock = clock_left(now); }

static void start_bot(double now)
{
    G.phase = PLAY_BOT_THINKING;
    G.search_id++;
    G.search_started = now;
    G.search_error[0] = 0;
}

/* The speaker's tune for a game decided on the board (the clock's end is SPEAKER_TIME_UP). */
static void game_over_sound(void)
{
    int result = G.game.state.game_result;     /* 1 White won, 2 Black won, 3 draw */
    bool won = (result == 1 && G.options.color == PLAY_WHITE) || (result == 2 && G.options.color == PLAY_BLACK);
    speaker_play(result == 3 ? SPEAKER_DRAW : won ? SPEAKER_WIN : SPEAKER_LOSS);
}

/* After any move: the game may be over. Otherwise the side to move continues. */
static void continue_game(double now)
{
    if (G.game.state.game_result) { G.phase = PLAY_OVER; game_over_sound(); }
    else if (G.game.state.turn == G.options.color) { G.phase = PLAY_YOUR_TURN; start_clock(now); }
    else start_bot(now);
}

/* "Ng1-f3", "e2-e4", "O-O": the move as the screen names it. */
static void move_name(const uint8_t before[64], chess_move_t m, char *out, size_t size)
{
    if (m.type == 16 || m.type == 17) { snprintf(out, size, m.type == 16 ? "O-O" : "O-O-O"); return; }
    int type = before[m.from] & 7;
    char piece[2] = { type == PAWN ? 0 : " PNBRQK"[type], 0 };
    snprintf(out, size, "%s%c%c-%c%c%s", piece, 'a' + (m.from & 7), '1' + (m.from >> 3),
             'a' + (m.to & 7), '1' + (m.to >> 3), m.type >= 1 && m.type <= 4 ? "=Q" : "");
    if (m.type >= 1 && m.type <= 3) out[strlen(out) - 1] = "NBR"[m.type - 1];
}

/* Squares as text: "b1 b4". */
static void square_list(uint64_t squares, char *out, size_t size)
{
    size_t n = 0;
    out[0] = 0;
    for (int s = 0; s < 64 && n + 4 < size; s++)
        if (squares >> s & 1) n += (size_t)snprintf(out + n, size - n, "%s%c%c", n ? " " : "", 'a' + (s & 7), '1' + (s >> 3));
}

/* A wrong move in words: the piece that left a square and where it appeared, when
 * that can be told; otherwise the squares that are wrong. */
static void describe_wrong(const uint8_t read[64], const uint8_t position[64], uint64_t wrong, char *out, size_t size)
{
    int from = -1, to = -1;
    for (int s = 0; s < 64; s++) if ((wrong >> s & 1) && read[s] == EMPTY && position[s] != EMPTY) from = s;
    for (int s = 0; s < 64 && from >= 0; s++)
        if ((wrong >> s & 1) && read[s] != EMPTY && play_agrees(read[s], position[from])) to = s;
    if (from >= 0 && to >= 0) {
        chess_move_t m = { (uint8_t)from, (uint8_t)to, 0 };
        char name[16];
        move_name(position, m, name, sizeof name);
        snprintf(out, size, "%s is not a legal move. Put the piece back.", name);
    } else {
        char squares[100];
        square_list(wrong, squares, sizeof squares);
        snprintf(out, size, "Check the squares %s.", squares);
    }
}

static void your_turn(double now, bool go)
{
    const Chessboard *board = chessboard();
    if (G.options.clock_minutes && clock_left(now) <= 0) {
        stop_clock(now);
        G.out_of_time = true;
        G.phase = PLAY_OVER;
        G.changes++;
        speaker_play(SPEAKER_TIME_UP);
        return;
    }
    chess_move_list_t legal;
    generate_legal_moves(&G.game.state, &legal);
    uint8_t shown[64];
    G.check = play_check_board(board->piece, board->sensed, as_on_board(G.game.state.board, G.promoted, shown), legal.moves, legal.count);
    if (G.check.verdict == CHECK_MOVE) G.pending = legal.moves[G.check.move];
    if (go && G.check.verdict == CHECK_MOVE) {
        stop_clock(now);
        char uci[6];
        fight_move_text(G.pending, uci);
        printf("Play: you play %s\n", uci);
        fflush(stdout);
        G.promoted = promoted_after(G.promoted, G.pending, board->piece);
        fight_board_play(&G.game, G.pending);
        G.on_board = G.game.count;
        G.promoted_at[G.on_board] = G.promoted;
        G.changes++;
        continue_game(now);
    }
}

static void bot_move(double now)
{
    const Chessboard *board = chessboard();
    uint8_t shown[64];
    chess_move_t m = G.bot_move;
    if (m.type >= 1 && m.type <= 3) m.type = 4;     /* an under-promotion made with its pawn reads as the queen's */
    as_on_board(G.before_bot, G.promoted_before_bot, shown);
    if (play_board_shows(board->piece, board->sensed, shown, G.bot_move) || play_board_shows(board->piece, board->sensed, shown, m)) {
        G.on_board = G.game.count;
        G.promoted = G.promoted_at[G.on_board] = promoted_after(G.promoted_before_bot, G.bot_move, board->piece);
        G.changes++;
        continue_game(now);
        return;
    }
    G.check = play_check_board(board->piece, board->sensed, shown, &m, 1);
}

static void put_back(double now)
{
    const Chessboard *board = chessboard();
    uint8_t shown[64];
    G.check = play_check_board(board->piece, board->sensed, as_on_board(G.game.state.board, G.promoted, shown), NULL, 0);
    if (G.check.verdict != CHECK_SAME) return;
    if (G.restored) {                 /* a game back from its record: only a board that answers can agree */
        if (!board->online) return;
        G.restored = false;
        G.changes++;
        continue_game(now);           /* the player's clock starts, or the bot is asked again */
        return;
    }
    G.phase = PLAY_YOUR_TURN;
    start_clock(now);
    G.changes++;
}

/* ---- SETUP: what the board shows ------------------------------------------------- */

/* What the CRT says in set-up: the presenter's words, and (the talk) a visitor's. */
static void setup_words(const char *title, const char *text)
{
    snprintf(G.setup_title, sizeof G.setup_title, "%s", title);
    snprintf(G.setup_text, sizeof G.setup_text, "%s", text);
    snprintf(G.visitor_title, sizeof G.visitor_title, "%s", title);
    snprintf(G.visitor_text, sizeof G.visitor_text, "%s", text);
}
static void visitor_words(const char *title, const char *text)
{
    snprintf(G.visitor_title, sizeof G.visitor_title, "%s", title);
    snprintf(G.visitor_text, sizeof G.visitor_text, "%s", text);
}

/* A square off the start position in words, after the text so far (n characters):
 * "e1 holds the queen (start: king)"; the next ones without "holds". Colours are
 * named where they differ from the start, or the square starts empty. */
static size_t add_difference(char *out, size_t size, size_t n, int s, uint8_t now, bool first)
{
    static const char *const names[] = { "empty", "pawn", "knight", "bishop", "rook", "queen", "king" };
    uint8_t was = start_board[s];
    bool colour = was == EMPTY || (now != EMPTY && (now & 8) != (was & 8));
    char what[40], before[24];
    if (now == EMPTY) snprintf(what, sizeof what, "%s", first ? "is empty" : "empty");
    else snprintf(what, sizeof what, "%s%s %s%s", first ? "holds " : "", (now & 7) >= QUEEN ? "the" : "a",
                  colour ? (now & 8 ? "black " : "white ") : "", names[now & 7]);
    snprintf(before, sizeof before, "%s%s", colour && was != EMPTY ? (was & 8 ? "black " : "white ") : "", names[was & 7]);
    if (n >= size) return n;
    return n + (size_t)snprintf(out + n, size - n, "%s %c%c %s (start: %s)", first ? "" : ",",
                                'a' + (s & 7), '1' + (s >> 3), what, before);
}

/* A board a few squares off the start position: "Not the start position: e1 holds the
 * queen (start: king), d1 the king (start: queen). <then>", or, too long for the
 * screen, just the squares. */
static void near_start_words(const char *then, char *out, size_t size)
{
    char squares[100];
    size_t n = (size_t)snprintf(out, size, "Not the start position:");
    for (int s = 0, first = 1; s < 64; s++)
        if (G.check.wrong >> s & 1) { n = add_difference(out, size, n, s, G.setup_board[s], first); first = 0; }
    if (n < size) n += (size_t)snprintf(out + n, size - n, ". %s", then);
    if (n > DETAIL_FITS) {
        square_list(G.check.wrong, squares, sizeof squares);
        snprintf(out, size, "Not the start position: %s differ (marked). %s", squares, then);
    }
}

/* SETUP: what the CRT says about the board, and whether START can play it. Every
 * piece must be named first, by the piece table: while tags are being read, or a
 * tag is not in the table, START stays off. The start position is a new game; any
 * other position that can be played starts with the player to move, and one close
 * to the start has its differences named, so a mix-up is seen before the game.
 * A visitor's GO is stricter: a board a few squares off the start is a set-up
 * mistake (a swapped king and queen), so GO waits for the pieces to be put right. */
static void setup(void)
{
    const Chessboard *board = chessboard();
    G.check = play_check_board(board->piece, board->sensed, start_board, NULL, 0);
    uint64_t unknown = 0;
    for (int s = 0; s < 64; s++) {
        G.setup_board[s] = board->sensed >> s & 1 ? board->piece[s] : EMPTY;
        if (G.setup_board[s] == CHESSBOARD_UNKNOWN) unknown |= 1ull << s;
    }
    uint64_t foreign = unknown & board->foreign;
    int off = __builtin_popcountll(G.check.wrong);                   /* squares off the start position */
    char squares[100], text[512];
    const char *colour = G.options.color == PLAY_WHITE ? "White" : "Black";
    square_list(foreign ? foreign : unknown, squares, sizeof squares);
    G.setup_standard = G.setup_playable = G.setup_near = false;
    G.setup_marks = 0;
    const char *why = NULL;
    if (!piece_tags_count())
        setup_words("NO PIECE TABLE", "The piece table (visual_lab/play/piece_tags.tsv) could not be read, so no piece "
                    "can be named. The log says why.");
    else if (!board->online) {      /* (its lines come through the input board: online means both answer) */
        setup_words("NEW GAME", board_link_state()->status == LAB_BOARD_LIVE ? "The chessboard does not answer."
                                                                           : "The input board is not connected.");
        visitor_words("BOARD OFFLINE", G.setup_text);
    } else if (board->reading) {
        setup_words("NEW GAME", "Reading the pieces' tags ...");
        visitor_words("READING THE PIECES", "The board is reading every piece's tag. One moment.");
    } else if (foreign) {
        int count = __builtin_popcountll(foreign);
        snprintf(text, sizeof text, "%s: %s not in the piece table. Take %s off the board.", squares,
                 count == 1 ? "a tag that is" : "tags that are", count == 1 ? "that piece" : "those pieces");
        if (strlen(text) > DETAIL_FITS)
            snprintf(text, sizeof text, "%d tags are not in the piece table (marked). Take those pieces off the board.", count);
        setup_words("SET UP THE BOARD", text);
        visitor_words("SET UP THE PIECES", text);
        G.setup_marks = foreign;
    } else if (unknown) {                                            /* the board did not bind them */
        snprintf(text, sizeof text, "The tags on %s are not named yet. Press READ TAGS to read them again.", squares);
        if (strlen(text) > DETAIL_FITS)
            snprintf(text, sizeof text, "%d tags are not named yet (marked). Press READ TAGS to read them again.",
                     __builtin_popcountll(unknown));
        setup_words("SET UP THE BOARD", text);
        snprintf(text, sizeof text, "The tags on %s are not named yet. Lift those pieces and put them down again.", squares);
        if (strlen(text) > DETAIL_FITS)
            snprintf(text, sizeof text, "%d tags are not named yet (marked). Lift those pieces and put them down again.",
                     __builtin_popcountll(unknown));
        visitor_words("SET UP THE PIECES", text);
        G.setup_marks = unknown;
    } else if (G.check.verdict == CHECK_SAME) {
        G.setup_standard = G.setup_playable = true;
        setup_words("READY", "Choose the options, then press START.");
        snprintf(text, sizeof text, "The pieces are set. Press GO (the right-hand button) to start. You play %s.", colour);
        visitor_words("PRESS GO", text);
    } else if ((why = play_position_problem(G.setup_board, G.options.color))) {
        snprintf(text, sizeof text, "%s Set up the start position, or a position to play from.", why);
        setup_words("SET UP THE BOARD", text);
        visitor_words("SET UP THE PIECES", text);
        G.setup_marks = off <= NEAR_START ? G.check.wrong : 0;
    } else if (off <= NEAR_START) {
        /* near the start position: what is where, or (too long for the screen) just the squares */
        near_start_words("START plays it as it stands.", text, sizeof text);
        setup_words("YOUR POSITION", text);
        near_start_words("Set up the start position, then press GO.", text, sizeof text);
        visitor_words("SET UP THE PIECES", text);
        G.setup_playable = G.setup_near = true;
        G.setup_marks = G.check.wrong;
    } else {
        snprintf(text, sizeof text, "START plays the position on the board, with you (%s) to move. "
                 "For a new game, set up the start position.", colour);
        setup_words("YOUR POSITION", text);
        if (GO_PLAYS_POSITIONS) {
            snprintf(text, sizeof text, "GO starts from this position with you (%s) to move. "
                     "For a new game, set up the start position.", colour);
            visitor_words("PRESS GO", text);
        } else visitor_words("SET UP THE PIECES", "GO starts a game from the start position only. Set up the start position.");
        G.setup_playable = true;
    }
}

/* ---- what the hardware shows ---------------------------------------------------- */

static void leds(double now, uint64_t *red, uint64_t *green)
{
    bool flash_on = fmod(now * FLASH_HZ, 1.0) < 0.5;
    PlayAnimation a = { 0 };
    const PlayAnimation *paths = NULL;                    /* the move to draw, if any */
    *red = *green = 0;
    if (G.phase == PLAY_SETUP && G.intro_started >= 0 && now - G.intro_started < PLAY_INTRO_SECONDS)
        play_intro_leds(now - G.intro_started, red, green);   /* NEW GAME: the light show first */
    else switch (G.phase) {
    case PLAY_YOUR_TURN:
        if (G.check.verdict == CHECK_MOVE) {
            play_add_move(&a, G.game.state.board, G.pending, false, false);
            paths = &a;
        } else if (G.check.verdict == CHECK_LIFTED) *red = G.check.lifted;
        else if (G.check.verdict != CHECK_SAME) *red = flash_on ? G.check.wrong : 0;
        break;
    case PLAY_BOT_MOVE:
        if (G.check.verdict == CHECK_WRONG || G.check.verdict == CHECK_RESTORE) *red = flash_on ? G.check.wrong : 0;
        else {
            play_add_move(&a, G.before_bot, G.bot_move, true, false);
            if (G.bot_move.type == 32 && a.count < 4) {   /* en passant: the pawn it takes lights too */
                a.path[a.count].square[0] = (uint8_t)((G.bot_move.from & 56) | (G.bot_move.to & 7));
                a.path[a.count].length = 1;
                a.path[a.count++].red = true;
            }
            paths = &a;
        }
        break;
    case PLAY_PUT_BACK:
        if (G.restored) *red = flash_on ? G.check.wrong : 0;   /* a restored game: the squares to set */
        else paths = &G.undo;
        break;
    default:
        break;
    }
    /* A move's paths start from their first square whenever they were not drawn the
     * frame before (a new move, or the same one again after something else). */
    if (!paths) { memset(&G.shown, 0, sizeof G.shown); return; }
    if (memcmp(paths, &G.shown, sizeof *paths)) { G.shown = *paths; G.shown_since = now; }
    play_animation_leds(&G.shown, now - G.shown_since, red, green);
}

/* Minutes.seconds of the player's clock, or the bot's seconds.hundredths. Both round
 * up, as clocks do: a fresh 30-minute clock shows 30.00 until a second has passed. In
 * the visitor's set-up by the board: the value the dial turns. */
static bool setup_by_board(void);
static void digits(double now, char out[8])
{
    out[0] = 0;
    if (setup_by_board()) {                               /* set-up: the value the dial turns */
        if (G.row == PLAY_ROW_BOT) snprintf(out, 8, "%4d", G.options.bot + 1);   /* its place in the list */
        else if (G.row == PLAY_ROW_CLOCK && G.options.clock_minutes) snprintf(out, 8, "%4d", G.options.clock_minutes);
        else if (G.row == PLAY_ROW_CLOCK) snprintf(out, 8, "  --");                  /* no clock */
        else if (G.row == PLAY_ROW_THINK && play_bot(G.options.bot)->fixed) snprintf(out, 8, "  --");   /* no time limit */
        else if (G.row == PLAY_ROW_THINK) snprintf(out, 8, "%4d", G.options.bot_seconds);
        else if (G.row == PLAY_ROW_DEPTH) snprintf(out, 8, "%4d", G.options.depth);
    } else if (G.phase == PLAY_BOT_THINKING && play_bot(G.options.bot)->fixed) {
        /* no time limit: the seconds it has thought, counting up (whole seconds from 100 s on) */
        double up = G.view.bot_elapsed;
        if (up < 99.995) snprintf(out, 8, "%2d.%02d", (int)up, (int)((up - (int)up) * 100));
        else snprintf(out, 8, "%4d", up < 9999 ? (int)up : 9999);
    } else if (G.phase == PLAY_BOT_THINKING) {
        int hundredths = (int)ceil(G.view.bot_left * 100 - 1e-6);
        hundredths = hundredths < 0 ? 0 : hundredths > 9999 ? 9999 : hundredths;   /* at most 99.99 s */
        snprintf(out, 8, "%2d.%02d", hundredths / 100, hundredths % 100);
    } else if (G.options.clock_minutes && (G.phase == PLAY_YOUR_TURN || G.phase == PLAY_BOT_MOVE || G.phase == PLAY_PUT_BACK)) {
        int seconds = (int)ceil(clock_left(now) - 1e-6);
        seconds = seconds < 0 ? 0 : seconds > 5999 ? 5999 : seconds;               /* at most 99:59 */
        snprintf(out, 8, "%2d.%02d", seconds / 60, seconds % 60);
    }
}

static void send_outputs(double now)
{
    char line[32];
    if ((strcmp(G.view.seg, G.sent_seg) && now - G.seg_sent_at >= DIGITS_EVERY) || now - G.seg_sent_at >= RESEND_EVERY) {
        snprintf(line, sizeof line, "SEG %s", G.view.seg);
        if (board_link_send(line, now)) snprintf(G.sent_seg, sizeof G.sent_seg, "%s", G.view.seg);
        G.seg_sent_at = now;
    }
    if (G.view.lamps != G.sent_lamps || now - G.lamps_sent_at >= RESEND_EVERY) {
        snprintf(line, sizeof line, "LAMP %X", G.view.lamps);
        if (board_link_send(line, now)) G.sent_lamps = G.view.lamps;
        G.lamps_sent_at = now;
    }
}

/* While the live input board slide has the input board: the digits are the dial's
 * again ("V n", once: the board then counts by itself) and each lamp lights while its
 * button is held (D401 for SW400, D900 for SW900, D510 for the dial's push), as the
 * board did before the game took the lamps (game.md 2.8). */
static void lend_outputs(double now)
{
    const LabBoardIO *io = board_link_state();
    char line[16];
    if (!G.lent_value_sent && io->value >= 0) G.lent_value_sent = board_link_send_value(io->value, now);
    unsigned lamps = (io->buttons >> LAB_BOARD_BTN_S400 & 1u) | (io->buttons >> LAB_BOARD_BTN_S900 & 1u) << 1 |
                     (io->buttons >> LAB_BOARD_BTN_DIAL & 1u) << 2;
    if (lamps != G.lent_lamps || now - G.lent_sent_at >= RESEND_EVERY) {
        snprintf(line, sizeof line, "LAMP %X", lamps);
        if (board_link_send(line, now)) G.lent_lamps = lamps;
        G.lent_sent_at = now;
    }
}

/* ---- the visitor's set-up with the input board ----------------------------------- */

/* The dial and the left-hand button set the game up: in the visitor's set-up, while the
 * input board answers and is neither the live input board slide's nor the PCB window's. */
static bool setup_by_board(void)
{
    return G.visitor && G.phase == PLAY_SETUP && !(G.hold & HOLD_INPUT) && !G.dial_lent &&
           board_link_state()->status == LAB_BOARD_LIVE;
}

/* The dial's detents since the last call, + clockwise (the number on the board goes up). The
 * first call only notes where the board's events stand, so nothing older is replayed. */
static int dial_steps(void)
{
    const LabBoardIO *io = board_link_state();
    uint32_t count = io->count < LAB_BOARD_EVENTS ? io->count : LAB_BOARD_EVENTS;
    uint32_t newest = count ? io->events[count - 1].seq : 0;
    if (!G.dial_primed) { G.dial_primed = true; G.dial_seen = newest; return 0; }
    if (newest < G.dial_seen) G.dial_seen = 0;           /* the link started again: every event is new */
    int steps = 0;
    for (uint32_t i = 0; i < count; i++) {
        const LabBoardEvent *e = &io->events[i];
        if (e->seq <= G.dial_seen || e->kind != LAB_BEV_DETENT) continue;
        steps += e->a == 1 ? 1 : e->a == 2 ? -1 : 0;
    }
    if (newest > G.dial_seen) G.dial_seen = newest;
    return steps;
}

/* Where a value stands in a list of choices (not in it: `otherwise`). */
static int choice_index(const int *list, int count, int value, int otherwise)
{
    for (int i = 0; i < count; i++) if (list[i] == value) return i;
    return otherwise;
}
static int clamp_index(int i, int count) { return i < 0 ? 0 : i >= count ? count - 1 : i; }

PlayOptions play_turn_setting(PlayOptions o, int row, int steps)
{
    switch (row) {
    case PLAY_ROW_BOT:
        o.bot = ((o.bot + steps) % PLAY_BOT_COUNT + PLAY_BOT_COUNT) % PLAY_BOT_COUNT;
        o.depth = 0;                  /* another bot: its own default depth (play_set_options) */
        break;
    case PLAY_ROW_COLOR:
        if (steps % 2) o.color = o.color == PLAY_BLACK ? PLAY_WHITE : PLAY_BLACK;
        break;
    case PLAY_ROW_CLOCK:
        o.clock_minutes = play_clock_steps[clamp_index(choice_index(play_clock_steps, PLAY_CLOCK_STEPS, o.clock_minutes, 3) + steps,
                                                       PLAY_CLOCK_STEPS)];
        break;
    case PLAY_ROW_THINK:
        /* a fixed-depth bot has no time limit: its time is greyed out and nothing turns it (lane bots-depth) */
        if (play_bot(o.bot)->fixed) break;
        o.bot_seconds = play_think_steps[clamp_index(choice_index(play_think_steps, PLAY_THINK_STEPS, o.bot_seconds, 3) + steps,
                                                     PLAY_THINK_STEPS)];
        break;
    case PLAY_ROW_DEPTH: {            /* 1 to PLAY_DEPTH_MAX for every bot: the time caps nothing */
        int d = (o.depth > 0 ? o.depth : play_bot_depth_default(o.bot)) + steps;
        o.depth = d < 1 ? 1 : d > PLAY_DEPTH_MAX ? PLAY_DEPTH_MAX : d;
        break;
    }
    default:
        break;
    }
    return o;
}

/* One line of the log for each change made with the board (the tests and the pair run read it). */
static void log_setting(void)
{
    static const char *const names[] = { "", "bot", "colour", "clock", "bot time", "depth" };
    char value[64];
    if (G.row == PLAY_ROW_BOT) snprintf(value, sizeof value, "%s", play_bot(G.options.bot)->function);
    else if (G.row == PLAY_ROW_COLOR) snprintf(value, sizeof value, "%s", G.options.color == PLAY_BLACK ? "black" : "white");
    else if (G.row == PLAY_ROW_CLOCK) snprintf(value, sizeof value, "%d min", G.options.clock_minutes);
    else if (G.row == PLAY_ROW_DEPTH) snprintf(value, sizeof value, "%d", G.options.depth);
    else if (play_bot(G.options.bot)->fixed) snprintf(value, sizeof value, "none: no time limit for this bot");
    else snprintf(value, sizeof value, "%d s", G.options.bot_seconds);
    printf("Play: set-up: %s %s (EST. %d%s)\n", names[G.row], value,
           play_bot_elo(G.options.bot, G.options.depth, G.options.bot_seconds),
           play_bot_elo_floor(G.options.bot, G.options.depth, G.options.bot_seconds) ? "+" : "");
    fflush(stdout);
}

/* The settings in the order the dial's push walks them (the left-hand button walks back): as the
 * second CRT lists them, top to bottom (the bot's plate, then its depth, colour, clock and time). */
static const int row_order[PLAY_ROWS] = { PLAY_ROW_BOT, PLAY_ROW_DEPTH, PLAY_ROW_COLOR, PLAY_ROW_CLOCK, PLAY_ROW_THINK };

/* The dial's push marks the next setting and the left-hand button the one before (rows: + next,
 * - back), the dial turns it (steps). Outside the set-up all are taken and dropped, so nothing
 * piles up to act later. */
static void setup_input(int rows, int steps)
{
    if (!setup_by_board() || (!rows && !steps)) return;
    if (rows) {
        int at = 0, way = rows > 0 ? 1 : -1;
        for (int i = 0; i < PLAY_ROWS; i++) if (row_order[i] == G.row) at = i;
        at = ((at + rows) % PLAY_ROWS + PLAY_ROWS) % PLAY_ROWS;
        /* a fixed-depth bot has no time limit: its greyed time is passed over, both ways */
        if (row_order[at] == PLAY_ROW_THINK && play_bot(G.options.bot)->fixed) at = ((at + way) % PLAY_ROWS + PLAY_ROWS) % PLAY_ROWS;
        G.row = row_order[at];
        log_setting();
    }
    if (steps) {
        play_set_options(play_turn_setting(G.options, G.row, steps));
        log_setting();
    }
}

void play_lend_dial(bool lent) { G.dial_lent = lent; }

void play_setup_left(void) { setup_input(-1, 0); }
void play_setup_push(void) { setup_input(1, 0); }
void play_setup_turn(int steps) { setup_input(0, steps); }

/* ---- the view --------------------------------------------------------------------- */

static bool can_start(void) { return G.phase == PLAY_SETUP && chessboard()->online && G.setup_playable; }

/* What the visitor's GO would start (after its second in set-up): the start position, or a
 * position far from it; never one a few squares off it (a set-up mistake). */
static bool go_can_start(void) { return can_start() && (G.setup_standard || (GO_PLAYS_POSITIONS && !G.setup_near)); }

/* The whole board reads the start position (every square has a reader). */
static bool shows_start(void)
{
    const Chessboard *board = chessboard();
    if (!board->online || board->sensed != ~0ull) return false;
    return play_check_board(board->piece, board->sensed, start_board, NULL, 0).verdict == CHECK_SAME;
}

/* What a press of GO does now (PLAY_GO_*). Without the visitor's flow: only the move. */
static int go_does(double now)
{
    if (G.hold & HOLD_INPUT) return PLAY_GO_NOTHING;          /* the input board is the slide's */
    if (G.phase == PLAY_YOUR_TURN && G.check.verdict == CHECK_MOVE) return PLAY_GO_MOVE;
    if (!G.visitor) return PLAY_GO_NOTHING;
    switch (G.phase) {
    case PLAY_SETUP: return go_can_start() && now - G.setup_since >= SETUP_GO_AFTER ? PLAY_GO_START : PLAY_GO_NOTHING;
    case PLAY_OVER: return PLAY_GO_SETUP;
    case PLAY_IDLE: return PLAY_GO_NOTHING;
    default: break;
    }
    if (G.phase == PLAY_BOT_THINKING && G.search_error[0]) return PLAY_GO_RETRY;
    /* During a game: the pieces set up for a new one. Not when the start position is the
     * game's own position, or the one the bot's first move is to be made from. */
    bool own = !memcmp(G.game.state.board, start_board, 64) || (G.phase == PLAY_BOT_MOVE && !memcmp(G.before_bot, start_board, 64));
    return !own && shows_start() ? PLAY_GO_SETUP : PLAY_GO_NOTHING;
}

static void words(const char *title, bool alert, const char *detail)
{
    snprintf(G.view.title, sizeof G.view.title, "%s", title);
    snprintf(G.view.detail, sizeof G.view.detail, "%s", detail);
    G.view.alert = alert;
}

static void describe(double now)
{
    const Chessboard *board = chessboard();
    char text[160], name[16];
    switch (G.phase) {
    case PLAY_IDLE:
        words("CHESSBOT", false, "Press NEW GAME to play the bot.");
        break;
    case PLAY_SETUP:
        words(G.setup_title, false, G.setup_text);
        break;
    case PLAY_YOUR_TURN:
        if (G.check.verdict == CHECK_MOVE) {
            move_name(G.game.state.board, G.pending, name, sizeof name);
            snprintf(text, sizeof text, "Press GO to play %s, or move again.", name);
            words("PRESS GO", false, text);
        } else if (G.check.verdict == CHECK_LIFTED) words("YOUR MOVE", false, "Put the piece down on its new square.");
        else if (G.check.verdict == CHECK_WRONG) {
            describe_wrong(board->piece, G.game.state.board, G.check.wrong, text, sizeof text);
            words("ILLEGAL MOVE", true, text);
        } else if (G.check.verdict == CHECK_RESTORE) words("RESTORE THE BOARD", true, "Several pieces are out of place. Set them as shown.");
        else words("YOUR MOVE", false, "Lift a piece and put it down, then press GO.");
        break;
    case PLAY_BOT_THINKING:
        if (G.search_error[0]) words("THE BOT IS STUCK", true, G.search_error);
        else if (play_bot(G.options.bot)->fixed) {
            snprintf(text, sizeof text, "The bot searches to depth %d. It has no time limit.", play_bot_depth());
            words("BOT THINKING", false, text);
        } else words("BOT THINKING", false, "The bot is choosing its move.");
        break;
    case PLAY_BOT_MOVE:
        move_name(G.before_bot, G.bot_move, name, sizeof name);
        if (G.check.verdict == CHECK_RESTORE) words("RESTORE THE BOARD", true, "Several pieces are out of place. Set them as shown.");
        else if (G.check.verdict == CHECK_WRONG) {
            snprintf(text, sizeof text, "That is not the bot's move. Play %s for it (the red squares).", name);
            words("WRONG MOVE", true, text);
        } else {
            snprintf(text, sizeof text, "The bot plays %s. Make the move for it (the red squares).", name);
            words("BOT MOVES", false, text);
        }
        break;
    case PLAY_PUT_BACK:
        if (G.restored) words("GAME RESTORED", false, board->online ? "Set the pieces as shown to go on, or press NEW GAME."
                                                                    : "The game is back. Waiting for the chessboard.");
        else words("UNDO", false, "Put the pieces back as shown. Your clock waits.");
        break;
    case PLAY_OVER: {
        int result = G.game.state.game_result;     /* 1 White won, 2 Black won, 3 draw */
        bool won = (result == 1 && G.options.color == PLAY_WHITE) || (result == 2 && G.options.color == PLAY_BLACK);
        if (G.out_of_time) words("TIME IS UP", false, "The bot wins on time. Press NEW GAME to play again.");
        else {
            snprintf(text, sizeof text, "%s. Press NEW GAME to play again.", fight_result_reason(&G.game.state));
            words(result == 3 ? "DRAW" : won ? "YOU WIN" : "THE BOT WINS", false, text);
        }
        break;
    }
    }
    (void)now;
}

/* The same in a visitor's words (second.md 2.4 as game.md 2.5 amends it): no buttons
 * but GO, which is named where a visitor first meets it. */
static void describe_visitor(double now)
{
    const Chessboard *board = chessboard();
    char text[160], name[16];
    if (G.hold & HOLD_INPUT) {
        words("ONE MOMENT", false, "The presenter is using the input board. GO works again after this slide.");
        return;
    }
    switch (G.phase) {
    case PLAY_IDLE:
        words("PLAY THE BOT", false, "Set up the pieces on the board, then press GO (the right-hand button).");
        break;
    case PLAY_SETUP:
        words(G.visitor_title, false, G.visitor_text);
        break;
    case PLAY_YOUR_TURN:
        if (G.check.verdict == CHECK_MOVE) {
            move_name(G.game.state.board, G.pending, name, sizeof name);
            snprintf(text, sizeof text, "Press GO to play %s. Or put the piece back and move another.", name);
            words("PRESS GO", false, text);
        } else if (G.check.verdict == CHECK_LIFTED) words("YOUR MOVE", false, "Put the piece down on its new square.");
        else if (G.check.verdict == CHECK_WRONG) {
            describe_wrong(board->piece, G.game.state.board, G.check.wrong, text, sizeof text);
            words("ILLEGAL MOVE", true, text);
        } else if (G.check.verdict == CHECK_RESTORE)
            words("RESTORE THE BOARD", true, "Several pieces are out of place. Set them as the screen shows.");
        else words("YOUR MOVE", false, "Lift a piece and put it down on its new square. Then press GO.");
        break;
    case PLAY_BOT_THINKING:
        if (G.search_error[0]) words("THE BOT IS STUCK", true, G.search_error);
        else if (play_bot(G.options.bot)->fixed) {
            snprintf(text, sizeof text, "The bot searches to depth %d. It has no time limit.", play_bot_depth());
            words("BOT THINKING", false, text);
        } else words("BOT THINKING", false, "The bot is choosing its move.");
        break;
    case PLAY_BOT_MOVE:
        move_name(G.before_bot, G.bot_move, name, sizeof name);
        if (G.check.verdict == CHECK_RESTORE)
            words("RESTORE THE BOARD", true, "Several pieces are out of place. Set them as the screen shows.");
        else if (G.check.verdict == CHECK_WRONG) {
            snprintf(text, sizeof text, "Play %s for the bot: follow the red lights.", name);
            words("NOT THE BOT'S MOVE", true, text);
        } else {
            snprintf(text, sizeof text, "The bot plays %s. Move its piece for it: follow the red lights.%s", name,
                     G.bot_move.type == 32 ? " Then take your pawn it captures off the board." : "");
            words("MAKE THE BOT'S MOVE", false, text);
        }
        break;
    case PLAY_PUT_BACK:
        if (G.restored)
            words("GAME RESTORED", false, board->online ? "Set the pieces as the screen shows to go on. For a new game, "
                                                          "set up the start position and press GO."
                                                        : "The game is back. Waiting for the chessboard.");
        else words("TAKE THE MOVE BACK", false, "Put the pieces back as the lights show. Your clock waits.");
        break;
    case PLAY_OVER: {
        int result = G.game.state.game_result;     /* 1 White won, 2 Black won, 3 draw */
        bool won = (result == 1 && G.options.color == PLAY_WHITE) || (result == 2 && G.options.color == PLAY_BLACK);
        if (G.out_of_time) words("TIME IS UP", false, "The bot wins on time. Press GO for a new game.");
        else {
            snprintf(text, sizeof text, "%s. Press GO for a new game.", fight_result_reason(&G.game.state));
            words(result == 3 ? "DRAW" : won ? "YOU WIN" : "THE BOT WINS", false, text);
        }
        break;
    }
    }
    /* During a game the pieces stand on their start squares again: GO would end it (a restored
     * game says so in its own words). */
    if (in_game() && !G.restored && go_does(now) == PLAY_GO_SETUP)
        words("NEW GAME?", false, "The pieces are back on their start squares. Press GO to end this game.");
}

static bool undo_possible(void)
{
    if (G.phase != PLAY_YOUR_TURN && G.phase != PLAY_BOT_THINKING && G.phase != PLAY_BOT_MOVE && G.phase != PLAY_OVER) return false;
    for (int ply = 0; ply < G.game.count; ply++) if (players_ply(ply)) return true;
    return false;
}

/* The static evaluation, check and the captured pieces change only with the game, its
 * phase, or (in set-up) what the board reads: worked out again only then. */
static FightBoard replay_board;       /* (44 KB: not on the stack) */
static void facts(void)
{
    uint32_t board_changes = G.phase == PLAY_SETUP ? chessboard()->changes : 0;
    if (G.facts_changes == G.changes && G.facts_phase == (int)G.phase && G.facts_board == board_changes) return;
    G.facts_changes = G.changes;
    G.facts_phase = (int)G.phase;
    G.facts_board = board_changes;
    memset(G.taken, 0, sizeof G.taken);
    G.static_cp = 0;
    G.static_known = G.in_check = false;
    if (G.phase == PLAY_IDLE) return;
    if (G.phase == PLAY_SETUP) {                          /* the position START (a visitor: GO) would play */
        static chess_state_t s;
        if (G.visitor ? !go_can_start() : !G.setup_playable) return;
        if (G.setup_standard) chess_init(&s);
        else play_position_state(G.setup_board, G.options.color, &s);
        G.static_cp = piece_table_eval(&s);
        G.static_known = true;
        return;
    }
    chess_state_t *state = &G.game.state;
    chess_move_t none = { 0 };
    G.static_cp = piece_table_eval(state);
    G.static_known = true;
    G.in_check = under_attack(state, state->king_sq[state->turn], none, false);
    int n[2] = { 0, 0 };
    game_from_start(&replay_board);
    for (int i = 0; i < G.game.count; i++) {
        chess_move_t m;
        if (!fight_parse_move(&replay_board.state, G.game.uci[i], &m)) break;
        int side = replay_board.state.turn;
        uint8_t victim = replay_board.state.board[m.type == 32 ? (m.from & 56) | (m.to & 7) : m.to];
        if (victim != EMPTY && n[side] < PLAY_TAKEN_MAX - 1) G.taken[side][n[side]++] = victim;
        fight_board_play(&replay_board, m);
    }
}

/* The player view's numbers (second.md 2.2, game.md 2.4): the game's facts, the
 * evaluation by the rule of DECISIONS 3.3, and the bot's newest search of this game. */
static void fill_numbers(double now)
{
    PlayView *v = &G.view;
    const PlayBot *bot = play_bot(G.options.bot);
    bool game = in_game() || G.phase == PLAY_OVER;
    facts();
    v->game_id = G.game_id;
    v->move_count = game ? G.game.count : 0;
    v->result = PLAY_RESULT_NONE;
    if (G.phase == PLAY_OVER) {
        int r = G.game.state.game_result;                 /* 1 White won, 2 Black won, 3 draw */
        bool won = (r == 1 && G.options.color == PLAY_WHITE) || (r == 2 && G.options.color == PLAY_BLACK);
        v->result = G.out_of_time ? PLAY_RESULT_BOT : r == 3 ? PLAY_RESULT_DRAW : won ? PLAY_RESULT_PLAYER : r ? PLAY_RESULT_BOT
                                                                                                            : PLAY_RESULT_NONE;
    }
    v->in_check = game && G.in_check;
    v->side_to_move = game ? G.game.state.turn : PLAY_WHITE;
    v->held = G.hold & HOLD_INPUT ? PLAY_HELD_INPUT_SLIDE : (G.hold & HOLD_TAKEOVER) && in_game() ? PLAY_HELD_TAKEOVER : PLAY_HELD_NO;
    memcpy(v->taken, G.taken, sizeof v->taken);

    /* The search's score counts for the position it was made for: while the bot thinks,
     * and from its move until the player's next one. Otherwise the static evaluation. */
    bool searched = G.report_id && G.report.depth >= 1 &&
        (G.phase == PLAY_BOT_THINKING ? G.report_id == G.search_id
         : G.report_done && G.game.count == G.report_root + 1 && (G.phase == PLAY_BOT_MOVE || G.phase == PLAY_YOUR_TURN));
    v->eval_source = searched ? PLAY_EVAL_SEARCH : G.static_known ? PLAY_EVAL_STATIC : PLAY_EVAL_NONE;
    v->eval_cp = searched ? G.report.score_cp : G.static_known ? G.static_cp : 0;
    v->eval_depth = searched ? G.report.depth : 0;

    /* The bot: its names, and its newest search of this game (none before a game). */
    v->bot_name[0] = 0;                                   /* no short names: the C function is the name */
    snprintf(v->bot_function, sizeof v->bot_function, "%s", bot->function);
    v->bot_elo = play_bot_elo(G.options.bot, G.options.depth, G.options.bot_seconds);   /* a ballpark estimate */
    v->bot_flags = (play_bot(G.options.bot)->fixed ? PLAY_BOT_UNTIMED : 0) |
                   (play_bot_elo_floor(G.options.bot, G.options.depth, G.options.bot_seconds) ? PLAY_BOT_ELO_FLOOR : 0);
    bool have = game && G.report_id && (G.phase != PLAY_BOT_THINKING || G.report_id == G.search_id);
    bool thinking = have && G.phase == PLAY_BOT_THINKING && !G.search_error[0];
    v->bot_depth = have ? G.report.depth : 0;
    v->bot_working = thinking ? G.report.working_depth : 0;
    v->bot_depth_cap = have ? G.report.max_depth : 0;
    v->bot_nodes = have ? G.report.nodes : 0;
    v->bot_tt_hits = have ? G.report.tt_hits : 0;
    v->bot_nps = have && G.report.seconds >= NPS_AFTER ? (double)G.report.nodes / G.report.seconds : 0;
    v->bot_used = game ? G.bot_used : 0;
    v->bot_total = game ? G.bot_total : 0;
    /* The search tree only while the bot thinks: the second CRT shows it in the board's place. */
    if (thinking && G.report.tree.depth > 0) v->tree = G.report.tree;
    else memset(&v->tree, 0, sizeof v->tree);
    size_t n = 0;
    v->bot_line[0] = 0;
    for (int i = 0; have && i < G.report.pv_length && i < 10 && G.report.pv_san[i][0]; i++) {
        size_t len = strlen(G.report.pv_san[i]);
        if (n + len + 2 > sizeof v->bot_line) break;          /* whole moves only */
        n += (size_t)snprintf(v->bot_line + n, sizeof v->bot_line - n, "%s%s", n ? " " : "", G.report.pv_san[i]);
    }

    /* What only the main CRT shows (the GAME window). */
    PlayLocal *l = &G.local;
    l->go_does = go_does(now);
    l->can_resume = G.has_kept && (G.phase == PLAY_SETUP || G.phase == PLAY_IDLE);
    l->restored = G.restored;
    l->resumed_for = G.resumed_at >= 0 && now - G.resumed_at < PLAY_RESUMED_SECONDS ? now - G.resumed_at : -1;
    l->last_san[0] = 0;
    l->last_by_bot = false;
    if (game && G.game.count) {
        snprintf(l->last_san, sizeof l->last_san, "%s", G.game.san[G.game.count - 1]);
        l->last_by_bot = !players_ply(G.game.count - 1);
    }
    l->bot_seconds = have ? G.report.seconds : 0;
    l->bot_total = G.bot_total;
}

static void fill_view(double now)
{
    PlayView *v = &G.view;
    const Chessboard *board = chessboard();
    v->phase = G.phase;
    v->options = G.options;
    /* The diagram: in SETUP what the board reads (the start position while it shows that) */
    bool reads = G.phase == PLAY_SETUP && board->online && !G.setup_standard;
    memcpy(v->board, G.phase == PLAY_SETUP || G.phase == PLAY_IDLE ? (reads ? G.setup_board : start_board) : G.game.state.board, 64);
    v->sensed = board->sensed;
    v->wrong = G.phase == PLAY_IDLE || G.phase == PLAY_BOT_THINKING || G.phase == PLAY_OVER ? 0
             : G.phase == PLAY_SETUP ? G.setup_marks : G.check.wrong;
    v->last_from = v->last_to = -1;
    bool before_game = G.phase == PLAY_SETUP || G.phase == PLAY_IDLE;
    if (G.game.count && !(G.visitor && before_game)) {   /* from its UCI text, "g1f3" (a visitor's set-up: none) */
        const char *uci = G.game.uci[G.game.count - 1];
        v->last_from = (uci[0] - 'a') + (uci[1] - '1') * 8;
        v->last_to = (uci[2] - 'a') + (uci[3] - '1') * 8;
    }
    v->timed = G.options.clock_minutes > 0;
    v->clock = clock_left(now);
    /* the bot's time: a countdown; a fixed-depth bot has no time limit, so only the seconds it has thought */
    bool untimed = play_bot(G.options.bot)->fixed;
    v->bot_elapsed = G.phase == PLAY_BOT_THINKING ? fmax(0, now - G.search_started) : 0;
    v->bot_left = G.phase == PLAY_BOT_THINKING && !untimed ? fmax(0, G.options.bot_seconds - (now - G.search_started)) : 0;
    /* the moves, whole, then their newest end that fits ("1. e4 e5 2. Nf3 ...") */
    static char all[8192];
    size_t n = 0;
    all[0] = 0;
    int first = G.start.turn == BLACK;                   /* from a position with Black to move: "1... e5" */
    for (int i = 0; i < G.game.count && n + 24 < sizeof all; i++) {
        int ply = i + first;
        if (ply % 2 == 0) n += (size_t)snprintf(all + n, sizeof all - n, "%s%d.", i ? " " : "", ply / 2 + 1);
        else if (i == 0) n += (size_t)snprintf(all + n, sizeof all - n, "1...");
        n += (size_t)snprintf(all + n, sizeof all - n, " %s", G.game.san[i]);
    }
    play_moves_tail(all, v->moves, sizeof v->moves);
    v->input_board = board_link_state()->status == LAB_BOARD_LIVE;
    v->chessboard_online = board->online;
    v->squares_sensed = __builtin_popcountll(board->sensed);
    v->can_start = G.visitor ? go_can_start() : can_start();   /* a visitor's view lights "PRESS GO TO START" by it */
    v->can_undo = undo_possible();
    if (G.visitor) describe_visitor(now);
    else describe(now);
    leds(now, &v->red, &v->green);
    digits(now, v->seg);
    /* The lamp beside GO: lit exactly when GO does something (in --play: a move to confirm). In
     * the visitor's set-up the lamps beside the left-hand button and the dial are lit too. */
    uint8_t row = setup_by_board() ? (uint8_t)G.row : PLAY_ROW_NONE;
    v->lamps = (go_does(now) != PLAY_GO_NOTHING ? LAMP_GO : 0) | (row ? LAMP_LEFT | LAMP_DIAL : 0);
    /* The player view's numbers are the talk's: in --play they stay zero, as the second
     * display has always had them there ("THE BOT", an empty bar, "--"). */
    if (G.visitor) fill_numbers(now);
    else memset(&v->game_id, 0, sizeof *v - offsetof(PlayView, game_id));
    v->setup_row = row;
}

/* ---- the calls ------------------------------------------------------------------- */

void play_init(void)
{
    static chess_state_t start;
    chess_init(&start);
    memcpy(start_board, start.board, 64);
    chessboard_reset();
    piece_tags_load();                /* the fixed piece table, read once here */
    init_piece_tables();              /* piece_table_eval's tables, for the static evaluation */
    G.start = start;
    G.custom = false;
    fight_board_init(&G.game);
    G.phase = PLAY_IDLE;
    G.intro_started = -1;
    G.visitor = false;
    G.hold = 0;
    G.resumed_at = -1;
    G.report_id = 0;
    G.bot_used = G.bot_total = 0;
    G.facts_phase = -1;
    G.row = PLAY_ROW_BOT;
    G.dial_primed = G.dial_lent = false;
    G.restored = G.has_kept = false;
    G.changes++;
}

void play_stop(double now)
{
    chessboard_set_leds(0, 0);
    chessboard_poll(now);
    board_link_send("SEG ", now);
    board_link_send("LAMP 0", now);
}

void play_update(double now)
{
    G.now = now;
    chessboard_poll(now);
    bool go = board_link_take_press(LAB_BOARD_BTN_S900) || G.go;
    G.go = false;
    int lefts = 0;
    while (board_link_take_press(LAB_BOARD_BTN_S400)) lefts++;
    setup_input(-lefts, dial_steps());
    if (G.hold & HOLD_INPUT) {        /* the input board is lent: GO is the slide's, not the game's */
        while (board_link_take_press(LAB_BOARD_BTN_S900)) {}
        go = false;
    }
    G.check = (PlayCheck){ CHECK_SAME, -1, 0, 0 };
    PlayPhase before = G.phase;
    switch (G.phase) {
    case PLAY_SETUP:     setup(); break;
    case PLAY_YOUR_TURN: your_turn(now, go); break;
    case PLAY_BOT_MOVE:  bot_move(now); break;
    case PLAY_PUT_BACK:  put_back(now); break;
    default:             break;
    }
    /* The visitor's GO (a press that played a move has changed the phase and is used up). */
    if (go && G.phase == before) {
        int does = go_does(now);
        static const char *const what[] = { "", "", "GO starts a game", "GO ends the game: set-up", "GO asks the bot again" };
        if (does >= PLAY_GO_START) { printf("Play: %s\n", what[does]); fflush(stdout); }
        switch (does) {
        case PLAY_GO_START: play_start(now); break;
        case PLAY_GO_SETUP: play_new_game(); break;
        case PLAY_GO_RETRY: start_bot(now); G.changes++; break;
        default:            break;
        }
    }
    fill_view(now);
    chessboard_set_leds(G.view.red, G.view.green);
    if (G.hold & HOLD_INPUT) lend_outputs(now);
    else send_outputs(now);
}

const PlayView *play_view(void) { return &G.view; }

void play_new_game(void)
{
    if (play_in_progress()) {         /* the game it ends stays in memory: BACK TO GAME */
        play_export(&G.kept);
        G.has_kept = true;
    }
    G.restored = false;
    G.phase = PLAY_SETUP;
    G.intro_started = G.now;          /* the 5-second light show on the board */
    G.out_of_time = false;
    G.setup_since = G.now;
    G.changes++;
}

void play_set_options(PlayOptions options)
{
    if (options.color != PLAY_WHITE && options.color != PLAY_BLACK) options.color = PLAY_WHITE;
    if (options.clock_minutes < 0 || options.clock_minutes > 99) options.clock_minutes = 30;
    if (options.bot_seconds < 1 || options.bot_seconds > 99) options.bot_seconds = 10;
    if (options.bot < 0 || options.bot >= PLAY_BOT_COUNT) options.bot = PLAY_BOT_DEFAULT;
    /* the depth limit: 0 is the bot's default; 1 to PLAY_DEPTH_MAX for every bot, whatever its time */
    if (options.depth <= 0) options.depth = play_bot_depth_default(options.bot);
    if (options.depth > PLAY_DEPTH_MAX) options.depth = PLAY_DEPTH_MAX;
    if (G.visitor && G.phase != PLAY_IDLE && G.phase != PLAY_SETUP) {   /* the talk: a game keeps its sides and clock */
        options.color = G.options.color;
        options.clock_minutes = G.options.clock_minutes;
    }
    if (memcmp(&options, &G.options, sizeof options)) G.changes++;
    G.options = options;
}

void play_read_tags(void) { chessboard_read_tags(); }

void play_start(double now)
{
    if (!can_start()) return;
    /* The start position is a new game; any other position starts with the player to move. */
    G.custom = !G.setup_standard;
    if (G.custom) play_position_state(G.setup_board, G.options.color, &G.start);
    else chess_init(&G.start);
    game_from_start(&G.game);
    G.on_board = 0;
    G.promoted = G.promoted_at[0] = 0;
    G.clock = G.options.clock_minutes * 60.0;
    G.out_of_time = false;
    G.game_id++;
    G.report_id = 0;
    G.bot_used = G.bot_total = 0;
    G.has_kept = G.restored = false;  /* another game: the one NEW GAME ended is gone */
    G.changes++;
    speaker_play(SPEAKER_NEW_GAME);
    continue_game(now);
}

/* Take back moves until the player's last one is gone (with the bot's reply, if it
 * came). The moves already made on the board are shown going back, newest first;
 * the game waits in PLAY_PUT_BACK until the board shows the earlier position. */
void play_undo(double now)
{
    if (!undo_possible()) return;
    if (G.phase == PLAY_YOUR_TURN) stop_clock(now);
    int keep = G.game.count - 1;
    while (!players_ply(keep)) keep--;
    static FightBoard replay, earlier;
    static uint8_t before[FIGHT_MAX_PLIES][64];
    static chess_move_t moves[FIGHT_MAX_PLIES];
    game_from_start(&replay);
    for (int i = 0; i < G.game.count; i++) {
        if (i == keep) earlier = replay;
        memcpy(before[i], replay.state.board, 64);
        fight_parse_move(&replay.state, G.game.uci[i], &moves[i]);
        fight_board_play(&replay, moves[i]);
    }
    memset(&G.undo, 0, sizeof G.undo);
    for (int i = G.on_board - 1; i >= keep; i--) play_add_move(&G.undo, before[i], moves[i], !players_ply(i), true);
    G.game = earlier;
    G.on_board = keep;
    G.promoted = G.promoted_at[keep];
    G.out_of_time = false;
    G.report_id = 0;                  /* the bot's numbers belonged to the moves taken back */
    G.bot_used = 0;
    G.changes++;
    G.phase = PLAY_PUT_BACK;
}

void play_press_go(void) { G.go = true; }

bool play_search_wanted(unsigned *id, char *moves, size_t size, int *think_ms)
{
    if (G.phase != PLAY_BOT_THINKING || G.search_error[0]) return false;
    char text[4096];
    fight_position_text(&G.game, text);
    *id = G.search_id;
    if (G.custom) {                       /* from a set-up position: the worker begins at its FEN */
        char fen[100];
        play_position_fen(&G.start, fen, sizeof fen);
        snprintf(moves, size, "fen %s moves %s", fen, text);
    } else snprintf(moves, size, "%s", text);
    *think_ms = G.options.bot_seconds * 1000;
    return true;
}

void play_search_done(unsigned id, const char *uci)
{
    if (G.phase != PLAY_BOT_THINKING || id != G.search_id) return;
    chess_move_t m;
    if (!fight_parse_move(&G.game.state, uci, &m)) { play_search_failed(id, "The engine chose an illegal move."); return; }
    printf("Play: the bot plays %s\n", uci);
    fflush(stdout);
    memcpy(G.before_bot, G.game.state.board, 64);
    G.promoted_before_bot = G.promoted;
    G.bot_move = m;
    fight_board_play(&G.game, m);          /* in the game now; on the board once the player makes it */
    G.report_done = G.report_id == id;
    G.bot_used = G.now - G.search_started;
    G.bot_total += G.bot_used;
    G.changes++;
    G.phase = PLAY_BOT_MOVE;
}

void play_search_failed(unsigned id, const char *why)
{
    if (G.phase != PLAY_BOT_THINKING || id != G.search_id) return;
    snprintf(G.search_error, sizeof G.search_error, "%s %s", why && *why ? why : "The search failed.",
             G.visitor ? "Press GO to try again." : "Press UNDO or NEW GAME.");
}

/* ---- the talk --------------------------------------------------------------------- */

void play_set_visitor(bool on) { G.visitor = on; }

void play_setup_quiet(void)
{
    play_new_game();
    G.intro_started = -1;
}

bool play_in_progress(void) { return in_game() && G.game.count > 0; }

const char *play_bot_function(void) { return play_bot(G.options.bot)->function; }
int play_bot_depth(void)
{
    int d = G.options.depth > 0 ? G.options.depth : play_bot_depth_default(G.options.bot);
    return d < 1 ? 1 : d > PLAY_DEPTH_MAX ? PLAY_DEPTH_MAX : d;
}

const PlayLocal *play_local(void) { return &G.local; }

unsigned play_changes(void) { return G.changes; }

void play_search_progress(unsigned id, const PlayBotReport *report)
{
    if (G.phase != PLAY_BOT_THINKING || id != G.search_id || !report) return;
    if (G.report_id != id) { G.report_root = G.game.count; G.report_done = false; }
    G.report = *report;
    G.report_id = id;
}

/* A hold begins: the clock keeps what it had left, and stands still until the last
 * hold ends (clock_left subtracts nothing while one is set). */
static void hold_on(int bit, double now)
{
    if (G.hold & bit) return;
    if (!G.hold) G.clock = clock_left(now);
    G.hold |= bit;
}

/* A hold ends: when it was the last, the clock runs on from now, and during a game
 * the GAME RESUMED mark begins. */
static void hold_off(int bit, double now)
{
    if (!(G.hold & bit)) return;
    G.hold &= ~bit;
    if (G.hold) return;
    G.clock_started = now;
    G.resumed_at = in_game() ? now : -1;
}

void play_pause(double now) { hold_on(HOLD_TAKEOVER, now); }
void play_resume(double now) { hold_off(HOLD_TAKEOVER, now); }

void play_borrow_input_board(bool on, double now)
{
    if (on == ((G.hold & HOLD_INPUT) != 0)) return;   /* acts on a change only */
    if (on) {
        G.lent_value_sent = false;                    /* "V n" and the lamps go out at the next update */
        G.lent_lamps = ~0u;
        hold_on(HOLD_INPUT, now);
    } else {
        G.sent_seg[0] = 1;                            /* the game's digits and lamp again, at once */
        G.sent_seg[1] = 0;                            /* (a text the digits never show) */
        G.sent_lamps = ~0u;
        G.seg_sent_at = G.lamps_sent_at = now - RESEND_EVERY;
        hold_off(HOLD_INPUT, now);
    }
}

/* ---- the game on disk (play_store.h) and BACK TO GAME ------------------------------ */

static const char *const phase_names[] = { "idle", "setup", "your_turn", "bot_thinking", "bot_move", "put_back", "over" };

void play_export(PlayRecord *out)
{
    memset(out, 0, sizeof *out);
    out->options = G.options;
    snprintf(out->bot, sizeof out->bot, "%s", play_bot(G.options.bot)->function);
    out->has_game = in_game() || G.phase == PLAY_OVER;
    if (!out->has_game) return;
    snprintf(out->phase, sizeof out->phase, "%s", phase_names[G.phase]);
    char fen[100] = "";
    if (G.custom) play_position_fen(&G.start, fen, sizeof fen);
    if (G.custom) snprintf(out->start, sizeof out->start, "fen %s", fen);
    else snprintf(out->start, sizeof out->start, "startpos");
    size_t n = 0;
    for (int i = 0; i < G.game.count && n + 8 < sizeof out->moves; i++)
        n += (size_t)snprintf(out->moves + n, sizeof out->moves - n, "%s%s", i ? " " : "", G.game.uci[i]);
    out->on_board = G.on_board;
    out->clock_left = clock_left(G.now);
    out->bot_total = G.bot_total;
    out->out_of_time = G.out_of_time;
}

/* The game of a record, rebuilt move by move apart from the game in play: the position it
 * began from, every move legal in turn. A promotion is taken to leave its pawn's tag on the
 * board (there is one queen tag a side), as it nearly always does. */
static FightBoard import_board;        /* (44 KB: not on the stack) */
static bool import_replay(const PlayRecord *in, chess_state_t *start, bool *custom, int *count, chess_move_t *last,
                          uint8_t before_last[64], uint64_t promoted_at[FIGHT_MAX_PLIES + 1])
{
    static char text[sizeof in->moves];
    *custom = strcmp(in->start, "startpos") != 0;
    if (!*custom) chess_init(start);
    else if (strncmp(in->start, "fen ", 4) || !play_position_from_fen(in->start + 4, start)) return false;
    fight_board_init(&import_board);
    import_board.state = *start;
    snprintf(text, sizeof text, "%s", in->moves);
    *count = 0;
    promoted_at[0] = 0;
    for (char *word = strtok(text, " "); word; word = strtok(NULL, " ")) {
        chess_move_t m;
        if (*count >= FIGHT_MAX_PLIES - 1 || !fight_parse_move(&import_board.state, word, &m)) return false;
        uint8_t read[64] = { 0 };
        read[m.to] = m.type >= 1 && m.type <= 4 ? PAWN : EMPTY;
        memcpy(before_last, import_board.state.board, 64);
        if (!fight_board_play(&import_board, m)) return false;
        promoted_at[*count + 1] = promoted_after(promoted_at[*count], m, read);
        *last = m;
        (*count)++;
    }
    return true;
}

bool play_import(const PlayRecord *in, double now)
{
    if (!in) return false;
    PlayOptions o = in->options;
    int bot = play_bot_index(in->bot);
    o.bot = bot >= 0 ? bot : PLAY_BOT_DEFAULT;
    static chess_state_t start;
    static uint8_t before_last[64];
    static uint64_t promoted_at[FIGHT_MAX_PLIES + 1];
    bool custom = false;
    int count = 0;
    chess_move_t last = { 0 };
    if (!in->has_game || !import_replay(in, &start, &custom, &count, &last, before_last, promoted_at)) {
        if (G.phase == PLAY_SETUP || G.phase == PLAY_IDLE) play_set_options(o);   /* the settings, at least */
        return false;
    }
    G.phase = PLAY_SETUP;                 /* (so that every option is taken) */
    play_set_options(o);
    G.start = start;
    G.custom = custom;
    G.game = import_board;
    G.on_board = in->on_board < 0 ? 0 : in->on_board > count ? count : in->on_board;
    memcpy(G.promoted_at, promoted_at, sizeof G.promoted_at);
    G.clock = in->clock_left;
    G.clock_started = now;
    G.out_of_time = in->out_of_time;
    G.bot_total = in->bot_total;
    G.bot_used = 0;
    G.report_id = 0;
    G.search_error[0] = 0;
    G.intro_started = -1;
    G.restored = G.has_kept = false;
    memset(&G.undo, 0, sizeof G.undo);
    G.game_id++;
    if (G.out_of_time || G.game.state.game_result) {
        G.on_board = count;
        G.phase = PLAY_OVER;
    } else if (count && G.on_board == count - 1 && !players_ply(count - 1)) {   /* the bot's move waits for the board */
        memcpy(G.before_bot, before_last, 64);
        G.bot_move = last;
        G.promoted_before_bot = promoted_at[count - 1];
        G.report_done = false;
        G.phase = PLAY_BOT_MOVE;
    } else {                              /* the board must show the game again: then it goes on */
        G.on_board = count;
        G.phase = PLAY_PUT_BACK;
        G.restored = true;
    }
    G.promoted = G.promoted_at[G.on_board];
    G.changes++;
    printf("Play: the game is back: %d moves, %s\n", count, phase_names[G.phase]);
    fflush(stdout);
    return true;
}

void play_back_to_game(double now)
{
    if (!G.has_kept || (G.phase != PLAY_SETUP && G.phase != PLAY_IDLE)) return;
    static PlayRecord kept;
    kept = G.kept;
    play_import(&kept, now);
}

/*
 * sim_chessboard.c - the simulated chessboard control board (see sim_chessboard.h).
 *
 * The link half copies task_host.c's process_frame() and build_next() rule for
 * rule; only the FreeRTOS queues became arrays. The model half is deliberately
 * small: the pieces that stand on the squares, each with its tag's UID, the
 * UID -> piece bindings CALIBRATE makes (game_state.c gs_calibrate: CLEAR, rebind
 * or add, 7 skips a square; a square reads its UID's piece, 7 while unbound),
 * which RFID boards are fitted (board chain c, slot s covers ranks 2c..2c+1 and
 * files 2s..2s+1, as board_map.c), the square LEDs and the SQUARE_EVENTS setting.
 * It sends EVT_SQUARE for each change when that is on, answers GET_SQUARE with the
 * square's UID, and never sends EVT_MOVE.
 */
#include "sim_chessboard.h"

#include <stdio.h>
#include <string.h>

#include "packet_protocol.h"

#define SIM_QUEUE 64u      /* the real board queues 16; here a whole "start" of events fits */

typedef struct {
    uint8_t type;
    uint8_t len;
    uint8_t payload[PKT_MAX_PAYLOAD];
} sim_msg_t;

sim_cb_t sim_cb;

/* The link state, named as in task_host.c */
static sim_msg_t out_q[SIM_QUEUE];
static uint32_t out_head, out_count;
static sim_msg_t cur;                   /* the message being offered to the host */
static bool cur_valid;
static uint8_t cur_seq;
static uint8_t cur_sent;                /* completed transactions that carried cur */
static bool tx_carries_cur;             /* the armed frame is cur (not STATUS) */
static uint8_t last_host_seq;           /* our ACK field */
static pkt_frame_t armed;               /* the frame the next transaction carries */
static uint32_t transactions;

#define W(t) (t)
#define B(t) ((t) | PKT_PIECE_BLACK)

/* The tags of the real set, copied from demo_phase2_RPI5/visual_lab/play/piece_tags.tsv
 * (read from the board in the start position on 2026-12-06): the square each piece
 * starts on, the piece, its UID. "start" puts them there; "put" takes a tag of the
 * piece that is not on the board. */
static const struct { uint8_t square, piece, uid[SIM_UID_LEN]; } set_tags[32] = {
    {  0, W(4), { 0x04, 0x43, 0x50, 0xBC, 0x46, 0x02, 0x89 } },   /* a1 white rook */
    {  1, W(2), { 0x04, 0x23, 0xAC, 0xB6, 0x46, 0x02, 0x89 } },   /* b1 white knight */
    {  2, W(3), { 0x04, 0x03, 0xAF, 0xB2, 0x46, 0x02, 0x89 } },   /* c1 white bishop */
    {  3, W(5), { 0x04, 0x83, 0x89, 0xB5, 0x46, 0x02, 0x89 } },   /* d1 white queen */
    {  4, W(6), { 0x04, 0xD3, 0x48, 0xC0, 0x46, 0x02, 0x89 } },   /* e1 white king */
    {  5, W(3), { 0x04, 0x13, 0xDC, 0xC2, 0x46, 0x02, 0x89 } },   /* f1 white bishop */
    {  6, W(2), { 0x04, 0x63, 0x55, 0xB4, 0x46, 0x02, 0x89 } },   /* g1 white knight */
    {  7, W(4), { 0x04, 0xC3, 0x55, 0xBF, 0x46, 0x02, 0x89 } },   /* h1 white rook */
    {  8, W(1), { 0x04, 0xB3, 0xB4, 0xBF, 0x46, 0x02, 0x89 } },   /* a2 white pawn */
    {  9, W(1), { 0x04, 0x53, 0x10, 0xB6, 0x46, 0x02, 0x89 } },   /* b2 white pawn */
    { 10, W(1), { 0x04, 0x33, 0x94, 0xB4, 0x46, 0x02, 0x89 } },   /* c2 white pawn */
    { 11, W(1), { 0x04, 0xD3, 0xEC, 0xB6, 0x46, 0x02, 0x89 } },   /* d2 white pawn */
    { 12, W(1), { 0x04, 0x23, 0x35, 0xBB, 0x46, 0x02, 0x89 } },   /* e2 white pawn */
    { 13, W(1), { 0x04, 0x13, 0x4A, 0xC0, 0x46, 0x02, 0x89 } },   /* f2 white pawn */
    { 14, W(1), { 0x04, 0xA3, 0x96, 0xBA, 0x46, 0x02, 0x89 } },   /* g2 white pawn */
    { 15, W(1), { 0x04, 0xA3, 0x31, 0xC1, 0x46, 0x02, 0x89 } },   /* h2 white pawn */
    { 48, B(1), { 0x04, 0x53, 0xC6, 0xC1, 0x46, 0x02, 0x89 } },   /* a7 black pawn */
    { 49, B(1), { 0x04, 0xA3, 0x90, 0xB1, 0x46, 0x02, 0x89 } },   /* b7 black pawn */
    { 50, B(1), { 0x04, 0x33, 0xE9, 0xB5, 0x46, 0x02, 0x89 } },   /* c7 black pawn */
    { 51, B(1), { 0x04, 0x43, 0x55, 0xB6, 0x46, 0x02, 0x89 } },   /* d7 black pawn */
    { 52, B(1), { 0x04, 0x13, 0x4B, 0xB0, 0x46, 0x02, 0x89 } },   /* e7 black pawn */
    { 53, B(1), { 0x04, 0x33, 0x18, 0xB2, 0x46, 0x02, 0x89 } },   /* f7 black pawn */
    { 54, B(1), { 0x04, 0xE3, 0x07, 0xBF, 0x46, 0x02, 0x89 } },   /* g7 black pawn */
    { 55, B(1), { 0x04, 0xF3, 0x63, 0xBD, 0x46, 0x02, 0x89 } },   /* h7 black pawn */
    { 56, B(4), { 0x04, 0x83, 0x74, 0xB5, 0x46, 0x02, 0x89 } },   /* a8 black rook */
    { 57, B(2), { 0x04, 0x03, 0xEA, 0xC4, 0x46, 0x02, 0x89 } },   /* b8 black knight */
    { 58, B(3), { 0x04, 0x73, 0x66, 0xB3, 0x46, 0x02, 0x89 } },   /* c8 black bishop */
    { 59, B(5), { 0x04, 0xD3, 0x6A, 0xB5, 0x46, 0x02, 0x89 } },   /* d8 black queen */
    { 60, B(6), { 0x04, 0x93, 0xC8, 0xBE, 0x46, 0x02, 0x89 } },   /* e8 black king */
    { 61, B(3), { 0x04, 0xB3, 0xA4, 0xBA, 0x46, 0x02, 0x89 } },   /* f8 black bishop */
    { 62, B(2), { 0x04, 0xE3, 0x35, 0xB9, 0x46, 0x02, 0x89 } },   /* g8 black knight */
    { 63, B(4), { 0x04, 0xF3, 0x15, 0xB7, 0x46, 0x02, 0x89 } },   /* h8 black rook */
};

static const uint8_t standard[64] = {
    W(4), W(2), W(3), W(5), W(6), W(3), W(2), W(4),
    W(1), W(1), W(1), W(1), W(1), W(1), W(1), W(1),
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0,
    B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(1),
    B(4), B(2), B(3), B(5), B(6), B(3), B(2), B(4),
};

/* ======================================================================== */
/* The model                                                                 */
/* ======================================================================== */
static bool present(uint32_t sq)        /* its RFID board is fitted */
{
    uint32_t chain = sq / 8u / 2u, slot = sq % 8u / 2u;
    return ((sim_cb.boards_present >> (chain * 4u + slot)) & 1u) != 0u;
}

/* The binding of a UID (an index into sim_cb.bind), or -1 */
static int binding_of(const uint8_t *uid)
{
    for (uint32_t i = 0; i < sim_cb.nbind; i++)
        if (memcmp(sim_cb.bind[i].uid, uid, SIM_UID_LEN) == 0) return (int)i;
    return -1;
}

static bool tag_seen(uint32_t sq)       /* a tag stands there and its reader is fitted */
{
    return present(sq) && sim_cb.piece[sq] != 0u;
}

uint8_t sim_cb_reading(uint32_t sq)
{
    if (!tag_seen(sq)) return PKT_PIECE_EMPTY;
    int i = binding_of(sim_cb.uid[sq]);
    return i >= 0 ? sim_cb.bind[i].piece : PKT_PIECE_UNKNOWN;
}

bool sim_cb_post(uint8_t type, const void *payload, uint8_t len)
{
    if (len > PKT_MAX_PAYLOAD || out_count == SIM_QUEUE) return false;
    sim_msg_t *m = &out_q[(out_head + out_count++) % SIM_QUEUE];
    memset(m, 0, sizeof *m);
    m->type = type;
    m->len = len;
    if (len > 0u) memcpy(m->payload, payload, len);
    return true;
}

/* A tag put down with its piece (p = 0: taken away): EVT_SQUARE if the board can see
 * it and SQUARE_EVENTS is on. Another tag with the same piece is a change too. */
static void set_square(uint32_t sq, uint8_t p, const uint8_t *uid)
{
    uint8_t was = sim_cb.piece[sq];
    bool same = was == p && (p == 0u || memcmp(sim_cb.uid[sq], uid, SIM_UID_LEN) == 0);
    sim_cb.piece[sq] = p;
    if (p != 0u) memcpy(sim_cb.uid[sq], uid, SIM_UID_LEN);
    else memset(sim_cb.uid[sq], 0, SIM_UID_LEN);
    if (same || !present(sq) || (sim_cb.config & PKT_CFG_SQUARE_EVENTS) == 0u) return;
    pkt_square_event_t e = {
        .square = (uint8_t)sq,
        .kind = p == 0u ? PKT_SQEVT_REMOVED : was == 0u ? PKT_SQEVT_PLACED : PKT_SQEVT_REPLACED,
        .piece = sim_cb_reading(sq),
        .reserved = 0,
    };
    (void)sim_cb_post(PKT_EVT_SQUARE, &e, sizeof e);
}

static bool on_board(const uint8_t *uid)
{
    for (uint32_t sq = 0; sq < 64u; sq++)
        if (sim_cb.piece[sq] != 0u && memcmp(sim_cb.uid[sq], uid, SIM_UID_LEN) == 0) return true;
    return false;
}

/* A UID that is in no table: a spare piece, or a stranger ("foreign") */
static void made_up_uid(uint8_t uid[SIM_UID_LEN])
{
    static uint16_t made;
    made++;
    const uint8_t u[SIM_UID_LEN] = { 0x04, 0xEE, 0x00, 0x00, 0x00, (uint8_t)(made >> 8), (uint8_t)made };
    memcpy(uid, u, SIM_UID_LEN);
}

/* The tag of a piece put down: one of the set's for that piece not on the board yet,
 * else a made-up one */
static void tag_for(uint8_t piece, uint8_t uid[SIM_UID_LEN])
{
    for (uint32_t i = 0; i < 32u; i++) {
        if (set_tags[i].piece == piece && !on_board(set_tags[i].uid)) {
            memcpy(uid, set_tags[i].uid, SIM_UID_LEN);
            return;
        }
    }
    made_up_uid(uid);
}

static void status(pkt_status_t *s)
{
    uint64_t occupancy = 0;
    for (uint32_t sq = 0; sq < 64u; sq++)
        if (tag_seen(sq)) occupancy |= 1ull << sq;
    memset(s, 0, sizeof *s);
    s->flags = (uint8_t)((sim_cb.nbind > 0u ? PKT_STATUS_CALIBRATED : 0u) |
                         (sim_cb.boards_present != 0u ? PKT_STATUS_SCANNING : 0u) |
                         (sim_cb.just_booted ? PKT_STATUS_JUST_BOOTED : 0u));
    s->state_seq = sim_cb.state_seq;
    s->occupancy = occupancy;
    s->boards_present = sim_cb.boards_present;
    s->readers_ok = sim_cb.boards_present;
}

/* ======================================================================== */
/* Commands, as task_game.c handle_host_cmd()                                */
/* ======================================================================== */
static void nack(const pkt_frame_t *c, uint8_t error)
{
    pkt_nack_t n = { .seq = c->seq, .type = c->type, .error = error };
    (void)sim_cb_post(PKT_RSP_NACK, &n, sizeof n);
}

static void board_state(void)
{
    pkt_board_state_t b;
    b.state_seq = sim_cb.state_seq;
    b.flags = 0u;
    for (uint32_t sq = 0; sq < 64u; sq++) b.pieces[sq] = sim_cb_reading(sq);
    (void)sim_cb_post(PKT_RSP_BOARD_STATE, &b, sizeof b);
}

/* As game_state.c gs_calibrate(): CLEAR forgets every binding first; for each square
 * a wanted 0 with a tag there is unexpected, a wanted 7 leaves the square alone, any
 * other piece binds the UID on the square to it (rebinding it, or adding it; no tag
 * there, or no room: missing). Then the board is the move baseline. */
static void calibrate(const pkt_frame_t *c)
{
    pkt_calibrate_t p;
    pkt_calibrate_result_t r;
    memset(&p, 0, sizeof p);
    memset(&r, 0, sizeof r);
    if (c->len < 1u) { nack(c, PKT_NACK_BAD_LENGTH); return; }
    p.flags = c->payload[0];
    if ((p.flags & PKT_CAL_FLAG_STANDARD) == 0u) {
        if (c->len != sizeof p) { nack(c, PKT_NACK_BAD_LENGTH); return; }
        memcpy(p.pieces, &c->payload[1], sizeof p.pieces);
    }
    const uint8_t *want = (p.flags & PKT_CAL_FLAG_STANDARD) != 0u ? standard : p.pieces;
    if ((p.flags & PKT_CAL_FLAG_CLEAR) != 0u) sim_cb.nbind = 0u;
    uint64_t missing = 0, unexpected = 0;
    for (uint32_t sq = 0; sq < 64u; sq++) {
        uint8_t w = want[sq];
        if (w == PKT_PIECE_EMPTY || (w & PKT_PIECE_TYPE_MASK) == PKT_PIECE_UNKNOWN) {
            if (tag_seen(sq) && w == PKT_PIECE_EMPTY) unexpected |= 1ull << sq;
            continue;
        }
        if (!tag_seen(sq)) { missing |= 1ull << sq; continue; }
        int i = binding_of(sim_cb.uid[sq]);
        if (i >= 0) {
            if (sim_cb.bind[i].piece != w) r.duplicates++;
            sim_cb.bind[i].piece = w;
        } else if (sim_cb.nbind < SIM_MAX_TAGS) {
            memcpy(sim_cb.bind[sim_cb.nbind].uid, sim_cb.uid[sq], SIM_UID_LEN);
            sim_cb.bind[sim_cb.nbind].piece = w;
            sim_cb.nbind++;
        } else {
            missing |= 1ull << sq;
            continue;
        }
        r.bound++;
    }
    sim_cb.state_seq++;
    r.missing = missing;
    r.unexpected = unexpected;
    r.state_seq = sim_cb.state_seq;
    (void)sim_cb_post(PKT_RSP_CALIBRATE, &r, sizeof r);
}

/* As task_game.c: the square's state, the piece bound to its tag, and the UID */
static void square_info(const pkt_frame_t *c)
{
    if (c->len != sizeof(pkt_get_square_t)) { nack(c, PKT_NACK_BAD_LENGTH); return; }
    uint8_t sq = c->payload[0];
    if (sq >= 64u) { nack(c, PKT_NACK_BAD_PARAM); return; }
    pkt_square_info_t r;
    memset(&r, 0, sizeof r);
    r.square = sq;
    r.status = !present(sq) ? PKT_SQ_NO_READER : sim_cb.piece[sq] != 0u ? PKT_SQ_TAG : PKT_SQ_EMPTY;
    r.piece = sim_cb_reading(sq);
    if (r.status == PKT_SQ_TAG) {
        r.uid_len = SIM_UID_LEN;
        memcpy(r.uid, sim_cb.uid[sq], SIM_UID_LEN);
    }
    (void)sim_cb_post(PKT_RSP_SQUARE, &r, sizeof r);
}

static void command(const pkt_frame_t *c)
{
    if (c->type < 16u) sim_cb.executed[c->type]++;
    switch (c->type) {
    case PKT_CMD_NOP:
        break;
    case PKT_CMD_GET_INFO: {
        pkt_info_t info = {
            .proto_version = PKT_VERSION, .fw_major = 0, .fw_minor = 1, .fw_patch = 0,
            .num_chains = 4, .boards_per_chain = 4, .squares_per_board = 4, .reserved = 0,
            .uptime_ms = transactions * 10u,
        };
        sim_cb.just_booted = false;
        (void)sim_cb_post(PKT_RSP_INFO, &info, sizeof info);
        break;
    }
    case PKT_CMD_GET_BOARD:
    case PKT_CMD_RESYNC:
        if (c->type == PKT_CMD_RESYNC) sim_cb.state_seq++;
        board_state();
        break;
    case PKT_CMD_SET_LEDS: {
        pkt_set_leds_t p;
        if (c->len != sizeof p) { nack(c, PKT_NACK_BAD_LENGTH); break; }
        memcpy(&p, c->payload, sizeof p);
        sim_cb.red = p.red;
        sim_cb.green = p.green;
        break;
    }
    case PKT_CMD_SHOW_MOVE: {
        pkt_show_move_t p;
        if (c->len != sizeof p) { nack(c, PKT_NACK_BAD_LENGTH); break; }
        memcpy(&p, c->payload, sizeof p);
        if ((p.from >= 64u && p.from != PKT_SQUARE_NONE) || (p.to >= 64u && p.to != PKT_SQUARE_NONE)) {
            nack(c, PKT_NACK_BAD_PARAM);
            break;
        }
        sim_cb.red = p.from < 64u ? 1ull << p.from : 0u;
        sim_cb.green = p.to < 64u ? 1ull << p.to : 0u;
        break;
    }
    case PKT_CMD_CLEAR_LEDS:
        sim_cb.red = sim_cb.green = 0u;
        break;
    case PKT_CMD_CALIBRATE:
        calibrate(c);
        break;
    case PKT_CMD_SET_CONFIG:
        if (c->len != sizeof(pkt_config_t)) { nack(c, PKT_NACK_BAD_LENGTH); break; }
        sim_cb.config = c->payload[0];
        break;
    case PKT_CMD_GET_SQUARE:
        square_info(c);
        break;
    default:
        nack(c, PKT_NACK_UNKNOWN_TYPE);
        break;
    }
}

/* ======================================================================== */
/* The link, as task_host.c                                                  */
/* ======================================================================== */
static void process_frame(const pkt_frame_t *rx)
{
    if (!pkt_valid(rx, PKT_SOF_HOST)) return;

    /* Delivery of our message: only an ACK after it has been fully sent once counts. */
    if (cur_valid && cur_sent > 0u && rx->ack == cur_seq) cur_valid = false;
    else if (cur_valid && tx_carries_cur && cur_sent < 255u) cur_sent++;

    /* A new command; our ACK advances only once it is taken. */
    if (rx->seq != PKT_SEQ_NONE && rx->seq != last_host_seq && !sim_cb.busy) {
        command(rx);
        last_host_seq = rx->seq;
    }
}

static void build_next(pkt_frame_t *tx)
{
    if (!cur_valid && out_count > 0u) {
        cur = out_q[out_head];
        out_head = (out_head + 1u) % SIM_QUEUE;
        out_count--;
        cur_valid = true;
        cur_seq = pkt_next_seq(cur_seq);
        cur_sent = 0u;
    }
    tx_carries_cur = cur_valid;
    if (cur_valid) {
        pkt_build(tx, PKT_SOF_BOARD, cur.type, cur_seq, last_host_seq, cur.payload, cur.len);
    } else {
        pkt_status_t st;
        status(&st);
        st.pending = (uint8_t)(out_count + sim_cb.extra_pending);
        pkt_build(tx, PKT_SOF_BOARD, PKT_MSG_STATUS, PKT_SEQ_NONE, last_host_seq, &st, sizeof st);
    }
}

void sim_cb_transfer(const uint8_t *mosi, uint8_t *miso)
{
    pkt_frame_t rx;
    transactions++;
    memcpy(miso, &armed, PKT_FRAME_LEN);                 /* prepared before this transaction */
    if (!sim_cb.link_ok) miso[PKT_FRAME_LEN - 1u] ^= 0x5Au;
    memcpy(&rx, mosi, sizeof rx);
    process_frame(&rx);                                  /* after chip select rises */
    build_next(&armed);
}

void sim_cb_reboot(void)
{
    sim_cb.nbind = 0u;
    sim_cb.just_booted = true;
    sim_cb.config = 0u;
    sim_cb.state_seq = 0u;
    sim_cb.red = sim_cb.green = 0u;
    out_head = out_count = 0u;
    cur_valid = tx_carries_cur = false;
    cur_seq = cur_sent = last_host_seq = 0u;
    build_next(&armed);
}

void sim_cb_init(void)
{
    memset(&sim_cb, 0, sizeof sim_cb);
    sim_cb.boards_present = 0xFFFFu;
    sim_cb.link_ok = true;
    transactions = 0u;
    sim_cb_reboot();
}

/* ======================================================================== */
/* Control commands                                                          */
/* ======================================================================== */
static int square_of(const char *s)                      /* "e2" -> 12, else -1 */
{
    if (s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return -1;
    return (s[1] - '1') * 8 + (s[0] - 'a');
}

static int piece_of(char c)                              /* PNBRQK white, pnbrqk black, else -1 */
{
    static const char white[] = "PNBRQK", black[] = "pnbrqk";
    for (int i = 0; i < 6; i++) {
        if (c == white[i]) return i + 1;
        if (c == black[i]) return (i + 1) | PKT_PIECE_BLACK;
    }
    return -1;
}

bool sim_cb_control(const char *line)
{
    char a[8], b[8], c;
    unsigned mask;
    int sq, to, p;
    uint8_t uid[SIM_UID_LEN], other[SIM_UID_LEN];
    if (strcmp(line, "start") == 0 || strcmp(line, "clear") == 0) {
        for (uint32_t i = 0; i < 64u; i++) {                 /* the set's own tags on their start squares */
            uint32_t t = 0;
            while (t < 32u && set_tags[t].square != i) t++;
            if (line[0] == 's' && t < 32u) set_square(i, set_tags[t].piece, set_tags[t].uid);
            else set_square(i, 0u, NULL);
        }
    } else if (sscanf(line, "lift %2s", a) == 1 && (sq = square_of(a)) >= 0) {
        set_square((uint32_t)sq, 0u, NULL);
    } else if (sscanf(line, "put %2s %c", a, &c) == 2 && (sq = square_of(a)) >= 0 && (p = piece_of(c)) > 0) {
        tag_for((uint8_t)p, uid);
        set_square((uint32_t)sq, (uint8_t)p, uid);
    } else if (sscanf(line, "move %4s", a) == 1 && strlen(a) == 4u && (sq = square_of(a)) >= 0 &&
               (to = square_of(a + 2)) >= 0 && sim_cb.piece[sq] != 0u) {
        uint8_t moving = sim_cb.piece[sq];
        memcpy(uid, sim_cb.uid[sq], SIM_UID_LEN);
        set_square((uint32_t)sq, 0u, NULL);              /* lifted, */
        set_square((uint32_t)to, moving, uid);           /* then put down over whatever stood there */
    } else if (sscanf(line, "swap %2s %2s", a, b) == 2 && (sq = square_of(a)) >= 0 && (to = square_of(b)) >= 0) {
        uint8_t first = sim_cb.piece[sq], second = sim_cb.piece[to];   /* the two pieces change places, tags and all */
        memcpy(uid, sim_cb.uid[sq], SIM_UID_LEN);
        memcpy(other, sim_cb.uid[to], SIM_UID_LEN);
        set_square((uint32_t)sq, second, other);
        set_square((uint32_t)to, first, uid);
    } else if (sscanf(line, "foreign %2s", a) == 1 && (sq = square_of(a)) >= 0) {
        made_up_uid(uid);                                /* a tag that is in no table */
        set_square((uint32_t)sq, PKT_PIECE_UNKNOWN, uid);
    } else if (sscanf(line, "boards %x", &mask) == 1) {
        sim_cb.boards_present = (uint16_t)mask;
    } else if (strcmp(line, "unbind") == 0) {
        sim_cb.nbind = 0u;
    } else if (strcmp(line, "reboot") == 0) {
        sim_cb_reboot();
    } else if (strcmp(line, "link 0") == 0 || strcmp(line, "link 1") == 0) {
        sim_cb.link_ok = line[5] == '1';
    } else {
        return false;
    }
    return true;
}

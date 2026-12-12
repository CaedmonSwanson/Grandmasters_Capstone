/*
 * play_board.inc - the chessboard and the input board's port, modelled for the game's
 * tests (tests/play_test.c, tests/play_run_test.c include it; it is not compiled alone).
 *
 * The game's commands go out through board_link to a pseudo-terminal standing in for
 * the input board's port; serve() reads them and answers as the chessboard does, with
 * @CB lines fed back to board_link, so the game runs exactly as on the real board but
 * with no hardware and no window. The includer defines CHECK, sq() and the start
 * position `start` first, and calls open_port() and load_tags() once.
 */

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"   /* each test uses its own part of the model */
/* ---- the chessboard: a model behind the input board's port ------------------------
 * serve() reads the game's commands from the pseudo-terminal and answers as the
 * chessboard does (software/chessboard: task_game.c; CALIBRATE as game_state.c
 * gs_calibrate). The model knows the tag on each square and the piece the chessboard
 * has bound to each tag. The tags are the real ones, read here on their own from
 * visual_lab/play/piece_tags.tsv, plus made-up ones that are not in it. */

#define TAGS 48
#define CLEAR 0x02                      /* CALIBRATE's flag: forget every binding first */
static struct {                         /* every tag of the tests */
    int count;
    uint8_t uid[TAGS][7];
    uint8_t is[TAGS];                   /* the piece the table says it is (0: not in the table) */
    int start[64];                      /* the tag of the piece that starts on each square, -1 */
} tags;
static struct {                         /* the chessboard */
    bool up;                            /* online: every change is reported (EVT_SQUARE) */
    int on[64];                         /* the tag on each square, -1: none */
    uint8_t bound[TAGS];                /* the piece bound to each tag, 0: none */
    uint16_t seq;
    int asks[64];                       /* GET_SQUARE requests, for each square */
    int calibrations;                   /* CALIBRATEs carried out, and the last one: */
    uint8_t calibrate[65];
    bool hold;                          /* GET_SQUARE answers wait for release() */
    int held[256], held_count;
    int swap_first[2];                  /* these squares swap tags just before the next CALIBRATE */
} cb;
static int pty = -1;                    /* the master side of the input board's port */
static struct { char text[16384]; size_t have; } in;   /* what the game sent, not yet served */

static double now = 100;
static void line(const char *text) { board_link_feed(text, strlen(text), now); board_link_feed("\n", 1, now); }

/* One chessboard message, as the input board passes it on: "@CB 85 0C01..." */
static void message(int type, const uint8_t *p, int n)
{
    char text[200];
    int k = snprintf(text, sizeof text, "@CB %02X ", type);
    for (int i = 0; i < n; i++) k += snprintf(text + k, sizeof text - k, "%02X", p[i]);
    line(text);
}

static uint8_t reading(int s)          /* what the chessboard reports on a square */
{
    int t = cb.on[s];
    return t < 0 ? EMPTY : cb.bound[t] ? cb.bound[t] : CHESSBOARD_UNKNOWN;
}

/* A tag put down on a square (-1: the square emptied); EVT_SQUARE while online */
static void put(int s, int t)
{
    int was = cb.on[s];
    cb.on[s] = t;
    uint8_t e[4] = { (uint8_t)s, (uint8_t)(t < 0 ? 0 : was < 0 ? 1 : 2), reading(s), 0 };
    if (cb.up) message(0x86, e, 4);
}
static int lift(const char *name) { int t = cb.on[sq(name)]; put(sq(name), -1); return t; }
static void place(const char *name, int t) { put(sq(name), t); }

static bool on_board(int t)
{
    for (int s = 0; s < 64; s++) if (cb.on[s] == t) return true;
    return false;
}
/* A tag of the table for this piece that is not on the board: its own start square's first */
static int free_tag(uint8_t piece, int square)
{
    int own = tags.start[square];
    if (own >= 0 && tags.is[own] == piece && !on_board(own)) return own;
    for (int t = 0; t < tags.count; t++) if (tags.is[t] == piece && !on_board(t)) return t;
    CHECK(false, "a free tag for piece %d", piece);
    return -1;
}
static int foreign_tag(void)            /* a new tag that is not in the table */
{
    int t = tags.count++;
    uint8_t uid[7] = { 0x04, 0xEE, 0x0F, 0x0F, 0x0F, 0x0F, (uint8_t)t };
    memcpy(tags.uid[t], uid, 7);
    tags.is[t] = 0;
    return t;
}
static int mistaken(void)               /* tags bound to a piece they are not */
{
    int n = 0;
    for (int t = 0; t < tags.count; t++) n += cb.bound[t] && cb.bound[t] != tags.is[t];
    return n;
}
static int asks(void)
{
    int n = 0;
    for (int s = 0; s < 64; s++) n += cb.asks[s];
    return n;
}

/* The board set up as `position`, the way a person does it: pieces taken off where
 * they do not belong, then the missing ones put down. */
static void arrange(const uint8_t position[64])
{
    for (int s = 0; s < 64; s++)
        if (cb.on[s] >= 0 && (position[s] == EMPTY || tags.is[cb.on[s]] != position[s])) put(s, -1);
    for (int s = 0; s < 64; s++)
        if (position[s] != EMPTY && cb.on[s] < 0) put(s, free_tag(position[s], s));
}

static void answer_square(int s)        /* RSP_SQUARE: square, status, piece, uid_len, uid[10], last_error */
{
    int t = cb.on[s];
    uint8_t p[15] = { (uint8_t)s, (uint8_t)(t >= 0), reading(s), (uint8_t)(t >= 0 ? 7 : 0) };
    if (t >= 0) memcpy(p + 4, tags.uid[t], 7);
    message(0x85, p, sizeof p);
}
static void release(void)               /* the held answers, as the board is now */
{
    cb.hold = false;
    for (int i = 0; i < cb.held_count; i++) answer_square(cb.held[i]);
    cb.held_count = 0;
}

/* CALIBRATE as gs_calibrate: CLEAR forgets every binding; a square that should be
 * empty but holds a tag is unexpected; 7 leaves the square alone; any other piece
 * binds the tag on the square to it (rebinding or adding; missing: no tag there). */
static void calibrate(const uint8_t *p, int n)
{
    CHECK(n == 65 && !(p[0] & 1), "tags are bound square by square, never by the standard position (flags %02X, %d bytes)", p[0], n);
    if (n != 65) return;
    if (cb.swap_first[0] >= 0) {        /* a person swaps two pieces just before it is carried out */
        int a = cb.swap_first[0], b = cb.swap_first[1], t = cb.on[a];
        cb.swap_first[0] = -1;
        put(a, cb.on[b]);
        put(b, t);
    }
    cb.calibrations++;
    memcpy(cb.calibrate, p, 65);
    if (p[0] & CLEAR) memset(cb.bound, 0, sizeof cb.bound);
    uint8_t r[20] = { 0 };
    uint64_t missing = 0, unexpected = 0;
    for (int s = 0; s < 64; s++) {
        uint8_t want = p[1 + s];
        int t = cb.on[s];
        if (want == EMPTY || (want & 7) == CHESSBOARD_UNKNOWN) {
            if (t >= 0 && want == EMPTY) unexpected |= 1ull << s;
            continue;
        }
        if (t < 0) { missing |= 1ull << s; continue; }
        if (cb.bound[t] && cb.bound[t] != want) r[1]++;
        cb.bound[t] = want;
        r[0]++;
    }
    cb.seq++;
    for (int i = 0; i < 8; i++) { r[2 + i] = (uint8_t)(missing >> 8 * i); r[10 + i] = (uint8_t)(unexpected >> 8 * i); }
    r[18] = (uint8_t)cb.seq;
    r[19] = (uint8_t)(cb.seq >> 8);
    message(0x84, r, sizeof r);
}

static void carry_out(const char *text)  /* one command line from the game: "CB 09 0C" */
{
    unsigned type;
    uint8_t p[72];
    int n = 0;
    if (sscanf(text, "CB %2x", &type) != 1) return;      /* SEG, LAMP: the input board's own */
    for (const char *h = strlen(text) > 6 ? text + 6 : ""; n < 72 && sscanf(h, "%2hhx", &p[n]) == 1; h += 2) n++;
    if (type == 0x02) {                                    /* GET_BOARD */
        uint8_t b[67] = { (uint8_t)cb.seq, (uint8_t)(cb.seq >> 8), 0 };
        for (int s = 0; s < 64; s++) b[3 + s] = reading(s);
        message(0x82, b, sizeof b);
    } else if (type == 0x09 && n == 1 && p[0] < 64) {      /* GET_SQUARE */
        cb.asks[p[0]]++;
        if (cb.hold && cb.held_count < 256) cb.held[cb.held_count++] = p[0];
        else answer_square(p[0]);
    } else if (type == 0x06) calibrate(p, n);
}

/* Every line the game sent to the input board, while a test records them ("SEG 30.00\nLAMP 2\n"). */
static struct { bool on; char text[16384]; } sent;
static void record_sent(const char *text)
{
    size_t n = strlen(sent.text);
    if (sent.on && n + strlen(text) + 2 < sizeof sent.text) snprintf(sent.text + n, sizeof sent.text - n, "%s\n", text);
}
static int count_sent(const char *text)
{
    int count = 0;
    for (const char *p = sent.text; (p = strstr(p, text)); p++) count++;
    return count;
}

static void serve(void)                 /* every command the game sent, answered */
{
    ssize_t got;
    while (in.have < sizeof in.text - 1 && (got = read(pty, in.text + in.have, sizeof in.text - 1 - in.have)) > 0) in.have += (size_t)got;
    char *from = in.text, *end;
    while ((end = memchr(from, '\n', (size_t)(in.text + in.have - from)))) {
        *end = 0;
        record_sent(from);
        carry_out(from);
        from = end + 1;
    }
    in.have -= (size_t)(from - in.text);
    memmove(in.text, from, in.have);
}

/* The game's frame: play_update, or what a test puts in its place (play_run_test.c runs
 * play_run_frame). Then every command it sent is answered. */
static void (*game_frame)(double now) = play_update;
static void step(double seconds) { now += seconds; game_frame(now); serve(); }
static void settle(double seconds) { for (double t = 0; t < seconds; t += 0.02) step(0.02); }

/* A fresh start: the port opened again, the game reset, a chessboard with nothing
 * bound and these pieces on it, not online yet. */
static void begin(const uint8_t position[64])
{
    board_link_reset();
    board_link_poll(now);                       /* opens the port: the pseudo-terminal */
    now += 0.6;                                 /* past the half second it ignores input after opening */
    char drop[512];
    while (read(pty, drop, sizeof drop) > 0) {}
    in.have = 0;
    play_init();
    memset(&cb, 0, sizeof cb);
    memset(cb.on, -1, sizeof cb.on);
    cb.swap_first[0] = cb.swap_first[1] = -1;
    arrange(position);
}
static void come_online(void)                   /* the chessboard comes online, just booted */
{
    cb.up = true;
    line("@CBLINK 1");
    line("@CB 80 82000000FFFF00000000FFFFFFFFFFFF");      /* STATUS: just booted, every reader works */
    step(0.02);
}
static void begin_online(const uint8_t position[64]) { begin(position); come_online(); settle(1); }

static void move_on_board(const char *from, const char *to)    /* lifted, then put down over whatever stood there */
{
    int t = lift(from);
    place(to, t);
    step(0.02);
}
static void press_go(void) { line("@BTN 123 S900 1"); line("@BTN 124 S900 0"); step(0.02); }

static bool open_port(void)
{
    pty = posix_openpt(O_RDWR | O_NOCTTY);
    if (pty < 0 || grantpt(pty) || unlockpt(pty) || !ptsname(pty)) return false;
    fcntl(pty, F_SETFL, fcntl(pty, F_GETFL) | O_NONBLOCK);
    setenv("LAB_BOARD_PORT", ptsname(pty), 1);
    return true;
}

/* The real table, read here on its own: UID, piece code, name, start square */
static void load_tags(void)
{
    for (int s = 0; s < 64; s++) tags.start[s] = -1;
    FILE *f = fopen("visual_lab/play/piece_tags.tsv", "r");
    char text[256], uid[32], name[64], square[8];
    int code;
    while (f && tags.count < 32 && fgets(text, sizeof text, f)) {
        if (text[0] == '#' || sscanf(text, "%31[0-9A-Fa-f]\t%d\t%63[^\t]\t%7s", uid, &code, name, square) != 4 || strlen(uid) != 14) continue;
        for (int i = 0; i < 7; i++) sscanf(uid + 2 * i, "%2hhx", &tags.uid[tags.count][i]);
        tags.is[tags.count] = (uint8_t)code;
        tags.start[sq(square)] = tags.count++;
    }
    if (f) fclose(f);
}

#pragma GCC diagnostic pop

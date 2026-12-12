/*
 * second_feed.c - a test master for the second display: the Pi 5's side of the link, without
 * the Pi 5 program (second.md section 4, test 5; LANES.md, lane second-main).
 *
 * It starts the link's master (visual_lab/link) on one address with no discovery beacons, waits
 * until a second display has connected and drawn its first frame, and then publishes snapshots
 * 70 times a second the way the talk does: the SECOND section names what the display shows (the
 * visitor's game, the test card companion, or the old timeline view of the live input board),
 * with the slide's clock, and the PLAY section carries a visitor's game, the talk's hold on the
 * visitor's clock included (the paused script walks a take-over through the old view of every
 * window slide while that clock is held). A script walks through views on a fixed timetable
 * counted from the moment the display is ready and then stops the master, so that the display's
 * offline notice shows too; a hold keeps one picture up, for timing a view on the Pi 3B+
 * (LAB_FRAME_TIMING=1).
 *
 * Everything it sends is TEST DATA, filled in by hand: the bot is called TEST FEED, the positions
 * are a common opening (1. e4 e5 2. Nf3 Nc6 3. Bb5 a6) and a short mate, the clocks and the
 * search's counters are made up so that the picture moves like a real game. Nothing it shows is a
 * measurement. No raylib and no window: both projects build it (the Pi 5's for the Mac's checks,
 * the Pi 3B+'s for runs on that Pi).
 *
 *   build/second_feed --script NAME | --hold NAME [--port N] [--bind HOST] [--seconds S] [--wait S]
 *   build/second_feed --refuse [--port N] [--seconds S]   refuse the display as the Pi 5 refuses one that is not on
 *                                                         its Ethernet cable (the display's link screen says so)
 *   build/second_feed --list
 */
#define _POSIX_C_SOURCE 200809L
#include "../../link/link.h"
#include "../../talk/talk_companions.h"

#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FEED_HZ 70                  /* the Pi 5's frame rate: one snapshot a frame */
#define DEFAULT_PORT 47331          /* never the Pis' 45353 or the Mac show's 45363 */
#define DEFAULT_HOLD_SECONDS 600   /* longer than a run of tools/deploy.sh (300 s), which stops the feed itself */
#define DEFAULT_WAIT_SECONDS 60     /* for a display to connect and draw its first frame */
#define CLOCK_START (30 * 60 - 78.6)   /* the visitor's 30 minutes, a little used */
#define INPUT_SYSTEM_SECONDS 27.0   /* the live input board's view: SYSTEM 22 to 36 s (system_timeline.h) */

/* ---- what the display is told to show ------------------------------------------------------ */

enum { SHOW_PLAYER, SHOW_TESTCARD, SHOW_INPUT, SHOW_OLD };         /* SECOND: PLAYER, PAGE 255, TIMELINE, TIMELINE */
enum { GAME_SETUP, GAME_YOUR_MOVE, GAME_PRESS_GO, GAME_THINKING, GAME_BOT_MOVE, GAME_AFTER_A6,
       GAME_OVER, GAME_ONE_MOMENT,
       GAME_NONE };   /* no PLAY section at all: the talk before its game lanes (the display's no-game card) */
static const char *const show_words[] = { "the visitor's game", "the test card (page companion 255)",
                                          "the live input board (the timeline at SYSTEM 27 s)",
                                          "an old view of the timeline (a window slide's take-over)" };
static const char *const game_words[] = { "set-up", "your move", "a legal move on the board", "the bot thinking",
                                          "the bot's move", "your move after a6", "the visitor won",
                                          "ONE MOMENT (the board borrowed)", "no game: no PLAY section" };
/* What the display says it draws (its STATUS, LINK_SHOWN_*), for the log the checks read. */
static const char *const shown_words[] = { "link", "player", "timeline", "page", "interlude", "test", "explorer" };

typedef struct {
    double at;          /* seconds after the display is ready */
    int show, game;     /* SHOW_*, GAME_* */
    int held;           /* PLAY_HELD_*: the talk holds the visitor's clock */
    const char *slide;  /* the slide's id; a new id (or a new view) starts a new epoch */
} Step;
/* SHOW_OLD: the old view each slide's take-over shows, as the timeline's phase and second (a held
 * frame inside the slide's window, talk_deck.c); a slide not listed shows the control board's. */
static const struct { const char *slide; int phase; double time; } old_views[] = {
    { "feed_ctrl_board", LAB_PHASE_SYSTEM, 15 }, { "feed_input_live", LAB_PHASE_SYSTEM, 29 },
    { "feed_power_board", LAB_PHASE_SYSTEM, 44 }, { "feed_vga_adapter", LAB_PHASE_SYSTEM, 104 },
    { "feed_ctrl_scan", LAB_PHASE_SCAN, 12 }, { "feed_rfid_board", LAB_PHASE_RFID, 44 } };
typedef struct { const char *name, *about; Step steps[8]; int count; double end; } Script;

/* end > 0: the master stops then. Holds (end 0) run until --seconds. */
static const Script scripts[] = {
    { "takeover", "second.md test 5: game, test card, game (GAME RESUMED), input board, game, then the master stops",
      { { 0, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" },
        { 4, SHOW_TESTCARD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_testcard" },
        { 8, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" },
        { 12, SHOW_INPUT, GAME_YOUR_MOVE, PLAY_HELD_INPUT_SLIDE, "feed_input" },
        { 16, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_after" } }, 5, 20 },
    { "held", "the game back while the input board slide still holds the clock: no card until it runs",
      { { 0, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" },
        { 4, SHOW_INPUT, GAME_ONE_MOMENT, PLAY_HELD_INPUT_SLIDE, "feed_input" },
        { 8, SHOW_PLAYER, GAME_ONE_MOMENT, PLAY_HELD_INPUT_SLIDE, "feed_input" },
        { 12, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_after" } }, 4, 18 },
    { "offline", "the game, then the master stops: MAIN COMPUTER NOT ANSWERING",
      { { 0, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" } }, 1, 4 },
    { "paused", "a take-over through the window slides' old views while the visitor's clock is held",
      { { 0, SHOW_OLD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_ctrl_board" },
        { 3, SHOW_OLD, GAME_ONE_MOMENT, PLAY_HELD_INPUT_SLIDE, "feed_input_live" },
        { 6, SHOW_OLD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_power_board" },
        { 9, SHOW_OLD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_vga_adapter" },
        { 12, SHOW_OLD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_ctrl_scan" },
        { 15, SHOW_OLD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_rfid_board" },
        { 18, SHOW_OLD, GAME_NONE, PLAY_HELD_NO, "feed_no_game" } }, 7, 22 },
    { "nogame", "the talk with no game (no PLAY section), then the master stops",
      { { 0, SHOW_PLAYER, GAME_NONE, PLAY_HELD_NO, "feed_nogame" } }, 1, 4 },
    { "player", "the visitor's game moving: set-up, a move, the bot thinking and its move",
      { { 0, SHOW_PLAYER, GAME_SETUP, PLAY_HELD_NO, "feed_game" },
        { 3, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" },
        { 6, SHOW_PLAYER, GAME_PRESS_GO, PLAY_HELD_NO, "feed_game" },
        { 8, SHOW_PLAYER, GAME_THINKING, PLAY_HELD_NO, "feed_game" },
        { 12, SHOW_PLAYER, GAME_BOT_MOVE, PLAY_HELD_NO, "feed_game" },
        { 15, SHOW_PLAYER, GAME_AFTER_A6, PLAY_HELD_NO, "feed_game" } }, 6, 20 },
    /* holds */
    { "setup", "before a game: the start position stands", { { 0, SHOW_PLAYER, GAME_SETUP, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "your_move", "the visitor to move, the clock running", { { 0, SHOW_PLAYER, GAME_YOUR_MOVE, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "press_go", "a legal move stands on the board", { { 0, SHOW_PLAYER, GAME_PRESS_GO, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "bot_thinking", "the bot searching: countdown and counters running (D1's player view timing)",
      { { 0, SHOW_PLAYER, GAME_THINKING, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "bot_move", "the bot's move in red lights", { { 0, SHOW_PLAYER, GAME_BOT_MOVE, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "over", "the visitor won", { { 0, SHOW_PLAYER, GAME_OVER, PLAY_HELD_NO, "feed_game" } }, 1, 0 },
    { "one_moment", "the game while a slide borrows the input board",
      { { 0, SHOW_PLAYER, GAME_ONE_MOMENT, PLAY_HELD_INPUT_SLIDE, "feed_input" } }, 1, 0 },
    { "testcard", "the test card companion, its clock running", { { 0, SHOW_TESTCARD, GAME_YOUR_MOVE, PLAY_HELD_TAKEOVER, "feed_testcard" } }, 1, 0 },
    { "input", "the old view of the live input board (no board on a feed)",
      { { 0, SHOW_INPUT, GAME_ONE_MOMENT, PLAY_HELD_INPUT_SLIDE, "feed_input" } }, 1, 0 },
};
enum { SCRIPTS = sizeof scripts / sizeof scripts[0] };

/* ---- the visitor's game (TEST DATA) ---------------------------------------------------------- */

/* The text is read as unsigned bytes, so the code is the same where plain char is signed (this Mac)
 * and where it is not (the Pis; tools/linux_check). */
static void board_from(const char *placement, uint8_t board[64])   /* FEN piece placement, rank 8 first */
{
    memset(board, 0, 64);
    int rank = 7, file = 0;
    for (const unsigned char *p = (const unsigned char *)placement; *p && *p != ' '; p++) {
        if (*p == '/') { rank--; file = 0; }
        else if (*p >= '1' && *p <= '8') file += *p - '0';
        else {
            const char *types = "pnbrqk", *found = strchr(types, *p | 32);
            if (found && rank >= 0 && file < 8) board[rank * 8 + file] = (uint8_t)((found - types + 1) | ((*p & 32) ? 8 : 0));
            file++;
        }
    }
}
static int sq(const char *name)
{
    const unsigned char *n = (const unsigned char *)name;
    return (n[0] - 'a') + (n[1] - '1') * 8;
}
static uint64_t bits(const char *squares)                         /* "a7 a6" */
{
    uint64_t mask = 0;
    for (const char *p = squares; p[0] && p[1]; p += p[2] ? 3 : 2) mask |= 1ull << sq(p);
    return mask;
}

static void base(PlayView *v, int phase, const char *placement, const char *title, const char *detail)
{
    memset(v, 0, sizeof *v);
    v->phase = phase;
    v->options = (PlayOptions){ PLAY_WHITE, 30, 10, 0, 0 };
    board_from(placement, v->board);
    v->sensed = ~0ull;
    v->last_from = v->last_to = -1;
    snprintf(v->title, sizeof v->title, "%s", title);
    snprintf(v->detail, sizeof v->detail, "%s", detail);
    v->timed = 1;
    v->input_board = v->chessboard_online = 1;
    v->squares_sensed = 64;
    v->game_id = 1;
    v->side_to_move = PLAY_WHITE;
    snprintf(v->bot_name, sizeof v->bot_name, "TEST FEED");
    snprintf(v->bot_function, sizeof v->bot_function, "second_feed.c (test data)");
    v->bot_depth_cap = 10;
}
/* The bot's last finished search, as the view shows it (made-up numbers). */
static void searched(PlayView *v, int cp, int depth, uint64_t nodes, uint64_t tt_hits, double used, const char *line)
{
    v->eval_source = PLAY_EVAL_SEARCH;
    v->eval_cp = cp;
    v->eval_depth = depth;
    v->bot_depth = depth;
    v->bot_nodes = nodes;
    v->bot_tt_hits = tt_hits;
    v->bot_used = used;
    v->bot_nps = nodes / used;
    snprintf(v->bot_line, sizeof v->bot_line, "%s", line);
}

static const char *const start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR";
static const char *const after_nc6 = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R";   /* 1. e4 e5 2. Nf3 Nc6 */
static const char *const after_bb5 = "r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R";  /* ... 3. Bb5 */
static const char *const after_a6 = "r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R";  /* ... 3... a6 */
static const char *const mated = "r1bqkb1r/pppp1Qpp/2n2n2/4p3/2B1P3/8/PPPP1PPP/RNB1K1NR";     /* 4. Qxf7# */

/* The game in step `game`, `in_step` seconds after the step began; clock: the visitor's seconds left. */
static void fill_game(PlayView *v, int game, double in_step, double clock, int held)
{
    switch (game) {
    case GAME_SETUP:
        base(v, PLAY_SETUP, start, "PRESS GO", "The pieces are set. Press GO (the right-hand button) to start. You play White.");
        v->can_start = 1;
        v->game_id = 0;
        v->eval_source = PLAY_EVAL_STATIC;
        break;
    case GAME_YOUR_MOVE: case GAME_PRESS_GO: case GAME_ONE_MOMENT:
        base(v, PLAY_YOUR_TURN, after_nc6, "YOUR MOVE", "Lift a piece and put it down on its new square. Then press GO.");
        v->last_from = sq("b8");
        v->last_to = sq("c6");
        v->move_count = 4;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6");
        searched(v, 35, 8, 1204331, 88412, 9.84, "Nc6 Bb5 a6 Ba4 Nf6 O-O Be7 Re1");
        if (game == GAME_PRESS_GO) {
            v->green = bits("f1 e2 d3 c4 b5");
            v->lamps = 2;
            snprintf(v->title, sizeof v->title, "PRESS GO");
            snprintf(v->detail, sizeof v->detail, "Press GO to play Bf1-b5. Or put the piece back and move another.");
        } else if (game == GAME_ONE_MOMENT) {   /* the words while a slide borrows the input board (CONTRACT.md 5.9) */
            snprintf(v->title, sizeof v->title, "ONE MOMENT");
            snprintf(v->detail, sizeof v->detail, "The presenter is using the input board. GO works again after this slide.");
        }
        break;
    case GAME_THINKING: {
        base(v, PLAY_BOT_THINKING, after_bb5, "BOT THINKING", "The bot is choosing its move.");
        v->last_from = sq("f1");
        v->last_to = sq("b5");
        v->move_count = 5;
        v->side_to_move = PLAY_BLACK;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Bb5");
        searched(v, 41, 7, 402118, 31007, 9.84, "a6 Ba4 Nf6 O-O Be7 Re1 b5");
        double thinking = fmod(in_step, v->options.bot_seconds);   /* a hold starts the search again every 10 s */
        v->bot_left = v->options.bot_seconds - thinking;
        v->bot_working = 8;
        v->bot_nodes = 402118 + (uint64_t)(thinking * 143000);
        v->bot_nps = 143000;
        break;
    }
    case GAME_BOT_MOVE: case GAME_AFTER_A6:
        base(v, PLAY_BOT_MOVE, after_a6, "MAKE THE BOT'S MOVE", "The bot plays a7-a6. Move its piece for it: follow the red lights.");
        v->last_from = sq("a7");
        v->last_to = sq("a6");
        v->move_count = 6;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6");
        searched(v, 38, 9, 3912044, 402193, 10.01, "a6 Ba4 Nf6 O-O Be7 Re1 b5 Bb3 d6");
        if (game == GAME_BOT_MOVE) v->red = bits("a7 a6");
        else {
            v->phase = PLAY_YOUR_TURN;
            snprintf(v->title, sizeof v->title, "YOUR MOVE");
            snprintf(v->detail, sizeof v->detail, "Lift a piece and put it down on its new square. Then press GO.");
        }
        break;
    case GAME_OVER:
        base(v, PLAY_OVER, mated, "YOU WIN", "Checkmate. Press GO for a new game.");
        v->last_from = sq("h5");
        v->last_to = sq("f7");
        v->move_count = 7;
        v->result = PLAY_RESULT_PLAYER;
        v->in_check = 1;
        v->side_to_move = PLAY_BLACK;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Bc4 Nc6 3. Qh5 Nf6 4. Qxf7#");
        v->taken[PLAY_WHITE][0] = 1 | 8;       /* White took a black pawn */
        searched(v, -310, 6, 88120, 9021, 1.02, "Nf6 Qxf7#");
        break;
    }
    v->clock = clock;
    v->held = (uint8_t)held;
}

/* ---- the snapshot ------------------------------------------------------------------------------ */

static void ascii_start(char cells[64])   /* presentation.h's board cells: a1 first, ' ' empty */
{
    memcpy(cells, "RNBQKBNRPPPPPPPP", 16);
    memset(cells + 16, ' ', 32);
    memcpy(cells + 48, "pppppppprnbqkbnr", 16);
}

typedef struct {
    int step;                 /* the step on the wire now */
    uint32_t epoch;
    uint64_t slide_base_us;   /* when the current slide started */
    double clock;             /* the visitor's seconds left */
} Feed;

/* The slide's number in the script: its first appearance among the steps. */
static void slide_place(const Script *s, const char *id, int *slide, int *slides)
{
    *slide = -1;
    *slides = 0;
    for (int i = 0; i < s->count; i++) {
        bool seen = false;
        for (int j = 0; j < i; j++) seen |= !strcmp(s->steps[j].slide, s->steps[i].slide);
        if (seen) continue;
        if (!strcmp(s->steps[i].slide, id)) *slide = *slides;
        (*slides)++;
    }
}

static void fill_snapshot(LabSnapshot *snap, const Script *s, const Feed *f, double in_step, bool hold)
{
    const Step *step = &s->steps[f->step];
    memset(snap, 0, sizeof *snap);
    snap->version = LAB_SNAPSHOT_VERSION;
    snap->manual_layer = -1;
    snap->inspected_board = -1;
    snap->tree_duration = LAB_TREE_SECONDS;
    ascii_start(snap->root_board);
    ascii_start(snap->board);
    ascii_start(snap->final_board);
    snap->live_board.value = -1;   /* LAB_BOARD_ABSENT: a feed has no input board */
    if (step->show == SHOW_INPUT) {
        /* The live input board slide is a running window of the SYSTEM phase (here from 27 s on, never
         * past the stage's end at 36 s); a hold stands still at 27 s. */
        double t = INPUT_SYSTEM_SECONDS + (hold ? 0 : fmin(in_step, 8));
        snap->phase = LAB_PHASE_SYSTEM;
        snap->phase_time = t;
        snap->time = LAB_TREE_SECONDS + LAB_RFID_SECONDS + LAB_SCAN_SECONDS + t;
        snap->playback_rate = hold ? 0 : 1;
        snap->scan_index = 64;
    }
    if (step->show == SHOW_OLD) {
        /* A window slide's old view, as its take-over shows it on a held frame. */
        static const double phase_start[] = { 0, LAB_TREE_SECONDS, LAB_TREE_SECONDS + LAB_RFID_SECONDS,
                                              LAB_TREE_SECONDS + LAB_RFID_SECONDS + LAB_SCAN_SECONDS };
        int phase = LAB_PHASE_SYSTEM;
        double t = 15;
        for (size_t i = 0; i < sizeof old_views / sizeof old_views[0]; i++)
            if (!strcmp(old_views[i].slide, step->slide)) { phase = old_views[i].phase; t = old_views[i].time; }
        snap->phase = phase;
        snap->phase_time = t;
        snap->time = phase_start[phase] + t;
        snap->playback_rate = 0;
        snap->scan_index = phase == LAB_PHASE_SYSTEM ? 64 : 0;
    }
    if (step->game != GAME_NONE) {
        snap->play_mode = 1;
        fill_game(&snap->play, step->game, in_step, f->clock, step->held);
    }
    LabSecond *g = &snap->second;
    g->view = step->show == SHOW_TESTCARD ? LAB_SECOND_PAGE
            : step->show == SHOW_INPUT || step->show == SHOW_OLD ? LAB_SECOND_TIMELINE : LAB_SECOND_PLAYER;
    g->companion = step->show == SHOW_TESTCARD ? TALK_COMPANION_TESTCARD : 0;
    g->epoch = f->epoch;
    g->base_us = f->slide_base_us;   /* the slide's clock counts from the slide's start and runs */
    g->base_seconds = 0;
    g->rate = 1;
    slide_place(s, step->slide, &g->slide, &g->slides);
    snprintf(g->slide_id, sizeof g->slide_id, "%s", step->slide);
}

/* ---- the run ---------------------------------------------------------------------------------- */

static volatile sig_atomic_t stop_now;
static void on_signal(int number) { (void)number; stop_now = 1; }

static double now_seconds(void) { return link_now_us() / 1e6; }
static void sleep_seconds(double s)
{
    if (s <= 0) return;
    struct timespec t = { (time_t)s, (long)((s - floor(s)) * 1e9) };
    nanosleep(&t, NULL);
}

static void usage(void)
{
    printf("build/second_feed --script NAME | --hold NAME | --refuse [--port N] [--bind HOST] [--seconds S] [--wait S]\n"
           "  A test master for the second display: the link's master on HOST (default 127.0.0.1), port N\n"
           "  (default %d), no discovery beacons; snapshots %d times a second once a display is ready.\n"
           "  --seconds S  stop S seconds after the display is ready (default: the script's end; a hold: %d)\n"
           "  --wait S     give up when no display is ready after S seconds (default %d; status 1)\n"
           "  --refuse     refuse every display as the Pi 5 refuses one that is not on its Ethernet cable\n"
           "  --list       the scripts and holds\n"
           "  The display: phase2_secondary --master HOST --port N (or a link file with master, port and\n"
           "  discovery = no). Everything sent is test data (second_feed.c says what).\n",
           DEFAULT_PORT, FEED_HZ, DEFAULT_HOLD_SECONDS, DEFAULT_WAIT_SECONDS);
}

static void list(void)
{
    for (int i = 0; i < SCRIPTS; i++) {
        const Script *s = &scripts[i];
        printf("%-7s %-13s %s", s->end > 0 ? "script" : "hold", s->name, s->about);
        if (s->end > 0) printf(" (%.0f s)", s->end);
        printf("\n");
        for (int j = 0; s->end > 0 && j < s->count; j++)
            printf("          %5.1f s  %s (%s), slide %s, clock %s\n", s->steps[j].at, show_words[s->steps[j].show],
                   game_words[s->steps[j].game], s->steps[j].slide,
                   s->steps[j].held == PLAY_HELD_NO ? "running" : s->steps[j].held == PLAY_HELD_TAKEOVER ? "held (take-over)" : "held (input slide)");
    }
}

static const Script *find_script(const char *name, bool hold)
{
    for (int i = 0; i < SCRIPTS; i++)
        if (!strcmp(scripts[i].name, name) && (scripts[i].end > 0) == !hold) return &scripts[i];
    return NULL;
}

int main(int argc, char **argv)
{
    const char *bind = "127.0.0.1", *name = NULL;
    int port = DEFAULT_PORT;
    bool hold = false, refuse = false;
    double seconds = 0, wait = DEFAULT_WAIT_SECONDS;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help")) { usage(); return 0; }
        if (!strcmp(argv[i], "--list")) { list(); return 0; }
        if (!strcmp(argv[i], "--refuse")) { refuse = true; continue; }
        if (i + 1 >= argc) { fprintf(stderr, "second_feed: %s needs a value\n", argv[i]); return 2; }
        const char *key = argv[i], *value = argv[++i];
        if (!strcmp(key, "--script")) { name = value; hold = false; }
        else if (!strcmp(key, "--hold")) { name = value; hold = true; }
        else if (!strcmp(key, "--port")) port = atoi(value);
        else if (!strcmp(key, "--bind")) bind = value;
        else if (!strcmp(key, "--seconds")) seconds = atof(value);
        else if (!strcmp(key, "--wait")) wait = atof(value);
        else { fprintf(stderr, "second_feed: unknown option %s\n", key); return 2; }
    }
    if (refuse && !name) { name = "your_move"; hold = true; }   /* what it would send: nothing is sent */
    const Script *script = name ? find_script(name, hold) : NULL;
    if (!script) {
        fprintf(stderr, "second_feed: %s\n", name ? "no such script or hold (--list)" : "--script NAME or --hold NAME (--list)");
        return 2;
    }
    if (port <= 0 || port > 65535 || !(seconds >= 0) || !(wait > 0)) { fprintf(stderr, "second_feed: invalid options\n"); return 2; }
    double run_for = seconds > 0 ? seconds : script->end > 0 ? script->end : DEFAULT_HOLD_SECONDS;

    LinkConfig config;
    link_config_defaults(&config, LINK_ROLE_PRIMARY);
    config.port = port;
    config.discovery = false;   /* no beacons from a test */
    snprintf(config.bind_host, sizeof config.bind_host, "%s", bind);
    snprintf(config.build, sizeof config.build, "second_feed %s", __DATE__);
    if (refuse) {
        /* The Pi 5's own range (config/link.conf allow = 10.45.3.0/24) without the exemption every link file
         * gives this machine's loopback: a display on 127.0.0.1 is then told it is not on the cable. */
        link_allow_parse("10.45.3.0/24", &config.allow);
        config.allow.loopback = false;
    }
    if (!link_master_start(&config)) { fprintf(stderr, "second_feed: the master could not listen on %s:%d\n", bind, port); return 1; }
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    if (refuse) printf("second_feed: refusing every display on %s:%d as the Pi 5 refuses one off its cable\n", bind, port);
    else printf("second_feed: %s %s on %s:%d: %s. Waiting for a display.\n", hold ? "hold" : "script", script->name, bind, port,
                script->about);

    static LabSnapshot snap;
    Feed feed = { .step = 0, .epoch = 1, .slide_base_us = link_now_us(), .clock = CLOCK_START };
    double started = now_seconds(), ready_at = -1, last = started;
    int status = 0, reported = LINK_SHOWN_LINK;   /* the view the display's STATUS named last */
    while (!stop_now) {
        double now = now_seconds();
        LinkInfo info;
        link_master_info(&info);
        if (refuse) {   /* nothing to send: the master refuses every display; wait out the time */
            if (now - started >= (seconds > 0 ? seconds : 20)) break;
            sleep_seconds(0.1);
            continue;
        }
        if (ready_at < 0) {
            if (info.phase == LINK_UP && info.peer_ready) {
                ready_at = now;
                feed.slide_base_us = link_now_us();
                printf("second_feed: display ready (%s); the script's clock starts\n", info.peer_host[0] ? info.peer_host : "?");
                printf("second_feed: %5.1f s: %s (%s), slide %s, epoch %u\n", 0.0, show_words[script->steps[0].show],
                       game_words[script->steps[0].game], script->steps[0].slide, (unsigned)feed.epoch);
            } else if (now - started > wait) {
                fprintf(stderr, "second_feed: no display was ready within %.0f s\n", wait);
                status = 1;
                break;
            }
        }
        double t = ready_at < 0 ? 0 : now - ready_at;
        if (ready_at >= 0 && t >= run_for) {
            printf("second_feed: %5.1f s: the master stops%s\n", t, script->end > 0 ? " (the display shows its offline notice)" : "");
            break;
        }
        /* The step for this moment; a new slide or a new view is a new epoch with its own clock. */
        int step = feed.step;
        while (step + 1 < script->count && t >= script->steps[step + 1].at) step++;
        if (step != feed.step) {
            const Step *a = &script->steps[feed.step], *b = &script->steps[step];
            bool new_slide = strcmp(a->slide, b->slide) != 0;
            if (new_slide || a->show != b->show) {
                feed.epoch++;
                if (new_slide) feed.slide_base_us = link_now_us();
            }
            feed.step = step;
            printf("second_feed: %5.1f s: %s (%s), slide %s, epoch %u, the visitor's clock %s\n", t, show_words[b->show],
                   game_words[b->game], b->slide, (unsigned)feed.epoch, b->held == PLAY_HELD_NO ? "running" : "held");
        }
        const Step *now_step = &script->steps[feed.step];
        /* The display tells what it draws in its STATUS, at once when that changes (secondary_main.c). */
        if (info.phase == LINK_UP && info.peer.view != reported) {
            reported = info.peer.view;
            const char *word = reported < (int)(sizeof shown_words / sizeof shown_words[0]) ? shown_words[reported] : "?";
            if (ready_at >= 0) printf("second_feed: %5.1f s: the display reports %s, %.0f ms after the step began\n", t, word,
                                      (t - now_step->at) * 1000);
            else printf("second_feed: the display reports %s, before the script's clock starts\n", word);
        }
        /* The visitor's clock runs on the visitor's turn while the talk does not hold it. */
        if (ready_at >= 0 && now_step->held == PLAY_HELD_NO &&
            (now_step->game == GAME_YOUR_MOVE || now_step->game == GAME_PRESS_GO || now_step->game == GAME_AFTER_A6))
            feed.clock = fmax(0, feed.clock - (now - last));
        last = now;
        fill_snapshot(&snap, script, &feed, t - now_step->at, script->end <= 0);
        link_master_publish(&snap, 0, -1);
        /* A display in the talk sends nothing back; drain whatever an older one sends. */
        link_master_commands(&snap);
        LinkInput input[8];
        while (link_master_take_input(input, 8) > 0) {}
        char setting[256];
        while (link_master_take_setting(setting, sizeof setting)) {}
        sleep_seconds(1.0 / FEED_HZ - (now_seconds() - now));
    }
    LinkInfo info;
    link_master_info(&info);
    printf("second_feed: %u STATE messages sent, %u too large, display %s\n", info.states, info.oversize,
           info.phase == LINK_UP ? "still linked" : "not linked");
    link_master_stop();
    return status;
}

/* The visitor's game as the talk runs it (visual_lab/play/play_run.c), with the real search
 * worker and no window: the set-up by the dial and the left-hand button (script lines); GO starts
 * a game, a move and GO, the bot's numbers arriving while it
 * thinks and counting up between depths, its search tree while it thinks (none after), its move
 * in red and its time in the game, the worker gone; the two holds of
 * the talk (a take-over stops the clock; the live input board slide borrows the board and GO
 * waits); a script line; the game kept on disk, and a second start that takes it up again. The chessboard is play_test.c's model behind a pseudo-terminal
 * (play_board.inc), the frames run on the real clock at about 200 a second, and the longest
 * frame call is printed (target 1 ms: LANES.md 1.1, a time limit on a shared machine; the
 * bound here is 10 ms, LAB_PLAY_RUN_STRICT=1 asks for the target). Needs
 * build/live_game_worker; run from the project folder: make check_play_run (about 10 s). */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/play/play_run.h"
#include "../visual_lab/play/play_game.h"
#include "../visual_lab/play/play_bots.h"
#include "../visual_lab/play/play_rules.h"
#include "../visual_lab/play/play_position.h"
#include "../visual_lab/play/chessboard.h"
#include "../visual_lab/play/piece_tags.h"
#include "../visual_lab/play/bot_search.h"
#include "../visual_lab/board_io/board_link.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static int sq(const char *name) { return (name[0] - 'a') + (name[1] - '1') * 8; }
static uint8_t start[64];

#include "play_board.inc"

/* ---- frames on the real clock ---------------------------------------------------------- */

static double clock_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static PlayRunHold holds;
static double worst_frame, offset;          /* the longest play_run_frame; the model's clock minus the real one */

static void run_frame(double at)
{
    double a = clock_now();
    play_run_frame(at, holds);
    double took = clock_now() - a;
    if (took > worst_frame) worst_frame = took;
}

/* Frames at about 200 a second for `seconds` of real time, or until done() says so. */
static void run(double seconds, bool (*done)(void))
{
    double end = clock_now() + seconds;
    while (clock_now() < end && !(done && done())) {
        struct timespec pause = { 0, 5000000 };
        nanosleep(&pause, NULL);
        double real = clock_now() + offset;
        if (real > now) now = real;          /* (the model's own steps may have run a little ahead) */
        game_frame(now);
        serve();
    }
}
static bool bot_moved(void) { return play_view()->phase == PLAY_BOT_MOVE; }
/* The position on the board now (the game's diagram), kept apart from the game. */
static const uint8_t *board_now(void)
{
    static uint8_t copy[64];
    memcpy(copy, play_view()->board, 64);
    return copy;
}
static bool searching(void) { return play_view()->eval_source == PLAY_EVAL_SEARCH; }

int main(void)
{
    zobrist_init();
    static chess_state_t s;
    chess_init(&s);
    memcpy(start, s.board, 64);
    if (!open_port()) { printf("play_run_test: no pseudo-terminal\n"); return 1; }
    load_tags();
    if (access("build/live_game_worker", X_OK)) { printf("play_run_test: build/live_game_worker is missing (make all)\n"); return 1; }

    /* the program starts: the board online with the start position, the game in set-up */
    const char *file = "build/play_run_test_game.state";
    remove(file);
    begin(start);
    game_frame = run_frame;
    play_run_init(file, now);
    offset = now - clock_now();
    const PlayView *v = play_view();
    come_online();
    run(1.3, NULL);
    CHECK(v->phase == PLAY_SETUP && v->can_start && play_local()->go_does == PLAY_GO_START && !strcmp(v->title, "PRESS GO"),
          "set-up on the start position, GO would start (%s)", v->title);
    bool taken = play_run_command("think 2", now);
    run(0.05, NULL);
    CHECK(taken && v->options.bot_seconds == 2 && !play_run_command("bot not_a_bot", now) && !play_run_command("fly", now),
          "script lines: think 2 taken; an unknown bot and word refused");
    /* lane bots-depth: a fixed-depth bot has no time limit; the script's think leaves its (greyed) time as it was */
    play_run_command("bot bot_v1", now);
    run(0.05, NULL);                  /* (a script line reads the options of the last frame) */
    bool kept = play_run_command("think 7", now);
    run(0.05, NULL);
    CHECK(kept && v->options.bot == 7 && v->options.bot_seconds == 2 && (v->bot_flags & PLAY_BOT_UNTIMED) && v->options.depth == 5,
          "bot_v1: think 7 changes nothing (no time limit; %d s kept), its default depth 5 (%d)", v->options.bot_seconds, v->options.depth);
    play_run_command("bot pc_tb_killer_TT_ID_PV_SEE", now);
    run(0.05, NULL);
    CHECK(v->options.bot == 0 && v->options.depth == PLAY_DEPTH_MAX && v->options.bot_seconds == 2 && !v->bot_flags,
          "back to the default bot: depth 16, its 2 s, timed (%d, %d s)", v->options.depth, v->options.bot_seconds);
    /* the set-up by the input board (lanes game-settings, bots-dial): the dial turns the lit setting, its push
     * lights the next, LEFT the one before */
    line("@HB 1000 42 0 0 3 10 0");
    board_link_poll(now);
    play_run_command("turn 2", now);
    run(0.05, NULL);
    CHECK(v->setup_row == PLAY_ROW_BOT && v->options.bot == 2 && !strcmp(v->bot_function, "pc_tb_MVV_LVA_q_TT_ID_PV"),
          "the dial: two detents, the third bot (%s)", v->bot_function);
    play_run_command("turn 6", now);
    play_run_command("push", now);
    run(0.05, NULL);
    CHECK(v->setup_row == PLAY_ROW_DEPTH && v->options.bot == 0 && v->options.depth == PLAY_DEPTH_MAX && v->bot_elo > 0,
          "round to the first of eight bots; PUSH: its depth limit is lit (%d, EST. %d)", v->options.depth, v->bot_elo);
    play_run_command("push", now);
    play_run_command("push", now);
    play_run_command("left", now);
    run(0.05, NULL);
    CHECK(v->setup_row == PLAY_ROW_COLOR, "PUSH twice, LEFT once: the colour is lit");
    press_go();
    run(0.05, NULL);
    CHECK(v->phase == PLAY_YOUR_TURN && v->game_id >= 1, "GO: your turn");

    /* e2-e4 and GO: the real worker searches for 2 s */
    move_on_board("e2", "e4");
    press_go();
    double asked = clock_now();
    CHECK(v->phase == PLAY_BOT_THINKING, "e2-e4, GO: the bot thinks");
    run(1.0, searching);
    CHECK(v->eval_source == PLAY_EVAL_SEARCH && v->bot_depth >= 1 && v->bot_line[0] && !strcmp(v->bot_function, "pc_tb_killer_TT_ID_PV_SEE"),
          "its first depths arrive while it thinks (d%d: %s)", v->bot_depth, v->bot_line);
    run(0.6, NULL);
    unsigned long long early = v->bot_nodes;
    CHECK(early > 1000 && v->bot_nps > 0 && v->bot_working >= v->bot_depth && v->bot_depth_cap == PLAY_DEPTH_MAX,
          "the count runs between depths (%llu at %.0f /s, depth %d of %d)", early, v->bot_nps, v->bot_depth, v->bot_depth_cap);
    /* the search tree in the player view while it thinks (lane game-view): Black's 20 moves after e2-e4 */
    const PlayTree *t = &v->tree;
    int rows_done = 0;
    for (int i = 0; i < t->count; i++) rows_done += t->move[i].state == PLAY_TREE_DONE;
    CHECK(t->depth >= v->bot_depth && t->depth >= 2 && t->count == 20 && t->more == 0 && rows_done >= 1 && t->move[0].san[0],
          "the search tree while it thinks: depth %d, %d moves, %d with a result", t->depth, t->count, rows_done);
    run(5.0, bot_moved);
    double came = clock_now() - asked;
    CHECK(v->phase == PLAY_BOT_MOVE && v->red && v->move_count == 2 && play_local()->last_by_bot, "its move came, in red (%s)", play_local()->last_san);
    CHECK(came > 1.8 && came < 3.5 && v->bot_used > 1.8 && v->bot_used < 3.5 && v->bot_nodes >= early && v->eval_source == PLAY_EVAL_SEARCH,
          "after %.2f s (used %.2f s), %llu positions, eval %+d d%d", came, v->bot_used, (unsigned long long)v->bot_nodes, v->eval_cp, v->eval_depth);
    printf("play_run_test: the bot (%s) played %s after %.2f s: line %s; %llu positions\n", v->bot_function,
           play_local()->last_san, came, v->bot_line, (unsigned long long)v->bot_nodes);
    run(0.3, NULL);
    BotSearchResult r;
    bot_search_poll(&r);
    CHECK(r.status == BOT_SEARCH_IDLE && bot_search_worker_pid() == 0, "the worker is gone once its move is in the game");
    CHECK(v->tree.depth == 0 && v->tree.count == 0 && v->bot_total >= v->bot_used && v->bot_total > 1.8,
          "after its move no tree travels; its time in the game is %.2f s", v->bot_total);

    /* the talk's holds: a take-over stops the clock; the borrowed board keeps GO */
    char uci_text[6];
    snprintf(uci_text, sizeof uci_text, "%c%c%c%c", 'a' + v->last_from % 8, '1' + v->last_from / 8, 'a' + v->last_to % 8, '1' + v->last_to / 8);
    char from[3] = { uci_text[0], uci_text[1], 0 }, to[3] = { uci_text[2], uci_text[3], 0 };
    move_on_board(from, to);
    run(0.1, NULL);
    holds.second_taken = true;
    run(0.1, NULL);
    double left = v->clock;
    run(1.0, NULL);
    CHECK(v->phase == PLAY_YOUR_TURN && v->clock == left && v->held == PLAY_HELD_TAKEOVER, "your turn under a take-over: the clock waits");
    holds.second_taken = false;
    holds.board_borrowed = true;
    run(0.1, NULL);
    move_on_board("d2", "d4");
    press_go();
    run(0.5, NULL);
    CHECK(v->phase == PLAY_YOUR_TURN && v->held == PLAY_HELD_INPUT_SLIDE && !strcmp(v->title, "ONE MOMENT") && v->clock == left,
          "the input board borrowed: GO waits, ONE MOMENT, the clock still waits (%s)", v->title);
    holds.board_borrowed = false;
    run(0.1, NULL);
    press_go();
    run(0.1, NULL);
    CHECK(v->phase == PLAY_BOT_THINKING && v->held == PLAY_HELD_NO && v->clock < left, "given back: GO plays d2-d4, and the clock ran meanwhile");

    play_run_close(clock_now());
    bot_search_poll(&r);
    CHECK(bot_search_worker_pid() == 0, "closed: no worker left");

    /* a restart: the game was kept; the board still shows it, so the bot is asked again */
    int moves = v->move_count;
    begin(board_now());
    play_run_init(file, now);
    come_online();
    run(1.0, NULL);
    CHECK(v->move_count == moves && v->phase == PLAY_BOT_THINKING && v->options.bot_seconds == 2,
          "started again: the kept game is back (%d moves), the board shows it, the bot thinks again", v->move_count);
    play_run_close(clock_now());
    remove(file);
    double bound = getenv("LAB_PLAY_RUN_STRICT") ? 1.0 : 10.0;
    double load[1] = { 0 };
    if (getloadavg(load, 1) < 1) load[0] = -1;
    CHECK(worst_frame * 1e3 < bound, "the longest frame call %.2f ms is under %.0f ms", worst_frame * 1e3, bound);
    printf("play_run_test: %d checks, %d failures; the longest frame call took %.2f ms (target 1 ms; load average %.2f)\n",
           checks, failures, worst_frame * 1e3, load[0]);
    return failures ? 1 : 0;
}

/*
 * bot_search_test.c - the visitor's game's search client (visual_lab/play/bot_search.c)
 * against the real search worker (build/live_game_worker), no window: make check_bot_search.
 *
 * It plays the frame loop's part: it calls bot_search_start, _poll and _stop the way the
 * game does, about 70 times a second, and checks what comes back. Each of the three
 * iterative-deepening bots (play_bots.c) searches the start position at its default depth
 * limit, 16 plies, with a 1.5 s limit: the
 * first completed depth arrives, the running count (progress.txt) climbs between depths,
 * the search tree arrives (tree.bin: the root's 20 moves, their replies searched and cut,
 * a move searched now, the depth before's rows), the move is legal and comes when the time
 * is up, and afterwards the worker and its folder are gone. The five fixed-depth bots have no
 * time limit (lane bots-depth): each finishes the depth it is given, even long past its thinking
 * time (no watchdog), with the move a single search at that depth gives (the worker's --bench),
 * and a stop still ends one at once. Then a dropped search (a newer start, then a stop), an overrun (the
 * worker frozen with SIGSTOP: the last completed depth's move stands), the failures (a
 * bot that is not offered, an illegal game, no session folder, no worker program, each
 * with its sentence for the screen), and the worker's own refusal of pc_tb_base. It
 * prints the longest time each frame call took; the target is 0.1 ms, the bound here
 * 1 ms (LAB_BOT_SEARCH_STRICT=1: the target). Run from the project folder; the sessions
 * go to build/bot_search_live, which is removed at the end.
 */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/play/bot_search.h"
#include "../visual_lab/play/play_bots.h"
#include "../visual_lab/live/live_data.h"
#include "../bot_fight/rules.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stddef.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

#define LIVE_DIR "build/bot_search_live"
#define WORKER "build/live_game_worker"
#define FRAME 0.0143                     /* one refresh of the main CRT at 70 Hz */

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}
static void sleep_s(double s)
{
    struct timespec t = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

/* ---- the three frame calls, timed --------------------------------------------------- */

static double longest_start, longest_poll, longest_stop;

static void start(unsigned id, const char *moves, const char *bot, int depth, int time_ms)
{
    double t = now_s();
    bot_search_start(id, moves, bot, depth, time_ms);
    t = now_s() - t;
    if (t > longest_start) longest_start = t;
}
static BotSearchResult poll_once(void)
{
    BotSearchResult r;
    double t = now_s();
    bot_search_poll(&r);
    t = now_s() - t;
    if (t > longest_poll) longest_poll = t;
    return r;
}
static void stop(void)
{
    double t = now_s();
    bot_search_stop();
    t = now_s() - t;
    if (t > longest_stop) longest_stop = t;
}

/* ---- helpers -------------------------------------------------------------------------- */

static bool exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

/* No worker left, not even one waiting to be reaped (the helper thread reaps its own). */
static bool no_children(void)
{
    int status;
    return waitpid(-1, &status, WNOHANG) < 0 && errno == ECHILD;
}

/* Waits up to `seconds` for the worker to be gone and its folder deleted. */
static bool worker_gone(const char *folder, double seconds)
{
    for (double end = now_s() + seconds; now_s() < end; sleep_s(0.01))
        if (bot_search_worker_pid() == 0 && (!folder[0] || !exists(folder))) return true;
    return false;
}

/* A move in UCI that is legal after `moves` (UCI from the start position). */
static bool legal_after(const char *moves, const char *uci)
{
    FightBoard board;
    fight_board_init(&board);
    if (*moves && !fight_opening_play(&board, moves)) return false;
    chess_move_t m;
    return fight_parse_move(&board.state, uci, &m);
}

/* Frames until the result leaves RUNNING (or `seconds` pass). */
static BotSearchResult frames_until_end(double seconds)
{
    BotSearchResult r = poll_once();
    for (double end = now_s() + seconds; r.status == BOT_SEARCH_RUNNING && now_s() < end; ) {
        sleep_s(FRAME);
        r = poll_once();
    }
    return r;
}

/* ---- one search per offered bot --------------------------------------------------------- */

static void each_bot(int index)
{
    const PlayBot *bot = play_bot(index);
    const int limit_ms = 1500;
    unsigned id = 100 + (unsigned)index;
    double began = now_s();
    start(id, "", bot->function, play_bot_depth_default(index), limit_ms);   /* 16: the iterative-deepening default */
    BotSearchResult r = poll_once();
    CHECK(play_bot_depth_default(index) == PLAY_DEPTH_MAX && PLAY_DEPTH_MAX == 16 && LAB_LIVE_DEPTH >= PLAY_DEPTH_MAX,
          "%s: its default depth limit is 16 plies, and the worker's format holds 16", bot->function);
    CHECK(r.id == id && r.status == BOT_SEARCH_RUNNING && r.max_depth == PLAY_DEPTH_MAX && !strcmp(r.bot, bot->function),
          "%s: RUNNING from the start call on (status %d)", bot->function, r.status);

    /* The frames while it thinks: depths, the running count, the files. */
    char folder[256] = "";
    double first_depth_at = -1;
    int depth_changes = 0, last_depth = 0, running_beyond = 0, file_rises = 0;
    uint64_t last_nodes = 0, last_file_nodes = 0;
    bool monotonic = true, depths_sane = true;
    /* the search tree (tree.bin, lane game-view): rows that add up, a move searched now, rows of the depth before */
    int tree_frames = 0, tree_searching = 0, tree_older = 0, tree_best = 0, tree_depths = 0, last_tree_depth = 0;
    bool tree_sane = true;
    while (r.status == BOT_SEARCH_RUNNING && now_s() - began < limit_ms * 0.001 + 6.0) {
        sleep_s(FRAME);
        r = poll_once();
        if (!folder[0]) bot_search_folder(folder, sizeof folder);
        if (r.status != BOT_SEARCH_RUNNING) break;
        if (r.nodes < last_nodes) monotonic = false;
        last_nodes = r.nodes;
        if (r.depth != last_depth) {
            depth_changes++;
            last_depth = r.depth;
            if (first_depth_at < 0 && r.depth >= 1) first_depth_at = now_s() - began;
            depths_sane &= r.pv_length >= 1 && r.pv_length <= LAB_LIVE_PV && r.pv_san[0][0] && r.pv_uci[0][0]
                         && r.stats.completed_depth == r.depth && r.stats.nodes_visited > 0
                         && r.score_cp > -32000 && r.score_cp < 32000 && r.working_depth >= r.depth;
        }
        if (r.depth >= 1 && r.nodes > r.stats.nodes_visited) running_beyond++;
        const PlayTree *t = &r.tree;
        if (t->depth > 0) {
            tree_frames++;
            if (t->depth != last_tree_depth) { tree_depths++; last_tree_depth = t->depth; }
            tree_sane &= t->count == 20 && t->more == 0 && t->depth >= r.depth && t->completed <= t->depth && t->searching < t->count;
            if (t->searching >= 0) tree_searching++;
            for (int i = 0; i < t->count; i++) {
                const PlayTreeMove *m = &t->move[i];
                tree_sane &= m->san[0] && m->searched <= m->replies && m->cut <= m->replies - m->searched && m->best_reply < m->searched &&
                             m->state <= PLAY_TREE_DONE && (m->replies == 0 || m->replies == 20);   /* 0: answered by the table, or depth 1 */
                tree_older += (m->flags & PLAY_TREE_OLDER) != 0;
                tree_best += (m->flags & PLAY_TREE_BEST) != 0;
            }
        }
        LabLiveProgress p;
        if (folder[0] && lab_live_read_progress(folder, &p)) {
            if (p.nodes > last_file_nodes) file_rises++;
            if (p.nodes < last_file_nodes) monotonic = false;
            last_file_nodes = p.nodes;
        }
    }
    double ended = now_s() - began;
    printf("  %-26s (%s) depth %d, %s (%s), %" PRIu64 " positions in %.2f s; the move after %.2f s; "
           "first depth after %.2f s; progress.txt rose %d times\n",
           bot->function, bot->adds, r.depth, r.move, r.pv_san[0], r.nodes, r.seconds, ended, first_depth_at, file_rises);
    CHECK(folder[0] && strstr(folder, "/ece453-live-"), "%s: a session folder of its own (%s)", bot->function, folder);
    CHECK(first_depth_at >= 0 && depth_changes >= 2 && depths_sane, "%s: completed depths arrive, each with a line, a score and its counters (%d changes)", bot->function, depth_changes);
    CHECK(running_beyond >= 3 && file_rises >= 5 && monotonic,
          "%s: progress.txt counts up between depths (%d frames beyond the depth's count, %d rises in the file)", bot->function, running_beyond, file_rises);
    printf("  %-11s the search tree: %d frames, %d depths, a move searched now in %d, %d rows of the depth before, %d best rows\n",
           bot->function, tree_frames, tree_depths, tree_searching, tree_older, tree_best);
    CHECK(tree_frames >= 10 && tree_depths >= 3 && tree_sane, "%s: the search tree arrives, the start position's 20 moves with 20 replies each, "
          "counts that add up (%d frames, %d depths)", bot->function, tree_frames, tree_depths);
    CHECK(tree_searching >= 1 && tree_older >= 1 && tree_best >= 1, "%s: within a depth: a move searched now (%d), the depth before's rows (%d), "
          "a best move (%d)", bot->function, tree_searching, tree_older, tree_best);
    CHECK(r.status == BOT_SEARCH_DONE && !r.watchdog && legal_after("", r.move) && !strcmp(r.move, r.pv_uci[0]),
          "%s: DONE with a legal move, the best line's first (status %d, '%s', line '%s')", bot->function, r.status, r.move, r.pv_uci[0]);
    CHECK(!strcmp(r.bot, bot->function), "%s: the worker ran that bot (%s)", bot->function, r.bot);
    CHECK(r.depth >= 1 && r.depth < PLAY_DEPTH_MAX && ended >= limit_ms * 0.001 && ended < limit_ms * 0.001 + 3.0 && !r.watchdog,
          "%s: it stopped at its 1.5 s limit, not at depth 16 (depth %d, %.2f s)", bot->function, r.depth, ended);
    CHECK(r.seconds >= 1.4 && r.seconds <= limit_ms * 0.001 + 0.5 && r.nodes >= r.stats.nodes_visited,
          "%s: the whole search's count (%" PRIu64 " positions in %.2f s, the last depth's %" PRIu64 ")", bot->function, r.nodes, r.seconds, r.stats.nodes_visited);
    CHECK(worker_gone(folder, 2.0) && no_children(), "%s: after the move the worker is gone and its folder deleted", bot->function);
    BotSearchResult kept = poll_once();
    CHECK(kept.status == BOT_SEARCH_DONE && kept.id == id, "%s: the result stays until the game stops it", bot->function);
    stop();
    r = poll_once();
    CHECK(r.status == BOT_SEARCH_IDLE && r.id == 0, "%s: IDLE after stop (status %d, id %u)", bot->function, r.status, r.id);
}

/* ---- the 16-ply limit reached (lane bots-depth) ------------------------------------------------ */

/* In a pawn ending the default bot completes all 16 plies well inside its time (1.6 s on the Mac for
 * k7/8/8/8/8/8/P7/K7): every depth published past the old format's 10, the move from depth 16. */
static void sixteen_plies(void)
{
    double began = now_s();
    start(800, "fen k7/8/8/8/8/8/P7/K7 w - - 0 1 moves", NULL, PLAY_DEPTH_MAX, 20000);
    BotSearchResult r = poll_once();
    int deepest_seen = 0;
    while (r.status == BOT_SEARCH_RUNNING && now_s() - began < 25.0) {
        sleep_s(FRAME);
        r = poll_once();
        if (r.depth > deepest_seen) deepest_seen = r.depth;
    }
    double ended = now_s() - began;
    printf("  16 plies: the default bot in a pawn ending: DONE at %.2f s, depth %d of %d, %s (%s)\n", ended, r.depth, r.max_depth, r.move, r.pv_san[0]);
    CHECK(r.status == BOT_SEARCH_DONE && !r.watchdog && r.depth == 16 && r.max_depth == 16 && deepest_seen == 16 && strlen(r.move) == 4 &&
          !strcmp(r.move, r.pv_uci[0]) && ended < 20.0,
          "an iterative-deepening bot reaches its 16-ply limit before its 20 s (a pawn ending): depth %d of %d, %s, %.2f s",
          r.depth, r.max_depth, r.move, ended);
    stop();
}

/* ---- a dropped search: a newer start, then a stop ------------------------------------- */

static void dropped(void)
{
    start(200, "e2e4 e7e5", NULL, LAB_LIVE_DEPTH, 5000);
    BotSearchResult r = poll_once();
    for (double end = now_s() + 5.0; r.depth < 1 && now_s() < end; sleep_s(FRAME)) r = poll_once();
    char old_folder[256] = "";
    bot_search_folder(old_folder, sizeof old_folder);
    int old_pid = bot_search_worker_pid();
    CHECK(r.id == 200 && r.depth >= 1 && old_pid > 0 && old_folder[0], "first search: a depth (%d), worker %d", r.depth, old_pid);
    CHECK(!strcmp(r.bot, play_bot(PLAY_BOT_DEFAULT)->function), "without --bot the worker's default: %s", r.bot);

    start(201, "d2d4", NULL, LAB_LIVE_DEPTH, 5000);                  /* the game moved on */
    r = poll_once();
    CHECK(r.id == 201 && r.status == BOT_SEARCH_RUNNING && r.depth == 0 && r.nodes == 0, "a newer start: its own result at once");
    bool old_gone = false, stale = false;
    for (double end = now_s() + 2.0; now_s() < end; sleep_s(FRAME)) {
        r = poll_once();
        stale |= r.id != 201;
        if (!exists(old_folder) && kill(old_pid, 0) < 0) { old_gone = true; break; }
    }
    CHECK(old_gone && !stale, "the dropped search's worker stopped and its folder deleted; its numbers never came back");
    for (double end = now_s() + 5.0; r.depth < 1 && now_s() < end; sleep_s(FRAME)) r = poll_once();
    CHECK(r.id == 201 && r.depth >= 1 && legal_after("d2d4", r.pv_uci[0]), "the newer search runs on its own position (%s)", r.pv_uci[0]);

    char folder[256] = "";
    bot_search_folder(folder, sizeof folder);
    stop();                                                          /* UNDO or NEW GAME */
    r = poll_once();
    CHECK(r.status == BOT_SEARCH_IDLE && r.id == 0, "stop mid-search: IDLE at once");
    CHECK(worker_gone(folder, 2.0) && no_children(), "stop mid-search: the worker is gone and its folder deleted");
    for (int i = 0; i < 20; i++) { sleep_s(FRAME); r = poll_once(); }
    CHECK(r.status == BOT_SEARCH_IDLE && r.id == 0, "nothing comes back after a stop");
}

/* ---- an overrun: the worker frozen, the last completed depth's move stands ------------ */

static void overrun(void)
{
    const int limit_ms = 1000;
    double began = now_s();
    start(300, "e2e4", NULL, LAB_LIVE_DEPTH, limit_ms);
    BotSearchResult r = poll_once();
    for (double end = now_s() + 5.0; r.depth < 1 && now_s() < end; sleep_s(FRAME)) r = poll_once();
    int pid = bot_search_worker_pid();
    char folder[256] = "";
    bot_search_folder(folder, sizeof folder);
    CHECK(r.depth >= 1 && pid > 0, "a completed depth before the freeze (%d)", r.depth);
    if (pid > 0) kill(pid, SIGSTOP);
    double frozen = now_s() - began;
    r = frames_until_end(limit_ms * 0.001 + 10.0);
    double ended = now_s() - began;
    printf("  overrun: frozen at %.2f s after depth %d; DONE at %.2f s with %s (the watchdog: 1.0 s + 5 s)\n", frozen, r.depth, ended, r.move);
    CHECK(r.status == BOT_SEARCH_DONE && r.watchdog && !strcmp(r.move, r.pv_uci[0]) && legal_after("e2e4", r.move),
          "the frozen worker's last completed depth's move stands (status %d, watchdog %d, '%s')", r.status, r.watchdog, r.move);
    CHECK(ended >= limit_ms * 0.001 + 5.0 && ended < limit_ms * 0.001 + 5.0 + 1.0, "after its time and 5 s more (%.2f s)", ended);
    CHECK(worker_gone(folder, 1.0) && no_children(), "the frozen worker is ended at once and its folder deleted");
    stop();
}

/* ---- the fixed-depth bots (lanes bots-dial, bots-depth) ---------------------------------------- */

/* The move a single search of `bot` at `depth` makes after `moves` (the worker's --bench: one call of the
 * bot's function at that depth, no recording). False: the worker did not say. */
static bool bench_move(const char *moves, const char *bot, int depth, char out[8])
{
    char session[300], log[300], command[1200], text[2048];
    snprintf(session, sizeof session, "%s/bench", LIVE_DIR);
    snprintf(log, sizeof log, "%s/bench.log", LIVE_DIR);
    snprintf(command, sizeof command, "%s --session %s --bench '%s' --depth %d --time-ms 600000 --no-trace --bot %s > %s 2>&1",
             WORKER, session, moves, depth, bot, log);
    int status = system(command);
    text[0] = 0;
    FILE *f = fopen(log, "r");
    if (f) { size_t n = fread(text, 1, sizeof text - 1, f); text[n] = 0; fclose(f); }
    unlink(log);
    char path[400];                                   /* the bench's own files: state.bin and turn-000000/ */
    snprintf(path, sizeof path, "%s/turn-000000/state.bin", session); unlink(path);
    snprintf(path, sizeof path, "%s/turn-000000", session); rmdir(path);
    snprintf(path, sizeof path, "%s/state.bin", session); unlink(path);
    rmdir(session);
    const char *at = strstr(text, ", move ");
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 && at && sscanf(at, ", move %7[a-h1-8qrbn]", out) == 1;
}

/* A fixed-depth bot searches exactly its depth: the worker runs depth 1, 2, ... up to it, each a whole
 * search, and publishes each; it has no time limit (lane bots-depth, the user: "they just search to whatever
 * depth you set, if it takes forever, that's the user's mistake to fix"): no cap from the time, no
 * watchdog, however long it takes; a stop (NEW GAME, UNDO) still ends it at once. */
static void fixed_depth(void)
{
    for (int i = 0; i < PLAY_BOT_COUNT; i++) {
        const PlayBot *bot = play_bot(i);
        if (!bot->fixed) continue;
        double began = now_s();
        start(600 + (unsigned)i, "e2e4 e7e5", bot->function, 3, 1500);
        BotSearchResult r = frames_until_end(8.0);
        double ended = now_s() - began;
        char single[8] = "";
        bool benched = bench_move("e2e4 e7e5", bot->function, 3, single);
        CHECK(r.status == BOT_SEARCH_DONE && !r.watchdog && r.depth == 3 && r.max_depth == 3 && !strcmp(r.bot, bot->function) &&
              legal_after("e2e4 e7e5", r.move) && !strcmp(r.move, r.pv_uci[0]) && ended < 3.0 && benched && !strcmp(single, r.move),
              "%s at depth 3: its move at depth 3, the move one search at depth 3 makes (status %d, depth %d, '%s', bench '%s', %.2f s)",
              bot->function, r.status, r.depth, r.move, single, ended);
        stop();
    }
    /* past its time, past the old watchdog's time + 5 s: pc_tb_MVV_LVA_q_TT at depth 8 with 1 ms to think (the old
     * cap allowed it 4 at 1 s, the old watchdog ended a search at 5 s; this one takes about 6.5 s on the Mac) */
    double began = now_s();
    start(700, "e2e4", "pc_tb_MVV_LVA_q_TT", 8, 1);
    BotSearchResult r = poll_once();
    bool running_past = false, never_watchdog = true;
    int depths_seen = 0, last_depth = 0;
    while (r.status == BOT_SEARCH_RUNNING && now_s() - began < 120.0) {
        sleep_s(FRAME);
        r = poll_once();
        never_watchdog &= !r.watchdog;
        if (r.depth != last_depth) { depths_seen++; last_depth = r.depth; }
        if (r.status == BOT_SEARCH_RUNNING && now_s() - began > 5.3) running_past = true;
    }
    double ended = now_s() - began;
    char single[8] = "";
    bool benched = bench_move("e2e4", "pc_tb_MVV_LVA_q_TT", 8, single);
    printf("  no time limit: pc_tb_MVV_LVA_q_TT depth 8 with 1 ms to think: DONE at %.2f s with %s at depth %d "
           "(one search at depth 8: %s); %d depths published on the way\n", ended, r.move, r.depth, single, depths_seen);
    CHECK(r.status == BOT_SEARCH_DONE && !r.watchdog && never_watchdog && r.depth == 8 && r.max_depth == 8 && legal_after("e2e4", r.move) &&
          benched && !strcmp(single, r.move),
          "a fixed-depth bot past its time: no watchdog, depth 8 finished, the move one search at depth 8 makes "
          "(status %d, watchdog %d, depth %d, '%s', bench '%s')", r.status, r.watchdog, r.depth, r.move, single);
    CHECK(running_past && ended > 5.3 && depths_seen >= 4, "it ran on past the old watchdog's 5 s (%.2f s), its depths published as they "
          "finished (%d)", ended, depths_seen);
    stop();
    /* however long: bot_v1 at depth 9 (hours on the Pi 5) still runs at 7 s with a 1 s time; a stop ends it at once */
    char folder[256] = "";
    began = now_s();
    start(701, "e2e4 e7e5", "bot_v1", 9, 1000);
    for (r = poll_once(); now_s() - began < 7.0; sleep_s(FRAME)) r = poll_once();
    bot_search_folder(folder, sizeof folder);
    int pid = bot_search_worker_pid();
    CHECK(r.status == BOT_SEARCH_RUNNING && !r.watchdog && r.depth >= 3 && pid > 0,
          "bot_v1 at depth 9 with 1 s: still searching at 7 s, no watchdog (status %d, depth %d done)", r.status, r.depth);
    double t = now_s();
    stop();                                           /* NEW GAME */
    r = poll_once();
    CHECK(r.status == BOT_SEARCH_IDLE && r.id == 0 && now_s() - t < 0.01, "a stop: IDLE at once");
    CHECK(worker_gone(folder, 2.0) && no_children() && kill(pid, 0) < 0, "the long search's worker is gone and its folder deleted");
}

/* ---- a version 3 state, a stored search recorded before 16 plies (lane bots-depth) -------------------- */

/* The worker's state holds 16 depths now (live_data.h version 4); the talk's stored search on the Pi 5
 * (talk_session/) was recorded with 10. A version 3 state is the same header and the same iterations,
 * fewer of them: it is read, widened, the depths it never had empty; anything else stays refused. */
static void old_state(void)
{
    char session[300], command[1200], path[400];
    snprintf(session, sizeof session, "%s/v3", LIVE_DIR);
    snprintf(command, sizeof command, "%s --session %s --bench 'e2e4 e7e5' --depth 4 --time-ms 600000 --capacity 16384 > /dev/null 2>&1",
             WORKER, session);
    int status = system(command);
    static LabLiveState written, old, back;
    bool read_new = lab_live_read_state(session, &written);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0 && read_new && written.version == LAB_LIVE_VERSION && LAB_LIVE_VERSION == 4 &&
          written.completed_depth == 4 && LAB_LIVE_DEPTH == 16, "a state as the worker writes it now: version 4, 16 depths, 4 done");
    size_t v3 = offsetof(LabLiveState, iteration) + (LAB_LIVE_DEPTH_V3 + 1) * sizeof(LabLiveIteration);
    old = written;                                   /* as a version 3 worker wrote it: the header, then 11 iterations */
    old.version = 3;
    old.bytes = (uint32_t)v3;
    snprintf(path, sizeof path, "%s/state.bin", session);
    FILE *f = fopen(path, "wb");
    bool put = f && fwrite(&old, 1, v3, f) == v3;
    if (f) fclose(f);
    bool read_old = put && lab_live_read_state(session, &back);
    CHECK(read_old && back.version == LAB_LIVE_VERSION && back.bytes == sizeof back && back.completed_depth == 4 && back.maximum_depth == 4 &&
          !strcmp(back.own_uci, written.own_uci) && !memcmp(&back.iteration[1], &written.iteration[1], 4 * sizeof(LabLiveIteration)) &&
          !back.iteration[5].available && !back.iteration[11].available && !back.iteration[LAB_LIVE_DEPTH].available,
          "a version 3 state (%zu bytes, a stored search from before) is read as version 4 (%zu bytes): its depths as they were", v3, sizeof back);
    f = fopen(path, "wb");
    put = f && fwrite(&old, 1, v3 - 1, f) == v3 - 1;
    if (f) fclose(f);
    CHECK(put && !lab_live_read_state(session, &back), "a version 3 state a byte short is refused");
    old.bytes = (uint32_t)sizeof old;
    f = fopen(path, "wb");
    put = f && fwrite(&old, 1, v3, f) == v3;
    if (f) fclose(f);
    CHECK(put && !lab_live_read_state(session, &back), "a version 3 header that does not give its own size is refused");
    old.version = 2;
    old.bytes = (uint32_t)v3;
    f = fopen(path, "wb");
    put = f && fwrite(&old, 1, v3, f) == v3;
    if (f) fclose(f);
    CHECK(put && !lab_live_read_state(session, &back), "another version is refused");
    snprintf(command, sizeof command, "rm -rf '%s'", session);
    CHECK(system(command) == 0, "the bench's session removed");
}

/* ---- failures: a sentence for the screen --------------------------------------------------- */

static void failures_said(void)
{
    start(400, "", "not_a_bot", LAB_LIVE_DEPTH, 1500);               /* not offered: the worker refuses it */
    BotSearchResult r = frames_until_end(5.0);
    CHECK(r.status == BOT_SEARCH_FAILED && !strcmp(r.error, "The bot's search stopped by itself."), "a bot that is not offered: FAILED, '%s'", r.error);
    stop();
    start(401, "e2e5", NULL, LAB_LIVE_DEPTH, 1500);                  /* an illegal game record */
    r = frames_until_end(5.0);
    CHECK(r.status == BOT_SEARCH_FAILED && !strcmp(r.error, "Illegal move in the game record."), "an illegal game: FAILED, '%s'", r.error);
    stop();
    char long_dir[400];                                              /* a folder name too long to use */
    memset(long_dir, 'x', sizeof long_dir - 1);
    long_dir[0] = '/';
    long_dir[sizeof long_dir - 1] = 0;
    setenv("LAB_LIVE_DIR", long_dir, 1);
    start(403, "", NULL, LAB_LIVE_DEPTH, 1500);
    r = frames_until_end(3.0);
    CHECK(r.status == BOT_SEARCH_FAILED && !strcmp(r.error, "The bot's search could not start."), "LAB_LIVE_DIR too long: FAILED, '%s'", r.error);
    stop();
    setenv("LAB_LIVE_DIR", LIVE_DIR, 1);
    CHECK(worker_gone("", 2.0) && no_children(), "no worker left after the failures");

    /* No worker program where the game runs (the program's folder is the project's). */
    char here[4096];
    if (getcwd(here, sizeof here) && chdir(LIVE_DIR) == 0) {
        setenv("LAB_LIVE_DIR", ".", 1);
        start(402, "", NULL, LAB_LIVE_DEPTH, 1500);
        r = frames_until_end(3.0);
        CHECK(r.status == BOT_SEARCH_FAILED && !strcmp(r.error, "The bot's search could not start."), "no worker program: FAILED, '%s'", r.error);
        stop();
        sleep_s(0.1);
        CHECK(chdir(here) == 0, "back in the project folder");
        setenv("LAB_LIVE_DIR", LIVE_DIR, 1);
    }
}

/* ---- the worker's own checks of --bot ------------------------------------------------------ */

static int run_worker(const char *bot, char *err, size_t size)
{
    char session[300], log[300], command[1200];
    snprintf(session, sizeof session, "%s/refused", LIVE_DIR);
    snprintf(log, sizeof log, "%s/refused.log", LIVE_DIR);
    snprintf(command, sizeof command, "%s --session %s --search '' --time-ms 1500 --bot %s > %s 2>&1", WORKER, session, bot, log);
    int status = system(command);
    err[0] = 0;
    FILE *f = fopen(log, "r");
    if (f) { size_t n = fread(err, 1, size - 1, f); err[n] = 0; fclose(f); }
    unlink(log);
    rmdir(session);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void worker_refuses(void)
{
    char err[512];
    int status = run_worker("alpha_beta_minimax", err, sizeof err);
    CHECK(status == 2 && strstr(err, "--bot alpha_beta_minimax: not one of") && strstr(err, "pc_tb_killer_TT_ID_PV_SEE") && strstr(err, "bot_v1"),
          "live_game_worker --search \"\" --bot alpha_beta_minimax: status 2 and why, all eight named (%d: %s)", status, err);
    status = run_worker("no_such_bot", err, sizeof err);
    CHECK(status == 2, "an unknown bot: status 2 (%d)", status);
    CHECK(!exists(LIVE_DIR "/refused"), "a refused worker makes no session folder");
    for (int i = 0; i < PLAY_BOT_COUNT; i++)
        CHECK(play_bot_index(play_bot(i)->function) == i && strlen(play_bot(i)->function) < PLAY_BOT_FUNCTION_CHARS,
              "the table: %s (its name fits the view's field)", play_bot(i)->function);
    CHECK(play_bot(-1) == play_bot(PLAY_BOT_DEFAULT) && play_bot(PLAY_BOT_COUNT) == play_bot(PLAY_BOT_DEFAULT)
          && play_bot_index("bot_v1") == 7 && play_bot_index("not_a_bot") < 0 && play_bot_index(NULL) < 0,
          "out of range: the default; all eight of search.c are offered, nothing else");
}

int main(void)
{
    if (!exists(WORKER)) { printf("bot_search_test: %s is not built (make %s)\n", WORKER, WORKER); return 1; }
    mkdir("build", 0755);
    mkdir(LIVE_DIR, 0700);
    setenv("LAB_LIVE_DIR", LIVE_DIR, 1);
    zobrist_init();
    worker_refuses();
    old_state();
    CHECK(bot_search_init(), "the helper thread starts");
    BotSearchResult r = poll_once();
    CHECK(r.status == BOT_SEARCH_IDLE && r.id == 0, "IDLE before any search");
    stop();                                                         /* a stop with no search does nothing */
    printf("bot_search_test: each iterative-deepening bot, 1.5 s from the start position:\n");
    for (int i = 0; i < PLAY_BOT_COUNT; i++) if (!play_bot(i)->fixed) each_bot(i);   /* the iterative-deepening ones */
    sixteen_plies();
    fixed_depth();
    dropped();
    overrun();
    failures_said();
    start(500, "", NULL, LAB_LIVE_DEPTH, 5000);                     /* the program ends mid-search */
    sleep_s(0.3);
    double closing = now_s();
    bot_search_close();
    closing = now_s() - closing;
    printf("  close at exit, mid-search: %.1f ms\n", closing * 1e3);
    CHECK(closing < 2.5 && no_children() && bot_search_worker_pid() == 0, "close at exit mid-search: %.0f ms, no worker left", closing * 1e3);
    CHECK(rmdir(LIVE_DIR) == 0, "every session folder was deleted (%s is empty)", LIVE_DIR);

    double load[3] = { 0, 0, 0 };
    getloadavg(load, 3);
    bool strict = getenv("LAB_BOT_SEARCH_STRICT") && atoi(getenv("LAB_BOT_SEARCH_STRICT"));
    double bound = strict ? 100e-6 : 1000e-6;
    printf("bot_search_test: frame calls, longest: start %.1f us, poll %.1f us, stop %.1f us "
           "(target 100 us, bound here %.0f us; load average %.2f %.2f %.2f)\n",
           longest_start * 1e6, longest_poll * 1e6, longest_stop * 1e6, bound * 1e6, load[0], load[1], load[2]);
    CHECK(longest_start < bound && longest_poll < bound && longest_stop < bound, "each frame call under %.0f us", bound * 1e6);
    printf("bot_search_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

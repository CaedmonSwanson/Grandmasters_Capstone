/*
 * bot_search.c - the bot's search for the visitor's game, numbers only. See bot_search.h.
 *
 * One helper thread owns the worker process and its session folder: a fresh
 * "ece453-live-XXXXXX" under LAB_LIVE_DIR (/tmp without it; the Pi's launcher sets
 * /dev/shm and clears old folders of that name at start), deleted when the search is
 * over or dropped. The frame loop and the thread share two things under one lock:
 * the newest request (start or stop, numbered by `serial`) and the newest result.
 * The worker is asked for the smallest recording it accepts (16,384 records a depth):
 * a completed depth reaches state.bin only through the recorder, but nobody reads the
 * depth files (1,128 KB for a move searched to depth 8, measured on the Mac). The tree's
 * top, tree.bin (live/live_tree.h), is read beside them and handed on in the player
 * view's own compact form (PlayTree, presentation.h).
 *
 * How a search ends. DONE when the worker publishes its move. FAILED when it reports
 * an error, dies without a move, or cannot start. A worker OVERRUN_SECONDS past its
 * time is stopped: its last completed depth's move stands (DONE, watchdog), or the
 * search fails when no depth completed. A fixed-depth bot (play_bots.h) has no time
 * limit and no watchdog: it searches to its depth however long that takes (the user,
 * 2026-12-09: "if it takes forever, that's the user's mistake to fix"); a stop (NEW
 * GAME, UNDO) or the program's end still ends it at once. On a failure the tail of
 * worker.log goes to stdout, the program's log.
 */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#include "bot_search.h"
#include "play_bots.h"
#include "../live/live_tree.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define WORKER "build/live_game_worker"   /* from the project folder, as tree3d/live_view.c starts it */
#define CAPACITY "16384"                  /* the smallest recording the worker accepts */
#define POLL_SECONDS 0.02                 /* the worker's files are read this often */
#define OVERRUN_SECONDS 5.0               /* this far past its time, the worker is stopped */
#define STOP_SECONDS 2.0                  /* after SIGTERM, SIGKILL when it is still there */

extern char **environ;

static pthread_t thread;
static bool thread_started;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;

/* Shared by the frame loop and the helper thread: only under `lock`. */
static struct {
    bool quit;
    unsigned serial;                /* +1 at every start and stop */
    bool run;                       /* the newest request: a search (start) or none (stop) */
    unsigned id;                    /* the newest start's search: */
    char moves[4096], bot[64], base[200];
    int depth, time_ms;
    BotSearchResult result;
    int pid;                        /* the worker now running, for tests and logs (0: none) */
    char folder[256];
} shared;

/* The helper thread's own. */
static struct {
    unsigned serial;                /* the request it has acted on: its worker's start */
    unsigned id;                    /* that search's id, for the log */
    pid_t child;                    /* the worker (-1: none) */
    char folder[256];               /* its session folder ("": none) */
    double limit;                   /* past this the worker has overrun (INFINITY: a bot with no time limit) */
} helper = { .child = -1 };

static double seconds_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static void sleep_seconds(double s)
{
    struct timespec t = { (time_t)s, (long)((s - (double)(time_t)s) * 1e9) };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

/* The worker and folder now in use, for bot_search_worker_pid and bot_search_folder. */
static void tell_worker(void)
{
    pthread_mutex_lock(&lock);
    shared.pid = helper.child > 0 ? (int)helper.child : 0;
    snprintf(shared.folder, sizeof shared.folder, "%s", helper.folder);
    pthread_mutex_unlock(&lock);
}

/* Deletes a session folder and what is in it, never anything whose path does not name a
 * session (the worker writes two levels: turn-000000/depth-NN.tsv). */
static void remove_session(const char *path, int depth)
{
    if (!strstr(path, "/ece453-live-") || depth > 3) return;
    DIR *dir = opendir(path);
    if (dir) {
        struct dirent *entry;
        while ((entry = readdir(dir))) {
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            char child[600];
            struct stat st;
            if (snprintf(child, sizeof child, "%s/%s", path, entry->d_name) >= (int)sizeof child || lstat(child, &st)) continue;
            if (S_ISDIR(st.st_mode)) remove_session(child, depth + 1);
            else unlink(child);
        }
        closedir(dir);
    }
    rmdir(path);
}

/* The last part of worker.log, into the program's log. */
static void print_log_tail(unsigned id)
{
    char path[300], text[1201];
    if (snprintf(path, sizeof path, "%s/worker.log", helper.folder) >= (int)sizeof path) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    long size = 0;
    if (!fseek(f, 0, SEEK_END)) size = ftell(f);
    size_t n = 0;
    if (size > 0 && !fseek(f, size > 1200 ? size - 1200 : 0, SEEK_SET)) n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    if (n) printf("---- bot search %u: worker.log, last %zu bytes ----\n%s%s", id, n, text, text[n - 1] == '\n' ? "" : "\n");
    fflush(stdout);
}

/* The worker stopped (it ends at once on SIGTERM; SIGCONT wakes one that was frozen,
 * SIGKILL ends one that will not go) and its folder deleted. */
static void stop_worker(void)
{
    if (helper.child > 0) {
        pid_t child = helper.child;
        int status;
        kill(-child, SIGTERM); kill(child, SIGTERM);
        kill(-child, SIGCONT); kill(child, SIGCONT);
        bool gone = false;
        for (double waited = 0; waited < STOP_SECONDS; waited += 0.01) {
            pid_t done = waitpid(child, &status, WNOHANG);
            if (done == child || (done < 0 && errno == ECHILD)) { gone = true; break; }
            sleep_seconds(0.01);
        }
        if (!gone) {
            kill(-child, SIGKILL); kill(child, SIGKILL);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
        }
        helper.child = -1;
    }
    if (helper.folder[0]) { remove_session(helper.folder, 0); helper.folder[0] = 0; }
    tell_worker();
}

/* Ends the search with a sentence for the screen, while it is still the one asked for. */
static void set_failed(const char *why)
{
    pthread_mutex_lock(&lock);
    if (shared.serial == helper.serial && shared.result.status == BOT_SEARCH_RUNNING) {
        shared.result.status = BOT_SEARCH_FAILED;
        snprintf(shared.result.error, sizeof shared.result.error, "%s", why);
    }
    pthread_mutex_unlock(&lock);
}

static void start_worker(unsigned id, const char *moves, const char *bot, const char *base, int depth, int time_ms)
{
    helper.id = id;
    if (!base[0] || snprintf(helper.folder, sizeof helper.folder, "%s/ece453-live-XXXXXX", base) >= (int)sizeof helper.folder
        || !mkdtemp(helper.folder)) {
        if (base[0]) printf("Bot search %u: cannot make a session folder in %s: %s\n", id, base, strerror(errno));
        else printf("Bot search %u: LAB_LIVE_DIR is too long for a session folder\n", id);
        fflush(stdout);
        helper.folder[0] = 0;
        set_failed("The bot's search could not start.");
        return;
    }
    char depth_arg[16], time_arg[16], log[300];
    snprintf(depth_arg, sizeof depth_arg, "%d", depth);
    snprintf(time_arg, sizeof time_arg, "%d", time_ms);
    snprintf(log, sizeof log, "%s/worker.log", helper.folder);
    char *args[] = { WORKER, "--session", helper.folder, "--depth", depth_arg, "--time-ms", time_arg,
                     "--capacity", CAPACITY, "--search", (char *)moves, NULL, NULL, NULL };
    if (bot && *bot) { args[11] = "--bot"; args[12] = (char *)bot; }
    /* Its output to worker.log; its own process group, so a stop reaches all of it. */
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, log, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    posix_spawnattr_init(&attributes);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attributes, 0);
    int rc = posix_spawn(&helper.child, args[0], &actions, &attributes, args, environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (rc) {
        helper.child = -1;
        printf("Bot search %u: cannot start %s: %s\n", id, WORKER, strerror(rc));
        fflush(stdout);
        remove_session(helper.folder, 0);
        helper.folder[0] = 0;
        set_failed("The bot's search could not start.");
        return;
    }
    /* the watchdog: a fixed-depth bot has none (no time limit: it searches to its depth) */
    int index = bot && *bot ? play_bot_index(bot) : -1;
    helper.limit = index >= 0 && play_bot(index)->fixed ? INFINITY : seconds_now() + time_ms * 0.001 + OVERRUN_SECONDS;
    tell_worker();
}

/* A sentence from the worker's error text ("The search found no move" gets its stop). */
static void as_sentence(char *out, size_t size, const char *text)
{
    size_t n = strlen(text);
    snprintf(out, size, "%s%s", text, n && text[n - 1] != '.' ? "." : "");
}

/* tree.bin as the worker wrote it, every row checked (false, *out untouched: no file yet,
 * or one that is not right). */
static bool read_tree(LabLiveTree *out)
{
    char path[300];
    if (snprintf(path, sizeof path, "%s/tree.bin", helper.folder) >= (int)sizeof path) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(out, 1, sizeof *out, f) == sizeof *out && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    if (!ok || out->magic != LAB_TREE_MAGIC || out->version != LAB_TREE_VERSION || out->bytes != sizeof *out ||
        out->count > LAB_TREE_MOVES || out->searching < -1 || out->searching >= (int32_t)out->count ||
        out->depth < 1 || out->depth > 99 || out->completed > out->depth) return false;
    for (uint32_t i = 0; i < out->count; i++) {
        const LabTreeMove *m = &out->move[i];
        if (!memchr(m->san, 0, sizeof m->san) || !m->san[0] || m->state > LAB_TREE_DONE || m->bound > LAB_TREE_AT_LEAST ||
            m->searched > m->replies || m->cut > m->replies - m->searched || m->best_reply < -1 || m->best_reply >= (int)m->searched)
            return false;
    }
    return true;
}

static uint32_t at_most_u32(uint64_t v) { return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }
static uint8_t at_most_u8(unsigned v) { return v > 255 ? 255 : (uint8_t)v; }

/* The worker's tree in the player view's compact form: the first PLAY_TREE_MOVES rows. */
static void compact_tree(const LabLiveTree *in, PlayTree *out)
{
    memset(out, 0, sizeof *out);
    out->depth = (int32_t)in->depth;
    out->completed = (int32_t)in->completed;
    out->count = (uint8_t)(in->count < PLAY_TREE_MOVES ? in->count : PLAY_TREE_MOVES);
    out->more = at_most_u8(in->more + in->count - out->count);
    out->searching = (int8_t)(in->searching < out->count ? in->searching : -1);
    out->positions = at_most_u32(in->positions);
    out->completed_positions = at_most_u32(in->completed_positions);
    for (int i = 0; i < out->count; i++) {
        const LabTreeMove *m = &in->move[i];
        PlayTreeMove *r = &out->move[i];
        snprintf(r->san, sizeof r->san, "%s", m->san);
        int score = m->score > 32000 ? 32000 : m->score < -32000 ? -32000 : m->score;
        r->score = (int16_t)(m->state == LAB_TREE_DONE && m->score != LAB_TREE_NO_SCORE ? score : 0);
        r->state = m->state;
        r->bound = m->bound;
        r->flags = m->flags & (PLAY_TREE_BEST | PLAY_TREE_TABLE | PLAY_TREE_OLDER);
        r->depth = m->depth;
        r->replies = at_most_u8(m->replies);
        r->searched = at_most_u8(m->searched);
        r->cut = at_most_u8(m->cut);
        r->best_reply = (int8_t)(m->best_reply >= 0 && m->best_reply < 127 ? m->best_reply : -1);
        r->positions = at_most_u32(m->positions);
    }
}

/* The worker's files into the result. True when the search has ended (a move or a
 * failure) or the result is no longer this worker's: a newer start or a stop came. */
static bool read_worker(void)
{
    static LabLiveState state;          /* the helper thread's alone (large for its stack) */
    static LabLiveTree tree;
    static PlayTree compact;
    LabLiveProgress progress = { 0 };
    bool have_state = lab_live_read_state(helper.folder, &state);
    bool have_progress = lab_live_read_progress(helper.folder, &progress);
    bool have_tree = read_tree(&tree);
    if (have_tree) compact_tree(&tree, &compact);
    int status = 0;
    pid_t done = helper.child > 0 ? waitpid(helper.child, &status, WNOHANG) : -1;
    bool died = helper.child <= 0 || done == helper.child || (done < 0 && errno == ECHILD);
    if (died) helper.child = -1;
    bool late = seconds_now() > helper.limit;

    pthread_mutex_lock(&lock);
    BotSearchResult *r = &shared.result;
    bool mine = shared.serial == helper.serial && r->status == BOT_SEARCH_RUNNING;
    bool ended = false;
    if (mine && have_state) {
        const char *bot = state.bot_white[0] && strcmp(state.bot_white, "Player") ? state.bot_white : state.bot_black;
        snprintf(r->bot, sizeof r->bot, "%s", bot);
        r->max_depth = (int)state.maximum_depth;
        r->working_depth = (int)state.working_depth;
        r->depth = (int)state.completed_depth;
        if (state.completed_depth >= 1) {
            const LabLiveIteration *it = &state.iteration[state.completed_depth];
            r->score_cp = it->score_cp;
            r->pv_length = it->pv_length;
            memcpy(r->pv_san, it->pv_san, sizeof r->pv_san);
            memcpy(r->pv_uci, it->pv_uci, sizeof r->pv_uci);
            r->stats = it->stats;
            if (it->stats.nodes_visited > r->nodes) { r->nodes = it->stats.nodes_visited; r->seconds = it->stats.seconds; }
        }
        if (state.phase == LAB_LIVE_ERROR) {
            r->status = BOT_SEARCH_FAILED;
            as_sentence(r->error, sizeof r->error, state.error[0] ? state.error : "The bot's search failed");
            ended = true;
        } else if (state.search_finished && state.own_uci[0]) {
            r->status = BOT_SEARCH_DONE;
            snprintf(r->move, sizeof r->move, "%s", state.own_uci);
            ended = true;
        }
    }
    /* The running count, read after the state: never older than the depth it follows. */
    if (mine && have_progress && progress.nodes >= r->nodes) { r->nodes = progress.nodes; r->seconds = progress.seconds; }
    if (mine && have_tree) r->tree = compact;
    if (mine && !ended && late && r->depth >= 1 && r->pv_length >= 1) {
        r->status = BOT_SEARCH_DONE;     /* overran: the last completed depth's move stands */
        r->watchdog = true;
        snprintf(r->move, sizeof r->move, "%s", r->pv_uci[0]);
        ended = true;
    }
    if (mine && !ended && (died || late)) {
        r->status = BOT_SEARCH_FAILED;
        snprintf(r->error, sizeof r->error, "%s", died ? "The bot's search stopped by itself." : "The bot did not answer in time.");
        ended = true;
    }
    bool failed = mine && r->status == BOT_SEARCH_FAILED;
    bool watchdog = mine && r->watchdog;
    pthread_mutex_unlock(&lock);

    if (ended) {
        if (died && WIFEXITED(status)) printf("Bot search %u: the worker ended with status %d\n", helper.id, WEXITSTATUS(status));
        if (died && WIFSIGNALED(status)) printf("Bot search %u: the worker ended by signal %d\n", helper.id, WTERMSIG(status));
        if (watchdog) printf("Bot search %u: the worker overran its time by %.0f s; the last completed depth's move stands\n", helper.id, OVERRUN_SECONDS);
        if (failed) print_log_tail(helper.id);
        fflush(stdout);
    }
    return ended || !mine;
}

static void *helper_main(void *unused)
{
    (void)unused;
    static char moves[4096], bot[64], base[200];   /* the thread's copy of the newest start */
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!shared.quit && shared.serial == helper.serial && helper.child <= 0)
            pthread_cond_wait(&wake, &lock);        /* no worker: sleep until a request */
        bool quit = shared.quit, changed = shared.serial != helper.serial, run = shared.run;
        unsigned serial = shared.serial, id = shared.id;
        int depth = shared.depth, time_ms = shared.time_ms;
        if (changed && run) {
            memcpy(moves, shared.moves, sizeof moves);
            memcpy(bot, shared.bot, sizeof bot);
            memcpy(base, shared.base, sizeof base);
        }
        pthread_mutex_unlock(&lock);

        if (quit || changed) {
            stop_worker();
            helper.serial = serial;
            if (quit) break;
            if (run) start_worker(id, moves, bot, base, depth, time_ms);
        }
        if (helper.child > 0) {
            if (read_worker()) stop_worker();
            else sleep_seconds(POLL_SECONDS);
        }
    }
    return NULL;
}

bool bot_search_init(void)
{
    if (thread_started) return true;
    pthread_mutex_lock(&lock);
    shared.quit = false;
    pthread_mutex_unlock(&lock);
    helper.serial = shared.serial;
    thread_started = pthread_create(&thread, NULL, helper_main, NULL) == 0;
    if (!thread_started) { printf("Bot search: cannot start its helper thread\n"); fflush(stdout); }
    return thread_started;
}

void bot_search_start(unsigned id, const char *moves, const char *bot, int depth, int time_ms)
{
    bool ready = bot_search_init();
    const char *base = getenv("LAB_LIVE_DIR");      /* read here, on the caller's thread */
    pthread_mutex_lock(&lock);
    shared.id = id;
    if (snprintf(shared.base, sizeof shared.base, "%s", base && *base ? base : "/tmp") >= (int)sizeof shared.base)
        shared.base[0] = 0;                         /* too long: the search fails, with a line in the log */
    snprintf(shared.moves, sizeof shared.moves, "%s", moves ? moves : "");
    snprintf(shared.bot, sizeof shared.bot, "%s", bot ? bot : "");
    shared.depth = depth;
    shared.time_ms = time_ms;
    shared.run = ready;
    shared.serial++;
    memset(&shared.result, 0, sizeof shared.result);
    shared.result.id = id;
    shared.result.status = ready ? BOT_SEARCH_RUNNING : BOT_SEARCH_FAILED;
    shared.result.max_depth = depth;
    snprintf(shared.result.bot, sizeof shared.result.bot, "%s", shared.bot);
    if (!ready) snprintf(shared.result.error, sizeof shared.result.error, "The bot's search could not start.");
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

void bot_search_stop(void)
{
    pthread_mutex_lock(&lock);
    if (shared.run || shared.result.id) {
        shared.run = false;
        shared.serial++;
        memset(&shared.result, 0, sizeof shared.result);
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&lock);
}

void bot_search_poll(BotSearchResult *out)
{
    pthread_mutex_lock(&lock);
    *out = shared.result;
    pthread_mutex_unlock(&lock);
}

void bot_search_close(void)
{
    if (!thread_started) return;
    pthread_mutex_lock(&lock);
    shared.quit = true;
    shared.run = false;
    memset(&shared.result, 0, sizeof shared.result);
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    thread_started = false;
}

int bot_search_worker_pid(void)
{
    pthread_mutex_lock(&lock);
    int pid = shared.pid;
    pthread_mutex_unlock(&lock);
    return pid;
}

bool bot_search_folder(char *out, size_t size)
{
    pthread_mutex_lock(&lock);
    snprintf(out, size, "%s", shared.folder);
    pthread_mutex_unlock(&lock);
    return out[0] != 0;
}

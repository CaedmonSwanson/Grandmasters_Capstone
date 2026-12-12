/*
 * talk_session.c - make talk_session: records the stored search the bot pages and the tree slides show
 * (bot.md 2.3), on the machine that will show it.
 *
 *     build/talk_session [--conf FILE] [--out DIR]      (defaults config/talk_session.conf, talk_session)
 *
 * It reads the recipe (the game's moves from the start, the depth, the recording's capacity, the time
 * limit, the bot, the opponent's name and the label), checks the position (White to move, a legal move
 * to make), runs build/live_game_worker on it into DIR.new (the worker records the search as a game
 * turn, exactly as play mode does), waits for the search to finish, checks it (the recipe's depth
 * completed, a move chosen, every depth file's fingerprint), names the opponent in its state, writes
 * session.txt (the recipe's keys, the machine, when, how long, how many positions, the move) and only
 * then puts DIR.new in DIR's place. A failure leaves the old DIR as it was and ends with status 1; a
 * bad recipe with status 2. LAB_LIVE_DIR and LAB_WORKER_CPUS reach the worker unchanged.
 */
#define _XOPEN_SOURCE 700
#include "../chess.h"
#include "../bot_fight/rules.h"
#include "../visual_lab/live/live_data.h"

#include <errno.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char moves[4096], bot[64], opponent[48], label[96], origin[256];
    int depth, capacity, time_ms;
} Recipe;

static void trim(char *s)
{
    char *start = s;
    while (*start == ' ' || *start == '\t') start++;
    memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
}

static bool read_recipe(const char *path, Recipe *r)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "talk_session: cannot read %s\n", path); return false; }
    memset(r, 0, sizeof *r);
    char line[4096];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#' || !strchr(line, '=')) continue;
        char *value = strchr(line, '=');
        *value++ = 0;
        trim(line);
        trim(value);
        if (!strcmp(line, "moves")) snprintf(r->moves, sizeof r->moves, "%s", value);
        else if (!strcmp(line, "depth")) r->depth = atoi(value);
        else if (!strcmp(line, "capacity")) r->capacity = atoi(value);
        else if (!strcmp(line, "time_ms")) r->time_ms = atoi(value);
        else if (!strcmp(line, "bot")) snprintf(r->bot, sizeof r->bot, "%s", value);
        else if (!strcmp(line, "opponent")) snprintf(r->opponent, sizeof r->opponent, "%s", value);
        else if (!strcmp(line, "label")) snprintf(r->label, sizeof r->label, "%s", value);
        else if (!strcmp(line, "origin")) snprintf(r->origin, sizeof r->origin, "%s", value);
    }
    fclose(f);
    if (r->depth < 1 || r->depth > LAB_LIVE_DEPTH || r->time_ms < 1 || r->capacity < 0) {
        fprintf(stderr, "talk_session: %s needs depth (1 to %d), time_ms and capacity\n", path, LAB_LIVE_DEPTH);
        return false;
    }
    return true;
}

/* The position must have White to move and a move to make: the bot pages read the search from White's side. */
static bool check_position(const Recipe *r)
{
    static FightBoard board;
    zobrist_init();                                     /* the replay's repetition check needs the keys */
    fight_board_init(&board);
    if (*r->moves && !fight_opening_play(&board, r->moves)) { fprintf(stderr, "talk_session: the recipe's moves are not a legal game\n"); return false; }
    if (board.state.turn != WHITE) {
        fprintf(stderr, "talk_session: refused: after the recipe's moves Black is to move; the stored search must have White to move\n");
        return false;
    }
    chess_move_list_t legal;
    generate_legal_moves(&board.state, &legal);
    if (legal.count == 0) { fprintf(stderr, "talk_session: refused: the recipe's position has no legal move\n"); return false; }
    return true;
}

static int remove_entry(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)st; (void)flag; (void)ftw;
    return remove(path);
}

static void remove_tree(const char *dir)
{
    struct stat st;
    if (!stat(dir, &st)) nftw(dir, remove_entry, 16, FTW_DEPTH | FTW_PHYS);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

/* This machine's name: the Pi's model, else the Mac's processor. */
static void machine_name(char *out, size_t size)
{
    snprintf(out, size, "this machine");
    FILE *f = fopen("/proc/device-tree/model", "r");
    if (f) {
        size_t n = fread(out, 1, size - 1, f);
        out[n] = 0;
        fclose(f);
        trim(out);
        return;
    }
    f = popen("sysctl -n machdep.cpu.brand_string 2>/dev/null", "r");
    if (!f) return;
    char line[128];
    if (fgets(line, sizeof line, f)) { trim(line); if (*line) snprintf(out, size, "%s", line); }
    pclose(f);
}

/* Runs the worker and waits for its search: true with the finished state in s. */
static bool record(const Recipe *r, const char *dir, LabLiveState *s)
{
    char log_path[1200], depth[16], time_ms[16], capacity[16];
    snprintf(log_path, sizeof log_path, "%s/worker.log", dir);
    snprintf(depth, sizeof depth, "%d", r->depth);
    snprintf(time_ms, sizeof time_ms, "%d", r->time_ms);
    snprintf(capacity, sizeof capacity, "%d", r->capacity);
    fflush(stdout);
    pid_t child = fork();
    if (child < 0) { perror("talk_session: fork"); return false; }
    if (child == 0) {
        FILE *log = freopen(log_path, "w", stdout);
        if (log) dup2(fileno(stdout), STDERR_FILENO);
        const char *argv[16] = { "build/live_game_worker", "--session", dir, "--search", r->moves, "--depth", depth,
                                 "--time-ms", time_ms, "--capacity", capacity, NULL };
        if (*r->bot) { argv[11] = "--bot"; argv[12] = r->bot; argv[13] = NULL; }
        execv(argv[0], (char *const *)argv);
        fprintf(stderr, "talk_session: cannot run %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    double started = now(), limit = r->time_ms / 1000.0 + 30;
    bool done = false, exited = false;
    int status = 0;
    while (!done && now() - started < limit) {
        struct timespec pause = { 0, 100000000 };
        nanosleep(&pause, NULL);
        if (lab_live_read_turn(dir, 0, s) && (s->search_finished || s->phase == LAB_LIVE_ERROR)) done = true;
        if (waitpid(child, &status, WNOHANG) == child) { exited = true; break; }
    }
    if (!exited) {                                      /* it waits to be stopped once its move is out */
        kill(child, SIGTERM);
        waitpid(child, &status, 0);
    }
    if (!lab_live_read_turn(dir, 0, s)) { fprintf(stderr, "talk_session: the worker wrote no state (see %s)\n", log_path); return false; }
    if (!s->search_finished) {
        fprintf(stderr, "talk_session: the search did not finish within %.0f s (see %s)\n", limit, log_path);
        return false;
    }
    return true;
}

/* The search must be the recipe's: its depth completed, a move chosen, every depth file the one the state names. */
static bool check_search(const Recipe *r, const char *dir, const LabLiveState *s)
{
    if ((int)s->completed_depth != r->depth) {
        fprintf(stderr, "talk_session: depth %u completed, the recipe asks for %d (raise time_ms or lower depth)\n", s->completed_depth, r->depth);
        return false;
    }
    if (s->own_from < 0 || !s->own_san[0]) { fprintf(stderr, "talk_session: the search chose no move\n"); return false; }
    for (int d = 1; d <= r->depth; d++) {
        char path[1200];
        if (!lab_live_trace_path(path, sizeof path, dir, 0, (unsigned)d) || lab_live_fingerprint(path) != s->iteration[d].trace_fingerprint) {
            fprintf(stderr, "talk_session: depth %d's file does not match the state\n", d);
            return false;
        }
    }
    return true;
}

static bool write_words(const Recipe *r, const char *dir, const LabLiveState *s, const char *machine)
{
    char path[1200], when[32];
    snprintf(path, sizeof path, "%s/session.txt", dir);
    time_t t = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", localtime(&t));
    FILE *f = fopen(path, "w");
    if (!f) return false;
    const LabSearchStats *st = &s->iteration[r->depth].stats;
    fprintf(f, "# The stored search, written by build/talk_session from config/talk_session.conf (bot.md 2.3).\n");
    fprintf(f, "moves    = %s\ndepth    = %d\ncapacity = %d\ntime_ms  = %d\nbot      = %s\nopponent = %s\nlabel    = %s\norigin   = %s\n",
            r->moves, r->depth, r->capacity, r->time_ms, r->bot, r->opponent, r->label, r->origin);
    fprintf(f, "machine  = %s\nrecorded = %s\nseconds  = %.1f\npositions = %llu\nown_san  = %s\n", machine, when, st->seconds,
            (unsigned long long)st->nodes_visited, s->own_san);
    return fclose(f) == 0;
}

int main(int argc, char **argv)
{
    const char *conf = "config/talk_session.conf", *out = "talk_session";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--conf") && i + 1 < argc) conf = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else { fprintf(stderr, "usage: build/talk_session [--conf FILE] [--out DIR]\n"); return 2; }
    }
    Recipe r;
    if (!read_recipe(conf, &r) || !check_position(&r)) return 2;

    char fresh[1100], old[1100];
    snprintf(fresh, sizeof fresh, "%s.new", out);
    snprintf(old, sizeof old, "%s.old", out);
    remove_tree(fresh);
    if (mkdir(fresh, 0755) && errno != EEXIST) { fprintf(stderr, "talk_session: cannot make %s\n", fresh); return 1; }
    static LabLiveState s;
    double started = now();
    if (!record(&r, fresh, &s) || !check_search(&r, fresh, &s)) {
        remove_tree(fresh);
        fprintf(stderr, "talk_session: nothing changed in %s\n", out);
        return 1;
    }
    snprintf(s.bot_black, sizeof s.bot_black, "%s", *r.opponent ? r.opponent : "Player");   /* the worker writes "Player" */
    char machine[128];
    machine_name(machine, sizeof machine);
    if (!lab_live_write_turn(fresh, &s) || !lab_live_write_state(fresh, &s) || !write_words(&r, fresh, &s, machine)) {
        remove_tree(fresh);
        fprintf(stderr, "talk_session: cannot write the session's files; nothing changed in %s\n", out);
        return 1;
    }
    remove_tree(old);
    struct stat st;
    if ((!stat(out, &st) && rename(out, old)) || rename(fresh, out)) {
        fprintf(stderr, "talk_session: cannot put %s in place of %s: %s\n", fresh, out, strerror(errno));
        return 1;
    }
    remove_tree(old);
    const LabSearchStats *last = &s.iteration[r.depth].stats;
    printf("Talk session %s: depth %u, move %s, %llu positions in %.1f s on %s (%.1f s in all)\n", out, s.completed_depth,
           s.own_san, (unsigned long long)last->nodes_visited, last->seconds, machine, now() - started);
    return 0;
}

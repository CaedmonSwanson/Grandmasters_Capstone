/*
 * engine_bench.c - the benchmark behind the engine slides: build/engine_bench (engine.md 2.2).
 *
 * It links the handwritten engine as the bot's search uses it (the worker's plain chess.o, the
 * rules, the piece tables compiled plain) and measures it on real positions: the full move tree
 * below 44 positions from the bot's own games against Stockfish (tools/engine_bench_data/games.txt),
 * exactly 1,000,000 positions as tools/engine_bench_data/plan.txt lists them. "A position" is one
 * make, one move generation and one evaluation. The walk runs in eight variants that differ only in
 * what is done at the last ply (970,000-odd leaves), so the cost of each call inside the real walk
 * comes out by subtraction and the parts add up to the whole; one warm-up round, then seven, the
 * best of each kept. Before any timing it checks itself: every subtree count of the plan, the first
 * draft's filter against under_check_vectors on every position, and perft on six published
 * positions. If any check fails it writes no file and exits with status 1.
 *
 * The results are "key = value" lines (engine.md 2.2.8) written to --out under a temporary name and
 * renamed when every check passed; the slides read them through visual_lab/talk/engine_results.c.
 * It also times the bot a visitor plays (pc_tb_killer_TT_ID_PV_SEE) searching the 12 positions of
 * tools/engine_bench_data/ladder.txt to depth 7, the engine alone (search.c compiled plain).
 * --only ladder runs every bot of the registry on a positions file (--ladder-file, --ladder-depth,
 * each search in a child killed after --ladder-timeout seconds and then recorded as a timeout) and
 * writes the ladder's own file for the bot slides.
 * Modes: --make-plan (writes plan.txt once), --only walk,perft,search, --smoke (one round over the
 * first 20,000 positions, perft one ply less, the search to depth 4, for make check), --rounds N,
 * --cpu N (Linux: pin to a core). Not in this version yet (lanes eng-bench-b, eng-live): the calls
 * alone, the counting build, the search through the worker, the squares pass, --live.
 */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "../chess.h"
#include "../search.h"
#include "../bot_registry.h"
#include "../piece_tables.h"
#include "../bot_fight/rules.h"
#include "../visual_lab/play/play_position.h"
#include "../visual_lab/talk/engine_results.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <signal.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <pthread.h>
#include <pthread/qos.h>
#endif
#ifdef __linux__
#include <sched.h>
#endif

#ifndef ENGINE_BENCH_FLAGS
#define ENGINE_BENCH_FLAGS "unknown"
#endif

#define GAMES_FILE "tools/engine_bench_data/games.txt"
#define PLAN_FILE "tools/engine_bench_data/plan.txt"
#define LADDER_FILE "tools/engine_bench_data/ladder.txt"
#define SEARCH_BOT "pc_tb_killer_TT_ID_PV_SEE"     /* the bot a visitor plays */
#define SEARCH_DEPTH 7
#define PLAN_POSITIONS 1000000ull
#define MAX_GAMES 64
#define MAX_PLIES 512
#define MAX_SAMPLES 2000
#define MAX_ENTRIES 128

/* ---- the clock ---- */

static uint64_t now_ns(void)
{
#ifdef __APPLE__
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
#endif
}

static volatile uint64_t sink;        /* every result goes here, so the compiler keeps every call */

static void die(const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    fprintf(stderr, "engine_bench: ");
    vfprintf(stderr, format, ap);
    fprintf(stderr, "\nengine_bench: no file written\n");
    va_end(ap);
    exit(1);
}

/* ---- the corpus: the games, replayed with the engine, and the sample positions ---- */

typedef struct { char id[8]; int plies; char move[MAX_PLIES][6]; } Game;
typedef struct { int game, ply; } Sample;

static Game games[MAX_GAMES];
static int game_count;
static Sample samples[MAX_SAMPLES];
static int sample_count;
static struct { int in_check, castle, en_passant, promotion; double candidates, legal; } corpus;

static void candidates(chess_state_t *s, chess_move_list_t *list)       /* chess.c:890-899 without the filter */
{
    list->count = 0;
    uint64_t pieces = s->color_bitmask[s->turn];
    while (pieces) {
        unsigned sq = (unsigned)__builtin_ctzll(pieces);
        pieces &= pieces - 1;
        generate_piece_moves(s, list, (uint8_t)sq);
    }
}

/* The first draft's filter (DECISIONS 6.2): the full scan of under_attack for every candidate,
 * which is the first branch of under_check_vectors (chess.c:747-754) applied to all of them. */
static void naive_filter(chess_state_t *s, chess_move_list_t *list)
{
    uint16_t keep = 0;
    for (uint16_t i = 0; i < list->count; i++) {
        chess_move_t m = list->moves[i];
        uint8_t king = (s->board[m.from] & 7) == KING ? m.to : s->king_sq[s->turn];
        if (!under_attack(s, king, m, true)) list->moves[keep++] = m;   /* chess.c:456: the full scan */
    }
    list->count = keep;
}

static void load_games(void)
{
    FILE *f = fopen(GAMES_FILE, "r");
    if (!f) die("%s cannot be read (run from demo_phase2_RPI5)", GAMES_FILE);
    static char line[16384];
    while (fgets(line, sizeof line, f) && game_count < MAX_GAMES) {
        if (strncmp(line, "game ", 5)) continue;
        Game *g = &games[game_count];
        char white[64], black[64], result[16];
        int book, used = 0;
        if (sscanf(line, "game %7s %63s %63s %15s %d %n", g->id, white, black, result, &book, &used) < 5) continue;
        for (char *at = line + used; g->plies < MAX_PLIES && sscanf(at, "%5s%n", g->move[g->plies], &used) == 1; at += used) g->plies++;
        game_count++;
    }
    fclose(f);
    if (game_count == 0) die("%s holds no games", GAMES_FILE);
}

/* The position of game g after ply plies, replayed with the engine's own rules. */
static void position(int g, int plies, chess_state_t *s)
{
    chess_init(s);
    for (int p = 0; p < plies; p++) {
        chess_move_t m;
        if (!fight_parse_move(s, games[g].move[p], &m)) die("game %s: %s at ply %d is not legal", games[g].id, games[g].move[p], p + 1);
        make_bot_move(s, m);
    }
}

static int game_index(const char *id)
{
    for (int g = 0; g < game_count; g++)
        if (!strcmp(games[g].id, id)) return g;
    return -1;
}

/* After plies 8, 12, 16 ... of each game, and every position with a legal en passant (engine.md 2.2.2). */
static void find_samples(void)
{
    static chess_state_t s;
    for (int g = 0; g < game_count; g++) {
        chess_init(&s);
        for (int p = 1; p <= games[g].plies; p++) {
            chess_move_t m;
            if (!fight_parse_move(&s, games[g].move[p - 1], &m)) die("game %s: %s at ply %d is not legal", games[g].id, games[g].move[p - 1], p);
            make_bot_move(&s, m);
            chess_move_list_t legal, cand;
            generate_legal_moves(&s, &legal);
            if (legal.count == 0) break;
            bool castle = false, ep = false, promotion = false;
            for (int i = 0; i < legal.count; i++) {
                castle |= legal.moves[i].type == 16 || legal.moves[i].type == 17;
                ep |= legal.moves[i].type == 32;
                promotion |= legal.moves[i].type >= 1 && legal.moves[i].type <= 4;
            }
            if (p < 8 || (p % 4 && !ep) || sample_count >= MAX_SAMPLES) continue;
            samples[sample_count++] = (Sample){ g, p };
            chess_move_t none = { 0 };
            candidates(&s, &cand);
            corpus.in_check += under_attack(&s, s.king_sq[s.turn], none, false);
            corpus.castle += castle;
            corpus.en_passant += ep;
            corpus.promotion += promotion;
            corpus.candidates += cand.count;
            corpus.legal += legal.count;
        }
    }
    if (corpus.castle < 3 || corpus.en_passant < 3 || corpus.promotion < 3)
        die("the corpus has too few positions with a castle (%d), en passant (%d) or promotion (%d)", corpus.castle, corpus.en_passant,
            corpus.promotion);
}

/* ---- the plan: whole subtrees below sample positions, exactly 1,000,000 positions ---- */

typedef struct { int game, ply, depth; uint64_t count; chess_state_t root; } Entry;
static Entry *entry;
static int entry_count;
static uint64_t plan_leaves, plan_interior;

/* Every position 1 to depth plies below s (s itself is not counted). */
static uint64_t count_below(chess_state_t *s, int depth)
{
    chess_move_list_t list;
    generate_legal_moves(s, &list);
    if (depth == 1) return list.count;
    uint64_t n = list.count;
    for (int i = 0; i < list.count; i++) {
        chess_move_undo_t u = make_bot_move(s, list.moves[i]);
        n += count_below(s, depth - 1);
        undo_bot_move(s, list.moves[i], u);
    }
    return n;
}

static int make_plan(void)
{
    static bool used[MAX_SAMPLES];
    static chess_state_t s;
    FILE *out = fopen(PLAN_FILE ".new", "w");
    if (!out) die("%s.new cannot be written", PLAN_FILE);
    fprintf(out, "# The million positions of the engine benchmark (build/engine_bench --make-plan; engine.md 2.2.3).\n"
                 "# One line an entry: entry <game> <ply> <depth> <count>; count is every position 1 to depth plies below\n"
                 "# the position after <ply> plies of <game> in games.txt. The entries add up to exactly 1,000,000.\n");
    uint64_t total = 0;
    int n = 0;
    for (int depth = 3; depth >= 1 && total < PLAN_POSITIONS; depth--) {
        int first = depth == 3 ? 5 : 0, step = depth == 3 ? 11 : 1;
        for (int i = first; i < sample_count && total < PLAN_POSITIONS; i += step) {
            if (used[i]) continue;
            position(samples[i].game, samples[i].ply, &s);
            uint64_t c = count_below(&s, depth);
            uint64_t left = PLAN_POSITIONS - total;
            if (c > left || (depth == 1 && left - c == 1)) continue;    /* never leave a gap of one */
            used[i] = true;
            total += c;
            n++;
            fprintf(out, "entry %s %d %d %" PRIu64 "\n", games[samples[i].game].id, samples[i].ply, depth, c);
        }
    }
    fclose(out);
    if (total != PLAN_POSITIONS) { remove(PLAN_FILE ".new"); die("the plan adds up to %" PRIu64 ", not 1,000,000", total); }
    if (rename(PLAN_FILE ".new", PLAN_FILE)) die("%s cannot be written", PLAN_FILE);
    printf("engine_bench: %s: %d entries, exactly 1,000,000 positions\n", PLAN_FILE, n);
    return 0;
}

static void load_plan(uint64_t limit)
{
    FILE *f = fopen(PLAN_FILE, "r");
    if (!f) die("%s cannot be read (build/engine_bench --make-plan writes it)", PLAN_FILE);
    entry = calloc(MAX_ENTRIES, sizeof *entry);
    if (!entry) die("out of memory");
    char line[256], id[8];
    uint64_t total = 0;
    while (fgets(line, sizeof line, f) && entry_count < MAX_ENTRIES && total < limit) {
        Entry *e = &entry[entry_count];
        if (sscanf(line, "entry %7s %d %d %" SCNu64, id, &e->ply, &e->depth, &e->count) != 4) continue;
        e->game = game_index(id);
        if (e->game < 0 || e->depth < 1 || e->depth > 4) die("%s: entry %s %d is not in the corpus", PLAN_FILE, id, e->ply);
        position(e->game, e->ply, &e->root);
        total += e->count;
        entry_count++;
    }
    fclose(f);
    if (limit >= PLAN_POSITIONS && total != PLAN_POSITIONS) die("%s adds up to %" PRIu64 ", not 1,000,000", PLAN_FILE, total);
}

/* ---- the walk ---- */

typedef enum { LEAF_NONE, LEAF_PAIR, LEAF_CANDIDATES, LEAF_GENERATE, LEAF_NAIVE,
               LEAF_GENERATE_EVAL, LEAF_NAIVE_EVAL, LEAF_MOVES_ONLY, LEAF_KINDS } LeafWork;
static const char *const variant_name[LEAF_KINDS] = { "interior", "pair", "candidates", "generate", "naive", "generate_eval",
                                                       "naive_eval", "moves_only" };
static uint64_t walked_leaves, walked_interior, filter_mismatch;
static bool checking;                 /* the first walk: also compare the two filters at every position */

static void check_filters(chess_state_t *s, const chess_move_list_t *legal)
{
    chess_move_list_t cand, naive, vector;
    candidates(s, &cand);
    naive = cand;
    vector = cand;
    naive_filter(s, &naive);
    under_check_vectors(s, &vector);
    bool same = naive.count == vector.count && vector.count == legal->count;
    for (int i = 0; same && i < legal->count; i++)
        same = naive.moves[i].from == legal->moves[i].from && naive.moves[i].to == legal->moves[i].to &&
               naive.moves[i].type == legal->moves[i].type;
    filter_mismatch += !same;
}

/* What is done at a leaf (the last ply below an entry), by variant. */
static inline void leaf(chess_state_t *s, chess_move_t m, LeafWork work)
{
    chess_move_undo_t u = make_bot_move(s, m);
    chess_move_list_t list;
    switch (work) {
    case LEAF_CANDIDATES: candidates(s, &list); sink += list.count; break;
    case LEAF_GENERATE: case LEAF_MOVES_ONLY: generate_legal_moves(s, &list); sink += list.count; break;
    case LEAF_NAIVE: candidates(s, &list); naive_filter(s, &list); sink += list.count; break;
    case LEAF_GENERATE_EVAL: generate_legal_moves(s, &list); sink += list.count + (uint64_t)piece_table_eval(s); break;
    case LEAF_NAIVE_EVAL: candidates(s, &list); naive_filter(s, &list); sink += list.count + (uint64_t)piece_table_eval(s); break;
    default: break;
    }
    if (checking) { generate_legal_moves(s, &list); check_filters(s, &list); }
    undo_bot_move(s, m, u);
}

/* The positions below s down to depth plies. A position above the last ply is made, generated and
 * evaluated (not evaluated in LEAF_MOVES_ONLY), then its moves are tried; at the last ply the
 * variant's work is done. LEAF_NONE counts the leaves from their parent's list without making them. */
static void walk_entry(chess_state_t *s, int depth, LeafWork work)   /* TALK-LINK: the walk */
{
    chess_move_list_t list;
    generate_legal_moves(s, &list);
    if (checking) check_filters(s, &list);
    if (depth == 1) {
        walked_leaves += list.count;
        if (work == LEAF_NONE) { sink += list.count; return; }
        for (int i = 0; i < list.count; i++) leaf(s, list.moves[i], work);
        return;
    }
    for (int i = 0; i < list.count; i++) {
        chess_move_undo_t u = make_bot_move(s, list.moves[i]);
        walked_interior++;
        if (work != LEAF_MOVES_ONLY) sink += (uint64_t)piece_table_eval(s);
        walk_entry(s, depth - 1, work);
        undo_bot_move(s, list.moves[i], u);
    }
}

/* One pass over the plan in one variant; seconds. The root states are copied once a pass. */
static double walk(LeafWork work, uint64_t *leaves, uint64_t *interior)
{
    static chess_state_t s;
    walked_leaves = walked_interior = 0;
    uint64_t t0 = now_ns();
    for (int e = 0; e < entry_count; e++) {
        s = entry[e].root;
        walk_entry(&s, entry[e].depth, work);
    }
    uint64_t t1 = now_ns();
    if (leaves) *leaves = walked_leaves;
    if (interior) *interior = walked_interior;
    return (double)(t1 - t0) * 1e-9;
}

/* The first walk checks every entry's count and both filters on every position; it is the warm-up. */
static void check_plan(void)
{
    static chess_state_t s;
    checking = true;
    for (int e = 0; e < entry_count; e++) {
        s = entry[e].root;
        walked_leaves = walked_interior = 0;
        walk_entry(&s, entry[e].depth, LEAF_GENERATE_EVAL);
        if (walked_leaves + walked_interior != entry[e].count)
            die("plan entry %s %d: %" PRIu64 " positions, the plan says %" PRIu64 " (did the engine's rules change?)", games[entry[e].game].id,
                entry[e].ply, walked_leaves + walked_interior, entry[e].count);
        plan_leaves += walked_leaves;
        plan_interior += walked_interior;
    }
    checking = false;
    if (filter_mismatch) die("the first draft's filter and under_check_vectors disagree on %" PRIu64 " positions", filter_mismatch);
}

/* ---- perft on six published positions ---- */

typedef struct { const char *name, *fen; int depth; uint64_t expect[6]; uint64_t got[6]; double seconds; bool ok; } Perft;
static Perft perft[6] = {
    { .name = "start", .fen = NULL, .depth = 5, .expect = { 20, 400, 8902, 197281, 4865609 } },
    { .name = "kiwipete", .fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq -", .depth = 4, .expect = { 48, 2039, 97862, 4085603 } },
    { .name = "position3", .fen = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - -", .depth = 5, .expect = { 14, 191, 2812, 43238, 674624 } },
    { .name = "position4", .fen = "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq -", .depth = 4, .expect = { 6, 264, 9467, 422333 } },
    { .name = "position5", .fen = "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ -", .depth = 4, .expect = { 44, 1486, 62379, 2103487 } },
    { .name = "position6", .fen = "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - -", .depth = 4, .expect = { 46, 2079, 89890, 3894594 } },
};

static void perft_count(chess_state_t *s, int ply, int depth, uint64_t *count)
{
    chess_move_list_t list;
    generate_legal_moves(s, &list);
    count[ply] += list.count;                           /* the next ply, counted from this list */
    if (ply + 1 >= depth) return;
    for (int i = 0; i < list.count; i++) {
        chess_move_undo_t u = make_bot_move(s, list.moves[i]);
        perft_count(s, ply + 1, depth, count);
        undo_bot_move(s, list.moves[i], u);
    }
}

static bool measure_perft(int less)
{
    static chess_state_t s;
    bool all = true;
    for (int i = 0; i < 6; i++) {
        Perft *p = &perft[i];
        int depth = p->depth - less;
        if (!p->fen) chess_init(&s);
        else if (!play_position_from_fen(p->fen, &s)) die("perft %s: the FEN does not read", p->name);
        memset(p->got, 0, sizeof p->got);
        uint64_t t0 = now_ns();
        perft_count(&s, 0, depth, p->got);
        p->seconds = (double)(now_ns() - t0) * 1e-9;
        p->ok = true;
        for (int d = 0; d < depth; d++) p->ok = p->ok && p->got[d] == p->expect[d];
        if (!p->ok) fprintf(stderr, "engine_bench: perft %s at depth %d: %" PRIu64 ", expected %" PRIu64 "\n", p->name, depth,
                            p->got[depth - 1], p->expect[depth - 1]);
        all = all && p->ok;
    }
    return all;
}

/* ---- the bots' searches: positions files, one search, the bot's speed, the ladder ---- */

/* A positions file: "position <name> <the moves from the start position, in UCI>" a line. */
#define MAX_POSITIONS 64
typedef struct { char name[48]; chess_state_t state; } NamedPosition;
static NamedPosition *named;
static int named_count;

static void load_positions(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) die("%s cannot be read", path);
    named = calloc(MAX_POSITIONS, sizeof *named);
    if (!named) die("out of memory");
    static char line[8192];
    while (fgets(line, sizeof line, f) && named_count < MAX_POSITIONS) {
        NamedPosition *p = &named[named_count];
        int used = 0;
        if (strncmp(line, "position ", 9) || sscanf(line, "position %47s %n", p->name, &used) < 1 || !used) continue;
        chess_init(&p->state);
        char uci[8];
        for (char *at = line + used; sscanf(at, "%7s%n", uci, &used) == 1; at += used) {
            chess_move_t m;
            if (!fight_parse_move(&p->state, uci, &m)) die("%s: %s: %s is not legal there", path, p->name, uci);
            make_bot_move(&p->state, m);
        }
        named_count++;
    }
    fclose(f);
    if (named_count == 0) die("%s holds no positions", path);
}

typedef struct { uint64_t nodes, leaves, tt_hits; double seconds; int completed; int found; } SearchResult;

/* One search as the program that plays starts a turn: a zeroed context, a fresh table (init_tt), no
 * time limit; the nodes are the engine's own count. */
static SearchResult search_once(const BotEntry *bot, const chess_state_t *root, int depth)
{
    static chess_state_t s;
    s = *root;
    SearchResult r = { 0 };
    SearchContext ctx;
    memset(&ctx, 0, sizeof ctx);
    init_tt(&ctx);
    if (!ctx.table) return r;
    chess_move_t move = { 0 };
    uint64_t t0 = now_ns();
    r.found = bot->choose(&ctx, &s, &move, depth);
    r.seconds = (double)(now_ns() - t0) * 1e-9;
    r.nodes = ctx.nodes_visited;
    r.leaves = ctx.leaves_visited;
    r.tt_hits = ctx.tt_hits;
    r.completed = ctx.completed_iteration_depth;
    free_tt(&ctx);
    return r;
}

/* The same search in a child process that reports through a pipe and is killed after timeout seconds,
 * so a slow bot can neither stop the run nor be averaged in: false is a timeout (or a crash). */
static bool search_child(const BotEntry *bot, const chess_state_t *root, int depth, double timeout, SearchResult *out)
{
    int fd[2];
    if (pipe(fd)) die("no pipe");
    fflush(stdout);
    pid_t pid = fork();
    if (pid < 0) die("cannot fork");
    if (pid == 0) {
        close(fd[0]);
        SearchResult r = search_once(bot, root, depth);
        ssize_t written = write(fd[1], &r, sizeof r);
        _exit(written == (ssize_t)sizeof r ? 0 : 1);
    }
    close(fd[1]);
    struct pollfd wait_for = { .fd = fd[0], .events = POLLIN };
    bool ok = poll(&wait_for, 1, (int)(timeout * 1000)) > 0 && read(fd[0], out, sizeof *out) == (ssize_t)sizeof *out && out->found;
    if (!ok) kill(pid, SIGKILL);
    close(fd[0]);
    waitpid(pid, NULL, 0);
    return ok;
}

/* The bot a visitor plays, on the 12 positions of ladder.txt, to SEARCH_DEPTH: search.* keys. */
static struct { int positions; uint64_t nodes; double seconds; bool done; } search;

static void measure_search(int depth)
{
    const BotEntry *bot = bot_find(SEARCH_BOT);
    if (!bot) die("the bot %s is not in the registry", SEARCH_BOT);
    load_positions(LADDER_FILE);
    for (int i = 0; i < named_count; i++) {
        SearchResult r = search_once(bot, &named[i].state, depth);
        if (!r.found || r.completed < depth) die("the search of %s did not complete depth %d", named[i].name, depth);
        search.positions++;
        search.nodes += r.nodes;
        search.seconds += r.seconds;
    }
    search.done = search.positions > 0;
}

/* ---- the results file ---- */

static FILE *out;
static void put(const char *key, const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    fprintf(out, "%s = ", key);
    vfprintf(out, format, ap);
    fputc('\n', out);
    va_end(ap);
}

static void put_host(int cpu)
{
    char key[16], machine[128];
    engine_host(key, sizeof key, machine, sizeof machine);
    struct utsname u;
    put("host.key", "%s", key);
    put("host.machine", "%s", machine);
    put("host.os", "%s", uname(&u) == 0 ? u.sysname : "unknown");
    put("host.os_release", "%s", uname(&u) == 0 ? u.release : "unknown");
    put("host.pinned_cpu", cpu >= 0 ? "%d" : "none", cpu);
#ifdef __APPLE__
    put("host.qos", "user_interactive");
    put("host.governor", "none");
#else
    char path[96], governor[32] = "unknown";
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", cpu >= 0 ? cpu : 0);
    FILE *g = fopen(path, "r");
    if (g) { if (fscanf(g, "%31s", governor) != 1) snprintf(governor, sizeof governor, "unknown"); fclose(g); }
    put("host.governor", "%s", governor);
    FILE *t = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    long milli = 0;
    if (t) { if (fscanf(t, "%ld", &milli) == 1) put("host.temp_c", "%.1f", milli / 1000.0); fclose(t); }
#endif
    const char *busy = getenv("ENGINE_BENCH_SHOW_RUNNING");
    put("host.show_running", "%s", busy && *busy ? busy : "no");
    double load[1];
    if (getloadavg(load, 1) == 1) put("host.load1", "%.2f", load[0]);
    time_t now = time(NULL);
    char when[64];
    struct tm local;
    localtime_r(&now, &local);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S%z", &local);
    put("when.local", "%s", when);
    put("when.unix", "%lld", (long long)now);
    put("build.compiler", "%s", __VERSION__);
    put("build.flags", "%s", ENGINE_BENCH_FLAGS);
    put("build.hooks", "no");
    const char *id = getenv("ENGINE_BENCH_ENGINE_ID");
    if (id && *id) put("engine.id", "%s", id);
#ifdef __APPLE__
    put("clock.source", "CLOCK_UPTIME_RAW");
#else
    put("clock.source", "CLOCK_MONOTONIC");
#endif
    uint64_t t0 = now_ns();
    for (int i = 0; i < 100000; i++) sink += now_ns();
    put("clock.read_ns", "%.1f", (double)(now_ns() - t0) / 100000.0);
}

static int compare_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

/* ---- the ladder: every bot of the registry on the same positions (bot.md 2.12, its own file) ---- */

static int run_ladder(const char *out_path, const char *file, int depth, double timeout, int cpu)
{
    load_positions(file);
    /* every search first; the file is written only when all of them have run */
    static SearchResult result[64][MAX_POSITIONS];
    static bool ok[64][MAX_POSITIONS];
    int bots = bot_count < 64 ? bot_count : 64;
    for (int b = 0; b < bots; b++) {
        uint64_t nodes = 0;
        double seconds = 0;
        int timeouts = 0;
        for (int i = 0; i < named_count; i++) {
            ok[b][i] = search_child(&bot_entries[b], &named[i].state, depth, timeout, &result[b][i]);
            if (ok[b][i]) { nodes += result[b][i].nodes; seconds += result[b][i].seconds; }
            else timeouts++;
        }
        printf("engine_bench: ladder %-28s %12" PRIu64 " nodes %9.3f s%s\n", bot_entries[b].name, nodes, seconds, timeouts ? "  (timeouts)" : "");
    }

    char temp[1024];
    snprintf(temp, sizeof temp, "%s.new", out_path);
    out = fopen(temp, "w");
    if (!out) die("%s cannot be written", temp);
    fprintf(out, "# The engine ladder's results (tools/engine_bench.c --only ladder; engine.md 2.2.7, bot.md 2.12).\n");
    put("format", "engine-ladder 1");
    put_host(cpu);
    put("ladder.file", "%s", file);
    put("ladder.depth", "%d", depth);
    put("ladder.positions", "%d", named_count);
    put("ladder.timeout_s", "%.0f", timeout);
    fprintf(out, "ladder.bots =");
    for (int b = 0; b < bots; b++) fprintf(out, " %s", bot_entries[b].name);
    fputc('\n', out);
    for (int b = 0; b < bots; b++) {
        uint64_t nodes = 0, leaves = 0, hits = 0;
        double seconds = 0;
        int timeouts = 0;
        char each_nodes[2048] = "", each_seconds[2048] = "";
        for (int i = 0; i < named_count; i++) {
            const SearchResult *r = &result[b][i];
            size_t n1 = strlen(each_nodes), n2 = strlen(each_seconds);
            if (ok[b][i]) {
                nodes += r->nodes; leaves += r->leaves; hits += r->tt_hits; seconds += r->seconds;
                snprintf(each_nodes + n1, sizeof each_nodes - n1, " %" PRIu64, r->nodes);
                snprintf(each_seconds + n2, sizeof each_seconds - n2, " %.3f", r->seconds);
            } else {                                    /* a timeout is recorded, never averaged in */
                timeouts++;
                snprintf(each_nodes + n1, sizeof each_nodes - n1, " -1");
                snprintf(each_seconds + n2, sizeof each_seconds - n2, " -1");
            }
        }
        const char *name = bot_entries[b].name;
        char key[160];
        snprintf(key, sizeof key, "ladder.%s.nodes", name); put(key, "%" PRIu64, nodes);
        snprintf(key, sizeof key, "ladder.%s.seconds", name); put(key, "%.3f", seconds);
        snprintf(key, sizeof key, "ladder.%s.leaves", name); put(key, "%" PRIu64, leaves);
        snprintf(key, sizeof key, "ladder.%s.tt_hits", name); put(key, "%" PRIu64, hits);
        snprintf(key, sizeof key, "ladder.%s.timeouts", name); put(key, "%d", timeouts);
        snprintf(key, sizeof key, "ladder.%s.nodes_each", name); put(key, "%s", each_nodes + 1);
        snprintf(key, sizeof key, "ladder.%s.seconds_each", name); put(key, "%s", each_seconds + 1);
    }
    if (fclose(out)) die("%s cannot be written", temp);
    if (rename(temp, out_path)) die("%s cannot be written", out_path);
    printf("engine_bench: %s written\n", out_path);
    return 0;
}

/* ---- main ---- */

int main(int argc, char **argv)
{
    const char *out_path = NULL, *only = "walk,perft,search";
    const char *ladder_file = LADDER_FILE;
    int rounds = 7, cpu = -1, ladder_depth = 5;
    double ladder_timeout = 60;
    bool smoke = false, plan = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) out_path = argv[++i];
        else if (!strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--rounds") && i + 1 < argc) rounds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--cpu") && i + 1 < argc) cpu = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--smoke")) smoke = true;
        else if (!strcmp(argv[i], "--make-plan")) plan = true;
        else if (!strcmp(argv[i], "--ladder-depth") && i + 1 < argc) ladder_depth = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ladder-file") && i + 1 < argc) ladder_file = argv[++i];
        else if (!strcmp(argv[i], "--ladder-timeout") && i + 1 < argc) ladder_timeout = atof(argv[++i]);
        else {
            fprintf(stderr, "usage: build/engine_bench [--make-plan] [--only walk,perft,search | --only ladder [--ladder-depth N]\n"
                            "       [--ladder-file F] [--ladder-timeout S]] [--rounds N] [--cpu N] [--smoke] --out FILE\n");
            return 2;
        }
    }
    if (!plan && !out_path) { fprintf(stderr, "engine_bench: --out FILE is needed\n"); return 2; }
    if (rounds < 1) rounds = 1;
    if (smoke) rounds = 1;

    zobrist_init();
    init_piece_tables();
#ifdef __APPLE__
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);      /* ask for a performance core */
#endif
#ifdef __linux__
    if (cpu >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(cpu, &set);
        if (sched_setaffinity(0, sizeof set, &set) || sched_getcpu() != cpu) die("cannot run on CPU %d", cpu);
    }
#endif
    if (!strcmp(only, "ladder")) return run_ladder(out_path, ladder_file, ladder_depth > 0 ? ladder_depth : 5, ladder_timeout, cpu);
    load_games();
    find_samples();
    if (plan) return make_plan();

    bool want_walk = strstr(only, "walk") != NULL, want_perft = strstr(only, "perft") != NULL;
    load_plan(smoke ? 20000 : PLAN_POSITIONS);
    check_plan();
    uint64_t positions = plan_leaves + plan_interior;
    printf("engine_bench: %d games, %d sample positions; plan %d entries, %" PRIu64 " positions (%" PRIu64 " leaves); every count and filter checked\n",
           game_count, sample_count, entry_count, positions, plan_leaves);

    double best[LEAF_KINDS], all[LEAF_KINDS][64];
    if (want_walk) {
        if (rounds > 64) rounds = 64;
        for (int v = 0; v < LEAF_KINDS; v++) best[v] = 1e30;
        for (int r = -1; r < rounds; r++)                 /* round -1 warms up; the variants take turns */
            for (int v = 0; v < LEAF_KINDS; v++) {
                double s = walk((LeafWork)v, NULL, NULL);
                if (r < 0) continue;
                all[v][r] = s;
                if (s < best[v]) best[v] = s;
            }
    }
    bool perft_ok = !want_perft || measure_perft(smoke ? 1 : 0);
    if (!perft_ok) die("a perft count is wrong");
    int search_depth = smoke ? 4 : SEARCH_DEPTH;
    if (strstr(only, "search")) measure_search(search_depth);

    /* every check passed: the file */
    char temp[1024];
    bool devnull = !strcmp(out_path, "/dev/null");
    snprintf(temp, sizeof temp, "%s%s", out_path, devnull ? "" : ".new");
    out = fopen(temp, "w");
    if (!out) die("%s cannot be written", temp);
    fprintf(out, "# The engine benchmark's results (tools/engine_bench.c; engine.md 2.2.8). Read by the engine slides.\n");
    put("format", "engine-bench 1");
    put_host(cpu);
    put("corpus.games", "%d", game_count);
    put("corpus.positions", "%d", sample_count);
    put("corpus.in_check", "%d", corpus.in_check);
    put("corpus.with_castle", "%d", corpus.castle);
    put("corpus.with_en_passant", "%d", corpus.en_passant);
    put("corpus.with_promotion", "%d", corpus.promotion);
    put("corpus.candidates_mean", "%.2f", corpus.candidates / sample_count);
    put("corpus.legal_mean", "%.2f", corpus.legal / sample_count);
    put("plan.entries", "%d", entry_count);
    put("plan.positions", "%" PRIu64, positions);
    put("plan.leaves", "%" PRIu64, plan_leaves);
    put("plan.interior", "%" PRIu64, plan_interior);
    put("plan.complete", "%s", positions == PLAN_POSITIONS ? "yes" : "no");
    if (want_walk) {
        double sorted[64], n = (double)plan_leaves;
        for (int r = 0; r < rounds; r++) sorted[r] = all[LEAF_GENERATE_EVAL][r];
        qsort(sorted, (size_t)rounds, sizeof *sorted, compare_double);
        double pair = (best[LEAF_PAIR] - best[LEAF_NONE]) / n * 1e9, cand = (best[LEAF_CANDIDATES] - best[LEAF_PAIR]) / n * 1e9;
        double gen = (best[LEAF_GENERATE] - best[LEAF_PAIR]) / n * 1e9, eval = (best[LEAF_GENERATE_EVAL] - best[LEAF_GENERATE]) / n * 1e9;
        double naive = (best[LEAF_NAIVE] - best[LEAF_PAIR]) / n * 1e9;
        put("walk.rounds", "%d", rounds);
        put("walk.seconds", "%.4f", best[LEAF_GENERATE_EVAL]);
        put("walk.seconds_median", "%.4f", sorted[rounds / 2]);
        put("walk.seconds_worst", "%.4f", sorted[rounds - 1]);
        put("walk.ns_per_position", "%.1f", best[LEAF_GENERATE_EVAL] / (double)positions * 1e9);
        put("walk.positions_per_second", "%.0f", (double)positions / best[LEAF_GENERATE_EVAL]);
        put("walk.pair_ns", "%.1f", pair);
        put("walk.generate_ns", "%.1f", gen);
        put("walk.candidates_ns", "%.1f", cand);
        put("walk.vector_filter_ns", "%.1f", gen - cand);
        put("walk.evaluate_ns", "%.1f", eval);
        put("walk.sum_ns", "%.1f", pair + gen + eval);
        put("walk.naive_generate_ns", "%.1f", naive);
        put("walk.naive_filter_ns", "%.1f", naive - cand);
        put("walk.naive_seconds", "%.4f", best[LEAF_NAIVE_EVAL]);
        put("walk.moves_only_seconds", "%.4f", best[LEAF_MOVES_ONLY]);
        char key[64];
        for (int v = 0; v < LEAF_KINDS; v++) {
            snprintf(key, sizeof key, "walk.variant.%s.seconds", variant_name[v]);
            put(key, "%.4f", best[v]);
        }
    }
    if (want_perft) {
        uint64_t last = 0;
        char key[64];
        for (int i = 0; i < 6; i++) {
            Perft *p = &perft[i];
            int depth = p->depth - (smoke ? 1 : 0);
            snprintf(key, sizeof key, "perft.%s.depth", p->name); put(key, "%d", depth);
            snprintf(key, sizeof key, "perft.%s.counts", p->name);
            fprintf(out, "%s =", key);
            for (int d = 0; d < depth; d++) fprintf(out, " %" PRIu64, p->got[d]);
            fputc('\n', out);
            snprintf(key, sizeof key, "perft.%s.ok", p->name); put(key, "%s", p->ok ? "yes" : "no");
            snprintf(key, sizeof key, "perft.%s.seconds", p->name); put(key, "%.3f", p->seconds);
            last += p->got[depth - 1];
        }
        put("perft.positions", "%" PRIu64, last);
        put("perft.all_ok", "yes");
    }
    if (search.done) {
        put("search.bot", "%s", SEARCH_BOT);
        put("search.depth", "%d", search_depth);
        put("search.positions", "%d", search.positions);
        put("search.nodes", "%" PRIu64, search.nodes);
        put("search.seconds", "%.3f", search.seconds);
        put("search.nodes_per_second", "%.0f", (double)search.nodes / search.seconds);
        put("search.table", "fresh for each position (init_tt), no time limit");
    }
    if (fclose(out)) die("%s cannot be written", temp);
    if (!devnull && rename(temp, out_path)) die("%s cannot be written", out_path);
    if (want_walk)
        printf("engine_bench: the walk %.4f s for %" PRIu64 " positions (%.1f ns a position); best of %d rounds\n", best[LEAF_GENERATE_EVAL],
               positions, best[LEAF_GENERATE_EVAL] / (double)positions * 1e9, rounds);
    printf("engine_bench: %s written\n", out_path);
    return 0;
}

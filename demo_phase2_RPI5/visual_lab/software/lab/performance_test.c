/* Headless benchmark: no raylib, threads, search engine or runtime corpus
   generator. Run with 'make chess_perf'. All times are elapsed nanoseconds.

   Two builds of the SAME chess.c are linked here:
   - baseline_*: normal optimized code, for actual top-level latency.
   - normal names: compiler-instrumented code, for nested-call attribution.
   Timing hooks distort small functions, so these results stay separate. */
#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "chess.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <time.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#include <sys/sysctl.h>
#endif
#ifndef PERF_BUILD_OPTIONS
#define PERF_BUILD_OPTIONS "see Makefile PERF_CFLAGS"
#endif

enum { GAMES = 10, PLIES = 30, POSITIONS = 300, BATCH = 128 };
enum { PROFILE_REPEATS = 5, DEFAULT_ROUNDS = 9 };
enum {
    INIT, LEGAL, PIECE, PATH, CHECK, BOT, PLAYER, VECTORS, REJECT, ROOTS
};
enum { BUILD_MASKS = 8, GET_VECTORS, FUNCTIONS };

static const char *names[FUNCTIONS] = {
    "chess_init", "generate_legal_moves", "generate_piece_moves",
    "add_path_moves", "under_check", "make_bot_move", "make_move",
    "under_check_vectors", "build_bitmasks", "get_check_vectors"
};
static const char *game_names[GAMES] = {
    "Italian / development", "Sicilian / exchanges", "French / checks",
    "Caro-Kann / maneuvering", "Queen's Gambit / exchanges",
    "King's Indian / checks", "English / maneuvering",
    "Reti / exchanges", "Scandinavian / checks", "Dutch / development"
};

/* a1=0 ... h8=63. Thirty individual plies = fifteen full moves per game.
   First ten plies use named openings; the rest are deterministic mixed
   continuations verified with the existing Chal reference engine.
   No castling, en passant or promotion. These pairs never change at runtime. */
static const chess_move_t sequences[GAMES][PLIES] = {
    {
        {12, 28}, {52, 36}, {6, 21}, {57, 42}, {5, 26}, {61, 34},
        {11, 19}, {62, 45}, {1, 18}, {51, 43}, {18, 33}, {34, 20},
        {33, 48}, {58, 23}, {21, 11}, {20, 47}, {48, 42}, {45, 62},
        {26, 53}, {60, 53}, {11, 5}, {23, 44}, {2, 20}, {56, 58},
        {20, 48}, {53, 61}, {13, 29}, {44, 30}, {5, 22}, {30, 51},
    },
    {
        {12, 28}, {50, 34}, {6, 21}, {51, 43}, {11, 27}, {34, 27},
        {21, 27}, {62, 45}, {1, 18}, {48, 40}, {5, 40}, {56, 40},
        {27, 44}, {53, 44}, {3, 43}, {45, 28}, {18, 28}, {40, 8},
        {43, 52}, {59, 52}, {0, 8}, {52, 53}, {28, 18}, {53, 13},
        {4, 13}, {54, 46}, {18, 28}, {57, 40}, {8, 40}, {49, 40},
    },
    {
        {12, 28}, {52, 44}, {11, 27}, {51, 35}, {1, 18}, {62, 45},
        {28, 36}, {45, 51}, {13, 29}, {50, 34}, {6, 12}, {59, 31},
        {14, 22}, {31, 22}, {15, 22}, {49, 41}, {0, 1}, {34, 27},
        {12, 6}, {51, 34}, {5, 33}, {58, 51}, {33, 51}, {60, 51},
        {18, 28}, {61, 52}, {28, 45}, {51, 59}, {45, 28}, {34, 19},
    },
    {
        {12, 28}, {50, 42}, {11, 27}, {51, 35}, {1, 18}, {35, 28},
        {18, 28}, {58, 37}, {28, 22}, {37, 46}, {2, 20}, {46, 19},
        {3, 21}, {19, 28}, {20, 47}, {28, 37}, {6, 12}, {62, 45},
        {47, 38}, {45, 62}, {38, 2}, {48, 40}, {2, 11}, {37, 46},
        {11, 18}, {46, 37}, {22, 28}, {57, 51}, {12, 29}, {51, 34},
    },
    {
        {11, 27}, {51, 35}, {10, 26}, {52, 44}, {1, 18}, {62, 45},
        {2, 38}, {61, 52}, {12, 20}, {57, 51}, {18, 35}, {44, 35},
        {38, 45}, {52, 45}, {26, 35}, {45, 27}, {3, 27}, {51, 34},
        {27, 54}, {59, 35}, {54, 53}, {60, 53}, {0, 2}, {35, 14},
        {5, 14}, {58, 51}, {14, 49}, {34, 49}, {2, 50}, {49, 32},
    },
    {
        {11, 27}, {62, 45}, {10, 26}, {54, 46}, {1, 18}, {61, 54},
        {12, 28}, {51, 43}, {6, 21}, {57, 51}, {2, 20}, {56, 57},
        {5, 12}, {54, 47}, {12, 5}, {51, 41}, {3, 24}, {41, 24},
        {8, 16}, {45, 28}, {18, 24}, {28, 11}, {21, 11}, {47, 61},
        {11, 21}, {58, 37}, {20, 11}, {37, 1}, {5, 19}, {49, 41},
    },
    {
        {10, 26}, {52, 36}, {1, 18}, {62, 45}, {6, 21}, {57, 42},
        {14, 22}, {61, 25}, {5, 14}, {51, 43}, {18, 33}, {58, 44},
        {21, 6}, {44, 51}, {22, 30}, {45, 35}, {14, 28}, {35, 18},
        {13, 29}, {25, 16}, {33, 16}, {51, 30}, {28, 21}, {30, 39},
        {16, 1}, {53, 37}, {15, 31}, {39, 21}, {1, 16}, {21, 12},
    },
    {
        {6, 21}, {51, 35}, {14, 22}, {62, 45}, {5, 14}, {52, 44},
        {11, 19}, {61, 52}, {1, 11}, {57, 42}, {11, 5}, {58, 51},
        {2, 29}, {52, 34}, {29, 50}, {34, 13}, {4, 13}, {59, 50},
        {21, 4}, {50, 22}, {15, 22}, {45, 30}, {13, 6}, {42, 36},
        {14, 35}, {36, 19}, {12, 19}, {44, 35}, {3, 30}, {51, 30},
    },
    {
        {12, 28}, {51, 35}, {28, 35}, {59, 35}, {1, 18}, {35, 32},
        {11, 27}, {62, 45}, {6, 21}, {58, 37}, {5, 33}, {57, 51},
        {33, 51}, {45, 51}, {21, 11}, {32, 36}, {18, 12}, {36, 12},
        {4, 12}, {37, 19}, {10, 19}, {63, 62}, {11, 28}, {51, 41},
        {28, 45}, {60, 59}, {3, 4}, {41, 35}, {45, 35}, {59, 51},
    },
    {
        {11, 27}, {53, 37}, {10, 26}, {62, 45}, {1, 18}, {52, 44},
        {14, 22}, {61, 25}, {5, 14}, {51, 43}, {6, 23}, {57, 51},
        {23, 29}, {25, 16}, {29, 19}, {51, 36}, {18, 1}, {45, 30},
        {14, 35}, {36, 46}, {1, 18}, {46, 61}, {35, 42}, {61, 51},
        {42, 49}, {51, 41}, {2, 20}, {41, 35}, {49, 42}, {58, 51},
    },
};

/* Public API from the uninstrumented build. -D renames its symbols only;
   no source edits are needed, and inlining remains enabled in that build. */
void baseline_chess_init(chess_state_t *);
void baseline_generate_legal_moves(chess_state_t *, chess_move_list_t *);
void baseline_generate_piece_moves(chess_state_t *, chess_move_list_t *, uint8_t);
void baseline_add_path_moves(chess_state_t *, chess_move_list_t *, uint8_t, int8_t[2]);
bool baseline_under_check(chess_state_t *, chess_move_t);
void baseline_make_bot_move(chess_state_t *, chess_move_t);
bool baseline_make_move(chess_state_t *, chess_move_t);
void baseline_under_check_vectors(chess_state_t *, chess_move_list_t *);

typedef struct {
    void (*init)(chess_state_t *);
    void (*legal)(chess_state_t *, chess_move_list_t *);
    void (*piece)(chess_state_t *, chess_move_list_t *, uint8_t);
    void (*path)(chess_state_t *, chess_move_list_t *, uint8_t, int8_t[2]);
    bool (*check)(chess_state_t *, chess_move_t);
    void (*bot)(chess_state_t *, chess_move_t);
    bool (*player)(chess_state_t *, chess_move_t);
    void (*vectors)(chess_state_t *, chess_move_list_t *);
} Api;

static const Api baseline = {
    baseline_chess_init, baseline_generate_legal_moves,
    baseline_generate_piece_moves, baseline_add_path_moves,
    baseline_under_check, baseline_make_bot_move, baseline_make_move,
    baseline_under_check_vectors
};
static const Api instrumented = {
    chess_init, generate_legal_moves, generate_piece_moves, add_path_moves,
    under_check, make_bot_move, make_move, under_check_vectors
};

typedef struct {
    uint8_t square;
    int8_t direction[2];
} Ray;
typedef struct {
    chess_state_t state;
    chess_move_list_t legal;
    chess_move_list_t candidates;
    uint8_t squares[64];
    Ray rays[64];
    int piece_count;
    int ray_count;
} PositionSample;
typedef struct {
    chess_state_t state;
    chess_move_list_t moves;
    chess_move_t move;
    uint8_t square;
    int8_t direction[2];
} Input;

static PositionSample positions[POSITIONS];
static Input inputs[BATCH];
static double position_ns[ROOTS][POSITIONS];
static double phase_ns[2][POSITIONS];
static volatile uint64_t result_sink;
#ifdef __APPLE__
static mach_timebase_info_data_t timebase;
#endif

static uint64_t now_ns(void)
{
#ifdef __APPLE__
    // CLOCK_MONOTONIC is quantized to microseconds on this Mac. Use the
    // hardware counter instead; its ~42 ns ticks average well in batches.
    uint64_t ticks = mach_absolute_time();
    return ticks * timebase.numer / timebase.denom;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        perror("clock_gettime");
        exit(1);
    }
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + ts.tv_nsec;
#endif
}

/* The compiler calls these hooks on entry/exit of instrumented engine
   functions only. This file itself is compiled WITHOUT instrumentation. */
typedef struct {
    uint64_t calls;
    uint64_t inclusive_ns;
    uint64_t self_ns;
    uint64_t observed_ns;
} CallTotals;
typedef struct {
    int function;
    uint64_t entered;
    uint64_t start;
    uint64_t child_spans_ns;
    uint64_t child_work_ns;
} Frame;

static CallTotals detail[ROOTS][FUNCTIONS];
static Frame frames[32];
static int stack_depth;
static int active_root;
static bool profiling;
static void *addresses[FUNCTIONS];

void __cyg_profile_func_enter(void *function, void *caller);
void __cyg_profile_func_exit(void *function, void *caller);

void __cyg_profile_func_enter(void *function, void *caller)
{
    (void)caller;
    if (!profiling) {
        return;
    }
    uint64_t entered = now_ns();
    int id = -1;
    for (int i = 0; i < FUNCTIONS; i++) {
        if (addresses[i] == function) {
            id = i;
            break;
        }
    }
    // Private helpers have no external symbols. Identify their first entry
    // by the registered caller, rather than assigning any unknown function.
    if (id < 0 && stack_depth > 0) {
        int parent = frames[stack_depth - 1].function;
        int helper = parent == INIT ? BUILD_MASKS
                   : parent == VECTORS ? GET_VECTORS : -1;
        if (helper >= 0 && addresses[helper] == NULL) {
            addresses[helper] = function;
            id = helper;
        }
    }
    if (id < 0 || stack_depth == 32) {
        fputs("Profiler: new internal helper or excessive nesting; update registry.\n",
              stderr);
        abort();
    }
    Frame *frame = &frames[stack_depth++];
    frame->function = id;
    frame->entered = entered;
    frame->child_spans_ns = 0;
    frame->child_work_ns = 0;
    frame->start = now_ns();
}

void __cyg_profile_func_exit(void *function, void *caller)
{
    (void)function;
    (void)caller;
    if (!profiling) {
        return;
    }
    uint64_t end = now_ns();
    Frame *frame = &frames[--stack_depth];
    uint64_t elapsed = end - frame->start;
    // Remove each child's COMPLETE measured span, including its hook
    // bookkeeping, before assigning self time to this parent function.
    uint64_t self = elapsed - frame->child_spans_ns;
    uint64_t work = self + frame->child_work_ns;
    CallTotals *totals = &detail[active_root][frame->function];
    totals->calls++;
    totals->observed_ns += elapsed;
    totals->inclusive_ns += work;
    totals->self_ns += self;
    if (stack_depth > 0) {
        Frame *parent = &frames[stack_depth - 1];
        parent->child_work_ns += work;
        parent->child_spans_ns += now_ns() - frame->entered;
    }
}

static void register_functions(void)
{
    addresses[INIT] = (void *)chess_init;
    addresses[LEGAL] = (void *)generate_legal_moves;
    addresses[PIECE] = (void *)generate_piece_moves;
    addresses[PATH] = (void *)add_path_moves;
    addresses[CHECK] = (void *)under_check;
    addresses[BOT] = (void *)make_bot_move;
    addresses[PLAYER] = (void *)make_move;
    addresses[VECTORS] = (void *)under_check_vectors;
}

static const char *root_name(int root)
{
    return root == REJECT ? "make_move (invalid request)" : names[root];
}

static void fail_position(int index, const char *reason)
{
    fprintf(stderr, "Corpus failure: game %d, ply %d: %s\n",
            index / PLIES + 1, index % PLIES + 1, reason);
    exit(1);
}

/* Check that array, color/type masks and cached kings describe one board.
   This is outside all timed regions and helps catch invalid benchmarks. */
static void validate_state(const chess_state_t *state, int index)
{
    uint64_t types[6] = {0};
    uint64_t colors[2] = {0};
    int kings[2] = {-1, -1};
    for (int square = 0; square < 64; square++) {
        int piece = state->board[square];
        if (piece == EMPTY) {
            continue;
        }
        int type = piece & 7;
        int side = (piece >> 3) & 1;
        if (type < PAWN || type > KING || piece > 15) {
            fail_position(index, "invalid piece byte");
        }
        types[type - 1] |= UINT64_C(1) << square;
        colors[side] |= UINT64_C(1) << square;
        if (type == KING) {
            if (kings[side] != -1) {
                fail_position(index, "duplicate king");
            }
            kings[side] = square;
        }
        if (type == PAWN && (square / 8 == 0 || square / 8 == 7)) {
            fail_position(index, "corpus reached promotion rank");
        }
    }
    if (memcmp(types, state->piece_bitmask, sizeof(types)) != 0 ||
        memcmp(colors, state->color_bitmask, sizeof(colors)) != 0 ||
        state->turn > 1 || kings[0] != state->king_sq[0] ||
        kings[1] != state->king_sq[1]) {
        fail_position(index, "state representations disagree");
    }
}

static void prepare_positions(void)
{
    static const int8_t directions[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1},
        {-1, 1}, {-1, -1}, {1, -1}, {1, 1}
    };
    for (int game = 0; game < GAMES; game++) {
        chess_state_t state;
        baseline.init(&state);
        for (int ply = 0; ply < PLIES; ply++) {
            int index = game * PLIES + ply;
            if (!baseline.player(&state, sequences[game][ply])) {
                fail_position(index, "hardcoded move rejected by engine");
            }
            validate_state(&state, index);
            PositionSample *sample = &positions[index];
            sample->state = state; // Snapshot AFTER this ply.
            baseline.legal(&state, &sample->legal);
            if (sample->legal.count == 0 || sample->legal.count > 256) {
                fail_position(index, "no valid legal-move workload");
            }
            for (int square = 0; square < 64; square++) {
                int piece = state.board[square];
                if (!piece || ((piece >> 3) & 1) != state.turn) {
                    continue;
                }
                sample->squares[sample->piece_count++] = square;
                baseline.piece(&state, &sample->candidates, square);
                int type = piece & 7;
                if (type != ROOK && type != BISHOP && type != QUEEN) {
                    continue;
                }
                int first = type == BISHOP ? 4 : 0;
                int last = type == ROOK ? 4 : 8;
                for (int d = first; d < last; d++) {
                    Ray *ray = &sample->rays[sample->ray_count++];
                    ray->square = square;
                    memcpy(ray->direction, directions[d], 2);
                }
            }
            if (sample->candidates.count == 0 ||
                sample->candidates.count > 256 || sample->ray_count == 0) {
                fail_position(index, "invalid piece/ray/candidate workload");
            }
            for (int i = 0; i < sample->legal.count; i++) {
                chess_move_t move = sample->legal.moves[i];
                if (move.from >= 64 || move.to >= 64 ||
                    !state.board[move.from] ||
                    (state.board[move.to] & 7) == KING) {
                    fail_position(index, "invalid generated move");
                }
            }
        }
    }
}

// Copies and buffer resets happen BEFORE timing, including mutating APIs.
static void prepare_input(Input *in, const PositionSample *sample,
                          int root, unsigned selection)
{
    in->state = sample->state;
    in->moves.count = 0;
    if (root == VECTORS) {
        in->moves = sample->candidates;
    }
    in->move = root == CHECK
        ? sample->candidates.moves[selection % sample->candidates.count]
        : sample->legal.moves[selection % sample->legal.count];
    if (root == REJECT) {
        in->move = (chess_move_t){0, 0};
    }
    in->square = sample->squares[selection % sample->piece_count];
    Ray ray = sample->rays[selection % sample->ray_count];
    if (root == PATH) {
        in->square = ray.square;
    }
    memcpy(in->direction, ray.direction, 2);
}

static uint64_t invoke(const Api *api, int root, Input *in)
{
    switch (root) {
        case INIT:
            api->init(&in->state);
            return in->state.board[0];
        case LEGAL:
            api->legal(&in->state, &in->moves);
            return in->moves.count;
        case PIECE:
            api->piece(&in->state, &in->moves, in->square);
            return in->moves.count;
        case PATH:
            api->path(&in->state, &in->moves, in->square, in->direction);
            return in->moves.count;
        case CHECK:
            return api->check(&in->state, in->move);
        case VECTORS:
            api->vectors(&in->state, &in->moves);
            return in->moves.count;
        case BOT:
            api->bot(&in->state, in->move);
            return in->state.board[in->move.to];
        case PLAYER:
        case REJECT:
            return api->player(&in->state, in->move);
    }
    abort();
}

// Bulk helper passes put just TWO clock reads around a complete phase.
// They use the normal public helpers; unlike the real generator, their
// helper bodies cannot be inlined across translation units. Consequently
// these are work-equivalent comparisons, not exact generator percentages.
static uint64_t invoke_phase(int phase, Input *in)
{
    if (phase == 0) {
        uint64_t pieces = in->state.color_bitmask[in->state.turn];
        while (pieces) {
            unsigned square = __builtin_ctzll(pieces);
            pieces &= pieces - 1;
            baseline.piece(&in->state, &in->moves, square);
        }
        return in->moves.count;
    }
    baseline.vectors(&in->state, &in->moves);
    return in->moves.count;
}

/* Confirm instrumentation hasn't changed returned moves/state. This
   compares all public calls, across arguments, before collecting timings. */
static void validate_builds(void)
{
    for (int p = 0; p < POSITIONS; p++) {
        for (int root = 0; root < ROOTS; root++) {
            for (unsigned selection = 0; selection < 64; selection++) {
                Input plain, traced;
                prepare_input(&plain, &positions[p], root, selection);
                traced = plain;
                uint64_t a = invoke(&baseline, root, &plain);
                uint64_t b = invoke(&instrumented, root, &traced);
                if (a != b ||
                    memcmp(&plain.state, &traced.state, sizeof(plain.state)) ||
                    plain.moves.count != traced.moves.count ||
                    memcmp(plain.moves.moves, traced.moves.moves,
                           plain.moves.count * sizeof(chess_move_t))) {
                    fail_position(p, "optimized/instrumented builds disagree");
                }
                if ((root == PLAYER && !a) || (root == REJECT && a)) {
                    fail_position(p, "checked-move workload returned wrong status");
                }
            }
        }
    }
}

static void benchmark_normal(int rounds)
{
    for (int round = 0; round < rounds; round++) {
        for (int order = 0; order < POSITIONS; order++) {
            int p = (order + round * 37) % POSITIONS;
            for (int step = 0; step < ROOTS; step++) {
                int root = (step + round) % ROOTS;
                for (unsigned i = 0; i < BATCH; i++) {
                    prepare_input(&inputs[i], &positions[p], root,
                                  round * BATCH + i);
                }
                uint64_t checksum = 0;
                uint64_t start = now_ns();
                for (int i = 0; i < BATCH; i++) {
                    checksum += invoke(&baseline, root, &inputs[i]);
                }
                uint64_t elapsed = now_ns() - start;
                result_sink += checksum; // Outside timing; prevents dead results.
                position_ns[root][p] += (double)elapsed / BATCH / rounds;
            }
            for (int phase = 0; phase < 2; phase++) {
                for (int i = 0; i < BATCH; i++) {
                    inputs[i].state = positions[p].state;
                    inputs[i].moves.count = 0;
                    if (phase == 1) {
                        inputs[i].moves = positions[p].candidates;
                    }
                }
                uint64_t checksum = 0;
                uint64_t start = now_ns();
                for (int i = 0; i < BATCH; i++) {
                    checksum += invoke_phase(phase, &inputs[i]);
                }
                uint64_t elapsed = now_ns() - start;
                uint64_t expected = phase == 0
                    ? positions[p].candidates.count : positions[p].legal.count;
                if (checksum != expected * BATCH) {
                    fail_position(p, "bulk helper pass disagrees with generator");
                }
                result_sink += checksum;
                phase_ns[phase][p] += (double)elapsed / BATCH / rounds;
            }
        }
    }
}

static void benchmark_nested(void)
{
    register_functions();
    for (int p = 0; p < POSITIONS; p++) {
        for (int root = 0; root < ROOTS; root++) {
            for (unsigned repeat = 0; repeat < PROFILE_REPEATS; repeat++) {
                Input in;
                // Spread arguments over pieces/candidates/rays.
                prepare_input(&in, &positions[p], root, repeat * 7);
                active_root = root;
                profiling = true;
                uint64_t value = invoke(&instrumented, root, &in);
                profiling = false;
                result_sink += value;
                if (stack_depth != 0) {
                    fputs("Unbalanced profiler stack\n", stderr);
                    exit(1);
                }
            }
        }
    }
    uint64_t pieces = 0;
    for (int p = 0; p < POSITIONS; p++) {
        pieces += positions[p].piece_count;
    }
    if (detail[LEGAL][PIECE].calls != pieces * PROFILE_REPEATS ||
        detail[LEGAL][VECTORS].calls != POSITIONS * PROFILE_REPEATS ||
        detail[LEGAL][GET_VECTORS].calls != POSITIONS * PROFILE_REPEATS) {
        fputs("Profiler call counts disagree with generated workloads\n", stderr);
        exit(1);
    }
}

static int compare_double(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

typedef struct {
    double mean, stddev, min, p50, p90, p99, max;
} Summary;
static Summary summarize(const double values[POSITIONS])
{
    double sorted[POSITIONS], total = 0;
    memcpy(sorted, values, sizeof(sorted));
    qsort(sorted, POSITIONS, sizeof(double), compare_double);
    for (int i = 0; i < POSITIONS; i++) {
        total += values[i];
    }
    Summary s = {.mean = total / POSITIONS};
    double variance = 0;
    for (int i = 0; i < POSITIONS; i++) {
        double delta = values[i] - s.mean;
        variance += delta * delta;
    }
    s.stddev = sqrt(variance / POSITIONS); // Population SD of position means.
    s.min = sorted[0];
    s.p50 = sorted[149];
    s.p90 = sorted[269];
    s.p99 = sorted[296];
    s.max = sorted[299];
    return s;
}

static void histogram(FILE *out, const double values[POSITIONS], Summary s)
{
    int bins[8] = {0};
    double span = s.max - s.min;
    for (int i = 0; i < POSITIONS; i++) {
        int bin = span == 0 ? 0 : (int)(8 * (values[i] - s.min) / span);
        if (bin > 7) {
            bin = 7;
        }
        bins[bin]++;
    }
    for (int i = 0; i < 8; i++) {
        double low = s.min + span * i / 8;
        double high = s.min + span * (i + 1) / 8;
        fprintf(out, "  %9.2f..%9.2f ns | ", low, high);
        for (int bar = 0; bar < (bins[i] + 4) / 5; bar++) {
            fputc('#', out);
        }
        fprintf(out, " %d\n", bins[i]);
    }
}

static void write_result(FILE *out, int root, int rounds)
{
    Summary s = summarize(position_ns[root]);
    uint64_t calls = (uint64_t)POSITIONS * BATCH * rounds;
    int function = root == REJECT ? PLAYER : root;
    CallTotals *top = &detail[root][function];
    fprintf(out, "\n%s\n", root_name(root));
    fprintf(out, "  Optimized mean: %.2f ns = %.4f us/call; std_dev: %.2f ns\n",
            s.mean, s.mean / 1000, s.stddev);
    fprintf(out, "  min / p50 / p90 / p99 / max: %.2f / %.2f / %.2f / %.2f / %.2f ns\n",
            s.min, s.p50, s.p90, s.p99, s.max);
    fprintf(out, "  %llu calls; timed total %.3f ms (copies/setup excluded).\n",
            (unsigned long long)calls, s.mean * calls / 1e6);
    fputs("  Histogram: 300 per-position means, one # per ~5 positions.\n", out);
    histogram(out, position_ns[root], s);

    double roots = (double)POSITIONS * PROFILE_REPEATS;
    double profile_mean = top->inclusive_ns / roots;
    fprintf(out, "  INSTRUMENTED: observed %.2f ns/root (%.2fx optimized mean).\n",
            top->observed_ns / roots, top->observed_ns / roots / s.mean);
    fprintf(out, "  Attributed body time: %.2f ns/root; measured nested hook spans: %.2f ns/root.\n",
            profile_mean, (top->observed_ns - top->inclusive_ns) / roots);
    fputs("  Inclusive includes children; SELF excludes children. Only SELF columns\n"
          "  add up. Measured child probe spans are removed, but residual timer/call\n"
          "  overhead and changed inlining remain: not exact production child timings.\n", out);
    fprintf(out, "  %-23s %10s %10s %11s %9s %9s %8s\n",
            "Function", "Incl ms", "Self ms", "Avg us/call",
            "Calls", "Calls/root", "Self %");
    for (int f = 0; f < FUNCTIONS; f++) {
        CallTotals t = detail[root][f];
        if (t.calls == 0) {
            continue;
        }
        fprintf(out, "  %-23s %10.3f %10.3f %11.4f %9llu %9.2f %7.2f%%\n",
                names[f], t.inclusive_ns / 1e6, t.self_ns / 1e6,
                (double)t.inclusive_ns / t.calls / 1000,
                (unsigned long long)t.calls, t.calls / roots,
                100.0 * t.self_ns / top->inclusive_ns);
    }
}

static void write_report(FILE *out, int rounds, double clock_pair,
                         double elapsed_seconds)
{
    struct utsname machine;
    uname(&machine);
    char cpu[256] = "not queried on this platform";
#ifdef __APPLE__
    size_t cpu_size = sizeof(cpu);
    sysctlbyname("machdep.cpu.brand_string", cpu, &cpu_size, NULL, 0);
#endif
    fprintf(out, "CHESS ENGINE PERFORMANCE REPORT\nCPU: %s\n", cpu);
    fprintf(out, "Host: %s / %s / %s\nCompiler: %s\n",
            machine.sysname, machine.release, machine.machine, __VERSION__);
    fprintf(out, "sizeof state / move / move list: %zu / %zu / %zu bytes\n",
            sizeof(chess_state_t), sizeof(chess_move_t), sizeof(chess_move_list_t));
    fprintf(out, "Corpus: 10 sequences x 30 plies = 300 post-move positions.\n"
                 "Normal: %d rounds x %d prepared calls per position per test.\n"
                 "Profile: %d calls per position per test. Run elapsed: %.3f s.\n",
            rounds, BATCH, PROFILE_REPEATS, elapsed_seconds);
    fprintf(out, "Mean back-to-back clock difference: %.2f ns (amortized %.3f ns/call at batch %d).\n",
            clock_pair, clock_pair / BATCH, BATCH);
#ifdef __APPLE__
    fprintf(out, "Clock: mach_absolute_time; hardware tick %.3f ns.\n",
            (double)timebase.numer / timebase.denom);
#else
    fputs("Clock: clock_gettime(CLOCK_MONOTONIC).\n", out);
#endif
    fprintf(out, "Normal build options: %s\n", PERF_BUILD_OPTIONS);
    fputs("Profile adds -fno-inline -fno-optimize-sibling-calls -finstrument-functions.\n"
          "Clock overhead is not subtracted. Loop/dispatch/checksum costs are included;\n"
          "very small functions are upper bounds, not instruction-level measurements.\n"
          "Each batch uses 128 independent prepared inputs (~84 KiB working set).\n"
          "All eight public APIs run at every position. make_move has valid and invalid\n"
          "request cases. Helpers rotate through current-side pieces and slider rays;\n"
          "under_check rotates through pseudolegal candidates, including rejected ones.\n"
          "under_check_vectors receives the complete pseudolegal list each time.\n"
          "Mutating APIs receive fresh state; copies, argument selection, buffer reset,\n"
          "validation, warmup and file I/O are outside timing. No UI or bot search.\n"
          "Std_dev describes differences between 300 averaged positions, not individual\n"
          "call jitter. This is a small warm-cache opening/midgame corpus, not an ELO\n"
          "test, complete rules test, endgame study, or Raspberry Pi speed prediction.\n"
          "Both builds' outputs/state were compared; snapshots' masks/kings validated.\n"
          "Profile counts verify piece calls plus one vector-filter and initial\n"
          "attack-vector scan per generation; full under_check calls may be skipped.\n", out);

    double pieces = 0, legal = 0, candidates = 0;
    int min_legal = 256, max_legal = 0;
    for (int p = 0; p < POSITIONS; p++) {
        pieces += positions[p].piece_count;
        legal += positions[p].legal.count;
        candidates += positions[p].candidates.count;
        if (positions[p].legal.count < min_legal) min_legal = positions[p].legal.count;
        if (positions[p].legal.count > max_legal) max_legal = positions[p].legal.count;
    }
    fprintf(out, "\nWorkload: %.2f side-to-move pieces; %.2f candidate moves;\n"
                 "%.2f legal moves on average (legal range %d..%d).\n",
            pieces / POSITIONS, candidates / POSITIONS,
            legal / POSITIONS, min_legal, max_legal);
    for (int root = 0; root < ROOTS; root++) {
        write_result(out, root, rounds);
    }

    fputs("\nOPTIMIZED BULK HELPER PASSES (no timing hooks)\n", out);
    Summary candidate_phase = summarize(phase_ns[0]);
    Summary safety_phase = summarize(phase_ns[1]);
    fprintf(out, "All-piece candidate generation: %.2f ns/position; std_dev %.2f ns.\n"
                 "All-candidate king-safety/filter pass: %.2f ns/position; std_dev %.2f ns.\n",
            candidate_phase.mean, candidate_phase.stddev,
            safety_phase.mean, safety_phase.stddev);
    fprintf(out, "Safety/candidate phase ratio: %.2fx. Each pass has %llu timed calls.\n",
            safety_phase.mean / candidate_phase.mean,
            (unsigned long long)POSITIONS * BATCH * rounds);
    fputs("Both passes use the same candidate workload as generate_legal_moves.\n"
          "Helpers are separate public calls here: the normal generator can inline\n"
          "and hoist their work, so these phases need not sum to its measured time.\n"
          "These provide an independent hotspot check without per-child clocks.\n", out);

    fputs("\nCORPUS STAGES (100 positions in each row; averaged across all 10 games)\n"
          "Plies     Pieces Candidates Legal   Generator ns Candidates ns Safety ns\n", out);
    for (int stage = 0; stage < 3; stage++) {
        double count_pieces = 0, count_candidates = 0, count_legal = 0;
        double gen_ns = 0, candidate_ns = 0, safety_ns = 0;
        for (int game = 0; game < GAMES; game++) {
            for (int ply = stage * 10; ply < stage * 10 + 10; ply++) {
                int p = game * PLIES + ply;
                count_pieces += positions[p].piece_count;
                count_candidates += positions[p].candidates.count;
                count_legal += positions[p].legal.count;
                gen_ns += position_ns[LEGAL][p];
                candidate_ns += phase_ns[0][p];
                safety_ns += phase_ns[1][p];
            }
        }
        fprintf(out, "%2d..%2d %8.2f %10.2f %6.2f %13.2f %13.2f %9.2f\n",
                stage * 10 + 1, stage * 10 + 10,
                count_pieces / 100, count_candidates / 100, count_legal / 100,
                gen_ns / 100, candidate_ns / 100, safety_ns / 100);
    }

    Summary gen = summarize(position_ns[LEGAL]);
    Summary checked = summarize(position_ns[PLAYER]);
    Summary bot = summarize(position_ns[BOT]);
    CallTotals top = detail[LEGAL][LEGAL];
    double safety_share = 100.0 * detail[LEGAL][VECTORS].inclusive_ns / top.inclusive_ns;
    double generation_share = 100.0 *
        (detail[LEGAL][PIECE].self_ns + detail[LEGAL][PATH].self_ns) / top.inclusive_ns;
    fputs("\nINTERPRETATION\n", out);
    fprintf(out, "generate_legal_moves averages %.4f us (%.0f isolated calls/second).\n",
            gen.mean / 1000, 1e9 / gen.mean);
    fprintf(out, "In the instrumented generator, the vector filter INCLUDING its\n"
                 "children accounts for %.2f%%; piece generation plus ray helpers\n"
                 "SELF time accounts for %.2f%%. There are %.2f full under_check\n"
                 "calls and %.2f piece-generator calls per full generation.\n",
            safety_share, generation_share,
            detail[LEGAL][CHECK].calls / (double)top.calls,
            detail[LEGAL][PIECE].calls / (double)top.calls);
    fprintf(out, "Checked make_move: %.4f us; unchecked make_bot_move: %.4f us\n"
                 "(%.1fx measured ratio, with tiny-call harness overhead included).\n",
            checked.mean / 1000, bot.mean / 1000, checked.mean / bot.mean);
    fprintf(out, "Bulk safety/filter work costs %.2fx the candidate-generation pass\n"
                 "in the separate-helper experiment. Use this alongside the profile.\n",
            safety_phase.mean / candidate_phase.mean);
    fprintf(out, "King-safety filtering removes %.2f candidates per position (%.2f%%).\n",
            (candidates - legal) / POSITIONS,
            100.0 * (candidates - legal) / candidates);
    fputs("The safe player interface pays for another full move-generation pass.\n"
          "Using the unchecked path for already-generated bot moves avoids that pass.\n"
          "Instrumentation changes inlining and adds clocks on every child call; its\n"
          "measured nested probe spans are removed from the attribution table. Its\n"
          "percentages locate coarse hotspots but must not be multiplied by baseline\n"
          "latency to claim exact optimized child times. Safety timings include\n"
          "temporary board edits/restoration and attack scans, not separate measurements\n"
          "of those operations. The filter's inclusive time overlaps its child rows.\n"
          "Residual probe entry/return costs can inflate parent self time even after\n"
          "measured probe spans are removed. Prefer the bulk passes for confirmation.\n"
          "The isolated calls/second figure excludes evaluation, traversal, transposition\n"
          "tables, state copying between search nodes, and visualization/telemetry; it\n"
          "must not be read as bot search nodes/second. The simplest next optimization\n"
          "experiment is the safety pass, preserving its results on this fixed corpus.\n"
          "Do not assume memcpy or local direction arrays need manual optimization: an\n"
          "optimized compiler can already reduce/hoist this work. Keep a change only if\n"
          "the normal generator measurement improves, not just an instrumented column.\n"
          "Compare the same corpus/build/machine between revisions. Optimize a measured\n"
          "hotspot, rerun, and judge the normal generator mean and tail times.\n", out);

    fputs("\nHARDCODED SEQUENCES (one move = one ply)\n", out);
    for (int g = 0; g < GAMES; g++) {
        fprintf(out, "%d. %s\n", g + 1, game_names[g]);
        for (int ply = 0; ply < PLIES; ply++) {
            chess_move_t m = sequences[g][ply];
            fprintf(out, "%c%d%c%d%s", 'a' + m.from % 8, 1 + m.from / 8,
                    'a' + m.to % 8, 1 + m.to / 8,
                    (ply + 1) % 10 == 0 ? "\n" : " ");
        }
    }
    fputs("\nPER-POSITION MEAN TIMES (ns; mean of repeated batches)\n"
          "game ply pieces candidates legal init gen piece ray check bot move vectors reject\n", out);
    for (int p = 0; p < POSITIONS; p++) {
        fprintf(out, "%2d %2d %2d %3u %3u", p / PLIES + 1, p % PLIES + 1,
                positions[p].piece_count, positions[p].candidates.count,
                positions[p].legal.count);
        for (int root = 0; root < ROOTS; root++) {
            fprintf(out, " %.2f", position_ns[root][p]);
        }
        fputc('\n', out);
    }
}

int main(int argc, char **argv)
{
#ifdef __APPLE__
    if (mach_timebase_info(&timebase) != KERN_SUCCESS) {
        fputs("Could not initialize hardware clock\n", stderr);
        return 1;
    }
#endif
    int rounds = DEFAULT_ROUNDS;
    if (argc > 1) {
        rounds = atoi(argv[1]);
        if (rounds < 1 || rounds > 1000) {
            fputs("Usage: chess_perf [rounds: 1..1000]\n", stderr);
            return 1;
        }
    }
    puts("Preparing 300 positions and checking optimized/profiled builds...");
    prepare_positions();
    validate_builds(); // Also warms code/data before collecting timings.
    double timer_samples[POSITIONS];
    for (int i = 0; i < POSITIONS; i++) {
        uint64_t start = now_ns();
        timer_samples[i] = (double)(now_ns() - start);
    }
    double clock_pair = summarize(timer_samples).mean;
    uint64_t start = now_ns();
    puts("Timing normal optimized engine...");
    benchmark_normal(rounds);
    puts("Collecting nested call counts and inclusive/exclusive times...");
    benchmark_nested();
    double elapsed = (now_ns() - start) / 1e9;

    struct timeval wall;
    gettimeofday(&wall, NULL);
    struct tm local;
    localtime_r(&wall.tv_sec, &local);
    char date[32], path[96];
    strftime(date, sizeof(date), "%Y%m%d_%H%M%S", &local);
    snprintf(path, sizeof(path), "test_%s_%06ld.txt", date, (long)wall.tv_usec);
    FILE *out = fopen(path, "wx"); // Never overwrite a prior report.
    if (!out) {
        perror(path);
        return 1;
    }
    write_report(out, rounds, clock_pair, elapsed);
    if (fclose(out) != 0) {
        perror("report write");
        return 1;
    }
    printf("Results: %s\n", path);
    printf("generate_legal_moves: %.4f us/call; checksum: %llu\n",
           summarize(position_ns[LEGAL]).mean / 1000,
           (unsigned long long)result_sink);
    return 0;
}

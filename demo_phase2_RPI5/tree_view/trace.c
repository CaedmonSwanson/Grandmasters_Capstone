#define _POSIX_C_SOURCE 200809L
#include "trace.h"
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

static TreeTrace *recording;
static uint32_t stack[TREE_ITERATIONS];
static chess_move_t pending[TREE_ITERATIONS];
static int base_ply, iteration, active_ply;
static double trace_started;
static TreeTraceObserver live_observer;
static void *live_observer_user;
static bool live_force;

/* ---- Live recording: an even sample of the whole search ---------------------
 * The presentation's buffer holds a few million records, the search expands far
 * more nodes (depth 8: ~8 M engine nodes, ~50 M candidate children). The old
 * live mode kept the first nodes each root move and ply reached in search
 * order, so early corners were dense and the rest of the tree empty. Now every
 * expansion (a node whose legal children the engine generated) gets a key from
 * a low-discrepancy sequence over the expansions of its ply, and its children
 * are recorded (all of them, or none) only if that key is below the ply's rate.
 * When the buffer is full, the rate of the ply holding the most records is
 * cut by a quarter (repeatedly, until about 80 % of the buffer would remain) and the
 * buffer is compacted in place: every recorded expansion whose key is no longer
 * below its ply's rate is removed with its subtree. Rates only ever fall, so
 * what remains is exactly the sample those final rates would have taken from
 * the start: every expansion of a ply has the same chance to be in the file,
 * wherever and whenever the engine reached it, and the plies end up with about
 * equal numbers of records (shallow plies complete). Plies 0 and 1 are never
 * thinned. The quiescence search (kind 1) has its own rates and may hold at most
 * LIVE_Q_SHARE of the records. A recorded expansion's ancestors are always
 * recorded; the completed PV is retained as before (tree_trace_complete).
 * Deterministic: the keys depend only on the engine's own order of expansions. */
enum { LIVE_PV_RESERVE=8192, LIVE_KINDS=2, LIVE_BRANCHES=256 };
#define LIVE_ONE (UINT64_C(1)<<32)
#define LIVE_MIN_RATE (LIVE_ONE>>24)
#define LIVE_TARGET .80   /* fill left after a tightening */
#define LIVE_REFILL .90   /* tighten again at once if a compaction left more than this */
#define LIVE_STEP .75     /* a tightening step multiplies one ply's rate by this */
#define LIVE_Q_SHARE .30  /* quiescence's share of the records, at most */
static uint64_t live_rate[LIVE_KINDS][TREE_ITERATIONS];
static uint64_t live_seen[LIVE_KINDS][TREE_ITERATIONS];       /* engine expansions, recorded node or not */
static uint64_t live_candidates[LIVE_KINDS][TREE_ITERATIONS]; /* expansions of recorded nodes (key index) */
static uint64_t live_kept[LIVE_KINDS][TREE_ITERATIONS];       /* recorded expansions in the buffer */
static uint64_t live_records[LIVE_KINDS][TREE_ITERATIONS];    /* their children */
static uint64_t live_entered[LIVE_KINDS][TREE_ITERATIONS];    /* engine nodes entered at each ply (all) */
static uint64_t live_qroots[TREE_ITERATIONS];                 /* leaves that went into quiescence */
static uint64_t live_branch_entered[LIVE_BRANCHES];          /* engine nodes (both kinds) below each root move */
static unsigned live_branch;
static uint32_t *live_key,*live_map;static size_t live_room;  /* per node: its expansion's key (bit 0: kind); scratch */
static unsigned live_compactions;static uint64_t live_dropped;static double live_compact_seconds;
static int live_quiescence=-1;
static bool live_rates_set;

void tree_trace_live_observer(TreeTraceObserver observer,void *user){live_observer=observer;live_observer_user=user;}
static double monotonic_seconds(void){
    struct timespec value;clock_gettime(CLOCK_MONOTONIC,&value);
    return value.tv_sec+value.tv_nsec*1e-9;
}
static bool quiescence_on(void){
    if(live_quiescence<0){const char *v=getenv("LAB_TREE_QUIESCENCE");live_quiescence=!(v&&*v=='0');}
    return live_quiescence;
}

bool tree_same_move(chess_move_t a, chess_move_t b){
    return a.from == b.from && a.to == b.to && a.type == b.type;
}

bool tree_mapping_create(TreeMapping *mapping, uint32_t capacity){
    *mapping = (TreeMapping){0};
    if(capacity < 64 || capacity > 16000000) return false;
    /* A large shared recording buffer: keep it in RAM on a Pi (LAB_LIVE_DIR=/dev/shm). */
    const char *base = getenv("LAB_LIVE_DIR");
    if(!base || !*base) base = "/tmp";
    if(snprintf(mapping->path, sizeof(mapping->path), "%s/ece453-tree-XXXXXX", base) >= (int)sizeof(mapping->path)) return false;
    int fd = mkstemp(mapping->path);
    if(fd < 0) return false;
    mapping->bytes = sizeof(TreeTrace) + (size_t)capacity * sizeof(TreeNode);
    if(ftruncate(fd, mapping->bytes) != 0){
        close(fd);
        unlink(mapping->path);
        return false;
    }
    mapping->trace = mmap(NULL, mapping->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if(mapping->trace == MAP_FAILED){
        mapping->trace = NULL;
        unlink(mapping->path);
        return false;
    }
    TreeTrace *t = mapping->trace;
    t->magic = TREE_MAGIC;
    t->capacity = capacity;
    atomic_init(&t->count, 0);
    atomic_init(&t->current, 0);
    atomic_init(&t->latest, 0);
    atomic_init(&t->completed, 0);
    atomic_init(&t->step, 0);
    atomic_init(&t->overflow, 0);
    atomic_init(&t->running, 0);
    for(int i = 0; i < TREE_ITERATIONS; i++) atomic_init(&t->roots[i], 0);
    if(!atomic_is_lock_free(&t->count)){
        tree_mapping_close(mapping);
        return false;
    }
    return true;
}

void tree_mapping_close(TreeMapping *mapping){
    if(mapping->trace) munmap(mapping->trace, mapping->bytes);
    if(mapping->path[0]) unlink(mapping->path);
    *mapping = (TreeMapping){0};
}

static void attach(void){
    if(recording) return;
    const char *path = getenv("ECE453_TREE_TRACE");
    if(!path) return;
    int fd = open(path, O_RDWR);
    if(fd < 0) return;
    struct stat info;
    if(fstat(fd, &info) != 0 || info.st_size < (off_t)sizeof(TreeTrace)){
        close(fd);
        return;
    }
    TreeTrace *t = mmap(NULL, info.st_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if(t == MAP_FAILED) return;
    if(t->magic != TREE_MAGIC || sizeof(*t) + (size_t)t->capacity * sizeof(TreeNode) != (size_t)info.st_size){
        munmap(t, info.st_size);
        return;
    }
    recording = t;
}

void tree_trace_begin(SearchContext *ctx, const chess_state_t *state, int depth){
    (void)ctx;
    (void)depth;
    attach();
    if(!recording) return;
    atomic_store(&recording->running, 0);
    atomic_store(&recording->count, 0);
    atomic_store(&recording->current, 0);
    atomic_store(&recording->latest, 0);
    atomic_store(&recording->completed, 0);
    atomic_store(&recording->step, 0);
    atomic_store(&recording->overflow, 0);
    for(int i = 0; i < TREE_ITERATIONS; i++) atomic_store(&recording->roots[i], 0);
    memset(recording->iteration_stats,0,sizeof(recording->iteration_stats));
    trace_started=monotonic_seconds();
    recording->position = *state;
    base_ply = state->ply_count;
    iteration = active_ply = 0;
    live_rates_set=false;
    memset(stack, 0, sizeof(stack));
    memset(pending, 0, sizeof(pending));
    atomic_store(&recording->running, 1);
}

static unsigned tick(void){
    return atomic_fetch_add(&recording->step, 1) + 1;
}

/* Which target squares two or more moves of one piece type share: only those
 * need the disambiguation scan (it was a scan of every move for every child). */
typedef struct { uint64_t shared[8]; } SanContext;
static void san_prepare(SanContext *c, const chess_state_t *state, const chess_move_list_t *moves){
    uint64_t once[8] = {0};
    memset(c, 0, sizeof(*c));
    for(int i = 0; i < moves->count; i++){
        chess_move_t m = moves->moves[i];
        int piece = state->board[m.from] & 7;
        if(piece == PAWN || m.type == 16 || m.type == 17) continue;
        uint64_t bit = UINT64_C(1) << m.to;
        if(once[piece] & bit) c->shared[piece] |= bit;
        once[piece] |= bit;
    }
}

// Check and mate suffixes are calculated for the inspected board in the UI
static void notation(char text[12], const chess_state_t *state, chess_move_t move, const chess_move_list_t *moves, const SanContext *san){
    if(move.type == 16 || move.type == 17){
        snprintf(text, 12, "%s", move.type == 16 ? "O-O" : "O-O-O");
        return;
    }
    int piece = state->board[move.from] & 7;
    int at = 0;
    bool capture = state->board[move.to] != EMPTY || move.type == 32;
    const char letters[] = " PNBRQK";
    if(piece != PAWN) text[at++] = letters[piece];
    bool ambiguous = false, file_same = false, rank_same = false;
    if(piece != PAWN && (san->shared[piece] >> move.to & 1)){
        for(int i = 0; i < moves->count; i++){
            chess_move_t other = moves->moves[i];
            if(other.to != move.to || other.from == move.from || (state->board[other.from] & 7) != piece) continue;
            ambiguous = true;
            if(other.from % 8 == move.from % 8) file_same = true;
            if(other.from / 8 == move.from / 8) rank_same = true;
        }
    }
    if((piece == PAWN && capture) || (ambiguous && (!file_same || rank_same))) text[at++] = 'a' + move.from % 8;
    if(ambiguous && file_same) text[at++] = '1' + move.from / 8;
    if(capture) text[at++] = 'x';
    text[at++] = 'a' + move.to % 8;
    text[at++] = '1' + move.to / 8;
    if(move.type >= 1 && move.type <= 4){
        text[at++] = '=';
        text[at++] = " NBRQ"[move.type];
    }
    text[at] = 0;
}

static unsigned live_limit(void){
    return recording->capacity > LIVE_PV_RESERVE + 64 ? recording->capacity - LIVE_PV_RESERVE : recording->capacity / 2;
}

static uint32_t add_node(uint32_t parent, chess_move_t move, const chess_state_t *state, const chess_move_list_t *moves, const SanContext *san, unsigned flags){
    uint32_t id = atomic_load(&recording->count) + 1;
    if(id >= (live_observer && !live_force ? live_limit() : recording->capacity)){
        atomic_store(&recording->overflow, 1);
        if(parent) atomic_fetch_or(&recording->nodes[parent].flags, TREE_FULL);
        return 0;
    }
    TreeNode *n = &recording->nodes[id];
    n->parent = parent;
    n->move = move;
    n->side = parent ? !state->turn : state->turn;
    n->ply = parent ? recording->nodes[parent].ply + 1 : 0;
    n->iteration = iteration;
    if(parent) notation(n->san, state, move, moves, san);
    else snprintf(n->san, sizeof(n->san), "ROOT");
    atomic_init(&n->first_child, 0);
    atomic_init(&n->child_count, 0);
    atomic_init(&n->best_child, 0);
    atomic_init(&n->status, parent ? TREE_WAITING : TREE_ACTIVE);
    atomic_init(&n->flags, flags);
    atomic_init(&n->entered, parent ? 0 : tick());
    atomic_init(&n->finished, 0);
    atomic_init(&n->score, TREE_NO_SCORE);
    if(live_key && id < live_room) live_key[id] = 0;
    atomic_store_explicit(&recording->count, id, memory_order_release);
    return id;
}

/* ---- Live sample: keys, compaction, tightening ---- */
static uint32_t live_key_for(uint64_t index, int ply, int kind){
    /* Weyl sequence (golden ratio in 32-bit fixed point): consecutive indices
     * are spread evenly over [0,1), so any rate keeps an evenly spaced subset,
     * and a lower rate keeps a subset of a higher one. Bit 0 holds the kind;
     * keys 0 and 1 are reserved for expansions that are always kept. */
    uint32_t u = (uint32_t)(index * UINT64_C(2654435769) + (uint64_t)ply * UINT64_C(0x7F4A7C15) + (uint64_t)kind * UINT64_C(0x3C6EF372));
    u = (u & ~1u) | (uint32_t)kind;
    return u > 1 ? u : 2u | (uint32_t)kind;
}
/* One pass (the buffer is a hundred megabytes; on the Pi 5 a pass is memory
 * bound): a node is kept when its parent was kept with its expansion; kept
 * nodes move down in order (a slot is only written after its own node moved),
 * so parents stay before children and sibling runs stay contiguous. live_map
 * holds each old id's new id, with LIVE_EXPANDS set when that node's children
 * stay; children always come after their parent, so their new ids are known
 * when a parent is moved (first_child is fixed up when its first child moves). */
#define LIVE_EXPANDS 0x80000000u
static void live_compact(void){
    unsigned count = atomic_load(&recording->count), next = 0;
    TreeNode *nodes = recording->nodes;
    memset(live_kept, 0, sizeof(live_kept));
    memset(live_records, 0, sizeof(live_records));
    for(unsigned id = 1; id <= count; id++){
        TreeNode *src = &nodes[id];
        unsigned parent = src->parent, up = parent ? live_map[parent] : 0;
        if(parent && !(up & LIVE_EXPANDS)){ live_map[id] = 0; continue; }
        unsigned to = ++next, children = atomic_load(&src->child_count);
        uint32_t key = live_key[id];
        bool expands = children && (key <= 1 || key < live_rate[key & 1][src->ply]);
        live_map[id] = to | (expands ? LIVE_EXPANDS : 0);
        TreeNode *n = &nodes[to];
        if(to != id){ memcpy(n, src, sizeof(*n)); live_key[to] = key; }
        n->parent = up & ~LIVE_EXPANDS;
        /* The parent (already moved) still names its first and preferred child
         * by old id; both are its children, which all stay: update them as
         * that child moves. A later sibling's old id is above any new id here. */
        if(parent){
            TreeNode *p = &nodes[n->parent];
            if(atomic_load(&p->first_child) == id) atomic_store(&p->first_child, to);
            if(atomic_load(&p->best_child) == id) atomic_store(&p->best_child, to);
        }
        if(children){
            if(expands){
                int kind = key & 1;
                live_kept[kind][n->ply]++;
                live_records[kind][n->ply] += children;
            }else{
                atomic_store(&n->first_child, 0);
                atomic_store(&n->child_count, 0);
                atomic_store(&n->best_child, 0);
                atomic_fetch_or(&n->flags, TREE_FULL);
                live_dropped++;
            }
        }
    }
    for(int p = 0; p < TREE_ITERATIONS; p++) stack[p] = stack[p] && stack[p] <= count ? live_map[stack[p]] & ~LIVE_EXPANDS : 0;
    unsigned current = atomic_load(&recording->current);
    atomic_store(&recording->current, current && current <= count ? live_map[current] & ~LIVE_EXPANDS : 0);
    atomic_store_explicit(&recording->count, next, memory_order_release);
    live_compactions++;
}
static int live_largest(double records[LIVE_KINDS][TREE_ITERATIONS], int kind){
    int best = -1;
    for(int p = kind ? 0 : 2; p < TREE_ITERATIONS; p++)
        if(live_rate[kind][p] > LIVE_MIN_RATE && records[kind][p] >= 1 && (best < 0 || records[kind][p] > records[kind][best])) best = p;
    return best;
}
/* The buffer is full: lower the rates of the plies holding the most records
 * until about LIVE_TARGET of it would remain, then compact. */
static void live_tighten(void){
    double started = monotonic_seconds(), limit = live_limit(), target = LIVE_TARGET * limit;
    for(int round = 0; round < 6; round++){
        double records[LIVE_KINDS][TREE_ITERATIONS], total = 0, quiet = 0;
        for(int k = 0; k < LIVE_KINDS; k++) for(int p = 0; p < TREE_ITERATIONS; p++){
            records[k][p] = (double)live_records[k][p]; total += records[k][p]; if(k) quiet += records[k][p];
        }
        bool changed = false;
        for(int guard = 0; total > target && guard < 256; guard++){
            int kind = quiet > LIVE_Q_SHARE * target ? 1 : 0, ply = live_largest(records, kind);
            if(ply < 0){ kind = !kind; ply = live_largest(records, kind); }
            if(ply < 0) break;
            live_rate[kind][ply] = (uint64_t)(live_rate[kind][ply] * LIVE_STEP); changed = true;
            /* Estimate: that ply's records shrink by the step, and so does
             * everything below it (all of quiescence lies below the main search). */
            for(int k = 0; k < LIVE_KINDS; k++) for(int p = 0; p < TREE_ITERATIONS; p++)
                if((k == kind && p >= ply) || (kind == 0 && k == 1)){
                    double cut = records[k][p] * (1 - LIVE_STEP);
                    total -= cut; if(k) quiet -= cut; records[k][p] -= cut;
                }
        }
        if(!changed) break;
        live_compact();
        if(atomic_load(&recording->count) <= LIVE_REFILL * limit) break;
    }
    live_compact_seconds += monotonic_seconds() - started;
}

static void record_children(uint32_t id, chess_state_t *state, const chess_move_list_t *moves, unsigned flags){
    TreeNode *n = &recording->nodes[id];
    SanContext san;
    san_prepare(&san, state, moves);
    unsigned first = 0, count = 0;
    for(int i = 0; i < moves->count; i++){
        uint32_t child = add_node(id, moves->moves[i], state, moves, &san, flags);
        if(!child) break;
        if(!first) first = child;
        count++;
    }
    atomic_store(&n->first_child, first);
    atomic_store_explicit(&n->child_count, count, memory_order_release);
}

/* One expansion of the node at active_ply: record all its children or none. */
static void expand(int kind, chess_state_t *state, const chess_move_list_t *moves){
    int ply = active_ply;
    if(ply < 0 || ply + 1 >= TREE_ITERATIONS || !moves->count) return;
    if(live_observer) live_seen[kind][ply]++;
    uint32_t id = stack[ply];
    if(!id) return;
    TreeNode *n = &recording->nodes[id];
    if(atomic_load(&n->child_count)) return;
    if(live_observer && !live_force){
        uint32_t key = n->parent ? live_key_for(live_candidates[kind][ply]++, ply, kind) : (uint32_t)kind;
        unsigned need = (unsigned)moves->count;
        if(key >= live_rate[kind][ply]){ atomic_store(&recording->overflow, 1); atomic_fetch_or(&n->flags, TREE_FULL); return; }
        if(atomic_load(&recording->count) + need + 1 >= live_limit()){
            if(live_key) live_tighten();
            id = stack[ply];
            if(!id) return; /* this node's own branch left the sample */
            n = &recording->nodes[id];
            if(key >= live_rate[kind][ply] || atomic_load(&recording->count) + need + 1 >= live_limit()){
                atomic_store(&recording->overflow, 1); atomic_fetch_or(&n->flags, TREE_FULL); return;
            }
        }
        if(live_key) live_key[id] = key;
        live_kept[kind][ply]++;
        live_records[kind][ply] += need;
    }
    record_children(id, state, moves, kind ? TREE_QS : 0);
}

void tree_trace_children(chess_state_t *state, const chess_move_list_t *moves){
    if(!recording || active_ply >= TREE_ITERATIONS) return;
    expand(0, state, moves);
}

void tree_trace_qchildren(chess_state_t *state, const chess_move_list_t *moves){
    if(!recording || !quiescence_on() || active_ply >= TREE_ITERATIONS) return;
    expand(1, state, moves);
}

static void finish(uint32_t id, bool stopped){
    if(!id) return;
    TreeNode *n = &recording->nodes[id];
    unsigned first = atomic_load(&n->first_child);
    unsigned count = atomic_load(&n->child_count);
    unsigned step = tick();
    for(unsigned i = 0; i < count; i++){
        TreeNode *child = &recording->nodes[first+i];
        if(atomic_load(&child->status) == TREE_WAITING){
            atomic_store(&child->finished, step);
            atomic_store(&child->status, stopped ? TREE_ABORTED : TREE_PRUNED);
        }
    }
    atomic_store(&n->finished, step);
    atomic_store(&n->status, stopped ? TREE_ABORTED : TREE_DONE);
}

/* A new iteration of the live sample: rates carry over from the previous one
 * (the new deepest main ply starts at the rate of the one above it, and the
 * quiescence rates move one ply deeper with the leaves). */
static void live_prepare(int depth){
    unsigned room = recording->capacity + 1;
    if(!live_key || live_room < room){
        free(live_key); free(live_map);
        live_key = calloc(room, sizeof(*live_key)); live_map = calloc(room, sizeof(*live_map));
        if(!live_key || !live_map){ free(live_key); free(live_map); live_key = live_map = NULL; live_room = 0; }
        else live_room = room;
    }
    if(!live_rates_set){
        for(int k = 0; k < LIVE_KINDS; k++) for(int p = 0; p < TREE_ITERATIONS; p++) live_rate[k][p] = LIVE_ONE;
        live_rates_set = true;
    }else{
        if(depth >= 2) live_rate[0][depth-1] = live_rate[0][depth-2];
        for(int p = TREE_ITERATIONS-1; p >= 1; p--) live_rate[1][p] = p-1 >= depth-1 ? live_rate[1][p-1] : LIVE_ONE;
    }
    memset(live_seen, 0, sizeof(live_seen)); memset(live_candidates, 0, sizeof(live_candidates));
    memset(live_kept, 0, sizeof(live_kept)); memset(live_records, 0, sizeof(live_records));
    memset(live_entered, 0, sizeof(live_entered)); memset(live_qroots, 0, sizeof(live_qroots));
    memset(live_branch_entered, 0, sizeof(live_branch_entered));
    live_branch = 0; live_compactions = 0; live_dropped = 0; live_compact_seconds = 0;
}

void tree_trace_iteration(SearchContext *ctx, chess_state_t *state, const chess_move_list_t *moves, int depth){
    (void)ctx;
    if(!recording || depth < 1 || depth >= TREE_ITERATIONS) return;
    iteration = depth;
    if(live_observer){
        atomic_store(&recording->count,0);atomic_store(&recording->overflow,0);
        for(int i=0;i<TREE_ITERATIONS;i++)atomic_store(&recording->roots[i],0);
        live_prepare(depth);
    }
    active_ply = 0;
    memset(stack, 0, sizeof(stack));
    stack[0] = add_node(0, (chess_move_t){0}, state, moves, NULL, 0);
    if(!stack[0]) return;
    atomic_store(&recording->roots[depth], stack[0]);
    atomic_store(&recording->latest, depth);
    atomic_store(&recording->current, stack[0]);
    tree_trace_children(state, moves);
    if(live_observer)live_observer(recording,depth,false,NULL,live_observer_user);
}

chess_move_undo_t tree_trace_move(chess_state_t *state, chess_move_t move){
    int ply = state->ply_count - base_ply + 1;
    if(recording && ply > 0 && ply < TREE_ITERATIONS) pending[ply] = move;
    return make_bot_move(state, move);
}

/* Become the child of stack[ply-1] that the move just made leads to (or none). */
static void enter_child(int ply, int kind){
    active_ply = ply;
    stack[ply] = 0;
    uint32_t parent = stack[ply-1];
    if(parent){
        TreeNode *p = &recording->nodes[parent];
        unsigned first = atomic_load(&p->first_child);
        unsigned count = atomic_load(&p->child_count);
        for(unsigned i = 0; i < count; i++){
            uint32_t id = first+i;
            TreeNode *n = &recording->nodes[id];
            if(!tree_same_move(n->move, pending[ply])) continue;
            if(live_observer && ply == 1) live_branch = i < LIVE_BRANCHES ? i : LIVE_BRANCHES-1;
            stack[ply] = id;
            atomic_store(&n->entered, tick());
            atomic_store(&n->status, TREE_ACTIVE);
            atomic_store(&recording->current, id);
            break;
        }
    }
    if(live_observer){
        live_entered[kind][ply]++;
        if(live_branch < LIVE_BRANCHES) live_branch_entered[live_branch]++;
    }
}

uint32_t tree_trace_enter(chess_state_t *state, int depth, int ply){
    (void)state;
    (void)depth;
    if(!recording || ply <= 0 || ply >= TREE_ITERATIONS) return 0;
    enter_child(ply, 0);
    return (uint32_t)ply;
}

/* The quiescence call a leaf makes at its own ply is that leaf (nothing to
 * enter); the calls quiescence makes after each of its moves are children. */
uint32_t tree_trace_qenter(chess_state_t *state, int ply){
    (void)state;
    if(!recording || !quiescence_on()) return 0;
    if(ply == active_ply){
        if(live_observer && ply >= 0 && ply < TREE_ITERATIONS) live_qroots[ply]++;
        return 0;
    }
    if(ply != active_ply + 1 || ply <= 0 || ply >= TREE_ITERATIONS) return 0;
    enter_child(ply, 1);
    return (uint32_t)ply;
}

void tree_trace_flag(unsigned flag){
    if(recording && active_ply >= 0 && active_ply < TREE_ITERATIONS && stack[active_ply]){
        TreeNode *node = &recording->nodes[stack[active_ply]];
        if(!(atomic_load(&node->flags) & flag)) atomic_fetch_or(&node->flags, flag);
    }
}

void tree_trace_leave(SearchContext *ctx, uint32_t token, int score, int alpha, int beta){
    if(!recording || !token || token >= TREE_ITERATIONS) return;
    int ply = (int)token;
    uint32_t id = stack[ply];
    if(id){
        TreeNode *n = &recording->nodes[id];
        if(!ctx->stopped){
            atomic_store(&n->score, score);
            unsigned flag = score <= alpha ? TREE_UPPER : score >= beta ? TREE_LOWER : 0;
            atomic_fetch_or(&n->flags, flag);
            if(n->parent){
                TreeNode *p = &recording->nodes[n->parent];
                int previous = atomic_load(&p->score);
                if(previous == TREE_NO_SCORE || (p->side == WHITE ? score > previous : score < previous)){
                    atomic_store(&p->score, score);
                    atomic_store(&p->best_child, id);
                }
            }
        }
        finish(id, ctx->stopped);
        atomic_store(&recording->current, n->parent);
    }
    active_ply = ply - 1;
}

/* A quiescence node keeps its own value and bound; it never becomes its
 * parent's preferred child, so the drawn PV stays the engine's own line. */
void tree_trace_qleave(SearchContext *ctx, uint32_t token, int score, int alpha, int beta){
    if(!recording || !token || token >= TREE_ITERATIONS) return;
    int ply = (int)token;
    uint32_t id = stack[ply];
    if(id){
        TreeNode *n = &recording->nodes[id];
        if(!ctx->stopped){
            atomic_store(&n->score, score);
            atomic_fetch_or(&n->flags, score <= alpha ? TREE_UPPER : score >= beta ? TREE_LOWER : 0);
        }
        finish(id, ctx->stopped);
        atomic_store(&recording->current, n->parent);
    }
    active_ply = ply - 1;
}

void tree_trace_complete(SearchContext *ctx, int score, const ChessLine *line){
    if(!recording || !stack[0]) return;
    double now=monotonic_seconds();
    bool timed=ctx->deadline>0;
    TreeSearchStats stats={
        .nodes_visited=ctx->nodes_visited,.nodes_pruned=ctx->nodes_pruned,
        .leaves_visited=ctx->leaves_visited,.estimated_leaves_pruned=ctx->estimated_leaves_pruned,
        .tt_nodes=ctx->tt_nodes,.tt_hits=ctx->tt_hits,.tt_hints=ctx->tt_hints,
        .tt_updates=ctx->tt_updates,.tt_evictions=ctx->tt_evictions,
        .table_count=ctx->table_count,.table_bytes=ctx->table_count*sizeof(*ctx->table),
        .seconds=fmax(0,now-trace_started),
        .iteration_seconds=ctx->iteration_started>0?fmax(0,now-ctx->iteration_started):0,
        .last_iteration_seconds=ctx->last_iteration_seconds,
        .budget_seconds=timed?fmax(0,now-(ctx->deadline-ctx->time_ms*.001)):0,
        .overrun_seconds=timed?fmax(0,now-ctx->deadline):0,
        .time_ms=ctx->time_ms,.current_depth=ctx->current_iteration_depth,
        .completed_depth=ctx->completed_iteration_depth,.budget_active=timed,.available=1,
    };
    recording->iteration_stats[iteration]=stats;
    uint32_t root = stack[0];
    atomic_store(&recording->nodes[root].score, score);
    finish(root, false);
    uint32_t id = root;
    chess_state_t pv_position=recording->position;
    for(int ply = 0; id && ply < TREE_ITERATIONS; ply++){
        TreeNode *n = &recording->nodes[id];
        atomic_fetch_or(&n->flags, TREE_PV);
        if(!line || ply >= line->length) break;
        unsigned first = atomic_load(&n->first_child), count = atomic_load(&n->child_count);
        id = 0;
        for(unsigned i = 0; i < count; i++){
            if(tree_same_move(recording->nodes[first+i].move, line->moves[ply])){
                id = first+i;
                atomic_store(&n->best_child, id);
                break;
            }
        }
        if(live_observer&&(!id||(atomic_load(&n->flags)&TREE_FULL))){
            /* The completed PV is a real search result even when its branch
             * was left out of the sample. Preserve that path independently;
             * these nodes carry no invented scores or synthetic descendants. */
            chess_move_list_t legal;generate_legal_moves(&pv_position,&legal);
            bool valid=false;for(int k=0;k<legal.count;k++)if(tree_same_move(legal.moves[k],line->moves[ply]))valid=true;
            if(valid){
                SanContext san;san_prepare(&san,&pv_position,&legal);
                live_force=true;
                for(int k=0;k<legal.count;k++){
                    bool present=false;
                    for(unsigned j=0;j<count;j++)if(tree_same_move(recording->nodes[first+j].move,legal.moves[k]))present=true;
                    if(present)continue;
                    uint32_t added=add_node((uint32_t)(n-recording->nodes),legal.moves[k],&pv_position,&legal,&san,0);
                    if(!added)break;
                    /* Legal alternatives on the returned PV, but their search
                     * verdict was not retained. Never invent a cutoff/TT hit. */
                    atomic_store(&recording->nodes[added].flags,TREE_FULL);
                    if(tree_same_move(legal.moves[k],line->moves[ply])){id=added;atomic_store(&recording->nodes[added].status,TREE_DONE);}
                }
                live_force=false;
                if(id)atomic_store(&n->best_child,id);
            }
        }
        if(live_observer&&id)make_bot_move(&pv_position,line->moves[ply]);
    }
    /* Publish only after PV links/flags and immutable iteration stats are set. */
    atomic_store_explicit(&recording->completed,iteration,memory_order_release);
    if(live_observer)live_observer(recording,iteration,true,line,live_observer_user);
}

void tree_trace_end(SearchContext *ctx, chess_move_t move, bool found){
    if(!recording) return;
    uint32_t root = stack[0];
    if(root && atomic_load(&recording->nodes[root].status) == TREE_ACTIVE){
        if(ctx->stopped || !found) finish(root, true);
        else{
            ChessLine line = {0};
            uint32_t id = atomic_load(&recording->nodes[root].best_child);
            while(id && line.length < PV_MAX_PLY){
                line.moves[line.length++] = recording->nodes[id].move;
                id = atomic_load(&recording->nodes[id].best_child);
            }
            if(!line.length) line.moves[line.length++] = move;
            tree_trace_complete(ctx, ctx->best_score, &line);
        }
    }
    atomic_store(&recording->current, 0);
    atomic_store(&recording->running, 0);
    tick();
}

void tree_trace_live_report(FILE *table, char *summary, size_t summary_size){
    if(summary && summary_size) summary[0] = 0;
    if(!recording) return;
    unsigned count = atomic_load(&recording->count);
    uint64_t records[LIVE_KINDS][TREE_ITERATIONS] = {{0}}, main_records = 0, quiet_records = 0, quiet_nodes = 0, main_nodes = 0;
    int deepest = 0;
    for(unsigned id = 1; id <= count; id++){
        const TreeNode *n = &recording->nodes[id];
        int kind = atomic_load(&n->flags) & TREE_QS ? 1 : 0;
        if(n->ply < TREE_ITERATIONS) records[kind][n->ply]++;
        if(kind) quiet_records++; else main_records++;
        if(n->ply > deepest) deepest = n->ply;
    }
    for(int p = 0; p < TREE_ITERATIONS; p++){ main_nodes += live_entered[0][p]; quiet_nodes += live_entered[1][p]; }
    if(table){
        fprintf(table, "# Live search sample, iteration %d: capacity %u (limit %u before the PV reserve), %u records "
                       "(%llu main, %llu quiescence); %u compactions in %.1f ms dropped %llu recorded expansions.\n",
                iteration, recording->capacity, live_limit(), count, (unsigned long long)main_records, (unsigned long long)quiet_records,
                live_compactions, live_compact_seconds * 1e3, (unsigned long long)live_dropped);
        fprintf(table, "# Per ply. kind: main or q (quiescence). engine_nodes: the engine entered this many nodes at this ply;\n"
                       "# expansions: nodes it generated moves for (q: with at least one capture/evasion to try);\n"
                       "# recorded_exp: expansions whose children are in the file; rate: their conditional sampling rate;\n"
                       "# records: nodes of this ply in the file; q_leaves: main leaves that ran quiescence.\n");
        fprintf(table, "ply\tkind\tengine_nodes\texpansions\trecorded_exp\trate\trecords\tq_leaves\n");
        for(int p = 0; p < TREE_ITERATIONS; p++) for(int k = 0; k < LIVE_KINDS; k++){
            if(!live_entered[k][p] && !live_seen[k][p] && !records[k][p] && !(k && live_qroots[p])) continue;
            fprintf(table, "%d\t%s\t%llu\t%llu\t%llu\t%.6g\t%llu\t%llu\n", p, k ? "q" : "main", (unsigned long long)live_entered[k][p],
                    (unsigned long long)live_seen[k][p], (unsigned long long)live_kept[k][p], (double)live_rate[k][p] / LIVE_ONE,
                    (unsigned long long)records[k][p], k ? (unsigned long long)live_qroots[p] : 0ull);
        }
        /* Root moves: the root's children are ids 2.. in the engine's order (never thinned). */
        const TreeNode *root = count ? &recording->nodes[1] : NULL;
        unsigned roots = root ? atomic_load(&root->child_count) : 0, first = root ? atomic_load(&root->first_child) : 0;
        if(live_map && roots && first == 2){
            uint64_t below[LIVE_BRANCHES] = {0};
            for(unsigned id = 1; id <= count; id++){
                const TreeNode *n = &recording->nodes[id];
                if(n->ply == 0) live_map[id] = UINT32_MAX;
                else if(n->ply == 1) live_map[id] = id - 2 < LIVE_BRANCHES ? id - 2 : LIVE_BRANCHES - 1;
                else live_map[id] = live_map[n->parent];
                if(n->ply >= 1 && live_map[id] < LIVE_BRANCHES) below[live_map[id]]++;
            }
            fprintf(table, "# Per root move (engine order): records in the file below it (itself included) and engine nodes entered below it.\n");
            fprintf(table, "root\tsan\trecords\tengine_nodes\n");
            for(unsigned i = 0; i < roots && i < LIVE_BRANCHES; i++)
                fprintf(table, "%u\t%s\t%llu\t%llu\n", i, recording->nodes[2+i].san, (unsigned long long)below[i], (unsigned long long)live_branch_entered[i]);
        }
    }
    if(summary && summary_size)
        snprintf(summary, summary_size, "%llu main + %llu quiescence records (engine entered %llu main + %llu quiescence nodes), deepest ply %d, %u compactions %.0f ms",
                 (unsigned long long)main_records, (unsigned long long)quiet_records, (unsigned long long)main_nodes, (unsigned long long)quiet_nodes,
                 deepest, live_compactions, live_compact_seconds * 1e3);
}

bool tree_position(const TreeTrace *trace, uint32_t id, chess_state_t *state){
    if(!id || id > atomic_load(&trace->count)) return false;
    uint32_t path[TREE_ITERATIONS];
    int length = 0;
    while(trace->nodes[id].parent && length < TREE_ITERATIONS){
        path[length++] = id;
        id = trace->nodes[id].parent;
    }
    if(trace->nodes[id].parent) return false;
    *state = trace->position;
    for(int i = length-1; i >= 0; i--) make_bot_move(state, trace->nodes[path[i]].move);
    return true;
}

/*
 * bot_cuts.c - the cuts of the stored search (bot_cuts.h; bot.md 2.4): one real search of the bot,
 * walked once at start-up, and the example each bot page draws, picked from it by a fixed rule.
 *
 * The walk replays every entered node of every pass from the exact root (the game's own moves,
 * session.txt or the recipe, checked against the recorded root board), making each move once with the
 * handwritten engine, and keeps per node its Zobrist key, its static evaluation, whether it is in check
 * and whether it was reached by an irreversible move. The pickers then read the trace's records
 * (status, flags, scores, search order) and those four facts: the root's moves (root), the counts of the
 * whole search (counts), a move refuted by one reply (alphabeta), a node's moves as generated and as
 * searched (ordering), two routes to one position (table), the nine passes (deepening) and a capture
 * chain at the depth limit (quiescence). A cut that finds nothing keeps have == false and its page says
 * so. bot_cuts_build runs once, from any thread; a second call waits for the first and returns its answer.
 * With the recorded fixture the same rules run on visual_lab/assets/search_trace.tsv. This file includes
 * chess.h and no raylib.
 */
#define _POSIX_C_SOURCE 200809L
#include "bot_cuts.h"
#include "../../chess.h"
#include "../../piece_tables.h"
#include "../../tree_view/trace.h"
#define LAB_INSPECT_ENGINE
#include "../tree3d/inspect_position.h"

#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { IN_CHECK = 1, IRREVERSIBLE = 2, WALKED = 4 };

/* Built once: the first call builds (a second caller waits for it and gets its answer); bot_cuts() reads the
 * flag without a lock, so a page never waits on a build another thread is making. */
static BotCuts C;
static bool attempted;
static atomic_bool built;
static pthread_mutex_t build_lock = PTHREAD_MUTEX_INITIALIZER;

/* The build's own state, freed at its end: the trace, the root, and four facts per record. */
static struct {
    const Trace *t;
    const LabLiveState *s;          /* NULL with the fixture */
    chess_state_t root;
    int root_side;
    uint64_t *key;
    int *order, *eval;
    unsigned char *bits;
    int order_next;
    long san_failures;
    struct { bool have; LabSearchStats v; } fixture_stats[TREE_ITERATIONS];
    char sample_path[1100];
} W;

/* ---- small helpers ---- */

static const Node *node(int id) { return &W.t->nodes[id]; }

static BotBound bound_of(int flags)
{
    return (flags & TREE_UPPER) ? BOT_AT_MOST : (flags & TREE_LOWER) ? BOT_AT_LEAST : BOT_EXACT;
}

static int side_at(int id) { return (W.root_side + node(id)->ply) & 1; }

static int last_of_pass(int d) { return d < W.t->deepest ? W.t->roots[d + 1] - 1 : W.t->count; }

static void count_children(int id, int *all, int *searched, int *skipped)
{
    *all = *searched = *skipped = 0;
    for (int c = node(id)->first; c; c = node(c)->next) {
        (*all)++;
        if (node(c)->status == TREE_DONE) (*searched)++;
        else if (node(c)->status == TREE_PRUNED) (*skipped)++;
    }
}

/* Children recorded by the search itself, not the best line's forced fill (trace.c:609-631). */
static bool search_recorded(int id)
{
    for (int c = node(id)->first; c; c = node(c)->next)
        if (node(c)->status == TREE_PRUNED || (node(c)->status == TREE_DONE && !(node(c)->flags & TREE_FULL))) return true;
    return false;
}

static int path_of(int id, int path[TREE_ITERATIONS + 64])
{
    int tmp[TREE_ITERATIONS + 64], n = 0;
    for (int p = id; p && n < TREE_ITERATIONS + 64; p = node(p)->parent) tmp[n++] = p;
    for (int k = 0; k < n; k++) path[k] = tmp[n - 1 - k];
    return n;                       /* path[0] is the pass's root */
}

static bool is_ancestor(int a, int x)
{
    for (int p = node(x)->parent; p; p = node(p)->parent)
        if (p == a) return true;
    return false;
}

/* SAN without check marks, as the trace writes it. */
static void plain_san(const char *in, char out[20])
{
    snprintf(out, 20, "%s", in);
    out[strcspn(out, "+#")] = 0;
}

/* The move with this SAN in s, as a BotMove (squares, the moving piece, the taken one). */
static bool move_of(chess_state_t *s, const char *san, BotMove *out, chess_move_t *engine_move)
{
    char text[20];
    plain_san(san, text);
    chess_move_t m;
    if (!lab_engine_find_move(s, text, &m)) return false;
    if (out) {
        memset(out, 0, sizeof *out);
        snprintf(out->san, sizeof out->san, "%s", text);
        out->from = (int8_t)m.from;
        out->to = (int8_t)m.to;
        out->piece = (int8_t)(s->board[m.from] & 7);
        out->victim = (int8_t)(m.type == 32 ? PAWN : s->board[m.to] & 7);
    }
    if (engine_move) *engine_move = m;
    return true;
}

/* Plays the records' moves of a path (path[1..n-1]) from the root into s; false when one fails. */
static bool replay(const int *path, int n, chess_state_t *s, BotMove *moves, int max_moves)
{
    *s = W.root;
    for (int k = 1; k < n; k++) {
        BotMove bm;
        chess_move_t m;
        if (!move_of(s, node(path[k])->san, &bm, &m)) return false;
        if (moves && k - 1 < max_moves) moves[k - 1] = bm;
        make_bot_move(s, m);
    }
    return true;
}

/* ---- the walk ---- */

static void walk(int id, chess_state_t *s)
{
    W.key[id] = s->repetition_keys[s->ply_count];
    W.order[id] = W.order_next++;
    W.eval[id] = piece_table_eval(s);
    W.bits[id] = WALKED | (lab_engine_in_check(s) ? IN_CHECK : 0) | (s->repetition_start == s->ply_count ? IRREVERSIBLE : 0);
    if (!node(id)->first) return;
    chess_move_list_t legal;
    generate_legal_moves(s, &legal);
    char text[256][16];
    for (int i = 0; i < legal.count; i++) lab_engine_san(s, legal.moves[i], &legal, text[i]);
    for (int c = node(id)->first; c; c = node(c)->next) {
        if (node(c)->status != TREE_DONE) continue;
        chess_move_t m;
        int found = -1;
        for (int i = 0; i < legal.count && found < 0; i++)
            if (!strcmp(text[i], node(c)->san)) found = i;
        if (found >= 0) m = legal.moves[found];
        else if (!lab_engine_find_move(s, node(c)->san, &m)) { W.san_failures++; continue; }
        chess_move_undo_t undo = make_bot_move(s, m);
        walk(c, s);
        undo_bot_move(s, m, undo);
    }
}

/* ---- one pass's facts: the session's iteration, or the fixture's stats line and best line ---- */

typedef struct {
    bool have;
    int score, length;
    char san[LAB_LIVE_PV][20];
    LabSearchStats stats;
} Pass;

static Pass pass_of(int d)
{
    Pass p = { 0 };
    if (d < 1 || d > W.t->deepest) return p;
    if (W.s) {
        if (d > LAB_LIVE_DEPTH) return p;
        const LabLiveIteration *it = &W.s->iteration[d];
        p.have = it->depth == (uint32_t)d || it->stats.nodes_visited > 0;
        p.score = it->score_cp;
        p.length = it->pv_length < LAB_LIVE_PV ? it->pv_length : LAB_LIVE_PV;
        for (int k = 0; k < p.length; k++) plain_san(it->pv_san[k], p.san[k]);
        p.stats = it->stats;
        return p;
    }
    int r = W.t->roots[d];
    p.score = node(r)->score;
    for (int at = node(r)->best; at && p.length < LAB_LIVE_PV; at = node(at)->best) plain_san(node(at)->san, p.san[p.length++]);
    p.have = W.fixture_stats[d].have;
    p.stats = W.fixture_stats[d].v;
    return p;
}

/* ---- the cuts ---- */

static void cut_root_and_counts(void)
{
    int d = W.t->deepest, r = W.t->roots[d];
    Pass p = pass_of(d);
    BotCutCounts *n = &C.counts;
    if (p.have) {
        n->have = true;
        n->depth = d;
        n->nodes = p.stats.nodes_visited;
        n->skipped = p.stats.nodes_pruned;
        n->tt_hits = p.stats.tt_hits;
        n->tt_hints = p.stats.tt_hints;
        n->generated = n->nodes + n->tt_hits + n->skipped;      /* search.c:958, :977-992, :1005, :1014, :1103, :1150 */
        n->table_count = p.stats.table_count;
        n->table_bytes = p.stats.table_bytes;
        n->seconds = p.stats.seconds;
        n->thirty = pow(30, d);                                 /* search.c:9, :1102 */
    }
    if (!r || !node(r)->first) return;
    BotCutRoot *o = &C.root;
    chess_state_t s = W.root;
    chess_move_list_t legal;
    generate_legal_moves(&s, &legal);
    o->depth = d;
    o->side = W.root_side;
    o->moves = legal.count;
    o->score = p.score;
    lab_engine_cells(&s, o->board);
    int k = 0;
    for (int c = node(r)->first; c && k < BOT_FAN; c = node(c)->next, k++) {
        move_of(&s, node(c)->san, &o->fan[k].move, NULL);
        o->fan[k].value = node(c)->score;
        o->fan[k].bound = bound_of(node(c)->flags);
        count_children(c, &o->fan[k].replies, &o->fan[k].searched, &o->fan[k].skipped);
    }
    for (int i = 0; i < p.length && i < BOT_PATH; i++) {
        chess_move_t m;
        if (!move_of(&s, p.san[i], &o->line[i], &m)) break;
        make_bot_move(&s, m);
        o->line_length = i + 1;
    }
    lab_engine_cells(&s, o->leaf);
    o->leaf_eval = piece_table_eval(&s);
    o->have = o->line_length > 0;
}

/* Alpha-beta: a pass whose first root move is searched in full and whose next two are each refuted by
 * their first reply, with most replies never searched; the clearest gap wins (bot.md 2.4). */
static void cut_alphabeta(void)
{
    int best_d = 0;
    double best_clarity = -1;
    for (int d = 2; d <= W.t->deepest; d++) {
        int c1 = node(W.t->roots[d])->first, all, done, pruned;
        if (!c1) continue;
        count_children(c1, &all, &done, &pruned);
        if (!(node(c1)->flags & TREE_PV) || pruned || done != all || all < 3) continue;
        int alpha = node(c1)->score, j = 2, gap = -100000;
        bool ok = true;
        for (int c = node(c1)->next; c && j <= 3; c = node(c)->next, j++) {
            count_children(c, &all, &done, &pruned);
            if (done != 1 || pruned < 2 || node(node(c)->first)->status != TREE_DONE) { ok = false; break; }
            int g = W.root_side == WHITE ? alpha - node(c)->score : node(c)->score - alpha;
            if (g > gap) gap = g;
            if (W.root_side == WHITE ? node(c)->score > alpha : node(c)->score < alpha) alpha = node(c)->score;
        }
        if (!ok || j <= 3) continue;
        double clarity = gap >= 10 ? fmin(gap, 300) + 3 * d : 0.01 * d;
        if (clarity > best_clarity) { best_clarity = clarity; best_d = d; }
    }
    if (!best_d) return;
    BotCutAlphaBeta *a = &C.alphabeta;
    a->depth = best_d;
    a->side = W.root_side;
    int j = 0;
    for (int c = node(W.t->roots[best_d])->first; c && j < 3; c = node(c)->next, j++) {
        chess_state_t s = W.root;
        chess_move_t m;
        move_of(&s, node(c)->san, &a->move[j].move, &m);
        a->move[j].value = node(c)->score;
        a->move[j].bound = bound_of(node(c)->flags);
        count_children(c, &a->move[j].replies, &a->move[j].searched, &a->move[j].skipped);
        make_bot_move(&s, m);
        /* the best reply first, then the next searched ones in search order */
        int order[3], shown = 0, best = node(c)->best;
        if (best && node(best)->status == TREE_DONE) order[shown++] = best;
        for (int g = node(c)->first; g && shown < (j == 0 ? 3 : 1); g = node(g)->next)
            if (node(g)->status == TREE_DONE && g != best) order[shown++] = g;
        for (int i = 0; i < shown; i++) {
            move_of(&s, node(order[i])->san, &a->move[j].reply[i].move, NULL);
            a->move[j].reply[i].value = node(order[i])->score;
            a->move[j].reply[i].bound = bound_of(node(order[i])->flags);
            a->move[j].reply[i].best = order[i] == best;
        }
        a->move[j].shown = shown;
        chess_move_t r;
        if (shown && move_of(&s, a->move[j].reply[0].move.san, NULL, &r)) {
            make_bot_move(&s, r);
            lab_engine_cells(&s, a->move[j].after);
        }
    }
    a->have = j == 3;
}

/* Move ordering: how often the first move tried made the cut-off in the last pass, and one node shown
 * as generated and as searched: after the best root move, where the old line's reply came first. */
static void cut_ordering(void)
{
    BotCutOrdering *o = &C.ordering;
    int d = W.t->deepest;
    for (int id = W.t->roots[d]; id <= last_of_pass(d); id++) {
        const Node *n = node(id);
        if (n->status != TREE_DONE || !n->first || (n->flags & TREE_QS) || n->ply >= n->iteration || !search_recorded(id)) continue;
        if (node(n->first)->flags & TREE_QS) continue;
        int all, done, pruned;
        count_children(id, &all, &done, &pruned);
        if (all < 2 || !pruned) continue;
        o->cut_nodes++;
        if (done == 1) o->cut_first++;
        else if (done == 2) o->cut_second++;
        else o->cut_later++;
    }
    for (int dd = W.t->deepest; dd >= 2; dd--) {
        int c1 = node(W.t->roots[dd])->first;
        if (!c1 || !(node(c1)->flags & TREE_PV) || !search_recorded(c1)) continue;
        Pass now = pass_of(dd), before = pass_of(dd - 1);
        if (before.length < 2 || now.length < 1 || strcmp(before.san[0], now.san[0]) || strcmp(node(c1)->san, now.san[0])) continue;
        if (strcmp(node(node(c1)->first)->san, before.san[1])) continue;
        chess_state_t s = W.root;
        chess_move_t m;
        if (!move_of(&s, node(c1)->san, &o->path[0], &m)) continue;
        make_bot_move(&s, m);
        o->path_length = 1;
        o->depth = dd;
        o->side = (W.root_side + 1) & 1;
        lab_engine_cells(&s, o->board);
        chess_move_list_t legal;
        generate_legal_moves(&s, &legal);
        o->moves = legal.count;
        for (int i = 0; i < legal.count && i < BOT_FAN; i++) {
            char text[16];
            lab_engine_san(&s, legal.moves[i], &legal, text);
            move_of(&s, text, &o->generated[i], NULL);
        }
        static const int value[7] = { 0, 100, 300, 300, 500, 900, 0 };     /* search.c:104, piece_val */
        int k = 0;
        for (int c = node(c1)->first; c && k < BOT_FAN; c = node(c)->next, k++) {
            chess_move_t mv;
            if (!move_of(&s, node(c)->san, &o->searched[k].move, &mv)) continue;
            bool quiet = mv.type == 0 && s.board[mv.to] == EMPTY;           /* search.c:828 */
            o->searched[k].klass = k == 0 ? 0 : quiet ? 2 : 1;
            if (!quiet) {
                int victim = mv.type == 32 ? 100 : value[s.board[mv.to] & 7], attacker = value[s.board[mv.from] & 7];
                o->searched[k].key = 1000000 + victim * 16 - attacker;     /* search.c:900 */
                if (mv.type >= 1 && mv.type <= 4) o->searched[k].key += 16 * (value[mv.type + 1] - 100);
            }
        }
        o->have = true;
        return;
    }
}

typedef struct { uint64_t key; int id; } KeyId;

static int by_key_then_order(const void *a, const void *b)
{
    const KeyId *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return W.order[x->id] - W.order[y->id];
}

/* The table: a node answered from the table (X) and the nearest earlier node of the same pass with the
 * same key that was searched and could have stored it (Y); the shortest, plainest pair wins. */
static void cut_table(void)
{
    int bx = 0, by = 0, bd = 0;
    double best_cost = 1e18;
    for (int d = 2; d <= W.t->deepest; d++) {
        int first = W.t->roots[d], last = last_of_pass(d), n = 0;
        KeyId *v = malloc((size_t)(last - first + 1) * sizeof *v);
        if (!v) return;
        for (int id = first; id <= last; id++)
            if (W.bits[id] & WALKED) v[n++] = (KeyId){ W.key[id], id };
        qsort(v, (size_t)n, sizeof *v, by_key_then_order);
        for (int i = 0; i < n; i++) {
            int x = v[i].id;
            const Node *nx = node(x);
            if (!(nx->flags & TREE_TT) || nx->status != TREE_DONE || nx->first || nx->score == TREE_NO_SCORE) continue;
            int y = 0, twins = 0;
            for (int j = i - 1; j >= 0 && v[j].key == v[i].key; j--) {     /* nearest earlier first */
                int c = v[j].id;
                const Node *nc = node(c);
                twins++;
                if ((nc->flags & TREE_TT) || nc->status != TREE_DONE || !(W.bits[c] & IRREVERSIBLE) || nc->ply > nx->ply) continue;
                if (nc->ply >= nc->iteration || !search_recorded(c) || is_ancestor(c, x)) continue;
                y = c;
                break;
            }
            if (!y) continue;
            int px[TREE_ITERATIONS + 64], py[TREE_ITERATIONS + 64], lx = path_of(x, px), ly = path_of(y, py), common = 0;
            while (common < lx && common < ly && px[common] == py[common]) common++;
            bool same_moves = lx == ly;
            for (int a = common; a < lx && same_moves; a++) {
                bool found = false;
                for (int b = common; b < ly; b++) found = found || !strcmp(node(px[a])->san, node(py[b])->san);
                same_moves = found;
            }
            int tail = lx - common;
            double cost = (tail > 3 ? 100.0 * (tail - 3) : 0) + (tail < 3 ? 60 : 0) + 30 * (common - 1) +
                          (node(y)->ply != nx->ply ? 80 : 0) + (same_moves ? 0 : 25) + (twins > 1 ? 10 : 0) - d;
            if (cost < best_cost) { best_cost = cost; bx = x; by = y; bd = d; }
        }
        free(v);
    }
    if (!bx) return;
    BotCutTable *t = &C.table;
    int px[TREE_ITERATIONS + 64], py[TREE_ITERATIONS + 64], lx = path_of(bx, px), ly = path_of(by, py);
    chess_state_t sy, sx;
    if (lx - 1 > BOT_PATH || ly - 1 > BOT_PATH) return;
    if (!replay(py, ly, &sy, t->first, BOT_PATH) || !replay(px, lx, &sx, t->second, BOT_PATH)) return;
    t->first_length = ly - 1;
    t->second_length = lx - 1;
    while (t->common < t->first_length && t->common < t->second_length && px[t->common + 1] == py[t->common + 1]) t->common++;
    t->depth = bd;
    t->side = side_at(bx);
    lab_engine_cells(&sx, t->board);
    if (node(by)->best) move_of(&sy, node(node(by)->best)->san, &t->best, NULL);
    t->key = W.key[bx];
    t->slot = C.counts.table_count ? t->key & (C.counts.table_count - 1) : 0;    /* search.c:965 */
    t->value = node(bx)->score;
    t->bound = bound_of(node(bx)->flags);
    t->remaining = bd - node(by)->ply;
    count_children(by, &t->first_moves, &t->first_searched, &t->first_skipped);
    t->have = true;
}

/* Deepening: each pass's score, line, positions and time; how many of the old line's positions the new
 * pass tried that line's move first at. */
static void cut_deepening(void)
{
    BotCutDeepening *o = &C.deepening;
    int depths = W.t->deepest < 10 ? W.t->deepest : 10;
    for (int d = 1; d <= depths; d++) {
        Pass p = pass_of(d), before = pass_of(d - 1);
        o->pass[d].score = p.score;
        o->pass[d].length = p.length;
        o->pass[d].nodes = p.stats.nodes_visited;
        o->pass[d].seconds = p.stats.seconds;
        for (int k = 0; k < p.length && k < 10; k++) snprintf(o->pass[d].san[k], sizeof o->pass[d].san[k], "%s", p.san[k]);
        if (d == 1) continue;
        while (o->pass[d].kept < p.length && o->pass[d].kept < before.length && !strcmp(p.san[o->pass[d].kept], before.san[o->pass[d].kept]))
            o->pass[d].kept++;
        int id = W.t->roots[d];
        for (int k = 0; k < before.length && id; k++) {
            if (!search_recorded(id)) break;
            int f = node(id)->first, next = 0;
            o->pass[d].checked++;
            o->pass[d].first += !strcmp(node(f)->san, before.san[k]);
            for (int c = f; c && !next; c = node(c)->next)
                if (node(c)->status == TREE_DONE && !strcmp(node(c)->san, before.san[k])) next = c;
            id = next;
        }
        o->checked += o->pass[d].checked;
        o->first += o->pass[d].first;
    }
    o->depths = depths;
    o->have = depths >= 2 && pass_of(depths).length > 0;
}

/* The chain below a leaf: the searched child whose score is the node's, until a node not in check whose
 * score is its own static evaluation (it stood pat). The number of captures, or -1. */
static int chain_from(int leaf, int out[40])
{
    int len = 0, at = leaf;
    for (;;) {
        const Node *x = node(at);
        if (x->score == TREE_NO_SCORE) return -1;
        if (!(W.bits[at] & IN_CHECK) && x->score == W.eval[at]) return len;
        int next = 0;
        for (int c = x->first; c && !next; c = node(c)->next)
            if (node(c)->status == TREE_DONE && node(c)->score == x->score && (W.bits[c] & WALKED)) next = c;
        if (!next || len >= 40) return -1;
        out[len++] = at = next;
    }
}

static void read_sample(BotCutQuiescence *q)
{
    FILE *f = W.sample_path[0] ? fopen(W.sample_path, "r") : NULL;
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        int ply;
        char kind[8];
        uint64_t engine_nodes, expansions, recorded, records, q_leaves;
        double rate;
        if (line[0] == '#' || sscanf(line, "%d %7s %" SCNu64 " %" SCNu64 " %" SCNu64 " %lf %" SCNu64 " %" SCNu64, &ply, kind,
                                     &engine_nodes, &expansions, &recorded, &rate, &records, &q_leaves) != 8) continue;
        if (!strcmp(kind, "q")) {
            q->q_nodes += engine_nodes;
            if ((engine_nodes || expansions || records) && ply > q->q_deepest) q->q_deepest = ply;
        } else q->main_nodes += engine_nodes;
        q->q_leaves += q_leaves;
    }
    fclose(f);
}

static void cut_quiescence(void)
{
    BotCutQuiescence *q = &C.quiescence;
    int best = 0, best_len = 0, chain[40];
    double best_points = -1e18;
    for (int d = 1; d <= W.t->deepest; d++)
        for (int id = W.t->roots[d]; id <= last_of_pass(d); id++) {
            const Node *n = node(id);
            if (n->status != TREE_DONE || n->ply != n->iteration || (n->flags & TREE_TT) || n->score == TREE_NO_SCORE) continue;
            if (!(W.bits[id] & WALKED)) continue;
            q->leaves++;
            if ((W.bits[id] & IN_CHECK) || abs(n->score) > 30000) continue;
            if (n->score != W.eval[id]) q->changed++;
            if (!n->first || d < 2) continue;
            int len = chain_from(id, chain);
            if (len < 2 || len > 6) continue;
            int gap = abs(n->score - W.eval[id]);
            if (gap < 100) continue;
            int parent = n->parent, grand = parent ? node(parent)->parent : 0;
            double points = (n->flags & TREE_PV) ? 400 : (parent && (node(parent)->flags & TREE_PV)) ? 260 :
                            (grand && (node(grand)->flags & TREE_PV)) ? 150 : 0;
            points += fmin(gap, 400) - 40 * abs(len - 3) + 2 * d;
            if (points > best_points) { best_points = points; best = id; best_len = len; }
        }
    read_sample(q);
    q->chain_recorded = best != 0;
    if (!best) {
        /* no capture chain in the record (the fixture): the best line's last family, the largest gap */
        int d = W.t->deepest, at = W.t->roots[d], parent = 0;
        for (; at && node(at)->best; at = node(at)->best) parent = at;
        int largest = 99;
        for (int c = parent ? node(parent)->first : 0; c; c = node(c)->next) {
            const Node *n = node(c);
            if (n->status != TREE_DONE || n->ply != n->iteration || (n->flags & TREE_TT) || n->score == TREE_NO_SCORE) continue;
            if (!(W.bits[c] & WALKED) || (W.bits[c] & IN_CHECK) || abs(n->score - W.eval[c]) <= largest) continue;
            largest = abs(n->score - W.eval[c]);
            best = c;
        }
        best_len = 0;
    }
    if (!best) return;
    int path[TREE_ITERATIONS + 64], n = path_of(best, path);
    chess_state_t s;
    if (n - 1 > BOT_PATH || !replay(path, n, &s, q->path, BOT_PATH)) return;
    q->path_length = n - 1;
    q->depth = node(best)->iteration;
    q->side = side_at(best);
    lab_engine_cells(&s, q->board);
    q->static_eval = W.eval[best];
    q->value = node(best)->score;
    if (q->chain_recorded) {
        best_len = chain_from(best, chain);
        q->captures = best_len;
        int at = best;
        for (int k = 0; k <= best_len; k++) {
            /* the first capture the exchange test (SEE) turned down, here or further along the chain */
            for (int c = node(at)->first; c && !q->skipped.have; c = node(c)->next) {
                if (node(c)->status != TREE_PRUNED) continue;
                chess_move_t m;
                BotMove bm;
                if (!move_of(&s, node(c)->san, &bm, &m)) continue;
                LabSeeInfo see = lab_engine_see(&s, m);
                if (!see.rejected) continue;
                q->skipped.have = true;
                q->skipped.after = k;
                q->skipped.see = see.see;
                q->skipped.move = bm;
            }
            if (k == best_len) break;
            chess_move_t m;
            if (!move_of(&s, node(chain[k])->san, k < 6 ? &q->capture[k].move : NULL, &m)) break;
            make_bot_move(&s, m);
            if (k < 6) {
                q->capture[k].static_eval = W.eval[chain[k]];
                q->capture[k].value = node(chain[k])->score;
                q->capture[k].check = (W.bits[chain[k]] & IN_CHECK) != 0;
            }
            at = chain[k];
        }
    }
    q->have = true;
}

/* FNV-1a of the chosen paths' moves and the picks' depths: two machines that cut the same search print
 * the same number. */
static uint32_t fnv(uint32_t h, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

static uint32_t digest_of(const BotCuts *c)
{
    uint32_t h = 2166136261u;
    int depths[6] = { c->root.depth, c->alphabeta.depth, c->ordering.depth, c->table.depth, c->deepening.depths, c->quiescence.depth };
    h = fnv(h, depths, sizeof depths);
    for (int i = 0; i < c->root.line_length; i++) h = fnv(h, c->root.line[i].san, strlen(c->root.line[i].san));
    for (int j = 0; j < 3; j++) h = fnv(h, c->alphabeta.move[j].move.san, strlen(c->alphabeta.move[j].move.san));
    for (int i = 0; i < c->ordering.path_length; i++) h = fnv(h, c->ordering.path[i].san, strlen(c->ordering.path[i].san));
    for (int i = 0; i < c->table.first_length; i++) h = fnv(h, c->table.first[i].san, strlen(c->table.first[i].san));
    for (int i = 0; i < c->table.second_length; i++) h = fnv(h, c->table.second[i].san, strlen(c->table.second[i].san));
    for (int i = 0; i < c->quiescence.path_length; i++) h = fnv(h, c->quiescence.path[i].san, strlen(c->quiescence.path[i].san));
    return h;
}

/* ---- the source: session.txt's words and moves, or the recipe's ---- */

static bool conf_value(const char *path, const char *key, char *out, size_t size)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[2048];
    bool found = false;
    size_t n = strlen(key);
    while (!found && fgets(line, sizeof line, f)) {
        if (strncmp(line, key, n) || (line[n] != ' ' && line[n] != '=' && line[n] != '\t')) continue;
        char *v = strchr(line + n, '=');
        if (!v) continue;
        for (v++; *v == ' ' || *v == '\t'; v++) {}
        v[strcspn(v, "\r\n")] = 0;
        char *hash = strstr(v, "  #");
        if (hash) *hash = 0;
        for (size_t e = strlen(v); e > 0 && (v[e - 1] == ' ' || v[e - 1] == '\t'); e--) v[e - 1] = 0;
        snprintf(out, size, "%s", v);
        found = true;
    }
    fclose(f);
    return found;
}

bool bot_session_moves(const char *session_dir, char *out, size_t size)
{
    if (out && size) out[0] = 0;
    if (!session_dir || !out || !size) return false;
    char path[1100];
    snprintf(path, sizeof path, "%s/session.txt", session_dir);
    return conf_value(path, "moves", out, size) && out[0];
}

static void read_source(const char *session_dir, const LabLiveState *s)
{
    static char moves[4096];
    char path[1100], number[32];
    BotCutSource *o = &C.source;
    o->session = true;
    snprintf(path, sizeof path, "%s/session.txt", session_dir ? session_dir : ".");
    const char *recipe = "config/talk_session.conf";
    bool from_session = bot_session_moves(session_dir, moves, sizeof moves) && lab_inspect_root_moves(moves, s->root_board);
    bool from_recipe = !from_session && conf_value(recipe, "moves", moves, sizeof moves) && lab_inspect_root_moves(moves, s->root_board);
    const char *words = from_session ? path : from_recipe ? recipe : NULL;
    if (!from_session && !from_recipe) lab_inspect_root_live(s->turn, s->root_board);    /* the board alone: not exact */
    if (words) {
        conf_value(words, "label", o->label, sizeof o->label);
        conf_value(words, "opponent", o->opponent, sizeof o->opponent);
        if (conf_value(words, "capacity", number, sizeof number)) o->capacity = atoi(number);
    }
    if (from_session) {                         /* only the session knows where and when it was made */
        conf_value(path, "machine", o->machine, sizeof o->machine);
        conf_value(path, "recorded", o->recorded, sizeof o->recorded);
    }
    snprintf(o->bot, sizeof o->bot, "%s", s->bot_white);
    printf("Bot cuts: the root from %s\n", from_session ? "session.txt's moves" : from_recipe ? "the recipe's moves (config/talk_session.conf)"
                                                                                           : "the recorded board alone (not exact)");
}

static bool read_fixture(const char *trace_path)
{
    BotCutSource *o = &C.source;
    snprintf(o->label, sizeof o->label, "RECORDED FIXTURE");
    if (!lab_inspect_root_recorded(trace_path)) return false;
    char path[1100], line[1024];
    snprintf(path, sizeof path, "%s.context.tsv", trace_path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        LabSearchStats v = { 0 };
        int a = 0;
        if (sscanf(line, "stats %d %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
                   " %" SCNu64 " %" SCNu64 " %" SCNu64 " %lf", &a, &v.nodes_visited, &v.nodes_pruned, &v.leaves_visited,
                   &v.estimated_leaves_pruned, &v.tt_nodes, &v.tt_hits, &v.tt_hints, &v.tt_updates, &v.tt_evictions, &v.table_count,
                   &v.table_bytes, &v.seconds) != 13 || a < 1 || a >= TREE_ITERATIONS) continue;
        W.fixture_stats[a].have = true;
        W.fixture_stats[a].v = v;
    }
    if (f) fclose(f);
    snprintf(o->bot, sizeof o->bot, "pc_tb_killer_TT_ID_PV_SEE");
    if ((f = fopen(trace_path, "r"))) {        /* "# bot NAME" in the trace's header */
        while (fgets(line, sizeof line, f) && line[0] == '#')
            if (!strncmp(line, "# bot ", 6)) { line[strcspn(line, "\r\n")] = 0; snprintf(o->bot, sizeof o->bot, "%s", line + 6); }
        fclose(f);
    }
    return true;
}

/* ---- the build ---- */

static bool build(const Trace *trace, const LabLiveState *session, const char *session_dir, const char *fixture_trace);

bool bot_cuts_build(const Trace *trace, const LabLiveState *session, const char *session_dir, const char *fixture_trace)
{
    pthread_mutex_lock(&build_lock);
    if (!attempted) {
        attempted = true;
        atomic_store_explicit(&built, build(trace, session, session_dir, fixture_trace), memory_order_release);
    }
    pthread_mutex_unlock(&build_lock);
    return atomic_load_explicit(&built, memory_order_acquire);
}

static bool build(const Trace *trace, const LabLiveState *session, const char *session_dir, const char *fixture_trace)
{
    bool made = false;
    memset(&C, 0, sizeof C);
    memset(&W, 0, sizeof W);
    if (!trace || !trace->nodes || trace->count < 1 || trace->deepest < 1) return false;
    struct timespec t0, t1, t2;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    W.t = trace;
    W.s = session;
    lab_inspect_engine_init();
    if (session) {
        read_source(session_dir, session);
        snprintf(W.sample_path, sizeof W.sample_path, "%s/turn-%06u/depth-%02d.tsv.sample", session_dir ? session_dir : ".",
                 session->turn, trace->deepest);
    } else if (!fixture_trace || !read_fixture(fixture_trace)) return false;
    bool exact = false;
    if (!lab_engine_root(&W.root, &exact)) return false;
    C.source.exact_root = exact;
    W.root_side = W.root.turn == BLACK ? 1 : 0;

    size_t n = (size_t)trace->count + 1;
    W.key = calloc(n, sizeof *W.key);
    W.order = calloc(n, sizeof *W.order);
    W.eval = calloc(n, sizeof *W.eval);
    W.bits = calloc(n, 1);
    if (W.key && W.order && W.eval && W.bits) {
        for (int d = 1; d <= trace->deepest; d++) {
            if (!trace->roots[d]) continue;
            chess_state_t s = W.root;
            walk(trace->roots[d], &s);
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        cut_root_and_counts();
        cut_alphabeta();
        cut_ordering();
        cut_table();
        cut_deepening();
        cut_quiescence();
        C.digest = digest_of(&C);
        made = true;
    }
    clock_gettime(CLOCK_MONOTONIC, &t2);
    printf("Bot cuts: %d records, %ld SAN failures; walk %.0f ms, picks %.0f ms; digest %08x\n", trace->count, W.san_failures,
           made ? 1e3 * ((t1.tv_sec - t0.tv_sec) + 1e-9 * (t1.tv_nsec - t0.tv_nsec)) : 0,
           made ? 1e3 * ((t2.tv_sec - t1.tv_sec) + 1e-9 * (t2.tv_nsec - t1.tv_nsec)) : 0, C.digest);
    fflush(stdout);
    free(W.key);
    free(W.order);
    free(W.eval);
    free(W.bits);
    W.key = NULL;
    W.order = W.eval = NULL;
    W.bits = NULL;
    return made;
}

const BotCuts *bot_cuts(void)
{
    return atomic_load_explicit(&built, memory_order_acquire) ? &C : NULL;
}

/* For tests/bot_cuts_test.c (not in the header): moves of the record the walk could not make. */
long bot_cuts_san_failures(void)
{
    return W.san_failures;
}

/* ---- the printout: every number a bot page shows ---- */

static const char *score(int cp, BotBound b)
{
    static char out[8][40];
    static int next;
    char *o = out[next++ & 7];
    const char *word = b == BOT_AT_MOST ? "at most " : b == BOT_AT_LEAST ? "at least " : "";
    if (cp >= 31000 || cp <= -31000) snprintf(o, sizeof out[0], "%smate", word);
    else snprintf(o, sizeof out[0], "%s%+.2f", word, cp / 100.0);
    return o;
}

/* A move with what it takes, as the pages say it: "cxb6 (pawn takes bishop)". */
static const char *move_words(const BotMove *m)
{
    static const char *const name[7] = { "", "pawn", "knight", "bishop", "rook", "queen", "king" };
    static char out[8][48];
    static int next;
    char *o = out[next++ & 7];
    if (m->victim > 0 && m->victim < 7 && m->piece > 0 && m->piece < 7)
        snprintf(o, sizeof out[0], "%s (%s takes %s)", m->san, name[m->piece], name[m->victim]);
    else snprintf(o, sizeof out[0], "%s", m->san);
    return o;
}

static void print_line(FILE *out, const char *title, const BotMove *m, int n)
{
    fprintf(out, "%s", title);
    for (int i = 0; i < n; i++) fprintf(out, " %s", move_words(&m[i]));
    fprintf(out, "\n");
}

void bot_cuts_print(const BotCuts *c, FILE *out)
{
    if (!out) return;
    if (!c) { fprintf(out, "BOT CUTS: none\n"); return; }
    const BotCutSource *s = &c->source;
    fprintf(out, "BOT CUTS of the %s: %s; bot %s; opponent %s; machine %s; recorded %s; capacity %d; exact root %s; %ld SAN failures; "
                 "digest %08x\n", s->session ? "stored search" : "recorded fixture", s->label[0] ? s->label : "-", s->bot,
            s->opponent[0] ? s->opponent : "-", s->machine[0] ? s->machine : "-", s->recorded[0] ? s->recorded : "-", s->capacity,
            s->exact_root ? "yes" : "no", W.san_failures, c->digest);

    const BotCutCounts *n = &c->counts;
    if (n->have)
        fprintf(out, "[counts] depth %d: positions searched %" PRIu64 "; moves generated %" PRIu64 "; never searched %" PRIu64
                     " (%.1f %%); table hits %" PRIu64 ", hints %" PRIu64 " (hints %.1f times hits); table %" PRIu64 " slots, %" PRIu64
                     " bytes (%.0f MiB); %.3f s; 30^%d = %.0f (1 in %.0f)\n",
                n->depth, n->nodes, n->generated, n->skipped, 100.0 * n->skipped / fmax(1, n->generated), n->tt_hits, n->tt_hints,
                n->tt_hints / fmax(1, n->tt_hits), n->table_count, n->table_bytes, n->table_bytes / 1048576.0, n->seconds, n->depth,
                n->thirty, n->thirty / fmax(1, n->nodes));
    else fprintf(out, "[counts] none\n");

    const BotCutRoot *r = &c->root;
    if (r->have) {
        fprintf(out, "[root] depth %d, %s to move, %d legal moves, score %s; leaf evaluation %s\n", r->depth, r->side ? "Black" : "White",
                r->moves, score(r->score, BOT_EXACT), score(r->leaf_eval, BOT_EXACT));
        print_line(out, "  best line:", r->line, r->line_length);
        for (int k = 0; k < BOT_FAN && r->fan[k].move.san[0]; k++)
            fprintf(out, "  move %2d %-6s %-16s %2d replies, %2d searched, %2d never searched\n", k + 1, r->fan[k].move.san,
                    score(r->fan[k].value, r->fan[k].bound), r->fan[k].replies, r->fan[k].searched, r->fan[k].skipped);
    } else fprintf(out, "[root] none\n");

    const BotCutAlphaBeta *a = &c->alphabeta;
    if (a->have) {
        fprintf(out, "[alphabeta] depth %d pass\n", a->depth);
        for (int j = 0; j < 3; j++) {
            fprintf(out, "  move %d %-6s %-16s %d replies, %d searched, %d never searched\n", j + 1, a->move[j].move.san,
                    score(a->move[j].value, a->move[j].bound), a->move[j].replies, a->move[j].searched, a->move[j].skipped);
            for (int i = 0; i < a->move[j].shown; i++)
                fprintf(out, "    reply %-6s %s%s\n", a->move[j].reply[i].move.san, score(a->move[j].reply[i].value, a->move[j].reply[i].bound),
                        a->move[j].reply[i].best ? "   (best)" : "");
        }
    } else fprintf(out, "[alphabeta] none\n");

    const BotCutOrdering *o = &c->ordering;
    fprintf(out, "[ordering] last pass: %ld cut-offs: first move tried %ld (%.1f %%), second %ld, later %ld\n", o->cut_nodes, o->cut_first,
            100.0 * o->cut_first / fmax(1, o->cut_nodes), o->cut_second, o->cut_later);
    if (o->have) {
        print_line(out, "  node after:", o->path, o->path_length);
        fprintf(out, "  depth %d pass, %s to move, %d legal moves\n  as generated:", o->depth, o->side ? "Black" : "White", o->moves);
        for (int i = 0; i < o->moves && i < BOT_FAN; i++) fprintf(out, " %s", o->generated[i].san);
        fprintf(out, "\n  as searched:");
        for (int i = 0; i < BOT_FAN && o->searched[i].move.san[0]; i++)
            fprintf(out, " %s[%d]", o->searched[i].klass == 1 ? move_words(&o->searched[i].move) : o->searched[i].move.san, o->searched[i].klass);
        fprintf(out, "\n  (bins: 0 the last pass's best move, 1 captures and promotions, 2 quiet moves)\n");
    }

    const BotCutTable *t = &c->table;
    if (t->have) {
        fprintf(out, "[table] depth %d pass; shared start %d moves\n", t->depth, t->common);
        print_line(out, "  first route (searched):", t->first, t->first_length);
        fprintf(out, "    %d moves: %d searched, %d never searched; best %s\n", t->first_moves, t->first_searched, t->first_skipped, t->best.san);
        print_line(out, "  second route (table hit):", t->second, t->second_length);
        fprintf(out, "    key %016" PRIx64 ", slot %" PRIu64 " of %" PRIu64 "; remaining depth %d; score %s\n", t->key, t->slot, c->counts.table_count,
                t->remaining, score(t->value, t->bound));
    } else fprintf(out, "[table] none\n");

    const BotCutDeepening *d = &c->deepening;
    if (d->have) {
        fprintf(out, "[deepening] %d passes; the old line's move first at %d of %d recorded positions\n", d->depths, d->first, d->checked);
        for (int i = 1; i <= d->depths; i++) {
            fprintf(out, "  depth %2d %-8s %10" PRIu64 " positions %8.3f s  kept %d:", i, score(d->pass[i].score, BOT_EXACT), d->pass[i].nodes,
                    d->pass[i].seconds, d->pass[i].kept);
            for (int k = 0; k < d->pass[i].length && k < 10; k++) fprintf(out, " %s", d->pass[i].san[k]);
            fprintf(out, "\n");
        }
    } else fprintf(out, "[deepening] none\n");

    const BotCutQuiescence *q = &c->quiescence;
    fprintf(out, "[quiescence] recorded leaves %ld, changed by quiescence %ld (%.0f %%); last pass's sample: %" PRIu64 " quiescence, %" PRIu64
                 " main positions, %" PRIu64 " leaves into quiescence, deepest ply %d\n",
            q->leaves, q->changed, 100.0 * q->changed / fmax(1, q->leaves), q->q_nodes, q->main_nodes, q->q_leaves, q->q_deepest);
    if (q->have) {
        print_line(out, "  leaf:", q->path, q->path_length);
        fprintf(out, "  depth %d, %s to move; static %s, value %s (off by %.2f); chain %s\n", q->depth, q->side ? "Black" : "White",
                score(q->static_eval, BOT_EXACT), score(q->value, BOT_EXACT), abs(q->value - q->static_eval) / 100.0,
                q->chain_recorded ? "recorded" : "not in this recording");
        for (int k = 0; k < q->captures && k < 6; k++)
            fprintf(out, "    + %-26s static %s, value %s%s\n", move_words(&q->capture[k].move), score(q->capture[k].static_eval, BOT_EXACT),
                    score(q->capture[k].value, BOT_EXACT), q->capture[k].check ? " (check)" : "");
        if (q->skipped.have)
            fprintf(out, "    SEE turned down %s after %d captures: the exchange nets %+d\n", move_words(&q->skipped.move), q->skipped.after,
                    q->skipped.see);
    } else fprintf(out, "  none\n");
}

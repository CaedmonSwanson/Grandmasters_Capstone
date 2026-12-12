/*
 * worker_tree.c - the search worker's tree.bin: the top of the running search (worker_tree.h).
 *
 * The recorder (tree_view/trace.c) keeps, for every depth of the search, the root, all of
 * the root's moves in the engine's search order and all the replies of each move it has
 * entered (it never thins the first two plies), each with its status (waiting, being
 * searched, searched, cut off), its score and whether that score is a bound. This file
 * turns that into one row a root move: its score, the replies searched and the replies cut
 * off, its best reply, and the positions the engine entered below it. Those counts are the
 * recorder's own (tree_trace_live_report's table "root san records engine_nodes", which
 * counts every position entered below each root move, the main search's and quiescence's).
 *
 * A root move that the depth in progress has not reached yet keeps its row from the newest
 * completed depth, marked LAB_TREE_OLDER, so the picture never empties at a new depth. The
 * worker calls worker_tree_publish at the start and the end of each depth and, from its
 * profiling hook, every few tenths of a second in between: always on the search's own
 * thread, between two of the engine's calls, reading only.
 */
#define _POSIX_C_SOURCE 200809L
#include "worker_tree.h"
#include "live_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    char session[4096];
    LabLiveTree tree;        /* the rows being written */
    LabLiveTree completed;   /* the newest completed depth's rows (count 0: none yet) */
    uint32_t revision;
} W;

void worker_tree_begin(const char *session)
{
    memset(&W, 0, sizeof W);
    snprintf(W.session, sizeof W.session, "%s", session ? session : "");
}

/* The recorder's count of positions entered below each root move in this depth, in the
 * engine's order of the root's moves; returns how many it gave (0: none). */
static int positions_below(uint64_t *out, int max)
{
    char *text = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&text, &size);
    if (!f) return 0;
    tree_trace_live_report(f, NULL, 0);
    fclose(f);
    static const char header[] = "\nroot\tsan\trecords\tengine_nodes\n";
    const char *p = text ? strstr(text, header) : NULL;
    int n = 0;
    for (p = p ? p + sizeof header - 1 : NULL; p && *p && n < max;) {
        unsigned index;
        char san[16];
        unsigned long long records, nodes;
        if (sscanf(p, "%u\t%15s\t%llu\t%llu", &index, san, &records, &nodes) != 4 || index != (unsigned)n) break;
        out[n++] = nodes;
        p = strchr(p, '\n');
        if (p) p++;
    }
    free(text);
    return n;
}

/* One root move's row from the recording: node `id`, the root's child number `index`. */
static void row(LabTreeMove *r, const TreeTrace *t, uint32_t id, bool best)
{
    const TreeNode *n = &t->nodes[id];
    unsigned status = atomic_load(&n->status), flags = atomic_load(&n->flags);
    memset(r, 0, sizeof *r);
    snprintf(r->san, sizeof r->san, "%.7s", n->san);
    r->state = status == TREE_ACTIVE ? LAB_TREE_SEARCHING : status == TREE_DONE ? LAB_TREE_DONE : LAB_TREE_WAITING;
    int score = atomic_load(&n->score);
    r->score = r->state == LAB_TREE_DONE && score > -LAB_TREE_NO_SCORE && score < LAB_TREE_NO_SCORE ? score : LAB_TREE_NO_SCORE;
    r->bound = flags & TREE_UPPER ? LAB_TREE_AT_MOST : flags & TREE_LOWER ? LAB_TREE_AT_LEAST : LAB_TREE_EXACT;
    r->flags = (best && r->state == LAB_TREE_DONE ? LAB_TREE_BEST : 0) | (flags & TREE_TT ? LAB_TREE_TABLE : 0);
    r->best_reply = -1;
    /* Its replies, in search order: searched ones first, the one being searched, then the
     * ones still waiting, or, after a cut-off, the ones never searched. */
    unsigned first = atomic_load(&n->first_child), count = atomic_load(&n->child_count);
    unsigned best_child = atomic_load(&n->best_child);
    for (unsigned i = 0; i < count && first + i <= atomic_load(&t->count); i++) {
        unsigned s = atomic_load(&t->nodes[first + i].status);
        if (s == TREE_DONE || s == TREE_ACTIVE) {
            if (first + i == best_child && s == TREE_DONE) r->best_reply = (int16_t)r->searched;
            r->searched++;
        } else if (s == TREE_PRUNED) r->cut++;
        r->replies++;
    }
}

/* tree.bin, replaced whole: a temporary file, then a rename (no fsync, as progress.txt). */
static void write_tree(const LabLiveTree *tree)
{
    char path[4200], temp[4200];
    if (snprintf(path, sizeof path, "%s/tree.bin", W.session) >= (int)sizeof path ||
        snprintf(temp, sizeof temp, "%s.tmp", path) >= (int)sizeof temp) return;
    FILE *f = fopen(temp, "wb");
    if (!f) return;
    bool ok = fwrite(tree, 1, sizeof *tree, f) == sizeof *tree;
    if (fclose(f)) ok = false;
    if (!ok || rename(temp, path)) remove(temp);
}

/* The row the newest completed depth has for the move `san` (NULL: none). */
static const LabTreeMove *completed_row(const char *san)
{
    for (uint32_t i = 0; i < W.completed.count; i++)
        if (!strcmp(W.completed.move[i].san, san)) return &W.completed.move[i];
    return NULL;
}

void worker_tree_publish(const TreeTrace *trace, int depth, bool complete, double seconds)
{
    if (!trace || !W.session[0] || depth < 1 || depth >= TREE_ITERATIONS) return;
    uint32_t root = atomic_load(&trace->roots[depth]);
    if (!root || root > atomic_load(&trace->count)) return;
    const TreeNode *r = &trace->nodes[root];
    unsigned first = atomic_load(&r->first_child), count = atomic_load(&r->child_count), best = atomic_load(&r->best_child);
    static uint64_t below[LAB_TREE_MOVES];
    int known = positions_below(below, LAB_TREE_MOVES);

    LabLiveTree *t = &W.tree;
    memset(t, 0, sizeof *t);
    t->magic = LAB_TREE_MAGIC;
    t->version = LAB_TREE_VERSION;
    t->bytes = sizeof *t;
    t->revision = ++W.revision;
    t->depth = (uint32_t)depth;
    t->completed = complete ? (uint32_t)depth : W.completed.count ? W.completed.depth : 0;
    t->searching = -1;
    t->seconds = seconds;
    for (unsigned i = 0; i < count && first + i <= atomic_load(&trace->count); i++) {
        if (t->count == LAB_TREE_MOVES) { t->more++; continue; }
        LabTreeMove *m = &t->move[t->count];
        row(m, trace, first + i, first + i == best);
        m->depth = (uint8_t)depth;
        if ((int)i < known) { m->positions = below[i]; t->positions += below[i]; }
        if (m->state == LAB_TREE_SEARCHING) t->searching = (int32_t)t->count;
        if (m->state == LAB_TREE_WAITING && !complete) {     /* not reached yet: the depth before's result */
            const LabTreeMove *old = completed_row(m->san);
            if (old) { *m = *old; m->flags = (uint8_t)((old->flags & ~LAB_TREE_BEST) | LAB_TREE_OLDER); }
        }
        t->count++;
    }
    if (complete) W.completed = *t;      /* (its completed_positions is not used) */
    t->completed_positions = W.completed.count ? W.completed.positions : 0;
    write_tree(t);
}

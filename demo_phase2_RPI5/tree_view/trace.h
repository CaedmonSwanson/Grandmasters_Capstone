#ifndef TREE_TRACE_H
#define TREE_TRACE_H

#include "../search.h"
#include <stdatomic.h>
#include <stddef.h>

#define TREE_MAGIC 0x54524534u
#define TREE_NO_SCORE 40000
#define TREE_ITERATIONS 65

enum { TREE_WAITING, TREE_ACTIVE, TREE_DONE, TREE_PRUNED, TREE_ABORTED };
/* TREE_Q: the node's value came from the quiescence search (a main-search leaf
 * that called it, or a node inside it). TREE_QS: the node itself was created by
 * the quiescence search: a capture/promotion (or a check evasion) it considered
 * below a main-search leaf, so its ply is deeper than the iteration's depth.
 * TREE_FULL: the engine expanded this node but its children were not recorded
 * (the live sample left them out, or the buffer was full). */
enum { TREE_Q = 1, TREE_TT = 2, TREE_LOWER = 4, TREE_UPPER = 8, TREE_PV = 16, TREE_FULL = 32, TREE_QS = 64 };

// IDs are offsets in this array, zero means no node
// Metadata is immutable after publication, changing values are atomic
typedef struct {
    uint32_t parent;
    chess_move_t move;
    uint8_t side;
    char san[12];
    uint16_t ply, iteration;
    atomic_uint first_child, child_count, best_child;
    atomic_uint status, flags, entered, finished;
    atomic_int score;
} TreeNode;

// Immutable once the corresponding completed depth has been published.
// Counter snapshots observe SearchContext; no search algorithm is modified.
typedef struct {
    uint64_t nodes_visited,nodes_pruned,leaves_visited,estimated_leaves_pruned;
    uint64_t tt_nodes,tt_hits,tt_hints,tt_updates,tt_evictions;
    uint64_t table_count,table_bytes;
    double seconds,iteration_seconds,last_iteration_seconds,budget_seconds,overrun_seconds;
    int time_ms,current_depth,completed_depth,budget_active,available;
} TreeSearchStats;

typedef struct {
    uint32_t magic, capacity;
    chess_state_t position;
    atomic_uint count, current, latest, completed, step, overflow, running;
    atomic_uint roots[TREE_ITERATIONS];
    TreeSearchStats iteration_stats[TREE_ITERATIONS];
    TreeNode nodes[];
} TreeTrace;

typedef struct {
    TreeTrace *trace;
    size_t bytes;
    char path[256];
} TreeMapping;

bool tree_mapping_create(TreeMapping *mapping, uint32_t capacity);
void tree_mapping_close(TreeMapping *mapping);
void tree_trace_begin(SearchContext *ctx, const chess_state_t *state, int depth);
void tree_trace_end(SearchContext *ctx, chess_move_t move, bool found);
void tree_trace_iteration(SearchContext *ctx, chess_state_t *state, const chess_move_list_t *moves, int depth);
void tree_trace_complete(SearchContext *ctx, int score, const ChessLine *line);
void tree_trace_children(chess_state_t *state, const chess_move_list_t *moves);
/* enter returns a token for leave (the ply it tracks, or 0); the node itself is
 * looked up again at leave, because the live sample may renumber nodes. */
uint32_t tree_trace_enter(chess_state_t *state, int depth, int ply);
void tree_trace_leave(SearchContext *ctx, uint32_t token, int score, int alpha, int beta);
/* The quiescence functions (hooked by instrument.py): the call made by a leaf at
 * its own ply is that leaf; each deeper call is a child of the node above it.
 * qchildren records the moves quiescence will try (after its filter/ordering). */
uint32_t tree_trace_qenter(chess_state_t *state, int ply);
void tree_trace_qleave(SearchContext *ctx, uint32_t token, int score, int alpha, int beta);
void tree_trace_qchildren(chess_state_t *state, const chess_move_list_t *moves);
void tree_trace_flag(unsigned flag);
chess_move_undo_t tree_trace_move(chess_state_t *state, chess_move_t move);
bool tree_position(const TreeTrace *trace, uint32_t id, chess_state_t *state);
bool tree_same_move(chess_move_t a, chess_move_t b);

/* Optional presentation recorder. Called synchronously by the search process;
 * completed callbacks see immutable nodes/PV/stats before the next iteration.
 * Live mode reuses the bounded node buffer per iteration and keeps an even
 * sample of the whole search in it (trace.c, "Live recording"). Ordinary tree
 * inspection/export is unchanged. */
typedef void (*TreeTraceObserver)(const TreeTrace *trace,int depth,bool complete,
                                  const ChessLine *line,void *user);
void tree_trace_live_observer(TreeTraceObserver observer,void *user);
/* Live mode, inside a completed-iteration callback: how this iteration was
 * sampled, as a table for a side file (per ply: engine expansions and nodes,
 * recorded expansions, rates and records, main search and quiescence; per root
 * move: records and engine nodes), and a one-line summary for the log.
 * LAB_TREE_QUIESCENCE=0 leaves quiescence out of the recording. */
#include <stdio.h>
void tree_trace_live_report(FILE *table, char *summary, size_t summary_size);

#endif

#ifndef SEARCH_H
#define SEARCH_H

#include "chess.h"
#include <math.h>
#include <stdlib.h>

#define PV_MAX_PLY 64

typedef struct SearchContext SearchContext;

// Evaluation functions are used to return the score of a particular position, in centipawns
// 1 pawn = 100 centipawns
typedef int (*EvalFunc)(const chess_state_t *state);

// Order functions are used to reorder move lists so that best canidates are explored first
// Best moves explored first will mean much faster alpha-beta pruning
typedef void (*OrderFunc)(const chess_state_t *state, chess_move_list_t *moves);

// Quiesce algorithm type
typedef int (*QuiesceFunc)(SearchContext *ctx, chess_state_t *chess_state, chess_move_list_t *legal_moves, 
    int alpha, int beta, int ply, bool maximizingPlayer);

// Transposition tables used to avoid calling EvalFunc for a position we're already encountered
typedef struct TransTableEntry TransTableEntry;

enum {TT_EMPTY, TT_EXACT, TT_LOWER, TT_UPPER};

// Transposition table entry, uses Zobrist Hashing
struct TransTableEntry {
    uint64_t key;
    int32_t score;
    int16_t depth;       // Remaining depth searched, not root ply
    uint8_t flag;        // The enum declared above
    chess_move_t best;   // Useful to explore the best move first
};

// Used to store the best line as it appears, for Principle Variation
typedef struct {
    chess_move_t moves[PV_MAX_PLY];
    int length;
} ChessLine;

// Shared context for the whole search, reused by every recursive call
struct SearchContext {
    EvalFunc evaluate;
    OrderFunc order; // NULL means keep generated order.
    QuiesceFunc quiesce; // NULL means keep generated order.
    TransTableEntry *table;

    size_t table_count;
    uint64_t nodes_visited;
    uint64_t tt_nodes; // Count of nodes we added to TT
    uint64_t tt_hits; // Count of nodes we had a TT hit (skip eval)
    uint64_t tt_hints; // Count of nodes we had a TT hit (skip eval)
    uint64_t tt_updates; // How many updates to TT entries we made
    uint64_t tt_evictions; // How many clashes we had in TT
    uint64_t nodes_pruned;
    uint64_t leaves_visited;
    uint64_t estimated_leaves_pruned;

    int current_iteration_depth;
    int completed_iteration_depth; // Score/move belong to this completed depth.
    double iteration_started;      // Monotonic seconds; 0 before ID starts.
    double last_iteration_seconds;
    int best_score;
    double time_overrun;
    int time_ms;
    double deadline; // 0 means no time limit
    uint32_t timer_calls;
    bool stopped;
    chess_move_t PV_line[PV_MAX_PLY];
    uint8_t PV_length;
    uint64_t PV_key_after_one;
    uint64_t PV_key_after_two;  // Used for checking if PV can be used after opponent move
    bool use_killer_ordering;
    chess_move_t killers[PV_MAX_PLY][4];
    int32_t history[2][64][64];
};


// Function declarations:
// Bot interface:
typedef bool (*BotInterface)(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth);

bool bot_v1_make_move(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth);
int alpha_beta_minimax(SearchContext *ctx, chess_state_t *chess_state, int depth, int ply, int alpha, int beta, bool maximizingPlayer, bool quiesce);
void init_tt(SearchContext *ctx);
void free_tt(SearchContext *ctx);

#endif

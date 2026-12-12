#ifndef BOT_WORKER_H
#define BOT_WORKER_H

#include "search.h"
#include <sys/types.h>

// A snapshot for the UI. The actual SearchContext belongs to the worker.
typedef struct {
    uint64_t nodes_visited;
    uint64_t nodes_pruned;
    uint64_t leaves_visited;
    uint64_t estimated_leaves_pruned;
    uint64_t tt_nodes;
    uint64_t tt_hits;
    uint64_t tt_hints;
    uint64_t tt_updates;
    uint64_t tt_evictions;
    int best_score; // White-relative centipawns from the root search.
    bool has_score; // False until a root candidate has actually been scored.
    double seconds;
    int time_ms, current_depth, completed_depth;
    bool budget_active; // Reported by the bot, never inferred from its name.
    double budget_seconds, overrun_seconds;
    double iteration_seconds, last_iteration_seconds;
} BotStats;

typedef struct {
    pid_t pid;
    void *shared;
    char path[256];
    bool running;
    int depth;
    int time_ms;
    char bot_name[96];
    BotStats stats;
} BotWorker;

typedef enum {
    BOT_IDLE, BOT_RUNNING, BOT_DONE, BOT_FAILED
} BotStatus;

// Start a search in a child process, without opening another window. The child
// stays alive for this game's later moves, retaining each ID/PV variant's
// TT/PV separately for each color. Legacy bots receive a fresh context per move.
// Cancellation kills the child, so an interrupted search cannot leave a
// partial persistent TT entry.
bool bot_worker_start(BotWorker *worker, const char *executable,
                      const chess_state_t *state, int depth);
bool bot_worker_start_named(BotWorker *worker, const char *executable,
                            const chess_state_t *state, int depth,
                            const char *bot_name);
bool bot_worker_start_limited(BotWorker *worker, const char *executable,
                              const chess_state_t *state, int depth,
                              int time_ms, const char *bot_name);
BotStatus bot_worker_poll(BotWorker *worker, chess_move_t *move, bool *found);
void bot_worker_cancel(BotWorker *worker);

// main() checks for --bot-worker before initializing raylib.
int bot_worker_main(const char *path);

#endif

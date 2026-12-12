// POSIX process adapter: immediate cancellation, no engine changes.
#define _POSIX_C_SOURCE 200809L
#include "bot_worker.h"
#include "bot_registry.h"
#include <stdatomic.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

// Only these atomic fields are read while the child is searching.
// Each request's board/options are written before RUNNING; its result before DONE.
typedef struct {
    chess_state_t board;
    chess_move_t move;
    int depth;
    int time_ms;
    char bot_name[96];
    pid_t parent;
    bool found;
    atomic_int status;
    atomic_uint sequence;
    atomic_uint_fast64_t nodes, pruned, leaves, estimated, elapsed_ns;
    atomic_uint_fast64_t tt_nodes, tt_hits, tt_hints, tt_updates, tt_evictions;
    atomic_int best_score;
    atomic_bool has_score;
    atomic_int current_depth, completed_depth;
    atomic_bool budget_active;
    atomic_uint_fast64_t budget_ns, overrun_ns, iteration_ns, last_iteration_ns;
} Shared;

static SearchContext *active_context;
static Shared *active_shared;
static uint64_t started_ns;
static unsigned hook_calls;

static uint64_t now_ns(void){
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * UINT64_C(1000000000) + time.tv_nsec;
}

static void publish_stats(void){
    if(active_context == NULL) return;
    // An odd sequence means a snapshot is being written. An even sequence
    // lets the UI accept all counters as one coherent sample.
    atomic_fetch_add_explicit(&active_shared->sequence, 1, memory_order_seq_cst);
    atomic_store(&active_shared->nodes, active_context->nodes_visited);
    atomic_store(&active_shared->pruned, active_context->nodes_pruned);
    atomic_store(&active_shared->leaves, active_context->leaves_visited);
    atomic_store(&active_shared->estimated, active_context->estimated_leaves_pruned);
    atomic_store(&active_shared->tt_nodes, active_context->tt_nodes);
    atomic_store(&active_shared->tt_hits, active_context->tt_hits);
    atomic_store(&active_shared->tt_hints, active_context->tt_hints);
    atomic_store(&active_shared->tt_updates, active_context->tt_updates);
    atomic_store(&active_shared->tt_evictions, active_context->tt_evictions);
    int score = active_context->best_score;
    // Your +/-32500 root sentinels mean "not evaluated yet", not mate.
    atomic_store(&active_shared->best_score, score);
    atomic_store(&active_shared->has_score, active_context->nodes_visited > 0 &&
                 score >= -32000 && score <= 32000);
    uint64_t now = now_ns();
    double seconds = now / 1e9;
    bool timed = active_context->deadline > 0;
    double budget_elapsed = timed
        ? seconds - (active_context->deadline - active_context->time_ms/1000.0) : 0;
    double overrun = timed ? seconds - active_context->deadline : 0;
    double iteration = active_context->iteration_started > 0
        ? seconds - active_context->iteration_started : 0;
    atomic_store(&active_shared->elapsed_ns, now - started_ns);
    atomic_store(&active_shared->current_depth, active_context->current_iteration_depth);
    atomic_store(&active_shared->completed_depth, active_context->completed_iteration_depth);
    atomic_store(&active_shared->budget_active, timed);
    atomic_store(&active_shared->budget_ns, budget_elapsed > 0 ? (uint64_t)(budget_elapsed*1e9) : 0);
    atomic_store(&active_shared->overrun_ns, overrun > 0 ? (uint64_t)(overrun*1e9) : 0);
    atomic_store(&active_shared->iteration_ns, iteration > 0 ? (uint64_t)(iteration*1e9) : 0);
    atomic_store(&active_shared->last_iteration_ns, (uint64_t)(active_context->last_iteration_seconds*1e9));
    atomic_fetch_add_explicit(&active_shared->sequence, 1, memory_order_seq_cst);
}

// The Makefile instruments search.c and discovered bots, not chess.c. Hooks run
// on the search process itself: nobody reads its ordinary counters from
// another thread. Copy a sample about every 512 function calls, rather than
// add locks/atomics to your handwritten recursion. This has some overhead.
void __cyg_profile_func_enter(void *function, void *caller){
    (void)function;
    (void)caller;
    if(active_context == NULL) return;
    if((++hook_calls & 1023u) != 0) return;
    if(getppid() != active_shared->parent) _exit(0); // Don't leave an orphan.
    publish_stats();
}

void __cyg_profile_func_exit(void *function, void *caller){
    __cyg_profile_func_enter(function, caller);
}

static void read_stats(BotWorker *worker){
    Shared *shared = worker->shared;
    for(int attempt = 0; attempt < 3; attempt++){
        unsigned before = atomic_load(&shared->sequence);
        if(before & 1u) continue;
        BotStats next = {
            .nodes_visited = atomic_load(&shared->nodes),
            .nodes_pruned = atomic_load(&shared->pruned),
            .leaves_visited = atomic_load(&shared->leaves),
            .estimated_leaves_pruned = atomic_load(&shared->estimated),
            .tt_nodes = atomic_load(&shared->tt_nodes),
            .tt_hits = atomic_load(&shared->tt_hits),
            .tt_hints = atomic_load(&shared->tt_hints),
            .tt_updates = atomic_load(&shared->tt_updates),
            .tt_evictions = atomic_load(&shared->tt_evictions),
            .best_score = atomic_load(&shared->best_score),
            .has_score = atomic_load(&shared->has_score),
            .seconds = atomic_load(&shared->elapsed_ns) / 1e9,
            .time_ms = shared->time_ms,
            .current_depth = atomic_load(&shared->current_depth),
            .completed_depth = atomic_load(&shared->completed_depth),
            .budget_active = atomic_load(&shared->budget_active),
            .budget_seconds = atomic_load(&shared->budget_ns) / 1e9,
            .overrun_seconds = atomic_load(&shared->overrun_ns) / 1e9,
            .iteration_seconds = atomic_load(&shared->iteration_ns) / 1e9,
            .last_iteration_seconds = atomic_load(&shared->last_iteration_ns) / 1e9
        };
        if(before == atomic_load(&shared->sequence)){
            worker->stats = next;
            return;
        }
    }
    // Busy writer? Keep the previous snapshot for this frame.
}

static void release_worker(BotWorker *worker){
    if(worker->shared != NULL) munmap(worker->shared, sizeof(Shared));
    if(worker->path[0] != '\0') unlink(worker->path);
    worker->shared = NULL;
    worker->path[0] = '\0';
    worker->pid = 0;
    worker->running = false;
}

void bot_worker_cancel(BotWorker *worker){
    if(worker->pid > 0){
        // The private board/context are disposable. Killing the child is
        // intentional, unlike cancelling a thread inside make/undo.
        kill(worker->pid, SIGKILL);
        while(waitpid(worker->pid, NULL, 0) < 0 && errno == EINTR){}
    }
    release_worker(worker);
}

// The child stays alive between moves. A finished request leaves status at
// BOT_DONE until the parent writes the next board and releases BOT_RUNNING.
static bool worker_process_alive(BotWorker *worker){
    if(worker->pid <= 0) return false;
    int status;
    pid_t result;
    do result = waitpid(worker->pid, &status, WNOHANG);
    while(result < 0 && errno == EINTR);
    if(result == 0) return true;
    release_worker(worker);
    return false;
}

bool bot_worker_start(BotWorker *worker, const char *executable,
                      const chess_state_t *state, int depth){
    return bot_worker_start_named(worker, executable, state, depth,
                                  "bot_v1_make_move");
}

bool bot_worker_start_named(BotWorker *worker, const char *executable,
                            const chess_state_t *state, int depth,
                            const char *bot_name){
    return bot_worker_start_limited(worker, executable, state, depth, 0, bot_name);
}

bool bot_worker_start_limited(BotWorker *worker, const char *executable,
                              const chess_state_t *state, int depth,
                              int time_ms, const char *bot_name){
    // An interrupted search may have been killed between writes to a TT
    // entry. Discard that process and its context; completed moves reuse it.
    if(worker->running) bot_worker_cancel(worker);
    else worker_process_alive(worker);
    worker->stats = (BotStats){0};
    worker->depth = depth;
    worker->time_ms = time_ms;
    if(depth < 1 || time_ms < 0 || bot_find(bot_name) == NULL) return false;
    snprintf(worker->bot_name, sizeof(worker->bot_name), "%s", bot_name);

    if(worker->pid == 0){
        snprintf(worker->path, sizeof(worker->path), "/tmp/ece453-bot-XXXXXX");
        int fd = mkstemp(worker->path);
        if(fd < 0){
            worker->path[0] = '\0';
            return false;
        }
        if(ftruncate(fd, sizeof(Shared)) != 0){
            close(fd);
            release_worker(worker);
            return false;
        }
        Shared *shared = mmap(NULL, sizeof(*shared), PROT_READ | PROT_WRITE,
                              MAP_SHARED, fd, 0);
        close(fd);
        if(shared == MAP_FAILED){
            release_worker(worker);
            return false;
        }
        worker->shared = shared;
        memset(shared, 0, sizeof(*shared));
        shared->parent = getpid();
        atomic_init(&shared->status, BOT_IDLE);
        atomic_init(&shared->sequence, 0);
        // Cross-process snapshots require native, lock-free atomics.
        atomic_init(&shared->nodes, 0);
        atomic_init(&shared->pruned, 0);
        atomic_init(&shared->leaves, 0);
        atomic_init(&shared->estimated, 0);
        atomic_init(&shared->elapsed_ns, 0);
        atomic_init(&shared->tt_nodes, 0);
        atomic_init(&shared->tt_hits, 0);
        atomic_init(&shared->tt_hints, 0);
        atomic_init(&shared->tt_updates, 0);
        atomic_init(&shared->tt_evictions, 0);
        atomic_init(&shared->best_score, 0);
        atomic_init(&shared->has_score, false);
        atomic_init(&shared->current_depth, 0);
        atomic_init(&shared->completed_depth, 0);
        atomic_init(&shared->budget_active, false);
        atomic_init(&shared->budget_ns, 0);
        atomic_init(&shared->overrun_ns, 0);
        atomic_init(&shared->iteration_ns, 0);
        atomic_init(&shared->last_iteration_ns, 0);
        if(!atomic_is_lock_free(&shared->nodes)){
            release_worker(worker);
            return false;
        }

        char *args[] = {(char *)executable, "--bot-worker", worker->path, NULL};
        int error = posix_spawn(&worker->pid, executable, NULL, NULL, args, environ);
        if(error != 0){
            worker->pid = 0;
            release_worker(worker);
            return false;
        }
    }

    Shared *shared = worker->shared;
    // The child reads these ordinary fields only after the release store to
    // status; it does not touch them while idle or after publishing BOT_DONE.
    shared->board = *state;
    shared->depth = depth;
    shared->time_ms = time_ms;
    snprintf(shared->bot_name, sizeof(shared->bot_name), "%s", bot_name);
    shared->found = false;
    atomic_store(&shared->sequence, 0);
    atomic_store(&shared->nodes, 0);
    atomic_store(&shared->pruned, 0);
    atomic_store(&shared->leaves, 0);
    atomic_store(&shared->estimated, 0);
    atomic_store(&shared->elapsed_ns, 0);
    atomic_store(&shared->tt_nodes, 0);
    atomic_store(&shared->tt_hits, 0);
    atomic_store(&shared->tt_hints, 0);
    atomic_store(&shared->tt_updates, 0);
    atomic_store(&shared->tt_evictions, 0);
    atomic_store(&shared->best_score, 0);
    atomic_store(&shared->has_score, false);
    atomic_store(&shared->current_depth, 0);
    atomic_store(&shared->completed_depth, 0);
    atomic_store(&shared->budget_active, false);
    atomic_store(&shared->budget_ns, 0);
    atomic_store(&shared->overrun_ns, 0);
    atomic_store(&shared->iteration_ns, 0);
    atomic_store(&shared->last_iteration_ns, 0);
    atomic_store_explicit(&shared->status, BOT_RUNNING, memory_order_release);
    worker->running = true;
    return true;
}

BotStatus bot_worker_poll(BotWorker *worker, chess_move_t *move, bool *found){
    if(!worker->running) return BOT_IDLE;
    Shared *shared = worker->shared;
    read_stats(worker);
    int status = atomic_load(&shared->status);
    if(status == BOT_DONE){
        read_stats(worker); // DONE guarantees the final sample was published.
        *move = shared->move;
        *found = shared->found;
        worker->running = false; // Keep the process/context for the next move.
        return BOT_DONE;
    }
    int result;
    pid_t ended = waitpid(worker->pid, &result, WNOHANG);
    if(ended == worker->pid || (ended < 0 && errno != EINTR)){
        release_worker(worker);
        return BOT_FAILED;
    }
    return BOT_RUNNING;
}

int bot_worker_main(const char *path){
    int fd = open(path, O_RDWR);
    if(fd < 0) return 1;
    Shared *shared = mmap(NULL, sizeof(*shared), PROT_READ | PROT_WRITE,
                          MAP_SHARED, fd, 0);
    close(fd);
    if(shared == MAP_FAILED) return 1;

    // ID/PV variants need their own TT/PV: delta and regular quiescence can
    // return different scores. A game uses one worker for both local players,
    // so also separate colors when a bot plays another copy of itself.
    static const char *persistent_names[] = {
        "pc_tb_MVV_LVA_q_TT_ID_PV",
        "pc_tb_MVV_LVA_dq_TT_ID_PV",
        "pc_tb_MVV_LVA_TT_ID_PV_SEE",
        "pc_tb_killer_TT_ID_PV_SEE"
    };
    enum { PERSISTENT_COUNT = sizeof persistent_names / sizeof *persistent_names };
    SearchContext persistent_ctx[PERSISTENT_COUNT][2] = {0};
    const struct timespec idle_pause = {.tv_sec = 0, .tv_nsec = 1000000};
    for(;;){
        while(atomic_load_explicit(&shared->status, memory_order_acquire) != BOT_RUNNING){
            if(getppid() != shared->parent) goto done;
            nanosleep(&idle_pause, NULL);
        }
        chess_state_t state = shared->board;
        int context_index = -1;
        for(int i = 0; i < PERSISTENT_COUNT; i++){
            if(strcmp(shared->bot_name, persistent_names[i]) == 0){
                context_index = i;
                break;
            }
        }
        bool persistent = context_index >= 0;
        // Legacy bots still get a blank context and manage their own TT.
        SearchContext fresh_ctx = {0};
        SearchContext *ctx = persistent
            ? &persistent_ctx[context_index][state.turn] : &fresh_ctx;
        if(persistent && ctx->table == NULL) init_tt(ctx);
        ctx->time_ms = shared->time_ms;
        if(persistent) ctx->best_score = state.turn == WHITE ? -32500 : 32500;
        chess_move_list_t moves;
        generate_legal_moves(&state, &moves);
        // Seed a legal candidate defensively; search normally overwrites it.
        chess_move_t move = moves.count ? moves.moves[0] : (chess_move_t){0};
        active_context = ctx;
        active_shared = shared;
        started_ns = now_ns();
        hook_calls = 0;
        const BotEntry *bot = bot_find(shared->bot_name);
        bool found = bot != NULL && bot->choose(ctx, &state, &move, shared->depth);
        publish_stats();
        active_context = NULL;
        shared->move = move;
        shared->found = found;
        atomic_store_explicit(&shared->status, BOT_DONE, memory_order_release);
    }
done:
    for(int i = 0; i < PERSISTENT_COUNT; i++){
        free_tt(&persistent_ctx[i][WHITE]);
        free_tt(&persistent_ctx[i][BLACK]);
    }
    munmap(shared, sizeof(*shared));
    return 0;
}

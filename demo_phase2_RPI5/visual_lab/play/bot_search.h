/*
 * bot_search.h - the bot's search for the visitor's game, numbers only.
 *
 * The game asks for one search per bot move. This module runs it in the search
 * worker (build/live_game_worker --search: the handwritten engine in a process of
 * its own, on its own core on the Pi 5) and hands back what the worker publishes:
 * each completed depth's score, best line and counters, the running node count
 * between two depths (progress.txt), the top of its search tree as it grows
 * (tree.bin, live/live_tree.h: the root's moves, what each has been found worth,
 * the replies searched and cut off), and at the end the bot's move. Nothing is
 * loaded into the 3D tree: the talk's tree slides show a stored search, and the
 * tree's own loader (tree3d/live_view.c) is not used here (game.md 2.3).
 *
 * Everything slow happens on one helper thread: starting the worker, reading its
 * files 50 times a second, stopping it and deleting its folder. The three calls the
 * frame loop makes (start, stop, poll) only pass a request or copy the newest result
 * under one lock, so they take microseconds. No raylib.
 */
#ifndef PLAY_BOT_SEARCH_H
#define PLAY_BOT_SEARCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../live/live_data.h"

typedef enum {
    BOT_SEARCH_IDLE,      /* no search */
    BOT_SEARCH_RUNNING,   /* the worker is starting or searching */
    BOT_SEARCH_DONE,      /* move holds the bot's move */
    BOT_SEARCH_FAILED     /* error says why */
} BotSearchStatus;

typedef struct {
    unsigned id;                    /* the caller's number for this search (0: none) */
    BotSearchStatus status;
    char move[6];                   /* DONE: the bot's move, UCI ("g8f6", "e7e8q") */
    char error[160];                /* FAILED: a sentence for the screen */
    char bot[64];                   /* the bot's C function, as the worker reports it */
    int max_depth;                  /* the deepest this search may go */
    int working_depth;              /* the depth being searched now (0 before the first) */
    int depth;                      /* the newest completed depth (0: none yet) */
    int score_cp;                   /* at depth: White-relative centipawns; mate is +-(32000 - plies) */
    int pv_length;                  /* at depth: moves in the best line, 1 to LAB_LIVE_PV */
    char pv_san[LAB_LIVE_PV][20];   /* the best line, the bot's move first (SAN with + and #) */
    char pv_uci[LAB_LIVE_PV][6];
    LabSearchStats stats;           /* the engine's counters when depth completed (cumulative for this search) */
    uint64_t nodes;                 /* positions searched so far: the running count, never less than stats' */
    double seconds;                 /* search time behind nodes, by the worker's clock */
    bool watchdog;                  /* DONE: the worker overran; the move is the last completed depth's */
    PlayTree tree;                  /* the top of the search tree, as the player view carries it (depth 0: none yet) */
} BotSearchResult;

/* Once, before the first search: starts the helper thread (the first start calls it
 * when nobody did). False: no thread; every search then fails with a sentence. */
bool bot_search_init(void);
/* Search `id` of the position after `moves` (play_search_wanted's text: UCI moves, or
 * "fen <FEN> moves <UCI>") with the bot named `bot` (NULL or "": the worker's default),
 * to at most `depth`, for at most time_ms. A search still running is dropped first.
 * Returns at once; the result is RUNNING from this call on. */
void bot_search_start(unsigned id, const char *moves, const char *bot, int depth, int time_ms);
/* Drop the search: the result is IDLE at once; the worker is stopped and its folder
 * removed on the helper thread. Nothing happens when there is no search. */
void bot_search_stop(void);
/* The newest result (status IDLE and id 0 when there is no search). */
void bot_search_poll(BotSearchResult *out);
/* At exit: stops the worker and the thread, and waits for both (about 2 s at most). */
void bot_search_close(void);

/* For tests and logs: the worker now running (0: none) and its session folder
 * (false and "" when there is none). */
int bot_search_worker_pid(void);
bool bot_search_folder(char *out, size_t size);

#endif

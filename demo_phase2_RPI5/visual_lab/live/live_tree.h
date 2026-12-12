/*
 * live_tree.h - the top of the bot's search tree while it searches, as a small file.
 *
 * In the visitor's game (the talk) the search worker (worker.c, --search) also writes
 * tree.bin into its session folder: the root's moves in the engine's own search order,
 * each with what the search has found for it so far (its score, exact or a bound, the
 * replies it searched and the replies it cut off, its best reply, and how many positions
 * the engine entered below it in this depth), the depth in progress and the newest one
 * completed. The worker writes it from the recorder (tree_view/trace.c) at the start and
 * the end of every depth and every TREE_SECONDS in between (worker_tree.c); the game's
 * search client (play/bot_search.c) reads it on its helper thread and the second CRT
 * draws it while the bot thinks. A move the depth in progress has not reached yet keeps
 * the newest completed depth's result, marked LAB_TREE_OLDER: so the tree never empties
 * when a new depth starts, and the new depth is seen sweeping over the old one.
 *
 * Local process data in the machine's own layout, replaced whole by rename like
 * progress.txt (no fsync); never a network format (the link has its own, link_proto.c).
 * A header only: the worker writes the file, the search client reads it.
 */
#ifndef LAB_LIVE_TREE_H
#define LAB_LIVE_TREE_H
#include <stdbool.h>
#include <stdint.h>

#define LAB_TREE_MAGIC UINT32_C(0x45455254)   /* "TREE" */
#define LAB_TREE_VERSION 1u
#define LAB_TREE_MOVES 64                     /* root moves kept; a position past that lists the rest in `more` */
#define LAB_TREE_NO_SCORE 40000               /* the recorder's "no score yet" (trace.h TREE_NO_SCORE) */

enum { LAB_TREE_WAITING = 0,   /* not reached in this depth (nor in the one before) */
       LAB_TREE_SEARCHING,     /* being searched now */
       LAB_TREE_DONE };        /* searched: score is its value or a bound */
enum { LAB_TREE_EXACT = 0, LAB_TREE_AT_MOST, LAB_TREE_AT_LEAST };   /* White-relative, as the recorder's TREE_UPPER / TREE_LOWER */
enum { LAB_TREE_BEST = 1,      /* the best move of its depth so far (the root's best child) */
       LAB_TREE_TABLE = 2,     /* answered from the transposition table, nothing searched below it */
       LAB_TREE_OLDER = 4 };   /* this depth has not reached it yet: the result is the depth before's */

typedef struct {
    char san[8];                /* the move in SAN, without + or # (the recorder's) */
    int32_t score;              /* White-relative centipawns, mate +-(32000 - plies); LAB_TREE_NO_SCORE: none */
    uint8_t state, bound, flags, depth;   /* LAB_TREE_*; the depth this row's result comes from */
    uint16_t replies;           /* the opponent's replies the engine generated below it */
    uint16_t searched;          /* of them searched (the one being searched now included) */
    uint16_t cut;               /* of them never searched: cut off by alpha-beta */
    int16_t best_reply;         /* the best of the searched replies, its index among them in search order (-1: none) */
    uint64_t positions;         /* positions the engine entered below it in its depth (main search and quiescence) */
} LabTreeMove;

typedef struct {
    uint32_t magic, version, bytes, revision;   /* revision: +1 at every write */
    uint32_t depth;             /* the depth being searched, or the last one completed when the search is over */
    uint32_t completed;         /* the newest completed depth (0: none yet) */
    uint32_t count, more;       /* moves listed in move[]; root moves beyond them */
    int32_t searching;          /* the index of the move being searched now (-1: none) */
    uint32_t reserved;
    uint64_t positions;         /* positions entered below every root move in `depth` so far */
    uint64_t completed_positions;   /* the same for the newest completed depth (0: none) */
    double seconds;             /* search time when written, by the worker's clock */
    LabTreeMove move[LAB_TREE_MOVES];
} LabLiveTree;

/* tree.bin in a session folder: one LabLiveTree, the file's whole content. Its one writer
 * (worker_tree.c) replaces it whole, a temporary file and a rename; its one reader (the game's
 * search client, play/bot_search.c) checks magic, version, size, counts and every row first. */

#endif

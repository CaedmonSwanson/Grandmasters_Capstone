/*
 * bot_cuts.h - the cuts of the stored search that the bot pages draw: one real search
 * of the bot, walked once at start-up, and the examples each page needs taken out of it.
 *
 * The bot pages (alpha-beta, move ordering, the table, deepening, quiescence) each show
 * one real moment of the stored search: the root's moves with their values, a move
 * whose replies were cut off, a node where the table answered, a leaf where quiescence
 * changed the score. bot_cuts_build walks the Trace once (bot.md 2.4: the walk and the
 * rules of each cut) and keeps the chosen examples here, so the pages only read them.
 * A cut that is not found has have == false and its page shows kit_missing, never a
 * made-up tree.
 *
 * No raylib and no chess.h here, so a page can include it beside raylib; the chess side
 * is in bot_cuts.c and T3/inspect_position.c (lanes bot-cuts-a and bot-cuts-b).
 */
#ifndef TALK_BOT_CUTS_H
#define TALK_BOT_CUTS_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "../tree3d/trace_data.h"
#include "../live/live_data.h"

#define BOT_SAN 12
#define BOT_PATH 12
#define BOT_FAN 64
typedef enum { BOT_EXACT, BOT_AT_LEAST, BOT_AT_MOST } BotBound;             /* no flag, TREE_LOWER, TREE_UPPER */
typedef struct { char san[BOT_SAN]; int8_t from, to, piece, victim; } BotMove;   /* a1 = 0; 1..6 = P N B R Q K; 0 none */
typedef struct { BotMove move; int value; BotBound bound; bool best; } BotReply;  /* White-relative centipawns */
typedef struct { bool session, exact_root; int capacity;
                 char label[96], opponent[48], bot[64], machine[64], recorded[32]; } BotCutSource;
typedef struct { bool have; int depth, side, moves, score, line_length, leaf_eval;
                 char board[64], leaf[64];
                 struct { BotMove move; int value; BotBound bound; int replies, searched, skipped; } fan[BOT_FAN];
                 BotMove line[BOT_PATH]; } BotCutRoot;                       /* the last pass */
typedef struct { bool have; int depth, side;
                 struct { BotMove move; int value; BotBound bound; int replies, searched, skipped, shown;
                          BotReply reply[3]; char after[64]; } move[3]; } BotCutAlphaBeta;
typedef struct { bool have; int depth, side, moves, path_length; char board[64]; BotMove path[BOT_PATH];
                 BotMove generated[BOT_FAN];
                 struct { BotMove move; int klass, key; } searched[BOT_FAN]; /* 0 last pass's best, 1 capture or promotion, 2 quiet */
                 long cut_nodes, cut_first, cut_second, cut_later; } BotCutOrdering;
typedef struct { bool have; int depth, side, common, first_length, second_length, remaining;
                 char board[64]; BotMove first[BOT_PATH], second[BOT_PATH], best;
                 uint64_t key, slot; int value; BotBound bound;
                 int first_moves, first_searched, first_skipped; } BotCutTable;
typedef struct { bool have; int depths, checked, first;
                 struct { int score, length, kept, checked, first; uint64_t nodes; double seconds;
                          char san[10][20]; } pass[11]; } BotCutDeepening;
typedef struct { bool have, chain_recorded; int depth, side, path_length, static_eval, value, captures, q_deepest;
                 char board[64]; BotMove path[BOT_PATH];
                 struct { BotMove move; int static_eval, value; bool check; } capture[6];
                 struct { bool have; int after, see; BotMove move; } skipped;
                 long leaves, changed; uint64_t q_nodes, main_nodes, q_leaves; } BotCutQuiescence;
typedef struct { bool have; int depth; uint64_t nodes, generated, skipped, tt_hits, tt_hints, table_count, table_bytes;
                 double seconds, thirty; } BotCutCounts;
typedef struct { BotCutSource source; BotCutRoot root; BotCutAlphaBeta alphabeta; BotCutOrdering ordering;
                 BotCutTable table; BotCutDeepening deepening; BotCutQuiescence quiescence; BotCutCounts counts;
                 uint32_t digest; } BotCuts;

bool bot_cuts_build(const Trace *trace, const LabLiveState *session, const char *session_dir, const char *fixture_trace);
const BotCuts *bot_cuts(void);                       /* NULL before a build */
void bot_cuts_print(const BotCuts *c, FILE *out);    /* one block a cut; the test and the log */
bool bot_session_moves(const char *session_dir, char *out, size_t size);   /* session.txt's moves, for lab_inspect_root_moves */

#endif

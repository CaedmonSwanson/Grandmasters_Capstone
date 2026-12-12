/*
 * play_bots.h - the bots a visitor can play: all eight BotInterface functions of search.c.
 *
 * The C function name is the bot's only name (search.c, never edited here; the user,
 * 2026-12-06: no short names, the raw long names). It is what the search worker is
 * given (live_game_worker --bot NAME), what the game file stores, and what every
 * screen prints. PlayOptions.bot (presentation.h) indexes this table: 0 is the
 * strongest and the default, so a zero-filled PlayOptions means the default bot.
 * Both the program and the worker link this file; the worker refuses any name that
 * is not in it.
 *
 * Two kinds (the user, 2026-12-09: "ALL of my bots", and a search depth limit; then: "those with a
 * time limit I've coded (ID), set the max and default to 16 plies, since there really should be no
 * limit for these bots. For those without the time limit capabilities, grey out the time limit so
 * it's clear there is none, they just search to whatever depth you set, if it takes forever, that's
 * the user's mistake to fix"):
 *   - iterative deepening (the first three): they search depth 1, 2, ... and stop when the
 *     thinking time runs out; the depth limit is the deepest they may go, 16 unless set lower;
 *   - fixed depth (the other five): no time limit. They search exactly the depth they are given,
 *     however long it takes: the thinking time is greyed out and unused for them, nothing caps
 *     their depth and nothing cuts their search short (NEW GAME and UNDO still stop it). The
 *     worker runs them at depth 1, 2, ... up to the limit (each a whole search of its own, so the
 *     last one's move is the bot's own move at that depth), so the screens see the search go on.
 *     A fixed-depth bot starts at the deepest depth whose expected time per move on the Pi 5 fits
 *     PLAY_FIXED_DEFAULT_SECONDS (from the measured times below); the visitor may set any depth.
 *
 * The Elo shown beside each bot is a ballpark ESTIMATE (bot_elo.txt: from the user's own bot_fight
 * matches against Stockfish at set strengths and against each other, by tools/bot_elo.py), for the
 * depth the bot plays at: a fixed-depth bot at its depth; an iterative-deepening bot at the depth it
 * is expected to complete in its thinking time on the Pi 5 (never more than its limit), not at 16.
 * The table stops at depth 10 (the runs past it are too few to trust): a depth past it shows the depth-10 estimate as
 * a floor, "EST. 1575+".
 */
#ifndef PLAY_BOTS_H
#define PLAY_BOTS_H

#include <stdbool.h>

#define PLAY_BOT_COUNT 8
#define PLAY_BOT_DEFAULT 0
#define PLAY_DEPTH_MAX 16          /* the deepest limit any bot may be given (LAB_LIVE_DEPTH) */
#define PLAY_FIXED_DEFAULT_SECONDS 10   /* a fixed-depth bot's default depth: expected within this */

typedef struct {
    const char *function;   /* the BotInterface in search.c: the bot's name on every screen */
    const char *adds;       /* what the function sets up, in words (from its own lines in search.c) */
    bool fixed;             /* searches exactly its depth, whatever the clock: no time limit */
    float ladder[4];        /* measured: seconds for the 18 positions of tools/engine_bench_data/ladder18.txt
                             * at depths 3, 4, 5 and 6 on the Mac (engine_bench --only ladder, 2026-12-06 and -09);
                             * an iterative-deepening bot's includes its shallower iterations */
} PlayBot;

/* The bot at this index (out of range: the default). */
const PlayBot *play_bot(int index);
/* The index of a C function name, or -1 when it is not offered. */
int play_bot_index(const char *function);
/* The expected seconds of one search at this depth on the Pi 5 (the Mac's mean per position, times
 * PLAY_PI5_SLOWER; past depth 6 each depth costs what depth 6 cost over depth 5). An iterative-deepening
 * bot's includes its shallower depths; a fixed-depth bot's is that depth's search alone. */
#define PLAY_PI5_SLOWER 4.0
double play_bot_seconds(int index, int depth);
/* The depth limit a set-up starts with (and takes when the bot changes): PLAY_DEPTH_MAX for an
 * iterative-deepening bot; for a fixed-depth bot the deepest whose expected Pi 5 time per move (its
 * shallower depths too: the worker searches them all) fits PLAY_FIXED_DEFAULT_SECONDS, at least 1. */
int play_bot_depth_default(int index);
/* The depth an iterative-deepening bot is expected to complete within its thinking time on the Pi 5
 * (1 to PLAY_DEPTH_MAX). A fixed-depth bot: PLAY_DEPTH_MAX (the clock does not stop it). */
int play_bot_reach(int index, int think_seconds);
/* The depth the estimate is for: a fixed-depth bot's limit; an iterative-deepening bot's limit or its
 * reach in the thinking time, whichever is shallower. */
int play_bot_rated_depth(int index, int depth, int think_seconds);
/* The ballpark Elo ESTIMATE at that depth (bot_elo.txt; past its deepest depth, the deepest's). */
int play_bot_elo(int index, int depth, int think_seconds);
/* True when that depth is past the table's deepest: the estimate is a floor ("EST. 1575+"). */
bool play_bot_elo_floor(int index, int depth, int think_seconds);

#endif

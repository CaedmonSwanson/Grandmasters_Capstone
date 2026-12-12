/*
 * play_bots.c - the bots a visitor can play. See play_bots.h.
 *
 * Each row is read from its function in search.c. The first three use the piece tables,
 * a transposition table, iterative deepening with the principal variation first, and a
 * deadline (ctx->deadline from ctx->time_ms); they differ in the move order and the
 * quiescence search:
 *   pc_tb_killer_TT_ID_PV_SEE  use_killer_ordering = true: killer moves and the history
 *                              table order the quiet moves; quiesce = SEE_Quiesce
 *   pc_tb_MVV_LVA_TT_ID_PV_SEE order = MVV_LVA_ordering; quiesce = SEE_Quiesce
 *   pc_tb_MVV_LVA_q_TT_ID_PV   order = MVV_LVA_ordering; quiesce = Quiesce
 * The other five search one fixed depth (bot_make_move_base / bot_make_move_TT):
 *   pc_tb_MVV_LVA_q_TT         piece tables, MVV-LVA, quiescence, its own 1M-entry table
 *   pc_tb_MVV_LVA_q            piece tables, MVV-LVA, quiescence
 *   pc_tb_MVV_LVA              piece tables, MVV-LVA, no quiescence
 *   pc_tb_base                 piece tables, no ordering, no quiescence
 *   bot_v1                     material only, no ordering, no quiescence
 * The screens name each bot by its function, nothing else (the user's ruling of
 * 2026-12-06 replaced the short titles of OPEN.md 44).
 *
 * The ladder times: engine_bench --only ladder --ladder-depth N on the Mac (Apple M5 Pro),
 * 18 positions; depth 6 from visual_lab/talk/data/engine_ladder_mac.txt (2026-12-06), depths
 * 3-5 measured for this table (2026-12-09, optlog/talk_bots-dial.txt). The Pi 5 is taken as
 * PLAY_PI5_SLOWER times slower per core (BUILD_LOG: "about 4x slower per core"). They set a
 * fixed-depth bot's default depth and the depth an iterative-deepening bot's estimate is for
 * (lane bots-depth, optlog/talk_bots-depth.txt); they never limit what a visitor may set.
 */
#include "play_bots.h"
#include "bot_elo_data.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

static const PlayBot bots[PLAY_BOT_COUNT] = {
    { "pc_tb_killer_TT_ID_PV_SEE",  "killer and history ordering, SEE quiescence", false, { 0.029f, 0.160f, 0.405f, 3.479f } },
    { "pc_tb_MVV_LVA_TT_ID_PV_SEE", "MVV-LVA ordering, SEE quiescence",             false, { 0.033f, 0.179f, 0.548f, 5.211f } },
    { "pc_tb_MVV_LVA_q_TT_ID_PV",   "MVV-LVA ordering, plain quiescence",           false, { 0.038f, 0.246f, 0.678f, 8.168f } },
    { "pc_tb_MVV_LVA_q_TT",         "fixed depth: MVV-LVA, quiescence, a table",    true,  { 0.021f, 0.074f, 0.480f, 4.197f } },
    { "pc_tb_MVV_LVA_q",            "fixed depth: MVV-LVA ordering, quiescence",    true,  { 0.055f, 0.414f, 2.644f, 31.021f } },
    { "pc_tb_MVV_LVA",              "fixed depth: MVV-LVA ordering, no quiescence", true,  { 0.010f, 0.051f, 0.503f, 4.514f } },
    { "pc_tb_base",                 "fixed depth: piece tables, no ordering",       true,  { 0.041f, 0.402f, 4.694f, 90.958f } },
    { "bot_v1",                     "fixed depth: material only, no ordering",      true,  { 0.020f, 0.234f, 2.665f, 43.716f } },
};

const PlayBot *play_bot(int index)
{
    return &bots[index >= 0 && index < PLAY_BOT_COUNT ? index : PLAY_BOT_DEFAULT];
}

int play_bot_index(const char *function)
{
    if (!function) return -1;
    for (int i = 0; i < PLAY_BOT_COUNT; i++)
        if (!strcmp(bots[i].function, function)) return i;
    return -1;
}

double play_bot_seconds(int index, int depth)
{
    const PlayBot *b = play_bot(index);
    double per[4];
    for (int i = 0; i < 4; i++) per[i] = b->ladder[i] / 18.0;     /* the mean per position */
    double t;
    if (depth <= 3) t = per[0] * pow(per[1] / per[0], depth - 3);  /* below 3: the 3-to-4 step, backwards */
    else if (depth <= 6) t = per[depth - 3];
    else t = per[3] * pow(per[3] / per[2], depth - 6);
    return t * PLAY_PI5_SLOWER;
}

int play_bot_depth_default(int index)
{
    const PlayBot *b = play_bot(index);
    if (!b->fixed) return PLAY_DEPTH_MAX;
    int best = 1;
    double spent = 0;                    /* the worker searches every depth up to the limit */
    for (int d = 1; d <= PLAY_DEPTH_MAX; d++) {
        spent += play_bot_seconds(index, d);
        if (spent <= PLAY_FIXED_DEFAULT_SECONDS) best = d;
        else break;
    }
    return best;
}

int play_bot_reach(int index, int think_seconds)
{
    if (play_bot(index)->fixed) return PLAY_DEPTH_MAX;
    int reach = 1;                       /* the ladder's time at a depth is the whole iterative search to it */
    for (int d = 2; d <= PLAY_DEPTH_MAX && play_bot_seconds(index, d) <= think_seconds; d++) reach = d;
    return reach;
}

int play_bot_rated_depth(int index, int depth, int think_seconds)
{
    depth = depth < 1 ? 1 : depth > PLAY_DEPTH_MAX ? PLAY_DEPTH_MAX : depth;
    int reach = play_bot_reach(index, think_seconds);
    return depth < reach ? depth : reach;
}

int play_bot_elo(int index, int depth, int think_seconds)
{
    if (index < 0 || index >= PLAY_BOT_COUNT) index = PLAY_BOT_DEFAULT;
    int rated = play_bot_rated_depth(index, depth, think_seconds);
    return play_elo_table[index][(rated > PLAY_ELO_DEPTHS ? PLAY_ELO_DEPTHS : rated) - 1];
}

bool play_bot_elo_floor(int index, int depth, int think_seconds)
{
    if (index < 0 || index >= PLAY_BOT_COUNT) index = PLAY_BOT_DEFAULT;
    return play_bot_rated_depth(index, depth, think_seconds) > PLAY_ELO_DEPTHS;
}

/*
 * page_bot_deepening.c - the page of the slide bot_deepening, "Iterative deepening" (bot.md 2.10):
 * every pass of the stored search, depth 1 to the last, as a row: the best line it found, its score,
 * the positions searched so far and the time so far.
 *
 * Each row first shows the line of the row above as gold ghosts (the old best line, tried first:
 * search.c:1062-1065, :1590), then resolves into its own line: moves kept stay gold, a changed move
 * flashes white, the new last move pops in; then its bar (log scale), its count and its time run up.
 * The footer says how many of the old line's positions each pass really tried that move first at,
 * and the page's sentence that only a finished pass gives the move (search.c:1654-1658). Positions
 * are cumulative, as the engine counts them; times are the recording machine's. Everything is the
 * deepening cut of bot_cuts(). Held: nothing moves.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LENGTH 8.5
#define NEEDS "a stored search (make talk_session) or the recorded fixture"
#define ROWS_START 0.3
#define ROWS_SECONDS 6.3

static void draw_row(double t, const BotCutDeepening *dp, int d, float y, float pitch, double max_nodes)
{
    const TalkKit *k = kit();
    int depths = dp->depths;
    double slot = ROWS_SECONDS / depths, start = ROWS_START + slot * (d - 1);
    float ghost = kit_seg(t, start, slot / 3), resolve = kit_seg(t, start + slot / 3, slot / 3), run = kit_ease_out(kit_seg(t, start + slot / 3, slot * 2 / 3));
    char text[48];
    snprintf(text, sizeof text, "DEPTH %d", d);
    kit_text(k->mono, text, 48, y + pitch / 2 - 15, 30, kit_alpha(k->ink, 0.4f + 0.6f * kit_ease(fminf(1, ghost * 2))));
    if (!(ghost > 0)) return;
    float chip_y = y + (pitch - 48) / 2;
    /* the row above's line, as gold ghosts, then this pass's own */
    if (resolve < 1 && d > 1)
        for (int i = 0; i < dp->pass[d - 1].length && i < 10; i++)
            bot_chip((Rectangle){ 176 + 84 * i, chip_y, 80, 48 }, dp->pass[d - 1].san[i], kit_alpha(k->gold, 0.55f * (1 - resolve)),
                     kit_ease(ghost) * (1 - resolve));
    for (int i = 0; i < dp->pass[d].length && i < 10; i++) {
        bool kept = i < dp->pass[d].kept, last = i == dp->pass[d].length - 1;
        float pop = last && !kept ? kit_seg(resolve, 0.5, 0.5) : resolve;
        Color accent = kept ? k->gold : k->ink;
        if (!kept && resolve > 0 && resolve < 1) accent = kit_mix(WHITE, k->ink, resolve);   /* a change flashes white */
        bot_chip((Rectangle){ 176 + 84 * i, chip_y, 80, 48 }, dp->pass[d].san[i], accent, d == 1 ? kit_ease(ghost) : pop);
    }
    if (!(run > 0)) return;
    kit_text(k->mono, bot_score(dp->pass[d].score, BOT_EXACT), 1024, y + pitch / 2 - 14, 28, kit_alpha(bot_score_colour(dp->pass[d].score), run));
    double nodes = (double)dp->pass[d].nodes;
    float w = nodes > 1 && max_nodes > 1 ? 170 * (float)(log10(nodes) / log10(max_nodes)) : 0;
    DrawRectangleRec((Rectangle){ 1150, y + pitch / 2 - 13, w * run, 26 }, d == depths ? k->gold : kit_alpha(k->mint, 0.85f));
    kit_text_right(k->mono, kit_count(floor(nodes * run)), 1440, y + pitch / 2 - 12, 24, k->ink);
    snprintf(text, sizeof text, "%.3f s", dp->pass[d].seconds * run);
    kit_text_right(k->mono, text, 1552, y + pitch / 2 - 12, 24, k->muted);
}

static void deepening_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t;
    bot_frame(ctx, "SEARCH / ITERATIVE DEEPENING, BEST LINE FIRST", "search.c:1582", "bot_deepening.line",
              "Out of time: the last finished pass gives the move.", NULL);
    if (!c || !c->deepening.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutDeepening *dp = &c->deepening;
    static const char *const header[5] = { "PASS", "BEST LINE FOUND", "SCORE", "POSITIONS SO FAR", "TIME" };
    static const float header_x[5] = { 48, 176, 1024, 1150, 1552 };
    for (int i = 0; i < 5; i++) {
        if (i == 4) kit_text_right(k->mono, header[i], header_x[i], 64, KIT_NOTE, k->muted);
        else kit_text(k->mono, header[i], header_x[i], 64, KIT_NOTE, k->muted);
    }
    float pitch = fminf(72, 660.0f / dp->depths);
    double max_nodes = 1;
    for (int d = 1; d <= dp->depths; d++) max_nodes = fmax(max_nodes, (double)dp->pass[d].nodes);
    for (int d = 1; d <= dp->depths; d++) {
        float y = 100 + pitch * (d - 1);
        if (d > 1) DrawRectangleRec((Rectangle){ 48, y - 1, 1504, 1 }, kit_alpha(k->rule, 0.6f));
        draw_row(t, dp, d, y, pitch, max_nodes);
    }
    char text[160];
    snprintf(text, sizeof text, "EACH PASS TRIES THE LAST PASS'S BEST LINE FIRST: %d OF %d RECORDED POSITIONS", dp->first, dp->checked);
    kit_typed(k->mono, text, 48, 776, 24, k->gold, kit_seg(t, 6.6, 0.8));
    float last = kit_ease(kit_seg(t, 7.6, 0.6));
    if (last > 0) {
        snprintf(text, sizeof text, "PLAYS %s", dp->pass[dp->depths].san[0]);
        kit_text_right(k->mono, text, 1552, 786, 44, kit_alpha(k->gold, last));
    }
}

const TalkPage page_bot_deepening = { .id = "bot_deepening", .length = LENGTH, .load = bot_draw_load, .draw = deepening_draw,
                                      .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

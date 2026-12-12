/*
 * page_bot_ladder.c - the page of the slide bot_ladder, "What each bought" (bot.md 2.12): six of the
 * handwritten bots, each one technique more than the row above, searched on the same 18 positions to
 * the same depth, as rows of seconds and positions.
 *
 * Every number comes from the engine ladder's results file (engine_results(ENGINE_LADDER): this
 * machine's own file, else the Mac's in visual_lab/talk/data, with the gold NOT THIS COMPUTER tag of
 * engine_draw_origin). A bot is named by its raw C function in search.c (the user's ruling: no short
 * names), with the technique it adds under it. A row's bar is its seconds against the slowest row; the
 * chip on the right is how many times fewer positions it searched than the row above. Quiescence makes
 * more work, not less, and says so. No file, a missing row or a row with a timeout shows kit_missing.
 * Timing: rows fill one after another from 0.2 s, the chips at 3.2 s, the total at 4.2 s; held after 5 s.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../engine_results.h"
#include "bot_draw.h"
#include "engine_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LENGTH 5.0
#define NEEDS "the engine ladder's results (make engine_ladder)"
#define ROWS 6
#define ROW_TOP 136
#define ROW_PITCH 118
#define BAR_X 560
#define BAR_W 700

/* The six rows, top to bottom (search.c:1727, 1737, 1747, 1791, 1816, 1843). Left out of the picture,
 * kept in the file: bot_v1 (material only, another tree) and pc_tb_MVV_LVA_q_TT (OPEN.md A10). */
static struct { const char *bot, *step; double nodes, seconds, timeouts; } rung[ROWS] = {
    { .bot = "pc_tb_base", .step = "Alpha-beta only" },
    { .bot = "pc_tb_MVV_LVA", .step = "+ MVV-LVA move ordering" },
    { .bot = "pc_tb_MVV_LVA_q", .step = "+ quiescence" },
    { .bot = "pc_tb_MVV_LVA_q_TT_ID_PV", .step = "+ table, deepening, best line" },
    { .bot = "pc_tb_MVV_LVA_TT_ID_PV_SEE", .step = "+ exchange test (SEE)" },
    { .bot = "pc_tb_killer_TT_ID_PV_SEE", .step = "+ killer moves, history" },
};

static struct {
    const EngineResults *results;
    double max_seconds;
    char heading[96], total[128], source[200], missing[96];
} L;

/* Reads the file once (no file access in draw). Always true: without data the page shows kit_missing. */
static bool ladder_load(void)
{
    bot_draw_load();
    memset(&L, 0, sizeof L);
    L.results = engine_results(ENGINE_LADDER);
    if (!L.results) { snprintf(L.missing, sizeof L.missing, "NO LADDER RESULTS FILE"); return true; }
    double depth = 0, positions = 0;
    engine_results_number(L.results, "ladder.depth", &depth);
    engine_results_number(L.results, "ladder.positions", &positions);
    for (int i = 0; i < ROWS; i++) {
        char key[96];
        bool ok = true;
        snprintf(key, sizeof key, "ladder.%s.nodes", rung[i].bot);
        ok &= engine_results_number(L.results, key, &rung[i].nodes);
        snprintf(key, sizeof key, "ladder.%s.seconds", rung[i].bot);
        ok &= engine_results_number(L.results, key, &rung[i].seconds);
        snprintf(key, sizeof key, "ladder.%s.timeouts", rung[i].bot);
        rung[i].timeouts = 0;
        engine_results_number(L.results, key, &rung[i].timeouts);
        if (!ok || !(rung[i].nodes > 0) || !(rung[i].seconds > 0)) {
            snprintf(L.missing, sizeof L.missing, "NO ROW FOR %s", rung[i].bot);
            return true;
        }
        if (rung[i].timeouts > 0) {
            snprintf(L.missing, sizeof L.missing, "%s TIMED OUT", rung[i].bot);
            return true;
        }
        if (rung[i].seconds > L.max_seconds) L.max_seconds = rung[i].seconds;
    }
    snprintf(L.heading, sizeof L.heading, "THE SAME %.0f POSITIONS, EACH SEARCHED TO DEPTH %.0f", positions, depth);
    snprintf(L.total, sizeof L.total, "FROM THE FIRST ROW TO THE LAST: %.0f x FASTER, %.0f x FEWER POSITIONS",
             rung[0].seconds / rung[ROWS - 1].seconds, rung[0].nodes / rung[ROWS - 1].nodes);
    const char *file = engine_results_text(L.results, "ladder.file");
    snprintf(L.source, sizeof L.source, "FROM %s (tools/engine_bench.c, make engine_ladder)%s%s", engine_results_path(L.results),
             *file ? "; THE POSITIONS: " : "", file);
    return true;
}

/* One row: the bot's C name and its step, the bar's track and fill, the seconds and the positions. */
static void draw_row(int i, float y, float k)
{
    const TalkKit *t = kit();
    kit_text_fit(t->mono, rung[i].bot, 48, y + 2, 30, KIT_NOTE, BAR_X - 72, t->ink);
    kit_text(t->body, rung[i].step, 48, y + 46, 28, t->muted);
    Rectangle track = { BAR_X, y + 8, BAR_W, 40 };
    DrawRectangleRec(track, t->panel);
    DrawRectangleLinesEx(track, 1, kit_alpha(t->rule, 0.8f));
    if (!(k > 0)) return;
    float e = kit_ease_out(k), w = (float)(BAR_W * rung[i].seconds / L.max_seconds);
    Color fill = i == 2 ? BOT_QUIET : i == ROWS - 1 ? t->gold : t->mint;
    DrawRectangleRec((Rectangle){ track.x, track.y, fmaxf(2, w * e), track.height }, fill);
    char text[48];
    snprintf(text, sizeof text, "%.1f s", rung[i].seconds * e);
    kit_text(t->mono, text, BAR_X + w * e + 12, y + 12, 30, kit_alpha(t->ink, kit_ease(fminf(1, k * 2))));
    snprintf(text, sizeof text, "%s POSITIONS", kit_count(floor(rung[i].nodes * e)));
    kit_text(t->mono, text, BAR_X, y + 60, 24, kit_alpha(t->muted, kit_ease(fminf(1, k * 2))));
}

/* The step chip: positions of the row above over this row's, when the step saved at least 15 %. */
static void draw_chip(int i, float y, float k)
{
    if (i == 0 || !(k > 0)) return;
    const TalkKit *t = kit();
    float a = kit_ease(k);
    if (i == 2) { kit_text_right(t->mono, "TRUER SCORES, MORE WORK", 1552, y + 12, 26, kit_alpha(BOT_QUIET, a)); return; }
    double fewer = rung[i - 1].nodes / rung[i].nodes;
    if (fewer < 1.15) return;
    char text[32];
    snprintf(text, sizeof text, fewer < 10 ? "%.1f x FEWER" : "%.0f x FEWER", fewer);
    kit_text_right(t->mono, text, 1552, y + 12, 26, kit_alpha(t->gold, a));
}

static void ladder_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    double t = ctx->t;
    bot_frame(ctx, "SEARCH / WHAT EACH TECHNIQUE BOUGHT", "search.c:1726", "bot_ladder.line",
              "Same positions, same depth: what each technique bought.", L.source);
    if (L.missing[0]) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, L.missing, NEEDS);
        return;
    }
    kit_text(k->mono, L.heading, 48, 64, KIT_NOTE, k->muted);
    engine_draw_origin(L.results, 1552, 64);
    for (int i = 0; i < ROWS; i++) {
        float y = ROW_TOP + ROW_PITCH * i;
        if (i > 0) DrawRectangleRec((Rectangle){ 48, y - 14, 1504, 1 }, kit_alpha(k->rule, 0.6f));
        draw_row(i, y, kit_seg(t, 0.2 + 0.5 * i, 0.5));
        draw_chip(i, y, kit_seg(t, 3.2, 1.0));
    }
    kit_typed(k->mono, L.total, 48, 846, 24, k->gold, kit_seg(t, 4.2, 0.8));
}

const TalkPage page_bot_ladder = { .id = "bot_ladder", .length = LENGTH, .load = ladder_load, .draw = ladder_draw,
                                   .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

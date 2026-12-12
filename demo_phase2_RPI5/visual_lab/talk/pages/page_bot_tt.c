/*
 * page_bot_tt.c - the page of the slide bot_tt, "Transposition table" (bot.md 2.9): two move orders of
 * the stored search that reach one position. The first route searched it and stored the result in the
 * table; the second found it there and reused the score without a search.
 *
 * The routes, the position, the table's key and slot are the table cut's (bot_cuts.h): the key is the
 * engine's own Zobrist key of the position, the slot is search.c:965's key & (table size - 1), and the
 * row holds the fields of struct TransTableEntry (search.h:30-36). Below, the whole search's two uses
 * of the table: a score reused, a best move used as a hint. The first route draws and its entry fills
 * row 3; the second route draws in the table's blue, finds the entry and takes the score back. Held:
 * row 3's frame breathes.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>

#define LENGTH 8.5
#define NEEDS "a stored search (make talk_session) or the recorded fixture"
#define ROOT_X 408
#define ROOT_Y 104
#define END_Y 520

static const float side_x[2] = { 228, 588 };

/* Node i of a route of n moves after the shared start: the root, then down its side, then the board. */
static Vector2 route_node(int route, int i, int n)
{
    if (i <= 0) return (Vector2){ ROOT_X, ROOT_Y };
    if (i >= n) return (Vector2){ ROOT_X, END_Y };
    return (Vector2){ side_x[route], ROOT_Y + (END_Y - ROOT_Y) * (float)i / n };
}

/* One route: its edges drawn in turn over [start, start + seconds], each move named beside its edge. */
static void draw_route(double t, int route, const BotMove *moves, int length, int common, double start, double seconds)
{
    const TalkKit *k = kit();
    int n = length - common;
    Color c = route ? BOT_TABLE : k->mint;
    for (int i = 0; i < n; i++) {
        float grow = kit_ease_out(kit_seg(t, start + seconds * i / n, seconds / n));
        if (!(grow > 0)) continue;
        Vector2 a = route_node(route, i, n), b = route_node(route, i + 1, n);
        DrawLineEx(a, (Vector2){ a.x + (b.x - a.x) * grow, a.y + (b.y - a.y) * grow }, 3, c);
        if (grow >= 1 && i + 1 < n) bot_dot(b, 7, c);
        /* the move's name beside its edge, on the outer side (away from the other route) */
        Vector2 mid = { (a.x + b.x) / 2, (a.y + b.y) / 2 }, d = { b.x - a.x, b.y - a.y };
        float len = sqrtf(d.x * d.x + d.y * d.y), nx = len > 0 ? -d.y / len : 0, ny = len > 0 ? d.x / len : 0;
        if ((route == 0 && nx > 0) || (route == 1 && nx < 0)) { nx = -nx; ny = -ny; }
        const char *san = moves[common + i].san;
        float w = kit_measure(k->mono, san, 28).x, cx = mid.x + nx * 30, cy = mid.y + ny * 30;
        kit_text(k->mono, san, route ? cx - 6 : cx - w + 6, cy - 14, 28, kit_alpha(c, grow));
    }
}

static void row_fields(float y, const BotCutTable *tb, float fill, Color ink)
{
    const TalkKit *k = kit();
    char text[48];
    float step[4] = { kit_ease(kit_seg(fill, 0.0, 0.25)), kit_ease(kit_seg(fill, 0.25, 0.25)), kit_ease(kit_seg(fill, 0.5, 0.25)),
                      kit_ease(kit_seg(fill, 0.75, 0.25)) };
    snprintf(text, sizeof text, "%016" PRIX64, tb->key);
    kit_text(k->mono, text, 936, y, 24, kit_alpha(ink, step[0]));
    snprintf(text, sizeof text, "%d", tb->remaining);
    kit_text(k->mono, text, 1130, y, 24, kit_alpha(ink, step[1]));
    kit_text(k->mono, bot_score(tb->value, tb->bound), 1216, y, 24, kit_alpha(bot_score_colour(tb->value), step[2]));
    kit_text(k->mono, tb->best.san[0] ? tb->best.san : "--", 1380, y, 24, kit_alpha(ink, step[3]));
}

static void draw_table(const TalkPageContext *ctx, const BotCuts *c)
{
    const TalkKit *k = kit();
    double t = ctx->t;
    const BotCutTable *tb = &c->table;
    char text[128];
    kit_text(k->mono, "TRANSPOSITION TABLE", 808, 64, 24, BOT_TABLE);
    snprintf(text, sizeof text, "%s SLOTS / %.0f MiB / ONE ENTRY A SLOT", kit_count((double)c->counts.table_count),
             c->counts.table_bytes / 1048576.0);
    kit_text(k->mono, text, 808, 96, KIT_NOTE, k->muted);
    static const char *const column[5] = { "SLOT", "KEY", "DEPTH", "SCORE", "BEST" };
    static const float column_x[5] = { 820, 936, 1130, 1216, 1380 };
    for (int i = 0; i < 5; i++) kit_text(k->mono, column[i], column_x[i], 128, KIT_NOTE, k->muted);
    float flash = 1 - fabsf(2 * kit_seg(t, 5.2, 0.5) - 1);           /* the second route finds it */
    float breathe = ctx->held && !ctx->preview ? 0.5f + 0.5f * sinf((float)(ctx->idle * 2 * PI / 3.0)) : 0;
    for (int r = 0; r < 7; r++) {
        Rectangle row = { 808, 160 + 58 * r, 744, 52 };
        bool entry = r == 3;
        DrawRectangleRec(row, entry ? kit_mix(k->panel, BOT_TABLE, 0.08f + 0.25f * flash + 0.06f * breathe) : k->panel);
        DrawRectangleLinesEx(row, entry ? 2 : 1, entry ? kit_alpha(BOT_TABLE, 0.55f + 0.45f * fmaxf(flash, breathe)) : k->rule);
        long long slot = (long long)tb->slot + r - 3;
        if (slot < 0 || (uint64_t)slot >= c->counts.table_count) continue;
        kit_text(k->mono, kit_count((double)slot), 820, row.y + 14, 24, entry ? k->ink : k->muted);
        if (!entry) { kit_text(k->mono, "--", 936, row.y + 14, 24, kit_alpha(k->muted, 0.7f)); continue; }
        float fill = kit_seg(t, 2.4, 0.6);
        if (fill > 0) row_fields(row.y + 14, tb, fill, k->ink);
        else kit_text(k->mono, "--", 936, row.y + 14, 24, kit_alpha(k->muted, 0.7f));
    }
    snprintf(text, sizeof text, "slot = key & (%s - 1)", kit_count((double)c->counts.table_count));
    kit_text(k->mono, text, 808, 590, 24, k->ink);
    kit_text(k->mono, "search.c:965", 808, 622, KIT_NOTE, k->muted);

    /* the whole search's two uses of the table */
    const BotCutCounts *n = &c->counts;
    double most = (double)(n->tt_hits > n->tt_hints ? n->tt_hits : n->tt_hints);
    float grow = kit_ease_out(kit_seg(t, 6.4, 1.2));
    kit_text(k->mono, "SCORE REUSED WITHOUT A SEARCH", 808, 668, KIT_NOTE, k->muted);
    kit_text(k->mono, "BEST MOVE USED AS A HINT", 808, 752, KIT_NOTE, k->muted);
    double value[2] = { (double)n->tt_hits, (double)n->tt_hints };
    Color colour[2] = { BOT_TABLE, k->gold };
    for (int i = 0; i < 2; i++) {
        float w = most > 0 ? (float)(520 * value[i] / most) * grow : 0;
        Rectangle bar = { 808, 700 + 84 * i, w, 28 };
        if (w > 0) DrawRectangleRec(bar, colour[i]);
        if (grow > 0) kit_text(k->mono, kit_count(floor(value[i] * grow)), 808 + w + 14, bar.y - 1, 30, colour[i]);
    }
    double ratio = n->tt_hits ? (double)n->tt_hints / (double)n->tt_hits : 0;
    if (ratio >= 1.5) {
        snprintf(text, sizeof text, "THE HINT IS USED %.1f TIMES AS OFTEN", ratio);
        kit_text(k->mono, text, 808, 836, KIT_NOTE, kit_alpha(k->ink, kit_ease(kit_seg(t, 7.6, 0.6))));
    }
}

static void tt_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t;
    bot_frame(ctx, "SEARCH / TRANSPOSITION TABLE", "search.c:963", "bot_tt.line",
              "Seen before: reuse the score, or try its best move first.", NULL);
    if (!c || !c->table.have || !c->counts.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutTable *tb = &c->table;
    char text[160];

    /* the routes */
    kit_text(k->mono, "FIRST ROUTE", 60, 180, KIT_NOTE, k->mint);
    kit_text_right(k->mono, "SECOND ROUTE", 756, 180, KIT_NOTE, BOT_TABLE);
    if (tb->common > 0) {
        int at = snprintf(text, sizeof text, "AFTER");
        for (int i = 0; i < tb->common && at < (int)sizeof text - 16; i++) at += snprintf(text + at, sizeof text - (size_t)at, " %s", tb->first[i].san);
        kit_text_centered(k->mono, text, ROOT_X, 64, KIT_NOTE, k->muted);
    }
    draw_route(t, 0, tb->first, tb->first_length, tb->common, 0, 1.8);
    draw_route(t, 1, tb->second, tb->second_length, tb->common, 3.0, 1.8);
    bot_dot((Vector2){ ROOT_X, ROOT_Y }, 14, k->ink);
    kit_text_centered(k->mono, "ROOT", ROOT_X, ROOT_Y - 46, KIT_NOTE, k->muted);

    /* the position both reach */
    Rectangle board = { 248, 520, 320, 320 };
    bot_board(board, NULL, 1);
    float pieces = kit_ease(kit_seg(t, 1.2, 0.6));
    if (pieces > 0) bot_board(board, tb->board, pieces);
    float stored = kit_ease(kit_seg(t, 2.0, 0.6)), found = 1 - fabsf(2 * kit_seg(t, 4.8, 0.8) - 1);
    if (stored > 0 && stored < 1) DrawRectangleLinesEx((Rectangle){ board.x - 6, board.y - 6, board.width + 12, board.height + 12 }, 3,
                                                        kit_alpha(k->mint, sinf(stored * PI)));
    if (found > 0) DrawRectangleLinesEx((Rectangle){ board.x - 6, board.y - 6, board.width + 12, board.height + 12 }, 3, kit_alpha(BOT_TABLE, found));
    kit_text_centered(k->mono, "THE SAME POSITION", ROOT_X, 848, KIT_NOTE, k->muted);

    /* the notes: what each route did there */
    snprintf(text, sizeof text, "SEARCHED:\n%d MOVES\n%d TRIED", tb->first_moves, tb->first_searched);
    kit_typed(k->mono, text, 60, 560, KIT_NOTE, k->mint, kit_seg(t, 1.8, 0.6));
    kit_typed(k->mono, "TABLE HIT:\nNO SEARCH", 588, 560, KIT_NOTE, BOT_TABLE, kit_seg(t, 5.8, 0.5));

    draw_table(ctx, c);
    /* the entry flies from the board to row 3, then the hit's line runs back to it, and the score returns */
    float fly = kit_ease(kit_seg(t, 2.0, 0.5));
    if (fly > 0 && fly < 1) {
        Vector2 a = { 568, 560 }, b = { 936, 160 + 58 * 3 + 26 };
        bot_dot((Vector2){ a.x + (b.x - a.x) * fly, a.y + (b.y - a.y) * fly }, 8, k->mint);
    }
    float shoot = kit_ease_out(kit_seg(t, 4.9, 0.4));
    if (shoot > 0 && t < 6.4) kit_arrow((Vector2){ 568, 600 }, (Vector2){ 808, 160 + 58 * 3 + 26 }, 3, kit_alpha(BOT_TABLE, 0.9f), shoot);
    float back = kit_ease(kit_seg(t, 5.6, 0.8));
    if (back > 0 && back < 1) {
        Vector2 a = { 1216, 160 + 58 * 3 + 26 }, b = { ROOT_X + 30, END_Y - 20 };
        kit_text(k->mono, bot_score(tb->value, tb->bound), a.x + (b.x - a.x) * back, a.y + (b.y - a.y) * back - 12, 24, bot_score_colour(tb->value));
    }
    if (back >= 1) {
        snprintf(text, sizeof text, "%s", bot_score(tb->value, tb->bound));
        kit_text(k->mono, text, 588, 620, KIT_NOTE, bot_score_colour(tb->value));
    }
}

const TalkPage page_bot_tt = { .id = "bot_tt", .length = LENGTH, .load = bot_draw_load, .draw = tt_draw, .publish = bot_page_publish,
                               .unload = bot_draw_unload, .needs = NEEDS };

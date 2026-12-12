/*
 * page_bot_ordering.c - the page of the slide bot_ordering, "Move ordering" (bot.md 2.8): one node of
 * the stored search, its legal moves as the generator makes them (piece by piece), then sorted into the
 * order the search tried them (search.c:948): the last pass's best move first, then captures by
 * victim and attacker (search.c:900's key), then the quiet moves.
 *
 * The node is the ordering cut's (bot_cuts.h): after the bot's best move, in the deepest pass whose old
 * best line led there. The chips appear in generation order, then fly to the three bins in the order
 * the record lists them. The card on the left is the last pass's whole record: the share of cut-offs
 * the first move tried made. Killers and history are not in the record, so the quiet bin is named as a
 * whole and no move is called a killer. Held: a glint crosses bin 1 every 6 s.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LENGTH 8.0
#define NEEDS "a stored search (make talk_session) or the recorded fixture"
#define GRID_SLOTS 39           /* 3 x 13 */
#define QUIET_SLOTS 15          /* 3 x 5 */

static Rectangle grid_slot(int i) { return (Rectangle){ 504 + 166 * (i % 3), 120 + 56 * (i / 3), 156, 48 }; }
static Rectangle capture_slot(int i) { return (Rectangle){ 1060, 290 + 56 * i, 156, 48 }; }
static Rectangle quiet_slot(int i) { return (Rectangle){ 1060 + 166 * (i % 3), 534 + 56 * (i / 3), 156, 48 }; }

static int searched_count(const BotCutOrdering *o)
{
    int n = 0;
    while (n < BOT_FAN && o->searched[n].move.san[0]) n++;
    return n;
}

/* Where searched move k lands, when it lands at all (captures past three and quiet moves past fifteen do not). */
static bool bin_slot(const BotCutOrdering *o, int k, Rectangle *out, double *start)
{
    int captures = 0, quiet = 0;
    for (int i = 0; i < k; i++) {
        if (o->searched[i].klass == 1) captures++;
        else if (o->searched[i].klass == 2) quiet++;
    }
    switch (o->searched[k].klass) {
    case 0: *out = (Rectangle){ 1060, 166, 156, 48 }; *start = 1.0; return true;
    case 1: *out = capture_slot(captures); *start = 1.8 + 0.35 * captures; return captures < 3;
    default: *out = quiet_slot(quiet); *start = 3.4 + 0.08 * quiet; return quiet < QUIET_SLOTS;
    }
}

static Color klass_colour(int klass)
{
    return klass == 0 ? kit()->gold : klass == 1 ? BOT_BAD : kit()->mint;
}

static void draw_bins(double t, int captures, int quiet, double idle, bool held)
{
    const TalkKit *k = kit();
    static const char *const title[3] = { "1  LAST PASS'S BEST MOVE", "2  CAPTURES: BIG VICTIM, SMALL ATTACKER",
                                          "3  QUIET MOVES: KILLERS, THEN HISTORY" };
    Rectangle bin[3] = { { 1044, 120, 508, 110 }, { 1044, 242, 508, 230 }, { 1044, 484, 508, 380 } };
    double lit_at[3] = { 1.0, 1.8, 3.4 };
    for (int b = 0; b < 3; b++) {
        float lit = kit_ease(kit_seg(t, lit_at[b], 0.4));
        Color c = klass_colour(b);
        DrawRectangleRec(bin[b], kit_mix(k->panel, c, 0.05f * lit));
        DrawRectangleLinesEx(bin[b], 1, kit_mix(k->rule, c, 0.6f * lit));
        kit_text(k->mono, title[b], bin[b].x + 16, bin[b].y + 10, KIT_NOTE, kit_alpha(c, 0.45f + 0.55f * lit));
    }
    if (held) {                                         /* a glint across bin 1 every 6 s */
        float u = (float)fmod(idle, 6.0) / 0.9f;
        if (u < 1) DrawRectangleRec((Rectangle){ bin[0].x + (bin[0].width - 60) * kit_ease(u), bin[0].y + 1, 60, bin[0].height - 2 },
                                    kit_alpha(k->gold, 0.12f * sinf(u * PI)));
    }
    char text[32];
    if (captures > 3 && t >= 1.8 + 0.35 * 3) {
        snprintf(text, sizeof text, "+%d MORE", captures - 3);
        kit_text(k->mono, text, 1232, 290 + 56 * 3 - 30, KIT_NOTE, BOT_BAD);
    }
    if (quiet > QUIET_SLOTS && t >= 3.4 + 0.08 * QUIET_SLOTS) {
        snprintf(text, sizeof text, "+%d MORE", quiet - QUIET_SLOTS);
        kit_text(k->mono, text, 1060, 822, KIT_NOTE, k->mint);
    }
}

static void draw_card(double t, const BotCutOrdering *o, int depth)
{
    const TalkKit *k = kit();
    Rectangle card = { 48, 548, 416, 316 };
    kit_panel(card);
    char text[96];
    snprintf(text, sizeof text, "IN THIS RECORDING, DEPTH %d", depth);
    kit_text(k->mono, text, 72, 562, KIT_NOTE, k->muted);
    float run = kit_ease_out(kit_seg(t, 5.4, 0.8));
    if (run > 0 && o->cut_nodes > 0) {
        snprintf(text, sizeof text, "%.0f%%", 100.0 * o->cut_first / o->cut_nodes * run);
        bot_digits(text, 72, 596, 110, k->gold);
    }
    float words = kit_ease(kit_seg(t, 6.2, 0.6));
    snprintf(text, sizeof text, "of %s cut-offs came from", kit_count((double)o->cut_nodes));
    kit_text(k->body, text, 72, 740, 28, kit_alpha(k->ink, words));
    kit_text(k->body, "the first move tried", 72, 776, 28, kit_alpha(k->ink, words));
}

static void ordering_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t;
    bot_frame(ctx, "SEARCH / MOVE ORDERING", "search.c:890", "bot_ordering.line", "Best moves first: cut-offs come sooner.", NULL);
    if (!c || !c->ordering.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutOrdering *o = &c->ordering;
    int n = searched_count(o), captures = 0, quiet = 0;
    for (int i = 0; i < n; i++) {
        if (o->searched[i].klass == 1) captures++;
        else if (o->searched[i].klass == 2) quiet++;
    }

    /* the node */
    Rectangle board = { 48, 76, 416, 416 };
    bot_board(board, o->board, 1);
    if (o->path_length > 0) bot_board_move(board, &o->path[o->path_length - 1], k->gold, 1);
    char text[96];
    snprintf(text, sizeof text, "AFTER %s: %d LEGAL MOVES", o->path_length ? o->path[o->path_length - 1].san : "THE ROOT", o->moves);
    kit_text(k->mono, text, 48, 500, KIT_NOTE, k->muted);
    draw_card(t, o, c->ordering.depth);

    /* the bins, then the grid's slots, then every chip where it is now */
    kit_text(k->mono, "AS GENERATED: PIECE BY PIECE", 504, 76, 24, k->muted);
    draw_bins(t, captures, quiet, ctx->preview ? t : ctx->idle, ctx->held);
    int shown = o->moves < GRID_SLOTS ? o->moves : GRID_SLOTS;
    float emptied = kit_ease(kit_seg(t, 5.4, 0.6));     /* the slots dim once every move has gone */
    for (int i = 0; i < shown; i++) DrawRectangleLinesEx(grid_slot(i), 1, kit_alpha(k->rule, 0.7f - 0.3f * emptied));
    if (o->moves > GRID_SLOTS) {
        Rectangle last = grid_slot(GRID_SLOTS - 1);
        snprintf(text, sizeof text, "+%d", o->moves - GRID_SLOTS + 1);
        kit_text_centered(k->mono, text, last.x + last.width / 2, last.y + 12, 24, k->muted);
    }
    for (int pass = 0; pass < 2; pass++)                /* the chips at rest, then the ones in flight on top */
        for (int i = 0; i < shown - (o->moves > GRID_SLOTS); i++) {
            int s = -1;                                 /* this generated move's place in the search order */
            for (int j = 0; j < n && s < 0; j++)
                if (!strcmp(o->searched[j].move.san, o->generated[i].san)) s = j;
            float appear = kit_seg(t, 0.02 * i, 0.25);
            Rectangle from = grid_slot(i), to = from;
            double start = 99;
            bool lands = s >= 0 && bin_slot(o, s, &to, &start);
            float fly = s >= 0 ? kit_ease(kit_seg(t, start, o->searched[s].klass == 2 ? 0.45 : 0.6)) : 0;
            if ((fly > 0 && fly < 1) != (pass == 1)) continue;
            if (fly >= 1 && !lands) continue;           /* past the bin's last slot: counted in "+N MORE" */
            Color accent = s >= 0 ? klass_colour(o->searched[s].klass) : k->rule;
            float glow = s >= 0 ? kit_ease(kit_seg(t, start - 0.15, 0.15)) : 0;
            float arc = -70 * sinf(fly * PI);
            Rectangle r = { from.x + (to.x - from.x) * fly, from.y + (to.y - from.y) * fly + arc, from.width, from.height };
            float fade = lands ? 1 : 1 - fly;
            bot_chip(r, o->generated[i].san, kit_alpha(kit_mix(k->rule, accent, fmaxf(glow, fly)), fade), appear * fade);
        }
    /* the captures' words, typed as each lands */
    for (int i = 0, row = 0; i < n && row < 3; i++) {
        if (o->searched[i].klass != 1) continue;
        float typed = kit_seg(t, 1.8 + 0.35 * row + 0.5, 0.4);
        kit_typed(k->mono, bot_takes(&o->searched[i].move), 1232, capture_slot(row).y + 13, KIT_NOTE, k->muted, typed);
        row++;
    }
}

const TalkPage page_bot_ordering = { .id = "bot_ordering", .length = LENGTH, .load = bot_draw_load, .draw = ordering_draw,
                                     .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

/*
 * page_bot_alphabeta.c - the page of the slide bot_alphabeta, "Alpha-beta pruning" (bot.md 2.7): the
 * first three root moves of one pass of the stored search. The first is searched in full and sets the
 * best so far; the next two are each refuted by their first reply, which shows they are no better, so
 * the rest of their replies are never searched.
 *
 * Column 1 plays minimax: its replies pop in, Black's best is framed and its value rises into the move.
 * Columns 2 and 3 each get one reply, the verdict, and a red sweep over the replies left unsearched,
 * with the position after the move and its refutation below. The tally on the left is the whole
 * search's: moves generated against moves never searched. The pass is the one the alphabeta cut picked
 * (bot_cuts.h), the totals are the last pass's counts. Held: the best-so-far badge breathes.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>

#define LENGTH 8.5
#define NEEDS "a stored search (make talk_session) or the recorded fixture"

static const float column_x[3] = { 290, 800, 1310 };       /* each column's centre */
static const double column_start[3] = { 0.8, 2.6, 5.0 };

/* Which side gains from a higher score: the root's side. */
static int gap_of(const BotCutAlphaBeta *a, int best, int value)
{
    return a->side == 0 ? best - value : value - best;
}

/* A reply: its move left, its value right, framed in the accent; k pops it in. */
static void reply_chip(Rectangle r, const BotReply *reply, Color frame, float k)
{
    if (!(k > 0)) return;
    const TalkKit *t = kit();
    float a = kit_ease(fminf(1, k * 1.6f)), grow = 0.9f + 0.1f * kit_ease_out(fminf(1, k));
    Rectangle s = { r.x + r.width * (1 - grow) / 2, r.y + r.height * (1 - grow) / 2, r.width * grow, r.height * grow };
    DrawRectangleRec(s, kit_alpha(t->panel, a));
    DrawRectangleLinesEx(s, frame.a == 255 ? 2 : 1, kit_alpha(frame, a));
    kit_text(t->mono, reply->move.san, s.x + 14, s.y + (s.height - 24) / 2, 24, kit_alpha(t->ink, a));
    kit_text_right(t->mono, bot_score(reply->value, reply->bound), s.x + s.width - 14, s.y + (s.height - 24) / 2, 24,
                   kit_alpha(bot_score_colour(reply->value), a));
}

/* One tick a reply: searched ones in the move's colour, the others red as the sweep reaches them. */
static void ticks(float cx, int replies, int searched, Color searched_colour, float fill, float sweep)
{
    float w = replies * 12.0f - 4, x0 = cx - w / 2;
    for (int i = 0; i < replies; i++) {
        Rectangle tick = { x0 + 12 * i, 470, 8, 40 };
        DrawRectangleLinesEx(tick, 1, kit_alpha(kit()->rule, 0.9f));
        bool done = i < searched;
        float at = (float)i / (replies > 1 ? replies - 1 : 1);
        if (done && fill >= at && fill > 0) DrawRectangleRec(tick, searched_colour);
        if (!done && sweep > 0) {
            float after = (float)(i - searched) / (replies - searched > 1 ? replies - searched - 1 : 1);
            if (sweep >= after) DrawRectangleRec(tick, kit_alpha(BOT_CUT, 0.9f));
        }
    }
}

static void draw_column(const TalkPageContext *ctx, const BotCutAlphaBeta *a, int j, int best_so_far, float *badge_flash)
{
    const TalkKit *k = kit();
    double t = ctx->t;
    float cx = column_x[j];

    /* the move's box: dim until its turn */
    Rectangle box = { cx - 130, 176, 260, 64 };
    float lit = j == 0 ? kit_ease(kit_seg(t, 0.3, 0.5)) : kit_ease(kit_seg(t, column_start[j], 0.3));
    DrawRectangleRec(box, kit_mix(k->panel, k->mint, 0.08f * lit));
    DrawRectangleLinesEx(box, lit > 0.5f ? 2 : 1, kit_mix(k->rule, k->mint, lit));
    char text[64];
    snprintf(text, sizeof text, "%d  %s", j + 1, a->move[j].move.san);
    kit_text_centered(k->mono, text, cx, box.y + 15, 34, kit_alpha(k->ink, 0.45f + 0.55f * lit));

    float reply_k = j == 0 ? 0 : kit_seg(t, column_start[j] + 0.3, 0.4);
    if (j == 0) {
        /* minimax: the replies pop in, Black's best is framed, its value rises into the move */
        for (int i = 0; i < a->move[j].shown; i++) {
            float pop = kit_seg(t, 0.8 + 0.3 * i, 0.4);
            Rectangle r = { 60, 300 + 52 * i, 300, 44 };
            bool best = a->move[j].reply[i].best;
            float framed = best ? kit_ease(kit_seg(t, 1.9, 0.3)) : 0;
            reply_chip(r, &a->move[j].reply[i], framed > 0 ? kit_mix(k->rule, BOT_BAD, framed) : k->rule, pop);
            if (best && framed > 0)
                kit_text(k->mono, a->side == 0 ? "BLACK'S BEST" : "WHITE'S BEST", 372, 310 + 52 * i, KIT_NOTE, kit_alpha(BOT_BAD, framed));
        }
        ticks(cx, a->move[j].replies, a->move[j].searched, bot_score_colour(a->move[j].value), kit_ease(kit_seg(t, 0.9, 1.3)), 0);
        float rise = kit_ease(kit_seg(t, 2.1, 0.5));
        if (rise > 0)
            kit_text_centered(k->mono, bot_score(a->move[j].value, a->move[j].bound), cx, 252 + 52 * (1 - rise), 28,
                              kit_alpha(bot_score_colour(a->move[j].value), rise));
        if (t >= 2.2) {
            snprintf(text, sizeof text, "%d REPLIES, ALL SEARCHED", a->move[j].replies);
            kit_text_centered(k->mono, text, cx, 522, KIT_NOTE, kit_alpha(k->muted, kit_ease(kit_seg(t, 2.2, 0.4))));
        }
        return;
    }
    /* columns 2 and 3: one reply refutes the move; the verdict; the sweep */
    Rectangle r = { cx - 230, 300, 460, 44 };
    reply_chip(r, &a->move[j].reply[0], BOT_CUT, reply_k);
    float value_k = kit_ease(kit_seg(t, column_start[j] + 0.8, 0.3));
    if (value_k > 0) {
        kit_text_centered(k->mono, bot_score(a->move[j].value, a->move[j].bound), cx, 252, 28, kit_alpha(bot_score_colour(a->move[j].value), value_k));
        if (value_k < 1) *badge_flash = fmaxf(*badge_flash, 1 - fabsf(2 * value_k - 1));
    }
    float verdict = kit_ease(kit_seg(t, column_start[j] + (j == 1 ? 1.2 : 0.7), 0.3));
    if (verdict > 0) {
        if (gap_of(a, best_so_far, a->move[j].value) >= 10) snprintf(text, sizeof text, "WORSE THAN %s: STOP", bot_score(best_so_far, BOT_EXACT));
        else snprintf(text, sizeof text, "NOT BETTER: STOP");
        kit_text_centered(k->mono, text, cx, 356, 24, kit_alpha(BOT_CUT, verdict));
    }
    float sweep = kit_ease(kit_seg(t, column_start[j] + (j == 1 ? 1.5 : 0.9), j == 1 ? 0.7 : 0.4));
    ticks(cx, a->move[j].replies, a->move[j].searched, bot_score_colour(a->move[j].value), reply_k >= 1 ? 1 : 0, sweep);
    if (sweep >= 1) {
        snprintf(text, sizeof text, "%d NEVER SEARCHED", a->move[j].skipped);
        kit_text_centered(k->mono, text, cx, 522, KIT_NOTE, kit_alpha(BOT_CUT, kit_ease(kit_seg(t, column_start[j] + (j == 1 ? 2.2 : 1.3), 0.2))));
    }
    /* the position after the move and its refutation */
    Rectangle board = { cx - 140, 570, 280, 280 };
    float shown = kit_ease(kit_seg(t, column_start[j] + 0.6, 0.4));
    bot_board(board, NULL, 1);
    if (shown > 0) {
        bot_board(board, a->move[j].after, shown);
        bot_board_move(board, &a->move[j].move, k->gold, shown);
        bot_board_move(board, &a->move[j].reply[0].move, BOT_CUT, kit_seg(t, column_start[j] + 0.9, 0.4));
    }
    snprintf(text, sizeof text, "%s %s", a->move[j].move.san, a->move[j].reply[0].move.san);
    kit_text_centered(k->mono, text, cx, 856, KIT_NOTE, kit_alpha(k->muted, shown));
}

static void draw_tally(double t, const BotCutCounts *n)
{
    const TalkKit *k = kit();
    Rectangle r = { 60, 570, 470, 280 };
    kit_panel(r);
    char text[96];
    snprintf(text, sizeof text, "THE WHOLE SEARCH, DEPTH %d", n->depth);
    kit_text(k->mono, text, 84, 584, KIT_NOTE, k->muted);
    float run = kit_ease_out(kit_seg(t, 6.4, 1.4));
    if (run > 0) snprintf(text, sizeof text, "%s MOVES GENERATED", kit_count(floor((double)n->generated * run)));
    else snprintf(text, sizeof text, "MOVES GENERATED");             /* the labels wait for their numbers */
    kit_text(k->mono, text, 84, 620, 26, kit_alpha(k->ink, run > 0 ? 1 : 0.4f));
    if (run > 0) snprintf(text, sizeof text, "%s NEVER SEARCHED", kit_count(floor((double)n->skipped * run)));
    else snprintf(text, sizeof text, "NEVER SEARCHED");
    kit_text(k->mono, text, 84, 660, 26, kit_alpha(BOT_CUT, run > 0 ? 1 : 0.4f));
    double share = n->generated ? (double)n->skipped / (double)n->generated : 0;
    snprintf(text, sizeof text, "%.0f%%", 100 * share * run);
    bot_digits(text, 84, 708, 96, kit_alpha(BOT_CUT, run > 0 ? 1 : 0));
    Rectangle bar = { 84, 816, 420, 16 };
    DrawRectangleRec(bar, kit_alpha(k->rule, 0.6f));
    DrawRectangleRec((Rectangle){ bar.x, bar.y, bar.width * (float)share * run, bar.height }, BOT_CUT);
}

static void alphabeta_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t;
    bot_frame(ctx, "SEARCH / ALPHA-BETA PRUNING", "search.c:1096", NULL, NULL, NULL);
    if (!c || !c->alphabeta.have || !c->counts.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutAlphaBeta *a = &c->alphabeta;

    /* the root and the edges to the three moves */
    Rectangle root = { 700, 64, 200, 56 };
    DrawRectangleRec(root, k->panel);
    DrawRectangleLinesEx(root, 1, k->rule);
    kit_text_centered(k->mono, a->side ? "BLACK TO MOVE" : "WHITE TO MOVE", 800, 81, KIT_NOTE, k->ink);
    for (int j = 0; j < 3; j++) {                     /* each edge brightens as its move's turn comes */
        float grow = kit_ease_out(kit_seg(t, 0.1 * j, 0.6)), lit = kit_ease(kit_seg(t, j == 0 ? 0.3 : (j == 1 ? 2.6 : 5.0), 0.3));
        DrawLineEx((Vector2){ 800, 120 }, (Vector2){ 800 + (column_x[j] - 800) * grow, 120 + 56 * grow }, 2.5f, kit_mix(k->rule, k->muted, lit));
    }

    /* the best so far: move 1's value, or a later move's when it is better */
    int best = a->move[0].value;
    float flash = 0;
    for (int j = 0; j < 3; j++) draw_column(ctx, a, j, best, &flash);
    float badge = kit_ease(kit_seg(t, 2.4, 0.4));
    if (badge > 0) {
        float breathe = ctx->held && !ctx->preview ? 0.5f + 0.5f * sinf((float)(ctx->idle * 2 * PI / 3.0)) : 0;
        Rectangle b = { 930, 64, 300, 56 };
        DrawRectangleRec(b, kit_alpha(kit_mix(k->panel, k->gold, 0.10f + 0.25f * flash + 0.08f * breathe), badge));
        DrawRectangleLinesEx(b, 2, kit_alpha(k->gold, badge));
        char text[48];
        snprintf(text, sizeof text, "BEST SO FAR  %s", bot_score(best, BOT_EXACT));
        kit_text_centered(k->mono, text, b.x + b.width / 2, b.y + 15, 26, kit_alpha(k->gold, badge));
    }
    draw_tally(t, &c->counts);
}

const TalkPage page_bot_alphabeta = { .id = "bot_alphabeta", .length = LENGTH, .load = bot_draw_load, .draw = alphabeta_draw,
                                      .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

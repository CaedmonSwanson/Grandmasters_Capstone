/*
 * page_bot_quiescence.c - the page of the slide bot_quiescence, "Quiescence" (bot.md 2.11): a leaf of
 * the stored search where the main search stopped in the middle of an exchange. Its static evaluation
 * is far off; quiescence keeps playing captures until the position is quiet, and the value the search
 * uses is the quiet position's. A capture the exchange test (SEE) turned down is shown too.
 *
 * The leaf, the capture chain and the turned-down capture are the quiescence cut's (bot_cuts.h): the
 * chain follows the searched child whose score is its parent's until a node stands pat. Each capture is
 * played on the board in turn (arrow, slide, the taken piece fades) and its row gives the static
 * evaluation after it. The counts below are over every pass (leaves whose value quiescence changed)
 * and from the last pass's sample (quiescence positions, the deepest ply); a count the recording does
 * not hold is left out. SEE's limit is the code's (search.c:611, :618-625). Held: the end position with
 * the capture arrows faint. The slide plays the page at half speed (the user, 2026-12-07) in three steps:
 * the leaf and its static evaluation; the captures to the value the search uses; the capture SEE turned
 * down and the counts.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LENGTH 8.5             /* the page's own seconds; the slide plays them SLOW times slower */
#define SLOW 2.0
#define STEP_LEAF 1.6          /* the end of the first step: the static evaluation has counted up */
#define STEP_VALUE 6.3         /* the end of the second: the value the search uses and how far off it was */
#define NEEDS "a stored search (make talk_session) or the recorded fixture"
#define CAPTURES_START 2.2
#define CAPTURES_SECONDS 3.3

static const char *const piece_word[7] = { "", "pawn", "knight", "bishop", "rook", "queen", "king" };

/* A move played on board cells (a1 = 0): en passant takes the pawn beside, a promotion becomes its piece. */
static void play_cells(char cells[64], const BotMove *m)
{
    if (m->from < 0 || m->to < 0) return;
    char piece = cells[m->from];
    bool pawn = piece == 'P' || piece == 'p';
    if (pawn && cells[m->to] == ' ' && (m->from & 7) != (m->to & 7)) cells[(m->from & ~7) | (m->to & 7)] = ' ';
    const char *promotion = strchr(m->san, '=');
    if (pawn && promotion && promotion[1]) piece = piece == 'P' ? promotion[1] : (char)(promotion[1] - 'A' + 'a');
    cells[m->to] = piece;
    cells[m->from] = ' ';
}

static void dashed_arrow(Vector2 a, Vector2 b, float thick, Color c)
{
    Vector2 d = { b.x - a.x, b.y - a.y };
    float len = sqrtf(d.x * d.x + d.y * d.y);
    if (len < 1) return;
    Vector2 u = { d.x / len, d.y / len };
    for (float s = 0; s < len - 22; s += 16)
        DrawLineEx((Vector2){ a.x + u.x * s, a.y + u.y * s }, (Vector2){ a.x + u.x * fminf(s + 9, len - 22), a.y + u.y * fminf(s + 9, len - 22) }, thick, c);
    kit_arrow((Vector2){ b.x - u.x * 24, b.y - u.y * 24 }, b, thick, c, 1);
}

static Vector2 centre_of(Rectangle board, int square)
{
    Rectangle s = bot_square(board, square);
    return (Vector2){ s.x + s.width / 2, s.y + s.height / 2 };
}

/* The board at page time t: the leaf, the captures played so far, the one in motion. */
static void draw_board(double t, const BotCutQuiescence *q, Rectangle board, double each)
{
    const TalkKit *k = kit();
    int n = q->chain_recorded ? (q->captures < 6 ? q->captures : 6) : 0;
    char cells[64];
    memcpy(cells, q->board, 64);
    int moving = -1;
    float slide = 0;
    for (int i = 0; i < n; i++) {
        double start = CAPTURES_START + each * i;
        float s = kit_seg(t, start + 0.3, 0.35);
        if (s >= 1) { play_cells(cells, &q->capture[i].move); continue; }
        if (t >= start) { moving = i; slide = s; }
        break;
    }
    if (moving < 0) { bot_board(board, cells, 1); }
    else {
        const BotMove *m = &q->capture[moving].move;
        char under[64];
        memcpy(under, cells, 64);
        char mover = under[m->from], victim = under[m->to];
        under[m->from] = under[m->to] = ' ';
        bot_board(board, under, 1);
        if (victim != ' ') bot_piece(bot_square(board, m->to), victim, 1 - slide);
        bot_board_move(board, m, BOT_QUIET, kit_seg(t, CAPTURES_START + each * moving, 0.3));
        bot_piece_slide(board, m, mover, slide);
    }
    /* the leaf's own last move flashes gold at the start */
    if (q->path_length > 0) {
        float flash = kit_seg(t, 0, 0.6);
        if (flash > 0 && flash < 1) bot_board_move(board, &q->path[q->path_length - 1], kit_alpha(k->gold, sinf(flash * PI)), 1);
    }
    /* the capture SEE turned down, dashed in red for half a second where it was tried */
    if (q->skipped.have) {
        double at = CAPTURES_START + each * q->skipped.after;
        if (t >= at && t < at + 0.5)
            dashed_arrow(centre_of(board, q->skipped.move.from), centre_of(board, q->skipped.move.to), 5, kit_alpha(BOT_CUT, 0.95f));
    }
    /* held: every capture's arrow, faint */
    if (t >= LENGTH - 0.01)
        for (int i = 0; i < n; i++) kit_arrow(centre_of(board, q->capture[i].move.from), centre_of(board, q->capture[i].move.to), 5,
                                              kit_alpha(BOT_QUIET, 0.3f), 1);
}

static void draw_captures(double t, const BotCutQuiescence *q, double each)
{
    const TalkKit *k = kit();
    int n = q->captures < 6 ? q->captures : 6;
    int rows[4], shown = 0;                              /* more than four: the first three and the last */
    for (int i = 0; i < n && shown < 4; i++) rows[shown++] = n > 4 && i == 3 ? n - 1 : i;
    for (int r = 0; r < shown; r++) {
        int i = rows[r];
        float y = 350 + 62 * r, on = kit_ease(kit_seg(t, CAPTURES_START + each * i + 0.5, 0.3));
        if (!(on > 0)) continue;
        bot_chip((Rectangle){ 660, y, 120, 48 }, q->capture[i].move.san, BOT_QUIET, on);
        kit_text(k->mono, bot_takes(&q->capture[i].move), 800, y + 12, 24, kit_alpha(k->ink, on));
        const char *value = q->capture[i].check ? "CHECK" : bot_score(q->capture[i].static_eval, BOT_EXACT);
        kit_text_right(k->mono, value, 1552, y + 11, 26, kit_alpha(q->capture[i].check ? k->ink : bot_score_colour(q->capture[i].static_eval), on));
        if (i == n - 1) kit_text(k->mono, "QUIET", 1180, y + 12, 24, kit_alpha(k->mint, kit_ease(kit_seg(t, 5.5, 0.3))));
    }
}

static void quiescence_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t / SLOW;
    bot_frame(ctx, "SEARCH / QUIESCENCE AT THE DEPTH LIMIT", "search.c:515", "bot_quiescence.line",
              "At the depth limit, keep playing captures until the position is quiet; skip the ones that lose material.",
              bot_source_line(c, c ? c->quiescence.depth : 0));
    if (!c || !c->quiescence.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutQuiescence *q = &c->quiescence;
    int n = q->captures < 6 ? q->captures : 6;
    double each = n > 0 ? CAPTURES_SECONDS / n : CAPTURES_SECONDS;
    char text[200];

    Rectangle board = { 48, 76, 560, 560 };
    draw_board(t, q, board, each);
    int at = snprintf(text, sizeof text, "AFTER");
    for (int i = 0; i < q->path_length && at < (int)sizeof text - 24; i++) at += snprintf(text + at, sizeof text - (size_t)at, " %s", q->path[i].san);
    snprintf(text + at, sizeof text - (size_t)at, ": THE DEPTH-%d SEARCH STOPS HERE", q->depth);
    kit_text_fit(k->mono, text, 48, 644, KIT_NOTE, KIT_NOTE, 590, k->muted);

    /* the lead: what just happened, and the static evaluation of it */
    kit_text(k->mono, "AT THE DEPTH LIMIT", 660, 76, KIT_NOTE, k->muted);
    const BotMove *last = q->path_length > 0 ? &q->path[q->path_length - 1] : NULL;
    if (last && last->victim > 0) {
        snprintf(text, sizeof text, "%s has just taken a %s.", q->side ? "White" : "Black", piece_word[last->victim]);
        kit_text(k->body, text, 660, 108, 30, kit_alpha(k->ink, kit_ease(kit_seg(t, 0, 0.6))));
    }
    kit_text(k->mono, "STATIC EVALUATION", 660, 160, KIT_NOTE, k->muted);
    float count = kit_ease_out(kit_seg(t, 0.6, 1.0));
    if (count > 0) bot_digits(bot_score((int)lroundf(q->static_eval * count), BOT_EXACT), 660, 190, 88, bot_score_colour(q->static_eval));

    /* the limit, then the captures quiescence played */
    float limit = kit_ease_out(kit_seg(t, 1.6, 0.6));
    for (float x = 660; x < 660 + 892 * limit; x += 22) DrawRectangleRec((Rectangle){ x, 299, fminf(12, 660 + 892 * limit - x), 3 }, BOT_QUIET);
    kit_text(k->mono, "QUIESCENCE: KEEP PLAYING CAPTURES", 660, 312, KIT_NOTE, kit_alpha(BOT_QUIET, 0.4f + 0.6f * limit));
    if (q->chain_recorded) draw_captures(t, q, each);
    else kit_text(k->mono, "THE CAPTURES ARE NOT IN THIS RECORDING", 660, 362, 24, kit_alpha(k->muted, limit));

    /* the value the search uses */
    float value = kit_ease_out(kit_seg(t, 5.5, 0.8));
    kit_text(k->mono, "VALUE THE SEARCH USES", 660, 610, KIT_NOTE, k->muted);
    if (value > 0) {
        bot_digits(bot_score((int)lroundf(q->value * value), BOT_EXACT), 660, 640, 88, bot_score_colour(q->value));
        float pop = kit_seg(t, 6.0, 0.3);
        snprintf(text, sizeof text, "OFF BY %.2f PAWNS", fabs((double)(q->value - q->static_eval)) / 100.0);
        if (pop > 0) kit_text(k->mono, text, 980, 664, 24 * (1.15f - 0.15f * kit_ease_out(pop)), kit_alpha(k->gold, kit_ease(fminf(1, pop * 2))));
    }

    /* the capture the exchange test turned down */
    float see = kit_ease(kit_seg(t, 6.3, 0.6));
    if (q->skipped.have && see > 0) {
        Rectangle row = { 48, 740, 1504, 64 };
        DrawRectangleRec(row, kit_alpha(k->panel, see));
        DrawRectangleRec((Rectangle){ row.x, row.y, 6, row.height }, kit_alpha(BOT_CUT, see));
        kit_text(k->mono, "SKIPPED BY THE EXCHANGE TEST (SEE)", 72, 746, KIT_NOTE, kit_alpha(BOT_CUT, see));
        snprintf(text, sizeof text, "%s: %s, THE EXCHANGE LOSES %.2f", q->skipped.move.san, bot_takes(&q->skipped.move), -q->skipped.see / 100.0);
        kit_text(k->mono, text, 72, 774, 24, kit_alpha(k->ink, see));
    }

    /* the counts: over every pass, and the last pass's sample (a count the recording lacks is left out) */
    float counts = kit_ease(kit_seg(t, 7.3, 0.8));
    if (counts > 0) {
        if (q->leaves > 0) {
            snprintf(text, sizeof text, "%.0f%%", 100.0 * q->changed / q->leaves);
            kit_text(k->mono, text, 48, 812, 40, kit_alpha(k->gold, counts));
            kit_text(k->mono, "OF RECORDED LEAVES CHANGED VALUE", 48, 858, KIT_NOTE, kit_alpha(k->muted, counts));
        }
        if (q->q_nodes > 0) {
            kit_text(k->mono, kit_count((double)q->q_nodes), 560, 812, 40, kit_alpha(k->gold, counts));
            snprintf(text, sizeof text, "QUIESCENCE POSITIONS, DEPTH-%d PASS", c->counts.depth);
            kit_text(k->mono, text, 560, 858, KIT_NOTE, kit_alpha(k->muted, counts));
        }
        if (q->q_deepest > 0) {
            snprintf(text, sizeof text, "PLY %d", q->q_deepest);
            kit_text(k->mono, text, 1072, 812, 40, kit_alpha(k->gold, counts));
            kit_text(k->mono, "THE DEEPEST QUIESCENCE WENT", 1072, 858, KIT_NOTE, kit_alpha(k->muted, counts));
        }
    }
}

const TalkPage page_bot_quiescence = { .id = "bot_quiescence", .length = LENGTH * SLOW, .steps = { STEP_LEAF * SLOW, STEP_VALUE * SLOW },
                                       .load = bot_draw_load, .draw = quiescence_draw,
                                       .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

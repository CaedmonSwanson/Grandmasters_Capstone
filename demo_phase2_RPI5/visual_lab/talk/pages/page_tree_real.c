/*
 * page_tree_real.c - the overlay of the window slide tree_real, "The real search" (bot.md 2.14): a
 * plate, the depth boxes, a colour legend and four totals over REPLAY of the stored search.
 *
 * The slide plays every pass of REPLAY all the way out (2 s each; the user, 2026-12-07: no jump from
 * pass 5 to the last, talk_resolve), cuts to the whole search for the replay's last half second and holds
 * on it. The plate names the pass on screen (the snapshot's iteration, which the scene sets
 * to the depth it replays) and counts its positions up from the pass before (the stored search's own
 * cumulative counters). The boxes show every pass: done, playing (framed in gold, filling with the
 * pass) or still to come. The legend gives the tree's colours their meaning. In the replay's last half
 * second the four totals of the whole search come in (bot_cuts()'s counts: positions, the share of
 * generated moves never searched, table scores and move hints, the seconds and the machine), timed on
 * the replay's own clock so the held frame is always complete. With the recorded fixture (no stored
 * search) the slide plays the flight instead, and the overlay shows the plate only: the flight draws its
 * own depth boxes and legend, which the overlay's would cover.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>

#define PASS_SECONDS 2.0      /* REPLAY's time a depth (tree_show.inc, TREE_SHOW_DEPTH_SECONDS) */
#define LAST_SECONDS 0.5      /* the replay's last half second: the slide's second window */
#define DONE_FILL ((Color){ 30, 64, 45, 255 })

/* One legend line: words in their colours, the rest muted. */
typedef struct { const char *text; Color colour; } Word;

static void legend_line(const Word *w, int n, float x, float y)
{
    const TalkKit *k = kit();
    for (int i = 0; i < n; i++) {
        kit_text(k->mono, w[i].text, x, y, KIT_NOTE, w[i].colour);
        x += kit_measure(k->mono, w[i].text, KIT_NOTE).x;
    }
}

static void draw_legend(void)
{
    const TalkKit *k = kit();
    const Word red[] = { { "RED", BOT_CUT }, { ": NEVER SEARCHED    ", k->muted }, { "GOLD", k->gold }, { ": BEST LINE", k->muted } };
    const Word sides[] = { { "GREEN", BOT_GOOD }, { " / ", k->muted }, { "ORANGE", BOT_BAD }, { ": BETTER FOR WHITE / BLACK", k->muted } };
    const Word quiet[] = { { "CYAN", BOT_QUIET }, { ": CAPTURES PAST THE DEPTH LIMIT", k->muted } };
    legend_line(red, 4, 868, 86);
    legend_line(sides, 4, 868, 112);
    legend_line(quiet, 2, 868, 138);
}

/* The depth boxes, right-aligned at x 1552: box i is depth i + 1. */
static void draw_boxes(int depths, int pass, float fill)
{
    const TalkKit *k = kit();
    for (int i = 0; i < depths; i++) {
        Rectangle r = { 1552 - 62.0f * (depths - i), 28, 56, 44 };
        int depth = i + 1;
        char text[8];
        snprintf(text, sizeof text, "%d", depth);
        DrawRectangleRec(r, depth < pass ? DONE_FILL : k->panel);
        if (depth == pass) {
            DrawRectangleRec((Rectangle){ r.x, r.y, r.width * fill, r.height }, DONE_FILL);
            DrawRectangleLinesEx(r, 2, k->gold);
        } else {
            DrawRectangleLinesEx(r, 1, depth < pass ? kit_alpha(k->mint, 0.7f) : k->rule);
        }
        kit_text_centered(k->mono, text, r.x + r.width / 2, r.y + 9, 26, depth <= pass ? k->ink : k->muted);
    }
}

/* One of the four totals: the number counted up (k), its label (one or two lines) under it. */
static void draw_total(int cell, const char *number, const char *label, const char *label2, float a)
{
    const TalkKit *k = kit();
    float x = 28 + 386.0f * cell + 20, w = 386 - 40;
    kit_text_fit(k->mono, number, x, 890, 46, 30, w, kit_alpha(k->gold, a));
    kit_text_fit(k->mono, label, x, 948, KIT_NOTE, KIT_NOTE, w, kit_alpha(k->muted, a));
    if (label2 && *label2) kit_text_fit(k->mono, label2, x, 974, KIT_NOTE, KIT_NOTE, w, kit_alpha(k->muted, a));
}

static void draw_totals(const BotCutCounts *n, const BotCutSource *source, float u, bool held)
{
    const TalkKit *k = kit();
    float fade = held ? 1 : kit_ease(kit_seg(u, 0, 0.15));
    if (!(fade > 0)) return;
    Rectangle panel = { 28, 878, 1544, 124 };
    DrawRectangleRec(panel, kit_alpha(k->panel, 0.92f * fade));
    DrawRectangleLinesEx(panel, 1, kit_alpha(k->rule, fade));
    float c[4];
    for (int i = 0; i < 4; i++) c[i] = held ? 1 : kit_ease_out(kit_seg(u, 0.05 * i, 0.25));
    char number[64];
    snprintf(number, sizeof number, "%s", kit_count(floor((double)n->nodes * c[0])));
    draw_total(0, number, "POSITIONS SEARCHED", "", fade);
    snprintf(number, sizeof number, "%.0f %%", 100.0 * (double)n->skipped / fmax(1, (double)n->generated) * c[1]);
    draw_total(1, number, "OF THE MOVES GENERATED", "WERE NEVER SEARCHED", fade);
    snprintf(number, sizeof number, "%s + %s", kit_count(floor((double)n->tt_hits * c[2])), kit_count(floor((double)n->tt_hints * c[2])));
    draw_total(2, number, "TABLE SCORES + MOVE HINTS", "", fade);
    snprintf(number, sizeof number, "%.1f s", n->seconds * c[3]);
    draw_total(3, number, "OF SEARCH, RECORDED ON", source->machine[0] ? source->machine : "THIS MACHINE", fade);
}

static void tree_real_overlay(const TalkPageContext *ctx)
{
    const LabSnapshot *s = ctx->snapshot;
    if (!s || s->phase != LAB_PHASE_TREE) return;
    const TalkKit *k = kit();
    const LabLiveState *session = ctx->data ? ctx->data->session : NULL;
    const BotCuts *cuts = bot_cuts_for(ctx);
    int depths = session ? (int)session->completed_depth : 0;
    bool replay = depths > 0 && depths <= LAB_LIVE_DEPTH;

    kit_panel((Rectangle){ 28, 20, 820, 148 });
    kit_text(k->mono, "THE REAL SEARCH BEHIND ONE MOVE", 48, 32, KIT_NOTE, k->mint);
    char text[96];
    if (!replay) {      /* the recorded fixture's flight: its own depth and counters; the flight has its own boxes and legend */
        snprintf(text, sizeof text, "Depth %d of %d", s->iteration, s->search_max_depth);
        kit_text(k->body, text, 48, 62, 52, k->ink);
        snprintf(text, sizeof text, "%s POSITIONS SO FAR", kit_count((double)s->stats.nodes_visited));
        kit_text(k->mono, text, 48, 124, 26, k->gold);
        return;
    }
    draw_legend();
    /* REPLAY's own clock: it is the last 2 s x depths of the tree phase */
    double local = s->phase_time - (s->tree_duration - PASS_SECONDS * depths);
    int pass = s->iteration < 1 ? 1 : s->iteration > depths ? depths : s->iteration;
    double into = fmin(fmax(local - PASS_SECONDS * (pass - 1), 0), PASS_SECONDS);
    bool last = ctx->held || local >= PASS_SECONDS * depths - LAST_SECONDS;
    if (last) pass = depths;

    snprintf(text, sizeof text, "Depth %d of %d", pass, depths);
    kit_text(k->body, text, 48, 62, 52, k->ink);
    const LabLiveIteration *now = &session->iteration[pass], *before = &session->iteration[pass - 1];
    double from = pass > 1 && before->available ? (double)before->stats.nodes_visited : 0;
    double to = now->available ? (double)now->stats.nodes_visited : from;
    float run = last ? 1 : kit_ease_out(kit_seg(into, 0, 0.4));
    snprintf(text, sizeof text, "%s POSITIONS SO FAR", kit_count(floor(from + (to - from) * run)));
    kit_text(k->mono, text, 48, 124, 26, k->gold);
    draw_boxes(depths, pass, last ? 1 : (float)(into / PASS_SECONDS));
    if (last && cuts && cuts->counts.have)
        draw_totals(&cuts->counts, &cuts->source, (float)(local - (PASS_SECONDS * depths - LAST_SECONDS)), ctx->held);
}

/* No publish: on this slide the second display follows the replay's own snapshot (bot.md 2.15). */
const TalkPage page_tree_real = { .id = "tree_real", .load = bot_draw_load, .overlay = tree_real_overlay, .unload = bot_draw_unload,
                                  .needs = "a stored search (make talk_session) or the recorded fixture" };

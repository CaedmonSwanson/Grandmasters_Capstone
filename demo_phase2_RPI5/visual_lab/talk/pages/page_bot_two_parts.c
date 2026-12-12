/*
 * page_bot_two_parts.c - the page of the slide bot_two_parts (bot.md 2.6): the stored search's
 * position, its search tree drawn from the last pass (every root move, the best move's replies all
 * searched, the other moves refuted by one reply with the rest cut off), the best line running into
 * its last position, and that position's static evaluation: the two parts of the bot.
 *
 * Under them, why the search must prune: brute force against the real search. Brute force visits
 * every position to the same depth, at the branching the stored search measured (the root's legal
 * moves and every reply under them: perft 2 of the position, so b = its square root), each at the
 * engine slides' time a position (walk.ns_per_position of the bench file, engine_results.h); the
 * pruned search is the stored search's own positions and seconds. The tree grows ply by ply, the
 * gold line runs to the leaf, its number counts up, then the two times. Held: a gold pulse runs the
 * line again every 5 s.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../engine_results.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define LENGTH 8.0
#define ROOT_X 572
#define ROOT_Y 360
#define PLY1_X 700
#define TOP_Y 150               /* the best move's row */
#define BOTTOM_Y 588
#define NEEDS "a stored search (make talk_session) or the recorded fixture"

static const float ply_x[5] = { ROOT_X, PLY1_X, 836, 950, 1050 };

static float row_y(int i, int n) { return n > 1 ? TOP_Y + i * (float)(BOTTOM_Y - TOP_Y) / (n - 1) : TOP_Y; }

static void line_to(Vector2 a, Vector2 b, float k, float thick, Color c)
{
    if (!(k > 0)) return;
    if (k > 1) k = 1;
    DrawLineEx(a, (Vector2){ a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k }, thick, c);
}

static int fan_count(const BotCutRoot *r)
{
    int n = 0;
    while (n < BOT_FAN && r->fan[n].move.san[0]) n++;
    return n;
}

/* The root move the best line begins with, in search order: the first one when the pass kept the old
 * line's move (search.c:1590), as it does in the stored search. */
static int best_index(const BotCutRoot *r, int n)
{
    for (int i = 0; i < n; i++)
        if (r->line_length > 0 && !strcmp(r->fan[i].move.san, r->line[0].san)) return i;
    return 0;
}

/* The gold line's points: root, plies 1 to 4 (as many as the line has) on the best move's row, then the
 * leaf board's edge. */
static int gold_points(const BotCutRoot *r, float y, Vector2 *p)
{
    int n = 0, plies = r->line_length < 4 ? r->line_length : 4;
    p[n++] = (Vector2){ ROOT_X, ROOT_Y };
    for (int i = 1; i <= plies; i++) p[n++] = (Vector2){ ply_x[i], y };
    p[n++] = (Vector2){ 1168, 312 };
    return n;
}

static void draw_tree(const TalkPageContext *ctx, const BotCutRoot *r)
{
    const TalkKit *k = kit();
    double t = ctx->t;
    int n = fan_count(r), b = best_index(r, n);
    float best_y = row_y(b, n), spread = best_y < (TOP_Y + BOTTOM_Y) / 2.0f ? 1 : -1;   /* the fan opens away from the edge */
    Vector2 root = { ROOT_X, ROOT_Y };

    /* ply 1: every root move in search order, the best one gold (the first, when it kept the old line) */
    for (int i = n - 1; i >= 0; i--) {
        Vector2 dot = { PLY1_X, row_y(i, n) };
        float grow = kit_ease_out(kit_seg(t, 0.035 * i, 0.3));
        Color c = i == b ? k->gold : kit_alpha(bot_score_colour(r->fan[i].value), 0.85f);
        line_to(root, dot, grow, i == b ? 3 : 1.5f, c);
        if (grow >= 1) bot_dot(dot, i == b ? 5 : 3, c);
    }
    /* ply 2: the best move's replies, all searched (a trunk, then the fan); the others' one reply and red stubs */
    int replies = r->fan[b].replies;
    for (int j = replies - 1; j >= 0; j--) {
        float k2 = kit_ease_out(kit_seg(t, 1.2 + 0.012 * j, 0.35));
        if (!(k2 > 0)) continue;
        Vector2 a = { PLY1_X, best_y }, mid = { 772, best_y }, end = { 836, best_y + spread * j * (replies > 1 ? 270.0f / (replies - 1) : 0) };
        Color c = kit_alpha(bot_score_colour(r->fan[b].value), 0.75f);
        line_to(a, mid, fminf(1, k2 * 2), 1.5f, c);
        if (k2 > 0.5f) line_to(mid, end, (k2 - 0.5f) * 2, 1.5f, c);
        if (k2 >= 1) bot_dot(end, 2, c);
    }
    for (int i = 0; i < n; i++) {
        if (i == b) continue;
        float y = row_y(i, n), k2 = kit_ease_out(kit_seg(t, 1.25 + 0.03 * i, 0.35));
        if (!(k2 > 0)) continue;
        Vector2 dot = { PLY1_X, y };
        for (int s = 0; s < r->fan[i].searched && s < 3; s++)
            line_to(dot, (Vector2){ PLY1_X + 60, y - 3 * s }, k2, 1.5f, kit_alpha(bot_score_colour(r->fan[i].value), 0.85f));
        if (r->fan[i].skipped > 0)
            for (int s = 0; s < 3; s++) line_to(dot, (Vector2){ PLY1_X + 34 + 4 * s, y + 4 + 4 * s }, k2, 1.5f, kit_alpha(BOT_CUT, 0.85f));
    }
    /* the best line on through plies 2, 3, 4, its moves typed above it */
    Vector2 p[7];
    int m = gold_points(r, best_y, p);
    for (int s = 1; s < m - 1; s++) {
        float k3 = s == 1 ? kit_ease_out(kit_seg(t, 0, 0.3)) : kit_ease_out(kit_seg(t, 2.4 + 0.45 * (s - 2), 0.45));
        if (s >= 2) line_to(p[s - 1], p[s], k3, 3, k->gold);
        if (k3 >= 1 || (s == 1 && t >= 0.3)) bot_dot(p[s], 5, k->gold);
        float typed = s == 1 ? kit_seg(t, 0.3, 0.3) : kit_seg(t, 2.6 + 0.45 * (s - 2), 0.3);
        float w = kit_measure(k->mono, r->line[s - 1].san, 24).x;
        kit_typed(k->mono, r->line[s - 1].san, p[s].x - w / 2, best_y - 36, 24, k->gold, typed);
    }
    /* on to the leaf: the rest of the line, then its last position */
    float on = kit_ease_out(kit_seg(t, 3.8, 0.5));
    if (on > 0) {
        char more[48];
        snprintf(more, sizeof more, "%d MOVES DEEP", r->line_length);
        kit_arrow((Vector2){ p[m - 2].x + 8, best_y + 6 }, p[m - 1], 3, k->gold, on);
        kit_text_right(k->mono, more, 1100, 286, KIT_NOTE, kit_alpha(k->gold, kit_ease(kit_seg(t, 4.1, 0.4))));
    }
    /* the pulse: once at 3.8 s, then every 5 s while held */
    double u = -1;
    if (t >= 3.8 && t < 4.6) u = (t - 3.8) / 0.8;
    else if (ctx->held && !ctx->preview) u = fmod(ctx->idle, 5.0) / 1.2;
    if (u >= 0 && u <= 1) kit_pulse(p, m, (float)u, 8, k->gold);
    bot_dot(root, 7, k->ink);

    char text[32];
    snprintf(text, sizeof text, "%d MOVES", n);
    kit_text(k->mono, text, PLY1_X - 20, 604, KIT_NOTE, kit_alpha(k->muted, kit_ease(kit_seg(t, 0.9, 0.3))));
    snprintf(text, sizeof text, "%d REPLIES", replies);
    kit_text(k->mono, text, 816, 604, KIT_NOTE, kit_alpha(k->muted, kit_ease(kit_seg(t, 2.0, 0.3))));
}

/* ---- brute force against pruning ---- */

#define SPAN_PX 112             /* the digits face's own size */
#define UNIT_PX 40

static double bench_ns;         /* the engine slides' time a position; 0: no bench file */
static char bench_machine[64];  /* the bench file's machine when it is not this one, else "" */

static bool two_parts_load(void)
{
    const EngineResults *bench = engine_results(ENGINE_BENCH);
    if (!engine_results_number(bench, "walk.ns_per_position", &bench_ns) || !(bench_ns > 0)) bench_ns = 0;
    bench_machine[0] = 0;
    if (bench && !engine_results_this_machine(bench))
        snprintf(bench_machine, sizeof bench_machine, "%s", engine_results_text(bench, "host.machine"));
    return bot_draw_load();
}

/* Brute force to depth D visits b + b^2 + ... + b^D positions, b the branching the stored search
 * measured: the root's legal moves times the replies it generated under them (perft 2 of the
 * position when every root move is in the fan), square-rooted. 0: no root moves. */
static double brute_positions(const BotCutRoot *r, int depth, double *branching)
{
    int n = fan_count(r), counted = 0;
    double replies = 0, sum = 0, power = 1;
    for (int i = 0; i < n; i++)
        if (r->fan[i].replies > 0) { replies += r->fan[i].replies; counted++; }
    if (!counted || r->moves <= 0) return 0;
    double b = sqrt(r->moves * replies / counted);
    for (int d = 1; d <= depth; d++) sum += power *= b;
    *branching = b;
    return sum;
}

static double three_figures(double v)
{
    if (!(v > 0)) return 0;
    double scale = pow(10, floor(log10(v)) - 2);
    return round(v / scale) * scale;
}

/* A length of time in one or two whole units, rounded to the smaller one: "20 WEEKS 5 DAYS",
 * "48 MINUTES"; under a minute, seconds with one decimal ("3.0 SECONDS"). */
typedef struct { char number[2][24]; const char *unit[2]; int parts; } Span;

static Span span_of(double seconds)
{
    static const struct { double seconds; const char *one, *many; } unit[] = {
        { 604800, "WEEK", "WEEKS" }, { 86400, "DAY", "DAYS" }, { 3600, "HOUR", "HOURS" }, { 60, "MINUTE", "MINUTES" },
        { 1, "SECOND", "SECONDS" } };
    enum { LAST = 4 };
    Span o = { .parts = 1 };
    int u = 0;
    while (u < LAST && seconds < unit[u].seconds) u++;
    if (u == LAST) {
        snprintf(o.number[0], sizeof o.number[0], "%.1f", seconds);
        o.unit[0] = unit[LAST].many;
        return o;
    }
    long ratio = lround(unit[u].seconds / unit[u + 1].seconds), total = lround(seconds / unit[u + 1].seconds);
    long big = total / ratio, rest = total % ratio;
    snprintf(o.number[0], sizeof o.number[0], "%s", kit_count((double)big));
    o.unit[0] = big == 1 ? unit[u].one : unit[u].many;
    if (rest > 0) {
        snprintf(o.number[1], sizeof o.number[1], "%ld", rest);
        o.unit[1] = rest == 1 ? unit[u + 1].one : unit[u + 1].many;
        o.parts = 2;
    }
    return o;
}

/* A span drawn large: each number in the digits face, its unit in the code face after it. */
static void draw_span(const Span *s, float x, float y, Color c)
{
    const TalkKit *k = kit();
    for (int i = 0; i < s->parts; i++) {
        bot_digits(s->number[i], x, y, SPAN_PX, c);
        x += bot_digits_width(s->number[i], SPAN_PX) + 14;
        kit_text(k->mono, s->unit[i], x, y + (SPAN_PX - UNIT_PX) * 0.72f, UNIT_PX, c);
        x += kit_measure(k->mono, s->unit[i], UNIT_PX).x + 36;
    }
}

static void draw_numbers(double t, const BotCuts *c)
{
    const TalkKit *k = kit();
    const BotCutCounts *n = &c->counts;
    char text[128];
    kit_panel((Rectangle){ 48, 628, 1504, 356 });
    DrawRectangleRec((Rectangle){ 880, 664, 1, 284 }, k->rule);

    /* brute force: every position to the same depth */
    double b = 0, positions = brute_positions(&c->root, n->depth, &b);
    float on = kit_ease(kit_seg(t, 5.0, 0.6)), shown = kit_ease(kit_seg(t, 5.4, 0.6));
    kit_text(k->mono, "BRUTE FORCE", 80, 668, KIT_BODY, kit_alpha(k->ink, on));
    if (positions > 0 && bench_ns > 0) {
        Span s = span_of(positions * bench_ns * 1e-9);
        draw_span(&s, 80, 720, kit_alpha(k->ink, shown));
        snprintf(text, sizeof text, "%s POSITIONS", kit_count(three_figures(positions)));
        kit_text(k->mono, text, 80, 864, KIT_BODY, kit_alpha(k->ink, shown));
        snprintf(text, sizeof text, "%d DEEP AT %.1f MOVES A POSITION, %.0f ns EACH", n->depth, b, bench_ns);
        kit_text(k->mono, text, 80, 912, KIT_NOTE, kit_alpha(k->muted, shown));
        if (bench_machine[0]) {
            snprintf(text, sizeof text, "ns MEASURED ON %s", bench_machine);
            kit_text(k->mono, text, 80, 944, KIT_NOTE, kit_alpha(k->gold, shown));
        }
    } else {
        kit_text(k->mono, positions > 0 ? "NO ENGINE BENCH (make engine_bench)" : "NO ROOT MOVES IN THIS SEARCH", 80, 752, KIT_BODY,
                 kit_alpha(k->muted, shown));
    }

    /* with pruning: the stored search itself */
    float right = kit_ease(kit_seg(t, 6.4, 0.6)), run = kit_ease_out(kit_seg(t, 6.6, 0.8));
    kit_text(k->mono, "WITH PRUNING", 920, 668, KIT_BODY, kit_alpha(k->gold, right));
    if (run > 0) {
        Span s = span_of(n->seconds);
        draw_span(&s, 920, 720, kit_alpha(k->gold, run));
        snprintf(text, sizeof text, "%s POSITIONS", kit_count(floor((double)n->nodes * run)));
        kit_text(k->mono, text, 920, 864, KIT_BODY, kit_alpha(k->gold, run));
        if (c->source.machine[0]) snprintf(text, sizeof text, "THE STORED SEARCH, ON %s", c->source.machine);
        else snprintf(text, sizeof text, "%s", c->source.session ? "THE STORED SEARCH" : "THE RECORDED FIXTURE");
        kit_text(k->mono, text, 920, 912, KIT_NOTE, kit_alpha(k->muted, run));
    }
}

static void two_parts_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const BotCuts *c = bot_cuts_for(ctx);
    double t = ctx->t;
    bot_frame(ctx, "CHESS BOT / TWO PARTS", "search.c:8", NULL, NULL, NULL);
    if (!c || !c->root.have || !c->counts.have) {
        kit_missing((Rectangle){ 48, BOT_PICTURE_TOP, 1504, BOT_PICTURE_BOTTOM - BOT_PICTURE_TOP }, c ? "NO EXAMPLE IN THIS SEARCH" : "THE STORED SEARCH", NEEDS);
        return;
    }
    const BotCutRoot *r = &c->root;

    /* the position, the bot's move as a gold arrow */
    Rectangle board = { 48, 76, 464, 464 };
    bot_board(board, r->board, 1);
    if (r->line_length > 0) bot_board_move(board, &r->line[0], k->gold, kit_seg(t, 0.2, 0.6));
    char text[96];
    snprintf(text, sizeof text, "%s TO MOVE / %d LEGAL MOVES", r->side ? "BLACK" : "WHITE", r->moves);
    kit_text(k->mono, text, 48, 552, KIT_NOTE, k->muted);

    /* the two parts */
    float search_on = 0.4f + 0.6f * kit_ease(kit_seg(t, 0, 0.6)), eval_on = 0.4f + 0.6f * kit_ease(kit_seg(t, 4.6, 0.8));
    kit_text(k->mono, "1  SEARCH", 560, 76, 30, kit_alpha(k->mint, search_on));
    kit_text(k->mono, "2  EVALUATION", 1176, 76, 30, kit_alpha(k->mint, eval_on));
    draw_tree(ctx, r);

    Rectangle leaf = { 1176, 124, 376, 376 };
    bot_board(leaf, NULL, 1);
    float pieces = kit_ease(kit_seg(t, 3.8, 0.8));
    if (pieces > 0) bot_board(leaf, r->leaf, pieces);
    float count = kit_ease_out(kit_seg(t, 4.6, 0.8));
    if (count > 0) {
        int shown = (int)lround(r->leaf_eval * count);
        bot_digits(bot_score(shown, BOT_EXACT), 1176, 512, 72, bot_score_colour(r->leaf_eval));
        kit_text(k->mono, "piece_table_eval", 1176, 592, KIT_NOTE, kit_alpha(k->muted, count));
    }
    draw_numbers(t, c);
}

const TalkPage page_bot_two_parts = { .id = "bot_two_parts", .length = LENGTH, .load = two_parts_load, .draw = two_parts_draw,
                                      .publish = bot_page_publish, .unload = bot_draw_unload, .needs = NEEDS };

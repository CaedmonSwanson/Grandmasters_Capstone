/*
 * page_engine_speed.c - the page of the slide engine_speed, "Engine: measured speed"
 * (engine.md 2.6): what one position of the move tree costs the handwritten engine, and a race
 * over the same million positions against python-chess at true speed.
 *
 * Three bars give the nanoseconds of one make+undo, one generate_legal_moves (its candidates and
 * its legality filter) and one piece_table_eval, each measured inside the benchmark's walk; they
 * glide into one bar, one position, and a gold mark shows the walk's own time beside their sum.
 * Then two lanes run for exactly the measured times: this engine is done in a fraction of a second,
 * python-chess keeps crawling while the presenter talks. Large digits give positions per second and
 * how many times faster; the foot gives the bot's own search speed and says the rules were
 * checked against published perft counts (the line that said what a position is was cut in the
 * user's round 2, 2026-12-07).
 *
 * Every number is read from the results files through engine_results (tools/engine_bench.c and
 * tools/engine_python.py, made by make engine_bench and make engine_python); the origin line says
 * where and when they were measured, with the gold NOT THIS COMPUTER tag when the file is another
 * machine's. Without the bench file the slide shows its "not available" card; without a matching
 * python file the python lane is a "not available" box and the ratio is not drawn; without the
 * bot's search in the file its foot line is left out. load sets the
 * slide's length from the data: 5 + max(Tp, Tc + 3) + 0.5 seconds (Tc ours, Tp python-chess's).
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "engine_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* the layout (engine.md 2.6.1); page coordinates, 1600 x 1030 */
#define BAR_X 400
#define BAR_W 940
#define BAR_H 52
#define TRACK_X 330
#define TRACK_W 860

extern TalkPage page_engine_speed;   /* defined at the end; load sets its length from the data */

static const EngineResults *bench, *python;
static bool python_ok;
static struct {
    double pair, generate, candidates, filter, evaluate, sum, per_position;
    double tc, tp, moves_only, positions, leaves, entries, perft_positions;
    bool perft_ok;
    double search_nps, search_depth, search_positions;   /* 0: no search measured */
} m;
static char python_version[32], chess_version[32];

/* ---- number forms (engine.md 2.6.1) ---- */

static const char *ns_text(double ns, char *out, size_t size)      /* under 100 with one decimal, else whole */
{
    snprintf(out, size, ns < 100 ? "%.1f ns" : "%.0f ns", ns);
    return out;
}

static const char *seconds_text(double s, char *out, size_t size)  /* under 10 with three decimals, else one */
{
    snprintf(out, size, s < 10 ? "%.3f s" : "%.1f s", s);
    return out;
}

static const char *ratio_text(double r, char *out, size_t size)
{
    snprintf(out, size, r < 100 ? "%.1fx" : "%.0fx", r);
    return out;
}

static double three_figures(double v)
{
    if (!(v > 0)) return 0;
    double scale = pow(10, floor(log10(v)) - 2);
    return round(v / scale) * scale;
}

static float seg(double t, double a, double b)
{
    return kit_seg(t, a, b - a);
}

/* ---- load ---- */

static bool number(const char *key, double *out)
{
    return engine_results_number(bench, key, out);
}

static bool speed_load(void)
{
    bench = engine_results(ENGINE_BENCH);
    if (!bench) return false;
    bool ok = number("walk.pair_ns", &m.pair) && number("walk.generate_ns", &m.generate) && number("walk.candidates_ns", &m.candidates) &&
              number("walk.vector_filter_ns", &m.filter) && number("walk.evaluate_ns", &m.evaluate) && number("walk.sum_ns", &m.sum) &&
              number("walk.ns_per_position", &m.per_position) && number("walk.seconds", &m.tc) &&
              number("walk.moves_only_seconds", &m.moves_only) && number("plan.positions", &m.positions) &&
              number("plan.leaves", &m.leaves) && number("plan.entries", &m.entries);
    if (!ok || !(m.sum > 0) || !(m.tc > 0)) { printf("engine_speed: %s lacks the walk's keys\n", engine_results_path(bench)); return false; }
    m.perft_ok = !strcmp(engine_results_text(bench, "perft.all_ok"), "yes") && number("perft.positions", &m.perft_positions);
    if (!number("search.nodes_per_second", &m.search_nps) || !number("search.depth", &m.search_depth) ||
        !number("search.positions", &m.search_positions))
        m.search_nps = 0;                   /* no search measured: that foot line is left out */

    /* python-chess's walk counts only when it is complete and measured on the bench file's machine */
    python = engine_results(ENGINE_PYTHON);
    python_ok = python && !strcmp(engine_results_text(python, "walk.complete"), "yes") &&
                !strcmp(engine_results_text(python, "walk.counts_agree"), "yes") && engine_results_same_host(bench, python) &&
                engine_results_number(python, "walk.seconds", &m.tp) && m.tp > 0;
    snprintf(python_version, sizeof python_version, "%s", engine_results_text(python, "python.version"));
    snprintf(chess_version, sizeof chess_version, "%s", engine_results_text(python, "chess.version"));

    page_engine_speed.length = python_ok ? 5 + fmax(m.tp, m.tc + 3) + 0.5 : 5 + m.tc + 3.5;
    engine_draw_load();
    return true;
}

static void speed_unload(void)
{
    engine_draw_unload();
}

/* ---- the header band ---- */

static void header(double t)
{
    const TalkKit *k = kit();
    static const Rectangle chip[4] = { { 32, 12, 133, 38 }, { 173, 12, 174, 38 }, { 355, 12, 143, 38 }, { 506, 12, 194, 38 } };
    static const char *const name[4] = { "1 ONE CALL", "2 ONE POSITION", "3 A MILLION", "4 AGAINST PYTHON" };
    int stage = t < 2.4 ? 0 : t < 4.2 ? 1 : t < 5 + m.tc ? 2 : 3;
    float a = kit_ease(seg(t, 0, 0.4));
    for (int i = 0; i < 4; i++) kit_chip(chip[i], name[i], kit_alpha(k->mint, a), stage == i && t >= 0.2);
    engine_draw_origin(bench, 1568, 20);
}

/* ---- one call, one position ---- */

/* A bar from x, w wide, in a colour, with a label inside when it fits. */
static void bar(float x, float y, float w, float h, Color c, const char *label)
{
    if (!(w > 0.5f)) return;
    DrawRectangleRec((Rectangle){ x, y, w, h }, c);
    if (label && kit_measure(kit()->mono, label, KIT_NOTE).x + 24 <= w)
        kit_text(kit()->mono, label, x + 12, y + (h - KIT_NOTE) / 2, KIT_NOTE, kit()->bg);
}

static void calls(double t)
{
    const TalkKit *k = kit();
    char line[200], a[32], b[32];
    float in = kit_ease(seg(t, 0, 0.4));
    snprintf(line, sizeof line, "NS PER CALL, MEASURED INSIDE THE WALK (EACH CALL ADDED AT ALL %s LEAF POSITIONS)", kit_count(m.leaves));
    kit_label(line, 32, 66, kit_alpha(k->muted, in));
    float scale = BAR_W / (float)m.sum;
    Color cand = kit_mix(k->mint, k->bg, 0.45f);
    static const char *const names[3] = { "make_bot_move + undo_bot_move", "generate_legal_moves", "piece_table_eval" };
    double value[3] = { m.pair, m.generate, m.evaluate };
    float grow[3] = { kit_ease(seg(t, 0.4, 1.0)), kit_ease(seg(t, 0.8, 1.8)), kit_ease(seg(t, 1.6, 2.2)) };
    for (int i = 0; i < 3; i++) {
        float y = 100 + 64 * i;
        kit_text(k->mono, names[i], 32, y + (BAR_H - 26) / 2, 26, kit_alpha(k->ink, in));
        /* the glide into the stack takes each bar away, in order, from 2.4 (0.6 s each); what stays is
         * its outline, a faint fill in its colour and its value in muted ink */
        float gone = kit_ease(seg(t, 2.4 + 0.45 * i, 3.0 + 0.45 * i));
        float w = (float)value[i] * scale * grow[i], full = (float)value[i] * scale;
        if (gone > 0) {
            Color c = i == 0 ? k->cyan : i == 1 ? k->mint : k->gold;
            DrawRectangleRec((Rectangle){ BAR_X, y, full, BAR_H }, kit_alpha(c, 0.12f * gone));
            DrawRectangleLinesEx((Rectangle){ BAR_X, y, full, BAR_H }, 1, kit_alpha(c, 0.25f * gone));
            kit_text(k->mono, ns_text(value[i], a, sizeof a), BAR_X + full + 14, y + (BAR_H - 34) / 2, 34, kit_alpha(k->muted, gone));
        }
        if (gone >= 1) continue;
        /* it lands where it sits in the stack: after the parts before it */
        float before = i == 0 ? 0 : i == 1 ? (float)m.pair * scale : (float)(m.pair + m.generate) * scale;
        float x = BAR_X + before * gone, yy = y + (332 - y) * gone, h = BAR_H + (56 - BAR_H) * gone;
        if (i == 0) bar(x, yy, w, h, k->cyan, NULL);
        if (i == 1) {
            float full_c = (float)m.candidates * scale;          /* the candidates fill first, then the filter */
            float wc = fminf(w, full_c), wf = fmaxf(0, w - full_c);
            snprintf(line, sizeof line, "CANDIDATES %s", ns_text(m.candidates, a, sizeof a));
            bar(x, yy, fminf(w, wc), h, cand, gone > 0 ? NULL : line);
            snprintf(line, sizeof line, "LEGAL? %s", ns_text(m.filter, b, sizeof b));
            bar(x + wc, yy, wf, h, k->mint, gone > 0 ? NULL : line);
        }
        if (i == 2) bar(x, yy, w, h, k->gold, NULL);
        if (grow[i] > 0 && gone == 0)
            kit_text(k->mono, ns_text(value[i] * grow[i], a, sizeof a), BAR_X + w + 14, y + (BAR_H - 34) / 2, 34, k->ink);
        else if (gone > 0)
            kit_text(k->mono, ns_text(value[i], a, sizeof a), BAR_X + full + 14, y + (BAR_H - 34) / 2, 34, kit_alpha(k->ink, 1 - gone));
    }

    /* the stack: the three parts side by side, one position */
    float st = seg(t, 2.4, 3.8);
    kit_text(k->body, "One position", 32, 338, 40, kit_alpha(k->ink, in));
    DrawRectangleLinesEx((Rectangle){ BAR_X - 1, 331, BAR_W + 2, 58 }, 1, kit_alpha(k->rule, in));
    float parts[3] = { (float)m.pair * scale, (float)m.generate * scale, (float)m.evaluate * scale };
    Color colour[3] = { k->cyan, k->mint, k->gold };
    float x = BAR_X;
    for (int i = 0; i < 3; i++) {
        float landed = kit_ease(seg(t, 2.4 + 0.45 * i, 3.0 + 0.45 * i));
        if (landed >= 1) {
            if (i == 1) {
                bar(x, 332, (float)m.candidates * scale, 56, cand, NULL);
                bar(x + (float)m.candidates * scale, 332, parts[1] - (float)m.candidates * scale, 56, k->mint, NULL);
            } else {
                bar(x, 332, parts[i], 56, colour[i], NULL);
            }
        }
        x += parts[i];
    }
    if (st > 0) kit_text_right(k->mono, ns_text(m.sum * kit_ease(st), a, sizeof a), 1568, 338, 40, k->ink);
    kit_label("ONE POSITION OF THE TREE = MAKE THE MOVE + LIST THE LEGAL REPLIES + EVALUATE", 32, 300, kit_alpha(k->muted, in));

    /* the walk's own time beside the sum of its parts */
    float mark = kit_ease(seg(t, 3.8, 4.2));
    if (mark > 0) {
        float mx = fminf(BAR_X + BAR_W * (float)(m.per_position / m.sum), 1404);
        DrawRectangleRec((Rectangle){ mx - 1, 326, 3, 70 }, kit_alpha(k->gold, mark));
        snprintf(line, sizeof line, "THE WALK ITSELF: %s PER POSITION.  THE PARTS ADD UP TO %s.", ns_text(m.per_position, a, sizeof a),
                 ns_text(m.sum, b, sizeof b));
        kit_label(line, BAR_X, 398, kit_alpha(k->muted, mark));
    }
}

/* ---- the million: the race at true speed ---- */

/* One lane of the race: its name, its track filled to share, the positions done, its time; in fades it in. */
static void lane(float y, const char *name, double share, Color fill, bool done, const char *time, Color time_colour, float in)
{
    const TalkKit *k = kit();
    kit_text(k->body, name, 32, y + 2, 32, kit_alpha(k->ink, in));
    DrawRectangleRec((Rectangle){ TRACK_X, y, TRACK_W, 44 }, kit_alpha(k->panel, in));
    DrawRectangleLinesEx((Rectangle){ TRACK_X - 1, y - 1, TRACK_W + 2, 46 }, 1, kit_alpha(k->rule, in));
    float w = (float)(TRACK_W * fmin(1, fmax(0, share)));
    if (w > 0) DrawRectangleRec((Rectangle){ TRACK_X, y, w, 44 }, fill);
    kit_text_right(k->mono, kit_count(floor(m.positions * fmin(1, fmax(0, share)))), 1396, y + 5, 34,
                   kit_alpha(k->ink, (done ? 1 : 0.85f) * in));
    if (time) kit_text(k->mono, time, 1416, y + 5, 34, time_colour);
}

static void race(double t)
{
    const TalkKit *k = kit();
    char line[240], a[32];
    float in = kit_ease(seg(t, 4.2, 5.0));
    if (!(in > 0)) return;
    kit_rule(32, 1568, 436, kit_alpha(k->rule, in));
    snprintf(line, sizeof line, "%s POSITIONS: THE FULL MOVE TREE BELOW %.0f POSITIONS FROM THE BOT'S OWN GAMES", kit_count(m.positions), m.entries);
    kit_label(line, 32, 448, kit_alpha(k->muted, in));
    double run = t - 5;
    double ours = run / m.tc;
    lane(490, "This engine, in C", ours, k->mint, ours >= 1, ours >= 1 ? seconds_text(m.tc, a, sizeof a) : NULL, k->ink, in);
    if (python_ok) {
        double theirs = run / m.tp;
        char name[64], elapsed[32];
        snprintf(name, sizeof name, "python-chess %s", chess_version);
        bool done = theirs >= 1;
        seconds_text(done ? m.tp : fmax(0, run), elapsed, sizeof elapsed);
        lane(554, name, theirs, k->alarm, done, run > 0 ? elapsed : NULL, done ? k->ink : k->muted, in);
        snprintf(line, sizeof line, "PURE PYTHON %s, THE SAME %s POSITIONS, ONE THREAD. IT MAKES AND GENERATES ONLY: IT HAS NO EVALUATION.",
                 python_version, kit_count(m.positions));
        kit_label(line, TRACK_X, 606, kit_alpha(k->muted, in));
    } else {
        kit_text(k->body, "python-chess", 32, 556, 32, kit_alpha(k->ink, in));
        kit_missing((Rectangle){ TRACK_X, 548, TRACK_W + 238, 82 }, "NOT MEASURED ON THIS MACHINE", "make engine_python");
    }
}

/* ---- the large digits and the foot ---- */

static void heroes(double t)
{
    const TalkKit *k = kit();
    char line[200], a[48];
    double end = 5 + m.tc;
    if (t < end) return;
    kit_rule(32, 1568, 644, k->rule);
    float count = kit_ease(seg(t, end + 0.2, end + 1.0));
    double pps = three_figures(m.positions / m.tc);
    if (count > 0) {
        engine_draw_digits(kit_count(three_figures(pps * count)), 32, 660, 168, k->mint);
        kit_text(k->body, "positions per second, one core", 36, 836, 40, kit_alpha(k->ink, count));
    }
    float scale = kit_ease(seg(t, end + 1.2, end + 1.5));
    if (python_ok && scale > 0) {
        ratio_text(m.tp / m.tc, a, sizeof a);
        float px = 168 * (0.85f + 0.15f * scale);
        engine_draw_digits(a, 1000, 660 + (168 - px) * 0.5f, px, kit_alpha(k->gold, scale));
        kit_text(k->body, "faster than python-chess", 1004, 836, 40, kit_alpha(k->ink, scale));
        char like[32];
        snprintf(line, sizeof line, "LIKE FOR LIKE (NO EVALUATION): %s", ratio_text(m.tp / m.moves_only, like, sizeof like));
        kit_label(line, 1004, 884, kit_alpha(k->muted, scale));
    }
    float foot = kit_ease(seg(t, end + 2.0, end + 2.4));
    if (foot > 0) {
        kit_rule(32, 1568, 916, kit_alpha(k->rule, foot));
        if (m.search_nps > 0) {             /* the bot a visitor plays, searching on its own */
            snprintf(line, sizeof line, "THE BOT'S SEARCH, DEPTH %.0f:  ", m.search_depth);
            kit_label(line, 32, 926, kit_alpha(k->muted, foot));
            snprintf(a, sizeof a, "%s NODES / S", kit_count(three_figures(m.search_nps)));
            kit_text(k->mono, a, 32 + kit_measure(k->mono, line, KIT_NOTE).x, 926, KIT_NOTE, kit_alpha(k->ink, foot));
        }
        if (m.perft_ok) {
            snprintf(line, sizeof line, "RULES CHECKED: 6 PUBLISHED PERFT POSITIONS, %s POSITIONS COUNTED, ALL MATCH", kit_count(m.perft_positions));
            kit_label(line, 32, 956, kit_alpha(k->mint, foot));
        }
    }
}

/* ---- the page ---- */

static void speed_draw(const TalkPageContext *ctx)
{
    double t = ctx->t > page_engine_speed.length ? page_engine_speed.length : ctx->t;
    header(t);
    calls(t);
    race(t);
    heroes(t);
}

TalkPage page_engine_speed = { .id = "engine_speed", .length = 20, .load = speed_load, .draw = speed_draw, .unload = speed_unload,
                               .needs = "engine_bench results: make engine_bench" };

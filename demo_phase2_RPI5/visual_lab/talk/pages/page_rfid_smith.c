/*
 * page_rfid_smith.c - the page of the slide rfid_smith, "Matching the antenna": a Smith chart that
 * builds itself, with the Bode plot of the same network beside it. The antenna appears at the rim;
 * each part of the real network then moves the point along the arc that part really makes (damping
 * resistors, parallel capacitors, series capacitors, antenna switch, EMC capacitors, EMC inductors)
 * until it ends beside the sheet's own target, 25 - j6 ohm. Then the network is swept from 11.56 to
 * 15.56 MHz, with the team's own Qucs simulation drawn under our model, the carrier and the two tag
 * sidebands marked (rf.md 2.9 with rf_check.md 4.1, 4.2, 4.4 and CONTRACT.md 5.19).
 *
 * Every number comes from the data file visual_lab/talk/data/rf_match.rfdata (make rf_data, from
 * visual_lab/rf/network.conf, the copper and the team's extracts); the claim strip and the line
 * under the headline were cut in the user's round 2 (2026-12-07). The right column lists every
 * part with its designators and the impedance after it. With the team's network-analyser sweep in the file the list has a U.FL row
 * between the series capacitors and the antenna switch (where the U.FL sits), and the chart adds the
 * MEASURED curve there (dots at the analyser's own frequencies) beside our model's COMPUTED curve at
 * the same point, and the measurement carried to the chip's pins through the switch and the EMC
 * filter by the model, beside the team's SIMULATED curve. All impedances are differential (between
 * the two sides), on a 50 ohm chart; the legend under the chart says which curve is which.
 *
 * Under the list sits the Bode plot (rf_bode_plot.c): the antenna current for one volt at the chip's
 * pins against frequency, measured, computed and simulated, each against its own peak, with the
 * carrier marked. The team folded the Bode slide into this one (round 1, 2026-12-06): it is the plot
 * only, still and complete from t = 0, without that slide's animation, cards or sentence. The picture
 * is a pure function of the slide's time: the times are rf_timeline.h's, shared with the second
 * display's schematic. Held, a ring breathes on the end point and every 8 s a dot runs the sweep.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_script.h"
#include "../talk_text.h"
#include "../../rf/rf_data.h"
#include "../../rf/rf_draw.h"
#include "../../rf/rf_match.h"
#include "../../rf/rf_timeline.h"
#include "rf_bode_plot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The chart, left (scene-local; rf.md 2.9, made smaller for the Bode plot: load() prints where node 7
 * and the target land). Its legend sits under it. */
#define CX 410.0f
#define CY 492.0f
#define RADIUS 330.0f
#define LENS_X 722.0f
#define LENS_Y 200.0f
#define LENS_R 54.0f
#define ZOOM 6.0f
#define LEGEND_X 60.0f
#define LEGEND_Y 872.0f
#define LEGEND_ROW 30.0f

/* The right column: the list of parts, then the Bode plot under it (nothing under 22 px). */
#define COL_X 796.0f
#define COL_W 756.0f
#define COL_RIGHT (COL_X + COL_W - 18)
#define PARTS_Y 112.0f
#define ROWS_Y 152.0f
#define ROW_TEAM 104.0f         /* the antenna's row when it also holds the team's two lines */
#define ROW_H 54.0f
#define UFL_ROW 38.0f           /* the U.FL's row in the list, after the series capacitors */
#define BODE_GAP 16.0f          /* between the list and the Bode plot's title */
#define BODE_BOTTOM 934.0f      /* the plot's lower edge; its frequency labels under it */

static const RfData *data;
static Vector2 loop_centre;                            /* the middle of our sweep's loop (load) */
/* The right column flows from the top; its heights depend on which records the file holds (load). */
static struct { float row_first, parts_h, bode_y; } column;
static RfBode bode;                                    /* the Bode plot's frame (load) */
static const Color disc = { 5, 16, 13, 255 };
#define LILAC RF_MEASURED   /* the measured curves (rf_draw.h) */
static Vector2 points[RF_DATA_POINTS];                 /* scratch for one curve at a time */

/* ---- the chart's geometry ---- */

static Vector2 at_gamma(double re, double im)
{
    return (Vector2){ CX + RADIUS * (float)re, CY - RADIUS * (float)im };
}

static Vector2 at_z(double r, double x)
{
    RfmComplex g = rfm_gamma((RfmComplex){ r, x }, data->z0);
    return at_gamma(g.re, g.im);
}

static Vector2 node_at(int i)
{
    return at_z(data->node[i].r_ohm, data->node[i].x_ohm);
}

/* A circle of the gamma plane, centre (u, 0) and radius rho, from the right-hand point round by
 * share part (clockwise on screen, as a resistance circle grows from the open-circuit point). */
static void gamma_circle(double u, double rho, float part, float thick, Color c)
{
    int n = 0;
    int pieces = (int)(64 * part + 0.5f);
    for (int i = 0; i <= pieces; i++) {
        double a = -6.283185307179586 * i / 64;
        points[n++] = at_gamma(u + rho * cos(a), rho * sin(a));
    }
    if (n >= 2) rf_curve(points, n, thick, c, false);
}

/* A constant-reactance arc (x in ohm), from the rim (r = 0) inwards by share part. */
static void reactance_arc(double x, float part, float thick, Color c)
{
    int n = 0;
    int pieces = (int)(32 * part + 0.5f);
    for (int i = 0; i <= pieces; i++) {
        double u = i / 32.0, r = u >= 1 ? 1e9 : pow(tan(1.5707963267948966 * u), 2) * data->z0;
        points[n++] = at_z(r, x);
    }
    if (n >= 2) rf_curve(points, n, thick, c, false);
}

/* ---- the grid: 10, 25, 50, 100, 250 ohm, and +-j the same ---- */

static const double grid_ohms[5] = { 10, 25, 50, 100, 250 };

static void draw_grid(double t)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    DrawCircleSector((Vector2){ CX, CY }, RADIUS, 0, 360, 128, disc);   /* 128 pieces: smooth at 390 px */
    for (int i = 0; i < 5; i++) {
        double r = grid_ohms[i] / data->z0;
        bool fifty = fabs(grid_ohms[i] - data->z0) < 1e-9;
        float part = kit_ease(kit_seg(t, 0.1 * i, 0.5));
        if (part > 0) gamma_circle(r / (1 + r), 1 / (1 + r), part, fifty ? 2.0f : 1.5f, kit_alpha(k->muted, fifty ? 0.75f : 0.42f));
    }
    for (int i = 0; i < 5; i++) {
        float part = kit_ease(kit_seg(t, 0.6 + 0.08 * i, 0.5));
        if (part <= 0) continue;
        reactance_arc(grid_ohms[i], part, 1.5f, kit_alpha(k->muted, 0.42f));
        reactance_arc(-grid_ohms[i], part, 1.5f, kit_alpha(k->muted, 0.42f));
    }
    DrawLineEx(at_gamma(-1, 0), at_gamma(1, 0), 1.5f, kit_alpha(k->muted, 0.6f));
    gamma_circle(0, 1, 1, 2.5f, kit_alpha(k->muted, 0.95f));        /* the rim */

    float labels = kit_seg(t, 1.0, 0.6);
    if (labels <= 0) return;
    char text[16];
    for (int i = 0; i < 5; i++) {
        double r = grid_ohms[i] / data->z0;
        Vector2 p = at_gamma((r - 1) / (r + 1), 0);
        snprintf(text, sizeof text, "%g", grid_ohms[i]);
        kit_text_right(f->mono, text, p.x - 5, p.y - 26, 22, kit_alpha(k->muted, labels));   /* above the axis */
        for (int s = -1; s <= 1; s += 2) {
            double x = s * grid_ohms[i] / data->z0;
            Vector2 q = at_gamma(1.075 * (x * x - 1) / (x * x + 1), 1.075 * 2 * x / (x * x + 1));
            snprintf(text, sizeof text, "%sj%g", s > 0 ? "+" : "-", grid_ohms[i]);
            kit_text_centered(f->mono, rf_units(text), q.x, q.y - 12, 22, kit_alpha(k->muted, labels));
        }
    }
    kit_text_centered(f->mono, "0", at_gamma(-1.05, 0).x - 6, CY - 12, 22, kit_alpha(k->muted, labels));
}

/* ---- the path ---- */

/* rf.md 2.9's places for the seven numbers, beside their nodes, for the design values. */
static const Vector2 label_offset[RF_DATA_NODES] = {
    { 30, -26 }, { -34, 22 }, { 38, 6 }, { -26, -34 }, { 34, -30 }, { -30, 34 }, { 42, -26 },
};
static Vector2 label_at[RF_DATA_NODES];     /* where each number sits for this file's values (load) */
static Rectangle carrier_text;              /* where "13.56 MHz" sits beside node 7's number (load) */

/* When the head of step i (1..6) travels, and how far it is: the 0.3 s of lighting, then the
 * travel, then 0.6 s for the mark to pop and the guide to fade. */
static float travel(double t, int i)
{
    double begin = rf_smith_begin[i], end = rf_smith_begin[i + 1];
    return kit_ease(kit_seg(t, begin + 0.3, end - begin - 0.9));
}

/* How far node i's mark has popped (0..1). */
static float popped(double t, int i)
{
    double at = i == 0 ? rf_smith_begin[0] : rf_smith_begin[i + 1] - 0.6;
    return kit_ease_out(kit_seg(t, at, 0.3));
}

/* The arc part i draws from node i-1 to node i, up to share along, into points; returns the count. */
static int arc(int i, float along)
{
    RfmComplex a = { data->node[i - 1].r_ohm, data->node[i - 1].x_ohm }, b = { data->node[i].r_ohm, data->node[i].x_ohm };
    int n = 0;
    for (int k = 0; k <= 32; k++) {
        RfmComplex z = rfm_step(a, b, data->node[i].across, along * k / 32.0);
        points[n++] = at_z(z.re, z.im);
    }
    return n;
}

/* The circle part i rides, whole, as a faint guide: constant resistance for a capacitor or an
 * inductor in series, constant reactance for a resistor, constant conductance for a part across. */
static void guide(int i, float alpha)
{
    if (alpha <= 0) return;
    Color c = kit_alpha(kit()->gold, 0.25f * alpha);
    const RfNode *from = &data->node[i - 1];
    if (data->node[i].across) {
        double m = from->r_ohm * from->r_ohm + from->x_ohm * from->x_ohm;
        double g = from->r_ohm / m * data->z0;                   /* conductance, normalised */
        gamma_circle(-g / (1 + g), 1 / (1 + g), 1, 2, c);
    } else if (i == 1 || i == 4) {                               /* R301 R305, the switch: resistors */
        reactance_arc(from->x_ohm, 1, 2, c);
    } else {
        double r = from->r_ohm / data->z0;
        gamma_circle(r / (1 + r), 1 / (1 + r), 1, 2, c);
    }
}

static void node_mark(int i, float pop, float expand)
{
    const TalkKit *k = kit();
    Vector2 p = node_at(i), o = label_at[i];
    if (expand > 0 && expand < 1)                                /* the antenna's one expanding ring */
        DrawRing(p, 8 + 30 * expand, 10 + 30 * expand, 0, 360, 48, kit_alpha(k->gold, 0.6f * (1 - expand)));
    DrawCircleV(p, 9 * pop, k->bg);
    DrawCircleV(p, 7 * pop, k->gold);
    if (pop < 0.5f) return;
    Vector2 ring = { p.x + o.x, p.y + o.y };
    float d = hypotf(o.x, o.y);
    if (d > 26) DrawLineEx((Vector2){ p.x + o.x * 9 / d, p.y + o.y * 9 / d }, (Vector2){ ring.x - o.x * 15 / d, ring.y - o.y * 15 / d },
                           1.5f, kit_alpha(k->gold, 0.7f));
    rf_ring_number(ring, i + 1, kit_alpha(k->gold, (pop - 0.5f) * 2), k->bg);
}

static void draw_path(double t)
{
    float along;
    int step = rf_smith_step(t, &along);
    if (step < 0) return;
    for (int i = 1; i <= step; i++) {
        float k = i < step ? 1 : travel(t, i);
        if (i == step) guide(i, kit_seg(t, rf_smith_begin[i], 0.3) * (1 - kit_seg(t, rf_smith_begin[i + 1] - 0.6, 0.6)));
        if (k <= 0) continue;
        int n = arc(i, k);
        rf_curve(points, n, 4, kit()->gold, true);
        if (i == step && k < 1) rf_head(points[n - 1], kit()->gold);
    }
    for (int i = 0; i <= step; i++) {
        float pop = popped(t, i);
        if (pop > 0) node_mark(i, pop, i == 0 ? kit_seg(t, rf_smith_begin[0], 0.8) : 0);
    }
}

/* ---- the lens: nodes 1 and 2 are 11 px apart at the rim, so a circle shows them six times larger ---- */

static void draw_lens(double t)
{
    float open = kit_seg(t, 2.2, 0.5);
    if (open <= 0) return;
    const TalkKit *k = kit();
    float r = LENS_R * kit_ease_out(open);
    Vector2 lens = { LENS_X, LENS_Y }, a = node_at(0), b = node_at(1);
    Vector2 mid = { (a.x + b.x) / 2, (a.y + b.y) / 2 };
    float dx = mid.x - lens.x, dy = mid.y - lens.y, dl = hypotf(dx, dy);
    DrawLineEx((Vector2){ lens.x + dx / dl * r, lens.y + dy / dl * r }, (Vector2){ mid.x - dx / dl * 22, mid.y - dy / dl * 22 },
               1.5f, kit_alpha(k->gold, 0.6f * open));
    DrawRing(mid, 16, 18, 0, 360, 48, kit_alpha(k->gold, 0.6f * open));
    DrawCircleV(lens, r, (Color){ 7, 22, 17, 255 });

    /* the rim through the lens: only the pieces inside the lens's circle */
    double a0 = atan2(-(mid.y - CY), mid.x - CX);
    int n = 0;
    for (int i = -160; i <= 160; i++) {       /* 0.0015 rad apart: 3.5 px in the lens */
        double angle = a0 + i * 0.0015;
        Vector2 w = { CX + RADIUS * (float)cos(angle), CY - RADIUS * (float)sin(angle) };
        Vector2 z = { lens.x + (w.x - mid.x) * ZOOM, lens.y + (w.y - mid.y) * ZOOM };
        if (hypotf(z.x - lens.x, z.y - lens.y) < r - 3) points[n++] = z;
        else if (n >= 2) break;
        else n = 0;
    }
    if (n >= 2) rf_curve(points, n, 2.5f, kit_alpha(k->muted, 0.95f), false);

    /* the first step, enlarged */
    float along;
    int step = rf_smith_step(t, &along);
    float part = step > 1 ? 1 : step == 1 ? travel(t, 1) : 0;
    Vector2 za = { lens.x + (a.x - mid.x) * ZOOM, lens.y + (a.y - mid.y) * ZOOM };
    Vector2 zb = { lens.x + (b.x - mid.x) * ZOOM, lens.y + (b.y - mid.y) * ZOOM };
    Vector2 head = { za.x + (zb.x - za.x) * part, za.y + (zb.y - za.y) * part };
    if (part > 0) {
        Vector2 line[2] = { za, head };
        rf_curve(line, 2, 4, k->gold, false);
    }
    float scale = kit_ease_out(open);
    DrawCircleV(za, 7 * scale, k->gold);
    if (part >= 1) DrawCircleV(zb, 7 * scale * popped(t, 1), k->gold);
    else if (part > 0) DrawCircleV(head, 6, WHITE);
    DrawRing(lens, r - 2, r, 0, 360, 64, k->gold);
    kit_text_centered(rf_fonts()->mono, rf_fonts()->signs ? "\xc3\x97" "6" : "x6", lens.x, lens.y - r - 30, 22, kit_alpha(k->gold, open));
}

/* ---- the target, the sweeps, the tolerance patch ---- */

/* A label on the chart: on a plate of the disc's own colour, so a grid line behind it breaks. */
static void chart_label(const char *text, float x, float y, float px, Color c, int align)
{
    const RfFonts *f = rf_fonts();
    Vector2 size = kit_measure(f->mono, text, px);
    float left = align < 0 ? x : align == 0 ? x - size.x / 2 : x - size.x;
    DrawRectangleRec((Rectangle){ left - 4, y - 1, size.x + 8, px + 2 }, disc);
    kit_text(f->mono, text, left, y, px, c);
}


static void draw_target(double t)
{
    float k = kit_seg(t, RF_SMITH_TARGET, 0.5);
    if (k <= 0) return;
    const TalkKit *kk = kit();
    Vector2 q = at_z(data->target_r, data->target_x);
    DrawRing(q, 19, 22, -90, -90 + 360 * kit_ease(k), 48, kk->mint);
    Color tick = kit_alpha(kk->mint, k);
    DrawLineEx((Vector2){ q.x - 32, q.y }, (Vector2){ q.x - 22, q.y }, 2, tick);
    DrawLineEx((Vector2){ q.x + 22, q.y }, (Vector2){ q.x + 32, q.y }, 2, tick);
    DrawLineEx((Vector2){ q.x, q.y - 32 }, (Vector2){ q.x, q.y - 22 }, 2, tick);
    DrawLineEx((Vector2){ q.x, q.y + 22 }, (Vector2){ q.x, q.y + 32 }, 2, tick);
}

/* The target's name, drawn before the curves so its plate never covers them. */
static void draw_target_label(double t)
{
    float k = kit_seg(t, RF_SMITH_TARGET, 0.5);
    if (k <= 0) return;
    Vector2 q = at_z(data->target_r, data->target_x);
    chart_label("TARGET", q.x - 40, q.y - 12, 24, kit_alpha(kit()->mint, k), 1);
}

/* How much of the sweep (0..1) is drawn at t; its frequency then. */
static float sweep_share(double t)
{
    return kit_seg(t, RF_SMITH_SWEEP, RF_SMITH_SWEEP_SECONDS);
}

static double sweep_hz(float share)
{
    return data->sweep[0].hz + share * (data->sweep[data->samples - 1].hz - data->sweep[0].hz);
}

/* The team's simulated curve (its S[1,1] as an impedance), up to frequency hz: 2 px ink, no glow,
 * under ours; a square at its own 13.56 MHz point (the file's Zrtoz) once the sweep has passed it. */
static void draw_team(double hz)
{
    if (!data->team || data->team_zs < 2) return;
    int n = 0;
    for (int i = 0; i < data->team_zs && data->team_z[i].hz <= hz; i++) points[n++] = at_z(data->team_z[i].r_ohm, data->team_z[i].x_ohm);
    if (n >= 2) rf_curve(points, n, 2, kit()->ink, false);
    if (hz >= data->carrier_hz) {
        Vector2 q = at_z(data->team_zin_r, data->team_zin_x);
        DrawRectangleRec((Rectangle){ q.x - 9, q.y - 9, 18, 18 }, kit()->bg);
        DrawRectangleRec((Rectangle){ q.x - 7, q.y - 7, 14, 14 }, kit()->ink);
    }
}

static void diamond(Vector2 q, float r, Color c)
{
    DrawPoly(q, 4, r + 3, 0, kit()->bg);
    DrawPoly(q, 4, r, 0, c);
}

/* Our model at the U.FL (the impedance after the series capacitors), up to hz: 2 px cyan, no glow. */
static void draw_model_ufl(double hz)
{
    if (!data->ufl) return;   /* drawn beside the measurement only */
    int n = 0;
    for (int i = 0; i < data->ufl_models && data->ufl_model[i].hz <= hz; i++)
        points[n++] = at_z(data->ufl_model[i].r_ohm, data->ufl_model[i].x_ohm);
    if (n >= 2) rf_curve(points, n, 2, kit_alpha(kit()->cyan, 0.85f), false);
}

/* The team's measurement up to hz: at the U.FL a 3 px line through a dot at each of the analyser's
 * frequencies; carried to the chip's pins a 2 px line. */
static void draw_measured(double hz)
{
    if (!data->ufl) return;
    int n = 0;
    for (int i = 0; i < data->meas_points && data->meas[i].hz <= hz; i++)
        points[n++] = at_z(data->meas[i].chip_r_ohm, data->meas[i].chip_x_ohm);
    if (n >= 2) rf_curve(points, n, 2, kit_alpha(LILAC, 0.8f), false);
    n = 0;
    for (int i = 0; i < data->meas_points && data->meas[i].hz <= hz; i++) points[n++] = at_z(data->meas[i].r_ohm, data->meas[i].x_ohm);
    if (n >= 2) rf_curve(points, n, 3, LILAC, false);
    for (int i = 0; i < n; i++) DrawCircleV(points[i], 3.5f, LILAC);
}

/* The measurement at 13.56 MHz, once the path has reached the U.FL: a lilac diamond at the U.FL
 * beside node 4, labelled, and (with the sweep) a lilac diamond where it lands at the chip. */
static void draw_measured_marks(double t, double hz)
{
    if (!data->ufl || data->ufl_node < 0) return;
    float a = popped(t, data->ufl_node);
    if (a <= 0) return;
    Vector2 q = at_z(data->ufl_meas_r, data->ufl_meas_x);
    diamond(q, 9 * a, LILAC);
    chart_label("MEASURED AT THE U.FL", q.x + 18, q.y - 12, 22, kit_alpha(LILAC, a), -1);
    if (hz >= data->carrier_hz) diamond(at_z(data->ufl_chip_r, data->ufl_chip_x), 8, LILAC);
}

static void draw_sweep(double t, double idle)
{
    float share = sweep_share(t);
    if (share <= 0) return;
    const TalkKit *k = kit();
    double hz = sweep_hz(share);
    draw_team(hz);
    draw_model_ufl(hz);
    draw_measured(hz);

    /* ours: every 4th sample (201 points), up to the head */
    int n = 0;
    for (int i = 0; i < data->samples && data->sweep[i].hz <= hz; i += 4) points[n++] = at_z(data->sweep[i].r_ohm, data->sweep[i].x_ohm);
    RfSample head;
    if (rf_data_at(data, hz, &head)) points[n++] = at_z(head.r_ohm, head.x_ohm);
    if (n >= 2) rf_curve(points, n, 3, k->cyan, true);

    /* the two sidebands drop as the head passes them */
    char text[32];
    for (int side = -1; side <= 1; side += 2) {
        double at = data->carrier_hz + side * data->subcarrier_hz;
        RfSample s;
        if (hz < at || !rf_data_at(data, at, &s)) continue;
        Vector2 q = at_z(s.r_ohm, s.x_ohm);
        diamond(q, 8, k->cyan);
        snprintf(text, sizeof text, "%.2f MHz", at / 1e6);
        if (side < 0) chart_label(text, q.x - 46, q.y + 16, 22, k->cyan, 1);   /* outside both loops */
        else chart_label(text, q.x - 10, q.y + 22, 22, k->cyan, -1);
    }
    if (hz >= data->carrier_hz) {                                 /* right of node 7's number */
        Vector2 q = node_at(6);
        snprintf(text, sizeof text, "%.2f MHz", data->carrier_hz / 1e6);
        chart_label(text, carrier_text.x, carrier_text.y, 22, k->gold, -1);
        (void)q;
    }
    if (share < 1) {   /* the head carries its frequency, half way to the loop's middle */
        Vector2 h = points[n - 1];
        rf_head(h, k->cyan);
        snprintf(text, sizeof text, "%.2f MHz", hz / 1e6);
        chart_label(text, (h.x + loop_centre.x) / 2, (h.y + loop_centre.y) / 2 - 12, 24, k->cyan, 0);
        return;
    }
    /* held: every 8 s a dot runs the loop in 3 s (the Bode page's scan line in step) */
    double cycle = fmod(idle, RF_IDLE_PERIOD);
    if (cycle < RF_IDLE_RUN) {
        RfSample s;
        if (rf_data_at(data, sweep_hz((float)(cycle / RF_IDLE_RUN)), &s)) rf_head(at_z(s.r_ohm, s.x_ohm), k->cyan);
    }
}

/* The input with the capacitors at their +-1 pF corners: a closed outline, filled. */
static void draw_tolerance(double t)
{
    float k = kit_seg(t, RF_SMITH_SETTLE, 0.8);
    if (k <= 0 || data->outline_points < 3) return;
    Color fill = kit_alpha(kit()->gold, 0.22f * k), edge = kit_alpha(kit()->gold, 0.7f * k);
    Vector2 centre = node_at(6);
    int n = data->outline_points;
    for (int i = 0; i < n; i++) {
        Vector2 a = at_z(data->outline[i][0], data->outline[i][1]);
        Vector2 b = at_z(data->outline[(i + 1) % n][0], data->outline[(i + 1) % n][1]);
        float cross = (a.x - centre.x) * (b.y - centre.y) - (a.y - centre.y) * (b.x - centre.x);
        if (cross > 0) DrawTriangle(centre, a, b, fill);          /* raylib's front face, y down */
        else DrawTriangle(centre, b, a, fill);
        DrawLineEx(a, b, 1.5f, edge);
    }
}

/* ---- the right column ---- */

/* The antenna's row names the team's values when the charts use them (not the copper's coil). */
static bool team_antenna(void)
{
    return data->team_x_ohm > 0 && !(data->antenna_copper > 0);
}

static float row_top(int i)
{
    float y = ROWS_Y + (i == 0 ? 0 : column.row_first + (i - 1) * ROW_H);
    if (data->ufl_node >= 0 && i > data->ufl_node) y += UFL_ROW;
    return y;
}

/* The U.FL's row, under the series capacitors: where the team's analyser was connected, and what it
 * measured there at 13.56 MHz, beside the model's number on the row above. */
static void draw_ufl_row(double t)
{
    if (data->ufl_node < 0) return;
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    float y = row_top(data->ufl_node) + ROW_H;
    float shown = popped(t, data->ufl_node);
    kit_rule(COL_X + 18, COL_X + COL_W - 18, y - 4, k->rule);
    Color mark = data->ufl ? LILAC : k->muted;
    DrawRing((Vector2){ COL_X + 36, y + 13 }, 7, 10, 0, 360, 32, mark);   /* the connector, end on */
    DrawCircleV((Vector2){ COL_X + 36, y + 13 }, 3, mark);
    kit_text(f->mono, data->ufl ? "U.FL: MEASURED HERE" : "U.FL: THE MEASURING POINT", COL_X + 62, y + 1, 24, mark);
    if (data->ufl && shown > 0)
        kit_text_right(f->mono, rf_impedance(data->ufl_meas_r, data->ufl_meas_x, 1, false), COL_RIGHT, y, 26, kit_alpha(LILAC, shown));
}

static void draw_parts(double t)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    Rectangle card = { COL_X, PARTS_Y, COL_W, column.parts_h };
    rf_card(card, k->gold);
    kit_text(f->mono, "FROM THE ANTENNA TO THE CHIP", COL_X + 22, PARTS_Y + 10, 22, k->muted);
    const char *ohm = rf_units("ohm");   /* every impedance here is between the two sides */
    kit_text_right(f->mono, ohm, COL_RIGHT, PARTS_Y + 10, 22, k->muted);
    kit_text_right(f->mono, "DIFFERENTIAL", COL_RIGHT - kit_measure(f->mono, ohm, 22).x - 12, PARTS_Y + 10, 22, k->muted);
    float along;
    int step = rf_smith_step(t, &along);
    char line[96];
    draw_ufl_row(t);
    for (int i = 0; i < RF_DATA_NODES; i++) {
        float y = row_top(i), h = i == 0 ? column.row_first : ROW_H;
        bool reached = i <= step, now = i == step && t < rf_smith_begin[7];
        float shown = reached ? popped(t, i) : 0;
        if (now) DrawRectangleRec((Rectangle){ COL_X + 4, y - 4, COL_W - 5, h }, kit_alpha(k->gold, 0.10f));
        if (i) kit_rule(COL_X + 18, COL_X + COL_W - 18, y - 4, k->rule);
        Color mark = reached ? k->gold : kit_alpha(k->muted, 0.75f);
        rf_ring_number((Vector2){ COL_X + 36, y + 19 }, i + 1, mark, k->panel);
        kit_text(f->body, data->node[i].name, COL_X + 62, y + 2, 26, reached ? (now ? k->gold : k->ink) : kit_alpha(k->muted, 0.75f));
        snprintf(line, sizeof line, "%s  %s", data->node[i].value, data->node[i].parts);
        kit_text(f->mono, rf_units(line), COL_X + 62, y + 29, 22, reached ? k->muted : kit_alpha(k->muted, 0.6f));
        if (shown > 0) {
            kit_text_right(f->mono, rf_impedance(data->node[i].r_ohm, data->node[i].x_ohm, 1, false), COL_RIGHT, y + 2, 26,
                           kit_alpha(now ? k->gold : k->ink, shown));
            if (i == 1) {   /* X / R before and after: what the damping resistors do to the coil's Q */
                snprintf(line, sizeof line, "Q %.0f -> %.0f", data->node[0].x_ohm / data->node[0].r_ohm,
                         data->node[1].x_ohm / data->node[1].r_ohm);
                kit_text_right(f->mono, rf_units(line), COL_RIGHT, y + 29, 22, kit_alpha(k->gold, shown));
            }
            if (i == RF_DATA_NODES - 1 && data->ufl) {   /* at the chip: the measurement carried there, under ours */
                snprintf(line, sizeof line, "MEASURED %s", rf_impedance(data->ufl_chip_r, data->ufl_chip_x, 1, false));
                kit_text_right(f->mono, line, COL_RIGHT, y + 29, 22, kit_alpha(LILAC, shown));
            }
        }
        if (i == 0 && team_antenna()) {   /* the team's values: their work sheet's "Ansys Converter" (5.19) */
            Color c = reached ? k->muted : kit_alpha(k->muted, 0.6f);
            kit_text(f->mono, "ANTENNA: THE TEAM'S ANSYS VALUES AT 13.56 MHz", COL_X + 62, y + 54, 22, c);
            snprintf(line, sizeof line, "%g ohm REACTANCE, %g ohm, SELF-RESONANT %.1f MHz", data->team_x_ohm, data->team_r_ohm,
                     data->team_srf_hz / 1e6);
            kit_text(f->mono, rf_units(line), COL_X + 62, y + 78, 22, c);
        }
    }
}

/* The legend with the measurement: what each curve is and where it is seen, one line each. */
static void legend_measured(float a)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    struct { Color c; float thick; bool dots; const char *text; } entries[6] = {
        { LILAC, 3, true, "MEASURED, U.FL" },
        { k->cyan, 2, false, "COMPUTED, U.FL" },
        { LILAC, 2, false, "MEASURED, AT CHIP" },
        { k->cyan, 3, false, "COMPUTED, AT CHIP" },
        { k->ink, 2, false, "SIMULATED, AT CHIP" },
        { k->gold, 4, false, "PATH AT 13.56 MHz" },
    };
    for (int i = 0; i < 6; i++) {
        if (i == 4 && !data->team) continue;
        float x = LEGEND_X + (i % 2) * 356, y = LEGEND_Y + (i / 2) * LEGEND_ROW;
        Color c = kit_alpha(entries[i].c, a);
        DrawLineEx((Vector2){ x, y + 12 }, (Vector2){ x + 30, y + 12 }, entries[i].thick, c);
        if (entries[i].dots) {
            DrawCircleV((Vector2){ x + 4, y + 12 }, 3.5f, c);
            DrawCircleV((Vector2){ x + 26, y + 12 }, 3.5f, c);
        }
        kit_text(f->mono, rf_units(entries[i].text), x + 40, y, 22, kit_alpha(k->ink, a));
    }
}

static void draw_notes(double t)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    if (data->trims[0][0] && !data->ufl) {   /* with the measurement the list's values say it; else under the legend */
        kit_text(f->mono, data->trims[0], LEGEND_X, LEGEND_Y + 2 * LEGEND_ROW - 6, 22, k->muted);
        kit_text(f->mono, rf_units(data->trims[1]), LEGEND_X, LEGEND_Y + 2 * LEGEND_ROW + 16, 22, k->muted);
    }
    float a = kit_seg(t, RF_SMITH_SETTLE, 0.8);
    if (a <= 0) return;
    if (data->ufl) {
        legend_measured(a);
        return;
    }
    float x = LEGEND_X, y = LEGEND_Y;
    struct { Color c; float thick; const char *text; bool square; } entries[4] = {
        { k->gold, 4, "13.56 MHz", false },
        { k->cyan, 3, "11.56 to 15.56 MHz", false },
        { k->ink, 2, "the team's simulation", false },
        { k->gold, 0, "+-1 pF", true },
    };
    for (int i = 0; i < 4; i++) {
        if (i == 2 && !data->team) continue;
        if (i == 2 || (i == 3 && !data->team)) { x = LEGEND_X; y = LEGEND_Y + LEGEND_ROW; }
        if (i == 3 && data->team) x += 24;
        Color c = kit_alpha(entries[i].c, a);
        if (entries[i].square) {
            DrawRectangleRec((Rectangle){ x, y + 3, 24, 20 }, kit_alpha(k->gold, 0.30f * a));
            DrawRectangleLinesEx((Rectangle){ x, y + 3, 24, 20 }, 1.5f, kit_alpha(k->gold, 0.6f * a));
        } else {
            DrawLineEx((Vector2){ x, y + 13 }, (Vector2){ x + 30, y + 13 }, entries[i].thick, c);
        }
        const char *text = rf_units(entries[i].text);
        kit_text(f->body, text, x + 40, y, 24, kit_alpha(k->ink, a));
        x += 40 + kit_measure(f->body, text, 24).x + 28;
    }
}

/* ---- the Bode plot, under the list ---- */

/* Its legend, right-aligned on the title's line: one word a curve, in the curves' own colours and
 * strokes (the measured one with its dots). */
static void bode_legend(float y)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    struct { Color c; float thick; bool dots, shown; const char *text; } entries[3] = {
        { LILAC, 3, true, data->ufl, "MEASURED" },
        { k->cyan, 4, false, true, "COMPUTED" },
        { k->ink, 2, false, data->team, "SIMULATED" },
    };
    float x = COL_X + COL_W;
    for (int i = 2; i >= 0; i--) {
        if (!entries[i].shown) continue;
        x -= kit_measure(f->mono, entries[i].text, 22).x;
        kit_text(f->mono, entries[i].text, x, y, 22, k->ink);
        x -= 40;
        DrawLineEx((Vector2){ x, y + 12 }, (Vector2){ x + 30, y + 12 }, entries[i].thick, entries[i].c);
        if (entries[i].dots) {
            DrawCircleV((Vector2){ x + 4, y + 12 }, 3.5f, entries[i].c);
            DrawCircleV((Vector2){ x + 26, y + 12 }, 3.5f, entries[i].c);
        }
        x -= 28;
    }
}

/* The plot itself, still and whole from t = 0: the grid, the carrier, the team's curve under ours,
 * the measured one on top. */
static void draw_bode(void)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    float y = column.bode_y;
    kit_text(f->mono, "ANTENNA CURRENT", COL_X, y, 24, k->ink);
    bode_legend(y + 1);
    kit_text(f->mono, data->ufl || data->team ? "dB, EACH CURVE AGAINST ITS OWN PEAK" : "dB, AGAINST ITS PEAK", COL_X, y + 32, 22,
             k->muted);
    rf_bode_grid(&bode, data, 1);
    float xc = rf_bode_x(&bode, data, data->carrier_hz);
    DrawLineEx((Vector2){ xc, bode.mag.y }, (Vector2){ xc, bode.mag.y + bode.mag.height }, 2, kit_alpha(k->gold, 0.55f));
    char text[32];
    snprintf(text, sizeof text, "%.2f MHz", data->carrier_hz / 1e6);
    chart_label(text, xc + 10, bode.mag.y + 6, 22, k->gold, -1);   /* right of the line: every curve is lower there */
    double top_hz = data->sweep[data->samples - 1].hz;
    rf_bode_team(&bode, data, top_hz);
    rf_bode_model(&bode, data, top_hz, false);
    rf_bode_measured(&bode, data, top_hz);
    kit_text_right(f->mono, "MHz", bode.mag.x + bode.mag.width, bode.mag.y + bode.mag.height + 6, 22, k->muted);
}

/* The lowest point, in dB against its own peak, of any curve the plot draws (a point with no current
 * left out; never below -60 dB): the plot reaches down to the next multiple of 6 dB below it, so no
 * curve is ever cut off at the bottom. */
static double lower(double lowest, double db)
{
    return isfinite(db) ? fmin(lowest, db) : lowest;
}

static double bode_lowest_db(void)
{
    double lowest = 0;
    for (int i = 0; i < data->samples; i += 4) lowest = lower(lowest, rf_bode_db(data, data->sweep[i].ma_per_v));
    for (int i = 0; data->ufl && i < data->meas_points; i++) lowest = lower(lowest, rf_bode_db_measured(data, data->meas[i].ma_per_v));
    for (int i = 0; data->team && i < data->team_ts; i++) lowest = lower(lowest, data->team_t[i].db);
    return fmax(lowest, -60);
}

/* ---- where the numbers go ---- */

/* Everything a number or a label must keep clear of: the path, both sweeps, the nodes, the target. */
#define OBSTACLES 1200
static Vector2 obstacle[OBSTACLES];
static int obstacles;

static void avoid(Vector2 p)
{
    if (obstacles < OBSTACLES) obstacle[obstacles++] = p;
}

static void avoid_ring(Vector2 c, float r)
{
    for (int k = 0; k < 12; k++) avoid((Vector2){ c.x + r * cosf(k * 0.5235988f), c.y + r * sinf(k * 0.5235988f) });
}

static float clearance(Vector2 p)
{
    float best = 1e9f;
    for (int i = 0; i < obstacles; i++) best = fminf(best, hypotf(p.x - obstacle[i].x, p.y - obstacle[i].y));
    return best;
}

/* How many obstacles fall inside a rectangle grown by 4 px. */
static int hits(Rectangle r)
{
    int n = 0;
    for (int i = 0; i < obstacles; i++)
        n += obstacle[i].x > r.x - 4 && obstacle[i].x < r.x + r.width + 4 && obstacle[i].y > r.y - 4 && obstacle[i].y < r.y + r.height + 4;
    return n;
}

/* Each number keeps rf.md 2.9's place when that place is clear (it is, for the design values); with
 * other values (a switch in network.conf) a number that would sit on a curve, the target or another
 * number moves to the clearest of sixteen places round its node. "13.56 MHz" goes right of node 7's
 * number, else left, above or below it, whichever is clear. */
static void place_labels(void)
{
    obstacles = 0;
    for (int i = 1; i < RF_DATA_NODES; i++) {
        int n = arc(i, 1);
        for (int k = 0; k < n; k++) avoid(points[k]);
    }
    for (int i = 0; i < data->samples; i += 4) avoid(at_z(data->sweep[i].r_ohm, data->sweep[i].x_ohm));
    for (int i = 0; data->team && i < data->team_zs; i++) avoid(at_z(data->team_z[i].r_ohm, data->team_z[i].x_ohm));
    for (int i = 0; data->ufl && i < data->ufl_models; i++) avoid(at_z(data->ufl_model[i].r_ohm, data->ufl_model[i].x_ohm));
    for (int i = 0; data->ufl && i < data->meas_points; i++) {
        avoid(at_z(data->meas[i].r_ohm, data->meas[i].x_ohm));
        avoid(at_z(data->meas[i].chip_r_ohm, data->meas[i].chip_x_ohm));
    }
    avoid_ring(at_z(data->target_r, data->target_x), 26);
    for (int i = 0; i < RF_DATA_NODES; i++) avoid(node_at(i));
    for (int i = 0; i < RF_DATA_NODES; i++) {
        Vector2 p = node_at(i), best = label_offset[i];
        if (clearance((Vector2){ p.x + best.x, p.y + best.y }) < 16) {
            float most = -1;
            for (int k = 0; k < 16; k++) {
                Vector2 o = { 40 * cosf(k * 0.3926991f), 40 * sinf(k * 0.3926991f) };
                float c = clearance((Vector2){ p.x + o.x, p.y + o.y });
                if (c > most) {
                    most = c;
                    best = o;
                }
            }
        }
        label_at[i] = best;
        avoid_ring((Vector2){ p.x + best.x, p.y + best.y }, 15);
    }
    /* the grid's resistance labels above the axis are in the way too */
    for (int i = 0; i < 5; i++) {
        double r = grid_ohms[i] / data->z0;
        Vector2 q = at_gamma((r - 1) / (r + 1), 0);
        for (float x = q.x - 40; x <= q.x - 4; x += 6) avoid((Vector2){ x, q.y - 15 });
    }
    /* "13.56 MHz" at the height of node 7's number, right of it, moved right past anything in the
     * way (with the design values, past the EMC capacitors' arc); else left, above or below it */
    Vector2 ring = { node_at(6).x + label_at[6].x, node_at(6).y + label_at[6].y };
    float w = kit_measure(rf_fonts()->mono, "13.56 MHz", 22).x;
    carrier_text = (Rectangle){ ring.x + 22, ring.y - 11, w, 22 };
    for (float dx = 0; dx <= 120 && hits(carrier_text) > 0; dx += 4) carrier_text.x = ring.x + 22 + dx;
    if (hits(carrier_text) == 0) return;
    Rectangle tries[3] = { { ring.x - 22 - w, ring.y - 11, w, 22 }, { ring.x - w / 2, ring.y - 45, w, 22 },
                           { ring.x - w / 2, ring.y + 23, w, 22 } };
    int fewest = hits(carrier_text);
    for (int k = 0; k < 3 && fewest > 0; k++)
        if (hits(tries[k]) < fewest) {
            fewest = hits(tries[k]);
            carrier_text = tries[k];
        }
}

/* ---- the page ---- */

static bool load(void)
{
    data = rf_shared_data();
    if (!data) return false;
    rf_draw_load();
    /* the loop's middle: the mean of the sweep's points between the two sidebands */
    double x = 0, y = 0;
    int n = 0;
    for (int i = 0; i < data->samples; i++) {
        if (fabs(data->sweep[i].hz - data->carrier_hz) > data->subcarrier_hz) continue;
        Vector2 p = at_z(data->sweep[i].r_ohm, data->sweep[i].x_ohm);
        x += p.x;
        y += p.y;
        n++;
    }
    loop_centre = n ? (Vector2){ (float)(x / n), (float)(y / n) } : (Vector2){ CX, CY };
    /* the right column: the antenna's row is taller with the team's values; the Bode plot takes what
     * the list leaves: its title and its dB line, then the plot down to BODE_BOTTOM, magnitude only
     * (phase does not fit at a legible size beside the chart) */
    column.row_first = team_antenna() ? ROW_TEAM : ROW_H;
    column.parts_h = (ROWS_Y - PARTS_Y) + column.row_first + (RF_DATA_NODES - 1) * ROW_H + (data->ufl_node >= 0 ? UFL_ROW : 0) + 6;
    column.bode_y = PARTS_Y + column.parts_h + BODE_GAP;
    float plot_y = column.bode_y + 64;
    double lowest = bode_lowest_db();
    bode = (RfBode){
        .mag = { COL_X + 56, plot_y, COL_W - 56, BODE_BOTTOM - plot_y },
        .db_top = 3, .db_bottom = fmin(-12, 6 * floor(lowest / 6 - 1e-9)), .db_first = 0, .db_step = 6,
        .mhz_first = 12.0, .mhz_last = 15.5, .mhz_step = 0.5, .label_mhz = 1.0, .mhz_format = "%.0f", .px = 22,
    };
    place_labels();
    /* where the end points land on the page */
    Vector2 end = node_at(6), target = at_z(data->target_r, data->target_x);
    Vector2 team = data->team ? at_z(data->team_zin_r, data->team_zin_x) : (Vector2){ 0, 0 };
    printf("Talk: rfid_smith: node 7 at (%.1f, %.1f), target at (%.1f, %.1f), team's mark at (%.1f, %.1f)%s\n", end.x, end.y,
           target.x, target.y, team.x, team.y, data->team ? "" : " (no team records)");
    if (data->ufl) {
        Vector2 m = at_z(data->ufl_meas_r, data->ufl_meas_x), u = node_at(data->ufl_node);
        printf("Talk: rfid_smith: U.FL after node %d: computed (%.1f, %.1f), measured (%.1f, %.1f), %d measured points\n",
               data->ufl_node + 1, u.x, u.y, m.x, m.y, data->meas_points);
    }
    printf("Talk: rfid_smith: Bode plot {%.0f, %.0f, %.0f, %.0f}, %+.0f to %.0f dB (the lowest curve point %.1f dB), carrier x %.1f\n",
           bode.mag.x, bode.mag.y, bode.mag.width, bode.mag.height, bode.db_top, bode.db_bottom, lowest,
           rf_bode_x(&bode, data, data->carrier_hz));
    return true;
}

static void unload(void)
{
    if (data) rf_draw_unload();
    data = NULL;
}

static void draw(const TalkPageContext *ctx)
{
    if (!data) return;
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    /* a capture (or a scripted run) is the same every time: its idle clock is the slide's, stopped at the end */
    bool still = ctx->preview || talk_script_running();
    double t = ctx->t, idle = still ? fmin(ctx->t, RF_SMITH_SECONDS) : ctx->idle;

    kit_text(f->body, talk_text_or("rfid_smith.headline", "MATCHING THE ANTENNA TO THE READER"), 48, 24, 44, k->ink);

    draw_grid(t);
    draw_target_label(t);
    draw_sweep(t, idle);
    draw_tolerance(t);          /* over the sweep: a thin patch, and the sweep's glow would hide it */
    draw_path(t);
    draw_measured_marks(t, sweep_hz(sweep_share(t)));
    draw_target(t);
    if (t >= RF_SMITH_SETTLE) {   /* held: a ring breathes on the end point */
        float b = 0.5f + 0.5f * sinf((float)(idle * 6.283185307179586 / 2.4));
        DrawRing(node_at(6), 12 + 5 * b, 13.5f + 5 * b, 0, 360, 48, kit_alpha(k->gold, 0.8f - 0.5f * b));
    }
    draw_lens(t);
    draw_parts(t);
    draw_bode();
    draw_notes(t);
}

const TalkPage page_rfid_smith = {
    .id = "rfid_smith",
    .length = RF_SMITH_SECONDS,
    .load = load,
    .draw = draw,
    .unload = unload,
    .needs = "visual_lab/talk/data/rf_match.rfdata (make rf_data)",
};

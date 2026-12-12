/*
 * rf_schematic.c - the matching network as a schematic on the second display (rf_schematic.h).
 *
 * Both halves of the balanced network, on two rails at 27 % and 76 % of the panel's height, from
 * the reader chip on the left to the coil on the right (rf.md 2.2 and 2.11): the EMC inductors
 * L700/L701, the EMC capacitors C700/C703 to ground, the antenna switch Q300/Q302, the U.FL where
 * the team measured, the series capacitors C300/C307, the parallel capacitors C301/C304 to ground,
 * the damping resistors R301/R305 and the coil ANT300 drawn from the data file's own spiral. The
 * x places are rf.md's for a 992 px panel, scaled to the panel given. A wire takes the colour of
 * the part on its antenna side, so the lit part of the network grows from the coil toward the chip
 * as the Smith page's path does. Everything is drawn through the kit (fast lines on the Pi 3B+).
 */
#include "rf_schematic.h"
#include "../talk/talk_kit.h"

#include <math.h>
#include <stdio.h>

#define WIRE 2.5f
#define DESIGNATOR_PX 18.0f

/* rf.md 2.11's x places in a 992 px panel. */
enum { X_CHIP_L = 24, X_CHIP_R = 146, X_L = 210, X_EMC_C = 292, X_SWITCH = 382, X_UFL = 430, X_SERIES = 478,
       X_PARALLEL = 566, X_R = 664, X_COIL = 790 };

static const int node_x[7] = { X_COIL + 20, X_R, X_PARALLEL, X_SERIES, X_SWITCH, X_EMC_C, X_L };

typedef struct { float x0, sx, top, bottom, middle; int lit, only; float pulse; } Sheet;

static float at_x(const Sheet *s, float x) { return s->x0 + x * s->sx; }

static Color part_colour(const Sheet *s, int node)
{
    const TalkKit *k = kit();
    if (node == s->only) return kit_mix(k->muted, k->gold, s->pulse);
    return node <= s->lit ? k->gold : k->muted;
}

static void line(Vector2 a, Vector2 b, float thick, Color c)
{
    Vector2 p[2] = { a, b };
    kit_polyline(p, 2, thick, c, 1);
}

static void wire(float x1, float x2, float y, Color c) { line((Vector2){ x1, y }, (Vector2){ x2, y }, WIRE, c); }
static void drop(float x, float y1, float y2, Color c) { line((Vector2){ x, y1 }, (Vector2){ x, y2 }, WIRE, c); }

static void ring(Vector2 centre, float radius, float thick, Color c)
{
    Vector2 p[25];
    for (int i = 0; i < 25; i++)
        p[i] = (Vector2){ centre.x + radius * cosf(i * 0.2617994f), centre.y + radius * sinf(i * 0.2617994f) };
    kit_polyline(p, 25, thick, c, 1);
}

static void dot(Vector2 centre, float radius, Color c)
{
    kit_pulse(&centre, 1, 0, radius, c);
}

/* An inductor on a rail: four half circles, 60 px, bulging away from the other rail. */
static void inductor(float x, float y, float away, Color c)
{
    Vector2 p[4 * 8 + 1];
    int n = 0;
    for (int bump = 0; bump < 4; bump++)
        for (int i = (bump ? 1 : 0); i <= 8; i++) {
            float a = 3.14159265f * i / 8, cx = x - 30 + 7.5f + 15 * bump;
            p[n++] = (Vector2){ cx - 7.5f * cosf(a), y + away * 7.5f * sinf(a) };
        }
    kit_polyline(p, n, WIRE, c, 1);
}

/* A capacitor in series on a rail: two plates 8 px apart, 28 px tall. */
static void series_cap(float x, float y, Color c)
{
    line((Vector2){ x - 4, y - 14 }, (Vector2){ x - 4, y + 14 }, 3, c);
    line((Vector2){ x + 4, y - 14 }, (Vector2){ x + 4, y + 14 }, 3, c);
}

/* A capacitor from each rail to the ground between them, and the ground symbol on its right. */
static void shunt_caps(const Sheet *s, float x, Color c)
{
    for (int side = -1; side <= 1; side += 2) {
        float rail = side < 0 ? s->top : s->bottom, plate = s->middle + side * 22, other = s->middle + side * 14;
        drop(x, rail, plate, c);
        line((Vector2){ x - 14, plate }, (Vector2){ x + 14, plate }, 3, c);
        line((Vector2){ x - 14, other }, (Vector2){ x + 14, other }, 3, c);
        drop(x, other, s->middle, c);
        dot((Vector2){ x, rail }, 3.5f, c);
    }
    wire(x, x + 16, s->middle, c);
    for (int i = 0; i < 3; i++) drop(x + 16 + 5 * i, s->middle - 9 + 3 * i, s->middle + 9 - 3 * i, c);
}

/* The antenna switch, closed: two contacts joined. */
static void switch_closed(float x, float y, Color c)
{
    dot((Vector2){ x - 15, y }, 3.5f, c);
    dot((Vector2){ x + 15, y }, 3.5f, c);
    line((Vector2){ x - 15, y }, (Vector2){ x + 13, y - 7 }, WIRE, c);
}

static void resistor(float x, float y, Color c)
{
    Vector2 p[5] = { { x - 35, y - 9 }, { x + 35, y - 9 }, { x + 35, y + 9 }, { x - 35, y + 9 }, { x - 35, y - 9 } };
    kit_polyline(p, 5, WIRE, c, 1);
}

/* The coil: the data file's spiral (mm, outer end first) in a square between the rails, its outer
 * end wired to the top rail and its inner end to the bottom one; a plain inductor without it. */
static float coil_side(const Sheet *s) { return (s->bottom - s->top) - 46; }

static void coil(const Sheet *s, const RfData *d, float x, Color c)
{
    float side = coil_side(s);
    if (!d || d->coil_points < 2) {
        drop(x, s->top, s->bottom, c);
        inductor(x + 20, s->middle, 1, c);
        return;
    }
    float lo_x = 1e9f, hi_x = -1e9f, lo_y = 1e9f, hi_y = -1e9f;
    for (int i = 0; i < d->coil_points; i++) {
        lo_x = fminf(lo_x, (float)d->coil[i][0]);
        hi_x = fmaxf(hi_x, (float)d->coil[i][0]);
        lo_y = fminf(lo_y, (float)d->coil[i][1]);
        hi_y = fmaxf(hi_y, (float)d->coil[i][1]);
    }
    float span = fmaxf(hi_x - lo_x, hi_y - lo_y), scale = span > 0 ? side / span : 1;
    Vector2 p[RF_DATA_COIL];
    for (int i = 0; i < d->coil_points; i++)
        p[i] = (Vector2){ x + ((float)d->coil[i][0] - (lo_x + hi_x) / 2) * scale, s->middle - ((float)d->coil[i][1] - (lo_y + hi_y) / 2) * scale };
    kit_polyline(p, d->coil_points, WIRE, c, 1);
    Vector2 outer = p[0], inner = p[d->coil_points - 1];
    float left = x - side / 2 - 12;
    line((Vector2){ left, s->top }, (Vector2){ left, outer.y }, WIRE, c);
    line((Vector2){ left, outer.y }, outer, WIRE, c);
    line((Vector2){ left - 8, s->bottom }, (Vector2){ left - 8, s->middle + side / 2 + 8 }, WIRE, c);
    line((Vector2){ left - 8, s->middle + side / 2 + 8 }, (Vector2){ inner.x, s->middle + side / 2 + 8 }, WIRE, c);
    line((Vector2){ inner.x, s->middle + side / 2 + 8 }, inner, WIRE, c);
}

/* The U.FL between the switch and the series capacitors: a connector on each rail and the bracket
 * of the two-port measurement between them, labelled. */
static void ufl(const Sheet *s, const RfData *d, Font body, Font mono)
{
    (void)body;
    const TalkKit *k = kit();
    bool measured = d && d->ufl;
    Color c = measured ? RF_SCHEMATIC_MEASURED : k->muted;
    float x = at_x(s, X_UFL);
    for (int side = 0; side < 2; side++) {
        float y = side ? s->bottom : s->top;
        ring((Vector2){ x, y }, 7, 2, c);
        dot((Vector2){ x, y }, 2.5f, c);
    }
    for (float y = s->top + 12; y < s->bottom - 12; y += 14) {   /* dashed, broken behind the label */
        float end = fminf(y + 8, s->bottom - 12);
        if (end > s->middle - 30 && y < s->middle + 30) continue;
        drop(x, y, end, c);
    }
    kit_text_centered(mono, "U.FL", x, s->middle - 26, 22, c);
    if (measured) kit_text_centered(mono, "MEASURED", x, s->middle + 2, DESIGNATOR_PX, c);
}

void rf_schematic_draw(Rectangle panel, int lit_through, int only, float pulse, const RfData *d, Font body, Font mono)
{
    const TalkKit *k = kit();
    Sheet s = { panel.x, panel.width / 992.0f, panel.y + 0.27f * panel.height, panel.y + 0.76f * panel.height, 0,
                lit_through, only, pulse < 0 ? 0 : pulse > 1 ? 1 : pulse };
    s.middle = (s.top + s.bottom) / 2;
    Color c6 = part_colour(&s, 6), c5 = part_colour(&s, 5), c4 = part_colour(&s, 4), c3 = part_colour(&s, 3);
    Color c2 = part_colour(&s, 2), c1 = part_colour(&s, 1), c0 = part_colour(&s, 0);

    /* the reader chip */
    float chip_l = at_x(&s, X_CHIP_L), chip_r = at_x(&s, X_CHIP_R);
    Vector2 box[5] = { { chip_l, s.top - 34 }, { chip_r, s.top - 34 }, { chip_r, s.bottom + 34 }, { chip_l, s.bottom + 34 },
                       { chip_l, s.top - 34 } };
    kit_polyline(box, 5, WIRE, k->ink, 1);
    kit_text_centered(mono, "ST25R100", (chip_l + chip_r) / 2, s.middle - 22, DESIGNATOR_PX, k->ink);
    kit_text_centered(mono, "U100", (chip_l + chip_r) / 2, s.middle + 4, DESIGNATOR_PX, k->muted);
    kit_text_right(mono, "RFO1", chip_r - 8, s.top - 10, DESIGNATOR_PX, k->muted);
    kit_text_right(mono, "RFO2", chip_r - 8, s.bottom - 10, DESIGNATOR_PX, k->muted);

    /* the wires of both rails, each in the colour of the part on its antenna side */
    for (int side = 0; side < 2; side++) {
        float y = side ? s.bottom : s.top;
        wire(chip_r, at_x(&s, X_L) - 30, y, c6);
        wire(at_x(&s, X_L) + 30, at_x(&s, X_SWITCH) - 15, y, c4);
        wire(at_x(&s, X_SWITCH) + 15, at_x(&s, X_SERIES) - 4, y, c3);
        wire(at_x(&s, X_SERIES) + 4, at_x(&s, X_R) - 35, y, c1);
        wire(at_x(&s, X_R) + 35, at_x(&s, X_COIL) + 20 - coil_side(&s) / 2 - 12 - (side ? 8 : 0), y, c0);
        inductor(at_x(&s, X_L), y, side ? 1 : -1, c6);
        switch_closed(at_x(&s, X_SWITCH), y, c4);
        series_cap(at_x(&s, X_SERIES), y, c3);
        resistor(at_x(&s, X_R), y, c1);
    }
    shunt_caps(&s, at_x(&s, X_EMC_C), c5);
    shunt_caps(&s, at_x(&s, X_PARALLEL), c2);
    coil(&s, d, at_x(&s, X_COIL) + 20, c0);   /* 20 px right of rf.md's place: room for its two leads */
    ufl(&s, d, body, mono);

    /* designators: the top half above its rail, the bottom half under it; shunt parts left of them */
    static const struct { int x, node; const char *top, *bottom; } names[] = {
        { X_L, 6, "L700", "L701" }, { X_SWITCH, 4, "Q300", "Q302" }, { X_SERIES, 3, "C300", "C307" },
        { X_R, 1, "R301", "R305" },
    };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        Color c = part_colour(&s, names[i].node);
        kit_text_centered(mono, names[i].top, at_x(&s, names[i].x), s.top - 42, DESIGNATOR_PX, c);
        kit_text_centered(mono, names[i].bottom, at_x(&s, names[i].x), s.bottom + 18, DESIGNATOR_PX, c);
    }
    kit_text_right(mono, "C700", at_x(&s, X_EMC_C) - 20, s.middle - 44, DESIGNATOR_PX, c5);
    kit_text_right(mono, "C703", at_x(&s, X_EMC_C) - 20, s.middle + 24, DESIGNATOR_PX, c5);
    kit_text_right(mono, "C301", at_x(&s, X_PARALLEL) - 20, s.middle - 44, DESIGNATOR_PX, c2);
    kit_text_right(mono, "C304", at_x(&s, X_PARALLEL) - 20, s.middle + 24, DESIGNATOR_PX, c2);
    kit_text(mono, "ANT300", at_x(&s, X_COIL) + 20 + coil_side(&s) / 2 + 12, s.top - 10, DESIGNATOR_PX, c0);

    /* the node numbers of the Smith page's list, under each pair (a tall panel only) */
    char number[4];
    for (int i = 0; i < 7 && panel.height >= 300; i++) {
        Color c = part_colour(&s, i);
        Vector2 at = { at_x(&s, node_x[i]), panel.y + panel.height - 22 };
        ring(at, 13, 2, c);
        snprintf(number, sizeof number, "%d", i + 1);
        kit_text_centered(mono, number, at.x, at.y - 10, DESIGNATOR_PX, c);
    }
}

const char *rf_schematic_ohms(double r_ohm, double x_ohm)
{
    static char buffers[4][48];
    static int next;
    char *b = buffers[next++ & 3];
    snprintf(b, 48, "%.1f %sj%.1f ohm", r_ohm, x_ohm < 0 ? "-" : "+", fabs(x_ohm));
    return b;
}

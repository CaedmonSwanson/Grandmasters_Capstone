/*
 * comp_rfid_match.c - the second display's companion "rfid_match" (TALK_COMPANION_RFID_MATCH), for the
 * Smith page: the matching network as a schematic that lights with the path on the main CRT, the part
 * the path is at now with the impedance after it, and the coil's inductance every way the project
 * knows it (rf.md 2.11, CONTRACT.md 5.19).
 *
 * The schematic (rf_schematic.c) marks the U.FL between the antenna switch and the series
 * capacitors, where the team's network analyser was connected. The "now" card follows
 * rf_smith_step() on the slide's clock; at the series capacitors it also shows what was measured
 * at the U.FL beside the model's number. The cross-check card puts the coil's inductance on one
 * scale: the design files, what the sheet's target implies, the copper, the team's Wheeler sum and
 * what the measurement implies; a value the data file does not hold is left out (with the talk text
 * rfid_match.crosscheck = off the card lists the file's origin lines instead). Every number comes
 * from visual_lab/talk/data/rf_match.rfdata, read once in init; without it the kit's "not available"
 * frame says what is needed. A pure function of the slide's time.
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "../../rf/rf_data.h"
#include "../../rf/rf_schematic.h"
#include "../../rf/rf_timeline.h"

#include <stdio.h>
#include <string.h>

static const RfData *data;

static void init(Font body, Font mono)
{
    (void)body;
    (void)mono;
    data = rf_shared_data();
}

/* The part the path is at (rf_smith_step) with its value and the impedance after it. */
static void draw_now(Rectangle r, int step, Font body, Font mono)
{
    const TalkKit *k = kit();
    kit_panel(r);
    char line[96];
    if (step < 0) {
        kit_text(mono, "SEVEN PARTS, ANTENNA FIRST", r.x + 20, r.y + 16, 22, k->mint);
        kit_text(body, "The path starts at the coil", r.x + 20, r.y + 56, 30, k->ink);
    } else {
        const RfNode *n = &data->node[step];
        snprintf(line, sizeof line, "STEP %d OF 7", step + 1);
        kit_text(mono, line, r.x + 20, r.y + 16, 22, k->mint);
        kit_text_fit(body, n->name, r.x + 20, r.y + 46, 34, 22, r.width - 40, k->ink);
        snprintf(line, sizeof line, "%s  %s", n->value, n->parts);
        kit_text_fit(mono, line, r.x + 20, r.y + 90, 20, 18, r.width - 40, k->muted);
        kit_text(mono, "AFTER IT: COMPUTED, DIFFERENTIAL", r.x + 20, r.y + 122, 18, k->muted);
        kit_text_fit(mono, rf_schematic_ohms(n->r_ohm, n->x_ohm), r.x + 20, r.y + 144, 40, 22, r.width - 40, k->gold);
    }
    if (data->ufl && (step < 0 || step == data->ufl_node)) {   /* the measurement belongs here */
        snprintf(line, sizeof line, "MEASURED AT THE U.FL  %s", rf_schematic_ohms(data->ufl_meas_r, data->ufl_meas_x));
        kit_text_fit(mono, line, r.x + 20, r.y + r.height - 34, 20, 18, r.width - 40, RF_SCHEMATIC_MEASURED);
    } else if (data->ufl && step == 6) {                         /* at the chip: the measurement carried there */
        snprintf(line, sizeof line, "FROM THE MEASURED  %s", rf_schematic_ohms(data->ufl_chip_r, data->ufl_chip_x));
        kit_text_fit(mono, line, r.x + 20, r.y + r.height - 34, 20, 18, r.width - 40, RF_SCHEMATIC_MEASURED);
    }
}

/* The data file's origin lines: where every number comes from. */
static void draw_origins(Rectangle r, Font mono)
{
    const TalkKit *k = kit();
    kit_panel(r);
    kit_text(mono, "WHERE THE NUMBERS COME FROM", r.x + 20, r.y + 14, 22, k->mint);
    float y = r.y + 48;
    for (int i = 0; i < data->origins && y < r.y + r.height - 20; i++)
        y = kit_paragraph(mono, data->origin[i], (Rectangle){ r.x + 20, y, r.width - 40, r.y + r.height - 8 - y }, 18, k->ink) + 4;
}

/* The coil's inductance on one scale, 1.40 to 1.70 uH: a marker and a value a row. */
static void draw_crosscheck(Rectangle r, Font mono)
{
    const TalkKit *k = kit();
    if (!strcmp(talk_text_or("rfid_match.crosscheck", "on"), "off")) {
        draw_origins(r, mono);
        return;
    }
    kit_panel(r);
    kit_text(mono, "THE COIL'S INDUCTANCE, EVERY WAY", r.x + 20, r.y + 14, 22, k->mint);
    struct { const char *name; double l_h; Color c; } rows[5] = {
        { "DESIGN FILES", data->design_l_h, k->gold },
        { "SHEET TARGET IMPLIES", data->target_l_h, k->mint },
        { "COPPER COMPUTES", data->copper_l_h, k->cyan },
        { "TEAM'S WHEELER SUM", data->team_wheeler_l_h, k->ink },
        { "MEASURED IMPLIES", data->ufl ? data->ufl_coil_l_h : 0, RF_SCHEMATIC_MEASURED },
    };
    const float scale_l = r.x + 236, scale_r = r.x + 384, low = 1.40f, high = 1.70f;
    char text[32];
    for (int tick = 0; tick <= 3; tick++) {
        float x = scale_l + (scale_r - scale_l) * tick / 3.0f;
        snprintf(text, sizeof text, "%.1f", low + 0.1 * tick);
        kit_text_centered(mono, text, x, r.y + 48, 18, k->muted);
    }
    kit_text_right(mono, "uH", r.x + r.width - 18, r.y + 48, 18, k->muted);
    int row = 0;
    for (int i = 0; i < 5; i++) {
        if (!(rows[i].l_h > 0)) continue;
        float y = r.y + 78 + 29 * row++;
        kit_text(mono, rows[i].name, r.x + 20, y, 18, rows[i].c);
        Vector2 axis[2] = { { scale_l, y + 10 }, { scale_r, y + 10 } };
        kit_polyline(axis, 2, 1.5f, k->rule, 1);
        float u = ((float)(rows[i].l_h * 1e6) - low) / (high - low);
        Vector2 at = { scale_l + (scale_r - scale_l) * (u < 0 ? 0 : u > 1 ? 1 : u), y + 10 };
        kit_pulse(&at, 1, 0, 6, rows[i].c);
        snprintf(text, sizeof text, "%.3f", rows[i].l_h * 1e6);
        kit_text_right(mono, text, r.x + r.width - 18, y, 20, rows[i].c);
    }
}

/* The data file's claim, in capitals, wrapped at the foot. */
static void draw_claim(Font mono)
{
    char upper[200];
    size_t n = 0;
    for (const char *p = data->claim; *p && n < sizeof upper - 1; p++) upper[n++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    upper[n] = 0;
    kit_paragraph(mono, upper, (Rectangle){ 20, 724, 984, 44 }, 18, kit()->gold);
}

static void draw(const CompanionContext *c)
{
    const TalkKit *k = kit();
    ClearBackground(k->bg);
    kit_begin(0, 0);
    companion_header(c, "ECE453 / RFID MATCHING NETWORK", "");   /* its sentence cut (the user's round 2, 2026-12-07) */
    if (!data) {
        kit_missing((Rectangle){ 16, 96, 992, 380 }, "RF DATA", "visual_lab/talk/data/rf_match.rfdata (make rf_data)");
        kit_end();
        return;
    }
    float along;
    int step = rf_smith_step(c->t, &along);
    int lit = c->t >= rf_smith_begin[7] ? 6 : step;
    kit_panel((Rectangle){ 16, 96, 992, 380 });
    rf_schematic_draw((Rectangle){ 16, 96, 992, 380 }, lit, -1, 0, data, c->body, c->mono);
    draw_now((Rectangle){ 16, 488, 470, 230 }, step, c->body, c->mono);
    draw_crosscheck((Rectangle){ 502, 488, 506, 230 }, c->mono);
    draw_claim(c->mono);
    kit_end();
}

const Companion companion_rfid_match = { .id = TALK_COMPANION_RFID_MATCH, .name = "rfid_match", .init = init, .draw = draw };

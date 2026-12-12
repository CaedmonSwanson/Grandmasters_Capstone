/*
 * comp_rfid_ringdown.c - the second display's companion "rfid_ringdown" (TALK_COMPANION_RFID_RINGDOWN),
 * for the Bode page: the damping in time. When the reader stops driving the coil for a pause, the
 * field rings down; the damping resistors R301 and R305 make it die before the tag must answer.
 *
 * Above, the schematic with only R301 and R305 lit, breathing. Below, the model's ring-down with the
 * pins held (rf_match.c's natural frequency and envelope time): the field at full height before the
 * drive stops at t = 0, then sin(2 pi f t) exp(-t / tau), with the resistors (cyan) and without them
 * (rose), each scaled to its own steady level, over the reader's pause (32 carrier periods, gold).
 * With the team's measurement in the data file, a lilac envelope adds the time the measured
 * bandwidth gives, 1 / (pi x bandwidth). The traces draw in step with the Bode page (rf_timeline.h):
 * cyan 1.2 to 4.2 s, rose 9.4 to 11.4 s. Every number comes from visual_lab/talk/data/rf_match.rfdata,
 * read once in init. A computed picture, not a capture; the foot says so.
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../../rf/rf_data.h"
#include "../../rf/rf_schematic.h"
#include "../../rf/rf_timeline.h"

#include <math.h>
#include <stdio.h>

#define T_START (-0.5e-6)
#define T_END 4.0e-6
#define TRACE_POINTS 1100

static const RfData *data;
static const Rectangle plot = { 56, 408, 912, 222 };
static const Color rose = { 241, 122, 133, 255 };   /* T3/secondary_system.c:16, the Bode page's ghost */
static Vector2 trace[TRACE_POINTS], upper[TRACE_POINTS / 10 + 2], lower[TRACE_POINTS / 10 + 2];

static void init(Font body, Font mono)
{
    (void)body;
    (void)mono;
    data = rf_shared_data();
}

static float x_of(double t) { return plot.x + (float)((t - T_START) / (T_END - T_START)) * plot.width; }
static float y_of(double v) { return plot.y + plot.height / 2 - (float)v * (plot.height / 2 - 10); }

/* One ring-down: the trace up to share k of the time axis, and its two envelopes. */
static void ring_down(double hz, double tau, Color c, float thick, float k)
{
    if (!(hz > 0) || !(tau > 0) || k <= 0) return;
    int n = 0, e = 0;
    for (int i = 0; i < TRACE_POINTS; i++) {
        double t = T_START + (T_END - T_START) * i / (TRACE_POINTS - 1);
        double envelope = t < 0 ? 1 : exp(-t / tau);
        trace[n++] = (Vector2){ x_of(t), y_of(envelope * sin(6.283185307179586 * hz * t)) };
        if (i % 10 == 0 && t >= 0) {
            upper[e] = (Vector2){ x_of(t), y_of(envelope) };
            lower[e++] = (Vector2){ x_of(t), y_of(-envelope) };
        }
    }
    kit_polyline(trace, n, thick, c, k);
    float shown = (k - (float)(-T_START / (T_END - T_START))) / (1 - (float)(-T_START / (T_END - T_START)));
    if (e >= 2 && shown > 0) {
        kit_polyline(upper, e, 2.5f, c, shown);
        kit_polyline(lower, e, 2.5f, c, shown);
    }
}

static void draw_plot(double t)
{
    const TalkKit *k = kit();
    Font mono = k->mono;
    kit_panel((Rectangle){ 16, 338, 992, 380 });
    kit_text(mono, "THE FIELD AFTER THE DRIVE STOPS", 36, 352, 22, k->mint);
    kit_text_right(mono, "EACH TRACE AGAINST ITS OWN STEADY LEVEL", 988, 354, 18, k->muted);
    /* the reader's pause: 32 carrier periods with the drive off */
    float p0 = x_of(0), p1 = x_of(data->pause_s);
    Vector2 band[2] = { { p0, plot.y + plot.height / 2 }, { p1, plot.y + plot.height / 2 } };
    kit_polyline(band, 2, plot.height, kit_mix(k->panel, k->gold, 0.08f), 1);
    Vector2 edge[2] = { { p0, plot.y }, { p0, plot.y + plot.height } };
    kit_polyline(edge, 2, 1.5f, k->gold, 1);
    edge[0].x = edge[1].x = p1;
    kit_polyline(edge, 2, 1.5f, k->gold, 1);
    char text[96];
    snprintf(text, sizeof text, "THE READER'S PAUSE  %.2f us", data->pause_s * 1e6);
    kit_text(mono, text, p0 + 10, plot.y - 30, 20, k->gold);
    kit_rule(plot.x, plot.x + plot.width, plot.y + plot.height / 2, k->rule);
    for (int us = 0; us <= 4; us++) {
        snprintf(text, sizeof text, "%d", us);
        kit_text_centered(mono, text, x_of(us * 1e-6), plot.y + plot.height + 6, 18, k->muted);
    }
    kit_text(mono, "us", plot.x + plot.width + 8, plot.y + plot.height + 6, 18, k->muted);

    /* rose without R301 R305 under cyan with them, in step with the Bode page */
    float rose_k = kit_seg(t, RF_BODE_GHOST, 2.0), cyan_k = kit_seg(t, RF_BODE_CURVES, RF_BODE_CURVES_SECONDS);
    ring_down(data->ghost_peak_hz, data->ghost_tau_s, rose, 1.5f, rose_k);
    ring_down(data->natural_hz, data->tau_s, k->cyan, 2, cyan_k);
    if (data->ufl && data->meas_tau_s > 0 && cyan_k >= 1) {   /* the measured bandwidth's envelope */
        int e = 0;
        for (int i = 0; i <= 90; i++) {
            double tt = T_END * i / 90;
            upper[e++] = (Vector2){ x_of(tt), y_of(exp(-tt / data->meas_tau_s)) };
        }
        kit_polyline(upper, e, 2.5f, RF_SCHEMATIC_MEASURED, 1);
    }

    /* the labels: dim from t = 0, full once their trace is drawn */
    float with_a = t >= RF_BODE_BAND ? 1 : 0.35f, without_a = t >= RF_BODE_GHOST + 2.0 ? 1 : 0.35f;
    snprintf(text, sizeof text, "WITH R301 R305  tau %.2f us  %.1f %% left", data->tau_s * 1e6, 100 * exp(-data->pause_s / data->tau_s));
    kit_text(mono, text, 36, 662, 20, kit_alpha(k->cyan, with_a));
    snprintf(text, sizeof text, "WITHOUT  tau %.2f us  %.1f %% left", data->ghost_tau_s * 1e6,
             100 * exp(-data->pause_s / data->ghost_tau_s));
    kit_text(mono, text, 548, 662, 20, kit_alpha(rose, without_a));
    if (data->ufl && data->meas_tau_s > 0) {
        snprintf(text, sizeof text, "FROM THE MEASURED %.0f kHz BANDWIDTH  tau %.2f us", data->meas_bandwidth_hz / 1e3, data->meas_tau_s * 1e6);
        kit_text(mono, text, 36, 688, 20, kit_alpha(RF_SCHEMATIC_MEASURED, with_a));
    }
}

static void draw(const CompanionContext *c)
{
    const TalkKit *k = kit();
    ClearBackground(k->bg);
    kit_begin(0, 0);
    companion_header(c, "ECE453 / RFID DAMPING IN TIME", "The field after the drive stops, with and without R301 and R305");
    if (!data) {
        kit_missing((Rectangle){ 16, 96, 992, 380 }, "RF DATA", "visual_lab/talk/data/rf_match.rfdata (make rf_data)");
        kit_end();
        return;
    }
    float breathe = 0.5f + 0.5f * sinf((float)(c->idle * 6.283185307179586 / 2.4));
    kit_panel((Rectangle){ 16, 96, 992, 230 });
    rf_schematic_draw((Rectangle){ 16, 96, 992, 230 }, -1, 1, c->warm ? 1 : 0.4f + 0.6f * breathe, data, c->body, c->mono);
    draw_plot(c->t);
    kit_text(c->mono, "COMPUTED: THE MODEL'S RING-DOWN WITH THE PINS HELD, NOT A CAPTURE", 20, 734, 18, k->gold);
    kit_end();
}

const Companion companion_rfid_ringdown = { .id = TALK_COMPANION_RFID_RINGDOWN, .name = "rfid_ringdown", .init = init, .draw = draw };

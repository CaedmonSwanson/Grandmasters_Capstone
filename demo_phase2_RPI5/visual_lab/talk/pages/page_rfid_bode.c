/*
 * page_rfid_bode.c - the page of the slide rfid_bode, "Resonance and damping": the current in the
 * antenna coil for one volt at the reader chip's pins, magnitude and phase, against a linear
 * frequency axis centred on the 13.56 MHz carrier (rf.md 2.10 with rf_check.md 4.2, 4.3 and
 * CONTRACT.md 5.19).
 *
 * Our model's curves draw in cyan over the team's own Qucs simulation (its chip-to-antenna
 * transfer against its own peak, a thin white line); then the peak, the 3 dB bandwidth and the loaded
 * Q, the two tag sidebands, and a rose ghost: the same network without the damping resistors R301
 * and R305, Q 65 instead of 16.7, which is what the resistors are for. Four cards carry the numbers.
 * The current peaks at 13.20 MHz with the design values and the carrier sits 2.4 dB down its upper
 * side; the page says so, never "resonance at 13.56 MHz", and names what the copper's coil and the
 * team's simulation give. With the team's network-analyser sweep in the file, the MEASURED curve
 * (lilac, a dot at each of the analyser's frequencies) is the antenna current worked out from the
 * impedance measured at the U.FL and the schematic's parts; the peak, the band, the marks and the
 * first three cards are then read from it, with our COMPUTED and the team's SIMULATED figures beside
 * them. The fourth card (no damping) stays computed. Every number comes from visual_lab/talk/data/rf_match.rfdata; the claim
 * strip says how it was made. A pure function of the slide's time (rf_timeline.h); held, the scan
 * line crosses every 8 s in step with the Smith page's runner.
 *
 * The plot itself (axes, grid, the three curves) is rf_bode_plot.c's, shared with the Smith page,
 * which carries a still copy of it beside its chart since the talk dropped this slide (team round 1,
 * 2026-12-06); this page keeps its animation, its cards and its sentence for the slide's own use.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_script.h"
#include "../talk_text.h"
#include "../../rf/rf_data.h"
#include "../../rf/rf_draw.h"
#include "../../rf/rf_timeline.h"
#include "rf_bode_plot.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The two plots (scene-local; rf.md 2.10): the carrier at x 600, 230 px a MHz, 14.06 px a dB. */
static const RfBode plot = {
    .mag = { 140, 150, 920, 450 }, .phase = { 140, 650, 920, 250 },
    .db_top = 14.0, .db_bottom = -18.0, .db_first = 12, .db_step = 6,
    .deg_top = 105.0, .deg_bottom = -105.0, .deg_step = 45,
    .mhz_first = 12.0, .mhz_last = 15.0, .mhz_step = 0.5, .label_mhz = 0.5, .mhz_format = "%.1f", .px = 24,
};
#define CARD_X 1100.0f
#define CARD_W 452.0f

static const RfData *data;
static const Color plot_fill = RF_BODE_FILL, rose = { 241, 122, 133, 255 };   /* rose: T3/secondary_system.c:16 */
static Vector2 top[RF_DATA_POINTS], bottom[RF_DATA_POINTS];   /* the ghost's points */

/* The curve the peak, the band, the marks and the cards are read from: the measured one when the
 * file holds it, else our model's (set at load). */
static struct {
    bool measured;
    double peak_hz, low_hz, high_hz, bandwidth_hz, q, carrier_db, sideband_db[2];
} shown;

/* ---- the axes ---- */

static double low_hz(void) { return data->sweep[0].hz; }
static double high_hz(void) { return data->sweep[data->samples - 1].hz; }
static float x_of(double hz) { return rf_bode_x(&plot, data, hz); }
static float y_db(double db) { return rf_bode_y_db(&plot, db); }
static float y_deg(double deg) { return rf_bode_y_deg(&plot, deg); }
static double db_of(double ma_per_v) { return rf_bode_db(data, ma_per_v); }
static double db_measured(double ma_per_v) { return rf_bode_db_measured(data, ma_per_v); }

/* The shown curve at hz, in dB against its own peak; false outside it. */
static bool shown_db_at(double hz, double *db)
{
    if (shown.measured) {
        RfMeasured m;
        if (!rf_data_measured_at(data, hz, &m)) return false;
        *db = db_measured(m.ma_per_v);
        return true;
    }
    RfSample s;
    if (!rf_data_at(data, hz, &s)) return false;
    *db = db_of(s.ma_per_v);
    return true;
}

static void draw_frames(double t)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    rf_bode_grid(&plot, data, kit_ease(kit_seg(t, 0, 1.2)));
    kit_text(f->mono, "MHz", plot.phase.x + plot.phase.width + 14, plot.phase.y + plot.phase.height + 6, 24, k->muted);
    kit_text(f->mono, "dB", 88, 116, 24, k->muted);
    kit_text(f->mono, "ANTENNA CURRENT", plot.mag.x + 16, plot.mag.y + 12, 24, k->ink);
    kit_text(f->mono, data->ufl ? "0 dB = each curve's own peak" : "0 dB = its peak", plot.mag.x + 16, plot.mag.y + 42, 22, k->muted);
    kit_text(f->mono, "PHASE", plot.phase.x + 16, plot.phase.y + plot.phase.height - 70, 24, k->ink);
    kit_text(f->mono, "current against drive", plot.phase.x + 16, plot.phase.y + plot.phase.height - 42, 22, k->muted);
}

/* ---- the carrier and the sidebands ---- */

static void draw_carrier(double t)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    float xc = x_of(data->carrier_hz);
    DrawLineEx((Vector2){ xc, plot.mag.y }, (Vector2){ xc, plot.phase.y + plot.phase.height }, 2, kit_alpha(k->gold, 0.55f));
    kit_text_centered(f->mono, "13.56 MHz CARRIER", xc, plot.mag.y - 34, 24, k->gold);

    float out = kit_ease(kit_seg(t, RF_BODE_SIDEBANDS, 0.8));
    if (out <= 0) return;
    char text[32];
    for (int side = -1; side <= 1; side += 2) {
        float x = xc + (x_of(data->carrier_hz + side * data->subcarrier_hz) - xc) * out;
        rf_dashed((Vector2){ x, plot.mag.y }, (Vector2){ x, plot.phase.y + plot.phase.height }, 2, 10, 8, kit_alpha(k->cyan, 0.7f));
        snprintf(text, sizeof text, "%s%.1f kHz", side < 0 ? "-" : "+", data->subcarrier_hz / 1e3);
        kit_text_centered(f->mono, rf_units(text), x, plot.mag.y - 34, 24, kit_alpha(k->cyan, kit_seg(t, RF_BODE_SIDEBANDS + 0.8, 0.4)));
    }
}

/* The marks on the curve once the sidebands are out: the carrier's dot and the two diamonds. */
static void draw_marks(double t)
{
    float a = kit_seg(t, RF_BODE_SIDEBANDS + 0.8, 0.5);
    if (a <= 0) return;
    const TalkKit *k = kit();
    Color mark = shown.measured ? RF_MEASURED : k->cyan;
    double db;
    if (shown_db_at(data->carrier_hz, &db)) {
        Vector2 q = { x_of(data->carrier_hz), y_db(db) };
        DrawCircleV(q, 10, k->bg);
        DrawCircleV(q, 7, kit_alpha(k->gold, a));
    }
    for (int side = -1; side <= 1; side += 2) {
        double hz = data->carrier_hz + side * data->subcarrier_hz;
        if (!shown_db_at(hz, &db)) continue;
        Vector2 q = { x_of(hz), y_db(db) };
        DrawPoly(q, 4, 12, 0, k->bg);
        DrawPoly(q, 4, 9, 0, kit_alpha(mark, a));
    }
}

/* ---- the curves ---- */

static void draw_curves(double t, double idle)
{
    float share = kit_seg(t, RF_BODE_CURVES, RF_BODE_CURVES_SECONDS);
    if (share <= 0) return;
    const TalkKit *k = kit();
    double hz = low_hz() + share * (high_hz() - low_hz());
    rf_bode_team(&plot, data, hz);
    RfSample head = data->sweep[0];
    bool moving = share < 1;
    if (moving) rf_data_at(data, hz, &head);
    if (!rf_bode_model(&plot, data, hz, moving)) return;
    rf_bode_measured(&plot, data, hz);

    /* the scan line joining the two heads: while drawing, and every 8 s once held */
    double scan_hz = hz;
    if (!moving) {
        double cycle = fmod(idle, RF_IDLE_PERIOD);
        if (cycle >= RF_IDLE_RUN || t < RF_BODE_SECONDS) return;
        scan_hz = low_hz() + cycle / RF_IDLE_RUN * (high_hz() - low_hz());
        if (!rf_data_at(data, scan_hz, &head)) return;
    }
    Vector2 a = { x_of(scan_hz), y_db(db_of(head.ma_per_v)) }, b = { x_of(scan_hz), y_deg(head.deg) };
    DrawLineEx((Vector2){ a.x, plot.mag.y }, (Vector2){ a.x, plot.phase.y + plot.phase.height }, 1.5f, kit_alpha(WHITE, 0.35f));
    rf_head(a, k->cyan);
    rf_head(b, k->cyan);
    if (moving) {
        char text[64];
        snprintf(text, sizeof text, "%.2f MHz  %.1f dB  %+.0fdeg", scan_hz / 1e6, db_of(head.ma_per_v), head.deg);
        kit_text_right(rf_fonts()->mono, rf_units(text), plot.mag.x + plot.mag.width - 16, plot.mag.y + 14, 24, k->ink);
    }
}

/* The team's caption, beside a sample of its line. */
static void draw_team_caption(double t)
{
    float a = kit_seg(t, RF_BODE_CURVES, 0.6);
    if (a <= 0) return;
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    if (data->ufl) {   /* three curves, each against its own peak: say which is which, top right of the
                        * phase plot, where every phase curve is low */
        struct { Color c; float thick; bool dots; const char *text; } entries[3] = {
            { RF_MEASURED, 3, true, "MEASURED (U.FL), WORKED OUT" },
            { k->cyan, 4, false, "COMPUTED: OUR MODEL" },
            { k->ink, 2, false, "SIMULATED: TEAM'S QUCS" },
        };
        float w = kit_measure(f->mono, "EACH AGAINST ITS OWN PEAK", 22).x;
        for (int i = 0; i < 3; i++) w = fmaxf(w, kit_measure(f->mono, entries[i].text, 22).x);
        float x = plot.phase.x + plot.phase.width - 16 - w - 40, y = plot.phase.y + 12;
        for (int i = 0; i < 3; i++) {
            if (i == 2 && !data->team) continue;
            float yy = y + 26 * i;
            Vector2 size = kit_measure(f->mono, entries[i].text, 22);
            DrawRectangleRec((Rectangle){ x - 4, yy - 1, size.x + 48, 25 }, plot_fill);
            DrawLineEx((Vector2){ x, yy + 11 }, (Vector2){ x + 30, yy + 11 }, entries[i].thick, kit_alpha(entries[i].c, a));
            if (entries[i].dots) {
                DrawCircleV((Vector2){ x + 4, yy + 11 }, 3.5f, kit_alpha(entries[i].c, a));
                DrawCircleV((Vector2){ x + 26, yy + 11 }, 3.5f, kit_alpha(entries[i].c, a));
            }
            kit_text(f->mono, entries[i].text, x + 40, yy, 22, kit_alpha(k->ink, a));
        }
        DrawRectangleRec((Rectangle){ x + 36, y + 77, w + 8, 25 }, plot_fill);
        kit_text(f->mono, "EACH AGAINST ITS OWN PEAK", x + 40, y + 78, 22, kit_alpha(k->muted, a));
        return;
    }
    if (!data->team) return;
    static const char *const lines[3] = { "THE TEAM'S QUCS SIMULATION:", "CHIP PORT TO ANTENNA,", "AGAINST ITS OWN PEAK" };
    /* top right, under the read-out: the curves there are low, whichever side of the carrier the peak is */
    float x = plot.mag.x + plot.mag.width - 16 - 40 - kit_measure(f->mono, lines[0], 22).x - 6, y = plot.mag.y + 72;
    DrawLineEx((Vector2){ x, y + 11 }, (Vector2){ x + 30, y + 11 }, 2, kit_alpha(k->ink, a));
    for (int i = 0; i < 3; i++) {   /* each line on the plot's own colour, so a dashed line behind it breaks */
        Vector2 size = kit_measure(f->mono, lines[i], 22);
        DrawRectangleRec((Rectangle){ x + 34, y + 24 * i - 1, size.x + 12, 24 }, plot_fill);
        kit_text(f->mono, lines[i], x + 40, y + 24 * i, 22, kit_alpha(k->ink, a));
    }
}

/* ---- peak, bandwidth, ghost ---- */

/* A label centred at x on a plate of the plot's own colour, so a line behind it breaks. */
static void plate_text(const char *text, float x, float y, float px, Color c)
{
    const RfFonts *f = rf_fonts();
    Vector2 size = kit_measure(f->mono, text, px);
    DrawRectangleRec((Rectangle){ x - size.x / 2 - 6, y - 1, size.x + 12, px + 2 }, kit_alpha(plot_fill, c.a / 255.0f));
    kit_text(f->mono, text, x - size.x / 2, y, px, c);
}

static void draw_peak(double t)
{
    float a = kit_seg(t, RF_BODE_PEAK, 0.6);
    if (a <= 0) return;
    const TalkKit *k = kit();
    char text[48];
    Vector2 q = { x_of(shown.peak_hz), y_db(0) };
    float bottom_y = plot.mag.y + plot.mag.height - 52;
    rf_dashed((Vector2){ q.x, q.y + 10 }, (Vector2){ q.x, q.y + 10 + (bottom_y - q.y - 10) * kit_ease_out(a) }, 1.5f, 4, 6,
              kit_alpha(k->ink, 0.8f * a));
    DrawCircleV(q, 9, k->bg);
    DrawCircleV(q, 6, kit_alpha(k->ink, a));
    snprintf(text, sizeof text, "%sPEAK %.2f MHz", shown.measured ? "MEASURED " : "", shown.peak_hz / 1e6);
    plate_text(text, q.x, plot.mag.y + plot.mag.height - 44, 24, kit_alpha(k->ink, a));
}

static void draw_band(double t)
{
    float a = kit_seg(t, RF_BODE_BAND, 0.6);
    if (a <= 0) return;
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    float y = y_db(-3.0103), xl = x_of(shown.low_hz), xh = x_of(shown.high_hz), xm = x_of(shown.peak_hz);
    rf_dashed((Vector2){ plot.mag.x, y }, (Vector2){ plot.mag.x + plot.mag.width * kit_ease(a), y }, 1.5f, 6, 6, kit_alpha(k->ink, 0.6f));
    kit_text_right(f->mono, rf_units("-3 dB"), plot.mag.x + plot.mag.width - 14, y - 30, 24, kit_alpha(k->ink, 0.9f * a));
    float open = kit_ease(kit_seg(t, RF_BODE_BAND + 0.6, 0.8));
    if (open <= 0) return;
    float l = xm + (xl - xm) * open, h = xm + (xh - xm) * open, by = y + 26;
    DrawLineEx((Vector2){ l, by }, (Vector2){ h, by }, 3, k->mint);
    DrawLineEx((Vector2){ l, y - 8 }, (Vector2){ l, by + 1.5f }, 3, k->mint);
    DrawLineEx((Vector2){ h, y - 8 }, (Vector2){ h, by + 1.5f }, 3, k->mint);
    char text[32];
    snprintf(text, sizeof text, "%.0f kHz", shown.bandwidth_hz / 1e3);
    plate_text(text, (l + xm) / 2, by + 10, 26, kit_alpha(k->mint, kit_seg(t, RF_BODE_BAND + 1.4, 0.4)));
}

static void draw_ghost(double t)
{
    float share = kit_seg(t, RF_BODE_GHOST, 2.0);
    if (share <= 0 || data->ghosts < 2) return;
    int n = 0, last = (int)(share * (data->ghosts - 1));
    for (int i = 0; i <= last; i += 2) {
        top[n] = (Vector2){ x_of(data->ghost[i].hz), y_db(db_of(data->ghost[i].ma_per_v)) };
        bottom[n++] = (Vector2){ x_of(data->ghost[i].hz), y_deg(data->ghost[i].deg) };
    }
    rf_curve(top, n, 2.5f, rose, false);
    rf_curve(bottom, n, 2.5f, rose, false);
    float a = kit_seg(t, RF_BODE_GHOST + 2.0, 0.6);
    if (a <= 0) return;
    char text[32];
    float x = x_of(data->carrier_hz) + 16, y = y_db(data->ghost_peak_db);
    kit_text(rf_fonts()->mono, "NO DAMPING", x, y - 32, 24, kit_alpha(rose, a));
    snprintf(text, sizeof text, "%+.1f dB", data->ghost_peak_db);
    kit_text(rf_fonts()->mono, rf_units(text), x, y - 2, 24, kit_alpha(rose, a));
}

/* ---- the cards ---- */

/* One card: title, the number in the big face with its unit, a line, and up to three notes. */
static void card(Rectangle r, Color accent, const char *title, const char *number, float size, const char *unit,
                 const char *line, const char *const *notes, int note_count, float shown)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    rf_card(r, accent);
    kit_text(f->mono, title, r.x + 22, r.y + 14, 24, kit_alpha(accent, 0.95f));
    if (shown <= 0) return;
    const char *text = rf_units(number);
    kit_text(f->big, text, r.x + 22, r.y + 44, size, kit_alpha(accent, shown));
    float w = kit_measure(f->big, text, size).x;
    if (unit[0]) kit_text(f->mono, unit, r.x + 34 + w, r.y + 44 + size - 38, 32, kit_alpha(accent, shown));
    kit_text(f->body, rf_units(line), r.x + 22, r.y + 124, 24, kit_alpha(k->ink, shown));
    for (int i = 0; i < note_count; i++)
        kit_text(f->mono, rf_units(notes[i]), r.x + 22, r.y + 162 + 24 * i, 22, kit_alpha(k->muted, shown));
}

static void draw_cards(double t)
{
    const TalkKit *k = kit();
    char number[48], line[80], notes[3][80];
    const char *note[3] = { notes[0], notes[1], notes[2] };
    int count = 0;

    /* RESONANCE, with what the copper's coil and the team's simulation give (rf_check.md 4.2, CONTRACT.md 5.19) */
    snprintf(number, sizeof number, "%.2f", shown.peak_hz / 1e6);
    if (shown.measured) snprintf(line, sizeof line, "measured: carrier %.1f dB below the peak", -shown.carrier_db);
    else snprintf(line, sizeof line, "the carrier sits %.1f dB below the peak", -shown.carrier_db);
    if (shown.measured)
        snprintf(notes[count++], 80, "COMPUTED: PEAK %.2f MHz, CARRIER %.1f dB", data->peak_hz / 1e6, data->carrier_db);
    if (data->copper_peak_hz > 0 && !(data->antenna_copper > 0))
        snprintf(notes[count++], 80, "COIL FROM THE COPPER: %.2f MHz", data->copper_peak_hz / 1e6);
    if (data->team && shown.measured && count < 3) {
        snprintf(notes[count++], 80, "SIMULATED: PEAK %.2f MHz, CARRIER %.1f dB", data->team_peak_hz / 1e6, data->team_carrier_db);
    } else if (data->team && count < 2) {
        snprintf(notes[count++], 80, "TEAM'S SIMULATION: PEAK %.2f MHz,", data->team_peak_hz / 1e6);
        snprintf(notes[count++], 80, "CARRIER %.1f dB", data->team_carrier_db);
    }
    float h0 = 172 + 24 * count;           /* the notes start at +162, 24 px apart; 12 px under the last */
    card((Rectangle){ CARD_X, 150, CARD_W, h0 }, k->ink, "RESONANCE", number, 72, "MHz", line, note, count,
         kit_seg(t, RF_BODE_PEAK + 0.2, 0.5));

    float y = 150 + h0 + 12, h = (912 - y - 24) / 3;
    snprintf(number, sizeof number, "%.1f", shown.q);
    if (shown.measured)
        snprintf(line, sizeof line, "measured, %.0f kHz; computed %.1f", shown.bandwidth_hz / 1e3, data->q);
    else
        snprintf(line, sizeof line, "bandwidth %.0f kHz at -3 dB", data->bandwidth_hz / 1e3);
    card((Rectangle){ CARD_X, y, CARD_W, h }, k->mint, "LOADED Q", number, 72, "", line, NULL, 0, kit_seg(t, RF_BODE_BAND + 1.2, 0.5));

    y += h + 12;
    snprintf(number, sizeof number, "%s%.1f  %s%.1f", shown.sideband_db[0] > 0 ? "+" : "", shown.sideband_db[0],
             shown.sideband_db[1] > 0 ? "+" : "", shown.sideband_db[1]);
    card((Rectangle){ CARD_X, y, CARD_W, h }, shown.measured ? RF_MEASURED : k->cyan, "CURVE AT THE TAG SIDEBANDS", number, 60, "dB",
         shown.measured ? "measured, against 13.56 MHz" : "against its value at 13.56 MHz", NULL, 0,
         kit_seg(t, RF_BODE_SIDEBANDS + 1.0, 0.5));

    y += h + 12;
    snprintf(number, sizeof number, "%.0f", data->ghost_q);
    if (shown.measured)
        snprintf(line, sizeof line, "computed: %.0f kHz, peak %+.1f dB", data->ghost_bandwidth_hz / 1e3, data->ghost_peak_db);
    else
        snprintf(line, sizeof line, "bandwidth %.0f kHz, peak %+.1f dB", data->ghost_bandwidth_hz / 1e3, data->ghost_peak_db);
    card((Rectangle){ CARD_X, y, CARD_W, h }, rose, "Q WITHOUT R301 R305", number, 72, "", line, NULL, 0,
         kit_seg(t, RF_BODE_GHOST + 2.0, 0.5));
}

/* ---- the page ---- */

static bool load(void)
{
    data = rf_shared_data();
    if (!data) return false;
    rf_draw_load();
    shown.measured = data->ufl && data->meas_peak_ma_per_v > 0;
    shown.peak_hz = shown.measured ? data->meas_peak_hz : data->peak_hz;
    shown.low_hz = shown.measured ? data->meas_low_hz : data->low_hz;
    shown.high_hz = shown.measured ? data->meas_high_hz : data->high_hz;
    shown.bandwidth_hz = shown.measured ? data->meas_bandwidth_hz : data->bandwidth_hz;
    shown.q = shown.measured ? data->meas_q : data->q;
    shown.carrier_db = shown.measured ? data->meas_carrier_db : data->carrier_db;
    for (int i = 0; i < 2; i++) shown.sideband_db[i] = shown.measured ? data->meas_sideband_db[i] : data->sideband_db[i];
    /* where the lines land (rf.md 2.10: the carrier at x 600, the sidebands at 405 and 795; the team's
     * curve peaks at x 506 and crosses the carrier at y 381) */
    double team_db = 0;
    for (int i = 1; data->team && i < data->team_ts; i++)
        if (data->team_t[i].hz >= data->carrier_hz) {
            double k = (data->carrier_hz - data->team_t[i - 1].hz) / (data->team_t[i].hz - data->team_t[i - 1].hz);
            team_db = data->team_t[i - 1].db + k * (data->team_t[i].db - data->team_t[i - 1].db);
            break;
        }
    printf("Talk: rfid_bode: carrier x %.1f, sidebands x %.1f and %.1f, team's peak x %.1f, team's curve at the carrier y %.1f%s\n",
           x_of(data->carrier_hz), x_of(data->carrier_hz - data->subcarrier_hz), x_of(data->carrier_hz + data->subcarrier_hz),
           x_of(data->team_peak_hz), y_db(team_db), data->team ? "" : " (no team records)");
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
    double t = ctx->t, idle = still ? fmin(ctx->t, RF_BODE_SECONDS) : ctx->idle;

    kit_text(f->body, talk_text_or("rfid_bode.headline", "RESONANCE AND DAMPING"), 48, 24, 44, k->ink);
    kit_text(f->body, rf_units(talk_text_or("rfid_bode.sub", "")), 50, 80, 24, k->muted);
    draw_frames(t);
    draw_carrier(t);
    draw_team_caption(t);
    draw_ghost(t);
    draw_curves(t, idle);
    draw_peak(t);
    draw_band(t);
    draw_marks(t);
    draw_cards(t);
    const char *reason = talk_text("rfid_bode.reason");
    if (reason[0]) kit_text(f->body, rf_units(reason), plot.mag.x, 940, 24, kit_alpha(k->ink, kit_seg(t, RF_BODE_REASON, 0.8)));
    rf_claim(data);
}

const TalkPage page_rfid_bode = {
    .id = "rfid_bode",
    .length = RF_BODE_SECONDS,
    .load = load,
    .draw = draw,
    .unload = unload,
    .needs = "visual_lab/talk/data/rf_match.rfdata (make rf_data)",
};

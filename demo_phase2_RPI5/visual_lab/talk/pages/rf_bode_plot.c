/*
 * rf_bode_plot.c - the Bode plot the RF pages share (rf_bode_plot.h; rf.md 2.10): the axes, the grid
 * with its labels, and the three curves of the antenna current against frequency, drawn into the
 * rectangles a page gives. Moved here from page_rfid_bode.c, unchanged in what it draws, so that the
 * Smith page can carry the same plot beside its chart.
 *
 * The frequency axis is linear over the data file's sweep (11.56 to 15.56 MHz). Each magnitude curve
 * is in dB against its own peak: ours against the model's peak, the measured one against the peak of
 * the current worked out from the U.FL sweep, the team's as their Qucs file gives it (dB(S[4,3])
 * against its own peak). The team's file has no phase, so its curve is drawn on the magnitude only.
 */
#include "rf_bode_plot.h"
#include "../talk_kit.h"
#include "../../rf/rf_draw.h"

#include <math.h>
#include <stdio.h>

static Vector2 top[RF_DATA_POINTS], bottom[RF_DATA_POINTS];   /* one curve's points at a time */

/* ---- the axes ---- */

float rf_bode_x(const RfBode *b, const RfData *d, double hz)
{
    double low = d->sweep[0].hz, high = d->sweep[d->samples - 1].hz;
    return b->mag.x + (float)((hz - low) / (high - low)) * b->mag.width;
}

float rf_bode_y_db(const RfBode *b, double db)
{
    if (db > b->db_top) db = b->db_top;
    if (db < b->db_bottom) db = b->db_bottom;
    return b->mag.y + (float)((b->db_top - db) / (b->db_top - b->db_bottom)) * b->mag.height;
}

float rf_bode_y_deg(const RfBode *b, double deg)
{
    if (deg > b->deg_top) deg = b->deg_top;
    if (deg < b->deg_bottom) deg = b->deg_bottom;
    return b->phase.y + (float)((b->deg_top - deg) / (b->deg_top - b->deg_bottom)) * b->phase.height;
}

double rf_bode_db(const RfData *d, double ma_per_v) { return 20 * log10(ma_per_v / d->peak_ma_per_v); }
double rf_bode_db_measured(const RfData *d, double ma_per_v) { return 20 * log10(ma_per_v / d->meas_peak_ma_per_v); }

static bool has_phase(const RfBode *b) { return b->phase.height > 0; }

void rf_bode_grid(const RfBode *b, const RfData *d, float grid)
{
    const TalkKit *k = kit();
    const RfFonts *f = rf_fonts();
    Rectangle mag = b->mag, phase = b->phase;
    char text[32];
    DrawRectangleRec(mag, RF_BODE_FILL);
    if (has_phase(b)) DrawRectangleRec(phase, RF_BODE_FILL);
    for (int db = b->db_first; db >= b->db_bottom; db -= b->db_step) {
        float y = rf_bode_y_db(b, db);
        if (db > b->db_bottom && db < b->db_top && grid > 0)
            DrawLineEx((Vector2){ mag.x, y }, (Vector2){ mag.x + mag.width * grid, y }, db == 0 ? 1.5f : 1,
                       kit_alpha(k->muted, db == 0 ? 0.6f : 0.3f));
        snprintf(text, sizeof text, "%s%d", db > 0 ? "+" : "", db);
        kit_text_right(f->mono, rf_units(text), mag.x - 12, y - b->px / 2, b->px, k->muted);
    }
    for (int deg = 90; has_phase(b) && deg >= -90; deg -= b->deg_step) {
        float y = rf_bode_y_deg(b, deg);
        if (grid > 0)
            DrawLineEx((Vector2){ phase.x, y }, (Vector2){ phase.x + phase.width * grid, y }, deg == 0 ? 1.5f : 1,
                       kit_alpha(k->muted, deg == 0 ? 0.6f : 0.3f));
        snprintf(text, sizeof text, "%s%ddeg", deg > 0 ? "+" : "", deg);
        kit_text_right(f->mono, rf_units(text), phase.x - 12, y - b->px / 2, b->px, k->muted);
    }
    Rectangle low = has_phase(b) ? phase : mag;   /* the frequency labels go under the lower plot */
    for (double mhz = b->mhz_first; mhz <= b->mhz_last + 0.01; mhz += b->mhz_step) {
        float x = rf_bode_x(b, d, mhz * 1e6);
        if (x - mag.x <= mag.width * grid) {
            DrawLineEx((Vector2){ x, mag.y }, (Vector2){ x, mag.y + mag.height }, 1, kit_alpha(k->muted, 0.3f));
            if (has_phase(b))
                DrawLineEx((Vector2){ x, phase.y }, (Vector2){ x, phase.y + phase.height }, 1, kit_alpha(k->muted, 0.3f));
        }
        double steps = mhz / b->label_mhz;
        if (fabs(steps - round(steps)) > 1e-6) continue;
        snprintf(text, sizeof text, b->mhz_format, mhz);
        kit_text_centered(f->mono, text, x, low.y + low.height + 6, b->px, k->muted);
    }
    DrawRectangleLinesEx(mag, 1.5f, kit_alpha(k->muted, 0.8f));
    if (has_phase(b)) DrawRectangleLinesEx(phase, 1.5f, kit_alpha(k->muted, 0.8f));
}

/* ---- the curves ---- */

/* The team's dB(S[4,3]) against its own peak, up to frequency hz: 2 px ink, under ours. */
void rf_bode_team(const RfBode *b, const RfData *d, double hz)
{
    if (!d->team || d->team_ts < 2) return;
    int n = 0;
    for (int i = 0; i < d->team_ts && d->team_t[i].hz <= hz; i++)
        top[n++] = (Vector2){ rf_bode_x(b, d, d->team_t[i].hz), rf_bode_y_db(b, d->team_t[i].db) };
    if (n >= 2) rf_curve(top, n, 2, kit()->ink, false);
}

/* Our model: every 4th sample up to hz (201 points over the whole sweep), and the point at hz itself
 * with head; 4 px cyan with its glow. */
bool rf_bode_model(const RfBode *b, const RfData *d, double hz, bool head)
{
    int n = 0;
    for (int i = 0; i < d->samples && d->sweep[i].hz <= hz; i += 4) {
        top[n] = (Vector2){ rf_bode_x(b, d, d->sweep[i].hz), rf_bode_y_db(b, rf_bode_db(d, d->sweep[i].ma_per_v)) };
        bottom[n++] = (Vector2){ rf_bode_x(b, d, d->sweep[i].hz), rf_bode_y_deg(b, d->sweep[i].deg) };
    }
    RfSample s;
    if (head && rf_data_at(d, hz, &s)) {
        top[n] = (Vector2){ rf_bode_x(b, d, hz), rf_bode_y_db(b, rf_bode_db(d, s.ma_per_v)) };
        bottom[n++] = (Vector2){ rf_bode_x(b, d, hz), rf_bode_y_deg(b, s.deg) };
    }
    if (n < 2) return false;
    rf_curve(top, n, 4, kit()->cyan, true);
    if (has_phase(b)) rf_curve(bottom, n, 4, kit()->cyan, true);
    return true;
}

/* The current worked out from the U.FL sweep, up to hz: 3 px lilac through a dot at each of the
 * analyser's frequencies, on both plots. */
void rf_bode_measured(const RfBode *b, const RfData *d, double hz)
{
    if (!d->ufl) return;
    int n = 0;
    for (int i = 0; i < d->meas_points && d->meas[i].hz <= hz; i++) {
        top[n] = (Vector2){ rf_bode_x(b, d, d->meas[i].hz), rf_bode_y_db(b, rf_bode_db_measured(d, d->meas[i].ma_per_v)) };
        bottom[n++] = (Vector2){ rf_bode_x(b, d, d->meas[i].hz), rf_bode_y_deg(b, d->meas[i].deg) };
    }
    if (n < 2) return;
    rf_curve(top, n, 3, RF_MEASURED, false);
    if (has_phase(b)) rf_curve(bottom, n, 3, RF_MEASURED, false);
    for (int i = 0; i < n; i++) {
        DrawCircleV(top[i], 3.5f, RF_MEASURED);
        if (has_phase(b)) DrawCircleV(bottom[i], 3.5f, RF_MEASURED);
    }
}

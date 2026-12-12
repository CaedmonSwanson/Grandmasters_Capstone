/*
 * rf_bode_plot.h - the Bode plot of the antenna channel, shared by the RF pages: the current in the
 * antenna coil for one volt at the reader chip's pins against frequency, as magnitude (each curve
 * against its own peak) and, when the frame has room for it, phase. Our model's curve is cyan with a
 * glow, the team's Qucs simulation a thin ink line under it, and the curve worked out from the team's
 * network-analyser sweep at the U.FL lilac with a dot at each of the analyser's frequencies.
 *
 * A page describes where the plot sits and what its axes show in an RfBode, then draws the frame and
 * the curves it wants, up to a frequency (a page that draws the curves in sweeps them; a still plot
 * passes the top of the sweep). The Smith page draws one small still plot beside its chart; the Bode
 * page drew the large animated one. Everything draws through raylib inside the page's kit_begin
 * block; nothing allocates, and the curves come from every 4th sample of the data file's sweep.
 */
#ifndef RF_BODE_PLOT_H
#define RF_BODE_PLOT_H

#include "raylib.h"
#include "../../rf/rf_data.h"

#include <stdbool.h>

/* The plots' fill: the Smith chart's disc colour, so a label on a plate of it breaks a line behind it. */
#define RF_BODE_FILL ((Color){ 5, 16, 13, 255 })

typedef struct {
    Rectangle mag, phase;           /* the two plots; a phase of height 0: the magnitude only */
    double db_top, db_bottom;       /* the magnitude's range, in dB against each curve's own peak */
    int db_first, db_step;          /* dB labels from db_first down to db_bottom; grid lines inside */
    double deg_top, deg_bottom;     /* the phase's range */
    int deg_step;                   /* phase lines and labels from +90 down to -90 */
    double mhz_first, mhz_last, mhz_step;   /* the vertical grid lines */
    double label_mhz;               /* a frequency label on every line that is a multiple of this */
    const char *mhz_format;         /* "%.1f" */
    float px;                       /* the tick labels, mono */
} RfBode;

/* Where a frequency, a level and a phase land. */
float rf_bode_x(const RfBode *b, const RfData *d, double hz);
float rf_bode_y_db(const RfBode *b, double db);
float rf_bode_y_deg(const RfBode *b, double deg);

/* A coil current in dB against our model's peak, and against the measured curve's own peak. */
double rf_bode_db(const RfData *d, double ma_per_v);
double rf_bode_db_measured(const RfData *d, double ma_per_v);

/* The plots' fill, the grid (sweeping in from the left as grid goes 0 to 1), the tick labels left of
 * the plots and under the lower one, and the frames. */
void rf_bode_grid(const RfBode *b, const RfData *d, float grid);

/* The curves up to frequency hz. The model's with head also ends exactly at hz (a curve drawing in);
 * it returns false, drawing nothing, while it has fewer than two points. */
void rf_bode_team(const RfBode *b, const RfData *d, double hz);
bool rf_bode_model(const RfBode *b, const RfData *d, double hz, bool head);
void rf_bode_measured(const RfBode *b, const RfData *d, double hz);

#endif

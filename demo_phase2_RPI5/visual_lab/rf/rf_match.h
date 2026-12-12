/*
 * rf_match.h - the matching network of one RFID antenna channel, as a circuit that can be
 * swept in frequency: input impedance, the impedance after each part (the Smith chart's
 * path), the coil current per volt at the reader's pins, resonance, loaded Q, bandwidth and
 * the ring-down after the drive stops.
 *
 * It models the real schematic of the RFID board (Antenna.SchDoc and EMC_Filter.SchDoc in
 * the team's Altium project; rf.md 2.2 and 2.5), not the reduced two-coil circuit of
 * T3/rfid_physics.c, which stays as it is. Pure C: no raylib, no globals, no files. The
 * data tool (tools/rf_data.c) and the test (tests/rf_match_test.c) use it; the Smith and
 * Bode pages read the file that tool writes (rf_data.h), never this model directly.
 */
#ifndef LAB_RF_MATCH_H
#define LAB_RF_MATCH_H

#include <stdbool.h>

#define RFM_CARRIER_HZ 13560000.0                 /* = RFID_CARRIER_HZ, T3/rfid_model.h */
#define RFM_SUBCARRIER_HZ (RFM_CARRIER_HZ / 16.0) /* 847.5 kHz: the tag's load modulation */

typedef struct { double re, im; } RfmComplex;

/* One channel, per side, as the parts are drawn on the sheets (SI units). The network is
 * balanced: the solver doubles every series part and halves every capacitor to ground,
 * which is the same circuit seen between the chip's two pins RFO1 and RFO2. */
typedef struct {
    double emc_l_h, emc_l_r_ohm;        /* L700, L701 and their loss */
    double emc_c_f;                     /* C700, C703 to ground */
    double rfi_top_f, rfi_bottom_f;     /* receive divider: C701/C702 in series with C704/C705; 0 leaves it out */
    double extra_c_f;                   /* any other capacitance to ground at RFO+ / RFO- */
    double switch_r_ohm;                /* the series FET of Q300 / Q302 when on (R300 / R304 are 0 ohm) */
    double series_c_f;                  /* C300 + C303, C307 + C306 */
    double parallel_c_f;                /* C301 + C302, C304 + C305 to ground */
    double damping_r_ohm;               /* R301, R305 */
    double ant_l_h, ant_r_ohm, ant_c_f; /* the coil, its loss at the carrier, its capacitance across */
    double ant_r_exponent;              /* the loss grows as (f / carrier)^exponent; 0 keeps it constant */
    double driver_r_ohm;                /* output resistance of each pin; 0 is an ideal voltage source */
} RfmNetwork;

/* The impedance looking toward the antenna after each part, antenna first. */
enum { RFM_ANTENNA, RFM_DAMPING, RFM_PARALLEL_C, RFM_SERIES_C, RFM_SWITCH, RFM_EMC_C, RFM_EMC_L, RFM_NODES };

/* The U.FL connector the team measures at sits between the antenna switch (the selection FETs
 * Q300, Q302) and the series capacitors (C300, C307 with their trims C303, C306). Looking from it
 * toward the antenna it sees the series capacitors, the parallel capacitors, the damping resistors
 * and the coil: the impedance after the series capacitors, z[RFM_UFL]. Like every z here it is
 * differential (between the two sides), the same convention as a mixed-mode Zdiff. */
#define RFM_UFL RFM_SERIES_C

typedef struct {
    double hz;
    RfmComplex z[RFM_NODES];     /* ohm, between the two sides; z[RFM_EMC_L] is the input at RFO1-RFO2 */
    RfmComplex coil_a_per_v;     /* current in the coil's inductance per volt of drive */
    RfmComplex input_a_per_v;    /* current the driver delivers per volt */
    RfmComplex antenna_v_per_v;  /* voltage across the antenna's terminals per volt */
} RfmPoint;

typedef struct {
    double peak_hz, peak_a_per_v;          /* largest coil current per volt in the band */
    double low_hz, high_hz, bandwidth_hz;  /* where it is 3 dB below the peak */
    double q;                              /* peak_hz / bandwidth_hz: the loaded Q */
    double carrier_a_per_v, carrier_db, carrier_deg;   /* at 13.56 MHz; dB against the peak */
    double sideband_db[2];                 /* at carrier -/+ 847.5 kHz, dB against the carrier */
    double natural_hz, tau_s;              /* ring-down with the pins held: frequency, envelope time */
} RfmFigures;

/* The values of the design files (each with its source in rf_match.c). */
void rfm_design(RfmNetwork *n);
bool rfm_valid(const RfmNetwork *n);

/* The network at one frequency: every node's impedance and the currents for 1 V of drive. */
RfmPoint rfm_solve(const RfmNetwork *n, double hz);

/* The same ladder walked backwards from a known input impedance (a VNA measurement) to the
 * antenna, taking the schematic's parts away one at a time. False when it breaks down. */
bool rfm_from_input(const RfmNetwork *n, double hz, RfmComplex input_ohm, RfmPoint *out);

/* The coil (series L and R, with ant_c_f kept across it) that an input impedance implies. */
bool rfm_implied_coil(const RfmNetwork *n, double hz, RfmComplex input_ohm, double *l_h, double *r_ohm);

/* The same from an impedance measured at the U.FL (z[RFM_UFL]): carried toward the chip through
 * the switch and the EMC filter by the model, then walked back to the antenna as rfm_from_input.
 * The result's z[RFM_EMC_L] is what the reader's pins would see, its currents per volt at the pins. */
bool rfm_from_ufl(const RfmNetwork *n, double hz, RfmComplex ufl_ohm, RfmPoint *out);
bool rfm_implied_coil_ufl(const RfmNetwork *n, double hz, RfmComplex ufl_ohm, double *l_h, double *r_ohm);

/* Peak, 3 dB points, Q, carrier, sidebands and ring-down; the tool passes 10 and 18 MHz. */
bool rfm_figures(const RfmNetwork *n, double low_hz, double high_hz, RfmFigures *out);

RfmComplex rfm_gamma(RfmComplex z, double z0);            /* reflection coefficient (z - z0) / (z + z0) */
RfmComplex rfm_from_gamma(RfmComplex gamma, double z0);   /* and back */

/* The reflection of a load against a wanted load, in dB (0 total, -inf none):
 * 20 log10 |(z - target) / (z + conj(target))|. A distance on the chart, not lost power. */
double rfm_mismatch_db(RfmComplex z, RfmComplex target);

/* A point of the arc one part draws on the Smith chart, from `before` to `after`, `along`
 * 0..1. A series part moves the impedance in a straight line, a part across the pair moves
 * the admittance in a straight line: through rfm_gamma both are the true circles. */
RfmComplex rfm_step(RfmComplex before, RfmComplex after, bool across, double along);
bool rfm_node_across(int node);   /* true for RFM_PARALLEL_C and RFM_EMC_C */

#endif

/*
 * rf_data.h - the data file behind the Smith and Bode pages (visual_lab/talk/data/rf_match.rfdata):
 * what tools/rf_data.c writes and what both display programs read.
 *
 * The pages draw only what this file holds, so a computed file and one made from a network
 * analyser's sweep look the same to them; the file's own claim line says which it is. Besides our
 * model's path, sweep and figures it carries the team's own Qucs simulation (its input impedance
 * and its chip-to-antenna transfer, CONTRACT.md 5.19) and the coil computed from the copper, so the
 * pages can show all three side by side, and the team's network-analyser sweep at the U.FL (between
 * the antenna switch and the series capacitors) with our model at the same point. Plain text, one record a line, fields separated by tabs,
 * unknown records skipped, "end" last (rf.md 2.6). Pure C: no raylib.
 */
#ifndef LAB_RF_DATA_H
#define LAB_RF_DATA_H

#include <stdbool.h>

#define RF_DATA_VERSION 1
#define RF_DATA_POINTS 2048
#define RF_DATA_NODES 7
#define RF_DATA_OUTLINE 64
#define RF_DATA_COIL 64
#define RF_DATA_ORIGINS 8
#define RF_DATA_TEAM 512
#define RF_DATA_PATH "visual_lab/talk/data/rf_match.rfdata"

typedef struct { double hz, r_ohm, x_ohm, ma_per_v, deg; } RfSample;   /* input impedance; coil current per volt */
typedef struct { double hz, ma_per_v, deg; } RfGhost;                  /* the same without R301, R305 */
typedef struct { double hz, r_ohm, x_ohm; } RfTeamZ;                   /* the team's S[1,1] as an impedance */
typedef struct { double hz, db; } RfTeamT;                             /* the team's dB(S[4,3]), 0 = its own peak */

/* One point of the team's network-analyser sweep at the U.FL: the measured differential impedance
 * there, the same carried to the chip's pins through the switch and the EMC filter by the model, and
 * the antenna current per volt at the pins worked out from it. */
typedef struct { double hz, r_ohm, x_ohm, chip_r_ohm, chip_x_ohm, ma_per_v, deg; } RfMeasured;
#define RF_DATA_MEASURED 256
#define RF_DATA_UFL_MODEL 512

typedef struct {
    double r_ohm, x_ohm;     /* impedance toward the antenna after this part, at the carrier */
    bool across;             /* the part lies across the pair (its arc keeps the conductance) */
    char parts[48];          /* "R301 R305" */
    char value[48];          /* "2 x 3.3 ohm" */
    char name[32];           /* "DAMPING RESISTORS" */
} RfNode;

typedef struct {
    bool measured;                                     /* false: computed from the design values */
    char claim[160];                                   /* the sentence every picture shows */
    char made[96];
    char origin[RF_DATA_ORIGINS][160];
    int origins;                                       /* where the numbers come from, line by line */
    char trims[2][96];                                 /* what the charts assume for the trims, and why */
    double z0, carrier_hz, subcarrier_hz, target_r, target_x;
    RfNode node[RF_DATA_NODES];
    int nodes;

    /* our model's figures (rf_match.h) */
    double peak_hz, peak_ma_per_v, low_hz, high_hz, bandwidth_hz, q, carrier_db, carrier_deg;
    double sideband_db[2], natural_hz, tau_s, mismatch_db;
    double ghost_peak_hz, ghost_peak_db, ghost_bandwidth_hz, ghost_q, ghost_tau_s;   /* dB above the damped peak */
    double ghost_carrier_db;                           /* the ghost at the carrier, dB against our curve there */
    double pause_s;                                    /* the NFC-A pause of the show's model: 32 carrier periods */

    /* the antenna three ways: 0 when a record is absent */
    double design_l_h, design_r_ohm, design_c_f, target_l_h, target_r_ohm;
    double copper_l_h, copper_r_ohm, copper_r_dc_ohm;
    double copper_zin_r, copper_zin_x, copper_peak_hz; /* the network with the copper's coil */
    double antenna_copper;                             /* 1: the charts themselves use the copper's coil */

    /* the trims the charts assume, and what the team's purchase list holds */
    double series_trim_pf, parallel_trim_pf, series_fitted_pf, parallel_fitted_pf;

    /* the team's own data (CONTRACT.md 5.19); team is false without it */
    bool team;
    char team_line[160];
    double team_zin_r, team_zin_x, team_peak_hz, team_carrier_db, team_low_hz, team_high_hz;
    double team_cs_pf, team_cp_pf, team_x_ohm, team_r_ohm, team_srf_hz, team_wheeler_l_h;
    double bought_series_c_pf, bought_parallel_c_pf, bought_series_trim_pf, bought_parallel_trim_pf;
    RfTeamZ team_z[RF_DATA_TEAM];
    int team_zs;
    RfTeamT team_t[RF_DATA_TEAM];
    int team_ts;

    /* The U.FL measuring point, between the antenna switch and the series capacitors: the impedance
     * it sees is node[ufl_node]'s (3, after the series capacitors); -1 when the file does not say. */
    int ufl_node;
    RfTeamZ ufl_model[RF_DATA_UFL_MODEL];              /* our model's impedance there over the band */
    int ufl_models;
    /* The team's measurement there (2026-12-06); ufl is false without it. Differential impedances. */
    bool ufl;
    char ufl_line[200];
    double ufl_meas_r, ufl_meas_x, ufl_flip_r, ufl_flip_x, ufl_agree_pct;   /* at 13.56 MHz; the files' largest gap, % of |Z| */
    double ufl_model_r, ufl_model_x, ufl_chip_r, ufl_chip_x;               /* the model there; the measurement at the chip */
    double ufl_coil_l_h, ufl_coil_r_ohm, ufl_zero_hz;                      /* the coil it implies; where X crosses 0 */
    double meas_peak_hz, meas_peak_ma_per_v, meas_low_hz, meas_high_hz, meas_bandwidth_hz, meas_q, meas_carrier_db;
    double meas_sideband_db[2], meas_tau_s;                                /* the current worked out from it */
    RfMeasured meas[RF_DATA_MEASURED];
    int meas_points;

    double outline[RF_DATA_OUTLINE][2];
    int outline_points;                                /* the input with the capacitors at +-1 pF */
    RfSample sweep[RF_DATA_POINTS];
    int samples;
    RfGhost ghost[RF_DATA_POINTS];
    int ghosts;
    double coil[RF_DATA_COIL][2];
    int coil_points;                                   /* centre line of the antenna's copper, mm */
} RfData;

/* Reads a whole file; false with a reason in error when it is missing, cut short or incomplete. */
bool rf_data_load(RfData *data, const char *path, char *error, int error_size);

/* The sweep between its samples (linear in each column); false outside it. */
bool rf_data_at(const RfData *data, double hz, RfSample *out);

/* The same for the measurement at the U.FL; false outside it or without one. */
bool rf_data_measured_at(const RfData *data, double hz, RfMeasured *out);

/* rf_shared.c: the file loaded once for the program (a page's load() or a companion's init()
 * asks for it); NULL when it is missing or bad, and rf_shared_error() says why. */
const RfData *rf_shared_data(void);
const char *rf_shared_error(void);

#endif

/*
 * rf_data.c - the reader of the Smith and Bode pages' data file (rf_data.h).
 *
 * One record a line, fields split at tabs. A record this reader does not know is skipped, so a
 * newer tool can add records without breaking an older program on the other Pi. Blocks (the
 * sweep, the ghost, the tolerance outline, the coil, the team's two curves, the U.FL's two) give their count on
 * their first line and their values on the lines after it. A file must end with "end" and hold
 * the claim, the seven nodes and at least 16 rising sweep samples, or it is refused with a reason
 * the "not available" card can show. Pure C: no raylib, no allocation.
 */
#include "rf_data.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FIELDS 12

static bool fail(char *error, int size, const char *text)
{
    if (error && size > 0) snprintf(error, (size_t)size, "%s", text);
    return false;
}

/* Splits a line at its tabs, in place; returns the number of fields. */
static int split(char *line, char **field, int max)
{
    int n = 0;
    line[strcspn(line, "\r\n")] = 0;
    for (char *p = line; n < max;) {
        field[n++] = p;
        p = strchr(p, '\t');
        if (!p) break;
        *p++ = 0;
    }
    return n;
}

static void copy(char *to, size_t size, const char *from)
{
    snprintf(to, size, "%s", from);
}

static double number(const char *text)
{
    return strtod(text, NULL);
}

/* "figure NAME VALUE": every figure the file may hold, by name. */
static const struct { const char *name; size_t offset; } figures[] = {
#define FIGURE(field) { #field, offsetof(RfData, field) }
    FIGURE(peak_hz), FIGURE(peak_ma_per_v), FIGURE(low_hz), FIGURE(high_hz), FIGURE(bandwidth_hz), FIGURE(q),
    FIGURE(carrier_db), FIGURE(carrier_deg), { "sideband_low_db", offsetof(RfData, sideband_db[0]) },
    { "sideband_high_db", offsetof(RfData, sideband_db[1]) }, FIGURE(natural_hz), FIGURE(tau_s), FIGURE(mismatch_db),
    FIGURE(ghost_peak_hz), FIGURE(ghost_peak_db), FIGURE(ghost_bandwidth_hz), FIGURE(ghost_q), FIGURE(ghost_tau_s),
    FIGURE(ghost_carrier_db), FIGURE(pause_s),
    FIGURE(design_l_h), FIGURE(design_r_ohm), FIGURE(design_c_f), FIGURE(target_l_h), FIGURE(target_r_ohm),
    FIGURE(copper_l_h), FIGURE(copper_r_ohm), FIGURE(copper_r_dc_ohm), FIGURE(copper_zin_r), FIGURE(copper_zin_x),
    FIGURE(copper_peak_hz), FIGURE(antenna_copper),
    FIGURE(series_trim_pf), FIGURE(parallel_trim_pf), FIGURE(series_fitted_pf), FIGURE(parallel_fitted_pf),
    FIGURE(team_zin_r), FIGURE(team_zin_x), FIGURE(team_peak_hz), FIGURE(team_carrier_db), FIGURE(team_low_hz),
    FIGURE(team_high_hz), FIGURE(team_cs_pf), FIGURE(team_cp_pf), FIGURE(team_x_ohm), FIGURE(team_r_ohm),
    FIGURE(team_srf_hz), FIGURE(team_wheeler_l_h), FIGURE(bought_series_c_pf), FIGURE(bought_parallel_c_pf),
    FIGURE(bought_series_trim_pf), FIGURE(bought_parallel_trim_pf),
    FIGURE(ufl_meas_r), FIGURE(ufl_meas_x), FIGURE(ufl_flip_r), FIGURE(ufl_flip_x), FIGURE(ufl_agree_pct),
    FIGURE(ufl_model_r), FIGURE(ufl_model_x), FIGURE(ufl_chip_r), FIGURE(ufl_chip_x), FIGURE(ufl_coil_l_h),
    FIGURE(ufl_coil_r_ohm), FIGURE(ufl_zero_hz), FIGURE(meas_peak_hz), FIGURE(meas_peak_ma_per_v), FIGURE(meas_low_hz),
    FIGURE(meas_high_hz), FIGURE(meas_bandwidth_hz), FIGURE(meas_q), FIGURE(meas_carrier_db), FIGURE(meas_tau_s),
    { "meas_sideband_low_db", offsetof(RfData, meas_sideband_db[0]) },
    { "meas_sideband_high_db", offsetof(RfData, meas_sideband_db[1]) },
#undef FIGURE
};

static void set_figure(RfData *d, const char *name, double value)
{
    for (size_t i = 0; i < sizeof figures / sizeof *figures; i++)
        if (!strcmp(name, figures[i].name)) *(double *)((char *)d + figures[i].offset) = value;
}

/* Reads the count lines of a block; each is handed to keep(), which stores what it can. */
typedef void (*Keep)(RfData *d, char **v, int n);

static void block(FILE *f, RfData *d, int count, Keep keep)
{
    char line[512];
    char *v[MAX_FIELDS];
    for (int i = 0; i < count && fgets(line, sizeof line, f); i++) keep(d, v, split(line, v, MAX_FIELDS));
}

static void keep_sweep(RfData *d, char **v, int n)
{
    if (n >= 5 && d->samples < RF_DATA_POINTS)
        d->sweep[d->samples++] = (RfSample){ number(v[0]), number(v[1]), number(v[2]), number(v[3]), number(v[4]) };
}

static void keep_ghost(RfData *d, char **v, int n)
{
    if (n >= 3 && d->ghosts < RF_DATA_POINTS)
        d->ghost[d->ghosts++] = (RfGhost){ number(v[0]), number(v[1]), number(v[2]) };
}

static void keep_outline(RfData *d, char **v, int n)
{
    if (n < 2 || d->outline_points >= RF_DATA_OUTLINE) return;
    d->outline[d->outline_points][0] = number(v[0]);
    d->outline[d->outline_points++][1] = number(v[1]);
}

static void keep_coil(RfData *d, char **v, int n)
{
    if (n < 2 || d->coil_points >= RF_DATA_COIL) return;
    d->coil[d->coil_points][0] = number(v[0]);
    d->coil[d->coil_points++][1] = number(v[1]);
}

static void keep_team_z(RfData *d, char **v, int n)
{
    if (n >= 3 && d->team_zs < RF_DATA_TEAM)
        d->team_z[d->team_zs++] = (RfTeamZ){ number(v[0]), number(v[1]), number(v[2]) };
}

static void keep_team_t(RfData *d, char **v, int n)
{
    if (n >= 2 && d->team_ts < RF_DATA_TEAM) d->team_t[d->team_ts++] = (RfTeamT){ number(v[0]), number(v[1]) };
}

static void keep_ufl_model(RfData *d, char **v, int n)
{
    if (n >= 3 && d->ufl_models < RF_DATA_UFL_MODEL)
        d->ufl_model[d->ufl_models++] = (RfTeamZ){ number(v[0]), number(v[1]), number(v[2]) };
}

static void keep_measured(RfData *d, char **v, int n)
{
    if (n >= 7 && d->meas_points < RF_DATA_MEASURED)
        d->meas[d->meas_points++] = (RfMeasured){ number(v[0]), number(v[1]), number(v[2]), number(v[3]),
                                                  number(v[4]), number(v[5]), number(v[6]) };
}

bool rf_data_load(RfData *d, const char *path, char *error, int error_size)
{
    if (!d || !path) return fail(error, error_size, "no data");
    memset(d, 0, sizeof *d);
    d->ufl_node = -1;
    FILE *f = fopen(path, "r");
    if (!f) return fail(error, error_size, "data file missing: run make rf_data");
    char line[512];
    char *v[MAX_FIELDS];
    if (!fgets(line, sizeof line, f) || split(line, v, MAX_FIELDS) < 2 || strcmp(v[0], "RFDATA") ||
        atoi(v[1]) != RF_DATA_VERSION) {
        fclose(f);
        return fail(error, error_size, "not an RFDATA 1 file");
    }
    bool ended = false;
    while (!ended && fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int n = split(line, v, MAX_FIELDS);
        const char *k = v[0];
        if (!strcmp(k, "source") && n >= 2) d->measured = !strcmp(v[1], "measured");
        else if (!strcmp(k, "claim") && n >= 2) copy(d->claim, sizeof d->claim, v[1]);
        else if (!strcmp(k, "made") && n >= 2) copy(d->made, sizeof d->made, v[1]);
        else if (!strcmp(k, "origin") && n >= 2) {
            if (d->origins < RF_DATA_ORIGINS) copy(d->origin[d->origins++], sizeof d->origin[0], v[1]);
        } else if (!strcmp(k, "trims") && n >= 3) {
            copy(d->trims[0], sizeof d->trims[0], v[1]);
            copy(d->trims[1], sizeof d->trims[1], v[2]);
        } else if (!strcmp(k, "team") && n >= 2) {
            d->team = true;
            copy(d->team_line, sizeof d->team_line, v[1]);
        } else if (!strcmp(k, "z0") && n >= 2) d->z0 = number(v[1]);
        else if (!strcmp(k, "carrier_hz") && n >= 2) d->carrier_hz = number(v[1]);
        else if (!strcmp(k, "subcarrier_hz") && n >= 2) d->subcarrier_hz = number(v[1]);
        else if (!strcmp(k, "target") && n >= 3) {
            d->target_r = number(v[1]);
            d->target_x = number(v[2]);
        } else if (!strcmp(k, "node") && n >= 8) {
            int i = atoi(v[1]);
            if (i < 0 || i >= RF_DATA_NODES) continue;
            RfNode *node = &d->node[i];
            node->r_ohm = number(v[2]);
            node->x_ohm = number(v[3]);
            node->across = atoi(v[4]) != 0;
            copy(node->parts, sizeof node->parts, v[5]);
            copy(node->value, sizeof node->value, v[6]);
            copy(node->name, sizeof node->name, v[7]);
            if (i + 1 > d->nodes) d->nodes = i + 1;
        } else if (!strcmp(k, "figure") && n >= 3) set_figure(d, v[1], number(v[2]));
        else if (!strcmp(k, "sweep") && n >= 2) block(f, d, atoi(v[1]), keep_sweep);
        else if (!strcmp(k, "ghost") && n >= 2) block(f, d, atoi(v[1]), keep_ghost);
        else if (!strcmp(k, "tolerance") && n >= 2) block(f, d, atoi(v[1]), keep_outline);
        else if (!strcmp(k, "coil") && n >= 2) block(f, d, atoi(v[1]), keep_coil);
        else if (!strcmp(k, "team_z") && n >= 2) block(f, d, atoi(v[1]), keep_team_z);
        else if (!strcmp(k, "team_t") && n >= 2) block(f, d, atoi(v[1]), keep_team_t);
        else if (!strcmp(k, "ufl_node") && n >= 2) d->ufl_node = atoi(v[1]);
        else if (!strcmp(k, "ufl_model") && n >= 2) block(f, d, atoi(v[1]), keep_ufl_model);
        else if (!strcmp(k, "ufl_sweep") && n >= 2) block(f, d, atoi(v[1]), keep_measured);
        else if (!strcmp(k, "ufl") && n >= 2) {
            d->ufl = true;
            copy(d->ufl_line, sizeof d->ufl_line, v[1]);
        }
        else if (!strcmp(k, "end")) ended = true;
    }
    fclose(f);
    if (!ended) return fail(error, error_size, "data file cut short (no end line)");
    if (d->samples < 16 || d->nodes != RF_DATA_NODES || !(d->z0 > 0) || !(d->carrier_hz > 0) || !d->claim[0])
        return fail(error, error_size, "data file incomplete");
    for (int i = 1; i < d->samples; i++)
        if (!(d->sweep[i].hz > d->sweep[i - 1].hz)) return fail(error, error_size, "sweep frequencies must rise");
    if (d->team && (d->team_zs < 2 || d->team_ts < 2)) d->team = false;   /* a team record without its curves */
    if (d->ufl_node < -1 || d->ufl_node >= RF_DATA_NODES) d->ufl_node = -1;
    if (d->ufl && (d->meas_points < 2 || d->ufl_node < 0)) d->ufl = false;  /* a measurement without its curve */
    for (int i = 1; d->ufl && i < d->meas_points; i++)
        if (!(d->meas[i].hz > d->meas[i - 1].hz)) d->ufl = false;
    return true;
}

bool rf_data_at(const RfData *d, double hz, RfSample *out)
{
    if (!d || d->samples < 2 || hz < d->sweep[0].hz || hz > d->sweep[d->samples - 1].hz) return false;
    int lo = 0, hi = d->samples - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (d->sweep[mid].hz <= hz) lo = mid;
        else hi = mid;
    }
    const RfSample *a = &d->sweep[lo], *b = &d->sweep[hi];
    double t = (hz - a->hz) / (b->hz - a->hz);
    *out = (RfSample){ hz, a->r_ohm + t * (b->r_ohm - a->r_ohm), a->x_ohm + t * (b->x_ohm - a->x_ohm),
                       a->ma_per_v + t * (b->ma_per_v - a->ma_per_v), a->deg + t * (b->deg - a->deg) };
    return true;
}

bool rf_data_measured_at(const RfData *d, double hz, RfMeasured *out)
{
    if (!d || !d->ufl || d->meas_points < 2 || hz < d->meas[0].hz || hz > d->meas[d->meas_points - 1].hz) return false;
    int lo = 0, hi = d->meas_points - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (d->meas[mid].hz <= hz) lo = mid;
        else hi = mid;
    }
    const RfMeasured *a = &d->meas[lo], *b = &d->meas[hi];
    double t = (hz - a->hz) / (b->hz - a->hz);
    *out = (RfMeasured){ hz, a->r_ohm + t * (b->r_ohm - a->r_ohm), a->x_ohm + t * (b->x_ohm - a->x_ohm),
                         a->chip_r_ohm + t * (b->chip_r_ohm - a->chip_r_ohm), a->chip_x_ohm + t * (b->chip_x_ohm - a->chip_x_ohm),
                         a->ma_per_v + t * (b->ma_per_v - a->ma_per_v), a->deg + t * (b->deg - a->deg) };
    return true;
}

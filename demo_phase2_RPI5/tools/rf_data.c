/*
 * rf_data.c - writes the data file of the Smith and Bode pages (visual_lab/talk/data/rf_match.rfdata).
 *
 *   build/rf_data --network visual_lab/rf/network.conf [--copper visual_lab/rf/antenna_copper.conf]
 *                 [--team visual_lab/rf/team_sweep.conf | --team none] [--team-values visual_lab/rf/team_values.conf]
 *                 [--ufl proto1.s2p --ufl-check proto1_flipped.s2p --measured-on D | --ufl none]
 *                 --out FILE [--date D] [--s1p sweep.s1p --measured-on D] [--verify FILE]
 *
 * Without --s1p the file is computed from network.conf's values by the model (visual_lab/rf/rf_match.c):
 * the impedance after each part at 13.56 MHz (the Smith chart's path), the sweep from 11.56 to 15.56 MHz,
 * the same without the damping resistors, the figures, the +-1 pF outline, and the same network with the
 * coil computed from the copper. With --team it also carries the team's own Qucs simulation (its S[1,1]
 * as an impedance and its dB(S[4,3]) against its own peak, inside the band) and the values of the team's
 * work sheets (CONTRACT.md 5.19). With --s1p the input impedance is a network analyser's (a Touchstone
 * one-port file measured between RFO1 and RFO2); the antenna current and the path are then worked out
 * from that measurement and the schematic's parts, and the file says "measured". The first lines of the
 * file always say where its numbers come from. --verify writes nothing: it computes the file again and
 * compares it with FILE, all but its "made" line; status 1 when they differ (make check runs it).
 *
 * --ufl adds the team's network-analyser sweep (visual_lab/rf/measured/): a two-port Touchstone file
 * taken at the U.FL, which sits between the antenna switch (Q300, Q302) and the series capacitors.
 * S12 = S21 and S22 = S11 are assumed when the file holds them as zero (one sweep, as the team's own
 * calc_zdiff.py does), Sdd11 = (S11 - S12 - S21 + S22) / 2 and Zdiff = 2 Z0 (1 + Sdd11) / (1 - Sdd11):
 * the differential impedance toward the antenna, the model's z[RFM_UFL]. --ufl-check is the same
 * channel with the two ports swapped; the two must agree. The records then hold the measured curve,
 * the model's curve at the same point, the measurement carried to the chip's pins through the switch
 * and the EMC filter, the antenna current worked out from it, and the coil it implies.
 */
#include "../visual_lab/rf/rf_match.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.283185307179586476925286766559
#define MAX_POINTS 2048
#define MAX_SETTINGS 128
#define MAX_TEAM 1100

/* ---- the settings files: "key value # comment"; a value may be several words ---- */

typedef struct { char key[40]; char text[96]; double value; } Setting;
static Setting settings[MAX_SETTINGS];
static int setting_count;
static double coil_xy[64][2];
static int coil_count;

static bool read_conf(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "rf_data: cannot read %s\n", path);
        return false;
    }
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char key[40];
        int used = 0;
        if (sscanf(line, "%39s %n", key, &used) != 1) continue;
        char *text = line + used;
        text[strcspn(text, "\r\n")] = 0;
        for (size_t n = strlen(text); n > 0 && isspace((unsigned char)text[n - 1]); n--) text[n - 1] = 0;
        if (!text[0]) continue;
        if (!strcmp(key, "coil")) {
            double x, y;
            if (sscanf(text, "%lf %lf", &x, &y) == 2 && coil_count < 64) {
                coil_xy[coil_count][0] = x;
                coil_xy[coil_count++][1] = y;
            }
            continue;
        }
        Setting *s = NULL;
        for (int i = 0; i < setting_count; i++)
            if (!strcmp(settings[i].key, key)) s = &settings[i];
        if (!s && setting_count < MAX_SETTINGS) s = &settings[setting_count++];
        if (!s) continue;
        snprintf(s->key, sizeof s->key, "%s", key);
        snprintf(s->text, sizeof s->text, "%s", text);
        s->value = strtod(text, NULL);
    }
    fclose(f);
    return true;
}

static const Setting *find(const char *key)
{
    for (int i = 0; i < setting_count; i++)
        if (!strcmp(settings[i].key, key)) return &settings[i];
    return NULL;
}

static double number(const char *key, double fallback)
{
    const Setting *s = find(key);
    return s ? s->value : fallback;
}

static const char *word(const char *key, const char *fallback)
{
    const Setting *s = find(key);
    return s ? s->text : fallback;
}

static double mag(RfmComplex a) { return hypot(a.re, a.im); }
static double degrees(RfmComplex a) { return atan2(a.im, a.re) * 360 / TAU; }

/* ---- the team's Qucs extract (tools/rf_team.py): s11 as Hz re im, s43 as Hz dB ---- */

typedef struct {
    bool loaded;
    char source[160];
    double cs_pf, cp_pf, l_uh, zin_r, zin_x, reference;
    int s11_count, s43_count;
    double s11[MAX_TEAM][3], s43[MAX_TEAM][2];
} Team;
static Team team;

static bool read_team(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "rf_data: cannot read %s\n", path);
        return false;
    }
    char line[512];
    int s11_left = 0, s43_left = 0;
    team.reference = 50;
    if (!fgets(line, sizeof line, f) || strncmp(line, "TEAMSWEEP\t1", 11)) {
        fprintf(stderr, "rf_data: %s is not a TEAMSWEEP 1 file\n", path);
        fclose(f);
        return false;
    }
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        line[strcspn(line, "\r\n")] = 0;
        if (s11_left > 0) {
            double hz, re, im;
            if (sscanf(line, "%lf %lf %lf", &hz, &re, &im) == 3 && team.s11_count < MAX_TEAM) {
                team.s11[team.s11_count][0] = hz;
                team.s11[team.s11_count][1] = re;
                team.s11[team.s11_count++][2] = im;
            }
            s11_left--;
            continue;
        }
        if (s43_left > 0) {
            double hz, db;
            if (sscanf(line, "%lf %lf", &hz, &db) == 2 && team.s43_count < MAX_TEAM) {
                team.s43[team.s43_count][0] = hz;
                team.s43[team.s43_count++][1] = db;
            }
            s43_left--;
            continue;
        }
        char name[40];
        double value, other;
        if (sscanf(line, "s11 %d", &s11_left) == 1 || sscanf(line, "s43 %d", &s43_left) == 1) continue;
        if (sscanf(line, "zin %lf %lf", &value, &other) == 2) {
            team.zin_r = value;
            team.zin_x = other;
        } else if (sscanf(line, "param %39s %lf", name, &value) == 2) {
            if (!strcmp(name, "Cs1")) team.cs_pf = value * 1e12;
            if (!strcmp(name, "Cp1")) team.cp_pf = value * 1e12;
            if (!strcmp(name, "Lant1")) team.l_uh = value * 1e6;
            if (!strcmp(name, "Zmatch")) team.reference = value;
        } else if (!strncmp(line, "source\t", 7)) {
            /* "source  FILE  Qucs Dataset 1.0.7  DATE  N bytes  sha256 ..." -> "FILE, DATE" */
            char *field[6] = { 0 };
            int n = 0;
            for (char *p = line + 7; p && n < 6; n++) {
                field[n] = p;
                p = strchr(p, '\t');
                if (p) *p++ = 0;
            }
            if (n >= 3) snprintf(team.source, sizeof team.source, "%s, %s", field[0], field[2]);
        }
    }
    fclose(f);
    team.loaded = team.s11_count >= 16 && team.s43_count >= 16;
    if (!team.loaded) fprintf(stderr, "rf_data: %s holds too few points\n", path);
    return team.loaded;
}

/* The team's s43 at the sample nearest hz, in dB: how the team's own file reads a value at a
 * frequency (its Zrtoz is yvalue(..., 13560000), the 13.557 MHz sample). */
static double team_db_at(double hz)
{
    int best = 0;
    for (int i = 1; i < team.s43_count; i++)
        if (fabs(team.s43[i][0] - hz) < fabs(team.s43[best][0] - hz)) best = i;
    return team.s43[best][1];
}

/* Where the team's s43 crosses level, walking from sample k by step; linear between samples. */
static double team_crossing(int k, int step, double level)
{
    int i = k;
    while (i + step >= 0 && i + step < team.s43_count && team.s43[i + step][1] >= level) i += step;
    if (i + step < 0 || i + step >= team.s43_count) return 0;
    double f0 = team.s43[i][0], d0 = team.s43[i][1], f1 = team.s43[i + step][0], d1 = team.s43[i + step][1];
    return f0 + (level - d0) / (d1 - d0) * (f1 - f0);
}

/* ---- Touchstone one-port: "# MHz S RI R 50", then "f a b" lines; "!" starts a comment ---- */

typedef struct { double hz; RfmComplex z; } Measured;

static int read_s1p(const char *path, Measured *out, int max)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "rf_data: cannot read %s\n", path);
        return -1;
    }
    double unit = 1e9, reference = 50;
    char format[3] = "MA", line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *bang = strchr(line, '!');
        if (bang) *bang = 0;
        if (line[0] == '#') {
            for (char *token = strtok(line + 1, " \t\r\n"); token; token = strtok(NULL, " \t\r\n")) {
                for (char *c = token; *c; c++) *c = (char)toupper((unsigned char)*c);
                if (!strcmp(token, "HZ")) unit = 1;
                else if (!strcmp(token, "KHZ")) unit = 1e3;
                else if (!strcmp(token, "MHZ")) unit = 1e6;
                else if (!strcmp(token, "GHZ")) unit = 1e9;
                else if (!strcmp(token, "RI") || !strcmp(token, "MA") || !strcmp(token, "DB"))
                    snprintf(format, sizeof format, "%s", token);
                else if (!strcmp(token, "R")) {
                    token = strtok(NULL, " \t\r\n");
                    if (!token) break;
                    reference = strtod(token, NULL);
                } else if (!strcmp(token, "Y") || !strcmp(token, "Z") || !strcmp(token, "H") || !strcmp(token, "G")) {
                    fprintf(stderr, "rf_data: %s holds %s parameters; S is needed\n", path, token);
                    fclose(f);
                    return -1;
                }
            }
            continue;
        }
        double hz, a, b;
        if (sscanf(line, "%lf %lf %lf", &hz, &a, &b) != 3 || n >= max) continue;
        RfmComplex s;
        if (!strcmp(format, "RI")) s = (RfmComplex){ a, b };
        else {
            double size = !strcmp(format, "DB") ? pow(10, a / 20) : a, angle = b * TAU / 360;
            s = (RfmComplex){ size * cos(angle), size * sin(angle) };
        }
        if (hypot(1 - s.re, s.im) < 1e-9) continue;     /* an open circuit has no finite impedance */
        out[n].hz = hz * unit;
        out[n].z = rfm_from_gamma(s, reference);
        n++;
    }
    fclose(f);
    return n;
}

/* ---- Touchstone two-port at the U.FL: "# HZ S RI R 50", then "f S11 S21 S12 S22" (two numbers each) ---- */

/* The differential impedance of each line (see the header); -1 when the file cannot be read. */
static int read_s2p(const char *path, Measured *out, int max)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "rf_data: cannot read %s\n", path);
        return -1;
    }
    double unit = 1e9, reference = 50;
    char format[3] = "MA", line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *bang = strchr(line, '!');
        if (bang) *bang = 0;
        if (line[0] == '#') {
            for (char *token = strtok(line + 1, " \t\r\n"); token; token = strtok(NULL, " \t\r\n")) {
                for (char *c = token; *c; c++) *c = (char)toupper((unsigned char)*c);
                if (!strcmp(token, "HZ")) unit = 1;
                else if (!strcmp(token, "KHZ")) unit = 1e3;
                else if (!strcmp(token, "MHZ")) unit = 1e6;
                else if (!strcmp(token, "GHZ")) unit = 1e9;
                else if (!strcmp(token, "RI") || !strcmp(token, "MA") || !strcmp(token, "DB"))
                    snprintf(format, sizeof format, "%s", token);
                else if (!strcmp(token, "R")) {
                    token = strtok(NULL, " \t\r\n");
                    if (!token) break;
                    reference = strtod(token, NULL);
                }
            }
            continue;
        }
        double v[9];
        if (sscanf(line, "%lf %lf %lf %lf %lf %lf %lf %lf %lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                   &v[8]) != 9 || n >= max)
            continue;
        RfmComplex sp[4];   /* S11, S21, S12, S22: Touchstone's order for two ports */
        for (int k = 0; k < 4; k++) {
            double a = v[1 + 2 * k], b = v[2 + 2 * k];
            if (!strcmp(format, "RI")) sp[k] = (RfmComplex){ a, b };
            else {
                double size = !strcmp(format, "DB") ? pow(10, a / 20) : a, angle = b * TAU / 360;
                sp[k] = (RfmComplex){ size * cos(angle), size * sin(angle) };
            }
        }
        if (mag(sp[2]) == 0 && mag(sp[3]) == 0) {   /* one sweep: the reverse terms assumed symmetric */
            sp[2] = sp[1];
            sp[3] = sp[0];
        }
        RfmComplex sdd = { (sp[0].re - sp[2].re - sp[1].re + sp[3].re) / 2, (sp[0].im - sp[2].im - sp[1].im + sp[3].im) / 2 };
        if (hypot(1 - sdd.re, sdd.im) < 1e-9) continue;
        out[n].hz = v[0] * unit;
        out[n].z = rfm_from_gamma(sdd, 2 * reference);   /* the differential reference: 2 Z0 */
        n++;
    }
    fclose(f);
    return n;
}

/* The impedance of a measured list at hz, linear between its samples; false outside it. */
static bool measured_at(const Measured *m, int count, double hz, RfmComplex *z)
{
    for (int i = 1; i < count; i++) {
        if (m[i].hz < hz) continue;
        if (m[i - 1].hz > hz) return false;
        double t = (hz - m[i - 1].hz) / (m[i].hz - m[i - 1].hz);
        *z = (RfmComplex){ m[i - 1].z.re + t * (m[i].z.re - m[i - 1].z.re), m[i - 1].z.im + t * (m[i].z.im - m[i - 1].z.im) };
        return true;
    }
    return false;
}

/* Peak, 3 dB points, Q, carrier and sidebands read from sampled points (a measurement): the
 * largest sample, the 3 dB points linear between samples, tau of one resonance, 1 / (pi bandwidth). */
static bool sampled_figures(const RfmPoint *sweep, int count, const RfmPoint *carrier, RfmFigures *fig, const char *what)
{
    memset(fig, 0, sizeof *fig);
    int best = 0;
    for (int i = 0; i < count; i++)
        if (mag(sweep[i].coil_a_per_v) > mag(sweep[best].coil_a_per_v)) best = i;
    fig->peak_hz = sweep[best].hz;
    fig->peak_a_per_v = mag(sweep[best].coil_a_per_v);
    double half = fig->peak_a_per_v / sqrt(2.0);
    int a = best, b = best;
    while (a > 0 && mag(sweep[a].coil_a_per_v) > half) a--;
    while (b < count - 1 && mag(sweep[b].coil_a_per_v) > half) b++;
    if (mag(sweep[a].coil_a_per_v) > half || mag(sweep[b].coil_a_per_v) > half) {
        fprintf(stderr, "rf_data: %s does not fall 3 dB below its peak on both sides\n", what);
        return false;
    }
    double ya = mag(sweep[a].coil_a_per_v), ya1 = mag(sweep[a + 1].coil_a_per_v);
    double yb = mag(sweep[b].coil_a_per_v), yb1 = mag(sweep[b - 1].coil_a_per_v);
    fig->low_hz = sweep[a].hz + (half - ya) / (ya1 - ya) * (sweep[a + 1].hz - sweep[a].hz);
    fig->high_hz = sweep[b].hz - (half - yb) / (yb1 - yb) * (sweep[b].hz - sweep[b - 1].hz);
    fig->bandwidth_hz = fig->high_hz - fig->low_hz;
    fig->q = fig->peak_hz / fig->bandwidth_hz;
    fig->carrier_a_per_v = mag(carrier->coil_a_per_v);
    fig->carrier_db = 20 * log10(fig->carrier_a_per_v / fig->peak_a_per_v);
    fig->carrier_deg = degrees(carrier->coil_a_per_v);
    for (int side = 0; side < 2; side++) {
        double hz = RFM_CARRIER_HZ + (side ? 1 : -1) * RFM_SUBCARRIER_HZ;
        int k = 1;
        while (k < count - 1 && sweep[k].hz < hz) k++;
        double t = (hz - sweep[k - 1].hz) / (sweep[k].hz - sweep[k - 1].hz);
        double value = mag(sweep[k - 1].coil_a_per_v) + t * (mag(sweep[k].coil_a_per_v) - mag(sweep[k - 1].coil_a_per_v));
        fig->sideband_db[side] = 20 * log10(value / fig->carrier_a_per_v);
    }
    fig->natural_hz = fig->peak_hz;
    fig->tau_s = 1 / (TAU * 0.5 * fig->bandwidth_hz);
    return true;
}

/* ---- the file ---- */

typedef struct {
    const char *network, *copper, *team, *team_values, *out, *date, *s1p, *measured_on, *verify, *ufl, *ufl_check;
} Options;

static void usage(void)
{
    fprintf(stderr, "usage: rf_data --network FILE [--copper FILE] [--team FILE|none] [--team-values FILE]\n"
                    "               [--ufl FILE.s2p --ufl-check FILE.s2p --measured-on D | --ufl none]\n"
                    "               --out FILE [--date D] [--s1p FILE --measured-on D] [--verify FILE]\n");
}

/* The last part of a path, for the file's records (they name the committed copy, not a home folder). */
static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

/* Writes the whole data file to f. Returns false (with a message) when the network fails. */
static bool write_file(FILE *f, const Options *o)
{
    RfmNetwork n;
    rfm_design(&n);
    n.emc_l_h = number("emc_l_nh", 120) * 1e-9;
    n.emc_l_r_ohm = number("emc_l_r_ohm", 0.51);
    n.emc_c_f = number("emc_c_pf", 470) * 1e-12;
    n.rfi_top_f = number("rfi_top_pf", 10) * 1e-12;
    n.rfi_bottom_f = number("rfi_bottom_pf", 47) * 1e-12;
    n.extra_c_f = number("extra_c_pf", 0) * 1e-12;
    n.switch_r_ohm = number("switch_r_ohm", 1.6);
    double series_fitted = number("series_c_pf", 56), series_trim = number("series_trim_pf", 11);
    double parallel_fitted = number("parallel_c_pf", 91), parallel_trim = number("parallel_trim_pf", 11);
    n.series_c_f = (series_fitted + series_trim) * 1e-12;
    n.parallel_c_f = (parallel_fitted + parallel_trim) * 1e-12;
    n.damping_r_ohm = number("damping_r_ohm", 3.3);
    n.driver_r_ohm = number("driver_r_ohm", 0);
    bool use_copper = !strcmp(word("antenna", "design"), "copper");
    double design_l = number("design_l_uh", 1.616) * 1e-6, design_r = number("design_r_ohm", 1.21);
    double design_c = number("design_c_pf", 2.304) * 1e-12;
    double copper_l = number("copper_l_uh", 0) * 1e-6, copper_r = number("copper_r_ohm", 0);
    double copper_dc = number("copper_r_dc_ohm", 0), copper_exponent = number("copper_r_exponent", 0);
    if (use_copper && !(copper_l > 0 && copper_r > 0)) {
        fprintf(stderr, "rf_data: antenna copper asked for, but copper_l_uh / copper_r_ohm are missing (--copper)\n");
        return false;
    }
    n.ant_l_h = use_copper ? copper_l : design_l;
    n.ant_r_ohm = use_copper ? copper_r : design_r;
    n.ant_c_f = design_c;
    n.ant_r_exponent = use_copper ? copper_exponent : 0;
    if (!rfm_valid(&n)) {
        fprintf(stderr, "rf_data: the network's values are not usable\n");
        return false;
    }
    double z0 = number("z0_ohm", 50), low = number("band_low_mhz", 11.56) * 1e6, high = number("band_high_mhz", 15.56) * 1e6;
    int points = (int)number("points", 801);
    if (points < 16) points = 16;
    if (points > MAX_POINTS) points = MAX_POINTS;
    RfmComplex target = { number("target_r_ohm", 25), number("target_x_ohm", -6) };
    double tolerance = number("tolerance_pf", 1) * 1e-12;

    /* The sweep: computed, or the analyser's impedance with the current worked out behind it. */
    static RfmPoint sweep[MAX_POINTS];
    static Measured measured[MAX_POINTS];
    int count = 0;
    RfmPoint carrier;
    if (o->s1p) {
        int m = read_s1p(o->s1p, measured, MAX_POINTS);
        if (m < 0) return false;
        for (int i = 0; i < m; i++)
            if (measured[i].hz >= low && measured[i].hz <= high && count < MAX_POINTS &&
                rfm_from_input(&n, measured[i].hz, measured[i].z, &sweep[count]))
                count++;
        if (count < 16) {
            fprintf(stderr, "rf_data: %s has %d usable points between %.2f and %.2f MHz; 16 are needed\n",
                    o->s1p, count, low / 1e6, high / 1e6);
            return false;
        }
        int k = 1;
        while (k < count - 1 && sweep[k].hz < RFM_CARRIER_HZ) k++;
        if (sweep[k - 1].hz > RFM_CARRIER_HZ || sweep[k].hz < RFM_CARRIER_HZ) {
            fprintf(stderr, "rf_data: %s does not cover 13.56 MHz\n", o->s1p);
            return false;
        }
        double t = (RFM_CARRIER_HZ - sweep[k - 1].hz) / (sweep[k].hz - sweep[k - 1].hz);
        RfmComplex a = sweep[k - 1].z[RFM_EMC_L], b = sweep[k].z[RFM_EMC_L];
        rfm_from_input(&n, RFM_CARRIER_HZ, (RfmComplex){ a.re + t * (b.re - a.re), a.im + t * (b.im - a.im) }, &carrier);
    } else {
        for (int i = 0; i < points; i++) sweep[count++] = rfm_solve(&n, low + (high - low) * i / (points - 1));
        carrier = rfm_solve(&n, RFM_CARRIER_HZ);
    }

    /* Figures. Computed: from the model itself. Measured: read from the sweep's samples. */
    RfmFigures fig, ghost;
    RfmNetwork bare = n;
    bare.damping_r_ohm = 0;
    if (!rfm_figures(&bare, 10e6, 18e6, &ghost)) {
        fprintf(stderr, "rf_data: no resonance found without the damping resistors\n");
        return false;
    }
    if (!o->s1p) {
        if (!rfm_figures(&n, 10e6, 18e6, &fig)) {
            fprintf(stderr, "rf_data: no resonance found\n");
            return false;
        }
    } else if (!sampled_figures(sweep, count, &carrier, &fig, "the measured sweep")) {
        return false;
    }
    double implied_l = 0, implied_r = 0;
    rfm_implied_coil(&n, RFM_CARRIER_HZ, target, &implied_l, &implied_r);

    /* The same network with the coil computed from the copper (rf_check.md 4.2). */
    RfmPoint copper_point = { 0 };
    RfmFigures copper_fig = { 0 };
    bool have_copper = copper_l > 0 && copper_r > 0;
    if (have_copper) {
        RfmNetwork c = n;
        c.ant_l_h = copper_l;
        c.ant_r_ohm = copper_r;
        c.ant_r_exponent = copper_exponent;
        copper_point = rfm_solve(&c, RFM_CARRIER_HZ);
        have_copper = rfm_figures(&c, 10e6, 18e6, &copper_fig);
    }

    /* The team's measurement at the U.FL (between the switch and the series capacitors), with the
     * flipped file as the check, carried through the schematic by the model. */
    static Measured ufl[MAX_POINTS], flipped[MAX_POINTS];
    static RfmPoint ufl_sweep[MAX_POINTS];
    int ufl_count = 0, ufl_points = 0, flipped_count = 0;
    RfmComplex ufl_carrier = { 0 }, flipped_carrier = { 0 };
    RfmPoint ufl_at_carrier = { 0 };
    RfmFigures ufl_fig = { 0 };
    double ufl_agree = 0, ufl_zero_hz = 0, ufl_coil_l = 0, ufl_coil_r = 0;
    bool have_ufl = o->ufl != NULL;
    if (have_ufl) {
        ufl_count = read_s2p(o->ufl, ufl, MAX_POINTS);
        flipped_count = o->ufl_check ? read_s2p(o->ufl_check, flipped, MAX_POINTS) : 0;
        if (ufl_count < 16 || (o->ufl_check && flipped_count < 16)) {
            fprintf(stderr, "rf_data: the U.FL sweep needs 16 or more points in each file\n");
            return false;
        }
        if (!measured_at(ufl, ufl_count, RFM_CARRIER_HZ, &ufl_carrier) ||
            !rfm_from_ufl(&n, RFM_CARRIER_HZ, ufl_carrier, &ufl_at_carrier)) {
            fprintf(stderr, "rf_data: %s does not cover 13.56 MHz\n", o->ufl);
            return false;
        }
        rfm_implied_coil_ufl(&n, RFM_CARRIER_HZ, ufl_carrier, &ufl_coil_l, &ufl_coil_r);
        for (int i = 0; i < ufl_count; i++) {
            if (ufl[i].hz < low || ufl[i].hz > high) continue;
            if (ufl_points < MAX_POINTS && rfm_from_ufl(&n, ufl[i].hz, ufl[i].z, &ufl_sweep[ufl_points])) ufl_points++;
            if (i > 0 && ufl[i - 1].hz >= low && !(ufl_zero_hz > 0) && (ufl[i - 1].z.im < 0) != (ufl[i].z.im < 0))
                ufl_zero_hz = ufl[i - 1].hz + ufl[i - 1].z.im / (ufl[i - 1].z.im - ufl[i].z.im) * (ufl[i].hz - ufl[i - 1].hz);
            RfmComplex other;   /* the flipped file at the same frequency */
            if (o->ufl_check && measured_at(flipped, flipped_count, ufl[i].hz, &other)) {
                double d = hypot(other.re - ufl[i].z.re, other.im - ufl[i].z.im);
                if (100 * d / mag(ufl[i].z) > ufl_agree) ufl_agree = 100 * d / mag(ufl[i].z);   /* per cent of |Z| */
                if (d > 0.05 * mag(ufl[i].z) + 1) {
                    fprintf(stderr, "rf_data: %s and %s differ by %.1f ohm at %.3f MHz\n", o->ufl, o->ufl_check, d, ufl[i].hz / 1e6);
                    return false;
                }
            }
        }
        if (o->ufl_check) measured_at(flipped, flipped_count, RFM_CARRIER_HZ, &flipped_carrier);
        RfmPoint at = ufl_at_carrier;
        if (ufl_points < 16 || !sampled_figures(ufl_sweep, ufl_points, &at, &ufl_fig, "the U.FL sweep")) {
            fprintf(stderr, "rf_data: the U.FL sweep has %d points in the band; 16 are needed\n", ufl_points);
            return false;
        }
    }

    /* ---- the records ---- */
    double note_series = number("note_series_pf", 67), note_parallel = number("note_parallel_pf", 102);
    bool note_totals = fabs(series_fitted + series_trim - note_series) < 1e-9 &&
                       fabs(parallel_fitted + parallel_trim - note_parallel) < 1e-9;
    double bought_series_trim = number("bought_series_trim_pf", -1), bought_parallel_trim = number("bought_parallel_trim_pf", -1);

    fprintf(f, "RFDATA\t1\n");
    fprintf(f, "# Matching network of one RFID antenna channel. Written by tools/rf_data.c (make rf_data); do not edit by hand.\n");
    fprintf(f, "source\t%s\n", o->s1p ? "measured" : "computed");
    /* The claim every picture shows: what the curves are, from what (CONTRACT.md 5.19, rf_check.md 4.1). */
    bool fitted = bought_series_trim >= 0 && fabs(series_trim - bought_series_trim) < 1e-9 &&
                  fabs(parallel_trim - bought_parallel_trim) < 1e-9;
    const char *capacitors = note_totals ? "sheet note's capacitor totals" : fitted ? "the trims fitted on the boards"
                                                                                    : "network.conf's capacitors";
    if (o->s1p)
        fprintf(f, "claim\tMeasured with a network analyser%s%s. Antenna current worked out from it and the schematic.\n",
                o->measured_on[0] ? " on " : "", o->measured_on);
    else if (have_ufl)
        fprintf(f, "claim\tMeasured with a network analyser at the U.FL%s%s; antenna current worked out from it.\n",
                o->measured_on[0] ? ", " : "", o->measured_on);
    else if (team.loaded)
        fprintf(f, "claim\tComputed, not measured: our model%s and the team's Qucs simulation, both with the trim capacitors fitted.\n",
                use_copper ? " (the coil from its copper)" : "");
    else
        fprintf(f, "claim\tComputed from the design files: %s, %s. Not measured.\n", capacitors,
                use_copper ? "the coil from its copper" : "stated antenna values");
    fprintf(f, "made\t%s by tools/rf_data, model rf_match 1\n", o->date);
    fprintf(f, "origin\tParts: Antenna.SchDoc and EMC_Filter.SchDoc (RFID Chess Squares), one of four antenna channels\n");
    fprintf(f, "origin\tSeries %g pF = %g fitted + %g trim; parallel %g pF = %g fitted + %g trim (the sheet note: %g pF, %g pF)\n",
            series_fitted + series_trim, series_fitted, series_trim, parallel_fitted + parallel_trim, parallel_fitted,
            parallel_trim, note_series, note_parallel);
    if (use_copper)
        fprintf(f, "origin\tAntenna: %g uH, %g ohm computed from the copper (antenna_copper.conf); %g pF from ANT300\n",
                n.ant_l_h * 1e6, n.ant_r_ohm, n.ant_c_f * 1e12);
    else
        fprintf(f, "origin\tAntenna: %g uH, %g ohm, %g pF, the values on ANT300 in Antenna.SchDoc (the team's antenna sheet)\n",
                n.ant_l_h * 1e6, n.ant_r_ohm, n.ant_c_f * 1e12);
    fprintf(f, "origin\tLosses: switch FETs %g ohm each (the part's stated maximum), EMC inductors %g ohm each\n",
            n.switch_r_ohm, n.emc_l_r_ohm);
    fprintf(f, "origin\tDriver: %s\n", n.driver_r_ohm > 0 ? "with the output resistance of network.conf"
                                                         : "an ideal voltage source (its resistance is not in the design files)");
    if (team.loaded) fprintf(f, "origin\tThe team's Qucs simulation: %s (final/team_data/antenna_prj)\n", team.source);
    if (bought_series_trim >= 0 && bought_parallel_trim >= 0)
        fprintf(f, "origin\tThe team's purchase list: C303, C306 %g pF; C302, C305 %g pF (BOM_RFID_Chess_Squares.xlsx)\n",
                bought_series_trim, bought_parallel_trim);
    if (o->s1p) fprintf(f, "origin\tMeasurement: %s\n", o->s1p);
    if (have_ufl)
        fprintf(f, "origin\tMeasured at the U.FL (between Q300/Q302 and C300/C307): %s%s%s, the team's NanoVNA sweep\n",
                base_name(o->ufl), o->ufl_check ? " and " : "", o->ufl_check ? base_name(o->ufl_check) : "");

    /* What the charts assume for the four trims, and where that comes from (rf_check.md 4.1). */
    char trims[2][96];
    if (fabs(series_trim - parallel_trim) < 1e-9)
        snprintf(trims[0], sizeof trims[0], "TRIMS C302 C303 C305 C306: %g pF%s", series_trim, fitted ? "" : " ASSUMED");
    else
        snprintf(trims[0], sizeof trims[0], "TRIMS C303 C306: %g pF, C302 C305: %g pF%s", series_trim, parallel_trim,
                 fitted ? "" : " ASSUMED");
    if (fitted)
        snprintf(trims[1], sizeof trims[1], "(as fitted on the boards: the team's parts list)");
    else if (bought_series_trim >= 0 && bought_parallel_trim >= 0)
        snprintf(trims[1], sizeof trims[1], "(%s; fitted: %g / %g pF)", note_totals ? "sheet note's totals" : "network.conf",
                 bought_parallel_trim, bought_series_trim);
    else
        snprintf(trims[1], sizeof trims[1], "(%s; drawn DNP)", note_totals ? "sheet note's totals" : "network.conf");
    fprintf(f, "trims\t%s\t%s\n", trims[0], trims[1]);

    fprintf(f, "z0\t%g\ncarrier_hz\t%.0f\nsubcarrier_hz\t%.0f\ntarget\t%g\t%g\n", z0, RFM_CARRIER_HZ, RFM_SUBCARRIER_HZ,
            target.re, target.im);

    /* The seven nodes: the impedance after each part at the carrier, with its parts and value. */
    char value[RFM_NODES][64];
    snprintf(value[0], 64, "%.4g uH  %.3g ohm  %.2g pF", n.ant_l_h * 1e6, n.ant_r_ohm, n.ant_c_f * 1e12);
    snprintf(value[1], 64, "2 x %g ohm", n.damping_r_ohm);
    if (parallel_trim > 0) snprintf(value[2], 64, "2 x (%g+%g) pF", parallel_fitted, parallel_trim);
    else snprintf(value[2], 64, "2 x %g pF", parallel_fitted);
    if (series_trim > 0) snprintf(value[3], 64, "2 x (%g+%g) pF", series_fitted, series_trim);
    else snprintf(value[3], 64, "2 x %g pF", series_fitted);
    snprintf(value[4], 64, "2 x %g ohm", n.switch_r_ohm);
    snprintf(value[5], 64, "2 x %g pF", n.emc_c_f * 1e12);
    snprintf(value[6], 64, "2 x %g nH", n.emc_l_h * 1e9);
    static const char *const parts[RFM_NODES] = {
        "ANT300", "R301 R305", "C301+C302 C304+C305", "C300+C303 C307+C306", "Q300 Q302", "C700 C703", "L700 L701",
    };
    static const char *const names[RFM_NODES] = {
        "ANTENNA", "DAMPING RESISTORS", "PARALLEL CAPACITORS", "SERIES CAPACITORS", "ANTENNA SWITCH",
        "EMC CAPACITORS", "EMC INDUCTORS",
    };
    for (int i = 0; i < RFM_NODES; i++)
        fprintf(f, "node\t%d\t%.4f\t%.4f\t%d\t%s\t%s\t%s\n", i, carrier.z[i].re, carrier.z[i].im, rfm_node_across(i) ? 1 : 0,
                parts[i], value[i], names[i]);
    /* The measuring point: the impedance it sees is the one after this node (rf_match.h, RFM_UFL). */
    fprintf(f, "ufl_node\t%d\tU.FL\tbetween the antenna switch Q300 Q302 and the series capacitors C300 C307\n", RFM_UFL);

    fprintf(f, "figure\tpeak_hz\t%.0f\nfigure\tpeak_ma_per_v\t%.3f\nfigure\tlow_hz\t%.0f\nfigure\thigh_hz\t%.0f\n",
            fig.peak_hz, fig.peak_a_per_v * 1e3, fig.low_hz, fig.high_hz);
    fprintf(f, "figure\tbandwidth_hz\t%.0f\nfigure\tq\t%.3f\nfigure\tcarrier_db\t%.3f\nfigure\tcarrier_deg\t%.2f\n",
            fig.bandwidth_hz, fig.q, fig.carrier_db, fig.carrier_deg);
    fprintf(f, "figure\tsideband_low_db\t%.3f\nfigure\tsideband_high_db\t%.3f\nfigure\tnatural_hz\t%.0f\nfigure\ttau_s\t%.5g\n",
            fig.sideband_db[0], fig.sideband_db[1], fig.natural_hz, fig.tau_s);
    fprintf(f, "figure\tmismatch_db\t%.2f\n", rfm_mismatch_db(carrier.z[RFM_EMC_L], target));
    double ghost_carrier = mag(rfm_solve(&bare, RFM_CARRIER_HZ).coil_a_per_v);
    fprintf(f, "figure\tghost_peak_hz\t%.0f\nfigure\tghost_peak_db\t%.3f\nfigure\tghost_bandwidth_hz\t%.0f\n",
            ghost.peak_hz, 20 * log10(ghost.peak_a_per_v / fig.peak_a_per_v), ghost.bandwidth_hz);
    fprintf(f, "figure\tghost_q\t%.3f\nfigure\tghost_tau_s\t%.5g\nfigure\tghost_carrier_db\t%.3f\n", ghost.q, ghost.tau_s,
            20 * log10(ghost_carrier / fig.carrier_a_per_v));
    fprintf(f, "figure\tpause_s\t%.6g\n", 32 / RFM_CARRIER_HZ);
    fprintf(f, "figure\tdesign_l_h\t%.6g\nfigure\tdesign_r_ohm\t%.6g\nfigure\tdesign_c_f\t%.6g\n", design_l, design_r, design_c);
    fprintf(f, "figure\ttarget_l_h\t%.6g\nfigure\ttarget_r_ohm\t%.6g\n", implied_l, implied_r);
    if (copper_l > 0)
        fprintf(f, "figure\tcopper_l_h\t%.6g\nfigure\tcopper_r_ohm\t%.6g\nfigure\tcopper_r_dc_ohm\t%.6g\n", copper_l, copper_r, copper_dc);
    if (have_copper)
        fprintf(f, "figure\tcopper_zin_r\t%.4f\nfigure\tcopper_zin_x\t%.4f\nfigure\tcopper_peak_hz\t%.0f\n",
                copper_point.z[RFM_EMC_L].re, copper_point.z[RFM_EMC_L].im, copper_fig.peak_hz);
    fprintf(f, "figure\tseries_fitted_pf\t%g\nfigure\tseries_trim_pf\t%g\nfigure\tparallel_fitted_pf\t%g\nfigure\tparallel_trim_pf\t%g\n",
            series_fitted, series_trim, parallel_fitted, parallel_trim);
    if (use_copper) fprintf(f, "figure\tantenna_copper\t1\n");   /* the charts' coil is the copper's (no separate copper row) */

    /* The team's values and simulation (CONTRACT.md 5.19). */
    static const char *const team_keys[][3] = {
        { "team_x_ohm", "team_x_ohm", "1" }, { "team_r_ohm", "team_r_ohm", "1" }, { "team_srf_mhz", "team_srf_hz", "1e6" },
        { "team_wheeler_l_uh", "team_wheeler_l_h", "1e-6" }, { "bought_series_c_pf", "bought_series_c_pf", "1" },
        { "bought_parallel_c_pf", "bought_parallel_c_pf", "1" }, { "bought_series_trim_pf", "bought_series_trim_pf", "1" },
        { "bought_parallel_trim_pf", "bought_parallel_trim_pf", "1" },
    };
    for (size_t i = 0; i < sizeof team_keys / sizeof *team_keys; i++) {
        const Setting *s = find(team_keys[i][0]);
        if (s) fprintf(f, "figure\t%s\t%.8g\n", team_keys[i][1], s->value * strtod(team_keys[i][2], NULL));
    }
    if (team.loaded) {
        int k = 0;
        for (int i = 0; i < team.s43_count; i++)
            if (team.s43[i][1] > team.s43[k][1]) k = i;
        double peak = team.s43[k][1];
        fprintf(f, "team\tSimulated by the team in Qucs (%s): Cs %g pF, Cp %g pF, antenna %g uH.\n", team.source,
                team.cs_pf, team.cp_pf, team.l_uh);
        fprintf(f, "figure\tteam_zin_r\t%.4f\nfigure\tteam_zin_x\t%.4f\nfigure\tteam_peak_hz\t%.0f\n", team.zin_r, team.zin_x, team.s43[k][0]);
        fprintf(f, "figure\tteam_carrier_db\t%.3f\nfigure\tteam_low_hz\t%.0f\nfigure\tteam_high_hz\t%.0f\n",
                team_db_at(RFM_CARRIER_HZ) - peak, team_crossing(k, -1, peak - 3), team_crossing(k, 1, peak - 3));
        fprintf(f, "figure\tteam_cs_pf\t%g\nfigure\tteam_cp_pf\t%g\n", team.cs_pf, team.cp_pf);
        int inside = 0;
        for (int i = 0; i < team.s11_count; i++) inside += team.s11[i][0] >= low && team.s11[i][0] <= high;
        fprintf(f, "team_z\t%d\n", inside);
        for (int i = 0; i < team.s11_count; i++) {
            if (team.s11[i][0] < low || team.s11[i][0] > high) continue;
            RfmComplex z = rfm_from_gamma((RfmComplex){ team.s11[i][1], team.s11[i][2] }, team.reference);
            fprintf(f, "%.0f\t%.4f\t%.4f\n", team.s11[i][0], z.re, z.im);
        }
        inside = 0;
        for (int i = 0; i < team.s43_count; i++) inside += team.s43[i][0] >= low && team.s43[i][0] <= high;
        fprintf(f, "team_t\t%d\n", inside);
        for (int i = 0; i < team.s43_count; i++)
            if (team.s43[i][0] >= low && team.s43[i][0] <= high)
                fprintf(f, "%.0f\t%.4f\n", team.s43[i][0], team.s43[i][1] - peak);
    }

    /* The model's impedance at the U.FL over the band (every 4th point), measured or not. */
    int model_points = (points + 3) / 4;
    fprintf(f, "ufl_model\t%d\n", model_points);
    for (int i = 0; i < points; i += 4) {
        RfmPoint p = rfm_solve(&n, low + (high - low) * i / (points - 1));
        fprintf(f, "%.0f\t%.4f\t%.4f\n", p.hz, p.z[RFM_UFL].re, p.z[RFM_UFL].im);
    }
    if (have_ufl) {
        fprintf(f, "ufl\tMeasured by the team with a NanoVNA at the U.FL%s%s (%s, two ports, S12 = S21 and S22 = S11 assumed)\n",
                o->measured_on[0] ? ", " : "", o->measured_on, base_name(o->ufl));
        RfmPoint model_ufl = rfm_solve(&n, RFM_CARRIER_HZ);
        fprintf(f, "figure\tufl_meas_r\t%.4f\nfigure\tufl_meas_x\t%.4f\n", ufl_carrier.re, ufl_carrier.im);
        if (o->ufl_check)
            fprintf(f, "figure\tufl_flip_r\t%.4f\nfigure\tufl_flip_x\t%.4f\nfigure\tufl_agree_pct\t%.4f\n", flipped_carrier.re,
                    flipped_carrier.im, ufl_agree);
        fprintf(f, "figure\tufl_model_r\t%.4f\nfigure\tufl_model_x\t%.4f\n", model_ufl.z[RFM_UFL].re, model_ufl.z[RFM_UFL].im);
        fprintf(f, "figure\tufl_chip_r\t%.4f\nfigure\tufl_chip_x\t%.4f\n", ufl_at_carrier.z[RFM_EMC_L].re, ufl_at_carrier.z[RFM_EMC_L].im);
        fprintf(f, "figure\tufl_coil_l_h\t%.6g\nfigure\tufl_coil_r_ohm\t%.6g\nfigure\tufl_zero_hz\t%.0f\n", ufl_coil_l, ufl_coil_r,
                ufl_zero_hz);
        fprintf(f, "figure\tmeas_peak_hz\t%.0f\nfigure\tmeas_peak_ma_per_v\t%.3f\nfigure\tmeas_low_hz\t%.0f\nfigure\tmeas_high_hz\t%.0f\n",
                ufl_fig.peak_hz, ufl_fig.peak_a_per_v * 1e3, ufl_fig.low_hz, ufl_fig.high_hz);
        fprintf(f, "figure\tmeas_bandwidth_hz\t%.0f\nfigure\tmeas_q\t%.3f\nfigure\tmeas_carrier_db\t%.3f\nfigure\tmeas_tau_s\t%.5g\n",
                ufl_fig.bandwidth_hz, ufl_fig.q, ufl_fig.carrier_db, ufl_fig.tau_s);
        fprintf(f, "figure\tmeas_sideband_low_db\t%.3f\nfigure\tmeas_sideband_high_db\t%.3f\n", ufl_fig.sideband_db[0],
                ufl_fig.sideband_db[1]);
        fprintf(f, "ufl_sweep\t%d\n", ufl_points);
        for (int i = 0; i < ufl_points; i++)
            fprintf(f, "%.0f\t%.4f\t%.4f\t%.4f\t%.4f\t%.4f\t%.3f\n", ufl_sweep[i].hz, ufl_sweep[i].z[RFM_UFL].re,
                    ufl_sweep[i].z[RFM_UFL].im, ufl_sweep[i].z[RFM_EMC_L].re, ufl_sweep[i].z[RFM_EMC_L].im,
                    mag(ufl_sweep[i].coil_a_per_v) * 1e3, degrees(ufl_sweep[i].coil_a_per_v));
    }

    /* The input with both capacitances at the corners and along the edges of +-tolerance. */
    enum { EDGE = 10 };
    fprintf(f, "tolerance\t%d\n", 4 * EDGE);
    for (int k = 0; k < 4 * EDGE; k++) {
        int side = k / EDGE;
        double u = (k % EDGE) / (double)EDGE * 2 - 1;
        double a = side == 0 ? u : side == 1 ? 1 : side == 2 ? -u : -1;
        double b = side == 0 ? -1 : side == 1 ? u : side == 2 ? 1 : -u;
        RfmNetwork v = n;
        v.series_c_f += a * tolerance;
        v.parallel_c_f += b * tolerance;
        RfmPoint p = rfm_solve(&v, RFM_CARRIER_HZ);
        fprintf(f, "%.4f\t%.4f\n", p.z[RFM_EMC_L].re, p.z[RFM_EMC_L].im);
    }
    fprintf(f, "sweep\t%d\n", count);
    for (int i = 0; i < count; i++)
        fprintf(f, "%.0f\t%.4f\t%.4f\t%.4f\t%.3f\n", sweep[i].hz, sweep[i].z[RFM_EMC_L].re, sweep[i].z[RFM_EMC_L].im,
                mag(sweep[i].coil_a_per_v) * 1e3, degrees(sweep[i].coil_a_per_v));
    fprintf(f, "ghost\t%d\n", points);
    for (int i = 0; i < points; i++) {
        RfmPoint p = rfm_solve(&bare, low + (high - low) * i / (points - 1));
        fprintf(f, "%.0f\t%.4f\t%.3f\n", p.hz, mag(p.coil_a_per_v) * 1e3, degrees(p.coil_a_per_v));
    }
    if (coil_count) {
        fprintf(f, "coil\t%d\n", coil_count);
        for (int i = 0; i < coil_count; i++) fprintf(f, "%.3f\t%.3f\n", coil_xy[i][0], coil_xy[i][1]);
    }
    fprintf(f, "end\n");
    printf("rf_data: %s: input %.2f %+.2fj ohm at 13.56 MHz, peak %.3f MHz, Q %.1f, bandwidth %.0f kHz, "
           "sidebands %+.1f / %+.1f dB%s\n", o->s1p ? "measured" : "computed", carrier.z[RFM_EMC_L].re, carrier.z[RFM_EMC_L].im,
           fig.peak_hz / 1e6, fig.q, fig.bandwidth_hz / 1e3, fig.sideband_db[0], fig.sideband_db[1],
           team.loaded ? "; with the team's simulation" : "");
    if (have_ufl)
        printf("rf_data: at the U.FL, 13.56 MHz: measured %.2f %+.2fj ohm (flipped %.2f %+.2fj, files within %.2f %% of |Z| in the band), model %.2f %+.2fj;"
               " at the chip %.2f %+.2fj; coil %.3f uH %.2f ohm; current peak %.3f MHz, Q %.1f\n",
               ufl_carrier.re, ufl_carrier.im, flipped_carrier.re, flipped_carrier.im, ufl_agree, carrier.z[RFM_UFL].re,
               carrier.z[RFM_UFL].im, ufl_at_carrier.z[RFM_EMC_L].re, ufl_at_carrier.z[RFM_EMC_L].im, ufl_coil_l * 1e6, ufl_coil_r,
               ufl_fig.peak_hz / 1e6, ufl_fig.q);
    return true;
}

/* Compares two files line by line, all but their "made" lines. */
static bool same_but_made(FILE *a, FILE *b)
{
    char la[512], lb[512];
    for (;;) {
        char *ra = fgets(la, sizeof la, a), *rb = fgets(lb, sizeof lb, b);
        while (ra && !strncmp(la, "made\t", 5)) ra = fgets(la, sizeof la, a);
        while (rb && !strncmp(lb, "made\t", 5)) rb = fgets(lb, sizeof lb, b);
        if (!ra || !rb) return !ra && !rb;
        if (strcmp(la, lb)) {
            fprintf(stderr, "rf_data: first difference:\n  file: %s  now:  %s", lb, la);
            return false;
        }
    }
}

int main(int argc, char **argv)
{
    Options o = { .date = "undated", .measured_on = "" };
    for (int i = 1; i < argc; i += 2) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) { usage(); return 2; }
        if (!strcmp(a, "--network")) o.network = v;
        else if (!strcmp(a, "--copper")) o.copper = v;
        else if (!strcmp(a, "--team")) o.team = v;
        else if (!strcmp(a, "--team-values")) o.team_values = v;
        else if (!strcmp(a, "--out")) o.out = v;
        else if (!strcmp(a, "--date")) o.date = v;
        else if (!strcmp(a, "--s1p")) o.s1p = v;
        else if (!strcmp(a, "--measured-on")) o.measured_on = v;
        else if (!strcmp(a, "--verify")) o.verify = v;
        else if (!strcmp(a, "--ufl")) o.ufl = v;
        else if (!strcmp(a, "--ufl-check")) o.ufl_check = v;
        else { fprintf(stderr, "rf_data: unknown option %s\n", a); usage(); return 2; }
    }
    if (!o.network || (!o.out && !o.verify)) { usage(); return 2; }
    bool no_team = o.team && !strcmp(o.team, "none");
    if (o.ufl && !strcmp(o.ufl, "none")) o.ufl = o.ufl_check = NULL;   /* --ufl none: no measurement records */
    if (!read_conf(o.network) || (o.copper && !read_conf(o.copper))) return 1;
    if (!no_team && o.team_values && !read_conf(o.team_values)) return 1;
    if (!no_team && o.team && !read_team(o.team)) return 1;

    if (o.verify) {
        FILE *now = tmpfile(), *was = fopen(o.verify, "r");
        if (!now || !was) {
            fprintf(stderr, "rf_data: cannot compare with %s\n", o.verify);
            return 1;
        }
        if (!write_file(now, &o)) return 1;
        rewind(now);
        bool same = same_but_made(now, was);
        fclose(now);
        fclose(was);
        printf("rf_data: %s %s\n", o.verify, same ? "matches network.conf and the model" : "is STALE: run make rf_data");
        return same ? 0 : 1;
    }
    FILE *f = fopen(o.out, "w");
    if (!f) {
        fprintf(stderr, "rf_data: cannot write %s\n", o.out);
        return 1;
    }
    bool ok = write_file(f, &o);
    if (fclose(f) || !ok) {
        fprintf(stderr, "rf_data: %s not written\n", o.out);
        remove(o.out);
        return 1;
    }
    printf("rf_data: wrote %s\n", o.out);
    return 0;
}

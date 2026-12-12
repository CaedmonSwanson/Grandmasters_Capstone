/*
 * rf_match.c - the matching network of one RFID antenna channel (rf_match.h): the ladder
 * between the reader chip's pins and the coil, solved at any frequency, walked backwards
 * from a measured input, and searched for its resonance, bandwidth and ring-down.
 *
 * The ladder between RFO1 and RFO2 (every series part twice, every capacitor to ground at
 * half its value, because the two mirrored halves return at the midpoint):
 *
 *   source -[2 Rdrv]- pins -[2 (Rl + jwL0)]--+--[2 Rsw]--o--[2/jwC1]--+--[2 Rq]--+
 *                                            |           U.FL         |          |
 *                                jw (C0 + Crfi + Cextra)/2         jw C2/2     antenna
 *
 * The antenna is (Ra + jwLa) in parallel with Ca. Phasors use exp(+jwt). The team's U.FL
 * measuring point is the node between the series capacitor and the switch (RFM_UFL). An independent
 * reviewer solved the same network with two solvers of their own (rf_check.md) and got every
 * number of the test to the last printed digit.
 */
#include "rf_match.h"

#include <math.h>
#include <string.h>

#define TAU 6.283185307179586476925286766559

/* ---- complex arithmetic ---- */

static RfmComplex cx(double re, double im) { return (RfmComplex){ re, im }; }
static RfmComplex add(RfmComplex a, RfmComplex b) { return cx(a.re + b.re, a.im + b.im); }
static RfmComplex sub(RfmComplex a, RfmComplex b) { return cx(a.re - b.re, a.im - b.im); }
static RfmComplex scale(RfmComplex a, double k) { return cx(a.re * k, a.im * k); }
static double magnitude(RfmComplex a) { return hypot(a.re, a.im); }

static RfmComplex mul(RfmComplex a, RfmComplex b)
{
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}

static RfmComplex divide(RfmComplex a, RfmComplex b)
{
    double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}

static RfmComplex inverse(RfmComplex a) { return divide(cx(1, 0), a); }

/* ---- the network ---- */

void rfm_design(RfmNetwork *n)
{
    memset(n, 0, sizeof *n);
    n->emc_l_h = 120e-9;        /* EMC_Filter.SchDoc L700, L701: WCI2012CPR12GDG, "120NH 400MA 510 Mohm" */
    n->emc_l_r_ohm = 0.51;
    n->emc_c_f = 470e-12;       /* EMC_Filter.SchDoc C700, C703 */
    n->rfi_top_f = 10e-12;      /* EMC_Filter.SchDoc C701, C702 */
    n->rfi_bottom_f = 47e-12;   /* EMC_Filter.SchDoc C704, C705 */
    n->switch_r_ohm = 1.6;      /* Antenna.SchDoc Q300, Q302: NTJD5121N, "Rds On Max" 1.6 ohm */
    n->series_c_f = 67e-12;     /* Antenna.SchDoc note: C300, C307 67 pF (56 pF fitted + the trim position) */
    n->parallel_c_f = 102e-12;  /* Antenna.SchDoc note: C301, C304 102 pF (91 pF fitted + the trim position) */
    n->damping_r_ohm = 3.3;     /* Antenna.SchDoc R301, R305 */
    n->ant_l_h = 1.616e-6;      /* Antenna.SchDoc ANT300: "Q Factor 114.75. R: 1.21 Ohms, L: 1.616uH, C: 2.304pF" */
    n->ant_r_ohm = 1.21;
    n->ant_c_f = 2.304e-12;
}

bool rfm_valid(const RfmNetwork *n)
{
    return n && n->emc_l_h > 0 && n->emc_c_f > 0 && n->series_c_f > 0 && n->parallel_c_f > 0 &&
           n->ant_l_h > 0 && n->ant_r_ohm > 0 && n->emc_l_r_ohm >= 0 && n->switch_r_ohm >= 0 &&
           n->damping_r_ohm >= 0 && n->ant_c_f >= 0 && n->driver_r_ohm >= 0 && n->rfi_top_f >= 0 &&
           n->rfi_bottom_f >= 0 && n->extra_c_f >= 0;
}

/* Capacitance from each of RFO+ and RFO- to ground: the EMC capacitor, the receive divider
 * (its two capacitors in series) and anything else. */
static double emc_node_c(const RfmNetwork *n)
{
    double rfi = 0;
    if (n->rfi_top_f > 0 && n->rfi_bottom_f > 0)
        rfi = n->rfi_top_f * n->rfi_bottom_f / (n->rfi_top_f + n->rfi_bottom_f);
    return n->emc_c_f + rfi + n->extra_c_f;
}

/* The parts of the differential ladder at complex frequency s (s = jw on the frequency
 * axis). Series parts as impedances, parts across the pair as admittances. */
typedef struct { RfmComplex coil, ant_c, damping, parallel_c, series_c, series, emc_c, emc_l; } Parts;

static Parts parts_at(const RfmNetwork *n, RfmComplex s, double hz)
{
    Parts p;
    double ra = n->ant_r_ohm;
    if (n->ant_r_exponent != 0) ra *= pow(hz / RFM_CARRIER_HZ, n->ant_r_exponent);
    p.coil = add(cx(ra, 0), scale(s, n->ant_l_h));
    p.ant_c = scale(s, n->ant_c_f);
    p.damping = cx(2 * n->damping_r_ohm, 0);
    p.parallel_c = scale(s, n->parallel_c_f / 2);
    p.series_c = scale(inverse(scale(s, n->series_c_f)), 2);
    p.series = add(cx(2 * n->switch_r_ohm, 0), p.series_c);     /* the switch and the series capacitor */
    p.emc_c = scale(s, emc_node_c(n) / 2);
    p.emc_l = add(cx(2 * n->emc_l_r_ohm, 0), scale(s, 2 * n->emc_l_h));
    return p;
}

/* The input impedance at complex frequency s with the driver's resistance added: its zeros
 * are the network's natural frequencies with the pins held. */
static RfmComplex loop_impedance(const RfmNetwork *n, RfmComplex s)
{
    Parts p = parts_at(n, s, RFM_CARRIER_HZ);
    RfmComplex z = inverse(add(p.ant_c, inverse(p.coil)));
    z = add(z, p.damping);
    z = inverse(add(p.parallel_c, inverse(z)));
    z = add(z, p.series);
    z = inverse(add(p.emc_c, inverse(z)));
    z = add(z, p.emc_l);
    return add(z, cx(2 * n->driver_r_ohm, 0));
}

/* Voltages and currents for 1 V of source, once every node's impedance is known: the pins
 * first, then down the ladder by voltage division. */
static void drive(const RfmNetwork *n, const Parts *p, RfmPoint *r)
{
    RfmComplex pins = divide(r->z[RFM_EMC_L], add(r->z[RFM_EMC_L], cx(2 * n->driver_r_ohm, 0)));
    RfmComplex emc = mul(pins, divide(r->z[RFM_EMC_C], r->z[RFM_EMC_L]));
    RfmComplex match = mul(emc, divide(r->z[RFM_PARALLEL_C], r->z[RFM_SWITCH]));
    r->antenna_v_per_v = mul(match, divide(r->z[RFM_ANTENNA], r->z[RFM_DAMPING]));
    r->coil_a_per_v = divide(r->antenna_v_per_v, p->coil);
    r->input_a_per_v = divide(pins, r->z[RFM_EMC_L]);
}

RfmPoint rfm_solve(const RfmNetwork *n, double hz)
{
    RfmPoint r;
    memset(&r, 0, sizeof r);
    r.hz = hz;
    Parts p = parts_at(n, cx(0, TAU * hz), hz);
    r.z[RFM_ANTENNA] = inverse(add(p.ant_c, inverse(p.coil)));
    r.z[RFM_DAMPING] = add(r.z[RFM_ANTENNA], p.damping);
    r.z[RFM_PARALLEL_C] = inverse(add(p.parallel_c, inverse(r.z[RFM_DAMPING])));
    r.z[RFM_SERIES_C] = add(r.z[RFM_PARALLEL_C], p.series_c);
    r.z[RFM_SWITCH] = add(r.z[RFM_PARALLEL_C], p.series);
    r.z[RFM_EMC_C] = inverse(add(p.emc_c, inverse(r.z[RFM_SWITCH])));
    r.z[RFM_EMC_L] = add(r.z[RFM_EMC_C], p.emc_l);
    drive(n, &p, &r);
    return r;
}

bool rfm_from_input(const RfmNetwork *n, double hz, RfmComplex input, RfmPoint *out)
{
    if (!rfm_valid(n) || !out || !(hz > 0)) return false;
    RfmPoint r;
    memset(&r, 0, sizeof r);
    r.hz = hz;
    Parts p = parts_at(n, cx(0, TAU * hz), hz);
    r.z[RFM_EMC_L] = input;
    r.z[RFM_EMC_C] = sub(input, p.emc_l);
    r.z[RFM_SWITCH] = inverse(sub(inverse(r.z[RFM_EMC_C]), p.emc_c));
    r.z[RFM_PARALLEL_C] = sub(r.z[RFM_SWITCH], p.series);
    r.z[RFM_SERIES_C] = add(r.z[RFM_PARALLEL_C], p.series_c);
    r.z[RFM_DAMPING] = inverse(sub(inverse(r.z[RFM_PARALLEL_C]), p.parallel_c));
    r.z[RFM_ANTENNA] = sub(r.z[RFM_DAMPING], p.damping);
    for (int i = 0; i < RFM_NODES; i++)
        if (!isfinite(r.z[i].re) || !isfinite(r.z[i].im)) return false;
    /* The coil is what is left of the antenna once its own capacitance is taken off. */
    p.coil = inverse(sub(inverse(r.z[RFM_ANTENNA]), p.ant_c));
    drive(n, &p, &r);
    *out = r;
    return true;
}

bool rfm_implied_coil(const RfmNetwork *n, double hz, RfmComplex input, double *l_h, double *r_ohm)
{
    RfmPoint r;
    if (!rfm_from_input(n, hz, input, &r)) return false;
    RfmComplex coil = inverse(sub(inverse(r.z[RFM_ANTENNA]), cx(0, TAU * hz * n->ant_c_f)));
    if (l_h) *l_h = coil.im / (TAU * hz);
    if (r_ohm) *r_ohm = coil.re;
    return true;
}

/* The U.FL lies after the series capacitors: toward the chip come the switch's two resistances,
 * the EMC capacitors across the pair and the EMC inductors. */
static RfmComplex input_from_ufl(const RfmNetwork *n, double hz, RfmComplex ufl)
{
    Parts p = parts_at(n, cx(0, TAU * hz), hz);
    RfmComplex z = add(ufl, cx(2 * n->switch_r_ohm, 0));
    z = inverse(add(p.emc_c, inverse(z)));
    return add(z, p.emc_l);
}

bool rfm_from_ufl(const RfmNetwork *n, double hz, RfmComplex ufl, RfmPoint *out)
{
    if (!rfm_valid(n) || !(hz > 0)) return false;
    return rfm_from_input(n, hz, input_from_ufl(n, hz, ufl), out);
}

bool rfm_implied_coil_ufl(const RfmNetwork *n, double hz, RfmComplex ufl, double *l_h, double *r_ohm)
{
    if (!rfm_valid(n) || !(hz > 0)) return false;
    return rfm_implied_coil(n, hz, input_from_ufl(n, hz, ufl), l_h, r_ohm);
}

/* ---- resonance, bandwidth, ring-down ---- */

static double response(const RfmNetwork *n, double hz)
{
    return magnitude(rfm_solve(n, hz).coil_a_per_v);
}

/* The frequency between the peak and an edge of the band where the response has fallen to
 * peak / sqrt 2 (bisection). False when the edge itself is still above that. */
static bool half_power(const RfmNetwork *n, double peak_hz, double peak, double edge_hz, double *hz)
{
    double inside = peak_hz, outside = edge_hz, target = peak / sqrt(2.0);
    if (response(n, outside) > target) return false;
    for (int i = 0; i < 80; i++) {
        double middle = 0.5 * (inside + outside);
        if (response(n, middle) > target) inside = middle;
        else outside = middle;
    }
    *hz = 0.5 * (inside + outside);
    return true;
}

bool rfm_figures(const RfmNetwork *n, double low_hz, double high_hz, RfmFigures *out)
{
    if (!rfm_valid(n) || !out || !(low_hz > 0) || !(high_hz > low_hz)) return false;
    memset(out, 0, sizeof *out);

    /* A coarse scan brackets the peak; a golden-section search refines it. */
    enum { SCAN = 800 };
    double step = (high_hz - low_hz) / SCAN, best = low_hz, best_value = 0;
    for (int i = 0; i <= SCAN; i++) {
        double hz = low_hz + step * i, value = response(n, hz);
        if (value > best_value) { best_value = value; best = hz; }
    }
    const double golden = 0.6180339887498949;
    double a = fmax(low_hz, best - step), b = fmin(high_hz, best + step);
    double c = b - golden * (b - a), d = a + golden * (b - a);
    for (int i = 0; i < 80; i++) {
        if (response(n, c) > response(n, d)) b = d;
        else a = c;
        c = b - golden * (b - a);
        d = a + golden * (b - a);
    }
    out->peak_hz = 0.5 * (a + b);
    out->peak_a_per_v = response(n, out->peak_hz);
    if (!half_power(n, out->peak_hz, out->peak_a_per_v, low_hz, &out->low_hz) ||
        !half_power(n, out->peak_hz, out->peak_a_per_v, high_hz, &out->high_hz))
        return false;
    out->bandwidth_hz = out->high_hz - out->low_hz;
    out->q = out->peak_hz / out->bandwidth_hz;

    RfmPoint carrier = rfm_solve(n, RFM_CARRIER_HZ);
    out->carrier_a_per_v = magnitude(carrier.coil_a_per_v);
    out->carrier_db = 20 * log10(out->carrier_a_per_v / out->peak_a_per_v);
    out->carrier_deg = atan2(carrier.coil_a_per_v.im, carrier.coil_a_per_v.re) * 360 / TAU;
    for (int side = 0; side < 2; side++) {
        double hz = RFM_CARRIER_HZ + (side ? 1 : -1) * RFM_SUBCARRIER_HZ;
        out->sideband_db[side] = 20 * log10(response(n, hz) / out->carrier_a_per_v);
    }

    /* Ring-down: Newton's method on the loop impedance, from the swept resonance. The zero is
     * s = -1/tau + j 2 pi f: the field's envelope and frequency once the drive stops. */
    RfmComplex s = cx(-TAU * 0.5 * out->bandwidth_hz, TAU * out->peak_hz);
    for (int i = 0; i < 60; i++) {
        double h = magnitude(s) * 1e-7;
        RfmComplex slope = scale(sub(loop_impedance(n, add(s, cx(h, 0))), loop_impedance(n, sub(s, cx(h, 0)))), 1 / (2 * h));
        RfmComplex move = divide(loop_impedance(n, s), slope);
        s = sub(s, move);
        if (magnitude(move) < magnitude(s) * 1e-13) break;
    }
    if (!(s.re < 0) || !isfinite(s.re) || !isfinite(s.im)) return false;
    out->natural_hz = s.im / TAU;
    out->tau_s = -1 / s.re;
    return true;
}

/* ---- the Smith chart ---- */

RfmComplex rfm_gamma(RfmComplex z, double z0)
{
    return divide(sub(z, cx(z0, 0)), add(z, cx(z0, 0)));
}

RfmComplex rfm_from_gamma(RfmComplex g, double z0)
{
    return scale(divide(add(cx(1, 0), g), sub(cx(1, 0), g)), z0);
}

double rfm_mismatch_db(RfmComplex z, RfmComplex target)
{
    return 20 * log10(magnitude(divide(sub(z, target), add(z, cx(target.re, -target.im)))));
}

bool rfm_node_across(int node)
{
    return node == RFM_PARALLEL_C || node == RFM_EMC_C;
}

RfmComplex rfm_step(RfmComplex before, RfmComplex after, bool across, double along)
{
    if (!across) return add(before, scale(sub(after, before), along));
    RfmComplex y0 = inverse(before), y1 = inverse(after);
    return inverse(add(y0, scale(sub(y1, y0), along)));
}

/*
 * rf_match_test.c - make check_rf, step 1: the matching network's model (visual_lab/rf/rf_match.c)
 * against numbers worked out by hand and by an independent reviewer's own two solvers
 * (final/design/rf.md 2.5, rf_check.md sections 2 and 3). No window, no files.
 *
 * It checks the Smith chart's path at 13.56 MHz node by node, a hand case with ideal parts,
 * the power balance, the resonance figures with and without the damping resistors, the ladder
 * walked backwards, the coil the sheet's target implies, the chart's arcs, a textbook series
 * RLC, the copper's coil (rf_check.md row 20) and, last, the team's own Qucs simulation
 * (CONTRACT.md 5.19): our model and theirs are different calculations, so that comparison
 * only asks that they land close together, and prints both.
 */
#include "../visual_lab/rf/rf_match.h"

#include <math.h>
#include <stdio.h>

static int checks, failures;

static void near(const char *what, double got, double want, double tolerance)
{
    bool ok = fabs(got - want) <= tolerance;
    checks++;
    if (!ok) failures++;
    printf("%s %-50s got %.6g want %.6g (+-%g)\n", ok ? "ok  " : "FAIL", what, got, want, tolerance);
}

static double mag(RfmComplex a) { return hypot(a.re, a.im); }

int main(void)
{
    RfmNetwork n;
    rfm_design(&n);
    if (!rfm_valid(&n)) {
        printf("FAIL the design network is not valid\n");
        return 1;
    }

    /* 1. The Smith path at the carrier (rf.md 2.5; rf_check.md claim 24). */
    RfmPoint p = rfm_solve(&n, RFM_CARRIER_HZ);
    static const double want[RFM_NODES][2] = {
        { 1.28, 141.51 }, { 7.88, 141.51 }, { 52.70, 362.75 }, { 52.70, 12.39 },
        { 55.90, 12.39 }, { 30.12, -29.31 }, { 31.14, -8.86 },
    };
    static const char *const name[RFM_NODES] = {
        "antenna", "+ damping", "+ parallel C", "+ series C", "+ switch", "+ EMC C", "+ EMC L (input)",
    };
    for (int i = 0; i < RFM_NODES; i++) {
        char label[64];
        snprintf(label, sizeof label, "path R %s", name[i]);
        near(label, p.z[i].re, want[i][0], 0.01);
        snprintf(label, sizeof label, "path X %s", name[i]);
        near(label, p.z[i].im, want[i][1], 0.01);
    }

    /* 2. Ideal parts (no losses, no receive divider): 31.39 - j7.13 ohm (rf_check.md 2.3). */
    RfmNetwork ideal = n;
    ideal.emc_l_r_ohm = 0;
    ideal.switch_r_ohm = 0;
    ideal.rfi_top_f = ideal.rfi_bottom_f = 0;
    RfmPoint q = rfm_solve(&ideal, RFM_CARRIER_HZ);
    near("ideal parts: input R", q.z[RFM_EMC_L].re, 31.39, 0.01);
    near("ideal parts: input X", q.z[RFM_EMC_L].im, -7.13, 0.01);

    /* 3. Power balance: what the driver delivers is what the five resistances burn. The damping
     * resistors carry the antenna's terminal current, the switches the current into the
     * parallel capacitors' node, the EMC inductors the input current. */
    double in_w = 0.5 * p.input_a_per_v.re;                   /* 1 V peak across the pins, ideal driver */
    double coil = mag(p.coil_a_per_v), input = mag(p.input_a_per_v);
    double terminal = mag(p.antenna_v_per_v) / mag(p.z[RFM_ANTENNA]);
    double series = terminal * mag(p.z[RFM_DAMPING]) / mag(p.z[RFM_PARALLEL_C]);
    double burnt = 0.5 * (coil * coil * n.ant_r_ohm + terminal * terminal * 2 * n.damping_r_ohm +
                          series * series * 2 * n.switch_r_ohm + input * input * 2 * n.emc_l_r_ohm);
    near("power in = power burnt (W per V^2)", in_w, burnt, 1e-9);

    /* 4. Resonance, bandwidth, Q, carrier, sidebands, ring-down (rf.md 2.5). */
    RfmFigures f;
    if (!rfm_figures(&n, 10e6, 18e6, &f)) {
        printf("FAIL no figures for the design network\n");
        return 1;
    }
    near("peak MHz", f.peak_hz / 1e6, 13.2023, 0.0005);
    near("peak mA per V", f.peak_a_per_v * 1e3, 79.59, 0.02);
    near("lower 3 dB point MHz", f.low_hz / 1e6, 12.8292, 0.0005);
    near("upper 3 dB point MHz", f.high_hz / 1e6, 13.6208, 0.0005);
    near("bandwidth kHz", f.bandwidth_hz / 1e3, 791.5, 0.2);
    near("loaded Q", f.q, 16.68, 0.01);
    near("carrier dB against the peak", f.carrier_db, -2.42, 0.01);
    near("carrier phase degrees", f.carrier_deg, -45.92, 0.02);
    near("lower sideband dB against the carrier", f.sideband_db[0], -2.03, 0.01);
    near("upper sideband dB against the carrier", f.sideband_db[1], -6.31, 0.01);
    near("ring-down frequency MHz", f.natural_hz / 1e6, 13.1801, 0.0005);
    near("ring-down tau us", f.tau_s * 1e6, 0.4071, 0.0005);
    near("antenna volts per volt at the carrier", mag(p.antenna_v_per_v), 8.30, 0.01);

    RfmNetwork bare = n;
    bare.damping_r_ohm = 0;
    RfmFigures g;
    if (!rfm_figures(&bare, 10e6, 18e6, &g)) {
        printf("FAIL no figures without the damping resistors\n");
        return 1;
    }
    near("no damping: peak MHz", g.peak_hz / 1e6, 13.1872, 0.0005);
    near("no damping: Q", g.q, 64.67, 0.05);
    near("no damping: bandwidth kHz", g.bandwidth_hz / 1e3, 203.9, 0.2);
    near("no damping: peak dB above the damped peak", 20 * log10(g.peak_a_per_v / f.peak_a_per_v), 11.68, 0.02);
    near("no damping: tau us", g.tau_s * 1e6, 1.5622, 0.0005);

    /* 5. Backwards: the solved input gives the antenna and its current back; the sheet's
     * target 25 - j6 ohm implies a 1.5926 uH, 1.154 ohm coil (rf_check.md 2.6). */
    RfmPoint back;
    bool walked = rfm_from_input(&n, RFM_CARRIER_HZ, p.z[RFM_EMC_L], &back);
    near("round trip: walked back", walked, 1, 0);
    near("round trip: antenna R", back.z[RFM_ANTENNA].re, p.z[RFM_ANTENNA].re, 1e-9);
    near("round trip: antenna X", back.z[RFM_ANTENNA].im, p.z[RFM_ANTENNA].im, 1e-9);
    near("round trip: coil current", mag(back.coil_a_per_v), coil, 1e-12);
    double l = 0, r = 0;
    rfm_implied_coil(&n, RFM_CARRIER_HZ, (RfmComplex){ 25, -6 }, &l, &r);
    near("target implies L uH", l * 1e6, 1.5926, 0.0002);
    near("target implies R ohm", r, 1.154, 0.002);
    near("reflection against the target dB", rfm_mismatch_db(p.z[RFM_EMC_L], (RfmComplex){ 25, -6 }), -18.38, 0.02);

    /* 5b. The U.FL (between the switch and the series capacitors) sees the impedance after the
     * series capacitors; carried from there to the chip and back, the network comes back whole. */
    near("the U.FL is the node after the series capacitors", RFM_UFL, RFM_SERIES_C, 0);
    RfmPoint from_ufl;
    near("from the U.FL: walked", rfm_from_ufl(&n, RFM_CARRIER_HZ, p.z[RFM_UFL], &from_ufl), 1, 0);
    near("from the U.FL: the chip's input R", from_ufl.z[RFM_EMC_L].re, p.z[RFM_EMC_L].re, 1e-9);
    near("from the U.FL: the chip's input X", from_ufl.z[RFM_EMC_L].im, p.z[RFM_EMC_L].im, 1e-9);
    near("from the U.FL: the U.FL again (R)", from_ufl.z[RFM_UFL].re, p.z[RFM_UFL].re, 1e-9);
    near("from the U.FL: the coil current", mag(from_ufl.coil_a_per_v), coil, 1e-12);
    double lu = 0, ru = 0;
    rfm_implied_coil_ufl(&n, RFM_CARRIER_HZ, p.z[RFM_UFL], &lu, &ru);
    near("from the U.FL: the coil's L uH", lu * 1e6, n.ant_l_h * 1e6, 1e-9);
    near("from the U.FL: the coil's R ohm", ru, n.ant_r_ohm, 1e-9);

    /* 6. The reflection coefficient and its inverse; the arcs keep what they should. */
    RfmComplex gm = rfm_gamma(p.z[RFM_EMC_L], 50);
    near("gamma re", gm.re, -0.2179, 0.0002);
    near("gamma im", gm.im, -0.1331, 0.0002);
    RfmComplex z = rfm_from_gamma(gm, 50);
    near("gamma back to R", z.re, p.z[RFM_EMC_L].re, 1e-9);
    RfmComplex y0 = p.z[RFM_DAMPING];
    RfmComplex half = rfm_step(p.z[RFM_DAMPING], p.z[RFM_PARALLEL_C], true, 0.5);
    near("half way along a part across: conductance kept",
         half.re / (half.re * half.re + half.im * half.im), y0.re / (y0.re * y0.re + y0.im * y0.im), 1e-12);
    half = rfm_step(p.z[RFM_PARALLEL_C], p.z[RFM_SERIES_C], false, 0.5);
    near("half way along a series capacitor: resistance kept", half.re, p.z[RFM_PARALLEL_C].re, 1e-12);

    /* 7. A plain series RLC as a textbook case (everything else made negligible): 1 uH, 5 ohm,
     * tuned to the carrier. Q = wL/R = 17.04, bandwidth R/(2 pi L) = 795.8 kHz, tau 2L/R = 0.4 us. */
    RfmNetwork rlc = n;
    rlc.emc_l_h = 1e-15;
    rlc.emc_l_r_ohm = 0;
    rlc.emc_c_f = 1e-18;
    rlc.rfi_top_f = rlc.rfi_bottom_f = 0;
    rlc.switch_r_ohm = 0;
    rlc.parallel_c_f = 1e-18;
    rlc.damping_r_ohm = 0;
    rlc.ant_c_f = 0;
    rlc.ant_l_h = 1e-6;
    rlc.ant_r_ohm = 5;
    double w = 6.283185307179586 * RFM_CARRIER_HZ;
    rlc.series_c_f = 2 / (w * w * 1e-6);   /* the two series capacitors are in series: each twice */
    RfmFigures h;
    if (!rfm_figures(&rlc, 10e6, 18e6, &h)) {
        printf("FAIL no figures for the series RLC\n");
        return 1;
    }
    near("series RLC: peak MHz", h.peak_hz / 1e6, 13.56, 0.0005);
    near("series RLC: Q", h.q, 17.04, 0.01);
    near("series RLC: bandwidth kHz", h.bandwidth_hz / 1e3, 795.8, 0.2);
    near("series RLC: tau us", h.tau_s * 1e6, 0.4, 0.0005);

    /* 8. The coil computed from the copper, 1.504 uH and 1.67 ohm at 13.56 MHz, growing as
     * f^0.26 (rf.md 2.3): 10.97 - j8.71 ohm at the carrier and a peak at 13.656 MHz (rf_check.md
     * row 20; with a constant 1.67 ohm the peak is 0.7 kHz higher). */
    RfmNetwork copper = n;
    copper.ant_l_h = 1.504e-6;
    copper.ant_r_ohm = 1.67;
    copper.ant_r_exponent = 0.26;
    RfmPoint cp = rfm_solve(&copper, RFM_CARRIER_HZ);
    RfmFigures cf;
    bool copper_ok = rfm_figures(&copper, 10e6, 18e6, &cf);
    near("copper coil: input R", cp.z[RFM_EMC_L].re, 10.97, 0.01);
    near("copper coil: input X", cp.z[RFM_EMC_L].im, -8.71, 0.01);
    near("copper coil: peak MHz", copper_ok ? cf.peak_hz / 1e6 : 0, 13.656, 0.0005);

    /* 9. The team's own Qucs simulation, final/team_data/antenna_prj/100-differential.dat
     * (CONTRACT.md 5.19): Zrtoz(S[1,1]) at 13.56 MHz is 32.74 - j11.43 ohm, and dB(S[4,3])
     * peaks at 13.151 MHz. A different calculation (68 / 102 pF, 1.15 ohm switch, 2 ohm chip):
     * ours must land within 4 ohm and 80 kHz of it. */
    const double team_r = 32.74, team_x = -11.43, team_peak_hz = 13.151e6;
    double apart = hypot(p.z[RFM_EMC_L].re - team_r, p.z[RFM_EMC_L].im - team_x);
    printf("     ours %.2f %+.2fj ohm, peak %.4f MHz; the team's Qucs %.2f %+.2fj ohm, peak %.4f MHz\n",
           p.z[RFM_EMC_L].re, p.z[RFM_EMC_L].im, f.peak_hz / 1e6, team_r, team_x, team_peak_hz / 1e6);
    near("team's simulation: ohm between the two inputs", apart, 0, 4);
    near("team's simulation: peak kHz apart", fabs(f.peak_hz - team_peak_hz) / 1e3, 0, 80);

    if (failures) printf("\n%d of %d checks FAILED\n", failures, checks);
    else printf("\nall %d checks passed\n", checks);
    return failures ? 1 : 0;
}

/*
 * rf_data_test.c - make check_rf_data: the reader of the RF data file (visual_lab/rf/rf_data.c)
 * against files tools/rf_data.c has just written (rf.md 4, T2 and T3).
 *
 *   rf_data_test FILE                     a computed file: 801 samples, 7 nodes, 40 outline points,
 *                                         the carrier sample equal to node 7; the team's records
 *                                         when the file holds them; a sample outside the sweep refused
 *   rf_data_test FILE --measured REF      a file made from a Touchstone sweep of the model: "measured",
 *                                         Q 16.68, and bandwidth, sidebands and nodes as in REF
 *   rf_data_test FILE --noteam            a file made with --team none: no team records, rf_check's claim
 *   rf_data_test FILE --ufl REF           a file with the team's network-analyser sweep at the U.FL (REF:
 *                                         the same made without it): the measuring point is node 4's (after
 *                                         the series capacitors), the two files agree, the measured and
 *                                         model impedances there, the measurement carried to the chip
 *   rf_data_test --refused FILE           a file that must be refused (cut short, or missing)
 */
#include "../visual_lab/rf/rf_data.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;

static void expect(const char *what, bool ok)
{
    checks++;
    if (!ok) failures++;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

static void near(const char *what, double got, double want, double tolerance)
{
    char line[160];
    snprintf(line, sizeof line, "%-44s got %.6g want %.6g (+-%g)", what, got, want, tolerance);
    expect(line, fabs(got - want) <= tolerance);
}

static RfData data, reference;

int main(int argc, char **argv)
{
    char error[120];
    if (argc >= 3 && !strcmp(argv[1], "--refused")) {
        bool loaded = rf_data_load(&data, argv[2], error, sizeof error);
        printf("%s: %s\n", argv[2], loaded ? "loaded" : error);
        expect("the file is refused with a reason", !loaded && error[0]);
        return failures ? 1 : 0;
    }
    if (argc < 2) {
        printf("usage: rf_data_test FILE [--measured REF | --noteam | --ufl REF] | --refused FILE\n");
        return 2;
    }
    if (!rf_data_load(&data, argv[1], error, sizeof error)) {
        printf("FAIL %s: %s\n", argv[1], error);
        return 1;
    }
    bool measured = argc >= 4 && !strcmp(argv[2], "--measured"), noteam = argc >= 3 && !strcmp(argv[2], "--noteam");
    bool ufl = argc >= 4 && !strcmp(argv[2], "--ufl");
    printf("%s: %s, %d samples %.3f..%.3f MHz, %d ghost, %d nodes, %d outline, %d coil, %d origin lines\n", argv[1],
           data.measured ? "measured" : "computed", data.samples, data.sweep[0].hz / 1e6, data.sweep[data.samples - 1].hz / 1e6,
           data.ghosts, data.nodes, data.outline_points, data.coil_points, data.origins);
    printf("claim: %s\n", data.claim);

    expect("7 nodes", data.nodes == 7);
    expect("40 outline points", data.outline_points == 40);
    expect("the claim is there", data.claim[0] != 0);
    expect("the trims lines are there", data.trims[0][0] && data.trims[1][0]);
    RfSample s;
    expect("no sample outside the sweep", !rf_data_at(&data, 1e6, &s));
    expect("a sample at the carrier", rf_data_at(&data, data.carrier_hz, &s));
    near("carrier sample R = node 7 R", s.r_ohm, data.node[6].r_ohm, 0.01);
    near("carrier sample X = node 7 X", s.x_ohm, data.node[6].x_ohm, 0.01);

    /* The U.FL: a named point of every file, after the series capacitors (node 4 of the list). */
    expect("the U.FL point is after the series capacitors (node index 3)", data.ufl_node == 3);
    expect("201 points of the model at the U.FL", data.ufl_models == 201);
    RfSample model_carrier = { 0 };
    for (int i = 1; i < data.ufl_models; i++)
        if (data.ufl_model[i].hz >= data.carrier_hz) {
            double k = (data.carrier_hz - data.ufl_model[i - 1].hz) / (data.ufl_model[i].hz - data.ufl_model[i - 1].hz);
            model_carrier.r_ohm = data.ufl_model[i - 1].r_ohm + k * (data.ufl_model[i].r_ohm - data.ufl_model[i - 1].r_ohm);
            model_carrier.x_ohm = data.ufl_model[i - 1].x_ohm + k * (data.ufl_model[i].x_ohm - data.ufl_model[i - 1].x_ohm);
            break;
        }
    near("model at the U.FL, 13.56 MHz: R = node 4 R", model_carrier.r_ohm, data.node[3].r_ohm, 0.5);
    near("model at the U.FL, 13.56 MHz: X = node 4 X", model_carrier.x_ohm, data.node[3].x_ohm, 1.0);

    if (ufl) {
        if (!rf_data_load(&reference, argv[3], error, sizeof error)) {
            printf("FAIL %s: %s\n", argv[3], error);
            return 1;
        }
        printf("ufl: %s\n", data.ufl_line);
        printf("at the U.FL, 13.56 MHz: measured %.2f %+.2fj (flipped %.2f %+.2fj, files within %.2f %% of |Z|), model %.2f %+.2fj ohm\n",
               data.ufl_meas_r, data.ufl_meas_x, data.ufl_flip_r, data.ufl_flip_x, data.ufl_agree_pct, data.ufl_model_r,
               data.ufl_model_x);
        printf("carried to the chip: %.2f %+.2fj ohm; implied coil %.4f uH %.3f ohm; X crosses 0 at %.3f MHz\n", data.ufl_chip_r,
               data.ufl_chip_x, data.ufl_coil_l_h * 1e6, data.ufl_coil_r_ohm, data.ufl_zero_hz / 1e6);
        printf("current from it: peak %.3f MHz, Q %.2f, bandwidth %.0f kHz, carrier %.2f dB, sidebands %+.2f / %+.2f dB\n",
               data.meas_peak_hz / 1e6, data.meas_q, data.meas_bandwidth_hz / 1e3, data.meas_carrier_db, data.meas_sideband_db[0],
               data.meas_sideband_db[1]);
        expect("the measurement is there", data.ufl && data.ufl_line[0]);
        expect("57 measured points in the band (70 kHz steps)", data.meas_points == 57);
        expect("the claim names the U.FL", strstr(data.claim, "Measured with a network analyser at the U.FL") != NULL);
        /* the two files (the ports swapped) agree; the coordinator read them as within about 0.2 ohm */
        expect("the two files agree within 2 % of |Z| over the band", data.ufl_agree_pct > 0 && data.ufl_agree_pct < 2);
        near("flipped file at 13.56 MHz: R", data.ufl_flip_r, data.ufl_meas_r, 0.3);
        near("flipped file at 13.56 MHz: X", data.ufl_flip_x, data.ufl_meas_x, 0.3);
        /* README.txt (the coordinator's reading, its own code): 60.56 + j27.50 ohm at the 13.570 MHz
         * sample; 13.56 MHz lies 1/7 of a step lower, where X is a little less */
        near("measured R at 13.56 MHz (60.56 at 13.570)", data.ufl_meas_r, 60.5, 1.5);
        near("measured X at 13.56 MHz (27.50 at 13.570)", data.ufl_meas_x, 26.4, 1.5);
        near("X crosses zero at 13.34 MHz (README: near 13.325)", data.ufl_zero_hz / 1e6, 13.34, 0.03);
        RfMeasured m;
        expect("a measured sample at the carrier", rf_data_measured_at(&data, data.carrier_hz, &m));
        near("measured sample = the U.FL figure (R)", m.r_ohm, data.ufl_meas_r, 0.01);
        near("measured sample = the U.FL figure (X)", m.x_ohm, data.ufl_meas_x, 0.01);
        near("carried to the chip = the sample (R)", m.chip_r_ohm, data.ufl_chip_r, 0.5);
        expect("no measured sample outside the sweep", !rf_data_measured_at(&data, 1e6, &m));
        near("model at the U.FL figure = node 4 (R)", data.ufl_model_r, data.node[3].r_ohm, 0.001);
        near("model at the U.FL figure = node 4 (X)", data.ufl_model_x, data.node[3].x_ohm, 0.001);
        expect("an implied coil between 1 and 2 uH", data.ufl_coil_l_h > 1e-6 && data.ufl_coil_l_h < 2e-6);
        expect("a measured current peak inside the band", data.meas_peak_hz > 12e6 && data.meas_peak_hz < 15e6 && data.meas_q > 1);
        /* the rest of the file is the computed one's */
        near("model Q as in the computed file", data.q, reference.q, 0.0005);
        expect("801 samples of the model", data.samples == 801);
        expect("the team's records", data.team == reference.team);
    } else if (measured) {
        if (!rf_data_load(&reference, argv[3], error, sizeof error)) {
            printf("FAIL %s: %s\n", argv[3], error);
            return 1;
        }
        expect("source measured", data.measured);
        expect("the claim says measured", !strncmp(data.claim, "Measured", 8));
        near("Q", data.q, 16.68, 0.01);
        near("bandwidth kHz against the computed file", data.bandwidth_hz / 1e3, reference.bandwidth_hz / 1e3, 0.1);
        near("lower sideband dB against the computed file", data.sideband_db[0], reference.sideband_db[0], 0.01);
        near("upper sideband dB against the computed file", data.sideband_db[1], reference.sideband_db[1], 0.01);
        for (int i = 0; i < 7; i++) {
            char what[64];
            snprintf(what, sizeof what, "node %d R against the computed file", i + 1);
            near(what, data.node[i].r_ohm, reference.node[i].r_ohm, 0.01);
            snprintf(what, sizeof what, "node %d X against the computed file", i + 1);
            near(what, data.node[i].x_ohm, reference.node[i].x_ohm, 0.01);
        }
    } else {
        expect("no measurement records", !data.ufl && data.meas_points == 0);
        expect("source computed", !data.measured);
        expect("801 samples", data.samples == 801);
        expect("801 ghost samples", data.ghosts == 801);
        expect("24 coil points", data.coil_points == 24);
        /* network.conf as of 2026-12-06: the trims as fitted on the boards (20 pF series, 13 pF
         * parallel) and the coil from its copper (1.504 uH, 1.67 ohm). The same figures came from
         * the RF lane's model and from an independent copy of it (final/design/TEAM_DATA_2.md):
         * 26.4 - j4.9 ohm at the chip, peak 13.22 MHz, Q 14.6. With the sheet note's 11 pF trims and
         * the team's coil they were Q 16.68 and, for the copper's coil, 10.97 - j8.71 ohm at 13.656 MHz. */
        near("Q", data.q, 14.647, 0.01);
        near("copper's coil: input R", data.copper_zin_r, 26.359, 0.01);
        near("copper's coil: input X", data.copper_zin_x, -4.949, 0.01);
        near("copper's coil: peak MHz", data.copper_peak_hz / 1e6, 13.2185, 0.0005);
        if (noteam) {
            expect("no team records", !data.team && data.team_zs == 0 && data.team_ts == 0);
            /* Without the team's files the tool cannot tell that the trims are the fitted ones, so
             * it names network.conf's capacitors; the coil is the copper's (network.conf, antenna). */
            expect("the claim without the team's files",
                   strstr(data.claim, "Computed from the design files: network.conf's capacitors, the coil from its copper") != NULL);
        } else {
            printf("team: %s; %d team_z, %d team_t points\n", data.team_line, data.team_zs, data.team_ts);
            expect("the team's records", data.team);
            expect("about 138 team_z points", data.team_zs >= 130 && data.team_zs <= 145);
            expect("as many team_t points", data.team_ts == data.team_zs);
            near("team's input R", data.team_zin_r, 32.74, 0.005);
            near("team's input X", data.team_zin_x, -11.43, 0.005);
            near("team's peak MHz", data.team_peak_hz / 1e6, 13.151, 0.0005);
            near("team's carrier dB against its peak", data.team_carrier_db, -2.44, 0.005);
            expect("the claim names the team's simulation", strstr(data.claim, "the team's Qucs simulation") != NULL);
        }
    }
    if (failures) printf("\n%d of %d checks FAILED\n", failures, checks);
    else printf("\nall %d checks passed\n", checks);
    return failures ? 1 : 0;
}

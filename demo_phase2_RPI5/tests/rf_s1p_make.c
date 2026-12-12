/*
 * rf_s1p_make.c - make check_rf_data's helper: a Touchstone one-port file made from the model
 * itself (visual_lab/rf/rf_match.c), so the measured path of tools/rf_data.c can be checked
 * against the computed one. "rf_s1p_make RI|MA|DB" prints 401 points from 11.0 to 16.0 MHz in
 * that format (RI with frequencies in MHz, the others in Hz). Test only: nothing here is a
 * measurement, and the file it prints says so in its first line.
 */
#include "../visual_lab/rf/rf_match.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *format = argc > 1 ? argv[1] : "RI";
    RfmNetwork n;
    rfm_design(&n);
    printf("! synthetic sweep from rf_match.c (test only, not a measurement)\n");
    printf("# %s S %s R 50\n", !strcmp(format, "RI") ? "MHz" : "Hz", format);
    for (int i = 0; i <= 400; i++) {
        double hz = 11.0e6 + i * 12.5e3;
        RfmComplex g = rfm_gamma(rfm_solve(&n, hz).z[RFM_EMC_L], 50);
        double size = hypot(g.re, g.im), angle = atan2(g.im, g.re) * 57.29577951308232;
        if (!strcmp(format, "RI")) printf("%.6f %.9f %.9f\n", hz / 1e6, g.re, g.im);
        else if (!strcmp(format, "MA")) printf("%.1f %.9f %.6f\n", hz, size, angle);
        else printf("%.1f %.7f %.6f ! dB\n", hz, 20 * log10(size), angle);
    }
    return 0;
}

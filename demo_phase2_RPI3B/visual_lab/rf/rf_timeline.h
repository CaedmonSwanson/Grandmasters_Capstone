/*
 * rf_timeline.h - the times of the two RF animations, shared by the pages on the main CRT and
 * their companions on the second display, so both screens move in step (rf.md 2.9 to 2.11).
 *
 * The Smith page builds its path one part at a time: node k (0 the antenna, 6 the EMC inductors)
 * begins at rf_smith_begin[k], and the last step ends at rf_smith_begin[7]. rf_smith_step() says
 * which step a slide time is in and how far along it is. The Bode page's beats are named here too.
 * Pure C, static inline: both programs include it and nothing links.
 */
#ifndef LAB_RF_TIMELINE_H
#define LAB_RF_TIMELINE_H

#define RF_SMITH_SECONDS 20.0
#define RF_BODE_SECONDS 14.0

/* Smith: when each node's step begins; [7] = when the last one ends. */
static const double rf_smith_begin[8] = { 1.6, 2.6, 4.8, 7.0, 9.2, 10.6, 12.8, 15.0 };

#define RF_SMITH_TARGET 15.0        /* the target ring draws round, the result card fills */
#define RF_SMITH_SWEEP 16.2         /* the sweep from 11.56 to 15.56 MHz, 3 s */
#define RF_SMITH_SWEEP_SECONDS 3.0
#define RF_SMITH_SETTLE 19.2        /* the tolerance patch and the legend */
#define RF_IDLE_PERIOD 8.0          /* held: a dot runs the sweep every 8 s ... */
#define RF_IDLE_RUN 3.0             /* ... taking 3 s (the Bode page's scan line in step) */

/* Bode: the beats of rf.md 2.10. */
#define RF_BODE_CURVES 1.2          /* both curves draw left to right, 3 s */
#define RF_BODE_CURVES_SECONDS 3.0
#define RF_BODE_PEAK 4.2            /* peak dot and label; card 1 */
#define RF_BODE_BAND 5.4            /* the -3 dB line and the bracket; card 2 */
#define RF_BODE_SIDEBANDS 7.4       /* the sideband lines slide out; card 3 */
#define RF_BODE_GHOST 9.4           /* the curve without R301 and R305, 2 s; card 4 at 11.4 */
#define RF_BODE_REASON 12.4         /* the reason line */

/* Which step of the Smith path slide time t is in: -1 before the antenna appears, else 0 to 6
 * (6 also after the path is done); along is 0..1 through that step. */
static inline int rf_smith_step(double t, float *along)
{
    int step = -1;
    for (int i = 0; i < 7; i++)
        if (t >= rf_smith_begin[i]) step = i;
    float k = 0;
    if (step >= 0) {
        double length = rf_smith_begin[step + 1] - rf_smith_begin[step];
        k = (float)((t - rf_smith_begin[step]) / length);
        k = k < 0 ? 0 : k > 1 ? 1 : k;
    }
    if (along) *along = k;
    return step;
}

#endif

/**
 * @file clock_eco.h
 * @brief Start the 20 MHz external crystal (ECO, Y100 on P12_6/P12_7) at run
 *        time and move the PLL that drives CLK_HF0 onto it.
 *
 * This is done in firmware rather than in design.modus on purpose: the
 * generated startup code waits forever if a configured ECO does not start,
 * which would leave the board silent. Here every step has a timeout, and on
 * any failure the clocks stay on (or go back to) the internal IMO, so the
 * firmware keeps running either way. CLK_HF0 is 144 MHz in both cases.
 *
 * Call once from main() after cybsp_init(), before any peripheral is
 * initialised and before the scheduler starts.
 */
#ifndef CLOCK_ECO_H
#define CLOCK_ECO_H

typedef enum
{
    CLOCK_ECO_DISABLED = 0,     /* APP_ENABLE_ECO is 0                          */
    CLOCK_ECO_RUNNING,          /* Crystal running and driving CLK_HF0 via PLL   */
    CLOCK_ECO_BAD_PARAMS,       /* PDL rejected the ECO_* crystal parameters     */
    CLOCK_ECO_NO_START,         /* Crystal never became stable (timeout)         */
    CLOCK_ECO_PLL_FAILED,       /* Crystal runs, but the PLL did not lock on it; */
                                /* CLK_HF0 restored from the IMO                 */
} clock_eco_status_t;

extern volatile clock_eco_status_t clock_eco_status;

clock_eco_status_t clock_eco_start(void);

#endif /* CLOCK_ECO_H */

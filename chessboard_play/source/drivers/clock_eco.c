/**
 * @file clock_eco.c
 * @brief Run-time ECO start-up with fallback to the IMO. See clock_eco.h.
 *
 * Clock tree from design.modus (unchanged by this file except path 1's source):
 *   path 0: IMO 8 MHz -> FLL -> 48 MHz
 *   path 1: IMO 8 MHz -> PLL -> 144 MHz -> CLK_HF0
 * With the ECO running, path 1 becomes ECO 20 MHz -> PLL -> 144 MHz.
 * If the PLL cannot be re-locked at all, CLK_HF0 stays on the 48 MHz FLL.
 */
#include "clock_eco.h"

#include "cy_pdl.h"

#include "app_config.h"

#define ECO_PORT            GPIO_PRT12
#define ECO_IN_PIN          6u      /* P12_6, ECO_IN  (pin 122) */
#define ECO_OUT_PIN         7u      /* P12_7, ECO_OUT (pin 123) */

#define HF0                 0u
#define PLL_PATH            1u      /* CLK_PATH1 = PLL feeding CLK_HF0 */
#define IMO_HZ              8000000u
#define PLL_OUT_HZ          144000000u  /* Same as design.modus */
#define PLL_LOCK_TIMEOUT_US 10000u

volatile clock_eco_status_t clock_eco_status = CLOCK_ECO_DISABLED;

static cy_en_sysclk_status_t pll_start(uint32_t input_hz)
{
    const cy_stc_pll_config_t cfg =
    {
        .inputFreq  = input_hz,
        .outputFreq = PLL_OUT_HZ,
        .lfMode     = false,
        .outputMode = CY_SYSCLK_FLLPLL_OUTPUT_AUTO,
    };
    cy_en_sysclk_status_t st = Cy_SysClk_PllConfigure(PLL_PATH, &cfg);

    if (st == CY_SYSCLK_SUCCESS)
    {
        st = Cy_SysClk_PllEnable(PLL_PATH, PLL_LOCK_TIMEOUT_US);
    }
    return st;
}

clock_eco_status_t clock_eco_start(void)
{
#if APP_ENABLE_ECO
    cy_en_sysclk_status_t st;

    /* ECO pins must be analog (HSIOM GPIO, no digital drive) */
    Cy_GPIO_Pin_FastInit(ECO_PORT, ECO_IN_PIN, CY_GPIO_DM_ANALOG, 0u, HSIOM_SEL_GPIO);
    Cy_GPIO_Pin_FastInit(ECO_PORT, ECO_OUT_PIN, CY_GPIO_DM_ANALOG, 0u, HSIOM_SEL_GPIO);

    if (Cy_SysClk_EcoConfigure(ECO_FREQ_HZ, ECO_CSUM_PF, ECO_ESR_OHM, ECO_DRIVE_UW) != CY_SYSCLK_SUCCESS)
    {
        clock_eco_status = CLOCK_ECO_BAD_PARAMS;
        return clock_eco_status;
    }
    if (Cy_SysClk_EcoEnable(ECO_START_TIMEOUT_US) != CY_SYSCLK_SUCCESS)
    {
        /* PDL already disabled the ECO again */
        clock_eco_status = CLOCK_ECO_NO_START;
        return clock_eco_status;
    }

    /* Park CLK_HF0 on the FLL (48 MHz, lower than now, so the flash wait
     * states set for 144 MHz stay valid) while the PLL is re-sourced */
    (void)Cy_SysClk_ClkHfSetSource(HF0, CY_SYSCLK_CLKHF_IN_CLKPATH0);
    SystemCoreClockUpdate();

    Cy_SysClk_PllDisable(PLL_PATH);
    (void)Cy_SysClk_ClkPathSetSource(PLL_PATH, CY_SYSCLK_CLKPATH_IN_ECO);
    st = pll_start(ECO_FREQ_HZ);
    if (st == CY_SYSCLK_SUCCESS)
    {
        clock_eco_status = CLOCK_ECO_RUNNING;
    }
    else
    {
        /* Put the PLL back on the IMO exactly as before */
        Cy_SysClk_PllDisable(PLL_PATH);
        (void)Cy_SysClk_ClkPathSetSource(PLL_PATH, CY_SYSCLK_CLKPATH_IN_IMO);
        st = pll_start(IMO_HZ);
        clock_eco_status = CLOCK_ECO_PLL_FAILED;
    }

    /* Back to the PLL only if it locked; otherwise stay on the 48 MHz FLL
     * rather than switch the CPU onto a dead clock */
    if (st == CY_SYSCLK_SUCCESS)
    {
        (void)Cy_SysClk_ClkHfSetSource(HF0, CY_SYSCLK_CLKHF_IN_CLKPATH1);
    }
    SystemCoreClockUpdate();
#endif
    return clock_eco_status;
}

/*
 * main.c - ECE453 sensor control board firmware "ece453-ctl" (PSoC 6, CM4).
 * The behaviour is in ctl_logic.c, the link to the chessboard in cb_link.c, the
 * PSoC 6 side in hw_psoc6.c, the serial protocol in
 * ../demo_phase2_RPI5/visual_lab/board_io/PROTOCOL.txt.
 */
#include "cy_pdl.h"
#include "cybsp.h"
#include "ctl_logic.h"
#include "hw_psoc6.h"

int main(void)
{
    /* Clocks: FLL from the IMO, 100 MHz; CLK_PERI 100 MHz (the BSP). A failed clock
     * start-up never returns; an error here is the HAL's bookkeeping or the power
     * callbacks, which this firmware does not need: run anyway and say so. */
    cy_rslt_t bsp = cybsp_init();
    __enable_irq();

    uint32_t bus_clocks = 0;
    int bus_state = CTL_BUS_OK;
    hw_init(&bus_clocks, &bus_state);
    ctl_boot(bus_clocks, bus_state);
    if (bsp != CY_RSLT_SUCCESS) ctl_report_error("board support init reported an error");

    uint32_t pc;
    if (hw_take_fault(&pc)) {
        char text[CTL_LINE_MAX + 1u];
        uint32_t n = ctl_fmt_str(text, 0u, "restarted after a fault at pc ");
        for (int shift = 24; shift >= 0; shift -= 8) n = ctl_fmt_hex8(text, n, pc >> shift);
        ctl_report_error(text);
    }

    hw_start_interrupts();
    for (;;) ctl_poll();
}

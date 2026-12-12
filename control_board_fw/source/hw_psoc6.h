/*
 * hw_psoc6.h - start-up of the PSoC 6 side (hw_psoc6.c). The plat_* functions
 * ctl_logic.c uses are declared in ctl_logic.h.
 */
#ifndef HW_PSOC6_H
#define HW_PSOC6_H

#include <stdbool.h>
#include <stdint.h>

/* The microsecond clock, the UART, the inputs (interrupts off), the I2C block
 * after freeing the I2C bus (*bus_state is a CTL_BUS_* value), the SPI master. */
void hw_init(uint32_t *bus_clocks, int *bus_state);
/* The GPIO interrupts (after ctl_boot()). */
void hw_start_interrupts(void);
/* True once after a restart caused by a fault; *pc = where it happened. */
bool hw_take_fault(uint32_t *pc);

#endif /* HW_PSOC6_H */

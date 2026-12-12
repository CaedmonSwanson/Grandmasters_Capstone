/**
 * @file log.h
 * @brief Debug console on the rev B J101 header (SCB0 UART: P0_3 TX on pin 1,
 *        P0_2 RX on pin 2, 115200 8N1 by default). J101 has no ground pin:
 *        connect the USB-serial adapter's ground to any board ground.
 *
 * log_printf() formats a whole line into a buffer and writes it under a
 * mutex, so lines from different tasks do not interleave.
 */
#ifndef LOG_H
#define LOG_H

#include <stdbool.h>
#include <stdint.h>

#include "cy_result.h"

cy_rslt_t log_init(void);
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Non-blocking: true and *c set if a received byte was waiting */
bool log_getc(uint8_t *c);

#endif /* LOG_H */

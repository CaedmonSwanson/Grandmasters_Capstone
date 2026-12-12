/**
 * @file leds.h
 * @brief
 * Desired state of the 128 square LEDs (red + green per square). Any task may
 * call leds_set(); the chain tasks own the I2C buses and push the per-board
 * masks to the LED expanders when signalled.
 */
#ifndef LEDS_H
#define LEDS_H

#include <stdint.h>

void leds_init(void);

/* bit n of red/green = that LED on square n. Replaces the whole LED state. */
void leds_set(uint64_t red, uint64_t green);

/* Convenience: red on from, green on to, everything else off (0xFF = none). */
void leds_show_move(uint8_t from, uint8_t to);

/* Current 8-bit LED expander value for one RFID board. */
uint8_t leds_board_mask(uint8_t chain, uint8_t slot);

#endif /* LEDS_H */

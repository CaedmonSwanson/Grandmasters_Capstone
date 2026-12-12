/**
 * @file task_chain.h
 * @brief
 * One scanner task per Board Breakout chain (A0..A3). Each task owns its
 * chain's SPI bus, I2C bus and IRQ line, and therefore also writes that
 * chain's LED expanders. Chains run in parallel.
 *
 * Per sweep, for every present RFID board on the chain:
 *   for each antenna: field off -> select antenna -> field on -> ISO14443A
 *   activation -> post a square_reading_t to task_game.
 * Boards that are absent or failed are re-probed periodically.
 */
#ifndef TASK_CHAIN_H
#define TASK_CHAIN_H

#include <stdbool.h>
#include <stdint.h>

#include "i2c_bus.h"
#include "spi_bus.h"

#include "packet_protocol.h"

#define CHAIN_EVT_LEDS          (1u << 0)   /* LED masks changed: push to expanders */
#define CHAIN_EVT_REINIT        (1u << 1)   /* Re-initialise every board on the chain */

/* Initialise the chain buses (before the scheduler) and create the tasks. */
void task_chain_start(void);

/* SPI / I2C settings of one chain (for test modes that drive a chain directly). */
const spi_bus_cfg_t *task_chain_spi_cfg(uint8_t chain);
const i2c_bus_cfg_t *task_chain_i2c_cfg(uint8_t chain);

/* Signal one or more chains (bit c of chain_mask = chain c). */
void task_chain_signal(uint8_t chain_mask, uint32_t evt);

/* Diagnostics (benign races: values are read without locking). */
uint16_t task_chain_boards_present(void);
uint16_t task_chain_readers_ok(void);
bool     task_chain_any_fault(void);
void     task_chain_board_diag(uint8_t board_index, pkt_diag_board_t *out);

#endif /* TASK_CHAIN_H */

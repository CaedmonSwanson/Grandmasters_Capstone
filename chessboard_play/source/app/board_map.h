/**
 * @file board_map.h
 * @brief
 * Physical layout: which (chain, slot, antenna) reads which chess square, and
 * which LED expander pin is the red/green LED of each antenna.
 *
 * Squares use the chess-engine encoding: square = rank * 8 + file, a1 = 0.
 *
 * LAYOUT, as measured in the built chessboard (tables in board_map.c):
 *   - Each RFID board covers a 2x2 block of squares.
 *   - Chain c covers files 2c and 2c+1 (A0 = files a-b ... A3 = files g-h).
 *   - Slot s on a chain covers ranks 2s and 2s+1 (CS0 = ranks 1-2 ... CS3 = 7-8).
 *   - Antenna channel A1 = upper-left, A2 = upper-right, A3 = lower-left,
 *     A4 = lower-right (from White's side).
 *   - LEDs: each antenna's red/green expander pins are listed in board_map.c.
 */
#ifndef BOARD_MAP_H
#define BOARD_MAP_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint8_t chain;
    uint8_t slot;
    uint8_t antenna;
} square_loc_t;

void board_map_init(void);
uint8_t board_map_square(uint8_t chain, uint8_t slot, uint8_t antenna);
square_loc_t board_map_location(uint8_t square);
uint8_t board_map_led_bit(uint8_t antenna, bool green);

/* Antenna channel label on the RFID board silkscreen (1..4 = A1..A4) for a
 * demux output / antenna index, and back (0xFF for an invalid label). */
uint8_t board_map_antenna_label(uint8_t antenna);
uint8_t board_map_antenna_from_label(uint8_t label);

#endif /* BOARD_MAP_H */

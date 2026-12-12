/**
 * @file rfid_board.h
 * @brief
 * One "RFID Chess Squares" board: an ST25R100 reader, four antennas behind a
 * 2-to-4 demultiplexer, and eight LEDs, controlled through two TCA9534A
 * expanders on the chain's I2C bus.
 *
 * RFID-controller expander ("R", RFID_CTRL_EXP_ADDR(slot)):
 *   P0 = S0, P1 = S1        antenna select (demux: antenna = S1*2 + S0;
 *                           exactly one antenna EN is always active)
 *   P2 = RESET              ST25R100 reset (see RFID_RESET_ACTIVE_HIGH)
 *   P3 = RFID_IRQ (input)   ST25R100 IRQ; a change asserts the expander /INT,
 *                           which is the chain's shared IRQ line
 *   P4..P7                  not connected; driven low so they never float
 *
 * LED expander ("L", RFID_LED_EXP_ADDR(slot)):
 *   P0..P7 -> R800-R807 -> D800-D807 -> GND (active high)
 *
 * ANTENNA SWITCHING INTERLOCK
 * ---------------------------
 * The RF field and the S0/S1 select lines are only ever changed through this
 * module, which enforces (see ANT_SWITCH_* in app_config.h):
 *
 *   field off --(>= field_off_ms)--> S0/S1 change
 *             --(>= settle_ms)----> field on
 *
 * (field_off_ms / settle_ms start at ANT_SWITCH_FIELD_OFF_MS /
 * ANT_SWITCH_SETTLE_MS from app_config.h.)
 *
 *   - S0/S1 are never written unless the Operation register reads back with
 *     tx_en = 0 and the field has been off for ANT_SWITCH_FIELD_OFF_MS.
 *   - The field is never turned on until ANT_SWITCH_SETTLE_MS after the last
 *     S0/S1 change (including the one made when the expander is configured).
 *   - The field is turned off again as soon as each antenna read finishes.
 *
 * Do not call st25r100_field_on() or write the controller expander outputs
 * from outside this module.
 */
#ifndef RFID_BOARD_H
#define RFID_BOARD_H

#include <stdbool.h>
#include <stdint.h>

#include <FreeRTOS.h>

#include "i2c_bus.h"
#include "nfc_a.h"
#include "spi_bus.h"
#include "st25r100.h"
#include "tca9534.h"

#define RFIDB_CTRL_S0           (1u << 0)
#define RFIDB_CTRL_S1           (1u << 1)
#define RFIDB_CTRL_RESET        (1u << 2)
#define RFIDB_CTRL_IRQ          (1u << 3)
#define RFIDB_CTRL_INPUTS       RFIDB_CTRL_IRQ

#define RFIDB_ANTENNA_UNKNOWN   0xFFu

typedef enum
{
    RFIDB_STATE_ABSENT = 0,     /* RFID-controller expander did not answer      */
    RFIDB_STATE_READER_FAIL,    /* Expander OK, ST25R100 init failed            */
    RFIDB_STATE_FAULT,          /* Antenna driver current limit; reader parked  */
    RFIDB_STATE_READY,
} rfidb_state_t;

typedef struct
{
    uint8_t       chain;
    uint8_t       slot;
    i2c_bus_t    *i2c;
    tca9534_t     ctrl;
    tca9534_t     leds;
    st25r100_t    reader;
    rfidb_state_t state;
    bool          leds_present;
    uint8_t       ic_id;
    uint8_t       led_mask;         /* Last value written to the LED expander */
    st25r100_status_t last_status;
    uint16_t      errors;           /* Saturating count of failed reads / I2C errors */

    /* Timing, ms (defaults from app_config.h; the bring-up console changes them) */
    uint32_t      field_off_ms;
    uint32_t      settle_ms;
    uint32_t      guard_ms;

    /* Interlock bookkeeping */
    bool          field_on;         /* We have commanded tx_en = 1          */
    TickType_t    field_off_at;     /* Tick the field was last turned off   */
    TickType_t    antenna_set_at;   /* Tick S0/S1 were last written         */
    uint8_t       antenna;          /* Currently selected antenna or UNKNOWN */
    uint16_t      interlock_aborts; /* Switches refused (field not verified off) */
} rfid_board_t;

/* Bind a board to its chain buses and chip select (no I/O). */
void rfid_board_bind(rfid_board_t *b, uint8_t chain, uint8_t slot, i2c_bus_t *i2c, spi_bus_t *spi);

/*
 * Probe the expanders, pulse the ST25R100 reset and initialise the reader.
 * Must run in the task that will scan this board. Returns the new state.
 */
rfidb_state_t rfid_board_init(rfid_board_t *b);

/* Interlocked antenna switch, field on, guard time, ISO 14443A activation,
 * field off. */
st25r100_status_t rfid_board_read_antenna(rfid_board_t *b, uint8_t antenna, nfc_a_tag_t *tag);

/* Diagnostics: interlocked switch to 'antenna', field on for hold_ms (at
 * least the guard time, at most RFIDB_FIELD_HOLD_MAX_MS) while polling
 * Display 1 every 10 ms (i_lim is live), field off. The field is cut at the
 * first i_lim, and a current limit parks the reader in FAULT exactly like a
 * read would. *display1 is the last value read. */
#define RFIDB_FIELD_HOLD_MAX_MS     5000u
st25r100_status_t rfid_board_probe_field(rfid_board_t *b, uint8_t antenna, uint32_t hold_ms,
                                         uint8_t *display1);

/* Park the board between sweeps: field off, clear reader IRQs and re-latch the
 * expander inputs so the shared chain IRQ line is released. */
void rfid_board_idle(rfid_board_t *b);

/* Write the 8 LED outputs (bit n = Pn). Skips the I2C write if unchanged
 * unless force is set. */
cy_rslt_t rfid_board_set_leds(rfid_board_t *b, uint8_t mask, bool force);

/* Power the reader down and hold it in reset. */
void rfid_board_shutdown(rfid_board_t *b);

/* Change the interlock / guard periods (each clamped to ANT_SWITCH_MAX_MS). */
void rfid_board_set_timing(rfid_board_t *b, uint32_t field_off_ms, uint32_t settle_ms, uint32_t guard_ms);

const char *rfid_board_state_str(rfidb_state_t state);

#endif /* RFID_BOARD_H */

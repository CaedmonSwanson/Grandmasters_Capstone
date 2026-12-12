/**
 * @file task_bringup.h
 * @brief
 * Bring-up console back end (APP_BRINGUP_CONSOLE): owns one RFID board
 * (BRINGUP_CHAIN / BRINGUP_SLOT), initialises its ST25R100 through the
 * interlocked rfid_board driver, sweeps antennas A1..A4, debounces tags and
 * prints changes on the J101 debug UART:
 *
 *   [A3] PLACED   uid 04:A2:3B:1A:7F:61:80  (ATQA 0044, SAK 00)
 *   [A3] REMOVED
 *
 * The board's LEDs follow along: green while a tag is read on a square, red
 * while reads there fail, all four red while the reader is not running.
 *
 * Ported from the Chessboard-RFID-Test-Board scan task, with the same bring-up
 * safeguards (BRINGUP_MODE in app_config.h). The console task controls it only
 * through task_bringup_post(), so the board is never touched from two tasks.
 */
#ifndef TASK_BRINGUP_H
#define TASK_BRINGUP_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    BRINGUP_CMD_STATUS = 0,     /* Print status and statistics                  */
    BRINGUP_CMD_SET_FIELD_OFF,  /* arg = ms                                     */
    BRINGUP_CMD_SET_SETTLE,     /* arg = ms                                     */
    BRINGUP_CMD_SET_GUARD,      /* arg = ms                                     */
    BRINGUP_CMD_ANTENNA_MASK,   /* arg = bit mask of antenna indices (Yn); 0 = all */
    BRINGUP_CMD_PAUSE_TOGGLE,
    BRINGUP_CMD_REINIT,         /* Reset + init the reader (clears a FAULT)     */
    BRINGUP_CMD_VERBOSE_TOGGLE, /* Print every read with timing                 */
    BRINGUP_CMD_CLEAR_STATS,
    BRINGUP_CMD_SET_DRIVER_RES, /* arg = 0..15 TX driver resistance; re-inits   */
    BRINGUP_CMD_SHOW_DRIVER_RES,/* Print the current TX driver resistance       */
    BRINGUP_CMD_DIAG,           /* Dump reader supply/driver registers          */
    BRINGUP_CMD_FIELD_HOLD,     /* arg = ms: carrier on one antenna, i_lim watched */
    BRINGUP_CMD_I2C_SCAN,       /* Probe expander addresses 0x38..0x3F          */
    BRINGUP_CMD_LED_TEST,       /* arg = expander pin 0..7, 8 = all, 0xFF = normal */
} bringup_cmd_kind_t;

void task_bringup_start(void);

bool task_bringup_post(bringup_cmd_kind_t kind, uint32_t arg);

#endif /* TASK_BRINGUP_H */

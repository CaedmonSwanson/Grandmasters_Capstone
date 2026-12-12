/**
 * @file task_bringup.c
 * @brief Single-board bring-up scanner with console control. See task_bringup.h.
 */
#include "task_bringup.h"

#include <stdio.h>
#include <string.h>

#include <FreeRTOS.h>
#include <queue.h>
#include <task.h>

#include "app_config.h"
#include "board_map.h"
#include "clock_eco.h"
#include "i2c_bus.h"
#include "log.h"
#include "rfid_board.h"
#include "spi_bus.h"
#include "task_chain.h"

#define ALL_ANTENNAS        ((1u << ANTENNAS_PER_BOARD) - 1u)
#define UID_STR_LEN         (3u * NFC_A_UID_MAX)

typedef struct
{
    uint8_t   kind;
    uint32_t  arg;
} bringup_cmd_t;

/******************************************************************************/
/* State                                                                      */
/******************************************************************************/
typedef struct
{
    bool              present;          /* Reported state                    */
    nfc_a_tag_t       tag;              /* Reported tag                      */
    nfc_a_tag_t       cand;             /* Candidate being debounced         */
    uint8_t           cand_count;
    uint8_t           miss_count;
    uint8_t           err_hits;         /* Consecutive failed reads          */
    uint8_t           err_clear;        /* Consecutive clean reads           */
    bool              error;            /* Debounced: red LED on             */
    st25r100_status_t last_err;         /* Last error printed (OK = none)    */

    uint32_t          reads;
    uint32_t          tags;
    uint32_t          no_response;
    uint32_t          errors;
    uint32_t          last_read_ms;     /* Switch + guard + activation       */
    uint32_t          max_read_ms;
} ant_track_t;

static spi_bus_t     spi;
static i2c_bus_t     i2c;
static rfid_board_t  board;
static ant_track_t   ants[ANTENNAS_PER_BOARD];
static QueueHandle_t cmd_queue;
static StaticQueue_t cmd_queue_buf;
static uint8_t       cmd_queue_storage[BRINGUP_CMD_QUEUE_LEN * sizeof(bringup_cmd_t)];

static bool          buses_ok;
static bool          paused = (BOOT_PAUSED != 0);
static bool          fault_latched;     /* Current-limit FAULT not yet cleared by 'r' */
static uint8_t       fault_d_res;       /* d_res when it tripped */
static bool          verbose;
static uint32_t      antenna_mask = ALL_ANTENNAS;   /* bit n = antenna index (Yn) */
static uint32_t      sweeps;
static uint32_t      last_sweep_ms;
static uint32_t      max_sweep_ms;
static TickType_t    retry_at;
static rfidb_state_t reported_state = RFIDB_STATE_ABSENT;
static bool          reported_once;
static uint16_t      led_override = 0xFFFFu;    /* 'l' command: forced LED mask, or none */

/******************************************************************************/
/* Helpers                                                                    */
/******************************************************************************/
static uint32_t ticks_to_ms(TickType_t t)
{
    return (uint32_t)((uint64_t)t * 1000u / configTICK_RATE_HZ);
}

static unsigned label(uint8_t a)
{
    return (unsigned)board_map_antenna_label(a);
}

static bool uid_equal(const nfc_a_tag_t *a, const nfc_a_tag_t *b)
{
    return (a->uid_len == b->uid_len) && (memcmp(a->uid, b->uid, a->uid_len) == 0);
}

/* "04:A2:3B:..." into buf (at least UID_STR_LEN bytes) */
static const char *uid_str(const nfc_a_tag_t *tag, char *buf)
{
    static const char hex[] = "0123456789ABCDEF";
    uint8_t i;
    char   *p = buf;

    for (i = 0; i < tag->uid_len; i++)
    {
        if (i != 0u)
        {
            *p++ = ':';
        }
        *p++ = hex[tag->uid[i] >> 4];
        *p++ = hex[tag->uid[i] & 0x0Fu];
    }
    *p = '\0';
    return buf;
}

/* First antenna index in the mask, in A1..A4 label order */
static uint8_t first_selected_antenna(void)
{
    uint8_t l;

    for (l = 1; l <= ANTENNAS_PER_BOARD; l++)
    {
        uint8_t a = board_map_antenna_from_label(l);

        if ((a < ANTENNAS_PER_BOARD) && ((antenna_mask & (1u << a)) != 0u))
        {
            return a;
        }
    }
    return 0;
}

static void print_tag_line(uint8_t a, const char *what, const nfc_a_tag_t *tag)
{
    char uid[UID_STR_LEN];

    if (tag != NULL)
    {
        log_printf("[A%u] %-8s uid %s  (ATQA %04X, SAK %02X)\r\n", label(a), what,
                   uid_str(tag, uid), tag->atqa, tag->sak);
    }
    else
    {
        log_printf("[A%u] %s\r\n", label(a), what);
    }
}

/******************************************************************************/
/* LEDs                                                                       */
/******************************************************************************/
static uint8_t red_all(void)
{
    uint8_t mask = 0;
    uint8_t a;

    for (a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        mask |= (uint8_t)(1u << board_map_led_bit(a, false));
    }
    return mask;
}

static void update_leds(void)
{
    uint8_t mask = 0;
    uint8_t a;

    if (!board.leds_present)
    {
        return;
    }
    if (led_override != 0xFFFFu)
    {
        (void)rfid_board_set_leds(&board, (uint8_t)led_override, false);
        return;
    }
    if (board.state != RFIDB_STATE_READY)
    {
        mask = red_all();
    }
    else
    {
        for (a = 0; a < ANTENNAS_PER_BOARD; a++)
        {
            if (ants[a].present)
            {
                mask |= (uint8_t)(1u << board_map_led_bit(a, true));
            }
            if (ants[a].error)
            {
                mask |= (uint8_t)(1u << board_map_led_bit(a, false));
            }
        }
    }
    (void)rfid_board_set_leds(&board, mask, false);
}

/******************************************************************************/
/* Status / diagnostics                                                       */
/******************************************************************************/
static void print_status(void)
{
    uint8_t l;

    log_printf("\r\n--- status ---\r\n");
    log_printf("Board: J200_A%u CS%u (expanders 0x%02X / 0x%02X), LED expander %s\r\n",
               (unsigned)BRINGUP_CHAIN, (unsigned)BRINGUP_SLOT,
               (unsigned)RFID_CTRL_EXP_ADDR(BRINGUP_SLOT), (unsigned)RFID_LED_EXP_ADDR(BRINGUP_SLOT),
               board.leds_present ? "ok" : "not answering");
    log_printf("Reader: %s, IC ID 0x%02X, last %s, errors %u, interlock aborts %u%s\r\n",
               rfid_board_state_str(board.state), board.ic_id,
               st25r100_status_str(board.last_status), board.errors, board.interlock_aborts,
               paused ? ", PAUSED" : "");
    if (fault_latched)
    {
        log_printf("FAULT latched: current limit tripped at d_res %u. Remove power and check the RF path, then 'r'\r\n",
                   (unsigned)fault_d_res);
    }
    log_printf("Timing: field-off %lu ms, settle %lu ms, guard %lu ms (o/t/g to change)\r\n",
               (unsigned long)board.field_off_ms, (unsigned long)board.settle_ms,
               (unsigned long)board.guard_ms);
    log_printf("TX driver resistance %u of 0..%u (higher = less power; d to change, lowest allowed %u)%s\r\n",
               (unsigned)board.reader.tx_driver_res, (unsigned)ST25R100_TX_DRIVER_RES_MAX,
               (unsigned)TX_DRIVER_RES_MIN, BRINGUP_MODE ? ", BRING-UP MODE" : ", regular mode");
    log_printf("Sweeps: %lu, last %lu ms, max %lu ms; SPI errors %lu, I2C errors %lu; crystal %s\r\n",
               (unsigned long)sweeps, (unsigned long)last_sweep_ms, (unsigned long)max_sweep_ms,
               (unsigned long)spi.errors, (unsigned long)i2c.errors,
               (clock_eco_status == CLOCK_ECO_RUNNING) ? "running" : "not used");
    for (l = 1; l <= ANTENNAS_PER_BOARD; l++)
    {
        uint8_t      a = board_map_antenna_from_label(l);
        ant_track_t *t = &ants[a];
        char         uid[UID_STR_LEN];

        log_printf("  A%u (Y%u)%s: %s%s%s | reads %lu, tag %lu, none %lu, err %lu, read %lu ms (max %lu)\r\n",
                   (unsigned)l, (unsigned)a, (antenna_mask & (1u << a)) ? "" : " (skipped)",
                   t->present ? "tag " : "empty", t->present ? uid_str(&t->tag, uid) : "",
                   t->error ? ", READ ERRORS" : "",
                   (unsigned long)t->reads, (unsigned long)t->tags,
                   (unsigned long)t->no_response, (unsigned long)t->errors,
                   (unsigned long)t->last_read_ms, (unsigned long)t->max_read_ms);
    }
    log_printf("--------------\r\n");
}

static void forget_tags(void);
static void latch_fault(void);

static void print_display1(const char *when, uint8_t d1)
{
    uint32_t mv = ST25R100_REGC_MV(d1);

    log_printf("  Display1 %-14s 0x%02X: i_lim %u, agd_ok %u, osc_ok %u, regc %2u (VDD_DR set to %lu.%02lu V)\r\n",
               when, d1, (d1 & ST25R100_DISPLAY1_I_LIM) ? 1u : 0u,
               (d1 & ST25R100_DISPLAY1_AGD_OK) ? 1u : 0u, (d1 & ST25R100_DISPLAY1_OSC_OK) ? 1u : 0u,
               (unsigned)(d1 & ST25R100_DISPLAY1_REGC_MASK),
               (unsigned long)(mv / 1000u), (unsigned long)((mv % 1000u) / 10u));
}

static void print_diag(void)
{
    st25r100_regs_t   r;
    st25r100_status_t st;
    uint8_t           d1_on;
    uint8_t           a = first_selected_antenna();

    log_printf("\r\n--- reader diagnostics ---\r\n");
    if (board.state != RFIDB_STATE_READY)
    {
        log_printf("Reader is %s and held in reset, so its registers cannot be read. "
                   "'r' to re-initialise.\r\n", rfid_board_state_str(board.state));
        log_printf("--------------------------\r\n");
        return;
    }

    st25r100_read_diag(&board.reader, &r);
    log_printf("  IC ID 0x%02X%s\r\n", r.ic_id, ((r.ic_id >> 3) == 21u) ? "" : "  (NOT an ST25R100: SPI problem?)");
    log_printf("  Operation 0x%02X: en %u, rx_en %u, tx_en %u\r\n", r.operation,
               (r.operation >> 1) & 1u, (r.operation >> 4) & 1u, (r.operation >> 5) & 1u);
    log_printf("  Regulator 0x%02X: %s, target drop %u mV; General 0x%02X; Driver d_res %u\r\n",
               r.regulator, (r.general & 1u) ? "manual (reg_s=1)" : "auto (adjust regulators)",
               200u + (50u * (unsigned)(r.regulator >> 5)), r.general, (unsigned)(r.tx_driver & 0x0Fu));
    print_display1("(field off)", r.display1);

    /* Field-on probe on the first selected antenna, through the interlock */
    st = rfid_board_probe_field(&board, a, 0u, &d1_on);
    if ((st == ST25R100_OK) || (st == ST25R100_ERR_CURRENT_LIMIT))
    {
        char when[16];

        (void)snprintf(when, sizeof(when), "(field on A%u)", label(a));
        print_display1(when, d1_on);
    }
    if (st == ST25R100_ERR_CURRENT_LIMIT)
    {
        log_printf("  VDD_DR is in CURRENT LIMIT with the field on: the antenna driver is overloaded.\r\n"
                   "  Reader parked in reset; check the A%u RF path, then 'r'.\r\n", label(a));
        latch_fault();
    }
    else if (st != ST25R100_OK)
    {
        log_printf("  Field-on probe failed: %s\r\n", st25r100_status_str(st));
    }
    log_printf("  Expect: osc_ok 1, agd_ok 1, i_lim 0, regc near the top (VDD ~5 V -> ~4.6-4.9 V).\r\n"
               "  While paused (Ready mode), VDD_DR at C108/C109 should measure close to the regc value.\r\n");
    log_printf("--------------------------\r\n");
}

/* Continuous carrier for current and RFO measurements. Scanning only has the
 * field on for part of each sweep, so a meter reads less than the driver
 * really draws. */
static void field_hold(uint32_t ms)
{
    st25r100_status_t st;
    uint8_t           d1;
    uint8_t           a = first_selected_antenna();

    if (board.state != RFIDB_STATE_READY)
    {
        log_printf("Field hold: reader is %s%s\r\n", rfid_board_state_str(board.state),
                   fault_latched ? " (FAULT latched)" : "; 'r' first");
        return;
    }
    if (ms > RFIDB_FIELD_HOLD_MAX_MS)
    {
        ms = RFIDB_FIELD_HOLD_MAX_MS;
    }
    forget_tags();
    log_printf("Field ON, A%u, d_res %u, for %lu ms (cut at i_lim)...\r\n", label(a),
               (unsigned)board.reader.tx_driver_res, (unsigned long)ms);
    st = rfid_board_probe_field(&board, a, ms, &d1);
    log_printf("Field OFF\r\n");
    if ((st == ST25R100_OK) || (st == ST25R100_ERR_CURRENT_LIMIT))
    {
        print_display1("(end of hold)", d1);
    }
    if (st == ST25R100_ERR_CURRENT_LIMIT)
    {
        log_printf("[A%u] FAULT: current limit during the field hold\r\n", label(a));
        latch_fault();
    }
    else if (st != ST25R100_OK)
    {
        log_printf("Field hold failed: %s\r\n", st25r100_status_str(st));
    }
}

/* Read-only probe of the RFID board address range on this chain */
static void i2c_scan(void)
{
    uint8_t n;
    uint8_t v;

    log_printf("I2C J200_A%u, 0x38..0x3F:", (unsigned)BRINGUP_CHAIN);
    for (n = 0; n < 8u; n++)
    {
        uint8_t addr = (uint8_t)(TCA9534A_BASE_ADDR + n);

        if (i2c_bus_reg_read(&i2c, addr, 0x00, &v, 1) == CY_RSLT_SUCCESS)
        {
            log_printf(" 0x%02X(CS%u %s)", addr, (unsigned)(n >> 1), (n & 1u) ? "LED" : "ctrl");
        }
    }
    log_printf("\r\n");
}

static void clear_stats(void)
{
    uint8_t a;

    for (a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        ants[a].reads = 0;
        ants[a].tags = 0;
        ants[a].no_response = 0;
        ants[a].errors = 0;
        ants[a].max_read_ms = 0;
    }
    sweeps = 0;
    max_sweep_ms = 0;
    board.errors = 0;
    board.interlock_aborts = 0;
    spi.errors = 0;
    i2c.errors = 0;
}

static void forget_tags(void)
{
    uint8_t a;

    for (a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        if (ants[a].present)
        {
            print_tag_line(a, "REMOVED", NULL);
        }
        ants[a].present = false;
        ants[a].cand_count = 0;
        ants[a].miss_count = 0;
        ants[a].err_hits = 0;
        ants[a].err_clear = 0;
        ants[a].error = false;
        ants[a].last_err = ST25R100_OK;
    }
}

/* A current-limit FAULT stays latched until 'r'. In bring-up mode the drive
 * also drops back to the safe boot value, so 'r' cannot re-trip it at the
 * setting that just overloaded it. */
static void latch_fault(void)
{
    if (!fault_latched)
    {
        fault_latched = true;
        fault_d_res = board.reader.tx_driver_res;
        log_printf("FAULT latched at d_res %u. Remove power and check the RF path before 'r'.\r\n",
                   (unsigned)fault_d_res);
        if (board.reader.tx_driver_res < BOOT_TX_DRIVER_RES)
        {
            board.reader.tx_driver_res = BOOT_TX_DRIVER_RES;
            log_printf("Safeguard: d_res set back to %u for the next 'r'.\r\n",
                       (unsigned)BOOT_TX_DRIVER_RES);
        }
    }
    reported_state = board.state;
    forget_tags();
    update_leds();
}

static void bring_up_reader(void)
{
    rfidb_state_t state = rfid_board_init(&board);

    if (state == RFIDB_STATE_READY)
    {
        log_printf("Reader ready: IC ID 0x%02X (expect 0xA9, or 0xA8 on rev 1.0 silicon); LED expander %s\r\n",
                   board.ic_id, board.leds_present ? "ok" : "NOT answering");
    }
    else if ((state == RFIDB_STATE_FAULT) && (board.last_status == ST25R100_ERR_CURRENT_LIMIT))
    {
        log_printf("Reader FAULT: current limit during init (regulator calibration, field on) at d_res %u\r\n",
                   (unsigned)board.reader.tx_driver_res);
        latch_fault();
    }
    else if ((state != reported_state) || !reported_once)
    {
        /* Report a failure once, not on every retry */
        if (state == RFIDB_STATE_ABSENT)
        {
            log_printf("Board not found: controller expander 0x%02X does not answer on J200_A%u I2C "
                       "('i' to scan the bus) -- retrying\r\n",
                       (unsigned)RFID_CTRL_EXP_ADDR(BRINGUP_SLOT), (unsigned)BRINGUP_CHAIN);
        }
        else
        {
            log_printf("Reader %s: %s%s\r\n", rfid_board_state_str(state),
                       st25r100_status_str(board.last_status),
                       (state == RFIDB_STATE_FAULT) ? " -- check the antenna path, then 'r'"
                                                    : " -- retrying");
        }
    }
    reported_state = state;
    reported_once = true;
    retry_at = xTaskGetTickCount() + pdMS_TO_TICKS(BRINGUP_REINIT_RETRY_MS);
    update_leds();
}

/* Debounce one read and print changes */
static void track(uint8_t a, st25r100_status_t status, const nfc_a_tag_t *tag)
{
    ant_track_t *t = &ants[a];

    t->reads++;

    /* Red LED: reads failing with something other than "no tag" */
    if ((status == ST25R100_OK) || (status == ST25R100_ERR_NO_RESPONSE))
    {
        t->err_hits = 0;
        if (t->err_clear < UINT8_MAX)
        {
            t->err_clear++;
        }
        if (t->err_clear >= BRINGUP_ERR_CLEAR_READS)
        {
            t->error = false;
        }
    }
    else
    {
        t->err_clear = 0;
        if (t->err_hits < UINT8_MAX)
        {
            t->err_hits++;
        }
        if (t->err_hits >= BRINGUP_ERR_READS)
        {
            t->error = true;
        }
    }

    if (status == ST25R100_OK)
    {
        t->tags++;
        t->miss_count = 0;
        t->last_err = ST25R100_OK;
        if ((t->cand_count > 0u) && uid_equal(&t->cand, tag))
        {
            if (t->cand_count < UINT8_MAX)
            {
                t->cand_count++;
            }
        }
        else
        {
            t->cand = *tag;
            t->cand_count = 1;
        }
        if ((t->cand_count >= BRINGUP_PRESENT_READS) && (!t->present || !uid_equal(&t->tag, &t->cand)))
        {
            print_tag_line(a, t->present ? "CHANGED" : "PLACED", &t->cand);
            t->present = true;
            t->tag = t->cand;
        }
    }
    else if (status == ST25R100_ERR_NO_RESPONSE)
    {
        t->no_response++;
        t->cand_count = 0;
        t->last_err = ST25R100_OK;
        if (t->miss_count < UINT8_MAX)
        {
            t->miss_count++;
        }
        if (t->present && (t->miss_count >= BRINGUP_ABSENT_READS))
        {
            print_tag_line(a, "REMOVED", NULL);
            t->present = false;
        }
    }
    else
    {
        /* Collision, CRC/framing, timeout, bus...: presence unchanged. Print
         * once per change of error so a stuck fault does not flood. */
        t->errors++;
        t->cand_count = 0;
        if (status != t->last_err)
        {
            log_printf("[A%u] read error: %s\r\n", label(a), st25r100_status_str(status));
            t->last_err = status;
        }
    }
}

static void print_mask(void)
{
    uint8_t l;

    log_printf("Scanning:");
    for (l = 1; l <= ANTENNAS_PER_BOARD; l++)
    {
        if ((antenna_mask & (1u << board_map_antenna_from_label(l))) != 0u)
        {
            log_printf(" A%u", (unsigned)l);
        }
    }
    log_printf("\r\n");
}

static void handle_cmd(const bringup_cmd_t *cmd)
{
    switch ((bringup_cmd_kind_t)cmd->kind)
    {
        case BRINGUP_CMD_STATUS:
            print_status();
            break;

        case BRINGUP_CMD_SET_FIELD_OFF:
            rfid_board_set_timing(&board, cmd->arg, board.settle_ms, board.guard_ms);
            log_printf("Field-off time %lu ms\r\n", (unsigned long)board.field_off_ms);
            break;

        case BRINGUP_CMD_SET_SETTLE:
            rfid_board_set_timing(&board, board.field_off_ms, cmd->arg, board.guard_ms);
            log_printf("Settle time %lu ms\r\n", (unsigned long)board.settle_ms);
            break;

        case BRINGUP_CMD_SET_GUARD:
            rfid_board_set_timing(&board, board.field_off_ms, board.settle_ms, cmd->arg);
            log_printf("Guard time %lu ms\r\n", (unsigned long)board.guard_ms);
            break;

        case BRINGUP_CMD_ANTENNA_MASK:
            antenna_mask = cmd->arg & ALL_ANTENNAS;
            if (antenna_mask == 0u)
            {
                antenna_mask = ALL_ANTENNAS;
            }
            forget_tags();
            update_leds();
            print_mask();
            break;

        case BRINGUP_CMD_PAUSE_TOGGLE:
            paused = !paused;
            rfid_board_idle(&board);
            log_printf("Scanning %s\r\n", paused ? "paused (field off)" : "resumed");
            break;

        case BRINGUP_CMD_REINIT:
            if (fault_latched)
            {
                log_printf("Clearing FAULT (tripped at d_res %u); re-initialising at d_res %u\r\n",
                           (unsigned)fault_d_res, (unsigned)board.reader.tx_driver_res);
                fault_latched = false;
#if BRINGUP_MODE
                if (!paused)
                {
                    paused = true;
                    log_printf("Bring-up: scanning paused after a FAULT; 'x' to check, 'p' to resume\r\n");
                }
#endif
            }
            log_printf("Re-initialising reader...\r\n");
            forget_tags();
            reported_once = false;
            bring_up_reader();
            break;

        case BRINGUP_CMD_SET_DRIVER_RES:
            if (fault_latched)
            {
                log_printf("FAULT latched (current limit at d_res %u): remove power and check the RF path, "
                           "then 'r' before changing d\r\n", (unsigned)fault_d_res);
                break;
            }
            if (cmd->arg < TX_DRIVER_RES_MIN)
            {
                log_printf("d %lu refused: lowest allowed is %u (TX_DRIVER_RES_MIN in app_config.h)\r\n",
                           (unsigned long)cmd->arg, (unsigned)TX_DRIVER_RES_MIN);
                break;
            }
            /* Takes effect at init, which also re-calibrates the regulators
             * under the new load */
            board.reader.tx_driver_res = (uint8_t)((cmd->arg > ST25R100_TX_DRIVER_RES_MAX) ?
                                                   ST25R100_TX_DRIVER_RES_MAX : cmd->arg);
            log_printf("TX driver resistance %u, re-initialising reader...\r\n",
                       (unsigned)board.reader.tx_driver_res);
            forget_tags();
            reported_once = false;
            bring_up_reader();
            break;

        case BRINGUP_CMD_SHOW_DRIVER_RES:
            log_printf("TX driver resistance %u (0..%u, higher = less power; lowest allowed %u)%s\r\n",
                       (unsigned)board.reader.tx_driver_res, (unsigned)ST25R100_TX_DRIVER_RES_MAX,
                       (unsigned)TX_DRIVER_RES_MIN, fault_latched ? ", FAULT latched" : "");
            break;

        case BRINGUP_CMD_DIAG:
            print_diag();
            break;

        case BRINGUP_CMD_FIELD_HOLD:
            field_hold(cmd->arg);
            break;

        case BRINGUP_CMD_I2C_SCAN:
            i2c_scan();
            break;

        case BRINGUP_CMD_LED_TEST:
            if (!board.leds_present)
            {
                log_printf("LED expander 0x%02X is not answering ('i' to scan, 'r' to re-init)\r\n",
                           (unsigned)RFID_LED_EXP_ADDR(BRINGUP_SLOT));
                break;
            }
            if (cmd->arg == 0xFFu)
            {
                led_override = 0xFFFFu;
                log_printf("LEDs back to normal (green = tag, red = read errors)\r\n");
            }
            else if (cmd->arg >= 8u)
            {
                led_override = 0xFFu;
                log_printf("LED test: all 8 on (D800-D807). 'l' to return to normal\r\n");
            }
            else
            {
                led_override = (uint16_t)(1u << cmd->arg);
                log_printf("LED test: only P%lu on (D80%lu, %s by the measured colours). 'l' to return to normal\r\n",
                           (unsigned long)cmd->arg, (unsigned long)cmd->arg,
                           ((cmd->arg & 1u) != 0u) ? "red" : "green");
            }
            update_leds();
            break;

        case BRINGUP_CMD_VERBOSE_TOGGLE:
            verbose = !verbose;
            log_printf("Verbose %s\r\n", verbose ? "on" : "off");
            break;

        case BRINGUP_CMD_CLEAR_STATS:
            clear_stats();
            log_printf("Statistics cleared\r\n");
            break;

        default:
            break;
    }
}

/******************************************************************************/
/* Task                                                                       */
/******************************************************************************/
static void bringup_task_fn(void *arg)
{
    bringup_cmd_t cmd;
    nfc_a_tag_t   tag;
    TickType_t    sweep_start;
    TickType_t    read_start;
    uint8_t       a;
    st25r100_status_t status;
    cy_rslt_t     rslt;

    (void)arg;

    /* Buses of the chain under test: SCB SPI + SCB I2C, as the real firmware */
    rslt = spi_bus_init(&spi, task_chain_spi_cfg(BRINGUP_CHAIN));
    if (rslt == CY_RSLT_SUCCESS)
    {
        rslt = i2c_bus_init(&i2c, task_chain_i2c_cfg(BRINGUP_CHAIN));
    }
    buses_ok = (rslt == CY_RSLT_SUCCESS);
    if (!buses_ok)
    {
        log_printf("J200_A%u SPI/I2C init failed (0x%08lX); scanner stopped\r\n",
                   (unsigned)BRINGUP_CHAIN, (unsigned long)rslt);
        vTaskSuspend(NULL);
    }
    rfid_board_bind(&board, BRINGUP_CHAIN, BRINGUP_SLOT, &i2c, &spi);
    board.reader.tx_driver_res = BOOT_TX_DRIVER_RES;   /* bind sets the driver default */

#if BRINGUP_MODE
    log_printf("\r\n*** BRING-UP MODE (app_config.h) ***\r\n");
#endif
    log_printf("Boot d_res %u, lowest allowed %u; scanning %s. Green LED = tag read, red = read errors.\r\n",
               (unsigned)board.reader.tx_driver_res, (unsigned)TX_DRIVER_RES_MIN,
               paused ? "PAUSED ('p' to start)" : "A1-A4");
    log_printf("Board under test: J200_A%u CS%u. Antennas A1 (Y%u) A2 (Y%u) A3 (Y%u) A4 (Y%u).\r\n",
               (unsigned)BRINGUP_CHAIN, (unsigned)BRINGUP_SLOT,
               (unsigned)board_map_antenna_from_label(1), (unsigned)board_map_antenna_from_label(2),
               (unsigned)board_map_antenna_from_label(3), (unsigned)board_map_antenna_from_label(4));
    bring_up_reader();
    if (paused && (board.state == RFIDB_STATE_READY))
    {
        log_printf("Paused: reader in Ready mode, field off. 'x' to check it, 'a <1-4>' to pick antennas, "
                   "'p' to start scanning.\r\n");
    }

    for (;;)
    {
        /* Commands. Block here (field off) while paused or the reader is down. */
        {
            TickType_t wait = 0;

            if (paused)
            {
                wait = portMAX_DELAY;
            }
            else if (board.state != RFIDB_STATE_READY)
            {
                TickType_t now = xTaskGetTickCount();

                wait = ((int32_t)(retry_at - now) > 0) ? (retry_at - now) : 0;
                if (board.state == RFIDB_STATE_FAULT)
                {
                    wait = portMAX_DELAY;   /* Needs 'r' */
                }
            }
            while (xQueueReceive(cmd_queue, &cmd, wait) == pdPASS)
            {
                handle_cmd(&cmd);
                wait = 0;
            }
        }
        if (paused)
        {
            continue;
        }
        if (board.state != RFIDB_STATE_READY)
        {
            if ((board.state != RFIDB_STATE_FAULT) &&
                ((int32_t)(xTaskGetTickCount() - retry_at) >= 0))
            {
                bring_up_reader();
            }
            continue;
        }

        /* One sweep, in A1..A4 order */
        sweep_start = xTaskGetTickCount();
        for (uint8_t l = 1; (l <= ANTENNAS_PER_BOARD) && (board.state == RFIDB_STATE_READY); l++)
        {
            a = board_map_antenna_from_label(l);
            if ((antenna_mask & (1u << a)) == 0u)
            {
                continue;
            }
            read_start = xTaskGetTickCount();
            status = rfid_board_read_antenna(&board, a, &tag);
            ants[a].last_read_ms = ticks_to_ms(xTaskGetTickCount() - read_start);
            if (ants[a].last_read_ms > ants[a].max_read_ms)
            {
                ants[a].max_read_ms = ants[a].last_read_ms;
            }

            if (verbose)
            {
                char uid[UID_STR_LEN];

                log_printf("  A%u %-12s %3lu ms  %s\r\n", label(a), st25r100_status_str(status),
                           (unsigned long)ants[a].last_read_ms,
                           (status == ST25R100_OK) ? uid_str(&tag, uid) : "");
            }

            if (status == ST25R100_ERR_CURRENT_LIMIT)
            {
                log_printf("[A%u] FAULT: antenna driver current limit. Reader held in reset; "
                           "check the A%u path, then 'r'\r\n", label(a), label(a));
                latch_fault();
                break;
            }
            track(a, status, &tag);
        }
        if (board.state == RFIDB_STATE_READY)
        {
            rfid_board_idle(&board);
        }
        update_leds();

        sweeps++;
        last_sweep_ms = ticks_to_ms(xTaskGetTickCount() - sweep_start);
        if (last_sweep_ms > max_sweep_ms)
        {
            max_sweep_ms = last_sweep_ms;
        }
        vTaskDelay(pdMS_TO_TICKS(SCAN_SWEEP_IDLE_MS));
    }
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/
void task_bringup_start(void)
{
    cmd_queue = xQueueCreateStatic(BRINGUP_CMD_QUEUE_LEN, sizeof(bringup_cmd_t),
                                   cmd_queue_storage, &cmd_queue_buf);
    (void)xTaskCreate(bringup_task_fn, "Bringup", BRINGUP_TASK_STACK_WORDS, NULL,
                      BRINGUP_TASK_PRIORITY, NULL);
}

bool task_bringup_post(bringup_cmd_kind_t kind, uint32_t arg)
{
    bringup_cmd_t cmd = { .kind = (uint8_t)kind, .arg = arg };

    return xQueueSend(cmd_queue, &cmd, pdMS_TO_TICKS(100)) == pdPASS;
}

/**
 * @file task_led_test.c
 * @brief Single-board test without a serial terminal (APP_LED_TEST).
 *
 * LED_TEST_MODE_BLINK
 *   Blink LED_TEST_MASK on the board's LED expander. The RFID-controller
 *   expander (R) is never written, so its pins stay inputs and R100/D100 keep
 *   the ST25R100 in reset: no RF field.
 *
 * LED_TEST_MODE_TAGS
 *   Initialise the board through rfid_board (reset, ST25R100 init, antenna
 *   interlock) and sweep its antennas (LED_TEST_ANTENNA_MASK). A square's
 *   green LED is on while a tag is read on it; its red LED is on while reads
 *   on that antenna fail with something other than "no tag" (collision, CRC/
 *   parity/framing, timeout): a tag is there but cannot be read cleanly. If the reader is not running, all 8 LEDs flash an
 *   error code: N flashes, a 2 s dark gap, repeat. N is the st25r100_status_t:
 *     5  TIMEOUT        Adjust Regulators never finished
 *     6  CHIP_ID        IC identity register is not an ST25R100: no SPI
 *                       communication (MISO/MOSI/SCLK/CS path, series
 *                       resistors, reader held in reset, wrong CS strap)
 *     7  OSC            27.12 MHz crystal never started
 *     8  CURRENT_LIMIT  antenna driver current limit; the reader is held in
 *                       reset and NOT retried until power-cycled
 *     9  BUS            SPI or expander (I2C) write failed
 *   Codes other than 8 are retried every LED_TEST_INIT_RETRY_MS.
 *
 * LED_TEST_MODE_PINS
 *   Square waves on the chain's SPI pins for tracing the nets with a scope or
 *   DMM (frequencies in app_config.h). No I2C traffic; readers stay in reset.
 *
 * BLINK and TAGS bit-bang the chain's I2C bus and try both SDA/SCL orientations,
 * the configured one (RFID_I2C_SDA_SCL_SWAPPED) first, so they work whether or
 * not the connector swap has been fixed.
 *
 * Debugger: 'led_test' shows the orientation found, which addresses answered,
 * the reader state, and per-antenna counts.
 */
#include "task_led_test.h"

#include <stdbool.h>
#include <string.h>

#include "cyhal.h"
#include <FreeRTOS.h>
#include <task.h>

#include "app_config.h"
#include "board_map.h"
#include "board_pins.h"
#include "i2c_bus.h"
#include "rfid_board.h"
#include "spi_bus.h"
#include "task_chain.h"
#include "tca9534.h"

#define LED_TEST_STACK_WORDS    768u
#define LED_TEST_PRIORITY       2u
#define LED_TEST_RETRY_MS       1000u
#define LED_TEST_MAX_FAILS      3u      /* Failed LED writes before searching again */
#define LED_TEST_MAX_BUS_SWEEPS 5u      /* Sweeps with every read a bus error -> search again */
#define LED_TEST_CODE_ON_MS     250u    /* Error code: each flash on ...        */
#define LED_TEST_CODE_OFF_MS    350u    /* ... and off                         */
#define LED_TEST_CODE_GAP_MS    2000u   /* Dark gap before the code repeats    */

typedef struct
{
    uint32_t reads;
    uint32_t tags;              /* Reads that returned a UID                    */
    uint32_t errors;            /* Reads that failed other than "no tag"        */
    uint8_t  hits;              /* Consecutive reads with a tag                 */
    uint8_t  misses;            /* Consecutive reads without one                */
    uint8_t  err_hits;          /* Consecutive reads that failed (not "no tag") */
    uint8_t  err_clear;         /* Consecutive clean reads (tag or no tag)      */
    bool     error;             /* Debounced: red LED on                        */
    st25r100_status_t last;     /* Last read result                             */
    bool     present;           /* Debounced: LED on                            */
    uint8_t  uid_len;           /* Last UID seen                                */
    uint8_t  uid[NFC_A_UID_MAX];
} led_test_antenna_t;

typedef struct
{
    uint8_t   mode;             /* LED_TEST_MODE_*                              */
    uint8_t   ctrl_addr;        /* R expander (reader control)                  */
    uint8_t   led_addr;         /* L expander                                   */
    bool      found;            /* Expander answered on one orientation          */
    bool      swapped;          /* Orientation that worked: true = MCU SCL net
                                   carries the board's SDA                      */
    uint8_t   ack_mask[2];      /* Per orientation tried ([0] = configured):
                                   bit n set = 0x38+n answered                  */
    uint32_t  attempts;         /* Times both orientations were tried           */
    uint32_t  writes_ok;
    uint32_t  writes_failed;
    cy_rslt_t last_err;

    /* TAGS mode */
    rfidb_state_t     state;
    uint8_t           ic_id;
    st25r100_status_t last_status;
    uint32_t          inits;
    uint32_t          sweeps;
    uint8_t           present_mask; /* bit a = tag on antenna a                 */
    uint8_t           error_mask;   /* bit a = read errors on antenna a         */
    led_test_antenna_t ant[ANTENNAS_PER_BOARD];
} led_test_status_t;

volatile led_test_status_t led_test;

static const cyhal_gpio_t chain_sda[NUM_CHAINS] =
    { CHAIN0_I2C_SDA, CHAIN1_I2C_SDA, CHAIN2_I2C_SDA, CHAIN3_I2C_SDA };
static const cyhal_gpio_t chain_scl[NUM_CHAINS] =
    { CHAIN0_I2C_SCL, CHAIN1_I2C_SCL, CHAIN2_I2C_SCL, CHAIN3_I2C_SCL };

static i2c_bus_cfg_t bus_cfg;
static i2c_bus_t     bus;
static tca9534_t     leds;          /* BLINK mode */
static spi_bus_t     spi;           /* TAGS mode  */
static rfid_board_t  board;         /* TAGS mode  */

/******************************************************************************/
/* Bus discovery                                                              */
/******************************************************************************/

/* Bring the bus up in one orientation; true if 'want' answers */
static bool try_orientation(uint8_t idx, bool swapped, uint8_t want)
{
    uint8_t   n;
    uint8_t   v;
    cy_rslt_t rslt;

    memset(&bus_cfg, 0, sizeof(bus_cfg));
    bus_cfg.name = "LEDTEST";
    bus_cfg.backend = I2C_BUS_BITBANG;
    bus_cfg.sda = swapped ? chain_scl[LED_TEST_CHAIN] : chain_sda[LED_TEST_CHAIN];
    bus_cfg.scl = swapped ? chain_sda[LED_TEST_CHAIN] : chain_scl[LED_TEST_CHAIN];
    bus_cfg.freq_hz = RFID_I2C_FREQ_HZ;
    bus_cfg.internal_pullups = RFID_I2C_INTERNAL_PULLUPS;

    rslt = i2c_bus_init(&bus, &bus_cfg);
    if (rslt != CY_RSLT_SUCCESS)
    {
        led_test.last_err = rslt;
        i2c_bus_free(&bus);
        return false;
    }

    /* Read-only probe of the RFID board address range, for the debugger */
    led_test.ack_mask[idx] = 0;
    for (n = 0; n < 8u; n++)
    {
        if (i2c_bus_reg_read(&bus, (uint8_t)(TCA9534A_BASE_ADDR + n), 0x00, &v, 1) == CY_RSLT_SUCCESS)
        {
            led_test.ack_mask[idx] |= (uint8_t)(1u << n);
        }
    }

    if ((led_test.ack_mask[idx] & (1u << (want - TCA9534A_BASE_ADDR))) == 0u)
    {
        i2c_bus_free(&bus);
        return false;
    }
    led_test.swapped = swapped;
    return true;
}

static bool find_bus(uint8_t want)
{
    led_test.attempts++;
    if (try_orientation(0, RFID_I2C_SDA_SCL_SWAPPED != 0, want))
    {
        return true;
    }
    return try_orientation(1, RFID_I2C_SDA_SCL_SWAPPED == 0, want);
}

static void count_write(cy_rslt_t rslt, uint32_t *fails)
{
    if (rslt == CY_RSLT_SUCCESS)
    {
        led_test.writes_ok++;
        *fails = 0;
    }
    else
    {
        led_test.writes_failed++;
        led_test.last_err = rslt;
        (*fails)++;
    }
}

/******************************************************************************/
/* BLINK mode                                                                 */
/******************************************************************************/
static void blink_mode(void)
{
    uint32_t  fails = 0;
    cy_rslt_t rslt;

    for (;;)
    {
        if (!led_test.found)
        {
            led_test.found = find_bus(led_test.led_addr);
            if (led_test.found)
            {
                /* All 8 pins outputs, LEDs on */
                rslt = tca9534_init(&leds, &bus, led_test.led_addr, 0x00, LED_TEST_MASK);
                if (rslt != CY_RSLT_SUCCESS)
                {
                    led_test.last_err = rslt;
                    led_test.found = false;
                    i2c_bus_free(&bus);
                }
            }
            if (!led_test.found)
            {
                vTaskDelay(pdMS_TO_TICKS(LED_TEST_RETRY_MS));
                continue;
            }
            fails = 0;
        }

        count_write(tca9534_write_outputs(&leds, LED_TEST_MASK), &fails);
        vTaskDelay(pdMS_TO_TICKS(LED_TEST_ON_MS));
        if (LED_TEST_OFF_MS > 0u)
        {
            count_write(tca9534_write_outputs(&leds, 0x00), &fails);
            vTaskDelay(pdMS_TO_TICKS(LED_TEST_OFF_MS));
        }

        /* Board unplugged or bus upset: search again */
        if (fails >= LED_TEST_MAX_FAILS)
        {
            led_test.found = false;
            i2c_bus_free(&bus);
        }
    }
}

/******************************************************************************/
/* TAGS mode                                                                  */
/******************************************************************************/
static uint8_t square_mask(uint8_t present, uint8_t errors)
{
    uint8_t mask = 0;
    uint8_t a;

    for (a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        if (((present & (1u << a)) != 0u) && LED_TEST_TAG_GREEN)
        {
            mask |= (uint8_t)(1u << board_map_led_bit(a, true));
        }
        if (((present & (1u << a)) != 0u) && LED_TEST_TAG_RED)
        {
            mask |= (uint8_t)(1u << board_map_led_bit(a, false));
        }
        if (((errors & (1u << a)) != 0u) && LED_TEST_ERR_RED)
        {
            mask |= (uint8_t)(1u << board_map_led_bit(a, false));
        }
    }
    return mask;
}

/*
 * Flash all 8 LEDs 'code' times, then stay dark for LED_TEST_CODE_GAP_MS.
 * The count is the st25r100_status_t that stopped the reader (see the table
 * at the top of this file). All 8 LEDs are used so the code reads the same
 * whatever the red/green layout is.
 */
static void blink_code(uint8_t code)
{
    uint32_t fails = 0;
    uint8_t  i;

    for (i = 0; i < code; i++)
    {
        count_write(rfid_board_set_leds(&board, 0xFF, true), &fails);
        vTaskDelay(pdMS_TO_TICKS(LED_TEST_CODE_ON_MS));
        count_write(rfid_board_set_leds(&board, 0x00, true), &fails);
        vTaskDelay(pdMS_TO_TICKS(LED_TEST_CODE_OFF_MS));
    }
    vTaskDelay(pdMS_TO_TICKS(LED_TEST_CODE_GAP_MS));
}

/* Code to show for a reader that is not running */
static uint8_t failure_code(void)
{
    if (board.state == RFIDB_STATE_FAULT)
    {
        return (uint8_t)ST25R100_ERR_CURRENT_LIMIT;
    }
    if (board.last_status == ST25R100_OK)
    {
        return (uint8_t)ST25R100_ERR_BUS;   /* Failed without a reader error: expander write */
    }
    return (uint8_t)board.last_status;
}

static void forget_tags(void)
{
    memset((void *)led_test.ant, 0, sizeof(led_test.ant));
    led_test.present_mask = 0;
    led_test.error_mask = 0;
}

/* Debounce one read into the antenna's LED state */
static void track(uint8_t a, st25r100_status_t status, const nfc_a_tag_t *tag)
{
    volatile led_test_antenna_t *t = &led_test.ant[a];

    t->reads++;
    t->last = status;
    if ((status == ST25R100_OK) || (status == ST25R100_ERR_NO_RESPONSE))
    {
        t->err_hits = 0;
        if (t->err_clear < UINT8_MAX)
        {
            t->err_clear++;
        }
        if (t->err_clear >= LED_TEST_ERR_CLEAR_READS)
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
        if (t->err_hits >= LED_TEST_ERR_READS)
        {
            t->error = true;
        }
    }

    if (status == ST25R100_OK)
    {
        t->tags++;
        t->misses = 0;
        if (t->hits < UINT8_MAX)
        {
            t->hits++;
        }
        t->uid_len = tag->uid_len;
        memcpy((void *)t->uid, tag->uid, tag->uid_len);
        if (t->hits >= LED_TEST_PRESENT_READS)
        {
            t->present = true;
        }
    }
    else if (status == ST25R100_ERR_NO_RESPONSE)
    {
        t->hits = 0;
        if (t->misses < UINT8_MAX)
        {
            t->misses++;
        }
        if (t->misses >= LED_TEST_ABSENT_READS)
        {
            t->present = false;
        }
    }
    else
    {
        /* Collision, CRC, timeout, bus...: keep the LED as it is */
        t->errors++;
        t->hits = 0;
    }

    if (t->present)
    {
        led_test.present_mask |= (uint8_t)(1u << a);
    }
    else
    {
        led_test.present_mask &= (uint8_t)~(1u << a);
    }
    if (t->error)
    {
        led_test.error_mask |= (uint8_t)(1u << a);
    }
    else
    {
        led_test.error_mask &= (uint8_t)~(1u << a);
    }
}

static void lose_board(void)
{
    rfid_board_shutdown(&board);
    forget_tags();
    led_test.found = false;
    i2c_bus_free(&bus);
}

static void tags_mode(void)
{
    cy_rslt_t         rslt;
    nfc_a_tag_t       tag;
    st25r100_status_t status;
    TickType_t        next_init = 0;
    uint32_t          bus_sweeps = 0;
    uint32_t          fails = 0;
    uint8_t           a;
    bool              all_bus_errors;

    rslt = spi_bus_init(&spi, task_chain_spi_cfg(LED_TEST_CHAIN));
    if (rslt != CY_RSLT_SUCCESS)
    {
        led_test.last_err = rslt;
        vTaskSuspend(NULL);
    }

    for (;;)
    {
        /* Find the board's controller expander, on either orientation */
        if (!led_test.found)
        {
            led_test.found = find_bus(led_test.ctrl_addr);
            if (!led_test.found)
            {
                vTaskDelay(pdMS_TO_TICKS(LED_TEST_RETRY_MS));
                continue;
            }
            rfid_board_bind(&board, LED_TEST_CHAIN, LED_TEST_SLOT, &bus, &spi);
            next_init = xTaskGetTickCount();
        }

        /* Reader not running: init it, or show why not */
        if (board.state != RFIDB_STATE_READY)
        {
            if (board.state == RFIDB_STATE_FAULT)
            {
                /* Current limit: stay parked until power-cycled */
                blink_code(failure_code());
                continue;
            }
            if ((int32_t)(xTaskGetTickCount() - next_init) >= 0)
            {
                led_test.inits++;
                led_test.state = rfid_board_init(&board);
                led_test.ic_id = board.ic_id;
                led_test.last_status = board.last_status;
                next_init = xTaskGetTickCount() + pdMS_TO_TICKS(LED_TEST_INIT_RETRY_MS);
                forget_tags();
                bus_sweeps = 0;

                if (led_test.state == RFIDB_STATE_ABSENT)
                {
                    lose_board();
                    continue;
                }
            }
            if (board.state != RFIDB_STATE_READY)
            {
                blink_code(failure_code());
                continue;
            }
            (void)rfid_board_set_leds(&board, 0x00, true);
        }

        /* One sweep of the four antennas (each read is interlocked) */
        all_bus_errors = true;
        for (a = 0; (a < ANTENNAS_PER_BOARD) && (board.state == RFIDB_STATE_READY); a++)
        {
            if ((LED_TEST_ANTENNA_MASK & (1u << a)) == 0u)
            {
                continue;
            }
            status = rfid_board_read_antenna(&board, a, &tag);
            led_test.last_status = status;
            if (status != ST25R100_ERR_BUS)
            {
                all_bus_errors = false;
            }
            if (status == ST25R100_ERR_CURRENT_LIMIT)
            {
                break;      /* Driver parked the reader in FAULT */
            }
            track(a, status, &tag);
        }
        led_test.state = board.state;
        led_test.sweeps++;

        if (board.state != RFIDB_STATE_READY)
        {
            forget_tags();
            continue;
        }
        rfid_board_idle(&board);

        /* Board unplugged or bus dead: search again */
        bus_sweeps = all_bus_errors ? (bus_sweeps + 1u) : 0u;
        if (bus_sweeps >= LED_TEST_MAX_BUS_SWEEPS)
        {
            lose_board();
            continue;
        }

        count_write(rfid_board_set_leds(&board, square_mask(led_test.present_mask, led_test.error_mask), false), &fails);
        vTaskDelay(pdMS_TO_TICKS(SCAN_SWEEP_IDLE_MS));
    }
}

/******************************************************************************/
/* PINS mode                                                                  */
/******************************************************************************/
typedef struct
{
    cyhal_gpio_t pin;
    uint32_t     half_ms;       /* Half period */
} wiggle_pin_t;

static void pins_mode(void)
{
    const spi_bus_cfg_t *cfg = task_chain_spi_cfg(LED_TEST_CHAIN);
    const wiggle_pin_t   outs[] =
    {
        { cfg->sclk,  1u },     /* 500 Hz  */
        { cfg->mosi,  2u },     /* 250 Hz  */
        { cfg->cs[0], 4u },     /* 125 Hz  */
        { cfg->cs[1], 8u },     /* 62.5 Hz */
        { cfg->cs[2], 16u },    /* 31.3 Hz */
        { cfg->cs[3], 32u },    /* 15.6 Hz */
    };
    const uint32_t miso_half_ms = 64u;   /* 7.8 Hz, resistive */
    TickType_t     wake;
    uint32_t       ms = 0;
    size_t         i;
    cy_rslt_t      rslt;

    for (i = 0; i < (sizeof(outs) / sizeof(outs[0])); i++)
    {
        if (outs[i].pin != NC)
        {
            rslt = cyhal_gpio_init(outs[i].pin, CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, true);
            if (rslt != CY_RSLT_SUCCESS)
            {
                led_test.last_err = rslt;
            }
        }
    }
    /* Pull-up/pull-down drive: the written value picks the pull direction */
    rslt = cyhal_gpio_init(cfg->miso, CYHAL_GPIO_DIR_BIDIRECTIONAL, CYHAL_GPIO_DRIVE_PULLUPDOWN, true);
    if (rslt != CY_RSLT_SUCCESS)
    {
        led_test.last_err = rslt;
    }

    wake = xTaskGetTickCount();
    for (;;)
    {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1));
        ms++;
        for (i = 0; i < (sizeof(outs) / sizeof(outs[0])); i++)
        {
            if ((outs[i].pin != NC) && ((ms % outs[i].half_ms) == 0u))
            {
                cyhal_gpio_toggle(outs[i].pin);
            }
        }
        if ((ms % miso_half_ms) == 0u)
        {
            cyhal_gpio_toggle(cfg->miso);
        }
    }
}

/******************************************************************************/
/* Task                                                                       */
/******************************************************************************/
static void led_test_task(void *arg)
{
    (void)arg;
    led_test.mode = LED_TEST_MODE;
    led_test.ctrl_addr = RFID_CTRL_EXP_ADDR(LED_TEST_SLOT);
    led_test.led_addr = RFID_LED_EXP_ADDR(LED_TEST_SLOT);

    if (LED_TEST_MODE == LED_TEST_MODE_PINS)
    {
        pins_mode();
    }
    else if (LED_TEST_MODE == LED_TEST_MODE_TAGS)
    {
        tags_mode();
    }
    else
    {
        blink_mode();
    }
}

void task_led_test_start(void)
{
    (void)xTaskCreate(led_test_task, "LedTest", LED_TEST_STACK_WORDS, NULL, LED_TEST_PRIORITY, NULL);
}

/**
 * @file task_chain.c
 * @brief RFID chain scanner tasks.
 */
#include "task_chain.h"

#include <string.h>

#include "cyhal.h"
#include <FreeRTOS.h>
#include <event_groups.h>
#include <task.h>

#include "app_config.h"
#include "app_messages.h"
#include "board_map.h"
#include "board_pins.h"
#include "i2c_bus.h"
#include "leds.h"
#include "rfid_board.h"
#include "spi_bus.h"
#include "task_game.h"

/* Event group bits: chain c uses bits (c * CHAIN_EVT_STRIDE) .. +1 */
#define CHAIN_EVT_STRIDE        2u
#define CHAIN_EVT_ALL           (CHAIN_EVT_LEDS | CHAIN_EVT_REINIT)

/******************************************************************************/
/* Hardware description of the four chains                                    */
/******************************************************************************/
static const spi_bus_cfg_t chain_spi_cfg[NUM_CHAINS] =
{
    {
        .name = "A0", .backend = SPI_BUS_HAL,
        .mosi = CHAIN0_SPI_MOSI, .miso = CHAIN0_SPI_MISO, .sclk = CHAIN0_SPI_SCLK,
        .cs = {CHAIN0_SPI_CS0, CHAIN0_SPI_CS1, CHAIN0_SPI_CS2, CHAIN0_SPI_CS3}, .num_cs = 4,
        .freq_hz = RFID_SPI_FREQ_HZ, .mode = CYHAL_SPI_MODE_01_MSB, .irq_priority = RFID_SPI_IRQ_PRIORITY,
        .slow_edges = RFID_SPI_SLOW_EDGES, .drive_sel = RFID_SPI_DRIVE_SEL,
    },
    {
        .name = "A1", .backend = SPI_BUS_HAL,
        .mosi = CHAIN1_SPI_MOSI, .miso = CHAIN1_SPI_MISO, .sclk = CHAIN1_SPI_SCLK,
        .cs = {CHAIN1_SPI_CS0, CHAIN1_SPI_CS1, CHAIN1_SPI_CS2, CHAIN1_SPI_CS3}, .num_cs = 4,
        .freq_hz = RFID_SPI_FREQ_HZ, .mode = CYHAL_SPI_MODE_01_MSB, .irq_priority = RFID_SPI_IRQ_PRIORITY,
        .slow_edges = RFID_SPI_SLOW_EDGES, .drive_sel = RFID_SPI_DRIVE_SEL,
    },
    {
        .name = "A2", .backend = SPI_BUS_HAL,
        .mosi = CHAIN2_SPI_MOSI, .miso = CHAIN2_SPI_MISO, .sclk = CHAIN2_SPI_SCLK,
        .cs = {CHAIN2_SPI_CS0, CHAIN2_SPI_CS1, CHAIN2_SPI_CS2, CHAIN2_SPI_CS3}, .num_cs = 4,
        .freq_hz = RFID_SPI_FREQ_HZ, .mode = CYHAL_SPI_MODE_01_MSB, .irq_priority = RFID_SPI_IRQ_PRIORITY,
        .slow_edges = RFID_SPI_SLOW_EDGES, .drive_sel = RFID_SPI_DRIVE_SEL,
    },
    {
        .name = "A3", .backend = SPI_BUS_HAL,
        .mosi = CHAIN3_SPI_MOSI, .miso = CHAIN3_SPI_MISO, .sclk = CHAIN3_SPI_SCLK,
        .cs = {CHAIN3_SPI_CS0, CHAIN3_SPI_CS1, CHAIN3_SPI_CS2, CHAIN3_SPI_CS3}, .num_cs = 4,
        .freq_hz = RFID_SPI_FREQ_HZ, .mode = CYHAL_SPI_MODE_01_MSB, .irq_priority = RFID_SPI_IRQ_PRIORITY,
        .slow_edges = RFID_SPI_SLOW_EDGES, .drive_sel = RFID_SPI_DRIVE_SEL,
    },
};

#if RFID_I2C_SDA_SCL_SWAPPED
/* MCU "SCL" net reaches the RFID boards' SDA and vice versa: software I2C */
#define CHAIN_I2C(n, sda_pin, scl_pin) \
    { .name = n, .backend = I2C_BUS_BITBANG, .sda = (scl_pin), .scl = (sda_pin), \
      .freq_hz = RFID_I2C_FREQ_HZ, .internal_pullups = RFID_I2C_INTERNAL_PULLUPS }
#else
#define CHAIN_I2C(n, sda_pin, scl_pin) \
    { .name = n, .backend = I2C_BUS_HAL, .sda = (sda_pin), .scl = (scl_pin), \
      .freq_hz = RFID_I2C_FREQ_HZ, .internal_pullups = RFID_I2C_INTERNAL_PULLUPS }
#endif

static const i2c_bus_cfg_t chain_i2c_cfg[NUM_CHAINS] =
{
    CHAIN_I2C("A0", CHAIN0_I2C_SDA, CHAIN0_I2C_SCL),
    CHAIN_I2C("A1", CHAIN1_I2C_SDA, CHAIN1_I2C_SCL),
    CHAIN_I2C("A2", CHAIN2_I2C_SDA, CHAIN2_I2C_SCL),
    CHAIN_I2C("A3", CHAIN3_I2C_SDA, CHAIN3_I2C_SCL),
};

static const cyhal_gpio_t chain_irq_pin[NUM_CHAINS] =
{
    CHAIN0_IRQ, CHAIN1_IRQ, CHAIN2_IRQ, CHAIN3_IRQ,
};

/******************************************************************************/
/* State                                                                      */
/******************************************************************************/
typedef struct
{
    uint8_t                    index;
    spi_bus_t                  spi;
    i2c_bus_t                  i2c;
    bool                       buses_ok;
    rfid_board_t               boards[BOARDS_PER_CHAIN];
    TickType_t                 retry_at[BOARDS_PER_CHAIN];
    bool                       no_reader_posted[BOARDS_PER_CHAIN];
    TaskHandle_t               task;
    cyhal_gpio_callback_data_t irq_cb;
    uint32_t                   sweeps;
} chain_ctx_t;

static chain_ctx_t        chains[NUM_CHAINS];
static EventGroupHandle_t chain_events;
static StaticEventGroup_t chain_events_buf;

/******************************************************************************/
/* IRQ: the chain's shared line is the wired-OR of the expanders' /INT, which
 * follows the active board's ST25R100 IRQ. Wake the reader wait early.      */
/******************************************************************************/
#if CHAIN_IRQ_ENABLE
static void chain_irq_isr(void *arg, cyhal_gpio_event_t event)
{
    chain_ctx_t *ctx = (chain_ctx_t *)arg;
    BaseType_t   woken = pdFALSE;

    (void)event;
    if (ctx->task != NULL)
    {
        vTaskNotifyGiveFromISR(ctx->task, &woken);
    }
    portYIELD_FROM_ISR(woken);
}
#endif

/******************************************************************************/
/* Helpers                                                                    */
/******************************************************************************/
static void post_reading(uint8_t square, uint8_t status, uint8_t err, const nfc_a_tag_t *tag)
{
    game_msg_t msg;

    memset(&msg, 0, sizeof(msg));
    msg.kind = GAME_MSG_READING;
    msg.u.reading.square = square;
    msg.u.reading.status = status;
    msg.u.reading.err = err;
    if ((tag != NULL) && (status == PKT_SQ_TAG))
    {
        msg.u.reading.uid_len = tag->uid_len;
        memcpy(msg.u.reading.uid, tag->uid, tag->uid_len);
    }
    (void)task_game_post(&msg, pdMS_TO_TICKS(5));
}

static void post_board_unavailable(chain_ctx_t *ctx, uint8_t slot)
{
    if (ctx->no_reader_posted[slot])
    {
        return;
    }
    for (uint8_t a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        post_reading(board_map_square(ctx->index, slot, a), PKT_SQ_NO_READER, 0, NULL);
    }
    ctx->no_reader_posted[slot] = true;
}

static void apply_leds(chain_ctx_t *ctx, bool force)
{
    for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
    {
        rfid_board_t *b = &ctx->boards[s];

        if (b->state != RFIDB_STATE_ABSENT)
        {
            (void)rfid_board_set_leds(b, leds_board_mask(ctx->index, s), force);
        }
    }
}

static void init_board(chain_ctx_t *ctx, uint8_t slot)
{
    rfid_board_t *b = &ctx->boards[slot];
    rfidb_state_t st = rfid_board_init(b);

    if (st == RFIDB_STATE_READY)
    {
        ctx->no_reader_posted[slot] = false;
        rfid_board_idle(b);
    }
    else
    {
        post_board_unavailable(ctx, slot);
        ctx->retry_at[slot] = xTaskGetTickCount() +
            pdMS_TO_TICKS((st == RFIDB_STATE_FAULT) ? SCAN_FAULT_RETRY_MS : SCAN_ABSENT_RETRY_MS);
    }

    if (st != RFIDB_STATE_ABSENT)
    {
        (void)rfid_board_set_leds(b, leds_board_mask(ctx->index, slot), true);
    }
}

/* Non-blocking check for LED / re-init requests */
static void handle_events(chain_ctx_t *ctx)
{
    EventBits_t mine = (EventBits_t)(CHAIN_EVT_ALL << (ctx->index * CHAIN_EVT_STRIDE));
    EventBits_t bits = xEventGroupClearBits(chain_events, mine) & mine;

    bits >>= (ctx->index * CHAIN_EVT_STRIDE);

    if (bits & CHAIN_EVT_REINIT)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            init_board(ctx, s);
        }
    }
    if (bits & CHAIN_EVT_LEDS)
    {
        apply_leds(ctx, false);
    }
}

static void scan_board(chain_ctx_t *ctx, uint8_t slot)
{
    rfid_board_t *b = &ctx->boards[slot];
    nfc_a_tag_t   tag;

    for (uint8_t a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        st25r100_status_t st;
        uint8_t           sq = board_map_square(ctx->index, slot, a);

        handle_events(ctx);
        if (b->state != RFIDB_STATE_READY)
        {
            break;
        }

        st = rfid_board_read_antenna(b, a, &tag);
        switch (st)
        {
            case ST25R100_OK:
                post_reading(sq, PKT_SQ_TAG, (uint8_t)st, &tag);
                break;
            case ST25R100_ERR_NO_RESPONSE:
                post_reading(sq, PKT_SQ_EMPTY, (uint8_t)st, NULL);
                break;
            default:
                post_reading(sq, PKT_SQ_ERROR, (uint8_t)st, NULL);
                break;
        }

        if (b->state != RFIDB_STATE_READY)
        {
            /* Current limit (or bus failure) took the reader down mid-sweep */
            post_board_unavailable(ctx, slot);
            ctx->retry_at[slot] = xTaskGetTickCount() + pdMS_TO_TICKS(SCAN_FAULT_RETRY_MS);
            return;
        }
    }
    rfid_board_idle(b);
}

/******************************************************************************/
/* Task                                                                       */
/******************************************************************************/
static void task_chain(void *param)
{
    chain_ctx_t *ctx = (chain_ctx_t *)param;

    ctx->task = xTaskGetCurrentTaskHandle();

    if (!ctx->buses_ok)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            post_board_unavailable(ctx, s);
        }
        vTaskSuspend(NULL);
    }

    /* IRQ line: open-drain /INT from up to 4 expanders, no external pull-up */
    if (cyhal_gpio_init(chain_irq_pin[ctx->index], CYHAL_GPIO_DIR_INPUT, CYHAL_GPIO_DRIVE_PULLUP, 1)
        == CY_RSLT_SUCCESS)
    {
#if CHAIN_IRQ_ENABLE   /* see app_config.h: off by default (an interrupt storm starved the scheduler) */
        ctx->irq_cb.callback = chain_irq_isr;
        ctx->irq_cb.callback_arg = ctx;
        cyhal_gpio_register_callback(chain_irq_pin[ctx->index], &ctx->irq_cb);
        cyhal_gpio_enable_event(chain_irq_pin[ctx->index], CYHAL_GPIO_IRQ_FALL, CHAIN_IRQ_PRIORITY, true);
#endif
    }

    for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
    {
        init_board(ctx, s);
    }

    for (;;)
    {
        TickType_t now = xTaskGetTickCount();

        handle_events(ctx);

        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            rfid_board_t *b = &ctx->boards[s];

            if (b->state == RFIDB_STATE_READY)
            {
                scan_board(ctx, s);
            }
            else if ((int32_t)(now - ctx->retry_at[s]) >= 0)
            {
                init_board(ctx, s);
            }
        }

        ctx->sweeps++;
        vTaskDelay(pdMS_TO_TICKS(SCAN_SWEEP_IDLE_MS));
    }
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/
const spi_bus_cfg_t *task_chain_spi_cfg(uint8_t chain)
{
    return (chain < NUM_CHAINS) ? &chain_spi_cfg[chain] : NULL;
}

const i2c_bus_cfg_t *task_chain_i2c_cfg(uint8_t chain)
{
    return (chain < NUM_CHAINS) ? &chain_i2c_cfg[chain] : NULL;
}

void task_chain_start(void)
{
    chain_events = xEventGroupCreateStatic(&chain_events_buf);
    configASSERT(chain_events != NULL);

    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        chain_ctx_t *ctx = &chains[c];
        static const char *names[NUM_CHAINS] = {"Chain_A0", "Chain_A1", "Chain_A2", "Chain_A3"};
        BaseType_t ok;

        memset(ctx, 0, sizeof(*ctx));
        ctx->index = c;
        ctx->buses_ok = (spi_bus_init(&ctx->spi, &chain_spi_cfg[c]) == CY_RSLT_SUCCESS) &&
                        (i2c_bus_init(&ctx->i2c, &chain_i2c_cfg[c]) == CY_RSLT_SUCCESS);

        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            rfid_board_bind(&ctx->boards[s], c, s, &ctx->i2c, &ctx->spi);
        }

        ok = xTaskCreate(task_chain, names[c], TASK_CHAIN_STACK, ctx, TASK_CHAIN_PRIORITY, NULL);
        configASSERT(ok == pdPASS);
        (void)ok;
    }
}

void task_chain_signal(uint8_t chain_mask, uint32_t evt)
{
    EventBits_t bits = 0;

    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        if (chain_mask & (1u << c))
        {
            bits |= (EventBits_t)((evt & CHAIN_EVT_ALL) << (c * CHAIN_EVT_STRIDE));
        }
    }
    if (bits != 0)
    {
        (void)xEventGroupSetBits(chain_events, bits);
    }
}

uint16_t task_chain_boards_present(void)
{
    uint16_t mask = 0;

    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            if (chains[c].boards[s].state != RFIDB_STATE_ABSENT)
            {
                mask |= (uint16_t)(1u << (c * BOARDS_PER_CHAIN + s));
            }
        }
    }
    return mask;
}

uint16_t task_chain_readers_ok(void)
{
    uint16_t mask = 0;

    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            if (chains[c].boards[s].state == RFIDB_STATE_READY)
            {
                mask |= (uint16_t)(1u << (c * BOARDS_PER_CHAIN + s));
            }
        }
    }
    return mask;
}

bool task_chain_any_fault(void)
{
    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            rfidb_state_t st = chains[c].boards[s].state;
            if ((st == RFIDB_STATE_FAULT) || (st == RFIDB_STATE_READER_FAIL))
            {
                return true;
            }
        }
    }
    return false;
}

void task_chain_board_diag(uint8_t board_index, pkt_diag_board_t *out)
{
    const rfid_board_t *b = &chains[board_index / BOARDS_PER_CHAIN].boards[board_index % BOARDS_PER_CHAIN];

    out->flags = 0;
    if (b->state != RFIDB_STATE_ABSENT) out->flags |= PKT_DIAG_PRESENT;
    if (b->state == RFIDB_STATE_READY)  out->flags |= PKT_DIAG_READER_OK;
    if (b->state == RFIDB_STATE_FAULT)  out->flags |= PKT_DIAG_FAULT;
    if (b->leds_present)                out->flags |= PKT_DIAG_LEDS_OK;
    out->ic_id = b->ic_id;
    out->errors = b->errors;
}

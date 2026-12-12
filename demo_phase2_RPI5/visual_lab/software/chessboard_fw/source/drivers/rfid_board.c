/**
 * @file rfid_board.c
 * @brief RFID square board driver (expanders + ST25R100 + antenna demux + LEDs)
 *        with the antenna switching interlock described in rfid_board.h.
 */
#include "rfid_board.h"

#include <string.h>

#include <task.h>

#include "app_config.h"

#if RFID_RESET_ACTIVE_HIGH
#define RFIDB_RESET_ASSERT      RFIDB_CTRL_RESET
#define RFIDB_RESET_RELEASE     0u
#else
#define RFIDB_RESET_ASSERT      0u
#define RFIDB_RESET_RELEASE     RFIDB_CTRL_RESET
#endif

/* An event stamped at tick T happened somewhere in [T, T+1), so waiting until
 * T + ticks + 1 guarantees at least 'ms' of real time. */
#define INTERLOCK_TICKS(ms)     (pdMS_TO_TICKS(ms) + 1u)

static void board_error(rfid_board_t *b)
{
    if (b->errors < UINT16_MAX)
    {
        b->errors++;
    }
}

/* Block until at least 'ms' have passed since 'since' */
static void wait_since(TickType_t since, uint32_t ms)
{
    TickType_t need = INTERLOCK_TICKS(ms);
    TickType_t elapsed = xTaskGetTickCount() - since;

    if (elapsed < need)
    {
        vTaskDelay(need - elapsed);
    }
}

/******************************************************************************/
/* Interlocked primitives -- the only code that touches tx_en or S0/S1        */
/******************************************************************************/

/* Field off. The timestamp only moves when the field was (or may have been)
 * on, so repeated calls do not extend the wait. */
static void board_field_off(rfid_board_t *b)
{
    st25r100_field_off(&b->reader);
    if (b->field_on)
    {
        b->field_on = false;
        b->field_off_at = xTaskGetTickCount();
    }
}

/* The reader went to power-down/reset (fault, shutdown, current limit) */
static void board_field_dead(rfid_board_t *b)
{
    b->field_on = false;
    b->field_off_at = xTaskGetTickCount();
}

/*
 * Field off -> wait ANT_SWITCH_FIELD_OFF_MS -> write S0/S1 -> wait
 * ANT_SWITCH_SETTLE_MS. Refuses to touch S0/S1 unless the Operation register
 * confirms the transmitter is off.
 */
static st25r100_status_t board_switch_antenna(rfid_board_t *b, uint8_t antenna)
{
    uint8_t sel = (uint8_t)(((antenna & 1u) ? RFIDB_CTRL_S0 : 0u) |
                            ((antenna & 2u) ? RFIDB_CTRL_S1 : 0u));

    board_field_off(b);
    if (st25r100_tx_enabled(&b->reader))
    {
        /* Could not confirm the field is off (bus fault?): never switch */
        b->interlock_aborts++;
        board_error(b);
        return ST25R100_ERR_BUS;
    }

    wait_since(b->field_off_at, b->field_off_ms);

    if (tca9534_modify_outputs(&b->ctrl, RFIDB_CTRL_S0 | RFIDB_CTRL_S1, sel) != CY_RSLT_SUCCESS)
    {
        /* The write may or may not have landed: assume the lines moved */
        b->antenna = RFIDB_ANTENNA_UNKNOWN;
        b->antenna_set_at = xTaskGetTickCount();
        board_error(b);
        return ST25R100_ERR_BUS;
    }
    b->antenna = antenna;
    b->antenna_set_at = xTaskGetTickCount();

    wait_since(b->antenna_set_at, b->settle_ms);
    return ST25R100_OK;
}

/* Field on, only once the select lines have been stable for the settle time */
static st25r100_status_t board_field_on(rfid_board_t *b)
{
    if (b->antenna == RFIDB_ANTENNA_UNKNOWN)
    {
        b->interlock_aborts++;
        return ST25R100_ERR_BUS;
    }
    wait_since(b->antenna_set_at, b->settle_ms);

    b->field_on = true;
    st25r100_field_on(&b->reader);
    return ST25R100_OK;
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/

void rfid_board_bind(rfid_board_t *b, uint8_t chain, uint8_t slot, i2c_bus_t *i2c, spi_bus_t *spi)
{
    memset(b, 0, sizeof(*b));
    b->chain = chain;
    b->slot = slot;
    b->i2c = i2c;
    b->state = RFIDB_STATE_ABSENT;
    b->antenna = RFIDB_ANTENNA_UNKNOWN;
    b->field_off_ms = ANT_SWITCH_FIELD_OFF_MS;
    b->settle_ms = ANT_SWITCH_SETTLE_MS;
    b->guard_ms = SCAN_GUARD_TIME_MS;
    st25r100_bind(&b->reader, spi, slot);
}

/* One of the board's expanders, at offset (0..7 from A2..A0): a TCA9534A at
 * 0x38 + offset, or else a TCA9534 at 0x20 + offset (see app_config.h). */
static cy_rslt_t expander_init(tca9534_t *dev, i2c_bus_t *bus, uint8_t offset,
                               uint8_t inputs_mask, uint8_t out_init)
{
    cy_rslt_t rslt = tca9534_init(dev, bus, (uint8_t)(TCA9534A_BASE_ADDR + offset), inputs_mask, out_init);

    if (rslt != CY_RSLT_SUCCESS)
    {
        rslt = tca9534_init(dev, bus, (uint8_t)(TCA9534_BASE_ADDR + offset), inputs_mask, out_init);
    }
    return rslt;
}

rfidb_state_t rfid_board_init(rfid_board_t *b)
{
    cy_rslt_t rslt;
    uint8_t   inputs;

    /* Re-init of a running board: the field may be on, so take it down and
     * respect the field-off time before the expander rewrites S0/S1 */
    if (b->state == RFIDB_STATE_READY)
    {
        board_field_off(b);
        wait_since(b->field_off_at, b->field_off_ms);
    }

    /* Antenna 0 selected, reader held in reset, unused pins low. The reader
     * cannot transmit while in reset, so this select change is safe; it still
     * starts the settle timer that gates the first field-on. */
    rslt = expander_init(&b->ctrl, b->i2c, (uint8_t)(2u * b->slot),
                         RFIDB_CTRL_INPUTS, RFIDB_RESET_ASSERT);
    board_field_dead(b);
    b->antenna = (rslt == CY_RSLT_SUCCESS) ? 0u : RFIDB_ANTENNA_UNKNOWN;
    b->antenna_set_at = xTaskGetTickCount();
    if (rslt != CY_RSLT_SUCCESS)
    {
        b->state = RFIDB_STATE_ABSENT;
        return b->state;
    }

    /* LEDs are optional for scanning; remember whether they answered */
    b->leds_present = (expander_init(&b->leds, b->i2c, (uint8_t)(2u * b->slot + 1u), 0x00, 0x00)
                       == CY_RSLT_SUCCESS);
    b->led_mask = 0;
    if (!b->leds_present)
    {
        board_error(b);
    }

    vTaskDelay(pdMS_TO_TICKS(RFID_RESET_PULSE_MS) + 1);
    rslt = tca9534_modify_outputs(&b->ctrl, RFIDB_CTRL_RESET, RFIDB_RESET_RELEASE);
    vTaskDelay(pdMS_TO_TICKS(RFID_BOOT_MS) + 1);
    if (rslt != CY_RSLT_SUCCESS)
    {
        board_error(b);
        b->state = RFIDB_STATE_ABSENT;
        return b->state;
    }

    /* st25r100_init() turns the field on internally (regulator calibration
     * under load), so the select lines must have settled first */
    wait_since(b->antenna_set_at, b->settle_ms);
    b->field_on = true;     /* Conservative: init may leave it on if it fails midway */
    b->last_status = st25r100_init(&b->reader, &b->ic_id);

    if (b->last_status == ST25R100_ERR_CURRENT_LIMIT)
    {
        b->state = RFIDB_STATE_FAULT;
        rfid_board_shutdown(b);
        return b->state;
    }
    if (b->last_status != ST25R100_OK)
    {
        board_error(b);
        b->state = RFIDB_STATE_READER_FAIL;
        rfid_board_shutdown(b);   /* Hold a misbehaving reader in reset */
        return b->state;
    }
    board_field_off(b);         /* init ends with the field off; record it */

    /* Latch the expander input baseline so /INT only fires on new reader IRQs */
    st25r100_clear_irqs(&b->reader);
    (void)tca9534_read_inputs(&b->ctrl, &inputs);

    b->state = RFIDB_STATE_READY;
    return b->state;
}

st25r100_status_t rfid_board_read_antenna(rfid_board_t *b, uint8_t antenna, nfc_a_tag_t *tag)
{
    st25r100_status_t status;

    memset(tag, 0, sizeof(*tag));
    if (b->state != RFIDB_STATE_READY)
    {
        return ST25R100_ERR_BUS;
    }

    /* Interlocked: field off -> wait -> switch -> wait. Also gives tags on
     * the new antenna a full reset (field off >= both periods). */
    status = board_switch_antenna(b, antenna);
    if (status != ST25R100_OK)
    {
        return status;
    }

    status = board_field_on(b);
    if (status != ST25R100_OK)
    {
        return status;
    }
    vTaskDelay(pdMS_TO_TICKS(b->guard_ms) + 1);

    status = nfc_a_activate(&b->reader, tag);
    b->last_status = status;

    if (status == ST25R100_ERR_CURRENT_LIMIT)
    {
        /* Driver already powered the chip down */
        b->state = RFIDB_STATE_FAULT;
        rfid_board_shutdown(b);
        return status;
    }

    /* Field off as soon as the read is done: starts the next switch's
     * field-off timer early and saves power */
    board_field_off(b);

    if ((status != ST25R100_OK) && (status != ST25R100_ERR_NO_RESPONSE))
    {
        board_error(b);
    }
    return status;
}

st25r100_status_t rfid_board_probe_field(rfid_board_t *b, uint8_t antenna, uint32_t hold_ms,
                                         uint8_t *display1)
{
    st25r100_status_t status;
    TickType_t        start;
    TickType_t        hold;

    *display1 = 0;
    if ((b->state != RFIDB_STATE_READY) || (antenna >= ANTENNAS_PER_BOARD))
    {
        return ST25R100_ERR_BUS;
    }

    status = board_switch_antenna(b, antenna);
    if (status != ST25R100_OK)
    {
        return status;
    }
    status = board_field_on(b);
    if (status != ST25R100_OK)
    {
        return status;
    }

    if (hold_ms < b->guard_ms)
    {
        hold_ms = b->guard_ms;
    }
    if (hold_ms > RFIDB_FIELD_HOLD_MAX_MS)
    {
        hold_ms = RFIDB_FIELD_HOLD_MAX_MS;
    }
    hold = pdMS_TO_TICKS(hold_ms) + 1;
    start = xTaskGetTickCount();
    do
    {
        TickType_t left = hold - (xTaskGetTickCount() - start);

        vTaskDelay((left > pdMS_TO_TICKS(10)) ? pdMS_TO_TICKS(10) : ((left > 0u) ? left : 1u));
        *display1 = st25r100_read_display1(&b->reader);
    } while (((*display1 & ST25R100_DISPLAY1_I_LIM) == 0u) && !b->reader.bus_error &&
             ((xTaskGetTickCount() - start) < hold));
    board_field_off(b);

    if ((*display1 & ST25R100_DISPLAY1_I_LIM) != 0u)
    {
        b->last_status = ST25R100_ERR_CURRENT_LIMIT;
        b->state = RFIDB_STATE_FAULT;
        rfid_board_shutdown(b);
        return ST25R100_ERR_CURRENT_LIMIT;
    }
    return b->reader.bus_error ? ST25R100_ERR_BUS : ST25R100_OK;
}

void rfid_board_idle(rfid_board_t *b)
{
    uint8_t inputs;

    if (b->state != RFIDB_STATE_READY)
    {
        return;
    }
    board_field_off(b);
    st25r100_clear_irqs(&b->reader);
    if (tca9534_read_inputs(&b->ctrl, &inputs) != CY_RSLT_SUCCESS)
    {
        board_error(b);
    }
}

cy_rslt_t rfid_board_set_leds(rfid_board_t *b, uint8_t mask, bool force)
{
    cy_rslt_t rslt;

    if (!b->leds_present)
    {
        return CYHAL_I2C_RSLT_ERR_BAD_ARGUMENT;
    }
    if (!force && (mask == b->led_mask))
    {
        return CY_RSLT_SUCCESS;
    }
    rslt = tca9534_write_outputs(&b->leds, mask);
    if (rslt == CY_RSLT_SUCCESS)
    {
        b->led_mask = mask;
    }
    else
    {
        board_error(b);
    }
    return rslt;
}

void rfid_board_shutdown(rfid_board_t *b)
{
    st25r100_power_down(&b->reader);
    board_field_dead(b);
    /* RESET only; S0/S1 keep their value (modify, not write) */
    (void)tca9534_modify_outputs(&b->ctrl, RFIDB_CTRL_RESET, RFIDB_RESET_ASSERT);
}

void rfid_board_set_timing(rfid_board_t *b, uint32_t field_off_ms, uint32_t settle_ms, uint32_t guard_ms)
{
    b->field_off_ms = (field_off_ms > ANT_SWITCH_MAX_MS) ? ANT_SWITCH_MAX_MS : field_off_ms;
    b->settle_ms = (settle_ms > ANT_SWITCH_MAX_MS) ? ANT_SWITCH_MAX_MS : settle_ms;
    b->guard_ms = (guard_ms > ANT_SWITCH_MAX_MS) ? ANT_SWITCH_MAX_MS : guard_ms;
}

const char *rfid_board_state_str(rfidb_state_t state)
{
    switch (state)
    {
        case RFIDB_STATE_ABSENT:      return "absent (controller expander not answering)";
        case RFIDB_STATE_READER_FAIL: return "reader init failed";
        case RFIDB_STATE_FAULT:       return "FAULT (current limit)";
        case RFIDB_STATE_READY:       return "ready";
        default:                      return "?";
    }
}

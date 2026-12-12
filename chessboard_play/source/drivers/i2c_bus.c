/**
 * @file i2c_bus.c
 * @brief I2C master bus (HAL SCB or bit-banged GPIO backend).
 */
#include "i2c_bus.h"

#include <string.h>

#include "cy_pdl.h"

#define I2C_BUS_TIMEOUT_MS      10u
#define I2C_BB_STRETCH_US       1000u   /* Max clock stretch tolerated */

#define I2C_BB_ERR_NACK         CY_RSLT_CREATE(CY_RSLT_TYPE_ERROR, CY_RSLT_MODULE_ABSTRACTION_HAL, 0x7F1u)
#define I2C_BB_ERR_STUCK        CY_RSLT_CREATE(CY_RSLT_TYPE_ERROR, CY_RSLT_MODULE_ABSTRACTION_HAL, 0x7F2u)

/******************************************************************************/
/* Bit-bang backend. Pins use CY_GPIO_DM_PULLUP when internal pull-ups are
 * requested (write 1 = resistive high, 0 = strong low), otherwise
 * CY_GPIO_DM_OD_DRIVESLOW (write 1 = released).                               */
/******************************************************************************/
static inline void bb_set(cyhal_gpio_t pin, uint32_t v)
{
    Cy_GPIO_Write(CYHAL_GET_PORTADDR(pin), CYHAL_GET_PIN(pin), v);
}

static inline uint32_t bb_get(cyhal_gpio_t pin)
{
    return Cy_GPIO_Read(CYHAL_GET_PORTADDR(pin), CYHAL_GET_PIN(pin));
}

static inline void bb_delay(const i2c_bus_t *bus)
{
    Cy_SysLib_DelayUs((uint16_t)bus->bb_half_us);
}

/* Release SCL and wait for it to go high (handles clock stretching) */
static bool bb_scl_high(const i2c_bus_t *bus)
{
    uint32_t waited = 0;

    bb_set(bus->cfg->scl, 1);
    while (!bb_get(bus->cfg->scl))
    {
        if (waited++ >= I2C_BB_STRETCH_US)
        {
            return false;
        }
        Cy_SysLib_DelayUs(1);
    }
    return true;
}

static bool bb_start(const i2c_bus_t *bus)
{
    bb_set(bus->cfg->sda, 1);
    if (!bb_scl_high(bus)) return false;
    bb_delay(bus);
    if (!bb_get(bus->cfg->sda)) return false;   /* Bus held low by a device */
    bb_set(bus->cfg->sda, 0);
    bb_delay(bus);
    bb_set(bus->cfg->scl, 0);
    bb_delay(bus);
    return true;
}

static bool bb_restart(const i2c_bus_t *bus)
{
    bb_set(bus->cfg->sda, 1);
    bb_delay(bus);
    return bb_start(bus);
}

static void bb_stop(const i2c_bus_t *bus)
{
    bb_set(bus->cfg->sda, 0);
    bb_delay(bus);
    (void)bb_scl_high(bus);
    bb_delay(bus);
    bb_set(bus->cfg->sda, 1);
    bb_delay(bus);
}

/* Returns true if the device ACKed */
static bool bb_write_byte(const i2c_bus_t *bus, uint8_t byte, bool *stuck)
{
    bool ack;

    for (int i = 7; i >= 0; i--)
    {
        bb_set(bus->cfg->sda, (byte >> i) & 1u);
        bb_delay(bus);
        if (!bb_scl_high(bus)) { *stuck = true; return false; }
        bb_delay(bus);
        bb_set(bus->cfg->scl, 0);
    }

    bb_set(bus->cfg->sda, 1);       /* Release for ACK */
    bb_delay(bus);
    if (!bb_scl_high(bus)) { *stuck = true; return false; }
    ack = (bb_get(bus->cfg->sda) == 0);
    bb_delay(bus);
    bb_set(bus->cfg->scl, 0);
    return ack;
}

static uint8_t bb_read_byte(const i2c_bus_t *bus, bool ack, bool *stuck)
{
    uint8_t byte = 0;

    bb_set(bus->cfg->sda, 1);
    for (int i = 7; i >= 0; i--)
    {
        bb_delay(bus);
        if (!bb_scl_high(bus)) { *stuck = true; return 0; }
        byte |= (uint8_t)(bb_get(bus->cfg->sda) << i);
        bb_delay(bus);
        bb_set(bus->cfg->scl, 0);
    }

    bb_set(bus->cfg->sda, ack ? 0u : 1u);
    bb_delay(bus);
    if (!bb_scl_high(bus)) { *stuck = true; return byte; }
    bb_delay(bus);
    bb_set(bus->cfg->scl, 0);
    bb_set(bus->cfg->sda, 1);
    return byte;
}

static cy_rslt_t bb_reg_write(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    bool stuck = false;
    bool ok = bb_start(bus);

    ok = ok && bb_write_byte(bus, (uint8_t)(addr7 << 1), &stuck);
    ok = ok && bb_write_byte(bus, reg, &stuck);
    for (uint16_t i = 0; ok && (i < len); i++)
    {
        ok = bb_write_byte(bus, data[i], &stuck);
    }
    bb_stop(bus);
    return ok ? CY_RSLT_SUCCESS : (stuck ? I2C_BB_ERR_STUCK : I2C_BB_ERR_NACK);
}

static cy_rslt_t bb_reg_read(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len)
{
    bool stuck = false;
    bool ok = bb_start(bus);

    ok = ok && bb_write_byte(bus, (uint8_t)(addr7 << 1), &stuck);
    ok = ok && bb_write_byte(bus, reg, &stuck);
    ok = ok && bb_restart(bus);
    ok = ok && bb_write_byte(bus, (uint8_t)((addr7 << 1) | 1u), &stuck);
    for (uint16_t i = 0; ok && (i < len); i++)
    {
        data[i] = bb_read_byte(bus, i + 1u < len, &stuck);
        ok = !stuck;
    }
    bb_stop(bus);
    return ok ? CY_RSLT_SUCCESS : (stuck ? I2C_BB_ERR_STUCK : I2C_BB_ERR_NACK);
}

static cy_rslt_t bb_init(i2c_bus_t *bus)
{
    const i2c_bus_cfg_t *cfg = bus->cfg;
    cyhal_gpio_drive_mode_t dm = cfg->internal_pullups ? CYHAL_GPIO_DRIVE_PULLUP
                                                       : CYHAL_GPIO_DRIVE_OPENDRAINDRIVESLOW;
    cy_rslt_t rslt;
    uint32_t  half = 500000u / cfg->freq_hz;

    bus->bb_half_us = (half > 2u) ? (half - 1u) : 1u;   /* ~1 us of code per half bit */

    rslt = cyhal_gpio_init(cfg->sda, CYHAL_GPIO_DIR_BIDIRECTIONAL, dm, 1);
    if (rslt != CY_RSLT_SUCCESS) return rslt;
    rslt = cyhal_gpio_init(cfg->scl, CYHAL_GPIO_DIR_BIDIRECTIONAL, dm, 1);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    /* Bus recovery: clock out any transaction a device was stuck in */
    for (int i = 0; i < 9; i++)
    {
        bb_set(cfg->scl, 0);
        bb_delay(bus);
        (void)bb_scl_high(bus);
        bb_delay(bus);
    }
    bb_stop(bus);
    return CY_RSLT_SUCCESS;
}

/******************************************************************************/
/* HAL backend                                                                */
/******************************************************************************/
static void hal_pin_pullup(cyhal_gpio_t pin)
{
    /* Resistive pull-up, strong pull-down: open-drain with an internal pull-up */
    Cy_GPIO_SetDrivemode(CYHAL_GET_PORTADDR(pin), CYHAL_GET_PIN(pin), CY_GPIO_DM_PULLUP);
}

static cy_rslt_t hal_init(i2c_bus_t *bus)
{
    const i2c_bus_cfg_t *cfg = bus->cfg;
    const cyhal_i2c_cfg_t hal_cfg =
    {
        .is_slave        = false,
        .address         = 0,
        .frequencyhal_hz = cfg->freq_hz,
    };
    cy_rslt_t rslt;

    rslt = cyhal_i2c_init(&bus->hal, cfg->sda, cfg->scl, NULL);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    rslt = cyhal_i2c_configure(&bus->hal, &hal_cfg);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    if (cfg->internal_pullups)
    {
        hal_pin_pullup(cfg->sda);
        hal_pin_pullup(cfg->scl);
    }
    return CY_RSLT_SUCCESS;
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/
cy_rslt_t i2c_bus_init(i2c_bus_t *bus, const i2c_bus_cfg_t *cfg)
{
    cy_rslt_t rslt;

    memset(bus, 0, sizeof(*bus));
    bus->cfg = cfg;

    bus->lock = xSemaphoreCreateMutexStatic(&bus->lock_buf);
    configASSERT(bus->lock != NULL);

    rslt = (cfg->backend == I2C_BUS_BITBANG) ? bb_init(bus) : hal_init(bus);
    bus->ready = (rslt == CY_RSLT_SUCCESS);
    return rslt;
}

void i2c_bus_free(i2c_bus_t *bus)
{
    if (bus->cfg == NULL)
    {
        return;
    }
    if (bus->cfg->backend == I2C_BUS_BITBANG)
    {
        cyhal_gpio_free(bus->cfg->sda);
        cyhal_gpio_free(bus->cfg->scl);
    }
    else if (bus->ready)
    {
        cyhal_i2c_free(&bus->hal);
    }
    if (bus->lock != NULL)
    {
        vSemaphoreDelete(bus->lock);
    }
    memset(bus, 0, sizeof(*bus));
}

cy_rslt_t i2c_bus_reg_write(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len)
{
    cy_rslt_t rslt;

    if (!bus->ready) return CYHAL_I2C_RSLT_ERR_BAD_ARGUMENT;

    (void)xSemaphoreTake(bus->lock, portMAX_DELAY);
    rslt = (bus->cfg->backend == I2C_BUS_BITBANG)
         ? bb_reg_write(bus, addr7, reg, data, len)
         : cyhal_i2c_master_mem_write(&bus->hal, addr7, reg, 1, data, len, I2C_BUS_TIMEOUT_MS);
    if (rslt != CY_RSLT_SUCCESS) bus->errors++;
    (void)xSemaphoreGive(bus->lock);
    return rslt;
}

cy_rslt_t i2c_bus_reg_read(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len)
{
    cy_rslt_t rslt;

    if (!bus->ready) return CYHAL_I2C_RSLT_ERR_BAD_ARGUMENT;

    (void)xSemaphoreTake(bus->lock, portMAX_DELAY);
    rslt = (bus->cfg->backend == I2C_BUS_BITBANG)
         ? bb_reg_read(bus, addr7, reg, data, len)
         : cyhal_i2c_master_mem_read(&bus->hal, addr7, reg, 1, data, len, I2C_BUS_TIMEOUT_MS);
    if (rslt != CY_RSLT_SUCCESS) bus->errors++;
    (void)xSemaphoreGive(bus->lock);
    return rslt;
}

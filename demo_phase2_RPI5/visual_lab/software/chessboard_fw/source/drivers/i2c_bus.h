/**
 * @file i2c_bus.h
 * @brief
 * I2C master bus with an RTOS mutex and register-style helpers.
 *
 * Two backends behind one API:
 *   I2C_BUS_HAL      - an SCB through cyhal_i2c_master_mem_write/read()
 *   I2C_BUS_BITBANG  - software I2C on any two GPIOs. Used when SDA/SCL are
 *                      swapped between this board's breakout connectors and
 *                      the RFID boards (see RFID_I2C_SDA_SCL_SWAPPED), since an
 *                      SCB cannot exchange its SDA and SCL pins.
 */
#ifndef I2C_BUS_H
#define I2C_BUS_H

#include <stdbool.h>
#include <stdint.h>

#include "cyhal.h"
#include <FreeRTOS.h>
#include <semphr.h>

typedef enum
{
    I2C_BUS_HAL = 0,
    I2C_BUS_BITBANG,
} i2c_bus_backend_t;

typedef struct
{
    const char       *name;
    i2c_bus_backend_t backend;
    cyhal_gpio_t      sda;              /* MCU pin that reaches the devices' SDA */
    cyhal_gpio_t      scl;              /* MCU pin that reaches the devices' SCL */
    uint32_t          freq_hz;
    bool              internal_pullups; /* Use the MCU's resistive pull-ups on SDA/SCL */
} i2c_bus_cfg_t;

typedef struct
{
    const i2c_bus_cfg_t *cfg;
    cyhal_i2c_t          hal;
    SemaphoreHandle_t    lock;
    StaticSemaphore_t    lock_buf;
    uint32_t             bb_half_us;
    uint32_t             errors;
    bool                 ready;
} i2c_bus_t;

cy_rslt_t i2c_bus_init(i2c_bus_t *bus, const i2c_bus_cfg_t *cfg);

/* Release the pins / SCB so the bus can be re-initialised (e.g. on other pins). */
void i2c_bus_free(i2c_bus_t *bus);

/* 8-bit register address write/read */
cy_rslt_t i2c_bus_reg_write(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, const uint8_t *data, uint16_t len);
cy_rslt_t i2c_bus_reg_read(i2c_bus_t *bus, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len);

#endif /* I2C_BUS_H */

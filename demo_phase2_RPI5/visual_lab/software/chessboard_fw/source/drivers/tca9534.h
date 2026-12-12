/**
 * @file tca9534.h
 * @brief
 * TI TCA9534/TCA9534A 8-bit I2C I/O expander.
 *
 * Registers: 0 input, 1 output, 2 polarity inversion, 3 configuration
 * (bit = 1 -> input). /INT is open-drain and asserts while any input differs
 * from its value at the last read of the input register.
 */
#ifndef TCA9534_H
#define TCA9534_H

#include <stdbool.h>
#include <stdint.h>

#include "i2c_bus.h"

#define TCA9534_REG_INPUT       0x00u
#define TCA9534_REG_OUTPUT      0x01u
#define TCA9534_REG_POLARITY    0x02u
#define TCA9534_REG_CONFIG      0x03u

typedef struct
{
    i2c_bus_t *bus;
    uint8_t    addr;
    uint8_t    out_shadow;
    uint8_t    cfg_shadow;
    bool       present;
} tca9534_t;

/*
 * Set the output latch to out_init first, then the direction register, so
 * pins switching to outputs never glitch. inputs_mask: bit = 1 -> input.
 */
cy_rslt_t tca9534_init(tca9534_t *dev, i2c_bus_t *bus, uint8_t addr, uint8_t inputs_mask, uint8_t out_init);
cy_rslt_t tca9534_write_outputs(tca9534_t *dev, uint8_t value);
cy_rslt_t tca9534_modify_outputs(tca9534_t *dev, uint8_t mask, uint8_t value);
cy_rslt_t tca9534_read_inputs(tca9534_t *dev, uint8_t *value);

#endif /* TCA9534_H */

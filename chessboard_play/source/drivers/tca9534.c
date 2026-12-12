/**
 * @file tca9534.c
 * @brief TCA9534(A) I/O expander driver.
 */
#include "tca9534.h"

cy_rslt_t tca9534_init(tca9534_t *dev, i2c_bus_t *bus, uint8_t addr, uint8_t inputs_mask, uint8_t out_init)
{
    cy_rslt_t rslt;
    uint8_t   polarity = 0x00;

    dev->bus = bus;
    dev->addr = addr;
    dev->present = false;

    rslt = i2c_bus_reg_write(bus, addr, TCA9534_REG_OUTPUT, &out_init, 1);
    if (rslt != CY_RSLT_SUCCESS) return rslt;
    dev->out_shadow = out_init;

    rslt = i2c_bus_reg_write(bus, addr, TCA9534_REG_POLARITY, &polarity, 1);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    rslt = i2c_bus_reg_write(bus, addr, TCA9534_REG_CONFIG, &inputs_mask, 1);
    if (rslt != CY_RSLT_SUCCESS) return rslt;
    dev->cfg_shadow = inputs_mask;

    dev->present = true;
    return CY_RSLT_SUCCESS;
}

cy_rslt_t tca9534_write_outputs(tca9534_t *dev, uint8_t value)
{
    cy_rslt_t rslt = i2c_bus_reg_write(dev->bus, dev->addr, TCA9534_REG_OUTPUT, &value, 1);

    if (rslt == CY_RSLT_SUCCESS)
    {
        dev->out_shadow = value;
    }
    return rslt;
}

cy_rslt_t tca9534_modify_outputs(tca9534_t *dev, uint8_t mask, uint8_t value)
{
    return tca9534_write_outputs(dev, (uint8_t)((dev->out_shadow & ~mask) | (value & mask)));
}

cy_rslt_t tca9534_read_inputs(tca9534_t *dev, uint8_t *value)
{
    return i2c_bus_reg_read(dev->bus, dev->addr, TCA9534_REG_INPUT, value, 1);
}

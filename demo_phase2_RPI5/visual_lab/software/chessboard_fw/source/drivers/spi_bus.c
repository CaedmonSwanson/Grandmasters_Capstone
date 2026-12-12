/**
 * @file spi_bus.c
 * @brief Shared SPI master bus (HAL SCB or bit-banged GPIO backend).
 */
#include "spi_bus.h"

#include <string.h>

#include "cy_pdl.h"
#include <task.h>

#define SPI_BUS_CHUNK           64u     /* Scratch size for NULL tx/rx buffers */
#define SPI_BUS_BB_OVERHEAD     12u     /* Approx. CPU cycles per half-bit spent in code */

/******************************************************************************/
/* Bit-bang backend                                                           */
/******************************************************************************/

static inline void bb_write(cyhal_gpio_t pin, uint32_t value)
{
    Cy_GPIO_Write(CYHAL_GET_PORTADDR(pin), CYHAL_GET_PIN(pin), value);
}

static inline uint32_t bb_read(cyhal_gpio_t pin)
{
    return Cy_GPIO_Read(CYHAL_GET_PORTADDR(pin), CYHAL_GET_PIN(pin));
}

/* Generic mode 0-3 software SPI, MSB or LSB first */
static void bb_transfer(spi_bus_t *bus, const uint8_t *tx, uint8_t *rx, size_t len)
{
    const spi_bus_cfg_t *cfg = bus->cfg;
    const uint32_t cpol = (cfg->mode & CYHAL_SPI_MODE_FLAG_CPOL) ? 1u : 0u;
    const bool     cpha = (cfg->mode & CYHAL_SPI_MODE_FLAG_CPHA) != 0;
    const bool     lsb  = (cfg->mode & CYHAL_SPI_MODE_FLAG_LSB) != 0;
    const uint32_t half = bus->bb_half_period_cycles;

    for (size_t i = 0; i < len; i++)
    {
        uint8_t out = (tx != NULL) ? tx[i] : 0x00u;
        uint8_t in  = 0;

        for (uint32_t b = 0; b < 8u; b++)
        {
            uint32_t bit_pos = lsb ? b : (7u - b);
            uint32_t bit_out = (out >> bit_pos) & 1u;

            if (!cpha)
            {
                /* Data valid before the leading edge; sample on leading edge */
                bb_write(cfg->mosi, bit_out);
                Cy_SysLib_DelayCycles(half);
                bb_write(cfg->sclk, cpol ^ 1u);
                in |= (uint8_t)(bb_read(cfg->miso) << bit_pos);
                Cy_SysLib_DelayCycles(half);
                bb_write(cfg->sclk, cpol);
            }
            else
            {
                /* Shift out on leading edge; sample on trailing edge (ST25R100: mode 1) */
                bb_write(cfg->sclk, cpol ^ 1u);
                bb_write(cfg->mosi, bit_out);
                Cy_SysLib_DelayCycles(half);
                bb_write(cfg->sclk, cpol);
                in |= (uint8_t)(bb_read(cfg->miso) << bit_pos);
                Cy_SysLib_DelayCycles(half);
            }
        }

        if (rx != NULL)
        {
            rx[i] = in;
        }
    }
}

static cy_rslt_t bb_init(spi_bus_t *bus)
{
    const spi_bus_cfg_t *cfg = bus->cfg;
    const uint32_t cpol = (cfg->mode & CYHAL_SPI_MODE_FLAG_CPOL) ? 1u : 0u;
    cy_rslt_t rslt;
    uint32_t half;

    rslt = cyhal_gpio_init(cfg->sclk, CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, cpol);
    if (rslt != CY_RSLT_SUCCESS) return rslt;
    rslt = cyhal_gpio_init(cfg->mosi, CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, 0);
    if (rslt != CY_RSLT_SUCCESS) return rslt;
    /* Pull-down so an unpopulated chain reads 0x00 rather than floating */
    rslt = cyhal_gpio_init(cfg->miso, CYHAL_GPIO_DIR_INPUT, CYHAL_GPIO_DRIVE_PULLDOWN, 0);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    half = SystemCoreClock / (2u * cfg->freq_hz);
    bus->bb_half_period_cycles = (half > SPI_BUS_BB_OVERHEAD) ? (half - SPI_BUS_BB_OVERHEAD) : 1u;
    return CY_RSLT_SUCCESS;
}

/******************************************************************************/
/* HAL backend (interrupt-driven, task blocks on bus->done)                   */
/******************************************************************************/

#define SPI_BUS_ERR_TIMEOUT     CY_RSLT_CREATE(CY_RSLT_TYPE_ERROR, CY_RSLT_MODULE_ABSTRACTION_HAL, 0x7E1u)
#define SPI_BUS_ERR_XFER        CY_RSLT_CREATE(CY_RSLT_TYPE_ERROR, CY_RSLT_MODULE_ABSTRACTION_HAL, 0x7E2u)
#define SPI_BUS_TIMEOUT_MARGIN_MS  5u

/* Runs inside the SCB ISR (via the PDL callback), before the HAL closes out
 * the transfer. The woken task cannot run until the ISR returns, by which
 * point the HAL has marked the transfer complete. */
static void hal_event_cb(void *arg, cyhal_spi_event_t event)
{
    spi_bus_t *bus = (spi_bus_t *)arg;
    BaseType_t woken = pdFALSE;

    if (event & CYHAL_SPI_IRQ_ERROR)
    {
        bus->xfer_error = true;
    }
    if (event & (CYHAL_SPI_IRQ_DONE | CYHAL_SPI_IRQ_ERROR))
    {
        (void)xSemaphoreGiveFromISR(bus->done, &woken);
        portYIELD_FROM_ISR(woken);
    }
}

static cy_rslt_t hal_init(spi_bus_t *bus)
{
    const spi_bus_cfg_t *cfg = bus->cfg;
    cy_rslt_t rslt;

    bus->done = xSemaphoreCreateBinaryStatic(&bus->done_buf);
    configASSERT(bus->done != NULL);

    rslt = cyhal_spi_init(&bus->hal, cfg->mosi, cfg->miso, cfg->sclk,
                          NC,       /* chip selects are GPIOs */
                          NULL,     /* allocate a clock divider */
                          8, cfg->mode, false);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    rslt = cyhal_spi_set_frequency(&bus->hal, cfg->freq_hz);
    if (rslt != CY_RSLT_SUCCESS) return rslt;

    cyhal_spi_register_callback(&bus->hal, hal_event_cb, bus);
    cyhal_spi_enable_event(&bus->hal, (cyhal_spi_event_t)(CYHAL_SPI_IRQ_DONE | CYHAL_SPI_IRQ_ERROR),
                           cfg->irq_priority, true);
    return CY_RSLT_SUCCESS;
}

/*
 * One chunk. TX and RX are always the same length so "done" means the final
 * bit has been clocked in, not merely that the TX FIFO was loaded -- the
 * caller releases CS right after.
 */
static cy_rslt_t hal_chunk(spi_bus_t *bus, const uint8_t *tx, uint8_t *rx, size_t n)
{
    cy_rslt_t  rslt;
    TickType_t wait;

    /* Before the scheduler runs there is nobody to block: use the HAL's
     * blocking call */
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING)
    {
        return cyhal_spi_transfer(&bus->hal, tx, n, rx, n, 0x00);
    }

    /* Drop a stale "done" left by a transfer that previously timed out */
    (void)xSemaphoreTake(bus->done, 0);
    bus->xfer_error = false;

    rslt = cyhal_spi_transfer_async(&bus->hal, tx, n, rx, n);
    if (rslt != CY_RSLT_SUCCESS)
    {
        return rslt;
    }

    /* 8 bits per byte at freq_hz, plus margin for interrupt latency */
    wait = pdMS_TO_TICKS((uint32_t)((n * 8u * 1000u) / bus->cfg->freq_hz) + SPI_BUS_TIMEOUT_MARGIN_MS) + 1;
    if (xSemaphoreTake(bus->done, wait) != pdTRUE)
    {
        (void)cyhal_spi_abort_async(&bus->hal);
        (void)cyhal_spi_clear(&bus->hal);
        return SPI_BUS_ERR_TIMEOUT;
    }
    return bus->xfer_error ? SPI_BUS_ERR_XFER : CY_RSLT_SUCCESS;
}

static cy_rslt_t hal_transfer(spi_bus_t *bus, const uint8_t *tx, uint8_t *rx, size_t len)
{
    static const uint8_t zeros[SPI_BUS_CHUNK] = {0};
    uint8_t   discard[SPI_BUS_CHUNK];
    cy_rslt_t rslt = CY_RSLT_SUCCESS;

    if ((tx != NULL) && (rx != NULL))
    {
        return hal_chunk(bus, tx, rx, len);
    }

    /* One side missing: walk the transfer in chunks against scratch buffers
     * (CS stays low across chunks; the buffers outlive each wait) */
    while ((len > 0) && (rslt == CY_RSLT_SUCCESS))
    {
        size_t n = (len > SPI_BUS_CHUNK) ? SPI_BUS_CHUNK : len;
        rslt = hal_chunk(bus, (tx != NULL) ? tx : zeros, (rx != NULL) ? rx : discard, n);
        if (tx != NULL) tx += n;
        if (rx != NULL) rx += n;
        len -= n;
    }
    return rslt;
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/

/* Slow slew rate + reduced drive on the outputs this master drives. The HAL
 * leaves both at fast/full, so this runs after the pins are claimed. MISO is
 * driven by the slaves and is not touched. */
static void apply_edge_control(const spi_bus_cfg_t *cfg)
{
    cyhal_gpio_t outs[2u + SPI_BUS_MAX_CS];
    uint8_t      n = 0;

    if (!cfg->slow_edges)
    {
        return;
    }
    outs[n++] = cfg->mosi;
    outs[n++] = cfg->sclk;
    for (uint8_t i = 0; i < cfg->num_cs; i++)
    {
        outs[n++] = cfg->cs[i];
    }
    for (uint8_t i = 0; i < n; i++)
    {
        if (outs[i] != NC)
        {
            Cy_GPIO_SetSlewRate(CYHAL_GET_PORTADDR(outs[i]), CYHAL_GET_PIN(outs[i]), CY_GPIO_SLEW_SLOW);
            Cy_GPIO_SetDriveSel(CYHAL_GET_PORTADDR(outs[i]), CYHAL_GET_PIN(outs[i]), cfg->drive_sel);
        }
    }
}

cy_rslt_t spi_bus_init(spi_bus_t *bus, const spi_bus_cfg_t *cfg)
{
    cy_rslt_t rslt;

    memset(bus, 0, sizeof(*bus));
    bus->cfg = cfg;

    bus->lock = xSemaphoreCreateRecursiveMutexStatic(&bus->lock_buf);
    configASSERT(bus->lock != NULL);

    /* Chip selects idle high before the bus is enabled */
    for (uint8_t i = 0; i < cfg->num_cs; i++)
    {
        if (cfg->cs[i] != NC)
        {
            rslt = cyhal_gpio_init(cfg->cs[i], CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, 1);
            if (rslt != CY_RSLT_SUCCESS) return rslt;
        }
    }

    rslt = (cfg->backend == SPI_BUS_BITBANG) ? bb_init(bus) : hal_init(bus);
    if (rslt == CY_RSLT_SUCCESS)
    {
        apply_edge_control(cfg);
    }
    bus->ready = (rslt == CY_RSLT_SUCCESS);
    return rslt;
}

void spi_bus_lock(spi_bus_t *bus)
{
    (void)xSemaphoreTakeRecursive(bus->lock, portMAX_DELAY);
}

void spi_bus_unlock(spi_bus_t *bus)
{
    (void)xSemaphoreGiveRecursive(bus->lock);
}

cy_rslt_t spi_bus_transfer(spi_bus_t *bus, uint8_t cs, const uint8_t *tx, uint8_t *rx, size_t len)
{
    cy_rslt_t rslt;

    if (!bus->ready || (cs >= bus->cfg->num_cs) || (bus->cfg->cs[cs] == NC))
    {
        return CYHAL_SPI_RSLT_BAD_ARGUMENT;
    }

    spi_bus_lock(bus);
    cyhal_gpio_write(bus->cfg->cs[cs], 0);

    if (bus->cfg->backend == SPI_BUS_BITBANG)
    {
        bb_transfer(bus, tx, rx, len);
        rslt = CY_RSLT_SUCCESS;
    }
    else
    {
        rslt = hal_transfer(bus, tx, rx, len);
    }

    cyhal_gpio_write(bus->cfg->cs[cs], 1);
    if (rslt != CY_RSLT_SUCCESS)
    {
        bus->errors++;
    }
    spi_bus_unlock(bus);
    return rslt;
}

/**
 * @file spi_bus.h
 * @brief
 * Shared SPI master bus with GPIO chip selects and an RTOS mutex.
 *
 * Two backends behind one API:
 *   SPI_BUS_HAL      - an SCB through cyhal_spi_transfer_async() (all chains
 *                      on rev B)
 *   SPI_BUS_BITBANG  - software SPI on plain GPIOs (was needed for chain A2 on
 *                      rev A, whose pins did not line up with any SCB)
 *
 * Chip selects are always GPIOs and are held low for the whole call to
 * spi_bus_transfer(), however long it is. Devices that need several
 * transactions to be atomic can bracket them with spi_bus_lock()/unlock()
 * (the mutex is recursive).
 *
 * HAL backend transfers run with cyhal_spi_transfer_async(): the calling
 * task blocks on a per-bus binary semaphore that the SCB "transfer done"
 * interrupt gives, so the CPU is free while bytes are clocked. (A per-bus
 * semaphore rather than a task notification keeps it independent of the
 * notifications the chain task uses for reader IRQs.)
 */
#ifndef SPI_BUS_H
#define SPI_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cyhal.h"
#include <FreeRTOS.h>
#include <semphr.h>

#define SPI_BUS_MAX_CS          4

typedef enum
{
    SPI_BUS_HAL = 0,
    SPI_BUS_BITBANG,
} spi_bus_backend_t;

typedef struct
{
    const char        *name;
    spi_bus_backend_t  backend;
    cyhal_gpio_t       mosi;
    cyhal_gpio_t       miso;
    cyhal_gpio_t       sclk;
    cyhal_gpio_t       cs[SPI_BUS_MAX_CS];  /* Active low; NC for unused */
    uint8_t            num_cs;
    uint32_t           freq_hz;
    cyhal_spi_mode_t   mode;                /* CPOL/CPHA/bit order */
    uint8_t            irq_priority;        /* HAL backend SCB interrupt; must be >= 1
                                               (FreeRTOS max syscall priority) */
    bool               slow_edges;          /* Soften MOSI/SCLK/CS edges: slow slew rate
                                               and drive_sel (overshoot on cables) */
    uint8_t            drive_sel;           /* CY_GPIO_DRIVE_FULL/_1_2/_1_4/_1_8; used
                                               only when slow_edges is set */
} spi_bus_cfg_t;

typedef struct
{
    const spi_bus_cfg_t *cfg;
    cyhal_spi_t          hal;
    SemaphoreHandle_t    lock;
    StaticSemaphore_t    lock_buf;
    SemaphoreHandle_t    done;              /* Given by the SCB ISR at end of transfer */
    StaticSemaphore_t    done_buf;
    volatile bool        xfer_error;
    uint32_t             bb_half_period_cycles;
    uint32_t             errors;
    bool                 ready;
} spi_bus_t;

/* Initialise pins, the SCB (HAL backend) and the mutex. Safe before the
 * scheduler starts. */
cy_rslt_t spi_bus_init(spi_bus_t *bus, const spi_bus_cfg_t *cfg);

/*
 * One full-duplex transaction on chip select cs. tx and rx are len bytes;
 * either may be NULL (0x00 is sent / received bytes are discarded).
 */
cy_rslt_t spi_bus_transfer(spi_bus_t *bus, uint8_t cs, const uint8_t *tx, uint8_t *rx, size_t len);

void spi_bus_lock(spi_bus_t *bus);
void spi_bus_unlock(spi_bus_t *bus);

#endif /* SPI_BUS_H */

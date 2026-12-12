/**
 * @file st25r100.h
 * @brief
 * Minimal driver for the ST25R100 NFC reader IC: SPI register access, the RF
 * field, and an NFC-A (ISO 14443A, 106 kbps) transceive.
 *
 * Ported from agminer-demo3-7segment/proj_cm4/source/st25r100.c. The chip
 * logic (register sequences, NFC-A receiver settings, IRQ handling,
 * transceive) is unchanged; what changed is that the driver is now
 * instance-based so one MCU can run 16 readers:
 *   - each st25r100_t is bound to a shared spi_bus_t and a chip-select index,
 *   - the IRQ pin is not owned by the driver. On the RFID square boards the
 *     ST25R100 IRQ reaches the MCU only through the board's TCA9534A /INT and
 *     the chain's shared IRQ line, so the chain task owns that GPIO and
 *     notifies itself. The driver still re-reads the IRQ status every tick,
 *     so a missed edge costs at most one millisecond.
 *
 * Register addresses, direct commands and the NFC-A receiver settings follow
 * ST's datasheet (DS14139) and ST's RFAL analog configuration for the chip.
 *
 * Usage (from the task that owns the reader):
 *   1. st25r100_bind()   once.
 *   2. st25r100_init()   after the chip is out of reset.
 *   3. st25r100_field_on(), then st25r100_transceive() as needed.
 */
#ifndef ST25R100_H
#define ST25R100_H

#include <stdbool.h>
#include <stdint.h>

#include "cy_pdl.h"
#include "cyhal.h"
#include <FreeRTOS.h>
#include <task.h>

#include "spi_bus.h"

/*
 * How the RFO pins drive the antenna (General register bits 5:4):
 *   0x00 - differential on RFO1/RFO2 (power-up default; RFID board uses this)
 *   0x20 - single-ended on RFO1
 *   0x30 - single-ended on RFO2
 */
#define ST25R100_ANTENNA_DRIVE  0x00

/* Default TX driver resistance, 0x0 (strongest field, ST's default config)
 * to 0xF (weakest). Higher = less RF power. Each st25r100_t starts with this
 * value (tx_driver_res); the bring-up console 'd' command changes it, and it
 * is applied by st25r100_init(). */
#define ST25R100_TX_DRIVER_RES  0xC
#define ST25R100_TX_DRIVER_RES_MAX 0xF

/* Display 1 register (0x0F) fields, for diagnostics */
#define ST25R100_DISPLAY1_I_LIM     (1u << 7)   /* VDD_DR regulator in current limit */
#define ST25R100_DISPLAY1_AGD_OK    (1u << 6)
#define ST25R100_DISPLAY1_OSC_OK    (1u << 5)
#define ST25R100_DISPLAY1_REGC_MASK 0x1Fu       /* Actual VDD_DR setting (Table 10) */

/* VDD_DR voltage for a regc/rege code: 2.62 V + 80 mV per step (DS Table 10) */
#define ST25R100_REGC_MV(code)      (2620u + (80u * ((code) & 0x1Fu)))

/* Largest frame st25r100_transceive() will send or receive, in bytes */
#define ST25R100_MAX_FRAME      32

typedef enum
{
    ST25R100_OK = 0,
    ST25R100_ERR_NO_RESPONSE,   /* No-response timer expired: nothing answered     */
    ST25R100_ERR_COLLISION,     /* More than one tag answered at once              */
    ST25R100_ERR_FRAMING,       /* CRC, parity, or framing error in the reply      */
    ST25R100_ERR_OVERFLOW,      /* Reply is longer than the receive buffer         */
    ST25R100_ERR_TIMEOUT,       /* Chip never signalled the end of the exchange    */
    ST25R100_ERR_CHIP_ID,       /* IC identity register does not read ST25R100     */
    ST25R100_ERR_OSC,           /* Crystal oscillator never became stable          */
    ST25R100_ERR_CURRENT_LIMIT, /* VDD_DR hit its current limit; IC is powered down */
    ST25R100_ERR_BUS,           /* SPI transfer failed                             */
} st25r100_status_t;

typedef struct
{
    spi_bus_t   *bus;
    uint8_t      cs;
    TaskHandle_t task;          /* Task that waits on this reader's IRQ */
    uint8_t      tx1_base;      /* Protocol TX1/RX1 with per-frame bits cleared */
    uint8_t      rx1_base;
    bool         bus_error;     /* Sticky: an SPI transfer failed since last init */
    uint8_t      tx_driver_res; /* 0x0..0xF, applied by st25r100_init()        */
} st25r100_t;

/* Raw register snapshot for the console diagnostics */
typedef struct
{
    uint8_t operation;          /* 0x00 */
    uint8_t general;            /* 0x01 */
    uint8_t regulator;          /* 0x02: regd<7:5> target drop, rege<4:0> */
    uint8_t tx_driver;          /* 0x03: d_res<3:0> */
    uint8_t display1;           /* 0x0F: i_lim, agd_ok, osc_ok, regc<4:0> */
    uint8_t ic_id;              /* 0x3F */
} st25r100_regs_t;

void st25r100_bind(st25r100_t *dev, spi_bus_t *bus, uint8_t cs);
st25r100_status_t st25r100_init(st25r100_t *dev, uint8_t *ic_id);
void st25r100_field_on(st25r100_t *dev);
void st25r100_field_off(st25r100_t *dev);
bool st25r100_current_limited(st25r100_t *dev);
bool st25r100_tx_enabled(st25r100_t *dev);
uint8_t st25r100_read_register(st25r100_t *dev, uint8_t reg);
uint8_t st25r100_read_display1(st25r100_t *dev);
void st25r100_read_diag(st25r100_t *dev, st25r100_regs_t *regs);
void st25r100_clear_irqs(st25r100_t *dev);
void st25r100_power_down(st25r100_t *dev);
st25r100_status_t st25r100_transceive(
    st25r100_t *dev,
    const uint8_t *tx,
    uint16_t tx_bits,
    bool crc,
    uint8_t *rx,
    uint16_t rx_size,
    uint16_t *rx_len,
    uint32_t timeout_us);
const char *st25r100_status_str(st25r100_status_t status);

#endif /* ST25R100_H */

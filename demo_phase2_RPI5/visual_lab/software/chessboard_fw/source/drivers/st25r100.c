/**
 * @file st25r100.c
 * @brief
 * Minimal ST25R100 NFC reader driver for NFC-A (ISO 14443A) at 106 kbps.
 * Ported from agminer-demo3-7segment (instance-based; see st25r100.h).
 *
 * ST25R100 serial interface (DS14139 section 5.8):
 *   - SPI mode 1 (CPOL 0, CPHA 1), MSB first, /SS held low for a whole
 *     transaction.  /SS is driven as a GPIO by spi_bus.
 *   - First byte is the address: bit 7 set reads, bit 7 clear writes.  The
 *     address auto-increments, so several registers can be read or written in
 *     one transaction.
 *   - The 256-byte FIFO is accessed through address 0x5F.
 *   - Direct commands are a single byte (0x60-0xFF).
 *   - IRQ is active high while any unmasked interrupt is pending.  Reading the
 *     three IRQ status registers clears them.
 *
 * Waiting on the chip blocks the calling task on a task notification for at
 * most one tick, then re-reads the IRQ status, so a missed (or absent) IRQ
 * edge only costs a millisecond.
 */
#include "st25r100.h"

#include <string.h>

/******************************************************************************/
/* ST25R100 Registers and Commands                                            */
/******************************************************************************/
#define ST25R100_SPI_READ               0x80u
#define ST25R100_FIFO_ADDR              0x5Fu

#define ST25R100_REG_OPERATION          0x00u
#define ST25R100_REG_GENERAL            0x01u
#define ST25R100_REG_REGULATOR          0x02u
#define ST25R100_REG_TX_DRIVER          0x03u
#define ST25R100_REG_RX_DIG             0x08u
#define ST25R100_REG_CORR1              0x09u
#define ST25R100_REG_CORR4              0x0Cu
#define ST25R100_REG_CORR5              0x0Du
#define ST25R100_REG_DISPLAY1           0x0Fu
#define ST25R100_REG_PROTOCOL           0x12u
#define ST25R100_REG_PROTOCOL_TX1       0x13u
#define ST25R100_REG_PROTOCOL_RX1       0x16u
#define ST25R100_REG_NRT_GPT_CONF       0x1Eu
#define ST25R100_REG_NRT1               0x1Fu
#define ST25R100_REG_TX_FRAME1          0x34u
#define ST25R100_REG_FIFO_STATUS1       0x36u
#define ST25R100_REG_IRQ_MASK1          0x39u
#define ST25R100_REG_IRQ1               0x3Cu
#define ST25R100_REG_IC_ID              0x3Fu

/* Operation register */
#define ST25R100_OP_TX_EN               (1u << 5)
#define ST25R100_OP_RX_EN               (1u << 4)
#define ST25R100_OP_EN                  (1u << 1)

/* General register */
#define ST25R100_GEN_DRIVE_MASK         (3u << 4)
#define ST25R100_GEN_MISO_PD_MASK       (3u << 2)
#define ST25R100_GEN_REG_S              (1u << 0)

/* TX driver register */
#define ST25R100_TX_DRIVER_RES_MASK     0x0Fu

/* Display 1 register */
/* Display 1 bits are in st25r100.h */

/* Protocol register: om = ISO 14443A, TX and RX rate fields 0 = 106 kbps */
#define ST25R100_PROTOCOL_ISO14443A     0x01u

/* Protocol TX1 register */
#define ST25R100_TX1_A_TX_PAR           (1u << 6)
#define ST25R100_TX1_TX_CRC             (1u << 5)
#define ST25R100_TX1_TR_AM              (1u << 4)

/* Protocol RX1 register */
#define ST25R100_RX1_A_RX_PAR           (1u << 3)
#define ST25R100_RX1_RX_CRC             (1u << 2)
#define ST25R100_RX1_ANTCL              (1u << 0)

/* NFC-A 106 kbps receiver settings, taken from ST's RFAL analog config.
 * The power-up correlator settings do not decode NFC-A replies. */
#define ST25R100_RX_DIG_FILTER_MASK     0x7Cu
#define ST25R100_RX_DIG_NFCA            0x4Cu
#define ST25R100_CORR1_NFCA             0xC3u
#define ST25R100_CORR4_NFCA             0xAAu
#define ST25R100_CORR5_EN_SUBC_END      (1u << 4)
#define ST25R100_CORR5_DEC_F_MASK       0x07u
#define ST25R100_CORR5_DEC_F_NFCA       0x02u

/* FIFO status 2 register: bit 8 of the FIFO byte count */
#define ST25R100_FIFO_STATUS2_B8        (1u << 6)

/* IC identity register: ic_type in bits 7:3, revision in bits 2:0 */
#define ST25R100_IC_TYPE                21u

/* IRQ status register 1 */
#define ST25R100_IRQ1_COL               (1u << 6)
#define ST25R100_IRQ1_RXE               (1u << 3)
#define ST25R100_IRQ1_RXS               (1u << 2)

/* IRQ status register 2 */
#define ST25R100_IRQ2_NRE               (1u << 6)
#define ST25R100_IRQ2_CRC               (1u << 3)
#define ST25R100_IRQ2_PAR               (1u << 2)
#define ST25R100_IRQ2_HFE               (1u << 1)

/* IRQ status register 3 */
#define ST25R100_IRQ3_DCT               (1u << 4)

/* Direct commands */
#define ST25R100_CMD_SET_DEFAULT        0x60u
#define ST25R100_CMD_STOP               0x62u
#define ST25R100_CMD_CLEAR_RXGAIN       0x66u
#define ST25R100_CMD_ADJUST_REGULATORS  0x68u
#define ST25R100_CMD_TRANSMIT           0x6Au

/******************************************************************************/
/* Timing                                                                     */
/******************************************************************************/
#define ST25R100_SET_DEFAULT_MS         2   /* Settle time after SET_DEFAULT     */
#define ST25R100_OSC_TIMEOUT_MS         10  /* Oscillator start-up limit          */
#define ST25R100_ADJUST_TIMEOUT_MS      50  /* Adjust Regulators command limit    */
#define ST25R100_RX_MARGIN_MS           5   /* Slack past the no-response timer   */

/******************************************************************************/
/* Static Function Definitions                                                */
/******************************************************************************/

/* One SPI transaction with /SS held low; TX and RX are the same length */
static void st25r100_spi_xfer(st25r100_t *dev, const uint8_t *tx, uint8_t *rx, uint16_t len)
{
    if (spi_bus_transfer(dev->bus, dev->cs, tx, rx, len) != CY_RSLT_SUCCESS)
    {
        dev->bus_error = true;
        if (rx != NULL)
        {
            memset(rx, 0, len);
        }
    }
}

/* Read count consecutive registers (or count bytes from the FIFO) */
static void st25r100_read_regs(st25r100_t *dev, uint8_t reg, uint8_t *values, uint16_t count)
{
    uint8_t tx[1 + ST25R100_MAX_FRAME] = {0};
    uint8_t rx[1 + ST25R100_MAX_FRAME];

    CY_ASSERT(count <= ST25R100_MAX_FRAME);

    tx[0] = reg | ST25R100_SPI_READ;
    st25r100_spi_xfer(dev, tx, rx, 1 + count);

    /* The byte clocked in during the address byte carries no data */
    memcpy(values, &rx[1], count);
}

/* Write count consecutive registers (or count bytes into the FIFO) */
static void st25r100_write_regs(st25r100_t *dev, uint8_t reg, const uint8_t *values, uint16_t count)
{
    uint8_t tx[1 + ST25R100_MAX_FRAME];

    CY_ASSERT(count <= ST25R100_MAX_FRAME);

    tx[0] = reg;
    memcpy(&tx[1], values, count);
    st25r100_spi_xfer(dev, tx, NULL, 1 + count);
}

static uint8_t st25r100_read_reg(st25r100_t *dev, uint8_t reg)
{
    uint8_t value;

    st25r100_read_regs(dev, reg, &value, 1);
    return value;
}

static void st25r100_write_reg(st25r100_t *dev, uint8_t reg, uint8_t value)
{
    st25r100_write_regs(dev, reg, &value, 1);
}

/* Read-modify-write: only the bits in mask are changed */
static void st25r100_modify_reg(st25r100_t *dev, uint8_t reg, uint8_t mask, uint8_t value)
{
    uint8_t current = st25r100_read_reg(dev, reg);

    st25r100_write_reg(dev, reg, (uint8_t)((current & ~mask) | (value & mask)));
}

static void st25r100_command(st25r100_t *dev, uint8_t cmd)
{
    st25r100_spi_xfer(dev, &cmd, NULL, 1);
}

/* Sleep until notified (one tick at most), then OR the IRQ status registers
 * into irq[].  Reading the registers clears them on the chip. */
static void st25r100_irq_wait(st25r100_t *dev, uint8_t irq[3])
{
    uint8_t now[3];

    (void)ulTaskNotifyTake(pdTRUE, 1);

    st25r100_read_regs(dev, ST25R100_REG_IRQ1, now, 3);
    irq[0] |= now[0];
    irq[1] |= now[1];
    irq[2] |= now[2];
}

/******************************************************************************/
/* Public Function Definitions                                                */
/******************************************************************************/

void st25r100_bind(st25r100_t *dev, spi_bus_t *bus, uint8_t cs)
{
    memset(dev, 0, sizeof(*dev));
    dev->bus = bus;
    dev->cs = cs;
    dev->tx_driver_res = ST25R100_TX_DRIVER_RES;
}

/*
 * Reset the chip and configure it for NFC-A at 106 kbps, leaving the
 * oscillator running and the RF field off.  Must be called from the task that
 * uses the reader.  Safe to call again to recover the chip.
 *
 * The regulators are calibrated with the field on, so an antenna should be
 * connected while this runs (on the RFID board the demux always enables one).
 * ic_id (optional) returns the IC identity register.
 */
st25r100_status_t st25r100_init(st25r100_t *dev, uint8_t *ic_id)
{
    uint8_t    id;
    uint8_t    display1;
    uint8_t    irq[3] = {0};
    uint8_t    irq_mask[3] = {0x00, 0x00, 0x00};
    TickType_t start;

    dev->task = xTaskGetCurrentTaskHandle();
    dev->bus_error = false;

    /* Put every register back to its power-up value */
    st25r100_command(dev, ST25R100_CMD_SET_DEFAULT);
    vTaskDelay(pdMS_TO_TICKS(ST25R100_SET_DEFAULT_MS) + 1);

    /* 0x00 or 0xFF here usually means a wiring problem on the SPI bus */
    id = st25r100_read_reg(dev, ST25R100_REG_IC_ID);
    if (ic_id != NULL)
    {
        *ic_id = id;
    }
    if (dev->bus_error)
    {
        return ST25R100_ERR_BUS;
    }
    if ((id >> 3) != ST25R100_IC_TYPE)
    {
        return ST25R100_ERR_CHIP_ID;
    }

    /* Start the crystal oscillator and wait for it (and the AGD) to settle.
     * Only the oscillator is required; a late AGD is not fatal. */
    st25r100_write_reg(dev, ST25R100_REG_OPERATION, ST25R100_OP_EN);
    start = xTaskGetTickCount();
    for (;;)
    {
        display1 = st25r100_read_reg(dev, ST25R100_REG_DISPLAY1);
        if ((display1 & (ST25R100_DISPLAY1_OSC_OK | ST25R100_DISPLAY1_AGD_OK))
            == (ST25R100_DISPLAY1_OSC_OK | ST25R100_DISPLAY1_AGD_OK))
        {
            break;
        }
        if ((xTaskGetTickCount() - start) > pdMS_TO_TICKS(ST25R100_OSC_TIMEOUT_MS))
        {
            if ((display1 & ST25R100_DISPLAY1_OSC_OK) == 0)
            {
                return ST25R100_ERR_OSC;
            }
            break;
        }
        vTaskDelay(1);
    }

    /* Antenna drive mode, MISO pull-downs, and regulator set by Adjust Regulators */
    st25r100_modify_reg(
        dev,
        ST25R100_REG_GENERAL,
        ST25R100_GEN_DRIVE_MASK | ST25R100_GEN_MISO_PD_MASK | ST25R100_GEN_REG_S,
        ST25R100_ANTENNA_DRIVE | ST25R100_GEN_MISO_PD_MASK);
    st25r100_modify_reg(dev, ST25R100_REG_TX_DRIVER, ST25R100_TX_DRIVER_RES_MASK,
                        dev->tx_driver_res & ST25R100_TX_DRIVER_RES_MASK);

    /* ISO 14443A at 106 kbps, transmitted with OOK (100% ASK) */
    st25r100_write_reg(dev, ST25R100_REG_PROTOCOL, ST25R100_PROTOCOL_ISO14443A);
    st25r100_modify_reg(dev, ST25R100_REG_PROTOCOL_TX1, ST25R100_TX1_TR_AM, 0);

    /* NFC-A receiver: filters, correlator, and decimation */
    st25r100_modify_reg(dev, ST25R100_REG_RX_DIG, ST25R100_RX_DIG_FILTER_MASK, ST25R100_RX_DIG_NFCA);
    st25r100_write_reg(dev, ST25R100_REG_CORR1, ST25R100_CORR1_NFCA);
    st25r100_write_reg(dev, ST25R100_REG_CORR4, ST25R100_CORR4_NFCA);
    st25r100_modify_reg(
        dev,
        ST25R100_REG_CORR5,
        ST25R100_CORR5_EN_SUBC_END | ST25R100_CORR5_DEC_F_MASK,
        ST25R100_CORR5_EN_SUBC_END | ST25R100_CORR5_DEC_F_NFCA);

    /* No-response timer counts in 64/fc steps (4.72 us), starting at end of TX */
    st25r100_write_reg(dev, ST25R100_REG_NRT_GPT_CONF, 0x00);

    /* Remember TX1/RX1 so each frame only has to set parity and CRC */
    dev->tx1_base = st25r100_read_reg(dev, ST25R100_REG_PROTOCOL_TX1)
                    & (uint8_t)~(ST25R100_TX1_A_TX_PAR | ST25R100_TX1_TX_CRC | ST25R100_TX1_TR_AM);
    dev->rx1_base = st25r100_read_reg(dev, ST25R100_REG_PROTOCOL_RX1)
                    & (uint8_t)~(ST25R100_RX1_A_RX_PAR | ST25R100_RX1_RX_CRC | ST25R100_RX1_ANTCL);

    /* Unmask every interrupt source and clear anything already pending */
    st25r100_write_regs(dev, ST25R100_REG_IRQ_MASK1, irq_mask, 3);
    st25r100_read_regs(dev, ST25R100_REG_IRQ1, irq, 3);
    memset(irq, 0, sizeof(irq));

    /* Adjust the regulators under load (field on).  Not fatal if slow: the
     * power-up regulator setting still works, just with less supply rejection. */
    st25r100_field_on(dev);
    (void)ulTaskNotifyTake(pdTRUE, 0);
    st25r100_command(dev, ST25R100_CMD_ADJUST_REGULATORS);
    start = xTaskGetTickCount();
    do
    {
        st25r100_irq_wait(dev, irq);
    } while (((irq[2] & ST25R100_IRQ3_DCT) == 0) &&
             ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(ST25R100_ADJUST_TIMEOUT_MS)));

    /* The field is on with the regulators set: first chance to see an overload */
    if (st25r100_current_limited(dev))
    {
        st25r100_power_down(dev);
        return ST25R100_ERR_CURRENT_LIMIT;
    }
    st25r100_field_off(dev);

    return dev->bus_error ? ST25R100_ERR_BUS : ST25R100_OK;
}

/* RF field on with the receiver enabled */
void st25r100_field_on(st25r100_t *dev)
{
    st25r100_write_reg(dev, ST25R100_REG_OPERATION, ST25R100_OP_EN | ST25R100_OP_RX_EN | ST25R100_OP_TX_EN);
}

/* RF field off; the oscillator keeps running so the field can return quickly */
void st25r100_field_off(st25r100_t *dev)
{
    st25r100_write_reg(dev, ST25R100_REG_OPERATION, ST25R100_OP_EN);
}

/* Read back the Operation register: true if the transmitter (tx_en) is on,
 * or if the register could not be read (treat an unknown state as unsafe). */
bool st25r100_tx_enabled(st25r100_t *dev)
{
    bool    was_error = dev->bus_error;
    uint8_t op;

    dev->bus_error = false;
    op = st25r100_read_reg(dev, ST25R100_REG_OPERATION);
    if (dev->bus_error)
    {
        return true;
    }
    dev->bus_error = was_error;
    return (op & ST25R100_OP_TX_EN) != 0;
}

/* True while the VDD_DR (antenna driver) regulator is in current-limit mode
 * (250 mA).  Live status, so only meaningful with the field on. */
bool st25r100_current_limited(st25r100_t *dev)
{
    return (st25r100_read_reg(dev, ST25R100_REG_DISPLAY1) & ST25R100_DISPLAY1_I_LIM) != 0;
}

/* Read one register; for debugging */
uint8_t st25r100_read_register(st25r100_t *dev, uint8_t reg)
{
    return st25r100_read_reg(dev, reg);
}

/* Read (and so clear) all pending IRQ status bits.  Lets the IRQ pin -- and
 * the expander /INT behind it -- return to idle while the reader is parked. */
/* Display 1: i_lim (live), agd_ok, osc_ok, regc. i_lim only means something
 * while the field is on. */
uint8_t st25r100_read_display1(st25r100_t *dev)
{
    return st25r100_read_reg(dev, ST25R100_REG_DISPLAY1);
}

/* Snapshot of the registers that describe the supply and driver setup */
void st25r100_read_diag(st25r100_t *dev, st25r100_regs_t *regs)
{
    regs->operation = st25r100_read_reg(dev, ST25R100_REG_OPERATION);
    regs->general   = st25r100_read_reg(dev, ST25R100_REG_GENERAL);
    regs->regulator = st25r100_read_reg(dev, ST25R100_REG_REGULATOR);
    regs->tx_driver = st25r100_read_reg(dev, ST25R100_REG_TX_DRIVER);
    regs->display1  = st25r100_read_reg(dev, ST25R100_REG_DISPLAY1);
    regs->ic_id     = st25r100_read_reg(dev, ST25R100_REG_IC_ID);
}

void st25r100_clear_irqs(st25r100_t *dev)
{
    uint8_t irq[3];

    st25r100_read_regs(dev, ST25R100_REG_IRQ1, irq, 3);
}

/* Power-down mode: field, receiver, regulators, and oscillator all off.
 * st25r100_init() brings the chip back. */
void st25r100_power_down(st25r100_t *dev)
{
    st25r100_command(dev, ST25R100_CMD_STOP);
    st25r100_write_reg(dev, ST25R100_REG_OPERATION, 0x00);
}

/*
 * Send one NFC-A frame and wait for the reply.  The field must already be on.
 *
 * tx_bits     Bits to send: 8 * bytes for a normal frame, 7 for REQA/WUPA.
 * crc         Append CRC_A on transmit and check (and strip) it on receive.
 * rx_size     Size of rx; at most ST25R100_MAX_FRAME.
 * rx_len      Returns the number of bytes received.
 * timeout_us  No-response time after the end of TX (at most ~309 ms).
 */
st25r100_status_t st25r100_transceive(
    st25r100_t *dev,
    const uint8_t *tx,
    uint16_t tx_bits,
    bool crc,
    uint8_t *rx,
    uint16_t rx_size,
    uint16_t *rx_len,
    uint32_t timeout_us)
{
    uint16_t   tx_bytes = (uint16_t)((tx_bits + 7u) / 8u);
    uint32_t   nrt_ticks;
    uint8_t    nrt[2];
    uint8_t    tx_frame[2];
    uint8_t    fifo_status[2];
    uint8_t    irq[3] = {0};
    uint16_t   count;
    TickType_t start;
    TickType_t limit;

    *rx_len = 0;
    CY_ASSERT(tx_bytes <= ST25R100_MAX_FRAME);

    /* Shut the IC down rather than keep driving an overloaded antenna */
    if (st25r100_current_limited(dev))
    {
        st25r100_power_down(dev);
        return ST25R100_ERR_CURRENT_LIMIT;
    }

    /* Abort anything in progress, empty the FIFO, and reset the receiver gain */
    st25r100_command(dev, ST25R100_CMD_STOP);
    st25r100_command(dev, ST25R100_CMD_CLEAR_RXGAIN);

    /* NFC-A always uses parity; CRC only when asked */
    st25r100_write_reg(
        dev,
        ST25R100_REG_PROTOCOL_TX1,
        dev->tx1_base | ST25R100_TX1_A_TX_PAR | (crc ? ST25R100_TX1_TX_CRC : 0));
    st25r100_write_reg(
        dev,
        ST25R100_REG_PROTOCOL_RX1,
        dev->rx1_base | ST25R100_RX1_A_RX_PAR | (crc ? ST25R100_RX1_RX_CRC : 0));

    /* No-response timer: one count is 64 / 13.56 MHz = 4.72 us, rounded up */
    nrt_ticks = (timeout_us * 1356u + 6399u) / 6400u;
    if (nrt_ticks == 0)
    {
        nrt_ticks = 1;
    }
    if (nrt_ticks > 0xFFFF)
    {
        nrt_ticks = 0xFFFF;
    }
    nrt[0] = (uint8_t)(nrt_ticks >> 8);
    nrt[1] = (uint8_t)(nrt_ticks & 0xFF);
    st25r100_write_regs(dev, ST25R100_REG_NRT1, nrt, 2);

    /* TX frame length: whole bytes in bits 15:3, leftover bits in bits 2:0 */
    tx_frame[0] = (uint8_t)(tx_bits >> 8);
    tx_frame[1] = (uint8_t)(tx_bits & 0xFF);
    st25r100_write_regs(dev, ST25R100_REG_TX_FRAME1, tx_frame, 2);

    /* Clear stale interrupts so only this exchange is seen */
    st25r100_read_regs(dev, ST25R100_REG_IRQ1, irq, 3);
    memset(irq, 0, sizeof(irq));
    (void)ulTaskNotifyTake(pdTRUE, 0);

    st25r100_write_regs(dev, ST25R100_FIFO_ADDR, tx, tx_bytes);
    st25r100_command(dev, ST25R100_CMD_TRANSMIT);

    /* Wait for the end of reception, an error, or the no-response timer */
    limit = pdMS_TO_TICKS(timeout_us / 1000u + ST25R100_RX_MARGIN_MS);
    start = xTaskGetTickCount();
    for (;;)
    {
        st25r100_irq_wait(dev, irq);

        if (dev->bus_error)
        {
            return ST25R100_ERR_BUS;
        }
        if (irq[0] & ST25R100_IRQ1_COL)
        {
            return ST25R100_ERR_COLLISION;
        }
        if (irq[1] & (ST25R100_IRQ2_CRC | ST25R100_IRQ2_PAR | ST25R100_IRQ2_HFE))
        {
            return ST25R100_ERR_FRAMING;
        }
        if (irq[0] & ST25R100_IRQ1_RXE)
        {
            break;
        }
        /* The timer can expire mid-reply; that only means "no tag" if no reply started */
        if ((irq[1] & ST25R100_IRQ2_NRE) && !(irq[0] & ST25R100_IRQ1_RXS))
        {
            return ST25R100_ERR_NO_RESPONSE;
        }
        if ((xTaskGetTickCount() - start) > limit)
        {
            return ST25R100_ERR_TIMEOUT;
        }
    }

    /* FIFO byte count is 9 bits: status 1 holds bits 7:0, status 2 bit 6 holds bit 8 */
    st25r100_read_regs(dev, ST25R100_REG_FIFO_STATUS1, fifo_status, 2);
    count = (uint16_t)(fifo_status[0] | ((fifo_status[1] & ST25R100_FIFO_STATUS2_B8) << 2));

    /* The checked CRC is left in the FIFO; leave it there (STOP clears it) */
    if (crc && (count >= 2))
    {
        count -= 2;
    }

    if (count > rx_size)
    {
        return ST25R100_ERR_OVERFLOW;
    }
    if (count > 0)
    {
        st25r100_read_regs(dev, ST25R100_FIFO_ADDR, rx, count);
    }

    *rx_len = count;
    return dev->bus_error ? ST25R100_ERR_BUS : ST25R100_OK;
}

const char *st25r100_status_str(st25r100_status_t status)
{
    switch (status)
    {
        case ST25R100_OK:               return "OK";
        case ST25R100_ERR_NO_RESPONSE:  return "no response";
        case ST25R100_ERR_COLLISION:    return "collision (more than one tag)";
        case ST25R100_ERR_FRAMING:      return "CRC/parity/framing error";
        case ST25R100_ERR_OVERFLOW:     return "reply too long";
        case ST25R100_ERR_TIMEOUT:      return "timeout";
        case ST25R100_ERR_CHIP_ID:      return "wrong IC ID (check SPI wiring)";
        case ST25R100_ERR_OSC:          return "oscillator did not start";
        case ST25R100_ERR_CURRENT_LIMIT: return "antenna driver current limit";
        case ST25R100_ERR_BUS:          return "SPI bus error";
    }
    return "unknown";
}

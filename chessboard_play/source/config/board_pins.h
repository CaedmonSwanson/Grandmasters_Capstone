/**
 * @file board_pins.h
 * @brief
 * Pin assignments for the Chessboard Control Board rev B (MCU U100,
 * CY8C624AAZI-S2D44, 128-TQFP), taken from "Chessboard_Control_board_rev_B"
 * (11/30/2026) sheet MCU-Setup.
 *
 * Each "chain" is one Board Breakout connector (A0..A3, 502244-2430). A chain
 * carries one SPI bus with four chip selects, one I2C bus and one shared IRQ
 * line, and serves up to four daisy-chained RFID square boards (one board per
 * chip select, chosen on the RFID board by populating one of R600-R603).
 *
 *   Harness   Schematic net   Breakout
 *   SPI0      SPI_1.*         A0
 *   SPI1      SPI_5.*         A1
 *   SPI2      SPI_4.*         A2
 *   SPI3      SPI_3.*         A3
 *   I2C0      I2C_11.*        A0
 *   I2C1      I2C_2.*         A1
 *   I2C2      I2C_6.*         A2
 *   I2C3      I2C_12.*        A3
 *   IRQ0..3   IRQ0..3         A0..A3
 *   SPI_Input SPI_7.*         J400 (host link, "Ethernet SPI")
 *
 * SCB hardware check against the HAL pin map for this package:
 *   A0 SPI  -> SCB1  (P2_0..P2_6, all native)
 *   A1 SPI  -> SCB5  (P5_0..P5_6, all native)
 *   A2 SPI  -> SCB4  (rev B: MOSI/MISO/CLK on P7_0/P7_1/P7_2, CS on P7_3..P7_6.
 *              Rev A had CS on P7_0..P7_3 and data on P7_4..P7_6, which no
 *              SCB can use; that board needed the bit-bang backend.)
 *   A3 SPI  -> SCB3  (P6_0..P6_3, P7_7, P8_7, P5_7 are all SCB3 selects)
 *   Host    -> SCB7  slave (P4_0..P4_3)
 *   I2C     -> SCB11 (A0), SCB2 (A1), SCB6 (A2), SCB12 (A3)
 *
 * All RFID chip selects are driven as GPIOs (not SCB selects) because the
 * ST25R100 needs /SS held low across a whole multi-byte transaction.
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

#include "cyhal.h"

/*****************************************************************************/
/* Chain A0 (connector "A0")                                                 */
/*****************************************************************************/
#define CHAIN0_SPI_MOSI         P2_0    /* pin 30, SPI_1.MOSI */
#define CHAIN0_SPI_MISO         P2_1    /* pin 31, SPI_1.MISO */
#define CHAIN0_SPI_SCLK         P2_2    /* pin 32, SPI_1.SCLK */
#define CHAIN0_SPI_CS0          P2_3    /* pin 33, SPI_1.CS0  */
#define CHAIN0_SPI_CS1          P2_4    /* pin 34, SPI_1.CS1  */
#define CHAIN0_SPI_CS2          P2_5    /* pin 35, SPI_1.CS2  */
#define CHAIN0_SPI_CS3          P2_6    /* pin 37, SPI_1.CS3  */
#define CHAIN0_I2C_SCL          P8_4    /* pin 83, I2C_11.SCL */
#define CHAIN0_I2C_SDA          P8_5    /* pin 84, I2C_11.SDA */
#define CHAIN0_IRQ              P9_2    /* pin 89, IRQ0       */

/*****************************************************************************/
/* Chain A1                                                                  */
/*****************************************************************************/
#define CHAIN1_SPI_MOSI         P5_0    /* pin 51, SPI_5.MOSI */
#define CHAIN1_SPI_MISO         P5_1    /* pin 52, SPI_5.MISO */
#define CHAIN1_SPI_SCLK         P5_2    /* pin 53, SPI_5.SCLK */
#define CHAIN1_SPI_CS0          P5_3    /* pin 54, SPI_5.CS0  */
#define CHAIN1_SPI_CS1          P5_4    /* pin 55, SPI_5.CS1  */
#define CHAIN1_SPI_CS2          P5_5    /* pin 56, SPI_5.CS2  */
#define CHAIN1_SPI_CS3          P5_6    /* pin 57, SPI_5.CS3  */
#define CHAIN1_I2C_SCL          P9_0    /* pin 87, I2C_2.SCL  */
#define CHAIN1_I2C_SDA          P9_1    /* pin 88, I2C_2.SDA  */
#define CHAIN1_IRQ              P9_3    /* pin 90, IRQ1       */

/*****************************************************************************/
/* Chain A2 -- SCB4 (rev B pinout)                                            */
/*****************************************************************************/
#define CHAIN2_SPI_MOSI         P7_0    /* pin 71, SPI_4.MOSI */
#define CHAIN2_SPI_MISO         P7_1    /* pin 72, SPI_4.MISO */
#define CHAIN2_SPI_SCLK         P7_2    /* pin 73, SPI_4.SCLK */
#define CHAIN2_SPI_CS0          P7_3    /* pin 74, SPI_4.CS0  */
#define CHAIN2_SPI_CS1          P7_4    /* pin 75, SPI_4.CS1  */
#define CHAIN2_SPI_CS2          P7_5    /* pin 76, SPI_4.CS2  */
#define CHAIN2_SPI_CS3          P7_6    /* pin 77, SPI_4.CS3  */
#define CHAIN2_I2C_SCL          P13_0   /* pin 124, I2C_6.SCL */
#define CHAIN2_I2C_SDA          P13_1   /* pin 125, I2C_6.SDA */
#define CHAIN2_IRQ              P9_4    /* pin 91, IRQ2       */

/*****************************************************************************/
/* Chain A3                                                                  */
/*****************************************************************************/
#define CHAIN3_SPI_MOSI         P6_0    /* pin 59, SPI_3.MOSI */
#define CHAIN3_SPI_MISO         P6_1    /* pin 60, SPI_3.MISO */
#define CHAIN3_SPI_SCLK         P6_2    /* pin 61, SPI_3.SCLK */
#define CHAIN3_SPI_CS0          P6_3    /* pin 62, SPI_3.CS0  */
#define CHAIN3_SPI_CS1          P7_7    /* pin 78, SPI_3.CS1  */
#define CHAIN3_SPI_CS2          P8_7    /* pin 86, SPI_3.CS2  */
#define CHAIN3_SPI_CS3          P5_7    /* pin 58, SPI_3.CS3  */
#define CHAIN3_I2C_SCL          P13_4   /* pin 128, I2C_12.SCL */
#define CHAIN3_I2C_SDA          P13_5   /* pin 1,   I2C_12.SDA */
#define CHAIN3_IRQ              P9_5    /* pin 92, IRQ3       */

/*****************************************************************************/
/* Host link on J400 (RJ45): a UART on SCB7 (drivers/host_link.h).           */
/*   J400 pin 1 RX, 2 TX, 3 and 4 driven low as ground wires, 5-8 n.c.       */
/*   (The board was laid out for SPI on these pins: 1 MOSI, 2 MISO, 3 SCLK,  */
/*   4 CS0. The link ran as SPI until 2026-12-05.)                           */
/*****************************************************************************/
#define HOST_UART_RX            P4_0    /* pin 47, J400 pin 1, SCB7 UART RX */
#define HOST_UART_TX            P4_1    /* pin 48, J400 pin 2, SCB7 UART TX */
#define HOST_GND_A              P4_2    /* pin 49, J400 pin 3, driven low   */
#define HOST_GND_B              P4_3    /* pin 50, J400 pin 4, driven low   */

/*****************************************************************************/
/* Fixed-function pins (configured by the BSP / design.modus)                */
/*****************************************************************************/
#define BOARD_SWDIO             P6_6    /* pin 65, J100 pin 5 */
#define BOARD_SWDCLK            P6_7    /* pin 66, J100 pin 4 */
#define BOARD_ECO_IN            P12_6   /* pin 122, Y100 20 MHz crystal */
#define BOARD_ECO_OUT           P12_7   /* pin 123 */

/* Rev B debug UART header J101 (pin 1 = TX, pin 2 = RX; no ground pin) */
#define BOARD_DBG_UART_TX       P0_3    /* pin 13, SCB0 UART TX */
#define BOARD_DBG_UART_RX       P0_2    /* pin 12, SCB0 UART RX */

#endif /* BOARD_PINS_H */

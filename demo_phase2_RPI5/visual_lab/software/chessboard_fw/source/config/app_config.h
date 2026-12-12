/**
 * @file app_config.h
 * @brief
 * Tunables for the Chessboard Control Board firmware. Hardware facts (pins)
 * live in board_pins.h; everything here is a policy/timing choice.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <FreeRTOS.h>

/*****************************************************************************/
/* Firmware version (reported to the host in PKT_RSP_INFO)                   */
/*****************************************************************************/
#define FW_VERSION_MAJOR            0
#define FW_VERSION_MINOR            1
#define FW_VERSION_PATCH            0

/*****************************************************************************/
/* External crystal (Y100, 20 MHz ECO on P12_6/P12_7)                        */
/*                                                                           */
/* Started at run time by clock_eco_start() with a fallback to the internal  */
/* IMO, so a crystal that will not start cannot hang the board. CLK_HF0 is   */
/* 144 MHz either way. ECO_* describe the crystal (Raltron RH100-20.000-20-  */
/* 3030-TR, CL 20 pF, load caps 33 pF): check ESR and drive level against    */
/* its datasheet. The PDL rejects combinations whose maximum amplitude would */
/* be too low (roughly: ESR above ~65 ohm at 100 uW with ECO_CSUM_PF 22).     */
/*****************************************************************************/
#define APP_ENABLE_ECO              1
#define ECO_FREQ_HZ                 20000000u
#define ECO_CSUM_PF                 22u     /* C0 (~2 pF) + CL (20 pF) */
#define ECO_ESR_OHM                 60u     /* Max ESR from the crystal datasheet */
#define ECO_DRIVE_UW                100u    /* Max drive level, uW */
#define ECO_START_TIMEOUT_US        10000u

/*****************************************************************************/
/* Test console (J101 debug UART)                                             */
/*                                                                           */
/* APP_BRINGUP_CONSOLE 1 replaces the normal firmware (and APP_LED_TEST) with */
/* a console-controlled test of one RFID board, ported from the              */
/* Chessboard-RFID-Test-Board firmware: same commands and safeguards. Connect */
/* a 3.3 V USB-serial adapter to J101 (pin 1 = MCU TX, pin 2 = MCU RX, plus a */
/* ground wire to any board ground: J101 has none), 115200 8N1, type 'h'.     */
/*****************************************************************************/
#define APP_BRINGUP_CONSOLE         0
#define DBG_UART_BAUD               115200u
#define BRINGUP_CHAIN               2       /* J200_A2 */
#define BRINGUP_SLOT                0       /* CS0 board */

/* Safeguards, always on (both modes):
 *   - a current-limit FAULT (during init, a read, 'x' or 'f') stays latched
 *     with the reader held in reset until 'r'; 'd' is refused while latched
 *   - after a FAULT the drive drops back to BOOT_TX_DRIVER_RES if it had been
 *     set stronger, so 'r' cannot re-trip it at the setting that overloaded it
 *   - 'd' refuses values below TX_DRIVER_RES_MIN (more power)
 *   - 'f' cuts the field at the first i_lim; the antenna interlock always runs
 *
 * BRINGUP_MODE 1 adds the new-board handicaps: boot paused (reader in Ready
 * mode, field off, scanning waits for 'p'), boot at a very low drive, and
 * stay paused after 'r' clears a FAULT.
 * BRINGUP_MODE 0 (regular): boot scanning A1-A4, green LED while a tag is
 * read on a square. */
#define BRINGUP_MODE                0

#if BRINGUP_MODE
#define BOOT_PAUSED                 1
#define BOOT_TX_DRIVER_RES          12u     /* 0..15, 15 = driver high-Z */
#define TX_DRIVER_RES_MIN           8u      /* Lowest 'd' accepted */
#else
#define BOOT_PAUSED                 0
#define BOOT_TX_DRIVER_RES          12u     /* Lowest current that reads all four antennas */
#define TX_DRIVER_RES_MIN           8u      /* Check the current with 'f' before lowering */
#endif

#define BRINGUP_PRESENT_READS       2       /* Same UID this many times -> PLACED */
#define BRINGUP_ABSENT_READS        3       /* No tag this many times -> REMOVED  */
#define BRINGUP_ERR_READS           2       /* Failed reads in a row -> red LED   */
#define BRINGUP_ERR_CLEAR_READS     3       /* Clean reads in a row -> red off    */
#define BRINGUP_REINIT_RETRY_MS     2000u   /* Retry period while the reader is down */
#define BRINGUP_CMD_QUEUE_LEN       4
#define BRINGUP_TASK_PRIORITY       3
#define BRINGUP_TASK_STACK_WORDS    1024
#define CONSOLE_TASK_PRIORITY       2
#define CONSOLE_TASK_STACK_WORDS    768
#define CONSOLE_POLL_MS             20

/*****************************************************************************/
/* Single-board test mode (no serial terminal needed)                        */
/*                                                                           */
/* APP_LED_TEST 1 replaces the normal firmware with a test of one RFID board  */
/* (LED_TEST_CHAIN / LED_TEST_SLOT). No host link, no other chains. SDA/SCL  */
/* orientation is auto-detected (configured RFID_I2C_SDA_SCL_SWAPPED first). */
/* Debugger: watch 'led_test' in task_led_test.c.                            */
/*                                                                           */
/* LED_TEST_MODE_BLINK: blink LED_TEST_MASK. Only the LED expander is        */
/*   written; the reader stays in reset, no RF field.                        */
/* LED_TEST_MODE_TAGS: scan the board's 4 antennas (RF on, interlocked) and  */
/*   light a square green while a tag is read, red while reads there fail.  */
/*   If the reader is not running, all 8 LEDs flash an error code            */
/*   (N flashes, 2 s gap, repeat):                                           */
/*     5 timeout   6 chip ID / no SPI   7 crystal   8 current limit (not     */
/*     retried; power-cycle)   9 SPI/I2C write failed                        */
/*   See task_led_test.c for what each means.                                */
/*****************************************************************************/
#define LED_TEST_MODE_BLINK         0
#define LED_TEST_MODE_TAGS          1
#define LED_TEST_MODE_PINS          2

/* LED_TEST_MODE_PINS: continuity check for one chain's SPI nets. No I2C, no  */
/*   reader activity: the RFID boards' expanders stay inputs, so R100/D100   */
/*   hold every ST25R100 in reset. Each SPI pin is a 50% square wave at its  */
/*   own frequency (a DMM reads about half of 3.3 V on a toggling net):      */
/*     SCLK 500 Hz   MOSI 250 Hz   CS0 125 Hz   CS1 62.5 Hz                  */
/*     CS2 31.3 Hz   CS3 15.6 Hz                                            */
/*     MISO 7.8 Hz, through the MCU's internal pull-up/pull-down only        */
/*          (resistive, so it is safe if anything else drives MISO)          */

#define APP_LED_TEST                0       /* Ignored while APP_BRINGUP_CONSOLE is 1 */
#define LED_TEST_MODE               LED_TEST_MODE_TAGS
#define LED_TEST_CHAIN              2       /* J200_A2 */
#define LED_TEST_SLOT               0       /* CS0 board: expanders 0x38 (R), 0x39 (L) */

/* BLINK mode */
#define LED_TEST_MASK               0xFFu   /* All 8 LEDs, red and green */
#define LED_TEST_ON_MS              500u
#define LED_TEST_OFF_MS             500u    /* 0 = solid on */

/* TAGS mode */
#define LED_TEST_TAG_GREEN          1       /* Green LED on while a tag is read */
#define LED_TEST_TAG_RED            0       /* Also light red for a tag */
#define LED_TEST_ERR_RED            1       /* Red LED on while reads on that square
                                               fail (collision, CRC, timeout...) */
#define LED_TEST_ERR_READS          2       /* Consecutive failed reads -> red on */
#define LED_TEST_ERR_CLEAR_READS    3       /* Consecutive clean reads -> red off */
/* Antennas to scan, bit n = demux output Yn:
 *   bit 0 = A4 (upper-left)     bit 1 = A3 (upper-right)
 *   bit 2 = A2 (bottom-left)    bit 3 = A1 (bottom-right)
 * Scan one antenna only (e.g. 0x08 for A1) to scope its switch and field. */
#ifndef LED_TEST_ANTENNA_MASK
#define LED_TEST_ANTENNA_MASK       0x0Fu
#endif
#define LED_TEST_PRESENT_READS      2       /* Consecutive reads with a tag -> LED on */
#define LED_TEST_ABSENT_READS       3       /* Consecutive empty reads -> LED off */
#define LED_TEST_INIT_RETRY_MS      5000u   /* Reader init retry period */

/*****************************************************************************/
/* Topology                                                                  */
/*****************************************************************************/
#define NUM_CHAINS                  4   /* Board Breakout connectors A0..A3      */
#define BOARDS_PER_CHAIN            4   /* One RFID board per chip select         */
#define ANTENNAS_PER_BOARD          4   /* Y0..Y3 on each RFID board              */
#define NUM_BOARDS                  (NUM_CHAINS * BOARDS_PER_CHAIN)
#define NUM_SQUARES                 64

/*****************************************************************************/
/* Buses                                                                     */
/*****************************************************************************/
#define RFID_SPI_FREQ_HZ            2000000u    /* ST25R100: SPI mode 1               */
/* Edge control on the RFID SPI outputs (MOSI, SCLK, CS0-3) to tame overshoot
 * on the breakout cables: slow slew rate plus reduced drive strength
 * (CY_GPIO_DRIVE_FULL, _1_2, _1_4 or _1_8). Slow mode is rated to 16.7 MHz,
 * far above RFID_SPI_FREQ_HZ. MISO overshoot comes from the ST25R100 and is
 * only fixed by series resistance (R101 on the RFID board). */
#define RFID_SPI_SLOW_EDGES         1
#define RFID_SPI_DRIVE_SEL          CY_GPIO_DRIVE_1_2
#define RFID_BITBANG_SPI_FREQ_HZ    1000000u    /* Bit-bang backend rate (rev A chain A2) */
#define RFID_I2C_FREQ_HZ            100000u     /* TCA9534A expanders                 */

/*
 * The I2C pull-ups (R209/R210 per breakout on rev B, R503/R504 area on the
 * RFID boards) are DNP. When 1, the MCU's internal ~5.6k pull-ups are enabled on every
 * I2C pin (drive mode CY_GPIO_DM_PULLUP: resistive high, strong low). Set to 0
 * once external pull-ups (2.2k-4.7k to 3V3) are fitted.
 */
#define RFID_I2C_INTERNAL_PULLUPS   1

/*
 * Rev A of this board had SCL on breakout pin 9 and SDA on pin 10, the
 * reverse of the RFID board's J601; that needed a bit-banged I2C master with
 * the pins exchanged (set this to 1). Rev B puts SDA_R on pin 9 and SCL_R on
 * pin 10, matching the RFID boards, so the SCB I2C blocks are used.
 */
#define RFID_I2C_SDA_SCL_SWAPPED    0

#define RFID_SPI_IRQ_PRIORITY       5           /* SCB "transfer done" for RFID buses */
#define CHAIN_IRQ_PRIORITY          6           /* Breakout IRQ lines       */

/*****************************************************************************/
/* RFID board (per-board strapping conventions)                              */
/*****************************************************************************/
/*
 * Each RFID board carries two TCA9534A expanders (base address 0x38) whose
 * A2..A0 are set by R500-R502. With four boards sharing one chain I2C bus all
 * eight addresses are used. Convention (must match how the boards are
 * strapped):
 *     RFID-controller expander ("R"):  0x38 + 2*slot
 *     LED expander             ("L"):  0x38 + 2*slot + 1
 * where slot = which chip select (CS0..CS3) the board's R600-R603 selects.
 * Some boards were built with TCA9534 instead: the same part at base address
 * 0x20 (same A2..A0, same registers). rfid_board.c tries the 0x38 address of
 * each expander first, then the 0x20 one.
 */
#define TCA9534A_BASE_ADDR          0x38u
#define TCA9534_BASE_ADDR           0x20u
#define RFID_CTRL_EXP_ADDR(slot)    (uint8_t)(TCA9534A_BASE_ADDR + 2u * (slot))
#define RFID_LED_EXP_ADDR(slot)     (uint8_t)(TCA9534A_BASE_ADDR + 2u * (slot) + 1u)

/* ST25R100 RESET pin polarity (driven by RFID-controller expander P2).
 * The chip is held in reset while RESET is high. */
#define RFID_RESET_ACTIVE_HIGH      1
#define RFID_RESET_PULSE_MS         2
#define RFID_BOOT_MS                5

/*****************************************************************************/
/* Scanning                                                                  */
/*****************************************************************************/
/*
 * Antenna switching interlock (enforced in rfid_board.c). Every change of the
 * demux select lines S0/S1 follows exactly:
 *
 *     RF field off  ->  wait ANT_SWITCH_FIELD_OFF_MS  ->  write S0/S1
 *                   ->  wait ANT_SWITCH_SETTLE_MS     ->  RF field on
 *
 * so the ST25R100 is never transmitting while the multiplexer / grounding
 * FETs on any antenna are changing state. The field-off state is confirmed by
 * reading back the Operation register before S0/S1 are touched.
 * Starting values; expected to be reduced after board bring-up.
 */
#define ANT_SWITCH_FIELD_OFF_MS     2   /* Field off -> select lines change (10 at bring-up) */
#define ANT_SWITCH_SETTLE_MS        2   /* Select lines change -> field on (10 at bring-up)  */
#define ANT_SWITCH_MAX_MS           1000  /* Bring-up console upper limit      */

#define SCAN_GUARD_TIME_MS          5   /* Field on before WUPA (ISO 14443 >= 5 ms)  */
#define SCAN_SWEEP_IDLE_MS          2   /* Pause between full sweeps of a chain (10 at bring-up) */
#define SCAN_ABSENT_RETRY_MS        5000  /* Re-probe boards that did not answer     */
#define SCAN_FAULT_RETRY_MS         30000 /* Re-init a reader after a current limit  */

/*****************************************************************************/
/* Game logic                                                                */
/*****************************************************************************/
#define GAME_DEBOUNCE_READS         2     /* Consecutive identical reads to accept an */
                                          /* empty square (a tag read counts at once)  */
#define GAME_STABLE_MS_DEFAULT      400   /* Board unchanged this long -> evaluate    */
#define GAME_REMOVAL_MS_DEFAULT     3000  /* Removal-only diff reported after this    */
#define GAME_TICK_MS                50
/* The chain IRQ lines (the expanders' wired /INT) as interrupts. 0 (default since
 * 2026-12-05): not used, the reader wait polls its IRQ registers every tick anyway
 * (st25r100_irq_wait waits at most 1 tick, so the line only saved up to 1 ms). On the
 * first full-board run the lines fired continuously: a GPIO port 9 interrupt storm
 * that starved the scheduler, so no task ever ran (no host link, no scanning). */
#define CHAIN_IRQ_ENABLE            0
#define GAME_LEDS_IDLE_MS           3000  /* No LED command from the host this long:  */
                                          /* each square shows green while it reads a */
                                          /* tag (stand-alone check of the boards)     */
#define GAME_MAX_TAGS               48    /* UID -> piece bindings                    */

/*****************************************************************************/
/* Tasks: priorities (configMAX_PRIORITIES = 7) and stacks (words)           */
/*****************************************************************************/
#define TASK_HOST_PRIORITY          (tskIDLE_PRIORITY + 5)
#define TASK_CHAIN_PRIORITY         (tskIDLE_PRIORITY + 3)
#define TASK_GAME_PRIORITY          (tskIDLE_PRIORITY + 2)

#define TASK_HOST_STACK             (configMINIMAL_STACK_SIZE * 4)
#define TASK_CHAIN_STACK            (configMINIMAL_STACK_SIZE * 6)
#define TASK_GAME_STACK             (configMINIMAL_STACK_SIZE * 6)

/*****************************************************************************/
/* Queues                                                                    */
/*****************************************************************************/
#define GAME_QUEUE_LEN              48
#define HOST_TX_QUEUE_LEN           16

#endif /* APP_CONFIG_H */

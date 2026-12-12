/*
 * ctl_logic.h - what the sensor control board does, independent of the PSoC 6.
 *
 * The board's behaviour and its serial protocol
 * (../demo_phase2_RPI5/visual_lab/board_io/PROTOCOL.txt, protocol 2):
 *   - turning the dial changes a 0-9999 number on the four 7-segment displays,
 *     one step per detent, wrapping; quadrature decoded from interrupts on A and B;
 *     "SEG <text>" shows text there instead, until the next "V n";
 *   - the dial's push switch is only reported; the Pi answers "P 1"/"P 0" and
 *     D510 is lit while the show plays;
 *   - SW400 / SW900 light D401 / D900 while held, until the Pi takes the three
 *     lamps over with "LAMP <mask>";
 *   - it bridges the Pi and the chessboard control board (cb_link.c, over SPI):
 *     "CB <type> <payload>" goes to the chessboard, its messages come back as @CB;
 *   - "TONE <hz> <ms> [<vol>]" sounds the speaker (plat_tone), "TONE OFF" silences
 *     it; each is answered "@TONE", which tells the Pi this firmware has the speaker;
 *   - every input edge, I2C write, LED and display change, a heartbeat and HELLO
 *     are reported; "?", "P n", "V n", "SEG", "LAMP", "CB" and "TONE" come in;
 *     anything else is ignored.
 *
 * Two contexts use this module. The GPIO interrupts call ctl_isr_encoder() and
 * ctl_isr_buttons(): short, they decode the encoder and queue timestamped
 * events. Everything else (debouncing, I2C, formatting, the UART, the SPI link)
 * runs in the main loop, ctl_poll(). The interrupts never wait for the UART: their
 * events go through a queue, and when the UART falls behind @ENC lines are
 * dropped first; @DET, @BTN, @I2C, @DIG and @CB lines are never dropped (a @CB
 * line that finds the queue full waits: the chessboard repeats its message).
 *
 * The platform (hw_psoc6.c on the board, the fakes in test/host_test.c on a
 * development machine) provides the plat_* functions below.
 */
#ifndef CTL_LOGIC_H
#define CTL_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

#define CTL_FIRMWARE "ece453-ctl"
#define CTL_PROTOCOL 2
#define CTL_LINE_MAX 160u             /* bytes per line, newline included */

/* ---- the board (sensor control board; see PROTOCOL.txt "HARDWARE") ---------- */
#define CTL_ADDR_CTRL 0x20u           /* TCA9534 U700: the LEDs */
#define CTL_ADDR_DIGIT0 0x24u         /* TCA9534 U800-U803 at 0x24-0x27: DS800-DS803 */
#define CTL_EXPANDERS_EXPECTED 0xF1u  /* bit n = an expander at 0x20+n */
#define CTL_TCA_REG_INPUT 0u
#define CTL_TCA_REG_OUTPUT 1u
#define CTL_TCA_REG_CONFIG 3u         /* 1 = input */
/* U700 outputs, active high: P7 -> D401, P6 -> D900, P5 -> D510. The other pins
 * (P0/P1 drive D512/D511 by the dial, unused here) stay inputs: off. */
#define CTL_U700_D401 0x80u
#define CTL_U700_D900 0x40u
#define CTL_U700_D510 0x20u
#define CTL_U700_CONFIG 0x1Fu

/* Which display each expander drives, left to right on the board: DS800 (0x24) is
 * the leftmost and shows the thousands. From the PCB: DS800 sits at x 47 mm,
 * DS803 at x 85.5 mm, all upright (pins 1-5 at the bottom). The address of each
 * of U800-U803 is set by fitted resistors and is the earlier demo's assumption:
 * if the digits come out in the wrong order, change only this table. */
#define CTL_DISPLAY_ADDRS { 0x24u, 0x25u, 0x26u, 0x27u }   /* thousands, hundreds, tens, units */

/* Encoder direction: +1 means "A leads B" (A changes first: 11 -> 01 -> 00 -> 10 -> 11
 * in A<<1|B) is clockwise, the usual reading of the Bourns PEC11R output table and
 * the earlier demo's sign. Not yet seen on the board: if turning clockwise counts
 * down, set -1. */
#ifndef CTL_ENCODER_CW_SIGN
#define CTL_ENCODER_CW_SIGN (+1)
#endif

/* ---- timing (microseconds unless named otherwise) ---------------------------- */
#define CTL_HEARTBEAT_US        500000u
#define CTL_DEBOUNCE_QUIET_US    10000u  /* a switch is settled after 10 ms without edges */
#define CTL_DEBOUNCE_MAX_US     100000u  /* ...or after 100 ms of continuous chatter */
#define CTL_ENC_REANCHOR_US    1000000u  /* this long without an edge, the dial is at rest */
#define CTL_DISPLAY_MIN_US       20000u  /* display refreshes at most every 20 ms... */
#define CTL_DISPLAY_SLOW_US     100000u  /* ...or 100 ms while the UART is behind */
#define CTL_RETRY_FIRST_US      200000u  /* a failed expander write is retried after 200 ms, */
#define CTL_RETRY_MAX_US      10000000u  /* doubling up to 10 s */
#define CTL_REPROBE_US        10000000u  /* a missing expander is probed again every 10 s */
#define CTL_ERR_REPEAT_US      1000000u  /* repeated counters (dropped lines...) at most every 1 s */

/* ---- queues ------------------------------------------------------------------ */
#define CTL_EVQ_SIZE 512u               /* interrupt -> main loop events (power of two) */
#define CTL_TXQ_SIZE 8192u              /* lines waiting for the UART (power of two) */
#define CTL_TX_ENC_LIMIT 512u           /* @ENC lines are dropped while this much waits */
#define CTL_TX_BEHIND 1024u             /* above this the display refresh slows down */

/* ---- inputs ------------------------------------------------------------------ */
enum { CTL_BTN_DIAL = 0, CTL_BTN_S400 = 1, CTL_BTN_S900 = 2, CTL_BUTTONS = 3 };
/* plat_read_inputs() bits: the raw pin levels, 1 = high. All are active low. */
#define CTL_IN_DIAL 0x01u   /* SW500.State, P10.6 */
#define CTL_IN_S400 0x02u   /* SW400.State, P10.5 */
#define CTL_IN_S900 0x04u   /* SW900.State, P10.2 */
#define CTL_IN_A    0x08u   /* S500.A, P12.6 */
#define CTL_IN_B    0x10u   /* S500.B, P12.7 */

/* ---- provided by the platform ------------------------------------------------ */
typedef enum { PLAT_I2C_ACK = 0, PLAT_I2C_NAK = 1, PLAT_I2C_BUS_ERROR = 2 } plat_i2c_result_t;
uint32_t plat_now_us(void);                 /* free-running 32-bit microsecond clock */
uint32_t plat_read_inputs(void);            /* CTL_IN_* levels, read now */
/* One write transaction: START, address+W, the bytes, STOP. *t_start = the clock
 * when it began, *dur_us = time on the bus. On a bus error the platform has
 * already reset its I2C block (and freed the bus where it could). */
plat_i2c_result_t plat_i2c_write(uint8_t addr, const uint8_t *bytes, uint32_t n,
                                 uint32_t *t_start, uint32_t *dur_us);
uint32_t plat_uart_tx_room(void);           /* bytes the UART can take right now */
void plat_uart_tx_byte(uint8_t byte);
int plat_uart_rx_byte(void);                /* next received byte, or -1 */
uint32_t plat_irq_save(void);               /* mask the GPIO interrupts; returns the old state */
void plat_irq_restore(uint32_t state);
/* One exchange with the chessboard: n bytes out of tx, and its answer (n bytes,
 * 0 where nothing arrived) into rx. On the board a UART in software, 115200 8N1:
 * blocks about 16 ms for 80-byte frames (hw_psoc6.c). */
void plat_cb_exchange(const uint8_t *tx, uint8_t *rx, uint32_t n);
/* The speaker (P9.6, the CTDAC, AC coupled through C600 into the TAS5441 amplifier U600):
 * a sine of hz for ms at vol percent of the amplifier's range, replacing any tone sounding
 * (its phase carries on, so notes join without a click). It ends by itself after ms, at the
 * wave's next zero crossing, and the DAC rests at mid-scale. hz, ms or vol 0: silence now.
 * The caller keeps to the CTL_TONE_* limits below. */
void plat_tone(uint32_t hz, uint32_t ms, uint32_t vol);

/* ---- "TONE <hz> <ms> [<vol>]" (protocol 2; PROTOCOL.txt) ------------------------ */
#define CTL_TONE_HZ_MIN 20u
#define CTL_TONE_HZ_MAX 20000u
#define CTL_TONE_MS_MAX 10000u
#define CTL_TONE_VOL_DEFAULT 75u      /* the teammate's audio firmware's default amplitude */
#define CTL_TONE_VOL_MAX 100u         /* 100: +-25 % of the DAC's range, the most the amplifier takes */

/* ---- called by the platform ---------------------------------------------------- */
/* Interrupt context (both GPIO interrupts at the same priority, or with the
 * other masked): */
void ctl_isr_encoder(uint32_t t_us, uint32_t ab);         /* ab = A<<1|B after an edge */
void ctl_isr_buttons(uint32_t t_us, uint32_t btn_mask);   /* bit CTL_BTN_* had an edge */
/* Main context: */
void ctl_boot(uint32_t bus_problem_clocks, int bus_state);  /* after the I2C bus recovery (below) */
void ctl_poll(void);                                         /* the main loop, forever */
void ctl_report_error(const char *text);                     /* an @ERR line now */

/* plat-side bus recovery result, passed to ctl_boot(): */
enum { CTL_BUS_OK = 0, CTL_BUS_FREED = 1, CTL_BUS_SDA_STUCK = 2, CTL_BUS_SCL_STUCK = 3 };

/* ---- exposed for the host tests -------------------------------------------- */
uint32_t ctl_value(void);
uint32_t ctl_leds(void);                    /* LED bits driven (PROTOCOL.txt masks) */
uint32_t ctl_buttons(void);                 /* debounced, 1 = held */
uint32_t ctl_found(void);                   /* expanders that answered */
uint32_t ctl_enc_dropped(void);             /* @ENC lines not sent (UART behind) */
uint32_t ctl_tx_used(void);                 /* bytes waiting for the UART */
uint8_t ctl_glyph(uint32_t digit);          /* lit segments (bit 0 A .. bit 6 G) of 0-9 */
/* Formatting, exposed so the tests can check exact lines: append to buf (size
 * CTL_LINE_MAX + 1), returns the new length; never writes past the limit. */
uint32_t ctl_fmt_u32(char *buf, uint32_t len, uint32_t v);
uint32_t ctl_fmt_hex8(char *buf, uint32_t len, uint32_t v);
uint32_t ctl_fmt_str(char *buf, uint32_t len, const char *s);
/* Parse one received line (no newline). Returns 1 if it was a command. */
int ctl_handle_command(const char *line, uint32_t len);

#endif /* CTL_LOGIC_H */

/*
 * host_test.c - the control board logic (source/ctl_logic.c, source/cb_link.c) on
 * a development machine, against a fake board: five TCA9534 models on the I2C bus,
 * a UART that moves 11.5 bytes per millisecond (115200 baud), switches and an
 * encoder whose edges arrive as the GPIO interrupts would deliver them, and an SPI
 * port that is either unplugged or wired to a simulated chessboard control board
 * (test/sim_chessboard.c, which mirrors the chessboard firmware's link rules).
 * Time is simulated and starts near the 32-bit wrap.
 * Run: make host-test (in control_board_fw/).
 */
#include "ctl_logic.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cb_link.h"
#include "packet_protocol.h"
#include "sim_chessboard.h"

/* ======================================================================== */
/* The fake board                                                            */
/* ======================================================================== */
static uint32_t now_us;
static uint32_t pins = CTL_IN_DIAL | CTL_IN_S400 | CTL_IN_S900 | CTL_IN_A | CTL_IN_B;  /* idle: all high */
static int irq_masked;

typedef struct {
    int present;
    uint8_t output, config;    /* power-on: 0xFF, 0xFF */
    int nak_next;              /* NAK this many coming transactions */
    int bus_error_next;
    uint8_t ptr;
} tca_t;
static tca_t tca[8];           /* 0x20 + n */
static uint32_t i2c_transactions;
/* every pin level the expanders ever drove: a lit LED or segment before its time shows here */
static int ctrl_led_driven_high_while_unwanted, digit_driven_other_than;
static uint8_t digit_allowed_out = 0xC0u;   /* the boot pattern: "0" */
static int checking_boot_flash;

static char tx[1u << 22];
static size_t tx_len;
static uint32_t uart_credit_t;          /* time up to which the UART has drained */
static uint32_t uart_stall_until;       /* until then nothing leaves the UART */
static const char *rx_feed;             /* bytes the Pi sends */
static size_t rx_pos;
static int rx_error_at = -1;            /* make byte index N a receive error */

static int chessboard_on;               /* the simulated chessboard is on the SPI cable */
#define XLOG 4096u
static pkt_frame_t xlog_out[XLOG], xlog_in[XLOG];   /* the last exchanges: what the board sent, what it got */
static uint32_t xlog_n;
static uint32_t spi_last_t, spi_min_gap = 0xFFFFFFFFu;

uint32_t plat_now_us(void) { return now_us; }
uint32_t plat_read_inputs(void) { return pins; }
uint32_t plat_irq_save(void) { int old = irq_masked; irq_masked = 1; return (uint32_t)old; }
void plat_irq_restore(uint32_t s) { irq_masked = (int)s; }

static void advance(uint32_t us) { now_us += us; }

plat_i2c_result_t plat_i2c_write(uint8_t addr, const uint8_t *bytes, uint32_t n, uint32_t *t_start, uint32_t *dur_us)
{
    *t_start = now_us;
    i2c_transactions++;
    tca_t *d = (addr >= 0x20u && addr <= 0x27u) ? &tca[addr - 0x20u] : NULL;
    plat_i2c_result_t r = PLAT_I2C_ACK;
    uint32_t bytes_on_bus = 1u + n;
    if (d == NULL || !d->present) { r = PLAT_I2C_NAK; bytes_on_bus = 1u; }
    else if (d->bus_error_next > 0) { d->bus_error_next--; r = PLAT_I2C_BUS_ERROR; }
    else if (d->nak_next > 0) { d->nak_next--; r = PLAT_I2C_NAK; bytes_on_bus = 2u; }
    else {
        if (n >= 1u) d->ptr = bytes[0];
        if (n >= 2u) {
            if (d->ptr == CTL_TCA_REG_OUTPUT) d->output = bytes[1];
            else if (d->ptr == CTL_TCA_REG_CONFIG) d->config = bytes[1];
        }
        /* what the pins drive now: outputs where config bit is 0 */
        if (checking_boot_flash) {
            uint8_t driven = (uint8_t)~d->config;
            if (addr == 0x20u && (d->output & driven & 0xE0u) != 0u) ctrl_led_driven_high_while_unwanted++;
            if (addr >= 0x24u && driven != 0u && (d->output | (uint8_t)~driven) != (digit_allowed_out | (uint8_t)~driven))
                digit_driven_other_than++;
        }
    }
    uint32_t dur = 10u + bytes_on_bus * 92u;    /* about 100 kHz */
    advance(dur);
    *dur_us = dur;
    return r;
}

uint32_t plat_uart_tx_room(void)
{
    if ((int32_t)(uart_stall_until - now_us) > 0) {   /* stalled: a caller waiting for room waits */
        advance(87u);
        uart_credit_t = now_us;
        return 0u;
    }
    /* 115200 baud: 87 us a byte. A caller waiting for room spends that time. */
    if ((int32_t)(now_us - uart_credit_t) < 87) advance(87u);
    uint32_t room = (now_us - uart_credit_t) / 87u;
    return room > 128u ? 128u : room;
}

void plat_uart_tx_byte(uint8_t b)
{
    if (tx_len + 1u < sizeof tx) tx[tx_len++] = (char)b;
    tx[tx_len] = '\0';
    uart_credit_t += 87u;
    if ((int32_t)(now_us - uart_credit_t) > 128 * 87) uart_credit_t = now_us - 128u * 87u;
}

int plat_uart_rx_byte(void)
{
    if (rx_feed == NULL || rx_feed[rx_pos] == '\0') return -1;
    if ((int)rx_pos == rx_error_at) { rx_error_at = -1; rx_pos++; return -2; }
    return (unsigned char)rx_feed[rx_pos++];
}

/* The chessboard link: the simulated chessboard when plugged in, else nothing answers (0xFF).
 * On the board an exchange blocks the main loop: 80 bytes out and 80 back at 115200 8N1
 * (13.9 ms) plus the chessboard's answer delay, or the 8 ms answer timeout when nothing
 * answers; LINK_EXCHANGE_US charges that to the fake clock. The simulated chessboard
 * answers with the frame it had ready before this one (as the old SPI link did); the
 * real one answers after reading the host's frame, which only delivers sooner. */
#define LINK_EXCHANGE_US 15000u
void plat_cb_exchange(const uint8_t *out, uint8_t *in, uint32_t n)
{
    if (xlog_n > 0u && now_us - spi_last_t < spi_min_gap) spi_min_gap = now_us - spi_last_t;
    spi_last_t = now_us;
    if (chessboard_on && n == PKT_FRAME_LEN) sim_cb_transfer(out, in);
    else memset(in, 0xFF, n);
    memcpy(&xlog_out[xlog_n % XLOG], out, PKT_FRAME_LEN);
    memcpy(&xlog_in[xlog_n % XLOG], in, PKT_FRAME_LEN);
    xlog_n++;
    advance(LINK_EXCHANGE_US);
}

/* The speaker: the last plat_tone call and how many came. */
static uint32_t tone_hz, tone_ms, tone_vol, tone_calls;
void plat_tone(uint32_t hz, uint32_t ms, uint32_t vol)
{
    tone_hz = hz;
    tone_ms = ms;
    tone_vol = vol;
    tone_calls++;
}

/* ======================================================================== */
/* Test helpers                                                              */
/* ======================================================================== */
static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void poll_for(uint32_t us)
{
    uint32_t end = now_us + us;
    while ((int32_t)(end - now_us) > 0) {
        ctl_poll();
        advance(50u);
    }
}

/* Run until the board has sent everything (as fast as its UART goes), then 50 ms more. */
static void settle(void)
{
    poll_for(50000u);
    for (int i = 0; i < 2000 && ctl_tx_used() > 0u; i++) poll_for(10000u);
    poll_for(50000u);
}

static size_t mark(void) { return tx_len; }

/* The lines since `from` that start with `prefix` */
static int count(size_t from, const char *prefix)
{
    int n = 0;
    size_t plen = strlen(prefix);
    for (const char *p = tx + from; *p != '\0';) {
        const char *e = strchr(p, '\n');
        if (e == NULL) break;
        if ((size_t)(e - p) >= plen && strncmp(p, prefix, plen) == 0) n++;
        p = e + 1;
    }
    return n;
}

/* The k-th (0-based) line since `from` that starts with `prefix`, without its newline */
static const char *nth(size_t from, const char *prefix, int k)
{
    static char line[256];
    size_t plen = strlen(prefix);
    for (const char *p = tx + from; *p != '\0';) {
        const char *e = strchr(p, '\n');
        if (e == NULL) break;
        if ((size_t)(e - p) >= plen && strncmp(p, prefix, plen) == 0 && k-- == 0) {
            size_t n = (size_t)(e - p) < sizeof line - 1u ? (size_t)(e - p) : sizeof line - 1u;
            memcpy(line, p, n);
            line[n] = '\0';
            return line;
        }
        p = e + 1;
    }
    return "";
}

/* The line without its timestamp field (the second field), for exact comparisons */
static const char *untimed(const char *line)
{
    static char out[256];
    const char *sp1 = strchr(line, ' ');
    if (sp1 == NULL) { snprintf(out, sizeof out, "%s", line); return out; }
    const char *sp2 = strchr(sp1 + 1, ' ');
    snprintf(out, sizeof out, "%.*s%s", (int)(sp1 - line), line, sp2 != NULL ? sp2 : "");
    return out;
}

static uint32_t field_u32(const char *line, int field)
{
    const char *p = line;
    for (int i = 0; i < field && p != NULL; i++) { p = strchr(p, ' '); if (p != NULL) p++; }
    return p != NULL ? (uint32_t)strtoul(p, NULL, 10) : 0xFFFFFFFFu;
}

static void send(const char *s)
{
    static char line[4096];             /* a copy: the caller's buffer may be gone by the next poll */
    snprintf(line, sizeof line, "%s", s);
    rx_feed = line;
    rx_pos = 0;
    poll_for(1000u);
}

/* ---- the encoder, as its interrupt delivers it ---- */
static uint32_t ab_now(void) { return ((pins & CTL_IN_A) ? 2u : 0u) | ((pins & CTL_IN_B) ? 1u : 0u); }
static void set_ab(uint32_t ab)
{
    pins = (pins & ~(CTL_IN_A | CTL_IN_B)) | ((ab & 2u) ? CTL_IN_A : 0u) | ((ab & 1u) ? CTL_IN_B : 0u);
    ctl_isr_encoder(now_us, ab);
}
/* "A leads B" (counts up): 11 -> 01 -> 00 -> 10 -> 11 */
static const uint32_t cw_order[4] = { 3u, 1u, 0u, 2u };
static int order_index(uint32_t ab) { for (int i = 0; i < 4; i++) if (cw_order[i] == ab) return i; return 0; }
/* One edge clockwise (dir +1) or counter-clockwise, with `bounces` extra
 * back-and-forth flips of the changing line, `gap` us apart. */
static void enc_edge(int dir, int bounces, uint32_t gap)
{
    int i = order_index(ab_now());
    uint32_t next = cw_order[(i + (dir > 0 ? 1 : 3)) & 3];
    uint32_t prev = ab_now();
    for (int b = 0; b < bounces; b++) {
        set_ab(next); advance(gap / 8u + 1u);
        set_ab(prev); advance(gap / 8u + 1u);
    }
    set_ab(next);
    advance(gap);
}
static void turn(int detents, int bounces, uint32_t gap, int poll_between)
{
    int dir = detents > 0 ? 1 : -1;
    for (int d = 0; d < abs(detents); d++)
        for (int e = 0; e < 4; e++) {
            enc_edge(dir, bounces, gap);
            if (poll_between) ctl_poll();
        }
}

/* ---- the switches ---- */
static const uint32_t btn_pin[3] = { CTL_IN_DIAL, CTL_IN_S400, CTL_IN_S900 };
static void btn_set(int b, int pressed, int bounces)
{
    for (int i = 0; i < bounces; i++) {
        pins ^= btn_pin[b];
        ctl_isr_buttons(now_us, 1u << b);
        advance(300u);
        ctl_poll();
        pins ^= btn_pin[b];
        ctl_isr_buttons(now_us, 1u << b);
        advance(400u);
        ctl_poll();
    }
    if (pressed) pins &= ~btn_pin[b]; else pins |= btn_pin[b];
    ctl_isr_buttons(now_us, 1u << b);
}

static void check_all_lines(const char *when)
{
    int bad = 0, n = 0;
    for (const char *p = tx; *p != '\0';) {
        const char *e = strchr(p, '\n');
        if (e == NULL) { bad++; break; }
        size_t len = (size_t)(e - p) + 1u;
        if (len > CTL_LINE_MAX || (len > 1u && p[0] != '@')) bad++;
        for (const char *c = p; c < e; c++) if (*c < 32 || *c > 126) bad++;
        n++;
        p = e + 1;
    }
    CHECK(bad == 0, "%s: %d malformed lines of %d", when, bad, n);
}

/* ======================================================================== */
/* The tests                                                                 */
/* ======================================================================== */
static void boot_board(uint32_t found_mask)
{
    memset(tca, 0, sizeof tca);
    for (int i = 0; i < 8; i++) {
        tca[i].present = (found_mask >> i) & 1u;
        tca[i].output = 0xFFu;
        tca[i].config = 0xFFu;
    }
    checking_boot_flash = 1;
    ctl_boot(0u, CTL_BUS_OK);
    checking_boot_flash = 0;
}

static void test_boot(void)
{
    size_t m = mark();
    boot_board(0xF1u);
    settle();
    CHECK(count(m, "@I2C") == 8 + 2 + 8, "boot: %d I2C lines", count(m, "@I2C"));
    CHECK(strcmp(untimed(nth(m, "@I2C", 0)), "@I2C 20 W 00 A 194") == 0, "probe 20: %s", nth(m, "@I2C", 0));
    CHECK(strcmp(untimed(nth(m, "@I2C", 1)), "@I2C 21 W 00 N 102") == 0, "probe 21: %s", nth(m, "@I2C", 1));
    CHECK(strcmp(nth(m, "@HELLO", 0), "@HELLO ece453-ctl 2 F1 0") == 0, "hello: %s", nth(m, "@HELLO", 0));
    CHECK(strstr(tx + m, "@HELLO ece453-ctl 2 F1 0\n@CBLINK 0\n") != NULL, "@CBLINK 0 after the boot HELLO");
    CHECK(strcmp(untimed(nth(m, "@I2C", 8)), "@I2C 20 W 01 00 A 286") == 0, "prime 20: %s", nth(m, "@I2C", 8));
    CHECK(strcmp(untimed(nth(m, "@I2C", 9)), "@I2C 20 W 03 1F A 286") == 0, "config 20: %s", nth(m, "@I2C", 9));
    CHECK(strcmp(untimed(nth(m, "@I2C", 10)), "@I2C 24 W 01 C0 A 286") == 0, "prime 24: %s", nth(m, "@I2C", 10));
    CHECK(strcmp(untimed(nth(m, "@I2C", 11)), "@I2C 24 W 03 00 A 286") == 0, "config 24: %s", nth(m, "@I2C", 11));
    CHECK(strcmp(untimed(nth(m, "@LED", 0)), "@LED 00") == 0, "led: %s", nth(m, "@LED", 0));
    CHECK(strcmp(untimed(nth(m, "@DIG", 0)), "@DIG 0 3F 3F 3F 3F") == 0, "dig: %s", nth(m, "@DIG", 0));
    CHECK(count(m, "@ERR") == 0, "boot errors: %s", nth(m, "@ERR", 0));
    CHECK(tca[0].output == 0x00u && tca[0].config == 0x1Fu, "U700 regs %02X %02X", tca[0].output, tca[0].config);
    for (int i = 4; i < 8; i++)
        CHECK(tca[i].output == 0xC0u && tca[i].config == 0x00u, "U80%d regs %02X %02X", i - 4, tca[i].output, tca[i].config);
    CHECK(ctrl_led_driven_high_while_unwanted == 0 && digit_driven_other_than == 0, "power-on flash: %d %d",
          ctrl_led_driven_high_while_unwanted, digit_driven_other_than);
    CHECK(ctl_found() == 0xF1u, "found %02X", ctl_found());
    /* the order: probes, HELLO, then configuration */
    const char *hello = strstr(tx + m, "@HELLO");
    const char *cfg = strstr(tx + m, " 20 W 01 00");
    const char *probe27 = strstr(tx + m, " 27 W 00 ");
    CHECK(hello != NULL && cfg != NULL && probe27 != NULL && probe27 < hello && hello < cfg, "boot order");
}

static void test_heartbeat(void)
{
    size_t m = mark();
    poll_for(1600000u);
    int n = count(m, "@HB");
    CHECK(n == 3, "heartbeats in 1.6 s: %d", n);
    CHECK(strcmp(untimed(nth(m, "@HB", 0)), "@HB 0 00 00 3 18 0") == 0, "hb: %s", nth(m, "@HB", 0));
    uint32_t t0 = field_u32(nth(m, "@HB", 0), 1), t1 = field_u32(nth(m, "@HB", 1), 1);
    CHECK((uint32_t)(t1 - t0) >= 500000u && (uint32_t)(t1 - t0) < 500200u, "hb period %u", (unsigned)(t1 - t0));
}

static void test_one_detent(void)
{
    size_t m = mark();
    turn(+1, 0, 3000u, 1);
    settle();
    CHECK(count(m, "@ENC") == 4, "enc lines %d", count(m, "@ENC"));
    CHECK(strcmp(untimed(nth(m, "@ENC", 0)), "@ENC 1") == 0, "enc 0: %s", nth(m, "@ENC", 0));
    CHECK(strcmp(untimed(nth(m, "@ENC", 3)), "@ENC 3") == 0, "enc 3: %s", nth(m, "@ENC", 3));
    CHECK(count(m, "@DET") == 1 && strcmp(untimed(nth(m, "@DET", 0)), "@DET +1 1") == 0, "det: %s", nth(m, "@DET", 0));
    CHECK(field_u32(nth(m, "@DET", 0), 1) == field_u32(nth(m, "@ENC", 3), 1), "detent time = its last edge");
    CHECK(count(m, "@I2C") == 1 && strcmp(untimed(nth(m, "@I2C", 0)), "@I2C 27 W 01 F9 A 286") == 0, "i2c: %s", nth(m, "@I2C", 0));
    CHECK(strcmp(untimed(nth(m, "@DIG", 0)), "@DIG 1 3F 3F 3F 06") == 0, "dig: %s", nth(m, "@DIG", 0));
    /* order: ENC x4, DET, I2C, DIG */
    const char *det = strstr(tx + m, "@DET"), *i2c = strstr(tx + m, "@I2C"), *dig = strstr(tx + m, "@DIG");
    CHECK(det != NULL && i2c != NULL && dig != NULL && det < i2c && i2c < dig, "line order");
    CHECK(ctl_value() == 1u, "value %u", (unsigned)ctl_value());
}

static void test_reverse_and_wrap(void)
{
    size_t m = mark();
    turn(-1, 0, 3000u, 1);
    turn(-1, 0, 3000u, 1);
    settle();
    CHECK(count(m, "@DET") == 2, "dets %d", count(m, "@DET"));
    CHECK(strcmp(untimed(nth(m, "@DET", 0)), "@DET -1 0") == 0, "det: %s", nth(m, "@DET", 0));
    CHECK(strcmp(untimed(nth(m, "@DET", 1)), "@DET -1 9999") == 0, "wrap: %s", nth(m, "@DET", 1));
    CHECK(strcmp(untimed(nth(m, "@DIG", count(m, "@DIG") - 1)), "@DIG 9999 6F 6F 6F 6F") == 0, "dig 9999");
    CHECK(tca[4].output == (uint8_t)~0x6Fu && tca[7].output == (uint8_t)~0x6Fu, "9999 on the displays");
    turn(+1, 0, 3000u, 1);
    settle();
    CHECK(ctl_value() == 0u, "back to 0: %u", (unsigned)ctl_value());
}

static void test_bounce_and_half_turns(void)
{
    uint32_t v = ctl_value();
    size_t m = mark();
    turn(+3, 3, 2000u, 1);            /* every edge chatters 3 times */
    settle();
    CHECK(ctl_value() == (v + 3u) % 10000u, "bouncy turn: %u", (unsigned)ctl_value());
    CHECK(count(m, "@DET") == 3, "bouncy dets %d", count(m, "@DET"));
    /* two edges forward and back: no detent */
    m = mark();
    enc_edge(+1, 2, 2000u); ctl_poll();
    enc_edge(+1, 2, 2000u); ctl_poll();
    enc_edge(-1, 2, 2000u); ctl_poll();
    enc_edge(-1, 2, 2000u); ctl_poll();
    settle();
    CHECK(count(m, "@DET") == 0, "half turn gave %d detents", count(m, "@DET"));
    /* chatter around the detent where it stops: still one */
    m = mark();
    turn(+1, 0, 2000u, 1);
    enc_edge(-1, 0, 300u); ctl_poll();
    enc_edge(+1, 0, 300u); ctl_poll();
    enc_edge(-1, 0, 300u); ctl_poll();
    enc_edge(+1, 0, 300u); ctl_poll();
    settle();
    CHECK(count(m, "@DET") == 1, "stop chatter gave %d detents", count(m, "@DET"));
    /* and an immediate reversal counts at once */
    m = mark();
    turn(-1, 1, 2000u, 1);
    settle();
    CHECK(count(m, "@DET") == 1 && strncmp(untimed(nth(m, "@DET", 0)), "@DET -1", 7) == 0, "reversal");
    CHECK(ctl_value() == (v + 3u) % 10000u, "value after the walk %u", (unsigned)ctl_value());
}

static void test_missed_edge(void)
{
    uint32_t v = ctl_value();
    /* fast clockwise: one interrupt sees both lines change */
    turn(+1, 0, 800u, 1);
    enc_edge(+1, 0, 800u);
    {   /* skip the 2nd edge of this detent: jump two states at once */
        int i = order_index(ab_now());
        uint32_t two = cw_order[(i + 2) & 3];
        pins = (pins & ~(CTL_IN_A | CTL_IN_B)) | ((two & 2u) ? CTL_IN_A : 0u) | ((two & 1u) ? CTL_IN_B : 0u);
        ctl_isr_encoder(now_us, two);
        advance(800u);
    }
    enc_edge(+1, 0, 800u);
    turn(+1, 0, 800u, 1);
    settle();
    CHECK(ctl_value() == (v + 3u) % 10000u, "missed edge: %u, wanted %u", (unsigned)ctl_value(), (unsigned)((v + 3u) % 10000u));
}

static void test_fast_spin(void)
{
    set_ab(3u);
    settle();
    ctl_handle_command("V 0", 3u);
    settle();
    size_t m = mark();
    /* 300 detents, an edge every 400 us (3.1 turns a second), polled as the
     * main loop would be between interrupts */
    for (int d = 0; d < 300; d++)
        for (int e = 0; e < 4; e++) {
            enc_edge(+1, 0, 400u);
            ctl_poll();
        }
    settle();
    CHECK(ctl_value() == 300u, "fast spin value %u", (unsigned)ctl_value());
    CHECK(count(m, "@DET") == 300, "fast spin: %d DET lines (none may drop)", count(m, "@DET"));
    int digs = count(m, "@DIG");
    CHECK(digs > 5 && digs < 300, "display refreshes coalesced: %d", digs);
    CHECK(strcmp(untimed(nth(m, "@DIG", digs - 1)), "@DIG 300 3F 4F 3F 3F") == 0, "final display %s", nth(m, "@DIG", digs - 1));
    int encs = count(m, "@ENC");
    CHECK(encs < 1200 && ctl_enc_dropped() > 0u, "ENC lines dropped while behind: %d sent", encs);
    CHECK(count(m, "@ERR") >= 1 && strstr(tx + m, "ENC lines dropped") != NULL, "drop reported");
    /* I2C lines: every write reported, in order with DIG */
    CHECK((uint32_t)count(m, "@I2C") >= (uint32_t)digs, "i2c lines %d", count(m, "@I2C"));
    /* the display really shows 0300 */
    CHECK(tca[4].output == (uint8_t)~0x3Fu && tca[5].output == (uint8_t)~0x4Fu && tca[6].output == (uint8_t)~0x3Fu &&
          tca[7].output == (uint8_t)~0x3Fu, "0300 shown");
}

static void test_event_overflow(void)
{
    ctl_handle_command("V 0", 3u);
    settle();
    size_t m = mark();
    /* 200 detents of interrupts with no main loop at all (1000 events, queue 512):
     * @ENC events stop at 3/4, so every detent keeps its own time */
    uint32_t t0 = now_us;
    turn(+200, 0, 200u, 0);
    settle();
    poll_for(1100000u);              /* counter reports come at most once a second */
    CHECK(ctl_value() == 200u, "overflow value %u", (unsigned)ctl_value());
    CHECK(count(m, "@DET") == 200, "overflow DET lines %d", count(m, "@DET"));
    CHECK(field_u32(nth(m, "@DET", 199), 1) - t0 < 200u * 4u * 200u + 1000u, "last detent keeps its own time");
    CHECK(strstr(tx + m, "event queue full") == NULL, "detents lost");
    CHECK(strstr(tx + m, "ENC lines dropped") != NULL, "skipped edges reported");
    /* 300 more: now detents overflow too; the net count still arrives */
    m = mark();
    turn(+300, 0, 200u, 0);
    settle();
    poll_for(1100000u);
    CHECK(ctl_value() == 500u, "overflow value %u", (unsigned)ctl_value());
    CHECK(count(m, "@DET") == 300, "overflow DET lines %d", count(m, "@DET"));
    CHECK(strstr(tx + m, "event queue full") != NULL, "overflow reported");
}

static void test_reanchor(void)
{
    /* the dial is held half way through a detent, then let go back */
    ctl_handle_command("V 0", 3u);
    settle();
    enc_edge(+1, 0, 1000u); ctl_poll();
    enc_edge(+1, 0, 1000u); ctl_poll();
    poll_for(1500000u);            /* held there 1.5 s: it rests there now */
    size_t m = mark();
    enc_edge(-1, 0, 1000u); ctl_poll();
    enc_edge(-1, 0, 1000u); ctl_poll();
    poll_for(1500000u);            /* back on the real detent, at rest */
    turn(+1, 0, 2000u, 1);
    turn(-1, 0, 2000u, 1);
    settle();
    CHECK(count(m, "@DET") == 2, "after re-anchoring: %d detents", count(m, "@DET"));
    CHECK(ctl_value() == 0u, "value %u", (unsigned)ctl_value());
}

/* A random walk of the dial: it wanders back and forth edge by edge with random
 * contact bounce, sometimes fast, and every so often rests on a detent; at each rest
 * the number must equal the net detents turned. Deterministic (fixed seed). */
static uint32_t rng = 12345u;
static uint32_t rnd(uint32_t n) { rng = rng * 1103515245u + 12345u; return (rng >> 8) % n; }
static void test_random_walk(void)
{
    ctl_handle_command("V 5000", 6u);
    settle();
    int32_t pos = 0;                 /* edges from the start, on a detent */
    int mismatches = 0, rests = 0;
    for (int leg = 0; leg < 400; leg++) {
        int target = (int)rnd(9) - 4;                     /* -4..+4 detents from here */
        int32_t goal = pos + 4 * target;
        uint32_t gap = rnd(4) == 0 ? 300u : 1500u + rnd(4000u);
        while (pos != goal) {
            int dir = goal > pos ? 1 : -1;
            if (rnd(10) == 0) dir = -dir;                 /* a hesitation backwards */
            enc_edge(dir, (int)rnd(3), gap);
            pos += dir;
            ctl_poll();
        }
        poll_for(rnd(3) == 0 ? 1200000u : 30000u);        /* sometimes a long rest */
        rests++;
        uint32_t want = (uint32_t)((5000 + (pos / 4) % 10000 + 10000) % 10000);
        if (ctl_value() != want) mismatches++;
    }
    settle();
    CHECK(mismatches == 0, "random walk: %d of %d rests off (value %u, net detents %d)", mismatches, rests,
          (unsigned)ctl_value(), (int)(pos / 4));
    ctl_handle_command("V 0", 3u);
    settle();
}

static void test_buttons(void)
{
    size_t m = mark();
    uint32_t t_first = now_us;
    btn_set(CTL_BTN_S400, 1, 3);     /* press with chatter */
    poll_for(30000u);
    CHECK(count(m, "@BTN") == 1, "press lines %d", count(m, "@BTN"));
    CHECK(strcmp(untimed(nth(m, "@BTN", 0)), "@BTN S400 1") == 0, "btn: %s", nth(m, "@BTN", 0));
    CHECK(field_u32(nth(m, "@BTN", 0), 1) == t_first, "BTN time is the first edge: %u vs %u",
          (unsigned)field_u32(nth(m, "@BTN", 0), 1), (unsigned)t_first);
    CHECK(strcmp(untimed(nth(m, "@I2C", 0)), "@I2C 20 W 01 80 A 286") == 0, "led i2c: %s", nth(m, "@I2C", 0));
    CHECK(strcmp(untimed(nth(m, "@LED", 0)), "@LED 01") == 0, "led: %s", nth(m, "@LED", 0));
    CHECK(ctl_leds() == 1u && tca[0].output == 0x80u, "D401 lit");
    /* a release-press glitch shorter than the quiet time changes nothing */
    size_t g = mark();
    pins ^= CTL_IN_S400; ctl_isr_buttons(now_us, 2u); advance(2000u); ctl_poll();
    pins ^= CTL_IN_S400; ctl_isr_buttons(now_us, 2u);
    poll_for(30000u);
    CHECK(count(g, "@BTN") == 0, "glitch reported");
    /* S900 too, then both released */
    btn_set(CTL_BTN_S900, 1, 1);
    poll_for(30000u);
    CHECK(ctl_leds() == 3u && tca[0].output == 0xC0u, "both lit %u %02X", (unsigned)ctl_leds(), tca[0].output);
    btn_set(CTL_BTN_S400, 0, 2);
    poll_for(30000u);
    btn_set(CTL_BTN_S900, 0, 0);
    poll_for(30000u);
    settle();
    CHECK(count(m, "@BTN") == 4, "btn lines %d", count(m, "@BTN"));
    CHECK(ctl_leds() == 0u && tca[0].output == 0x00u, "all off");
    CHECK(strcmp(untimed(nth(m, "@LED", count(m, "@LED") - 1)), "@LED 00") == 0, "last led");
    /* the dial's switch only reports; the Pi plays */
    m = mark();
    btn_set(CTL_BTN_DIAL, 1, 2);
    poll_for(30000u);
    CHECK(strcmp(untimed(nth(m, "@BTN", 0)), "@BTN DIAL 1") == 0, "dial: %s", nth(m, "@BTN", 0));
    CHECK(count(m, "@I2C") == 0, "dial press wrote to I2C");
    send("P 1\r\n");
    CHECK(tca[0].output == 0x20u && ctl_leds() == 4u, "D510 lit: %02X", tca[0].output);
    CHECK(strcmp(untimed(nth(m, "@LED", 0)), "@LED 04") == 0, "led 04: %s", nth(m, "@LED", 0));
    btn_set(CTL_BTN_DIAL, 0, 2);
    poll_for(30000u);
    send("P 0\n");
    CHECK(tca[0].output == 0x00u && ctl_leds() == 0u, "D510 off");
    /* a press the interrupt never reported is still found (pin polling) */
    m = mark();
    pins &= ~CTL_IN_S900;
    poll_for(30000u);
    CHECK(count(m, "@BTN") == 1 && strcmp(untimed(nth(m, "@BTN", 0)), "@BTN S900 1") == 0, "polled press: %s",
          nth(m, "@BTN", 0));
    pins |= CTL_IN_S900;
    poll_for(30000u);
    settle();
}

static void test_commands(void)
{
    size_t m = mark();
    send("?\n");
    CHECK(count(m, "@HELLO") == 1, "hello on ?");
    send("V 1234\n");
    settle();
    CHECK(ctl_value() == 1234u, "V 1234: %u", (unsigned)ctl_value());
    CHECK(strcmp(untimed(nth(m, "@DIG", count(m, "@DIG") - 1)), "@DIG 1234 06 5B 4F 66") == 0, "dig 1234: %s",
          nth(m, "@DIG", count(m, "@DIG") - 1));
    CHECK(tca[4].output == (uint8_t)~0x06u && tca[5].output == (uint8_t)~0x5Bu && tca[6].output == (uint8_t)~0x4Fu &&
          tca[7].output == (uint8_t)~0x66u, "1234 shown");
    /* "V n" with n already shown writes nothing but still reports @DIG: the Pi that opened the port
     * after the board started learns the segments this way (integration, 2026-11-17) */
    size_t r = mark();
    send("V 1234\n");
    settle();
    CHECK(count(r, "@I2C") == 0, "V of the number shown wrote: %u", (unsigned)count(r, "@I2C"));
    CHECK(count(r, "@DIG") == 1 && strcmp(untimed(nth(r, "@DIG", 0)), "@DIG 1234 06 5B 4F 66") == 0,
          "V of the number shown reports @DIG once: %u %s", (unsigned)count(r, "@DIG"), nth(r, "@DIG", 0));
    r = mark();
    send("V 1235\n");
    settle();
    CHECK(count(r, "@I2C") == 1 && count(r, "@DIG") == 1, "V of a new number: one write, one @DIG (%u %u)",
          (unsigned)count(r, "@I2C"), (unsigned)count(r, "@DIG"));
    send("V 1234\n");
    settle();
    size_t n = mark();
    send("V 10000\nV 12a\nV\nV \nP 2\nP1\np 1\nAT\r\nATZ\r\n\x01\x02\xff garbage\n");
    send("V 99999999999999999999\n");
    char longline[300];
    memset(longline, 'V', sizeof longline - 2);
    longline[sizeof longline - 2] = '\n';
    longline[sizeof longline - 1] = '\0';
    send(longline);
    settle();
    CHECK(ctl_value() == 1234u && ctl_leds() == 0u, "noise changed state: %u %u", (unsigned)ctl_value(), (unsigned)ctl_leds());
    CHECK(count(n, "@HELLO") == 0 && count(n, "@DIG") == 0, "noise answered");
    send("  ?  \r\n");
    CHECK(count(n, "@HELLO") == 1, "trimmed ?");
    send("V 0042\n");
    settle();
    CHECK(ctl_value() == 42u, "V 0042: %u", (unsigned)ctl_value());
    /* a receive error inside a line drops that line only */
    rx_error_at = 2;
    send("V 7777\nV 5\n");
    settle();
    CHECK(ctl_value() == 5u, "rx error: %u", (unsigned)ctl_value());
    send("V 0\n");
    settle();
}

/* The review's findings, 2026-11-17 */
static void poll_coarse(uint32_t us)       /* a long idle, 10 ms a pass (any length) */
{
    for (uint32_t done = 0; done < us; done += 10000u) { ctl_poll(); advance(10000u); }
}

static void test_long_idle(void)
{
    boot_board(0xF1u);
    settle();
    turn(+1, 0, 2000u, 1);           /* a refresh, then 40 minutes of nothing */
    settle();
    poll_coarse(40u * 60u * 1000000u);
    size_t m = mark();
    turn(+1, 0, 2000u, 1);
    poll_for(30000u);
    settle();
    CHECK(count(m, "@DET") == 1 && count(m, "@DIG") == 1 && count(m, "@I2C") == 1,
          "after 40 min idle: %d DET, %d DIG, %d I2C", count(m, "@DET"), count(m, "@DIG"), count(m, "@I2C"));
    CHECK(tca[7].output == (uint8_t)~ctl_glyph(2u), "display shows 2 after the idle");
}

static void test_long_idle_report(void)
{
    /* the rate-limited counter report: one report, 40 minutes, another burst */
    boot_board(0xF1u);
    settle();
    size_t m = mark();
    turn(+60, 2, 150u, 0);           /* a burst the UART cannot carry whole */
    settle();
    poll_for(1100000u);
    CHECK(strstr(tx + m, "ENC lines dropped") != NULL, "first drop report");
    poll_coarse(40u * 60u * 1000000u);
    m = mark();
    turn(+60, 2, 150u, 0);
    settle();
    poll_for(1100000u);
    CHECK(strstr(tx + m, "ENC lines dropped") != NULL, "drop report after a long idle");
}

static void test_hold_mid_detent(void)
{
    boot_board(0xF1u);
    settle();
    uint32_t v = ctl_value();
    size_t m = mark();
    enc_edge(+1, 0, 2000u); ctl_poll();
    enc_edge(+1, 0, 2000u); ctl_poll();
    poll_for(1500000u);              /* held half way, 1.5 s */
    enc_edge(+1, 0, 2000u); ctl_poll();
    enc_edge(+1, 0, 2000u); ctl_poll();
    poll_for(1500000u);
    CHECK(count(m, "@DET") == 1 && ctl_value() == (v + 1u) % 10000u, "held mid-click: %d detents", count(m, "@DET"));
    m = mark();                      /* and both ways afterwards */
    turn(+1, 0, 2000u, 1);
    turn(-1, 0, 2000u, 1);
    settle();
    CHECK(count(m, "@DET") == 2 && ctl_value() == (v + 1u) % 10000u, "after the hold: %d", count(m, "@DET"));
}

static void test_double_step_first(void)
{
    set_ab(3u);
    boot_board(0xF1u);
    settle();
    uint32_t v = ctl_value();
    /* the first interrupt after boot sees both lines changed (11 -> 00) */
    pins = pins & ~(CTL_IN_A | CTL_IN_B);
    ctl_isr_encoder(now_us, 0u);
    advance(800u);
    enc_edge(+1, 0, 800u); ctl_poll();
    enc_edge(+1, 0, 800u); ctl_poll();
    settle();
    CHECK(ctl_value() == (v + 1u) % 10000u, "double step first: value %u, wanted %u", (unsigned)ctl_value(),
          (unsigned)((v + 1u) % 10000u));
}

static void test_wrong_rest_at_boot(void)
{
    /* booted while the dial was held half way (A/B 01); it then rests on 11 */
    pins = (pins & ~(CTL_IN_A | CTL_IN_B)) | CTL_IN_B;
    boot_board(0xF1u);
    settle();
    set_ab(3u); ctl_poll();
    poll_for(1500000u);              /* rest 1 at 11 */
    turn(+1, 0, 2000u, 1);
    poll_for(1500000u);              /* rest 2 at 11: learned */
    uint32_t v = ctl_value();
    size_t m = mark();
    turn(+1, 0, 2000u, 1);
    poll_for(1500000u);
    turn(-1, 0, 2000u, 1);
    poll_for(1500000u);
    turn(-1, 0, 2000u, 1);
    settle();
    CHECK(count(m, "@DET") == 3 && ctl_value() == (v + 9999u) % 10000u, "after learning the rest state: %d detents, %u",
          count(m, "@DET"), (unsigned)ctl_value());
}

static void test_missing_and_nak(void)
{
    /* reboot with U802 (0x26) missing */
    size_t m = mark();
    boot_board(0xB1u);
    settle();
    CHECK(strcmp(nth(m, "@HELLO", 0), "@HELLO ece453-ctl 2 B1 0") == 0, "hello: %s", nth(m, "@HELLO", 0));
    CHECK(strstr(tx + m, "expander 26 missing") != NULL, "missing reported");
    CHECK(strcmp(untimed(nth(m, "@DIG", 0)), "@DIG 0 3F 3F 00 3F") == 0, "dig: %s", nth(m, "@DIG", 0));
    size_t k = mark();
    send("V 1111\n");
    settle();
    CHECK(count(k, " 26 W") == 0, "wrote to a missing expander");
    CHECK(strcmp(untimed(nth(k, "@DIG", count(k, "@DIG") - 1)), "@DIG 1111 06 06 00 06") == 0, "dig");
    /* it answers later: probed within 10 s, configured, shown */
    tca[6].present = 1;
    poll_for(10500000u);
    settle();
    CHECK(strstr(tx + k, "expander 26 answered") != NULL, "answered");
    CHECK(tca[6].config == 0x00u && tca[6].output == (uint8_t)~0x06u, "26 configured: %02X %02X", tca[6].config, tca[6].output);
    send("?\n");
    CHECK(strstr(tx + k, "@HELLO ece453-ctl 2 F1 1111") != NULL, "hello F1");
    /* a NAK: reported, retried after 200 ms */
    k = mark();
    tca[0].nak_next = 1;
    send("P 1\n");
    settle();       /* the "?" answer's @CBDIAG line is still leaving the UART */
    CHECK(strstr(tx + k, " 20 W 01 20 N ") != NULL, "nak line");
    CHECK(strstr(tx + k, "expander 20 did not acknowledge") != NULL, "nak err");
    CHECK(ctl_leds() == 0u, "led claimed after NAK");
    poll_for(250000u);
    settle();
    CHECK(tca[0].output == 0x20u && tca[0].config == 0x1Fu && ctl_leds() == 4u, "retried: %02X", tca[0].output);
    /* a bus error */
    k = mark();
    tca[0].bus_error_next = 1;
    send("P 0\n");
    poll_for(250000u);
    settle();
    CHECK(strstr(tx + k, "i2c bus error at 20, bus reset") != NULL, "bus error reported");
    CHECK(tca[0].output == 0x00u && ctl_leds() == 0u, "recovered after bus error");
    /* heartbeat counts the failures */
    const char *hb = nth(k, "@HB", count(k, "@HB") - 1);
    CHECK(field_u32(hb, 7) >= 2u, "hb errors: %s", hb);
}

static void test_formatters(void)
{
    char b[CTL_LINE_MAX + 1];
    uint32_t n = ctl_fmt_u32(b, 0u, 4294967295u);
    CHECK(n == 10u && strcmp(b, "4294967295") == 0, "u32 max: %s", b);
    n = ctl_fmt_u32(b, 0u, 0u);
    CHECK(n == 1u && strcmp(b, "0") == 0, "u32 0");
    n = ctl_fmt_hex8(b, 0u, 0xA5u);
    CHECK(strcmp(b, "A5") == 0, "hex");
    n = 0;
    for (int i = 0; i < 20; i++) n = ctl_fmt_str(b, n, "abcdefgh");
    CHECK(n == CTL_LINE_MAX - 1u && strlen(b) == CTL_LINE_MAX - 1u, "capped at %u", (unsigned)n);
    for (uint32_t d = 0; d < 10u; d++) CHECK(ctl_glyph(d) != 0u, "glyph %u", (unsigned)d);
    CHECK(ctl_glyph(8u) == 0x7Fu && ctl_glyph(1u) == 0x06u && ctl_glyph(10u) == 0u, "glyphs");
    /* a long @ERR is cut to the line limit */
    char longtext[2u * CTL_LINE_MAX];
    memset(longtext, 'x', sizeof longtext - 1u);
    longtext[sizeof longtext - 1u] = '\0';
    size_t m = mark();
    ctl_report_error(longtext);
    settle();
    const char *e = nth(m, "@ERR", 0);
    CHECK(strlen(e) == CTL_LINE_MAX - 1u, "err length %zu", strlen(e));
}

/* ======================================================================== */
/* Protocol 2: the chessboard link, CB, SEG, LAMP                            */
/* ======================================================================== */
/* Bytes as hex, as the board prints them (a static buffer: use it at once) */
static const char *hex(const void *p, size_t n)
{
    static char out[2u * PKT_FRAME_LEN + 1u];
    for (size_t i = 0; i < n; i++) snprintf(out + 2u * i, 3u, "%02X", ((const uint8_t *)p)[i]);
    out[2u * n] = '\0';
    return out;
}

/* The @CB 80 line of an idle chessboard in this state (a static buffer) */
static const char *status_line(uint8_t flags, uint16_t state_seq, uint64_t occupancy, uint16_t boards)
{
    static char line[64];
    pkt_status_t s;
    memset(&s, 0, sizeof s);
    s.flags = flags;
    s.state_seq = state_seq;
    s.occupancy = occupancy;
    s.boards_present = boards;
    s.readers_ok = boards;
    snprintf(line, sizeof line, "@CB 80 %s", hex(&s, sizeof s));
    return line;
}

static void send_set_leds(uint64_t red, uint64_t green)
{
    pkt_set_leds_t p = { .red = red, .green = green };
    char cmd[64];
    snprintf(cmd, sizeof cmd, "CB 03 %s\n", hex(&p, sizeof p));
    send(cmd);
}

/* Command frames of this type the board sent since exchange `from`: how many, the
 * seq of the first, and whether all carried that seq. */
static int frames_out(uint32_t from, uint8_t type, uint8_t *seq, int *same)
{
    int n = 0;
    *same = 1;
    for (uint32_t i = from; i < xlog_n; i++) {
        const pkt_frame_t *f = &xlog_out[i % XLOG];
        if (f->type != type || f->seq == PKT_SEQ_NONE) continue;
        if (n++ == 0) *seq = f->seq;
        else if (f->seq != *seq) *same = 0;
    }
    return n;
}

/* packet.md section 4's example frames: bytes 0-15, zeros, then CRC bytes 78 and 79 */
static void check_example(const pkt_frame_t *f, const char *first16, uint8_t crc78, uint8_t crc79, const char *name)
{
    const uint8_t *b = (const uint8_t *)f;
    int zeros = 1;
    for (uint32_t i = 16u; i < 78u; i++) if (b[i] != 0u) zeros = 0;
    CHECK(strcmp(hex(b, 16u), first16) == 0 && zeros && b[78] == crc78 && b[79] == crc79, "%s: %s .. %02X %02X",
          name, hex(b, 16u), b[78], b[79]);
}

static void test_frames(void)
{
    CHECK(pkt_crc16((const uint8_t *)"123456789", 9u) == 0x29B1u, "CRC check value %04X",
          pkt_crc16((const uint8_t *)"123456789", 9u));
    static const uint8_t show_move[2] = { 12u, 28u }, calibrate = 0x03u;
    static const uint8_t move[8] = { 0x01u, 0x00u, 12u, 28u, 0u, 1u, 0u, 0xFFu };
    pkt_frame_t f;
    pkt_build(&f, PKT_SOF_HOST, PKT_CMD_NOP, 0u, 0u, NULL, 0u);
    check_example(&f, "A5010000000000000000000000000000", 0xE4u, 0xC2u, "NOP poll");
    pkt_build(&f, PKT_SOF_HOST, PKT_CMD_GET_INFO, 1u, 0u, NULL, 0u);
    check_example(&f, "A5010101000000000000000000000000", 0xA6u, 0xD0u, "GET_INFO");
    pkt_build(&f, PKT_SOF_HOST, PKT_CMD_SHOW_MOVE, 2u, 0u, show_move, 2u);
    check_example(&f, "A501040200020C1C0000000000000000", 0xDCu, 0x14u, "SHOW_MOVE e2-e4");
    pkt_build(&f, PKT_SOF_HOST, PKT_CMD_CALIBRATE, 3u, 0u, &calibrate, 1u);
    check_example(&f, "A5010603000103000000000000000000", 0x6Du, 0x43u, "CALIBRATE");
    pkt_build(&f, PKT_SOF_BOARD, PKT_EVT_MOVE, 1u, 3u, move, 8u);
    check_example(&f, "5A018301030801000C1C000100FF0000", 0xA3u, 0xD0u, "EVT_MOVE");
    CHECK(pkt_valid(&f, PKT_SOF_BOARD) && !pkt_valid(&f, PKT_SOF_HOST), "EVT_MOVE valid from the board only");
    /* the board's own first poll after boot, nobody on the cable */
    check_example(&xlog_out[0], "A5010000000000000000000000000000", 0xE4u, 0xC2u, "the board's first poll");
    cb_link_counts_t c = cb_link_counts();
    CHECK(c.valid == 0u && c.invalid > 0u && !cb_link_up(), "no chessboard: %u valid, %u invalid", (unsigned)c.valid,
          (unsigned)c.invalid);
}

static void test_chessboard_link(void)
{
    boot_board(0xF1u);
    settle();
    size_t m = mark();
    sim_cb_init();
    chessboard_on = 1;
    poll_for(100000u);
    settle();
    CHECK(count(m, "@CBLINK 1") == 1 && cb_link_up(), "link up: %d", count(m, "@CBLINK 1"));
    const char *idle = status_line(PKT_STATUS_SCANNING | PKT_STATUS_JUST_BOOTED, 0u, 0u, 0xFFFFu);
    CHECK(count(m, "@CB 80") == 1 && strcmp(nth(m, "@CB 80", 0), idle) == 0, "first STATUS: %s", nth(m, "@CB 80", 0));
    CHECK(strstr(tx + m, "@CBLINK 1\n@CB 80 ") != NULL, "@CBLINK 1 before the first STATUS");
    /* a change in "pending" alone is no news; a piece put down is */
    m = mark();
    sim_cb.extra_pending = 3u;
    poll_for(100000u);
    CHECK(count(m, "@CB ") == 0, "pending alone forwarded: %s", nth(m, "@CB ", 0));
    sim_cb.extra_pending = 0u;
    CHECK(sim_cb_control("put e4 P"), "put e4 P");
    poll_for(100000u);
    settle();
    char e4[64];
    snprintf(e4, sizeof e4, "%s", status_line(PKT_STATUS_SCANNING | PKT_STATUS_JUST_BOOTED, 0u, 1ull << 28, 0xFFFFu));
    CHECK(count(m, "@CB 80") == 1 && strcmp(nth(m, "@CB 80", 0), e4) == 0, "STATUS after e4: %s", nth(m, "@CB 80", 0));
    /* "?": @HELLO, @CBLINK, then the STATUS, unchanged as it is */
    m = mark();
    send("?\n");
    poll_for(50000u);
    settle();
    const char *h = strstr(tx + m, "@HELLO"), *l = strstr(tx + m, "@CBLINK 1"), *s = strstr(tx + m, "@CB 80 ");
    CHECK(h != NULL && l != NULL && s != NULL && h < l && l < s, "? answers @HELLO, @CBLINK 1, @CB 80");
    CHECK(count(m, "@CB 80") == 1 && strcmp(nth(m, "@CB 80", 0), e4) == 0, "STATUS after ?: %s", nth(m, "@CB 80", 0));
    CHECK(spi_min_gap >= CB_LINK_POLL_US, "exchanges only %u us apart", (unsigned)spi_min_gap);
    sim_cb_control("lift e4");
    poll_for(100000u);
    settle();
}

static void test_chessboard_commands(void)
{
    size_t m = mark();
    uint32_t x = xlog_n;
    uint8_t seq = 0;
    int same = 0;
    send("CB 01\n");                                    /* GET_INFO */
    poll_for(100000u);
    settle();
    int n = frames_out(x, PKT_CMD_GET_INFO, &seq, &same);
    CHECK(sim_cb.executed[PKT_CMD_GET_INFO] == 1u, "GET_INFO carried out %u times", (unsigned)sim_cb.executed[1]);
    /* its first seq follows the ack of the first valid frame (0 from a fresh chessboard); repeated
     * with that seq until the ack came back, then NOPs */
    CHECK(n >= 2 && same && seq == 1u, "GET_INFO sent %d times, seq %u, same %d", n, seq, same);
    CHECK(xlog_out[(xlog_n - 1u) % XLOG].type == PKT_CMD_NOP, "NOPs after the ack");
    CHECK(count(m, "@CB 81") == 1 && strncmp(nth(m, "@CB 81", 0), "@CB 81 0100010004040400", 23) == 0, "INFO: %s",
          nth(m, "@CB 81", 0));
    CHECK(count(m, "@CB 80") == 1 && strncmp(nth(m, "@CB 80", 0), "@CB 80 02", 9) == 0, "STATUS without JUST_BOOTED: %s",
          nth(m, "@CB 80", 0));
    /* a chessboard too busy to take it: the same frame every poll until it is taken, once */
    sim_cb.busy = true;
    cb_link_counts_t c0 = cb_link_counts();
    x = xlog_n;
    send("CB 05\n");
    poll_for(10u * CB_LINK_POLL_US);                   /* ten link cycles */
    uint32_t again = cb_link_counts().retransmits - c0.retransmits;
    CHECK(sim_cb.executed[PKT_CMD_CLEAR_LEDS] == 0u && again >= 8u, "busy: %u retransmits", (unsigned)again);
    sim_cb.busy = false;
    poll_for(50000u);
    settle();
    n = frames_out(x, PKT_CMD_CLEAR_LEDS, &seq, &same);
    CHECK(sim_cb.executed[PKT_CMD_CLEAR_LEDS] == 1u && same && seq == 2u, "CLEAR_LEDS: done %u times, %d frames, seq %u",
          (unsigned)sim_cb.executed[5], n, seq);
}

static void test_chessboard_messages(void)
{
    /* Twenty messages at once: the chessboard repeats each until acknowledged, the Pi gets each once, in order. */
    size_t m = mark();
    uint32_t x = xlog_n;
    for (uint8_t i = 0; i < 20u; i++) {
        pkt_square_event_t e = { .square = i, .kind = PKT_SQEVT_PLACED, .piece = PKT_PIECE_UNKNOWN, .reserved = 0u };
        (void)sim_cb_post(PKT_EVT_SQUARE, &e, sizeof e);
    }
    poll_for(60u * CB_LINK_POLL_US);                   /* two link cycles a message, with room to spare */
    settle();
    int ok = count(m, "@CB 86") == 20;
    for (int i = 0; ok && i < 20; i++) {
        char want[32];
        snprintf(want, sizeof want, "@CB 86 %02X010700", i);
        ok = strcmp(nth(m, "@CB 86", i), want) == 0;
    }
    CHECK(ok, "20 messages: %d lines, first %s", count(m, "@CB 86"), nth(m, "@CB 86", 0));
    int carried = 0;
    for (uint32_t i = x; i < xlog_n; i++) if (xlog_in[i % XLOG].type == PKT_EVT_SQUARE) carried++;
    CHECK(carried >= 40, "each message offered until acknowledged: %d frames", carried);

    /* Backpressure: the UART stalls 30 link cycles with its queue nearly full. BOARD_STATE's 142-byte line has no
     * room, so it is not acknowledged and the chessboard keeps offering it; it arrives once, afterwards. */
    settle();
    uart_stall_until = now_us + 30u * CB_LINK_POLL_US;
    while (CTL_TXQ_SIZE - ctl_tx_used() >= 142u) ctl_report_error("filling the transmit queue");
    m = mark();
    x = xlog_n;
    send("CB 02\n");
    poll_for(30u * CB_LINK_POLL_US);
    uint32_t stall_end = xlog_n;
    uint8_t s = 0;
    int offered = 0, acked = 0;
    for (uint32_t i = x; i < stall_end; i++) {
        if (xlog_in[i % XLOG].type == PKT_RSP_BOARD_STATE) { s = xlog_in[i % XLOG].seq; offered++; }
        if (offered > 0 && xlog_out[i % XLOG].ack == s) acked++;
    }
    CHECK(offered >= 20 && acked == 0, "UART stuck: offered %d times, acknowledged %d", offered, acked);
    poll_for(200000u);
    settle();
    for (uint32_t i = stall_end; i < xlog_n; i++) if (xlog_out[i % XLOG].ack == s) acked++;
    CHECK(acked > 0, "acknowledged once its line was queued");
    CHECK(count(m, "@CB 82") == 1 && strlen(nth(m, "@CB 82", 0)) == 141u, "BOARD_STATE: %d lines of %zu + 1 bytes",
          count(m, "@CB 82"), strlen(nth(m, "@CB 82", 0)));
}

static void test_chessboard_reboot(void)
{
    /* A fresh chessboard numbers its messages from 1. Its INFO (seq 1) is processed; it restarts and
     * offers a new seq 1. JUST_BOOTED in its STATUS must have reset our record, or the message would
     * look like a repeat: acknowledged, never printed. */
    sim_cb_init();
    poll_for(100000u);
    send("CB 01\n");
    poll_for(100000u);
    settle();
    CHECK(xlog_out[(xlog_n - 1u) % XLOG].ack == 1u, "INFO acknowledged: ack %u", xlog_out[(xlog_n - 1u) % XLOG].ack);
    size_t m = mark();
    sim_cb_reboot();
    poll_for(50000u);
    pkt_square_event_t e = { .square = 12u, .kind = PKT_SQEVT_REMOVED, .piece = 0u, .reserved = 0u };
    (void)sim_cb_post(PKT_EVT_SQUARE, &e, sizeof e);
    poll_for(100000u);
    settle();
    CHECK(count(m, "@CB 86") == 1 && strcmp(nth(m, "@CB 86", 0), "@CB 86 0C000000") == 0, "after its restart: %s",
          nth(m, "@CB 86", 0));
    CHECK(count(m, "@CBLINK") == 0, "a quick restart is no link drop");
}

static void test_chessboard_leds(void)
{
    /* While GET_BOARD waits for its ack: SET_LEDS A, CLEAR_LEDS, SET_LEDS B, SET_LEDS C. Only C goes
     * out, and after the CLEAR_LEDS: the newest picture wins. */
    uint32_t sets = sim_cb.executed[PKT_CMD_SET_LEDS], clears = sim_cb.executed[PKT_CMD_CLEAR_LEDS];
    sim_cb.busy = true;
    send("CB 02\n");
    poll_for(20000u);
    send_set_leds(1ull << 12, 1ull << 28);
    send("CB 05\n");
    send_set_leds(2u, 0u);
    send_set_leds(1ull << 52, 1ull << 36);
    sim_cb.busy = false;
    poll_for(200000u);
    settle();
    CHECK(sim_cb.executed[PKT_CMD_SET_LEDS] - sets == 1u && sim_cb.executed[PKT_CMD_CLEAR_LEDS] - clears == 1u,
          "%u SET_LEDS, %u CLEAR_LEDS", (unsigned)(sim_cb.executed[3] - sets), (unsigned)(sim_cb.executed[5] - clears));
    CHECK(sim_cb.red == 1ull << 52 && sim_cb.green == 1ull << 36, "LEDs %016llX %016llX",
          (unsigned long long)sim_cb.red, (unsigned long long)sim_cb.green);
    /* A full queue (8, the outstanding command included) refuses a new command with @ERR; a SET_LEDS
     * still takes the waiting one's place. */
    sim_cb.busy = true;
    size_t m = mark();
    send("CB 02\n");
    poll_for(20000u);
    for (int i = 0; i < 6; i++) send("CB 02\n");
    send_set_leds(1u, 0u);                              /* the 8th */
    send("CB 0A\n");                                    /* no room */
    send_set_leds(0u, 1u);                              /* replaces the 8th */
    uint32_t boards = sim_cb.executed[PKT_CMD_GET_BOARD];
    sim_cb.busy = false;
    poll_for(300000u);
    settle();
    CHECK(count(m, "@ERR") == 1 && strstr(nth(m, "@ERR", 0), "queue full") != NULL, "full queue: %s", nth(m, "@ERR", 0));
    CHECK(sim_cb.executed[PKT_CMD_GET_BOARD] - boards == 7u && sim_cb.executed[PKT_CMD_GET_DIAG] == 0u &&
          sim_cb.red == 0u && sim_cb.green == 1u, "after the full queue: %u GET_BOARD, LEDs %llX %llX",
          (unsigned)(sim_cb.executed[2] - boards), (unsigned long long)sim_cb.red, (unsigned long long)sim_cb.green);
}

static void test_chessboard_link_down(void)
{
    settle();
    char before[64];
    snprintf(before, sizeof before, "%s", nth(0, "@CB 80", count(0, "@CB 80") - 1));   /* the last STATUS forwarded */
    uint32_t clears = sim_cb.executed[PKT_CMD_CLEAR_LEDS], boards = sim_cb.executed[PKT_CMD_GET_BOARD];
    size_t m = mark();
    sim_cb.busy = true;
    send("CB 05\n");                                    /* both wait when the link drops */
    send("CB 02\n");
    sim_cb.link_ok = false;
    poll_for(450000u);
    CHECK(count(m, "@CBLINK") == 0 && cb_link_up(), "down before 500 ms");
    poll_for(150000u);
    CHECK(count(m, "@CBLINK 0") == 1 && !cb_link_up(), "down after 500 ms: %d", count(m, "@CBLINK 0"));
    send("CB 02\n");
    settle();
    CHECK(strstr(tx + m, "chessboard link down: CB not sent") != NULL, "CB while down");
    sim_cb.busy = false;
    poll_for(100000u);
    sim_cb.link_ok = true;
    poll_for(100000u);
    settle();
    CHECK(count(m, "@CBLINK 1") == 1 && cb_link_up(), "back up");
    CHECK(sim_cb.executed[PKT_CMD_CLEAR_LEDS] == clears && sim_cb.executed[PKT_CMD_GET_BOARD] == boards,
          "a command queued before the drop went out after it");
    /* the first STATUS after the drop is forwarded although it is the one forwarded before */
    CHECK(count(m, "@CB 80") == 1 && strcmp(nth(m, "@CB 80", 0), before) == 0, "STATUS after the drop: %s (before: %s)",
          nth(m, "@CB 80", 0), before);
    send("CB 05\n");
    poll_for(50000u);
    CHECK(sim_cb.executed[PKT_CMD_CLEAR_LEDS] == clears + 1u, "a command after the link came back");
    /* "?" while the link is down: @HELLO, @CBLINK 0, no STATUS */
    sim_cb.link_ok = false;
    poll_for(600000u);
    m = mark();
    send("?\n");
    settle();
    CHECK(strstr(tx + m, "@CBLINK 0\n") != NULL && count(m, "@CB ") == 0, "? while down");
    sim_cb.link_ok = true;
    poll_for(100000u);
    settle();
}

static void test_chessboard_restart(void)
{
    /* Our restart while the chessboard runs on: its ack still holds our last seq, 1. Our first command
     * after it must take seq 2, or the chessboard would take it for a repeat of 1 and drop it. */
    boot_board(0xF1u);
    sim_cb_init();
    poll_for(100000u);
    send("CB 05\n");
    poll_for(50000u);
    settle();
    CHECK(sim_cb.executed[PKT_CMD_CLEAR_LEDS] == 1u, "first command");
    uint32_t x = xlog_n;
    boot_board(0xF1u);
    poll_for(100000u);
    settle();
    send_set_leds(1ull << 63, 1u);
    poll_for(50000u);
    settle();
    uint8_t seq = 0;
    int same = 0;
    (void)frames_out(x, PKT_CMD_SET_LEDS, &seq, &same);
    CHECK(sim_cb.executed[PKT_CMD_SET_LEDS] == 1u && sim_cb.red == 1ull << 63 && seq == 2u,
          "after our restart: seq %u, carried out %u", seq, (unsigned)sim_cb.executed[3]);
}

/* "CB 06 <flags><pieces[64]>": CALIBRATE from a position */
static void send_calibrate(uint8_t flags, const uint8_t want[64])
{
    char line[200];
    int n = snprintf(line, sizeof line, "CB 06 %02X", flags);
    for (int i = 0; i < 64; i++) n += snprintf(line + n, sizeof line - (size_t)n, "%02X", want[i]);
    snprintf(line + n, sizeof line - (size_t)n, "\n");
    send(line);
}

static void test_chessboard_tags(void)
{
    /* The simulated pieces carry the real set's tags: GET_SQUARE answers the UID, CALIBRATE binds
     * UIDs as game_state.c gs_calibrate does, and a square reads the piece bound to its UID (7: none). */
    boot_board(0xF1u);
    sim_cb_init();
    poll_for(100000u);
    send("CB 08 010000000000\n");                         /* SET_CONFIG: square events on */
    poll_for(100000u);
    settle();
    size_t m = mark();
    CHECK(sim_cb_control("start"), "start");
    poll_for(100u * CB_LINK_POLL_US);
    settle();
    CHECK(count(m, "@CB 86") == 32 && strcmp(nth(m, "@CB 86", 4), "@CB 86 04010700") == 0,
          "start: 32 pieces, their tags not bound: %d, e1 %s", count(m, "@CB 86"), nth(m, "@CB 86", 4));
    m = mark();
    send("CB 09 04\n");                                   /* GET_SQUARE e1: the white king's tag */
    poll_for(100000u);
    settle();
    CHECK(strcmp(nth(m, "@CB 85", 0), "@CB 85 0401070704D348C046028900000000") == 0, "e1's UID: %s", nth(m, "@CB 85", 0));
    uint8_t want[64];
    memset(want, PKT_PIECE_UNKNOWN, sizeof want);         /* 7: leave the square alone */
    want[4] = PKT_PIECE_KING;
    m = mark();
    send_calibrate(PKT_CAL_FLAG_CLEAR, want);             /* bind e1's tag to the king, nothing else */
    poll_for(100000u);
    send("CB 09 04\n");
    poll_for(100000u);
    settle();
    CHECK(strcmp(nth(m, "@CB 84", 0), "@CB 84 0100000000000000000000000000000000000100") == 0,
          "CALIBRATE: 1 bound: %s", nth(m, "@CB 84", 0));
    CHECK(strncmp(nth(m, "@CB 85", 0), "@CB 85 040106", 13) == 0 && sim_cb.nbind == 1u, "e1 reads the king: %s", nth(m, "@CB 85", 0));
    /* the king and the queen change places: the binding goes with the king's tag */
    m = mark();
    CHECK(sim_cb_control("swap e1 d1"), "swap e1 d1");
    poll_for(200000u);
    settle();
    CHECK(count(m, "@CB 86") == 2 && strcmp(nth(m, "@CB 86", 0), "@CB 86 04020700") == 0 &&
          strcmp(nth(m, "@CB 86", 1), "@CB 86 03020600") == 0 && sim_cb_reading(3) == PKT_PIECE_KING,
          "swapped: e1 %s, d1 %s", nth(m, "@CB 86", 0), nth(m, "@CB 86", 1));
    /* rebinding without CLEAR keeps the others; 0 on a tag is unexpected, a piece on an empty square missing */
    memset(want, PKT_PIECE_UNKNOWN, sizeof want);
    want[4] = PKT_PIECE_QUEEN;
    want[0] = PKT_PIECE_EMPTY;                            /* a1 holds a rook: unexpected */
    want[28] = PKT_PIECE_PAWN;                            /* e4 is empty: missing */
    m = mark();
    send_calibrate(0u, want);
    poll_for(100000u);
    settle();
    CHECK(strcmp(nth(m, "@CB 84", 0), "@CB 84 0100000000100000000001000000000000000200") == 0 &&
          sim_cb_reading(3) == PKT_PIECE_KING && sim_cb_reading(4) == PKT_PIECE_QUEEN && sim_cb.nbind == 2u,
          "1 bound, e4 missing, a1 unexpected, the king kept: %s", nth(m, "@CB 84", 0));
    /* a tag in no table, and spare pieces */
    m = mark();
    CHECK(sim_cb_control("foreign e4") && sim_cb_control("put e5 Q"), "foreign e4, put e5 Q");
    poll_for(200000u);
    send("CB 09 1C\n");
    poll_for(100000u);
    settle();
    CHECK(strncmp(nth(m, "@CB 85", 0), "@CB 85 1C0107" "0704EE", 19) == 0 && sim_cb_reading(36) == PKT_PIECE_UNKNOWN,
          "e4: a made-up UID, unbound: %s; e5 (the queen's tag is on the board) %u", nth(m, "@CB 85", 0), sim_cb_reading(36));
    CHECK(sim_cb_control("lift e5") && sim_cb_control("lift d1") && sim_cb_control("put e5 K") && sim_cb_reading(36) == PKT_PIECE_KING,
          "the king put down again takes its own tag back: e5 reads the king");
    CHECK(sim_cb_control("reboot") && sim_cb.nbind == 0u && sim_cb_reading(36) == PKT_PIECE_UNKNOWN, "a restart forgets every binding");
    poll_for(200000u);
    settle();
}

static void test_command_parsing(void)
{
    boot_board(0xF1u);
    sim_cb_init();
    poll_for(100000u);
    settle();
    size_t m = mark();
    static const char *const bad_cb[] = { "CB\n", "CB 0\n", "CB 2G\n", "CB 02 0\n", "CB 02 zz\n",
                                          "CB 02 -0\n", "CB 02  00\n", "CB 003\n", "CB 02 0g\n" };
    for (size_t i = 0; i < sizeof bad_cb / sizeof bad_cb[0]; i++) send(bad_cb[i]);
    char line[200];
    memset(line, 0, sizeof line);
    memcpy(line, "CB 03 ", 6u);
    memset(line + 6, 'A', 146u);                         /* 73 bytes: one too many */
    line[152] = '\n';
    send(line);
    settle();
    int errs = count(m, "@ERR"), cb_errs = 0;
    for (int i = 0; i < errs; i++) cb_errs += strstr(nth(m, "@ERR", i), "bad CB line") != NULL;
    uint32_t done = 0;
    for (int t = 0; t < 16; t++) done += sim_cb.executed[t];
    CHECK(errs == 10 && cb_errs == 10 && done == 0u, "bad CB lines: %d @ERR (%d bad CB), %u carried out", errs, cb_errs,
          (unsigned)done);
    /* good ones: "-", lowercase hex, a 72-byte payload (an unknown type: the chessboard answers NACK) */
    m = mark();
    send("CB 02 -\n");
    send("cb 02\n");                                    /* not a command: ignored */
    send("CB 03 ab0000000000000000000000000000cd\n");
    memset(line, 0, sizeof line);
    memcpy(line, "CB 0C ", 6u);
    memset(line + 6, '0', 144u);
    line[150] = '\n';
    send(line);
    poll_for(100000u);
    settle();
    const char *nack = nth(m, "@CB 8F", 0);
    CHECK(sim_cb.executed[PKT_CMD_GET_BOARD] == 1u && count(m, "@ERR") == 0, "good CB lines: %s", nth(m, "@ERR", 0));
    CHECK(sim_cb.red == 0xABull && sim_cb.green == 0xCD00000000000000ull, "lowercase payload: %llX %llX",
          (unsigned long long)sim_cb.red, (unsigned long long)sim_cb.green);
    CHECK(count(m, "@CB 8F") == 1 && strlen(nack) == 13u && strcmp(nack + 9, "0C01") == 0, "NACK: %s", nack);
    /* SEG and LAMP refuse what they cannot show, and change nothing */
    m = mark();
    static const char *const bad_seg[] = { "SEG 12345\n", "SEG 1a\n", "SEG .5\n", "SEG 1\t2\n", "SEG 1+2\n" };
    static const char *const bad_lamp[] = { "LAMP\n", "LAMP 8\n", "LAMP x\n", "LAMP 123\n", "LAMP 08\n", "LAMP -1\n" };
    for (size_t i = 0; i < sizeof bad_seg / sizeof bad_seg[0]; i++) send(bad_seg[i]);
    for (size_t i = 0; i < sizeof bad_lamp / sizeof bad_lamp[0]; i++) send(bad_lamp[i]);
    settle();
    int seg_errs = 0, lamp_errs = 0;
    errs = count(m, "@ERR");
    for (int i = 0; i < errs; i++) {
        seg_errs += strstr(nth(m, "@ERR", i), "bad SEG text") != NULL;
        lamp_errs += strstr(nth(m, "@ERR", i), "bad LAMP mask") != NULL;
    }
    CHECK(errs == 11 && seg_errs == 5 && lamp_errs == 6, "bad SEG/LAMP: %d @ERR, %d SEG, %d LAMP", errs, seg_errs, lamp_errs);
    CHECK(count(m, "@DIG") == 0 && count(m, "@LED") == 0 && count(m, "@I2C") == 0, "a bad SEG or LAMP did something");
}

static void test_seg(void)
{
    boot_board(0xF1u);
    settle();
    send("V 1234\n");
    settle();
    static const struct { const char *cmd, *dig; int writes; } cases[] = {
        { "SEG 12.34\n", "@DIG 1234 06 DB 4F 66", 1 },     /* a dot lights the point of the character before it */
        { "SEG  9.87\n", "@DIG 1234 00 EF 7F 07", 4 },     /* the text after "SEG ", its space included */
        { "SEG -5\n", "@DIG 1234 00 00 40 6D", 3 },        /* right-aligned */
        { "SEG 1.2.3.4.\n", "@DIG 1234 86 DB CF E6", 4 },  /* dots do not count as characters */
        { "SEG 1  \n", "@DIG 1234 00 06 00 00", 4 },       /* trailing spaces count */
        { "SEG\n", "@DIG 1234 00 00 00 00", 1 },           /* blank */
        { "SEG \n", "@DIG 1234 00 00 00 00", 0 },          /* blank again: answered, nothing written */
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        size_t m = mark();
        send(cases[i].cmd);
        settle();
        CHECK(count(m, "@DIG") == 1 && strcmp(untimed(nth(m, "@DIG", 0)), cases[i].dig) == 0 &&
              count(m, "@I2C") == cases[i].writes, "%.*s: %s, %d writes", (int)strlen(cases[i].cmd) - 1, cases[i].cmd,
              nth(m, "@DIG", 0), count(m, "@I2C"));
        if (i == 0)
            CHECK(tca[4].output == (uint8_t)~0x06u && tca[5].output == (uint8_t)~0xDBu &&
                  tca[6].output == (uint8_t)~0x4Fu && tca[7].output == (uint8_t)~0x66u, "12.34 on the displays");
    }
    /* the dial counts on behind the text */
    size_t m = mark();
    turn(+2, 0, 2000u, 1);
    settle();
    CHECK(count(m, "@DET") == 2 && ctl_value() == 1236u && count(m, "@I2C") == 0 && count(m, "@DIG") == 0,
          "dial behind the text: %d DET, value %u, %d I2C", count(m, "@DET"), (unsigned)ctl_value(), count(m, "@I2C"));
    /* "V n" brings the number back */
    m = mark();
    send("V 42\n");
    settle();
    CHECK(strcmp(untimed(nth(m, "@DIG", 0)), "@DIG 42 3F 3F 66 5B") == 0 && tca[7].output == (uint8_t)~0x5Bu,
          "V after SEG: %s", nth(m, "@DIG", 0));
}

/* "TONE <hz> <ms> [<vol>]" / "TONE OFF": plat_tone, and "@TONE" back; bad lines change nothing. */
static void test_tone(void)
{
    boot_board(0xF1u);
    settle();
    size_t m = mark();
    uint32_t calls = tone_calls;
    send("TONE 1047 90\n");
    settle();
    CHECK(tone_calls == calls + 1u && tone_hz == 1047u && tone_ms == 90u && tone_vol == CTL_TONE_VOL_DEFAULT,
          "TONE 1047 90: %u %u %u", (unsigned)tone_hz, (unsigned)tone_ms, (unsigned)tone_vol);
    CHECK(count(m, "@TONE") == 1 && strcmp(untimed(nth(m, "@TONE", 0)), "@TONE 1047 90 75") == 0, "@TONE: %s",
          nth(m, "@TONE", 0));
    m = mark();
    send("TONE 2093 220 40\n");
    settle();
    CHECK(tone_hz == 2093u && tone_ms == 220u && tone_vol == 40u && strcmp(untimed(nth(m, "@TONE", 0)), "@TONE 2093 220 40") == 0,
          "TONE with a volume: %s", nth(m, "@TONE", 0));
    m = mark();
    send("TONE OFF\n");
    settle();
    CHECK(tone_hz == 0u && tone_ms == 0u && tone_vol == 0u && strcmp(untimed(nth(m, "@TONE", 0)), "@TONE 0 0 0") == 0,
          "TONE OFF: %s", nth(m, "@TONE", 0));
    send("TONE 523 500\n");
    settle();
    m = mark();
    send("TONE 0\n");
    settle();
    CHECK(tone_hz == 0u && strcmp(untimed(nth(m, "@TONE", 0)), "@TONE 0 0 0") == 0, "TONE 0: %s", nth(m, "@TONE", 0));
    m = mark();
    send("TONE 880 0\n");
    settle();                                     /* no length: silence */
    send("  TONE 20 10000 100  \n");
    settle();                          /* the limits, spaces around */
    CHECK(count(m, "@TONE") == 2 && strcmp(untimed(nth(m, "@TONE", 0)), "@TONE 0 0 0") == 0 &&
          strcmp(untimed(nth(m, "@TONE", 1)), "@TONE 20 10000 100") == 0 && tone_hz == 20u && tone_vol == 100u,
          "the limits: %s / %s", nth(m, "@TONE", 0), nth(m, "@TONE", 1));
    static const char *const bad[] = {
        "TONE\n", "TONE 1047\n", "TONE 19 100\n", "TONE 20001 100\n", "TONE 1047 10001\n", "TONE 1047 90 101\n",
        "TONE 1047 90 75 1\n", "TONE 1047  90\n", "TONE x 90\n", "TONE 1047 90x\n", "TONE 1234567 90\n", "TONE off\n",
        "TONES 1047 90\n",
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        m = mark();
        calls = tone_calls;
        send(bad[i]);
        settle();
        bool tones_word = strncmp(bad[i], "TONES", 5) == 0;  /* not the command at all: ignored */
        CHECK(tone_calls == calls && count(m, "@TONE") == 0 && count(m, "@ERR") == (tones_word ? 0 : 1),
              "bad TONE line %zu (%.*s): %d ERR", i, (int)strlen(bad[i]) - 1, bad[i], count(m, "@ERR"));
    }
    /* the rest of the board carries on: a "V" still shows */
    m = mark();
    send("V 42\n");
    settle();
    CHECK(count(m, "@DIG") == 1 && strcmp(untimed(nth(m, "@DIG", 0)), "@DIG 42 3F 3F 66 5B") == 0, "V after TONE: %s",
          nth(m, "@DIG", 0));
}

static void test_lamps(void)
{
    boot_board(0xF1u);
    settle();
    btn_set(CTL_BTN_S400, 1, 0);
    poll_for(30000u);
    CHECK(ctl_leds() == 1u, "S400 lights D401 before any LAMP");
    btn_set(CTL_BTN_S400, 0, 0);
    poll_for(30000u);
    settle();
    size_t m = mark();
    send("LAMP 2\n");
    settle();
    CHECK(count(m, "@I2C") == 1 && strcmp(untimed(nth(m, "@I2C", 0)), "@I2C 20 W 01 40 A 286") == 0 &&
          count(m, "@LED") == 1 && strcmp(untimed(nth(m, "@LED", 0)), "@LED 02") == 0 &&
          strstr(tx + m, "@I2C") < strstr(tx + m, "@LED"), "LAMP 2: %s, %s", nth(m, "@I2C", 0), nth(m, "@LED", 0));
    /* the Pi owns the lamps now: the switches and "P" leave them alone */
    m = mark();
    btn_set(CTL_BTN_S400, 1, 0);
    poll_for(30000u);
    btn_set(CTL_BTN_S900, 1, 0);
    poll_for(30000u);
    send("P 1\n");
    btn_set(CTL_BTN_S400, 0, 0);
    poll_for(30000u);
    btn_set(CTL_BTN_S900, 0, 0);
    poll_for(30000u);
    send("P 0\n");
    settle();
    CHECK(count(m, "@BTN") == 4 && count(m, "@LED") == 0 && count(m, "@I2C") == 0 && ctl_leds() == 2u &&
          tca[0].output == 0x40u, "owned lamps: %d BTN, %d LED, leds %u", count(m, "@BTN"), count(m, "@LED"),
          (unsigned)ctl_leds());
    /* the mask already shown is answered without a write */
    m = mark();
    send("LAMP 02\n");
    settle();
    CHECK(count(m, "@LED") == 1 && count(m, "@I2C") == 0, "LAMP of the lamps shown: %d LED, %d I2C", count(m, "@LED"),
          count(m, "@I2C"));
    send("LAMP 5\n");
    settle();
    CHECK(ctl_leds() == 5u && tca[0].output == 0xA0u, "LAMP 5: %u %02X", (unsigned)ctl_leds(), tca[0].output);
    /* until the board restarts */
    boot_board(0xF1u);
    settle();
    btn_set(CTL_BTN_S900, 1, 0);
    poll_for(30000u);
    CHECK(ctl_leds() == 2u, "after a restart S900 lights D900 again: %u", (unsigned)ctl_leds());
    btn_set(CTL_BTN_S900, 0, 0);
    poll_for(30000u);
    settle();
}

int main(void)
{
    now_us = 0xFFFFFFFFu - 3000000u;     /* the 32-bit clock wraps 3 s in */
    uart_credit_t = now_us;
    test_boot();
    test_frames();
    test_heartbeat();
    test_one_detent();
    test_reverse_and_wrap();
    test_bounce_and_half_turns();
    test_missed_edge();
    test_fast_spin();
    test_event_overflow();
    test_reanchor();
    test_random_walk();
    test_buttons();
    test_commands();
    test_formatters();
    test_long_idle();
    test_long_idle_report();
    test_hold_mid_detent();
    test_double_step_first();
    test_wrong_rest_at_boot();
    test_missing_and_nak();
    test_chessboard_link();
    test_chessboard_commands();
    test_chessboard_messages();
    test_chessboard_reboot();
    test_chessboard_leds();
    test_chessboard_link_down();
    test_chessboard_restart();
    test_chessboard_tags();
    test_command_parsing();
    test_seg();
    test_lamps();
    test_tone();
    check_all_lines("all output");
    printf("host_test: %d checks, %d failed; %zu bytes of board output, %u I2C transactions, clock now %u\n",
           checks, failures, tx_len, (unsigned)i2c_transactions, (unsigned)now_us);
    if (getenv("HOST_TEST_DUMP") != NULL) fwrite(tx, 1, tx_len, stdout);
    return failures == 0 ? 0 : 1;
}

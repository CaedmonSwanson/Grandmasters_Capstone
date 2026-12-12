/*
 * ctl_logic.c - the sensor control board's behaviour (see ctl_logic.h).
 * Plain C99, no PSoC headers: built for the board and, by "make host-test",
 * for a development machine.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic warning "-Wextra"
#pragma GCC diagnostic warning "-Wshadow"
#pragma GCC diagnostic warning "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include "ctl_logic.h"

#include <stddef.h>

#include "cb_link.h"
#include "packet_protocol.h"

#define CTL_BARRIER() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define CTL_TEXT_MAX (CTL_LINE_MAX - 1u)   /* characters before the newline */

/* True once at least `us` have passed from `since` to `now` (wrap-safe for
 * intervals under 35 minutes; a `since` in the future reads as "not yet"). */
static bool elapsed(uint32_t now, uint32_t since, uint32_t us)
{
    return (int32_t)(now - since) >= (int32_t)us;
}

/* ======================================================================== */
/* Interrupt -> main loop events                                             */
/* ======================================================================== */
enum { EV_ENC = 1, EV_DET = 2, EV_BTN = 3 };
typedef struct {
    uint32_t t;          /* the board clock when the interrupt ran */
    uint8_t kind;        /* EV_* */
    uint8_t a;           /* ENC: A<<1|B. DET: 1 up (clockwise), 2 down. BTN: CTL_BTN_* */
    uint8_t pad[2];
} ctl_ev_t;

static ctl_ev_t evq[CTL_EVQ_SIZE];
static volatile uint32_t evq_head;          /* written by the interrupts only */
static volatile uint32_t evq_tail;          /* written by the main loop only */
static volatile uint32_t evq_lost;          /* events that did not fit */
static volatile int32_t evq_lost_steps;     /* ...the detents among them, net */
static volatile uint32_t evq_lost_buttons;  /* ...buttons whose edges were among them */

/* Interrupt context (or the main loop with the interrupts masked). */
static bool evq_push(uint32_t t, uint8_t kind, uint8_t a)
{
    uint32_t h = evq_head;
    if ((uint32_t)(h - evq_tail) >= CTL_EVQ_SIZE) {
        evq_lost = evq_lost + 1u;
        return false;
    }
    ctl_ev_t *e = &evq[h & (CTL_EVQ_SIZE - 1u)];
    e->t = t;
    e->kind = kind;
    e->a = a;
    CTL_BARRIER();           /* the entry is complete before the head moves */
    evq_head = h + 1u;
    return true;
}

static bool evq_pop(ctl_ev_t *out)
{
    uint32_t tl = evq_tail;
    if (tl == evq_head) return false;
    CTL_BARRIER();           /* read the entry only after seeing the head */
    *out = evq[tl & (CTL_EVQ_SIZE - 1u)];
    CTL_BARRIER();
    evq_tail = tl + 1u;
    return true;
}

/* ======================================================================== */
/* Quadrature decoder (interrupt context)                                    */
/* ======================================================================== */
/* The position counts edges ("quarter steps"); A<<1|B in Gray order gives its
 * low two bits, and the position always agrees with them (q = phase(ab) mod 4).
 * One detent of the PEC11R-4220F-S0024 is one whole quadrature cycle, four
 * edges, and the dial rests in one A/B state (rest_ab). The anchor is the
 * position of the last detent, always in that rest state; a detent is reported
 * when the position is four edges from it, so contact bounce (+-1) never
 * reports and a reversal reports at once. The rest state is the one seen at
 * boot; if the dial then rests (>= 1 s) twice in a row in another state, that
 * one is learned instead (a dial held half way through a click once changes
 * nothing). */
static const uint8_t enc_phase[4] = { 0u, 3u, 1u, 2u };   /* ab 00, 01, 10, 11 */

static struct {
    uint32_t ab;            /* A<<1|B as last seen */
    int32_t q;              /* position, edges */
    int32_t anchor;         /* position of the last detent */
    int32_t dir;            /* direction of the last edge: +1, -1, 0 unknown */
    uint32_t t_last;        /* time of the last edge */
    uint32_t skipped;       /* both lines changed between two interrupts */
    uint32_t resyncs;       /* the main loop saw a change no interrupt reported */
    uint32_t rest_ab;       /* the A/B state the dial rests in at a detent */
    bool rested;            /* this rest (>= 1 s without an edge) has been judged */
    uint32_t odd_ab;        /* a rest seen in another state (4: none)... */
    uint32_t odd_count;     /* ...this many times in a row */
    uint32_t relearns;      /* rest_ab changed */
} enc;
static volatile uint32_t evq_enc_skipped;   /* edges not queued: the queue was 3/4 full */

static void enc_detent(uint32_t t, int32_t raw_dir)
{
    int32_t dir = raw_dir * (int32_t)CTL_ENCODER_CW_SIGN;
    if (!evq_push(t, EV_DET, dir > 0 ? 1u : 2u)) evq_lost_steps = evq_lost_steps + dir;
}

void ctl_isr_encoder(uint32_t t_us, uint32_t ab)
{
    uint32_t irq = plat_irq_save();
    ab &= 3u;
    if (ab != enc.ab) {
        uint32_t d = (uint32_t)(enc_phase[ab] - enc_phase[enc.ab]) & 3u;
        int32_t step;
        if (d == 1u) step = 1;
        else if (d == 3u) step = -1;
        else {              /* both changed: an edge was missed; assume the same way */
            step = 2 * (enc.dir != 0 ? enc.dir : 1);   /* (+2 before any direction: q stays in step with ab) */
            enc.skipped++;
        }
        enc.dir = step > 0 ? 1 : -1;
        enc.ab = ab;
        enc.q += step;
        enc.t_last = t_us;
        enc.rested = false;
        /* @ENC events leave the last quarter of the queue to detents and switches */
        if ((uint32_t)(evq_head - evq_tail) < CTL_EVQ_SIZE / 4u * 3u) (void)evq_push(t_us, EV_ENC, (uint8_t)ab);
        else evq_enc_skipped = evq_enc_skipped + 1u;
        while (enc.q - enc.anchor >= 4) { enc.anchor += 4; enc_detent(t_us, +1); }
        while (enc.q - enc.anchor <= -4) { enc.anchor -= 4; enc_detent(t_us, -1); }
    }
    plat_irq_restore(irq);
}

void ctl_isr_buttons(uint32_t t_us, uint32_t btn_mask)
{
    uint32_t irq = plat_irq_save();
    for (uint32_t i = 0; i < CTL_BUTTONS; i++) {
        if ((btn_mask & (1u << i)) != 0u && !evq_push(t_us, EV_BTN, (uint8_t)i))
            evq_lost_buttons = evq_lost_buttons | (1u << i);
    }
    plat_irq_restore(irq);
}

static uint32_t ab_of(uint32_t inputs)
{
    return ((inputs & CTL_IN_A) != 0u ? 2u : 0u) | ((inputs & CTL_IN_B) != 0u ? 1u : 0u);
}

/* ======================================================================== */
/* Lines and the transmit queue (main loop)                                  */
/* ======================================================================== */
static uint8_t txq[CTL_TXQ_SIZE];
static uint32_t txq_head, txq_tail;
static uint32_t enc_dropped;                 /* @ENC lines not sent: the UART was behind */

static uint32_t txq_used(void) { return txq_head - txq_tail; }

static void txq_pump(void)
{
    uint32_t room = plat_uart_tx_room();
    while (room > 0u && txq_tail != txq_head) {
        plat_uart_tx_byte(txq[txq_tail & (CTL_TXQ_SIZE - 1u)]);
        txq_tail++;
        room--;
    }
}

/* A droppable line (@ENC) is dropped while the UART is behind; any other line
 * waits for room. The interrupts keep queueing events meanwhile. */
static void emit(const char *s, uint32_t n, bool droppable)
{
    if (droppable && txq_used() + n > CTL_TX_ENC_LIMIT) {
        enc_dropped++;
        return;
    }
    while (CTL_TXQ_SIZE - txq_used() < n) txq_pump();
    for (uint32_t i = 0; i < n; i++) {
        txq[txq_head & (CTL_TXQ_SIZE - 1u)] = (uint8_t)s[i];
        txq_head++;
    }
}

uint32_t ctl_fmt_str(char *buf, uint32_t len, const char *s)
{
    while (*s != '\0' && len < CTL_TEXT_MAX) buf[len++] = *s++;
    buf[len] = '\0';
    return len;
}

uint32_t ctl_fmt_u32(char *buf, uint32_t len, uint32_t v)
{
    char tmp[10];
    uint32_t k = 0;
    do {
        tmp[k++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v != 0u);
    while (k > 0u && len < CTL_TEXT_MAX) buf[len++] = tmp[--k];
    buf[len] = '\0';
    return len;
}

uint32_t ctl_fmt_hex8(char *buf, uint32_t len, uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    if (len < CTL_TEXT_MAX) buf[len++] = hex[(v >> 4) & 15u];
    if (len < CTL_TEXT_MAX) buf[len++] = hex[v & 15u];
    buf[len] = '\0';
    return len;
}

typedef struct {
    char s[CTL_LINE_MAX + 1u];
    uint32_t n;
} line_t;

static void ln_begin(line_t *l, const char *keyword) { l->n = ctl_fmt_str(l->s, 0u, keyword); }
static void ln_sp(line_t *l) { l->n = ctl_fmt_str(l->s, l->n, " "); }
static void ln_u32(line_t *l, uint32_t v) { ln_sp(l); l->n = ctl_fmt_u32(l->s, l->n, v); }
static void ln_hex(line_t *l, uint32_t v) { ln_sp(l); l->n = ctl_fmt_hex8(l->s, l->n, v); }
static void ln_word(line_t *l, const char *w) { ln_sp(l); l->n = ctl_fmt_str(l->s, l->n, w); }
static void ln_send(line_t *l, bool droppable)
{
    l->s[l->n++] = '\n';                     /* n <= CTL_TEXT_MAX, so this fits */
    l->s[l->n] = '\0';
    emit(l->s, l->n, droppable);
}

/* ======================================================================== */
/* Board state                                                                */
/* ======================================================================== */
typedef struct {
    bool held;              /* debounced: true = pressed */
    bool settling;          /* an edge was seen; waiting for quiet */
    uint32_t t_first;       /* the first edge of this change (from the interrupt) */
    uint32_t t_last;        /* the newest edge */
} btn_t;

enum { EXP_MISSING = 0, EXP_CONFIGURE, EXP_READY };
typedef struct {
    uint8_t addr;
    uint8_t state;          /* EXP_* */
    uint8_t shown;          /* the output register as written (valid when shown_valid) */
    bool shown_valid;
    uint32_t failures;      /* consecutive failed transactions */
    uint32_t retry_from;    /* the failure time; no transaction for retry_us after it */
    uint32_t retry_us;      /* the current back-off */
} exp_t;

static const uint8_t display_addrs[4] = CTL_DISPLAY_ADDRS;
static const char *const btn_names[CTL_BUTTONS] = { "DIAL", "S400", "S900" };

static struct {
    uint32_t value;              /* the number, 0-9999 */
    bool playing;                /* from "P 1" / "P 0": D510 */
    uint32_t found;              /* expanders that answered (bit n = 0x20+n) */
    uint32_t leds_shown;         /* LED bits driven (protocol mask) */
    bool display_dirty;          /* the displays may not show `value` (or the text) yet */
    bool display_report;         /* a "V n" or "SEG" came: report @DIG once shown, even if no digit changed */
    bool text_shown;             /* "SEG": the displays show text[] instead of the number */
    uint8_t text[4];             /* its lit segments, DS800..DS803 (bit 7 the decimal point) */
    bool lamps_owned;            /* a "LAMP" came: from now on the Pi alone decides the lamps... */
    uint32_t lamps;              /* ...as this mask */
    bool leds_report;            /* a "LAMP" came: report @LED once the lamps show it, even if unchanged */
    uint32_t display_last;       /* the last display refresh */
    uint32_t hb_last;
    uint32_t i2c_writes, i2c_errors;
    uint32_t last_resync;
    uint32_t last_reprobe;
    uint32_t err_last;           /* the last counter report */
    uint32_t enc_dropped_told, evq_lost_told;
    char rx[CTL_LINE_MAX];
    uint32_t rx_len;
    bool rx_discard;             /* the line being received is too long or damaged */
    btn_t btn[CTL_BUTTONS];
    exp_t ctrl;                  /* U700, 0x20 */
    exp_t digit[4];              /* U800-U803 in display order */
} st;

static const uint8_t glyphs[10] = { 0x3Fu, 0x06u, 0x5Bu, 0x4Fu, 0x66u, 0x6Du, 0x7Du, 0x07u, 0x7Fu, 0x6Fu };

uint8_t ctl_glyph(uint32_t digit) { return digit < 10u ? glyphs[digit] : 0u; }

/* What display `position` (0 = DS800, the thousands) should show: the number, or the SEG text. */
static uint8_t digit_segments(uint32_t position)
{
    static const uint32_t place[4] = { 1000u, 100u, 10u, 1u };
    if (st.text_shown) return st.text[position];
    return ctl_glyph((st.value / place[position]) % 10u);
}

static uint32_t leds_wanted(void)
{
    if (st.lamps_owned) return st.lamps;
    return (st.btn[CTL_BTN_S400].held ? 1u : 0u) | (st.btn[CTL_BTN_S900].held ? 2u : 0u) |
           (st.playing ? 4u : 0u);
}

static uint8_t u700_output(uint32_t leds)
{
    return (uint8_t)(((leds & 1u) != 0u ? CTL_U700_D401 : 0u) | ((leds & 2u) != 0u ? CTL_U700_D900 : 0u) |
                     ((leds & 4u) != 0u ? CTL_U700_D510 : 0u));
}

/* ======================================================================== */
/* Reports                                                                   */
/* ======================================================================== */
void ctl_report_error(const char *text)
{
    line_t l;
    ln_begin(&l, "@ERR");
    ln_u32(&l, plat_now_us());
    ln_word(&l, text);
    ln_send(&l, false);
}

static void report_expander_error(const char *before, uint32_t addr, const char *after)
{
    char text[CTL_LINE_MAX + 1u];
    uint32_t n = ctl_fmt_str(text, 0u, before);
    n = ctl_fmt_hex8(text, n, addr);
    (void)ctl_fmt_str(text, n, after);
    ctl_report_error(text);
}

/* @HELLO, always followed by the chessboard link's state. */
static void send_hello(void)
{
    line_t l;
    ln_begin(&l, "@HELLO " CTL_FIRMWARE);
    ln_u32(&l, CTL_PROTOCOL);
    ln_hex(&l, st.found);
    ln_u32(&l, st.value);
    ln_send(&l, false);
    ctl_cb_link(cb_link_up());
}

/* "@CBDIAG <valid> <invalid> <retransmits> <24 bytes>": the link's frame counts and the
 * start of the last frame received (A5/5A 01 ... when it works; FF FF... or 00 00...
 * when nothing drives MISO). Sent after "?". */
static void send_cb_diag(void)
{
    line_t l;
    cb_link_counts_t c = cb_link_counts();
    uint8_t bytes[24];
    cb_link_last_bytes(bytes);
    ln_begin(&l, "@CBDIAG");
    ln_u32(&l, c.valid);
    ln_u32(&l, c.invalid);
    ln_u32(&l, c.retransmits);
    for (uint32_t i = 0; i < sizeof bytes; i++) ln_hex(&l, bytes[i]);
    ln_send(&l, false);
}

void ctl_cb_link(bool up)
{
    line_t l;
    ln_begin(&l, "@CBLINK");
    ln_word(&l, up ? "1" : "0");
    ln_send(&l, false);
}

/* "@CB <type> <payload>": the payload as hex without spaces, "-" when empty. At
 * most 7 + 2 * 72 characters: it always fits a line. */
bool ctl_cb_message(uint8_t type, const uint8_t *payload, uint8_t len)
{
    line_t l;
    ln_begin(&l, "@CB");
    ln_hex(&l, type);
    ln_sp(&l);
    if (len == 0u) l.n = ctl_fmt_str(l.s, l.n, "-");
    for (uint32_t i = 0; i < len; i++) l.n = ctl_fmt_hex8(l.s, l.n, payload[i]);
    if (CTL_TXQ_SIZE - txq_used() < l.n + 1u) return false;    /* not now: the chessboard repeats it */
    ln_send(&l, false);
    return true;
}

static void send_leds(void)
{
    line_t l;
    ln_begin(&l, "@LED");
    ln_u32(&l, plat_now_us());
    ln_hex(&l, st.leds_shown);
    ln_send(&l, false);
}

static void send_digits(void)
{
    line_t l;
    ln_begin(&l, "@DIG");
    ln_u32(&l, plat_now_us());
    ln_u32(&l, st.value);
    for (uint32_t i = 0; i < 4u; i++) {
        const exp_t *x = &st.digit[i];
        ln_hex(&l, (x->state != EXP_MISSING && x->shown_valid) ? (uint8_t)~x->shown : 0u);
    }
    ln_send(&l, false);
}

static uint32_t buttons_mask(void)
{
    uint32_t m = 0;
    for (uint32_t i = 0; i < CTL_BUTTONS; i++)
        if (st.btn[i].held) m |= 1u << i;
    return m;
}

static void send_heartbeat(uint32_t now)
{
    line_t l;
    ln_begin(&l, "@HB");
    ln_u32(&l, now);
    ln_u32(&l, st.value);
    ln_hex(&l, st.leds_shown);
    ln_hex(&l, buttons_mask());
    ln_u32(&l, ab_of(plat_read_inputs()));
    ln_u32(&l, st.i2c_writes);
    ln_u32(&l, st.i2c_errors);
    ln_send(&l, false);
}

/* ======================================================================== */
/* I2C                                                                        */
/* ======================================================================== */
/* One write, reported as an @I2C line whatever happens. A probe that finds no
 * device is not counted as an error (the heartbeat's error count stays 0 on a
 * healthy board; a missing expander gets its own @ERR line). */
static plat_i2c_result_t i2c_write_ex(uint8_t addr, const uint8_t *bytes, uint32_t n, bool probing)
{
    uint32_t t0 = 0, dur = 0;
    plat_i2c_result_t r = plat_i2c_write(addr, bytes, n, &t0, &dur);
    st.i2c_writes++;
    if (r == PLAT_I2C_BUS_ERROR || (r == PLAT_I2C_NAK && !probing)) st.i2c_errors++;
    line_t l;
    ln_begin(&l, "@I2C");
    ln_u32(&l, t0);
    ln_hex(&l, addr);
    ln_word(&l, "W");
    for (uint32_t i = 0; i < n; i++) ln_hex(&l, bytes[i]);
    ln_word(&l, r == PLAT_I2C_ACK ? "A" : "N");
    ln_u32(&l, dur);
    ln_send(&l, false);
    if (r == PLAT_I2C_BUS_ERROR) report_expander_error("i2c bus error at ", addr, ", bus reset");
    return r;
}

static plat_i2c_result_t i2c_write(uint8_t addr, const uint8_t *bytes, uint32_t n)
{
    return i2c_write_ex(addr, bytes, n, false);
}

static plat_i2c_result_t exp_write(exp_t *x, uint8_t reg, uint8_t value)
{
    uint8_t bytes[2] = { reg, value };
    return i2c_write(x->addr, bytes, 2u);
}

/* After a failed write (a bus error has been reported already). */
static void exp_failed(exp_t *x, uint32_t now, plat_i2c_result_t r)
{
    x->failures++;
    x->retry_us = x->failures == 1u ? CTL_RETRY_FIRST_US
                : (x->retry_us >= CTL_RETRY_MAX_US / 2u ? CTL_RETRY_MAX_US : x->retry_us * 2u);
    x->retry_from = now;
    x->shown_valid = false;
    x->state = EXP_CONFIGURE;    /* it may have reset: prime and configure it again */
    if (r == PLAT_I2C_NAK) report_expander_error("expander ", x->addr, " did not acknowledge");
}

static void exp_ok(exp_t *x, uint8_t shown)
{
    x->failures = 0;
    x->retry_us = 0;
    x->shown = shown;
    x->shown_valid = true;
    x->state = EXP_READY;
}

/* Make the expander drive `out` on `config`'s output pins. A device in
 * EXP_CONFIGURE gets its output latch primed before its pins become outputs,
 * so nothing flashes. Returns true if it now drives `out`. */
static bool exp_drive(exp_t *x, uint8_t out, uint8_t config, uint32_t now)
{
    if (x->state == EXP_MISSING) return false;
    if (x->state == EXP_READY && x->shown_valid && x->shown == out) return true;
    if (x->failures > 0u && !elapsed(now, x->retry_from, x->retry_us)) return false;
    plat_i2c_result_t r = exp_write(x, CTL_TCA_REG_OUTPUT, out);
    if (r == PLAT_I2C_ACK && x->state != EXP_READY) r = exp_write(x, CTL_TCA_REG_CONFIG, config);
    if (r != PLAT_I2C_ACK) {
        exp_failed(x, plat_now_us(), r);
        return false;
    }
    exp_ok(x, out);
    return true;
}

static void leds_sync(uint32_t now)
{
    uint32_t want = leds_wanted();
    bool was_valid = st.ctrl.state == EXP_READY && st.ctrl.shown_valid;
    if (want == st.leds_shown && was_valid && !st.leds_report) return;
    if (exp_drive(&st.ctrl, u700_output(want), CTL_U700_CONFIG, now)) {
        /* After "LAMP" the Pi hears @LED even when the lamps already showed the mask (as "V" and @DIG). */
        if (want != st.leds_shown || !was_valid || st.leds_report) {
            st.leds_shown = want;
            send_leds();
        }
        st.leds_report = false;
    }
}

static void display_sync(uint32_t now)
{
    if (!st.display_dirty) return;
    uint32_t gap = txq_used() > CTL_TX_BEHIND ? CTL_DISPLAY_SLOW_US : CTL_DISPLAY_MIN_US;
    if (!elapsed(now, st.display_last, gap)) return;
    bool done = true, wrote = false;
    for (uint32_t i = 0; i < 4u; i++) {
        exp_t *x = &st.digit[i];
        if (x->state == EXP_MISSING) continue;
        uint8_t out = (uint8_t)~digit_segments(i);             /* common anode: low lights */
        bool already = x->state == EXP_READY && x->shown_valid && x->shown == out;
        if (already) continue;
        if (exp_drive(x, out, 0x00u, now)) wrote = true;
        else done = false;
    }
    /* After "V n" (or "SEG") the Pi hears @DIG even when it was already shown: a Pi that opened the
     * port after the board started (HELLO tells the number, not the segments) asks with "V <that number>". */
    if (wrote || (done && st.display_report)) send_digits();
    if (done) st.display_report = false;
    st.display_dirty = !done;
    st.display_last = now;
}

/* ======================================================================== */
/* Commands from the Pi                                                       */
/* ======================================================================== */
static void set_value(uint32_t v)
{
    st.value = v % 10000u;
    st.display_dirty = true;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Pairs of hex digits (either case) into bytes; false if odd, over `max` bytes or not hex. */
static bool parse_hex(const char *s, uint32_t n, uint8_t *out, uint32_t max, uint32_t *len)
{
    if (n % 2u != 0u || n / 2u > max) return false;
    for (uint32_t i = 0; i < n; i += 2u) {
        int hi = hex_digit(s[i]), lo = hex_digit(s[i + 1u]);
        if (hi < 0 || lo < 0) return false;
        out[i / 2u] = (uint8_t)(hi * 16 + lo);
    }
    *len = n / 2u;
    return true;
}

/* SEG's text: at most four of 0-9, space and '-', right-aligned; a '.' lights the
 * decimal point of the character before it. False if malformed. */
static bool parse_text(const char *s, uint32_t n, uint8_t segs[4])
{
    uint8_t got[4];
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '.') {
            if (k == 0u) return false;                   /* a dot needs a character before it */
            got[k - 1u] = (uint8_t)(got[k - 1u] | 0x80u);
            continue;
        }
        if (k == 4u) return false;                       /* a fifth character */
        if (c >= '0' && c <= '9') got[k] = ctl_glyph((uint32_t)(c - '0'));
        else if (c == ' ') got[k] = 0x00u;
        else if (c == '-') got[k] = 0x40u;               /* segment G */
        else return false;
        k++;
    }
    for (uint32_t i = 0; i < 4u; i++) segs[i] = i + k < 4u ? 0x00u : got[i + k - 4u];
    return true;
}

/* "SEG <text>" (the text is everything after "SEG ", spaces included) */
static int seg_command(const char *s, uint32_t n)
{
    uint8_t segs[4];
    if (!parse_text(s, n, segs)) {
        ctl_report_error("bad SEG text: at most 4 of 0-9, space and -, each may take a .");
        return 0;
    }
    for (uint32_t i = 0; i < 4u; i++) st.text[i] = segs[i];
    st.text_shown = true;
    st.display_dirty = true;
    st.display_report = true;
    return 1;
}

/* "LAMP <mask>": one or two hex digits, bits 0-2. The Pi owns the lamps from now on. */
static int lamp_command(const char *s, uint32_t n)
{
    uint32_t mask = 0;
    bool ok = n >= 1u && n <= 2u;
    for (uint32_t i = 0; ok && i < n; i++) {
        int d = hex_digit(s[i]);
        if (d < 0) ok = false;
        else mask = mask * 16u + (uint32_t)d;
    }
    if (!ok || mask > 7u) {
        ctl_report_error("bad LAMP mask: hex, bits 0-2");
        return 0;
    }
    st.lamps_owned = true;
    st.lamps = mask;
    st.leds_report = true;
    return 1;
}

/* "CB <type> [<payload>|-]": two hex digits, then the payload in hex (at most 72
 * bytes; none or "-" when empty). Queued for the chessboard. */
static int cb_command(const char *s, uint32_t n)
{
    uint8_t type = 0, payload[PKT_MAX_PAYLOAD];
    uint32_t type_len = 0, len = 0;
    bool ok = n >= 2u && parse_hex(s, 2u, &type, 1u, &type_len);
    if (ok && n > 2u)
        ok = s[2] == ' ' && ((n == 4u && s[3] == '-') || parse_hex(s + 3, n - 3u, payload, PKT_MAX_PAYLOAD, &len));
    if (!ok) {
        ctl_report_error("bad CB line: CB <type> [<payload>|-] in hex, payload at most 72 bytes");
        return 0;
    }
    if (!cb_link_up()) {
        ctl_report_error("chessboard link down: CB not sent");
        return 0;
    }
    if (!cb_link_send(type, payload, (uint8_t)len)) {
        ctl_report_error("chessboard command queue full: CB not sent");
        return 0;
    }
    return 1;
}

/* "TONE <hz> <ms> [<vol>]", "TONE 0" or "TONE OFF": the speaker (plat_tone). hz 0 or
 * 20-20000, ms 0-10000, vol 0-100 (75 when left out); hz, ms or vol 0 is silence.
 * Answered "@TONE <T> <hz> <ms> <vol>" (all 0 for silence), never dropped: the Pi
 * learns from it that this firmware has the speaker (older firmware ignores TONE). */
static int tone_command(const char *s, uint32_t n)
{
    uint32_t v[3] = { 0u, 0u, CTL_TONE_VOL_DEFAULT }, count = 0u, i = 0u;
    bool ok = true;
    if (n == 3u && s[0] == 'O' && s[1] == 'F' && s[2] == 'F') {
        count = 1u;                                         /* the same as "TONE 0" */
    } else {
        while (ok && i < n) {
            uint32_t x = 0u, digits = 0u;
            for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++)
                if (digits < 6u) x = x * 10u + (uint32_t)(s[i] - '0');
            if (digits == 0u || digits > 6u || count == 3u) ok = false;
            else v[count++] = x;
            if (ok && i < n) ok = s[i++] == ' ' && i < n;   /* one space, then the next number */
        }
    }
    uint32_t hz = v[0], ms = v[1], vol = v[2];
    if (ok && count == 1u && hz != 0u) ok = false;          /* a pitch needs its length */
    if (ok && (count == 0u || (hz != 0u && (hz < CTL_TONE_HZ_MIN || hz > CTL_TONE_HZ_MAX)) ||
               ms > CTL_TONE_MS_MAX || vol > CTL_TONE_VOL_MAX)) ok = false;
    if (!ok) {
        ctl_report_error("bad TONE line: TONE <hz 20-20000> <ms 0-10000> [<vol 0-100>], or TONE OFF");
        return 0;
    }
    if (hz == 0u || ms == 0u || vol == 0u) hz = ms = vol = 0u;
    plat_tone(hz, ms, vol);
    line_t l;
    ln_begin(&l, "@TONE");
    ln_u32(&l, plat_now_us());
    ln_u32(&l, hz);
    ln_u32(&l, ms);
    ln_u32(&l, vol);
    ln_send(&l, false);
    return 1;
}

/* The length of `word` plus the space after it when the line starts with them (or
 * is just `word`), else 0. */
static uint32_t keyword(const char *s, uint32_t n, const char *word)
{
    uint32_t k = 0;
    for (; word[k] != '\0'; k++)
        if (k >= n || s[k] != word[k]) return 0u;
    if (k == n) return k;
    return s[k] == ' ' ? k + 1u : 0u;
}

int ctl_handle_command(const char *s, uint32_t n)
{
    while (n > 0u && (s[0] == ' ' || s[0] == '\t')) { s++; n--; }
    uint32_t k = keyword(s, n, "SEG");
    if (k > 0u) return seg_command(s + k, n - k);       /* before the trim: its spaces count */
    while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t')) n--;
    if (n == 1u && s[0] == '?') {
        send_hello();                                   /* @HELLO, @CBLINK, */
        send_cb_diag();                                 /* @CBDIAG, */
        cb_link_status_again();                         /* the chessboard's STATUS at the next exchange */
        return 1;
    }
    if ((k = keyword(s, n, "LAMP")) > 0u) return lamp_command(s + k, n - k);
    if ((k = keyword(s, n, "CB")) > 0u) return cb_command(s + k, n - k);
    if ((k = keyword(s, n, "TONE")) > 0u) return tone_command(s + k, n - k);
    if (n == 3u && s[0] == 'P' && s[1] == ' ' && (s[2] == '0' || s[2] == '1')) {
        st.playing = s[2] == '1';
        return 1;
    }
    if (n >= 3u && n <= 7u && s[0] == 'V' && s[1] == ' ') {
        uint32_t v = 0;
        for (uint32_t i = 2; i < n; i++) {
            if (s[i] < '0' || s[i] > '9') return 0;
            v = v * 10u + (uint32_t)(s[i] - '0');
        }
        if (v > 9999u) return 0;
        set_value(v);
        st.text_shown = false;                          /* back to the number */
        st.display_report = true;
        return 1;
    }
    return 0;
}

static void rx_poll(void)
{
    for (uint32_t budget = 256u; budget > 0u; budget--) {
        int c = plat_uart_rx_byte();
        if (c == -1) return;
        if (c < 0) {                            /* a receive error: drop this line */
            st.rx_discard = true;
        } else if (c == '\n' || c == '\r') {
            if (!st.rx_discard && st.rx_len > 0u) (void)ctl_handle_command(st.rx, st.rx_len);
            st.rx_len = 0;
            st.rx_discard = false;
        } else if (st.rx_len < sizeof st.rx) {
            st.rx[st.rx_len++] = (char)c;
        } else {
            st.rx_discard = true;               /* longer than any command */
        }
    }
}

/* ======================================================================== */
/* Inputs (main loop)                                                         */
/* ======================================================================== */
static void btn_edge(btn_t *b, uint32_t t)
{
    if (!b->settling) {
        b->settling = true;
        b->t_first = b->t_last = t;
        return;
    }
    if ((int32_t)(t - b->t_first) < 0) b->t_first = t;
    if ((int32_t)(t - b->t_last) > 0) b->t_last = t;
}

/* Returns true when the debounced state changes. `pressed` is the pin now. */
static bool btn_poll(btn_t *b, uint32_t now, bool pressed)
{
    if (!b->settling) {
        if (pressed == b->held) return false;
        b->settling = true;                     /* a change no interrupt reported */
        b->t_first = b->t_last = now;
        return false;
    }
    if (!elapsed(now, b->t_last, CTL_DEBOUNCE_QUIET_US) && !elapsed(now, b->t_first, CTL_DEBOUNCE_MAX_US))
        return false;
    b->settling = false;
    if (pressed == b->held) return false;       /* chatter that came back */
    b->held = pressed;
    return true;
}

static void detent(uint32_t t, int32_t dir)
{
    st.value = (st.value + (dir > 0 ? 1u : 9999u)) % 10000u;
    st.display_dirty = true;
    line_t l;
    ln_begin(&l, "@DET");
    ln_u32(&l, t);
    ln_word(&l, dir > 0 ? "+1" : "-1");
    ln_u32(&l, st.value);
    ln_send(&l, false);
}

static void drain_events(void)
{
    ctl_ev_t e;
    while (evq_pop(&e)) {
        if (e.kind == EV_ENC) {
            line_t l;
            ln_begin(&l, "@ENC");
            ln_u32(&l, e.t);
            ln_u32(&l, e.a);
            ln_send(&l, true);
        } else if (e.kind == EV_DET) {
            detent(e.t, e.a == 1u ? +1 : -1);
        } else if (e.kind == EV_BTN && e.a < CTL_BUTTONS) {
            btn_edge(&st.btn[e.a], e.t);
        }
    }
}

static void buttons_poll(uint32_t now, uint32_t inputs)
{
    static const uint32_t pins[CTL_BUTTONS] = { CTL_IN_DIAL, CTL_IN_S400, CTL_IN_S900 };
    for (uint32_t i = 0; i < CTL_BUTTONS; i++) {
        btn_t *b = &st.btn[i];
        if (!btn_poll(b, now, (inputs & pins[i]) == 0u)) continue;   /* active low */
        line_t l;
        ln_begin(&l, "@BTN");
        ln_u32(&l, b->t_first);
        ln_word(&l, btn_names[i]);
        ln_word(&l, b->held ? "1" : "0");
        ln_send(&l, false);
    }
}

/* Every 10 ms: catch an encoder change no interrupt reported, and judge each
 * rest of the dial (>= 1 s without an edge) once: see the decoder's comment. */
static void encoder_check(uint32_t now)
{
    if (!elapsed(now, st.last_resync, 10000u)) return;
    st.last_resync = now;
    uint32_t irq = plat_irq_save();
    uint32_t ab = ab_of(plat_read_inputs());
    if (ab != enc.ab) {
        enc.resyncs++;
        ctl_isr_encoder(plat_now_us(), ab);
    }
    if (!enc.rested && elapsed(now, enc.t_last, CTL_ENC_REANCHOR_US)) {
        enc.rested = true;
        if (enc.ab == enc.rest_ab) {
            enc.odd_count = 0;
            enc.anchor = enc.q;                  /* already equal: q agrees with ab */
        } else if (enc.ab == enc.odd_ab && enc.odd_count >= 1u) {
            enc.rest_ab = enc.ab;                /* twice in a row: this is where it rests */
            enc.anchor = enc.q;
            enc.odd_count = 0;
            enc.relearns++;
        } else {
            enc.odd_ab = enc.ab;
            enc.odd_count = 1;
        }
    }
    plat_irq_restore(irq);
}

/* Events the interrupts could not queue (a full queue; not expected). */
static void lost_events(uint32_t now)
{
    uint32_t irq = plat_irq_save();
    int32_t steps = evq_lost_steps;
    uint32_t buttons = evq_lost_buttons;
    evq_lost_steps = 0;
    evq_lost_buttons = 0;
    plat_irq_restore(irq);
    for (; steps > 0; steps--) detent(now, +1);
    for (; steps < 0; steps++) detent(now, -1);
    for (uint32_t i = 0; i < CTL_BUTTONS; i++)
        if ((buttons & (1u << i)) != 0u) btn_edge(&st.btn[i], now);
}

static void report_counters(uint32_t now)
{
    if (!elapsed(now, st.err_last, CTL_ERR_REPEAT_US)) return;
    char text[CTL_LINE_MAX + 1u];
    uint32_t lost = evq_lost;
    if (lost != st.evq_lost_told) {
        st.evq_lost_told = lost;
        uint32_t n = ctl_fmt_str(text, 0u, "event queue full: ");
        n = ctl_fmt_u32(text, n, lost);
        (void)ctl_fmt_str(text, n, " events lost");
        ctl_report_error(text);
        st.err_last = now;
    }
    uint32_t dropped = enc_dropped + evq_enc_skipped;
    if (dropped != st.enc_dropped_told) {
        st.enc_dropped_told = dropped;
        uint32_t n = ctl_fmt_str(text, 0u, "uart behind: ");
        n = ctl_fmt_u32(text, n, dropped);
        (void)ctl_fmt_str(text, n, " ENC lines dropped");
        ctl_report_error(text);
        st.err_last = now;
    }
}

/* A missing expander is probed again every 10 s. */
static bool probe(uint8_t addr)
{
    uint8_t reg = CTL_TCA_REG_INPUT;            /* sets its register pointer; changes nothing */
    return i2c_write_ex(addr, &reg, 1u, true) == PLAT_I2C_ACK;
}

static exp_t *expander_at(uint32_t addr)
{
    if (addr == st.ctrl.addr) return &st.ctrl;
    for (uint32_t i = 0; i < 4u; i++)
        if (addr == st.digit[i].addr) return &st.digit[i];
    return NULL;
}

static void reprobe(uint32_t now)
{
    if ((st.found & CTL_EXPANDERS_EXPECTED) == CTL_EXPANDERS_EXPECTED) return;
    if (!elapsed(now, st.last_reprobe, CTL_REPROBE_US)) return;
    st.last_reprobe = now;
    for (uint32_t a = 0x20u; a <= 0x27u; a++) {
        exp_t *x = expander_at(a);
        if (x == NULL || x->state != EXP_MISSING) continue;
        if (!probe((uint8_t)a)) continue;
        st.found |= 1u << (a - 0x20u);
        x->state = EXP_CONFIGURE;
        report_expander_error("expander ", a, " answered");
        if (x == &st.ctrl) st.leds_shown = 0;   /* drive the LEDs again */
        else st.display_dirty = true;
    }
}

/* ======================================================================== */
/* Boot and the main loop                                                     */
/* ======================================================================== */
static void exp_init(exp_t *x, uint8_t addr)
{
    x->addr = addr;
    x->state = EXP_MISSING;
    x->shown = 0xFFu;
    x->shown_valid = false;
    x->failures = 0;
    x->retry_from = 0;
    x->retry_us = 0;
}

void ctl_boot(uint32_t bus_problem_clocks, int bus_state)
{
    uint32_t now = plat_now_us();
    st.value = 0;
    st.playing = false;
    st.found = 0;
    st.leds_shown = 0;
    st.display_dirty = false;
    st.display_report = false;
    st.text_shown = false;
    st.lamps_owned = false;
    st.lamps = 0;
    st.leds_report = false;
    st.rx_len = 0;
    st.rx_discard = false;
    for (uint32_t i = 0; i < CTL_BUTTONS; i++) st.btn[i] = (btn_t){ false, false, now, now };
    cb_link_init();
    exp_init(&st.ctrl, CTL_ADDR_CTRL);
    for (uint32_t i = 0; i < 4u; i++) exp_init(&st.digit[i], display_addrs[i]);

    uint32_t ab = ab_of(plat_read_inputs());
    enc.ab = ab;
    enc.q = (int32_t)enc_phase[ab];
    enc.anchor = enc.q;                          /* the dial rests on a detent at boot */
    enc.rest_ab = ab;
    enc.rested = false;
    enc.odd_ab = 4u;
    enc.odd_count = 0;
    enc.dir = 0;
    enc.t_last = now;

    /* A bare newline first: a glitch on the TX line during the reset reaches the Pi
     * as a stray byte, which then ends this empty line instead of spoiling the first. */
    emit("\n", 1u, false);

    if (bus_state == CTL_BUS_FREED) {
        char text[CTL_LINE_MAX + 1u];
        uint32_t n = ctl_fmt_str(text, 0u, "i2c SDA was held low; freed after ");
        n = ctl_fmt_u32(text, n, bus_problem_clocks);
        (void)ctl_fmt_str(text, n, " clocks");
        ctl_report_error(text);
    } else if (bus_state == CTL_BUS_SDA_STUCK) {
        ctl_report_error("i2c SDA stuck low: bus not freed");
    } else if (bus_state == CTL_BUS_SCL_STUCK) {
        ctl_report_error("i2c SCL stuck low");
    }

    for (uint32_t a = 0x20u; a <= 0x27u; a++)
        if (probe((uint8_t)a)) st.found |= 1u << (a - 0x20u);
    send_hello();
    for (uint32_t a = 0x20u; a <= 0x27u; a++) {
        exp_t *x = expander_at(a);
        if (x == NULL) continue;
        if ((st.found & (1u << (a - 0x20u))) != 0u) x->state = EXP_CONFIGURE;
        else report_expander_error("expander ", a, " missing");
    }

    /* Prime, then enable: LEDs off, every display showing 0. */
    now = plat_now_us();
    if (exp_drive(&st.ctrl, u700_output(0u), CTL_U700_CONFIG, now)) send_leds();
    for (uint32_t i = 0; i < 4u; i++) {
        if (!exp_drive(&st.digit[i], (uint8_t)~ctl_glyph(0u), 0x00u, now) && st.digit[i].state != EXP_MISSING)
            st.display_dirty = true;            /* retried by display_sync() */
    }
    send_digits();
    st.hb_last = st.display_last = st.last_resync = st.last_reprobe = st.err_last = plat_now_us();
}

/* Times that only move when something happens are kept no older than they can
 * matter, so a comparison never meets the 32-bit wrap (35.8 minutes): without
 * this a display idle that long stopped refreshing for the next 35.8. */
static void age_cap(uint32_t now, uint32_t *since, uint32_t cap)
{
    if ((int32_t)(now - *since) > (int32_t)cap) *since = now - cap;
}

static void age_caps(uint32_t now)
{
    age_cap(now, &st.display_last, CTL_DISPLAY_SLOW_US);
    age_cap(now, &st.err_last, CTL_ERR_REPEAT_US);
    age_cap(now, &st.last_reprobe, CTL_REPROBE_US);
    age_cap(now, &st.ctrl.retry_from, st.ctrl.retry_us);
    for (uint32_t i = 0; i < 4u; i++) age_cap(now, &st.digit[i].retry_from, st.digit[i].retry_us);
}

void ctl_poll(void)
{
    drain_events();
    uint32_t inputs = plat_read_inputs();
    uint32_t now = plat_now_us();
    age_caps(now);
    /* Settle the switches only if no edge arrived since the queue was drained:
     * otherwise `inputs` may be a bounce the debouncer has not heard of yet. */
    if (evq_head == evq_tail) buttons_poll(now, inputs);
    rx_poll();
    lost_events(now);
    leds_sync(now);
    display_sync(now);
    if (elapsed(now, st.hb_last, CTL_HEARTBEAT_US)) {
        st.hb_last = now;
        send_heartbeat(plat_now_us());          /* stamped when sent, after any I2C above */
    }
    encoder_check(now);
    reprobe(now);
    report_counters(now);
    cb_link_poll();                             /* last: its 1.3 ms transfer delays no timestamp above */
    txq_pump();
}

/* ---- for the host tests ---------------------------------------------------- */
uint32_t ctl_value(void) { return st.value; }
uint32_t ctl_leds(void) { return st.leds_shown; }
uint32_t ctl_buttons(void) { return buttons_mask(); }
uint32_t ctl_found(void) { return st.found; }
uint32_t ctl_enc_dropped(void) { return enc_dropped + evq_enc_skipped; }
uint32_t ctl_tx_used(void) { return txq_used(); }

/*
 * pty_board.c - the control board firmware's logic (source/ctl_logic.c, cb_link.c),
 * running on a development machine behind a pseudo-terminal, as a stand-in for the
 * real board's KitProg3 serial port. Same lines, same answers to the Pi's commands,
 * at 115200 baud's pace; the expanders are models. With --demo it also turns the dial
 * and presses the buttons by itself. For testing the Pi-side tools without the board:
 *
 *   make pty-board && ./build/host/pty_board --link /tmp/ece453-board --demo &
 *   python3 ../demo_phase2_RPI5/tools/board_console.py --port /tmp/ece453-board --selftest
 *
 * With --chessboard a simulated chessboard control board (sim_chessboard.c) sits on
 * the board's SPI link, one frame exchange every 10 ms as on the real cable, so the
 * Pi program can be tested end to end on this Mac:
 *
 *   ./build/host/pty_board --link /tmp/ece453-board --chessboard [--picture]
 *
 * Every piece carries a tag with its own UID: the real set's, from the Pi's piece table
 * (demo_phase2_RPI5/visual_lab/play/piece_tags.tsv), and the chessboard reads on each
 * square the piece a CALIBRATE has bound to that UID, 7 while none is. Its commands come
 * on stdin, one per line:
 *   start             the standard start position, each piece with its own tag
 *   clear             an empty board
 *   lift e2           the piece on e2 is lifted off
 *   put e4 P          a piece is put down on e4 (PNBRQK white, pnbrqk black), with a tag of
 *                     that piece not on the board, or a new one outside the table (a spare)
 *   move e2e4         lift, then put down on e4 over whatever stood there
 *   swap e1 d1        the pieces on e1 and d1 change places, tags and all
 *   foreign e4        a tag that is not in the piece table is put down on e4
 *   boards FFFF       which RFID boards are fitted (hex, bit chain*4 + slot; default FFFF)
 *   unbind            the chessboard forgets every binding: occupied squares read 7
 *   reboot            the chessboard restarts: JUST_BOOTED, no tag bound, its seq from 1 again
 *   link 0 / link 1   its frames arrive corrupted / whole again
 *   press go | press back | press dial   a press and release of S900, S400, the dial's switch
 *   turn N            the dial turned N detents clockwise (-N: back), 4 edges each
 * and stdout gets one line per change:
 *   LEDS R=<16 hex> G=<16 hex>   the square LEDs (SET_LEDS's bitmaps as numbers, bit n = square n)
 *   SEG "<text>"                 what the four digits show, e.g. "0042" or "12.34"
 *   LAMP <mask>                  the lamps lit: bit 0 D401, bit 1 D900, bit 2 D510
 *   TONE <hz> <ms> <vol>         a "TONE" line the board took (no sound here; 0 0 0: silence)
 * and with --picture an 8x8 picture of the board after each change. Run in the background
 * it reads no commands (stdin is ignored there); a pipe or a FIFO can feed it instead.
 *
 * (Built by "make pty-board" in control_board_fw/; POSIX: macOS or Linux.)
 */
#define _XOPEN_SOURCE 700
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include "ctl_logic.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "packet_protocol.h"
#include "sim_chessboard.h"

static int master = -1;
static uint32_t pins = CTL_IN_DIAL | CTL_IN_S400 | CTL_IN_S900 | CTL_IN_A | CTL_IN_B;
static uint8_t tca_out[8], tca_cfg[8];
static const uint8_t present = 0xF1u;
static uint64_t uart_drained_us;
static volatile sig_atomic_t stop;
static int chessboard;                  /* --chessboard: the simulated chessboard is on the SPI cable */

static uint64_t mono_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

uint32_t plat_now_us(void) { return (uint32_t)mono_us(); }
uint32_t plat_read_inputs(void) { return pins; }
uint32_t plat_irq_save(void) { return 0; }
void plat_irq_restore(uint32_t s) { (void)s; }

plat_i2c_result_t plat_i2c_write(uint8_t addr, const uint8_t *bytes, uint32_t n, uint32_t *t_start, uint32_t *dur_us)
{
    *t_start = plat_now_us();
    unsigned i = addr - 0x20u;
    if (addr < 0x20u || addr > 0x27u || ((present >> i) & 1u) == 0u) {
        *dur_us = 102u;
        return PLAT_I2C_NAK;
    }
    if (n >= 2u && bytes[0] == CTL_TCA_REG_OUTPUT) tca_out[i] = bytes[1];
    if (n >= 2u && bytes[0] == CTL_TCA_REG_CONFIG) tca_cfg[i] = bytes[1];
    *dur_us = 10u + (1u + n) * 92u;
    return PLAT_I2C_ACK;
}

uint32_t plat_uart_tx_room(void)
{
    uint64_t now = mono_us();
    if (now < uart_drained_us + 87u) {             /* the caller waits a byte time */
        usleep(87);
        now = mono_us();
    }
    uint64_t room = (now - uart_drained_us) / 87u;
    if (room > 128u) {
        room = 128u;
        uart_drained_us = now - 128u * 87u;
    }
    return (uint32_t)room;
}

void plat_uart_tx_byte(uint8_t b)
{
    uart_drained_us += 87u;
    for (;;) {
        ssize_t w = write(master, &b, 1);
        if (w == 1 || stop) return;
        if (w < 0 && errno != EAGAIN && errno != EINTR) return;   /* nobody listening: drop */
        usleep(1000);
    }
}

int plat_uart_rx_byte(void)
{
    uint8_t c;
    ssize_t r = read(master, &c, 1);
    return r == 1 ? c : -1;
}

void plat_cb_exchange(const uint8_t *tx, uint8_t *rx, uint32_t n)
{
    if (chessboard && n == PKT_FRAME_LEN) sim_cb_transfer(tx, rx);
    else memset(rx, 0xFF, n);                      /* nobody on the cable */
}

/* The speaker: no sound here; each tone is told on stdout ("TONE <hz> <ms> <vol>", "TONE 0 0 0"
 * for silence), as the other changes are. */
void plat_tone(uint32_t hz, uint32_t ms, uint32_t vol)
{
    printf("TONE %u %u %u\n", (unsigned)hz, (unsigned)ms, (unsigned)vol);
    fflush(stdout);
}

/* ---- the demo: the dial and the buttons, as their interrupts would report ---- */
static const uint32_t cw[4] = { 3u, 1u, 0u, 2u };
static int enc_index;
static void enc_step(int dir)
{
    enc_index = (enc_index + (dir > 0 ? 1 : 3)) & 3;
    uint32_t ab = cw[enc_index];
    pins = (pins & ~(CTL_IN_A | CTL_IN_B)) | ((ab & 2u) ? CTL_IN_A : 0u) | ((ab & 1u) ? CTL_IN_B : 0u);
    ctl_isr_encoder(plat_now_us(), ab);
}
static void button(int b, int pressed)
{
    static const uint32_t pin[3] = { CTL_IN_DIAL, CTL_IN_S400, CTL_IN_S900 };
    if (pressed) pins &= ~pin[b]; else pins |= pin[b];
    ctl_isr_buttons(plat_now_us(), 1u << b);
}

/* ---- --chessboard: commands from stdin, changes to stdout ---- */
static uint64_t press_until[CTL_BUTTONS];      /* a "press" lets go then */

/* One whole line from stdin, if one has arrived (never waits). */
static int stdin_line(char *out, size_t size)
{
    static char buf[256];
    static size_t len;
    static int closed;
    struct pollfd p = { .fd = STDIN_FILENO, .events = POLLIN, .revents = 0 };
    while (!closed && poll(&p, 1, 0) == 1) {
        char c;
        if (read(STDIN_FILENO, &c, 1) != 1) { closed = 1; break; }   /* end of input, or in the background */
        if (c == '\n') {
            while (len > 0 && (buf[len - 1] == ' ' || buf[len - 1] == '\t')) len--;
            buf[len] = '\0';
            snprintf(out, size, "%s", buf);
            len = 0;
            return 1;
        }
        if (c != '\r' && len + 1 < sizeof buf) buf[len++] = c;
    }
    return 0;
}

static void control(const char *line)
{
    static const struct { const char *name; int button; } presses[] = {
        { "press go", CTL_BTN_S900 }, { "press back", CTL_BTN_S400 }, { "press dial", CTL_BTN_DIAL },
    };
    for (size_t i = 0; i < sizeof presses / sizeof presses[0]; i++) {
        if (strcmp(line, presses[i].name) == 0) {
            button(presses[i].button, 1);
            press_until[presses[i].button] = mono_us() + 150000u;
            return;
        }
    }
    if (strncmp(line, "turn ", 5) == 0) {          /* the dial, as the demo turns it */
        int n = atoi(line + 5);
        for (int d = 0; d < abs(n); d++)
            for (int e = 0; e < 4; e++) { enc_step(n > 0 ? +1 : -1); ctl_poll(); usleep(3000); }
        return;
    }
    if (line[0] != '\0' && !sim_cb_control(line)) fprintf(stderr, "pty_board: unknown command \"%s\"\n", line);
}

/* What the four digits show, as text ('?' for a pattern no character has) */
static void digits_text(char *out)
{
    static const char chars[] = "0123456789- ";
    size_t k = 0;
    for (int i = 4; i < 8; i++) {
        uint8_t lit = (uint8_t)~tca_out[i];        /* common anode: low lights */
        char c = '?';
        for (int j = 0; chars[j] != '\0'; j++) {
            uint8_t glyph = j < 10 ? ctl_glyph((uint32_t)j) : chars[j] == '-' ? 0x40u : 0x00u;
            if ((lit & 0x7Fu) == glyph) c = chars[j];
        }
        out[k++] = c;
        if (lit & 0x80u) out[k++] = '.';
    }
    out[k] = '\0';
}

static unsigned lamps_lit(void)
{
    return ((tca_out[0] & CTL_U700_D401) ? 1u : 0u) | ((tca_out[0] & CTL_U700_D900) ? 2u : 0u) |
           ((tca_out[0] & CTL_U700_D510) ? 4u : 0u);
}

static void picture(void)
{
    static const char letters[] = ".PNBRQK?";
    for (int rank = 7; rank >= 0; rank--) {
        printf("%d ", rank + 1);
        for (int file = 0; file < 8; file++) {
            int sq = rank * 8 + file;
            uint8_t p = sim_cb.piece[sq];
            char c = letters[p & PKT_PIECE_TYPE_MASK];
            if ((p & PKT_PIECE_BLACK) && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            int r = (int)((sim_cb.red >> sq) & 1u), g = (int)((sim_cb.green >> sq) & 1u);
            printf("%c%c", c, r && g ? '#' : r ? '*' : g ? '+' : ' ');
        }
        printf("\n");
    }
    printf("  a b c d e f g h   LEDs: * red, + green, # both; ? a tag of no piece; tags bound: %u\n", (unsigned)sim_cb.nbind);
}

static void report_changes(int with_picture)
{
    static char seg_was[16];
    static unsigned lamps_was;
    static uint64_t red_was, green_was;
    static uint8_t board_was[64];
    static unsigned bound_was;
    static int first = 1;
    char seg[16];
    digits_text(seg);
    if (first || strcmp(seg, seg_was) != 0) printf("SEG \"%s\"\n", seg);
    if (first || lamps_lit() != lamps_was) printf("LAMP %X\n", lamps_lit());
    int leds = first || sim_cb.red != red_was || sim_cb.green != green_was;
    if (leds) printf("LEDS R=%016llX G=%016llX\n", (unsigned long long)sim_cb.red, (unsigned long long)sim_cb.green);
    if (with_picture && (leds || memcmp(board_was, sim_cb.piece, 64) != 0 || bound_was != sim_cb.nbind)) picture();
    snprintf(seg_was, sizeof seg_was, "%s", seg);
    lamps_was = lamps_lit();
    red_was = sim_cb.red;
    green_was = sim_cb.green;
    memcpy(board_was, sim_cb.piece, 64);
    bound_was = sim_cb.nbind;
    first = 0;
    fflush(stdout);
}

static void on_signal(int s) { (void)s; stop = 1; }

int main(int argc, char **argv)
{
    const char *link_path = NULL;
    int demo = 0, with_picture = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--demo") == 0) demo = 1;
        else if (strcmp(argv[i], "--chessboard") == 0) chessboard = 1;
        else if (strcmp(argv[i], "--picture") == 0) with_picture = 1;
        else if (strcmp(argv[i], "--link") == 0 && i + 1 < argc) link_path = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--link PATH] [--demo] [--chessboard [--picture]]\n", argv[0]);
            return 2;
        }
    }
    master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) != 0 || unlockpt(master) != 0) { perror("pty"); return 1; }
    const char *slave = ptsname(master);
    struct termios t;
    int keep = open(slave, O_RDWR | O_NOCTTY);      /* keeps the slave alive between clients */
    if (keep >= 0 && tcgetattr(keep, &t) == 0) { cfmakeraw(&t); tcsetattr(keep, TCSANOW, &t); }
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    if (link_path != NULL) {
        unlink(link_path);
        if (symlink(slave, link_path) != 0) { perror("symlink"); return 1; }
    }
    printf("%s\n", link_path != NULL ? link_path : slave);
    fflush(stdout);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    if (chessboard) {
        sim_cb_init();
        signal(SIGTTIN, SIG_IGN);                   /* in the background a read of stdin fails instead of stopping it */
    }

    uart_drained_us = mono_us();
    ctl_boot(0u, CTL_BUS_OK);
    uint64_t next_turn = mono_us() + 700000u, next_press = mono_us() + 4000000u, next_dial = mono_us() + 9000000u;
    int turns = 0, s400_down = 0, dial_down = 0;
    uint64_t release_at = 0, dial_release_at = 0;
    while (!stop) {
        ctl_poll();
        uint64_t now = mono_us();
        if (demo && now >= next_turn) {
            int dir = (turns / 10) % 2 == 0 ? +1 : -1;
            for (int e = 0; e < 4; e++) { enc_step(dir); ctl_poll(); usleep(3000); }
            turns++;
            next_turn = now + 700000u;
        }
        if (demo && !s400_down && now >= next_press) { button(CTL_BTN_S400, 1); s400_down = 1; release_at = now + 300000u; }
        if (demo && s400_down && now >= release_at) { button(CTL_BTN_S400, 0); s400_down = 0; next_press = now + 4000000u; }
        if (demo && !dial_down && now >= next_dial) { button(CTL_BTN_DIAL, 1); dial_down = 1; dial_release_at = now + 150000u; }
        if (demo && dial_down && now >= dial_release_at) { button(CTL_BTN_DIAL, 0); dial_down = 0; next_dial = now + 9000000u; }
        if (chessboard) {
            char line[256];
            while (stdin_line(line, sizeof line)) control(line);
            for (int b = 0; b < CTL_BUTTONS; b++) {
                if (press_until[b] != 0u && now >= press_until[b]) { button(b, 0); press_until[b] = 0u; }
            }
            report_changes(with_picture);
        }
        usleep(200);
    }
    if (link_path != NULL) unlink(link_path);
    if (keep >= 0) close(keep);
    close(master);
    return 0;
}

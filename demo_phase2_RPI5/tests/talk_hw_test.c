/*
 * talk_hw_test.c - make check_talk_hw: what the hardware slides rely on that a test can reach without a
 * window (deck_hw.md section 4 test 2; LANES.md, lane hw-scene).
 *
 * The deck: every window of every row lies inside its scene's phase (SYSTEM 122 s, RFID 64 s, SCAN 23 s;
 * a tree window's times count inside a segment measured from the stored search, which the loop resolves);
 * a hardware slide's SYSTEM window stays inside one stage of the tour; input_live stays in [24.0, 35.9],
 * the input board's stage clear of the glide into it, and its second display time lies inside; the VGA
 * slide's loop is the RGB raster [103, 110] and no other window enters 68-110, where the scope samples.
 * The scan's two orders (acquisition_model.c, knob scan.measured_map): each puts one square under each
 * chain and batch, and its inverse agrees for all 64 squares; the first guess is unchanged with the knob
 * off; the measured one equals the chessboard firmware's own table, read from board_map.c in the tree
 * named by --chessboard DIR, and its four reads form a row that climbs the board. The VGA model
 * (vga_signal.c, knob vga.model_follows_board): the reversed board as drawn, the corrected one only with
 * the knob and vga_signal_set_board, the same voltages on both, 0.70 V full scale (F29) and 70 pictures a
 * second (F30). The facts table's rows are well formed; tools/check_talk_facts.py checks the needles.
 * raylib is linked for vga_signal.c's drawing code; nothing opens a window.
 */
#include "visual_lab/talk/talk_deck.h"
#include "visual_lab/talk/talk_text.h"
#include "visual_lab/talk/hw_facts.h"
#include "visual_lab/tree3d/acquisition_model.h"
#include "visual_lab/tree3d/system_timeline.h"
#include "visual_lab/tree3d/vga_signal.h"
#include "visual_lab/output_map.h"
#include "visual_lab/quality.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- the deck's windows ---- */

/* The length of the phase a window plays in; -1 for the tree's segments, whose length is the stored search's. */
static double phase_seconds(TalkScene scene)
{
    return scene == TALK_SYSTEM ? LAB_SYSTEM_SECONDS : scene == TALK_RFID ? LAB_RFID_SECONDS
         : scene == TALK_SCAN ? LAB_SCAN_SECONDS : -1;
}

/* The slides that show the whole overview rather than one board of the tour. */
static bool overview_slide(const TalkSlide *s)
{
    return !strcmp(s->id, "title") || !strcmp(s->id, "sys_overview") || !strcmp(s->id, "finale");
}

static void test_windows(const TalkDeck *d)
{
    int windows = 0, tree = 0;
    for (int i = 0; i < d->count; i++) {
        const TalkSlide *s = &d->slide[i];
        if (s->kind != TALK_WINDOW) continue;
        CHECK(s->window[0].scene != TALK_NO_SCENE, "%s: a window slide without a window", s->id);
        for (int w = 0; w < 2; w++) {
            const TalkWindow *win = &s->window[w];
            if (win->scene == TALK_NO_SCENE) continue;
            windows++;
            double lo = fmin(win->begin, win->end), hi = fmax(win->begin, win->end), length = phase_seconds(win->scene);
            CHECK(isfinite(lo) && isfinite(hi), "%s window %d: a time that is not a number", s->id, w + 1);
            if (length < 0) {   /* a tree segment: negative counts back from its end, TALK_TO_END is its end */
                tree++;
                CHECK(hi <= TALK_TO_END && (lo >= 0 || lo > -LAB_TREE_SECONDS), "%s window %d: %.2f to %.2f", s->id, w + 1, lo, hi);
                continue;
            }
            CHECK(lo >= 0 && hi <= length, "%s window %d: %.2f to %.2f is outside its phase (0 to %.0f s)", s->id, w + 1, lo, hi, length);
            if (win->scene == TALK_SYSTEM && !overview_slide(s))
                CHECK(lab_system_stage(lo) == lab_system_stage(hi - 1e-3), "%s window %d: %.2f to %.2f crosses from stage %d to %d",
                      s->id, w + 1, lo, hi, lab_system_stage(lo), lab_system_stage(hi - 1e-3));
        }
    }
    printf("  %d windows inside their phases (%d on the tree, resolved from the stored search by the loop)\n", windows, tree);
}

static const TalkSlide *slide(const TalkDeck *d, const char *id)
{
    int i = talk_deck_find(d, id);
    CHECK(i >= 0, "the deck has no %s", id);
    return i >= 0 ? &d->slide[i] : NULL;
}

static void test_input_live(const TalkDeck *d)
{
    const TalkSlide *s = slide(d, "input_live");
    if (!s) return;
    const TalkWindow *w = &s->window[0];
    double lo = fmin(w->begin, w->end), hi = fmax(w->begin, w->end);
    CHECK(s->kind == TALK_WINDOW && w->scene == TALK_SYSTEM && s->window[1].scene == TALK_NO_SCENE, "input_live: one SYSTEM window");
    CHECK(lo >= 24.0 && hi <= 35.9, "input_live: %.2f to %.2f leaves [24.0, 35.9]", lo, hi);
    CHECK(lab_system_stage(lo) == SYS_SENSOR && lab_system_stage(hi) == SYS_SENSOR, "input_live: %.2f to %.2f is not all the input board's stage", lo, hi);
    CHECK(lo >= lab_system_stage_begin(SYS_SENSOR) + 2, "input_live: %.2f is inside the 2 s glide from the control board", lo);
    CHECK(s->end == TALK_END_PINGPONG, "input_live: not ping-pong");
    CHECK(s->second_time[0] >= lo && s->second_time[0] <= hi, "input_live: the second display's %.2f is outside the window", s->second_time[0]);
    printf("  input_live: SYSTEM %.1f to %.1f, back and forth; the second display at %.1f\n", lo, hi, s->second_time[0]);
}

static void test_vga_loop(const TalkDeck *d)
{
    const TalkSlide *s = slide(d, "vga_adapter");
    if (!s) return;
    const TalkWindow *seat = &s->window[0], *loop = &s->window[1];
    double lo = fmin(loop->begin, loop->end), hi = fmax(loop->begin, loop->end);
    CHECK(seat->scene == TALK_SYSTEM && loop->scene == TALK_SYSTEM, "vga_adapter: two SYSTEM windows");
    CHECK(lo >= VGA_RGB_END && hi <= VGA_SCOPE_END, "vga_adapter: the loop %.2f to %.2f leaves the RGB raster [%.0f, %.0f]", lo, hi, VGA_RGB_END, VGA_SCOPE_END);
    CHECK(s->end == TALK_END_LOOP, "vga_adapter: the second window does not loop");
    CHECK(fmax(seat->begin, seat->end) < VGA_RGB_BEGIN, "vga_adapter: the seating window reaches the raster");
    CHECK(s->second_time[0] >= lo && s->second_time[0] <= hi, "vga_adapter: the second display's %.2f is not in the loop", s->second_time[0]);
    int others = 0;
    for (int i = 0; i < d->count; i++)
        for (int w = 0; w < 2; w++) {
            const TalkWindow *win = &d->slide[i].window[w];
            if (d->slide[i].kind != TALK_WINDOW || win->scene != TALK_SYSTEM || win == loop) continue;
            double a = fmin(win->begin, win->end), b = fmax(win->begin, win->end);
            CHECK(b < VGA_RGB_BEGIN || a >= VGA_SCOPE_END, "%s window %d: %.2f to %.2f enters 68-110, where the scope samples", d->slide[i].id, w + 1, a, b);
            others++;
        }
    printf("  vga_adapter: loop SYSTEM %.1f to %.1f; %d other SYSTEM windows clear of 68-110\n", lo, hi, others);
}

/* ---- the scan's two orders ---- */

/* The firmware's table (chessboard_play/source/app/board_map.c): each chain's boards' lower-left square
 * (file, rank) and each antenna's (file, rank) inside its board, read as the C source has them. */
typedef struct { int origin[4][4][2], offset[4][2]; } BoardMap;

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = size >= 0 ? malloc((size_t)size + 1) : NULL;
    if (text) text[fread(text, 1, (size_t)size, f)] = 0;
    fclose(f);
    return text;
}

/* Comments out (their "CS0", "A0" would read as numbers), then count numbers after "name ... =". */
static bool numbers_after(char *text, const char *name, int *out, int count)
{
    for (char *p = text; (p = strstr(p, "/*"));) {
        char *end = strstr(p + 2, "*/");
        if (!end) return false;
        memset(p, ' ', (size_t)(end + 2 - p));
    }
    for (char *p = text; (p = strstr(p, "//"));) while (*p && *p != '\n') *p++ = ' ';
    char *at = strstr(text, name);
    if (!at || !(at = strchr(at, '='))) return false;
    for (int n = 0; n < count; n++) {
        while (*at && !isdigit((unsigned char)*at) && *at != ';') at++;
        if (!isdigit((unsigned char)*at)) return false;
        out[n] = (int)strtol(at, &at, 10);
    }
    return true;
}

static bool read_board_map(const char *path, BoardMap *map)
{
    char *text = read_text(path);
    if (!text) return false;
    bool ok = numbers_after(text, "board_origin[", &map->origin[0][0][0], 32) && numbers_after(text, "antenna_offset[", &map->offset[0][0], 8);
    free(text);
    return ok;
}

/* The firmware's square (rank * 8 + file, a1 = 0) for a chain, a board (chip select) and an antenna. */
static int firmware_square(const BoardMap *map, int chain, int board, int antenna)
{
    const int *o = map->origin[chain][board], *a = map->offset[antenna];
    return (o[1] + a[1]) * 8 + o[0] + a[0];
}

/* One order: one square under each chain and batch, the inverse for every square, and the batches in which
 * a square counts as read. measured: the knob is on and map is the firmware's table; else the first guess. */
static void check_order(bool measured, const BoardMap *map)
{
    const char *name = measured ? "measured" : "first guess";
    int seen[64] = { 0 };
    for (int batch = 0; batch < 16; batch++)
        for (int chain = 0; chain < 4; chain++) {
            int square = acq_square_for_batch(batch, chain), board = batch / 4, antenna = batch % 4;
            CHECK(square >= 0 && square < 64, "%s: batch %d chain %d gives %d", name, batch, chain, square);
            if (square < 0 || square >= 64) continue;
            seen[square]++;
            CHECK(acq_batch_for_square(square) == batch, "%s: square %d is batch %d, the inverse says %d", name, square, batch, acq_batch_for_square(square));
            int want = measured ? firmware_square(map, chain, board, antenna) : (chain * 2 + antenna / 2) * 8 + board * 2 + antenna % 2;
            CHECK(square == want, "%s: chain %d board %d antenna %d reads %c%d, %s %c%d", name, chain, board, antenna,
                  'a' + square % 8, 1 + square / 8, measured ? "the firmware says" : "the show had", 'a' + want % 8, 1 + want / 8);
        }
    for (int square = 0; square < 64; square++) {
        CHECK(seen[square] == 1, "%s: square %d is read %d times", name, square, seen[square]);
        int batch = acq_batch_for_square(square), chain = measured ? square % 8 / 2 : square / 16;
        CHECK(acq_square_for_batch(batch, chain) == square, "%s: square %d, batch %d, chain %d gives %d back", name, square, batch, chain, acq_square_for_batch(batch, chain));
        for (int done = 0; done <= 16; done++) {
            double elapsed = done * ACQ_SCAN_SECONDS / 16 + 1e-6;
            CHECK(acq_revealed(square, elapsed) == (batch < done), "%s: square %d after %d batches", name, square, done);
        }
    }
}

static void test_scan_orders(const char *chessboard)
{
    BoardMap map = { 0 };
    char path[1024];
    snprintf(path, sizeof path, "%s/source/app/board_map.c", chessboard && *chessboard ? chessboard : "(none)");
    bool have = chessboard && *chessboard && read_board_map(path, &map);
    CHECK(have, "cannot read the firmware's table %s (make check_talk_hw: LAB_CHESSBOARD_FW names the chessboard firmware)", path);

    /* The firmware's own table: 64 squares, each once. */
    if (have) {
        int seen[64] = { 0 }, bad = 0;
        for (int c = 0; c < 4; c++) for (int b = 0; b < 4; b++) for (int a = 0; a < 4; a++) {
            int square = firmware_square(&map, c, b, a);
            if (square < 0 || square >= 64) bad++; else seen[square]++;
        }
        for (int square = 0; square < 64; square++) bad += seen[square] != 1;
        CHECK(!bad, "the firmware's table in %s does not cover the 64 squares once each", path);
    }

    lab_quality_toggle_original();                       /* every knob at its original: the first guess */
    CHECK(lab_quality("scan.measured_map", 0) == 0, "the original preset still has the measured map");
    check_order(false, &map);
    lab_quality_toggle_original();                       /* back to LAB_QUALITY: scan.measured_map = 1 */
    CHECK(lab_quality("scan.measured_map", 0) == 1, "LAB_QUALITY did not turn the measured map on");
    if (have) {
        check_order(true, &map);
        /* The four reads of a batch stand in one rank, one chain on each pair of files, and climb. */
        int last = -1;
        for (int batch = 0; batch < 16; batch++) {
            int rank = acq_square_for_batch(batch, 0) / 8;
            for (int chain = 0; chain < 4; chain++) {
                int square = acq_square_for_batch(batch, chain);
                CHECK(square / 8 == rank && square % 8 / 2 == chain, "measured: batch %d chain %d reads %c%d", batch, chain, 'a' + square % 8, 1 + square / 8);
            }
            CHECK(rank >= last, "measured: batch %d goes back down to rank %d", batch, rank + 1);
            last = rank;
        }
        printf("  the scan: the first guess with the knob off; with scan.measured_map the firmware's own table (%s), rows climbing\n", path);
    }
}

/* ---- the VGA model's two boards ---- */

/* What the model makes of a one-colour picture at the start of the red raster (SYSTEM 68 s). */
static VgaTelemetry sample_red(unsigned char red)
{
    Image image = GenImageColor(32, 24, (Color){ red, 0, 0, 255 });
    VgaTelemetry v;
    vga_signal_sample_raster_window(image, 68.0, &v);
    UnloadImage(image);
    return v;
}

static void test_vga_model(void)
{
    double reversed_volts[64];
    lab_quality_toggle_original();                       /* the knob at its original 0 */
    vga_signal_set_board(LAB_BOARD_CORRECTED);
    for (unsigned c = 0; c < 64; c++) {
        CHECK(vga_reverse6(c) == lab_reverse6(c), "knob off: code %u goes out as %u, not reversed", c, vga_reverse6(c));
        reversed_volts[c] = vga_dac_voltage(vga_reverse6(c));
        if (c) CHECK(reversed_volts[c] > reversed_volts[c - 1], "reversed board: code %u is not brighter than %u", c, c - 1);
    }
    VgaTelemetry off = sample_red(128);                  /* code 32: only the top bit */
    CHECK(off.valid && off.scan_active && off.current_physical[0] == 1, "knob off: red 128 goes out as %u, not on bit 0", off.current_physical[0]);
    CHECK(vga_signal_led_on(0, 0, &off) && !vga_signal_led_on(0, 5, &off), "knob off: red 128 must light GPIO %d's lamp", vga_leds[0].gpio);
    lab_quality_toggle_original();                       /* the knob on (LAB_QUALITY) */
    for (unsigned c = 0; c < 64; c++) {
        CHECK(vga_reverse6(c) == c, "corrected board: code %u goes out as %u, not as it is", c, vga_reverse6(c));
        CHECK(vga_dac_voltage(vga_reverse6(c)) == reversed_volts[c], "corrected board: code %u gives %.6f V, the reversed %.6f V",
              c, vga_dac_voltage(vga_reverse6(c)), reversed_volts[c]);
    }
    VgaTelemetry on = sample_red(128);
    CHECK(on.current_physical[0] == 32 && on.current_logical[0] == 32, "corrected board: red 128 goes out as %u", on.current_physical[0]);
    CHECK(vga_signal_led_on(0, 5, &on) && !vga_signal_led_on(0, 0, &on), "corrected board: red 128 must light GPIO %d's lamp", vga_leds[5].gpio);
    CHECK(on.current_volts[0] == off.current_volts[0], "the two boards give red 128 %.6f and %.6f V", on.current_volts[0], off.current_volts[0]);
    CHECK(vga_signal_net_active("R5", &on) && !vga_signal_net_active("R0", &on), "corrected board: the copper of R5 carries red 128");
    vga_signal_set_board(LAB_BOARD_REVERSED);            /* the knob on, the reversed board fitted */
    for (unsigned c = 0; c < 64; c++) CHECK(vga_reverse6(c) == lab_reverse6(c), "reversed board fitted: code %u goes out as %u", c, vga_reverse6(c));
    vga_signal_set_board(LAB_BOARD_CORRECTED);
    CHECK(vga_reverse6(1) == 1, "the corrected board again");
    char full[16];
    snprintf(full, sizeof full, "%.2f", vga_dac_voltage(vga_reverse6(63)));
    CHECK(!strcmp(full, "0.70"), "full scale is %s V, the caption says 0.70 V (F29)", full);
    CHECK(fabs(VGA_PIXEL_CLOCK_HZ / (VGA_H_TOTAL * VGA_V_TOTAL) - 70) < 1e-9, "189 MHz over 2160 x 1250 is not 70 a second (F30)");
    CHECK(VGA_H_TOTAL == VGA_H_ACTIVE + VGA_H_FRONT + VGA_H_SYNC + VGA_H_BACK, "the line is not 1600 + 64 + 192 + 304 clocks");
    printf("  the VGA model: reversed board as drawn; corrected only with vga.model_follows_board; equal volts; full scale %s V; %.1f Hz\n",
           full, VGA_PIXEL_CLOCK_HZ / (VGA_H_TOTAL * VGA_V_TOTAL));
}

/* ---- the facts table ---- */

static bool fact_id(const char *id)
{
    if (id[0] != 'F' || !isdigit((unsigned char)id[1]) || !isdigit((unsigned char)id[2])) return false;
    if (!id[3]) return true;
    if (id[3] != '-' || !id[4]) return false;
    for (const char *p = id + 4; *p; p++) if (!isupper((unsigned char)*p) && !isdigit((unsigned char)*p)) return false;
    return true;
}

static void test_facts(void)
{
    int facts = 0;
    for (int i = 0; i < HW_FACT_ROWS; i++) {
        const HwFact *f = &hw_facts[i];
        CHECK(f->id && f->text && f->file && f->needle && *f->text && *f->file && *f->needle, "row %d: an empty field", i);
        if (!f->id || !f->text || !f->file) continue;
        CHECK(fact_id(f->id), "row %d: the id %s is not F, two digits and maybe -WORD", i, f->id);
        CHECK(f->file[0] != '/' && !strstr(f->file, ".."), "%s: %s is not a path inside the trees", f->id, f->file);
        CHECK(!strcmp(hw_fact_text(f->id), f->text), "%s: two texts, \"%s\" and \"%s\"", f->id, hw_fact_text(f->id), f->text);
        bool first = true;
        for (int j = 0; j < i; j++) if (!strcmp(hw_facts[j].id, f->id)) first = false;
        facts += first;
    }
    for (int n = 1; n <= 33; n++) {
        char id[8];
        snprintf(id, sizeof id, "F%02d", n);
        if (n != 32) CHECK(hw_fact_text(id) != NULL, "%s of deck_hw.md 2.13 has no row", id);
    }
    CHECK(hw_fact_text("F24") && !strcmp(hw_fact_text("F24"), HW_SWEEP_RATE), "the sweep rate is not read from HW_SWEEP_RATE");
    CHECK(hw_fact_text("F23-IN") && !strcmp(hw_fact_text("F23-IN"), HW_POWER_IN), "the power input is not read from HW_POWER_IN");
    CHECK(hw_fact_text("F99") == NULL && hw_fact_text(NULL) == NULL, "an id that is not there has a text");
    printf("  the facts table: %d facts in %d rows (the needles: tools/check_talk_facts.py)\n", facts, HW_FACT_ROWS);
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *chessboard = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--chessboard") && i + 1 < argc) chessboard = argv[++i];
        else { printf("usage: talk_hw_test --chessboard DIR\n"); return 2; }
    }
    /* The knobs from the environment only, not from this folder's config/quality.conf. */
    setenv("LAB_QUALITY_FILE", "/nonexistent/quality.conf", 1);
    setenv("LAB_QUALITY", "scan.measured_map=1,vga.model_follows_board=1", 1);
    unsetenv("LAB_QUALITY_PRESET");
    unsetenv("LAB_TALK_DECK_ALL");
    lab_quality_init(NULL);
    talk_text_load("config/talk_text.conf", "config/talk.conf");
    const TalkDeck *every = talk_deck_all();
    printf("the deck (every row: %d)\n", every->count);
    test_windows(every);
    test_input_live(every);
    test_vga_loop(every);
    printf("the scan's two orders\n");
    test_scan_orders(chessboard);
    printf("the VGA adapter's two boards\n");
    test_vga_model();
    printf("the facts\n");
    test_facts();
    printf("talk_hw_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

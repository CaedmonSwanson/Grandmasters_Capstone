/*
 * page_ctrl_scan.c - the overlay of the window slide ctrl_scan, "Board Scan" (SCAN 5.0 to 22.99: the four
 * chains read the 64 squares sweep after sweep at the firmware's pace, one sweep in about 5 s).
 *
 * The chessboard shown is the live one (live_board.h, the page's publish hook): the pieces the real
 * chessboard reads now, or the start position without it; the second display gets the same board and
 * runs the same paced model (acquisition_model.c), so both CRTs show one sweep.
 *
 * At the top, a TIMESCALE: how much of the board's time one second on the CRT shows. It is computed each
 * frame from the scene's pace (full_board_board_ms_per_s: the knob scan.board_ms_per_s, board milliseconds
 * a scene second) and the rate the talk plays the slide at (the snapshot's playback_rate, the engine's own
 * figure, so the talk's animation speed is in it); while the slide is held or paused it keeps the last
 * running figure. On the left, a CARD on the RFID multiplexing: four chains read at once, a chain's four
 * boards share its buses and are picked by their chip selects, a board's four antennas by S0/S1 through a
 * 2-to-4 demux and their FETs, and the steps of one read. On the right, while the chains read, a live
 * TABLE of each chain's read (its board's chip select, the antenna, the square, the step), from the same
 * model the scene draws (full_board_scan_reads). Every claim is a row of TK/hw_facts.h (F07, F24, F28,
 * F33, F36, F38 to F41). With the knob at its original 0 (the old modelled sweep) the top line is the old
 * one and there is no live table.
 * deck_hw.md 2.9 is the design.
 */
#include "../hw_captions.h"
#include "../hw_facts.h"
#include "../live_board.h"
#include "../talk_kit.h"
#include "../../tree3d/full_board.h"

#include <stdio.h>

/* The timescale line, from the pace and the playback rate the engine reports. */
static void timescale(const TalkPageContext *ctx, float ms_per_s)
{
    const TalkKit *k = kit();
    static double rate = 1;          /* the last running rate: a held or paused frame keeps it */
    double now = ctx->snapshot ? ctx->snapshot->playback_rate : 0;
    if (now > 0) rate = now;
    double board_ms = ms_per_s * rate, slower = 1000.0 / board_ms;   /* board ms in one wall second */
    char line[128];
    snprintf(line, sizeof line, slower >= 10 ? "TIMESCALE: 1 s HERE = %.0f ms ON THE BOARD (%.0fx SLOWER)"
                                             : "TIMESCALE: 1 s HERE = %.0f ms ON THE BOARD (%.1fx SLOWER)", board_ms, slower);
    /* mono 24, or 22 when it would reach the layer buttons (x 1070) */
    float px = kit_measure(k->mono, line, 24).x <= 1070 - 24 - 280 ? 24 : KIT_NOTE;
    hw_line(line, 280, 110, px, k->cyan, 0.5f);
}

/* The four chains' reads now, as a table: chain, chip select, antenna, square, step. Canvas
 * coordinates, drawn in the page's block, whose origin is the safe area's top (canvas y 96). */
static void chain_table(const TalkPageContext *ctx, const FullBoardRead r[4])
{
    const TalkKit *k = kit();
    static const char *const steps[FULL_BOARD_STEPS] = { "FIELD OFF, 2 ms", "S0/S1 OVER I2C", "SETTLE, 2 ms", "FIELD ON, 5 ms", "WUPA" };   /* F28, F39, F40 */
    float a = hw_in(1.0f);           /* it comes in as a CARD does */
    if (a <= 0) return;
    Rectangle canvas = { 1040, 164, 520, 196 };
    hw_keep_clear(canvas, "the chains' live table");
    Rectangle box = { canvas.x, canvas.y - (96 - ctx->safe.y) + (1 - a) * HW_RISE, canvas.width, canvas.height };
    kit_flatten(box);
    DrawRectangleRec(box, kit_alpha(k->panel, 0.94f * a));
    DrawRectangleLinesEx(box, 1, kit_alpha(k->rule, a));
    DrawRectangleRec((Rectangle){ box.x, box.y, 4, box.height }, kit_alpha(k->mint, a));
    kit_text(k->mono, "CHAIN  BOARD  ANTENNA  STEP", box.x + 20, box.y + 12, KIT_NOTE, kit_alpha(k->muted, a));
    for (int c = 0; c < 4; c++) {
        float y = box.y + 50 + c * 34;
        char head[48], step[48];
        if (r[c].read < 0) {
            snprintf(head, sizeof head, "A%d", c);
            snprintf(step, sizeof step, "PAUSE, 2 ms");                                              /* F41 */
        } else {
            int board = r[c].read / 4, antenna = r[c].read % 4;
            snprintf(head, sizeof head, "A%d     CS%d    Y%d %c%c", c, board, antenna, 'a' + r[c].square % 8, '1' + r[c].square / 8);
            if (r[c].step == FULL_BOARD_WUPA) snprintf(step, sizeof step, r[c].tag ? "WUPA: A TAG" : "WUPA: NO ANSWER");
            else snprintf(step, sizeof step, "%s", steps[r[c].step]);
        }
        Color colour = r[c].read < 0 ? k->muted : r[c].step >= FULL_BOARD_GUARD ? (r[c].tag && r[c].step == FULL_BOARD_WUPA ? k->gold : k->mint) : k->cyan;
        kit_text(k->mono, head, box.x + 20, y, KIT_NOTE, kit_alpha(k->ink, a));
        kit_text(k->mono, step, box.x + 20 + kit_measure(k->mono, "CHAIN  BOARD  ANTENNA  ", KIT_NOTE).x, y, KIT_NOTE, kit_alpha(colour, a));
    }
}

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    float ms_per_s = full_board_board_ms_per_s();
    if (ms_per_s > 0) timescale(ctx, ms_per_s);
    else {
        char rate[64], line[128];
        snprintf(line, sizeof line, "ONE SWEEP, SLOWED.  THE TEAM'S FIGURE: %s.", hw_upper(HW_SWEEP_RATE, rate, sizeof rate));  /* F24 */
        float px = kit_measure(k->mono, line, 24).x <= 1070 - 24 - 280 ? 24 : KIT_NOTE;
        hw_line(line, 280, 110, px, k->cyan, 0.5f);
    }

    static const char *const mux[5] = {
        "4 chains at once: own task, SPI and I2C bus",         /* F07, F33 */
        "4 boards a chain share them; CS0-CS3 picks one",      /* F38 */
        "4 antennas a board: S0/S1 into a 2-to-4 demux",       /* F36, F39 */
        "that turns on the chosen antenna's FETs",             /* F39 */
        "Field off 2 ms, switch, settle 2 ms, on 5 ms, WUPA",  /* F28, F40 */
    };
    hw_card((Rectangle){ 24, 164, 600, 232 }, k->mint, 0.8f, "RFID MULTIPLEXING", "4 x 4 x 4 = 64 SQUARES", mux, 5);
    FullBoardRead reads[4];      /* the live table needs the paced scan (full_board_scan_reads is 0 without it) */
    if (ctx->snapshot && ctx->snapshot->phase_time < 20 && full_board_scan_reads(ctx->snapshot, reads) == 4) chain_table(ctx, reads);
    hw_end();
}

const TalkPage page_ctrl_scan = { .id = "ctrl_scan", .overlay = overlay, .publish = live_board_publish,
                                  .needs = "the SCAN scene and the live chessboard (the start position without it)" };

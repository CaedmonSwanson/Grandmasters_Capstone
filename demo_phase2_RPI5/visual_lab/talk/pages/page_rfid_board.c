/*
 * page_rfid_board.c - the overlay of the window slide rfid_board, "The RFID board" (RFID 40.0 to
 * 63.95, looped: one real board, from a low view of one antenna up to the overhead view, its four
 * copper layers one by one, then down again around the tag while the reply's bytes finish; the
 * camera circles all the while. Until the user's round 2 (2026-12-07) it stopped at 49.9).
 *
 * It draws one CARD in the free space under the scene's READER / TAG panel (what the board is: four
 * antennas and one reader, its size and layers, sixteen of them under the 64 squares), and, as the
 * board comes to rest overhead, two call-outs: the reader chip (U100) and the antenna whose field is
 * shown. Every claim is a row of TK/hw_facts.h (F01, F02, F03, F31, F36). The header carries the
 * title; the scene's own toggle buttons are hidden by the talk. deck_hw.md 2.12 is the design.
 *
 * The team's feedback (2026-12-06, round 1: "Slide 5: Remove instantaneous section"): on entering, the
 * page has the scene leave the READER / TAG panel's INSTANTANEOUS block out (the readings of the one
 * instant the slide's clock stops at); rfid_field, the next RFID slide, puts it back. The panel then
 * ends at canvas y 583, and the card sits 29 px under it, as it does under the full panel elsewhere.
 */
#include "../hw_captions.h"
#include "../talk_kit.h"
#include "../../tree3d/rfid_diagnostics.h"

#include <stddef.h>

#define REST 9.3f    /* slide seconds: the call-outs come in as the board comes to rest overhead */

static void enter(const TalkPageContext *ctx)
{
    (void)ctx;
    rfid_diagnostics_show_instantaneous(false);
}

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    static const char *const lines[2] = { "100 x 100 mm, four copper layers", "16 boards make the 64 squares" };  /* F31, F01, F02 */
    hw_card((Rectangle){ 1095, 612, 480, 160 }, k->mint, 1.0f, "THE RFID BOARD", "4 ANTENNAS, 1 READER", lines, 2);  /* F03, F36 */

    static const HwCallout reader = { { 24, 206, 500, 72 }, "ST25R100 READER", "one chip serves the board's four antennas",
                                      { 108, 247, 172, 255 }, REST, 0, false };                                  /* F03 */
    static const HwCallout antenna = { { 548, 206, 500, 72 }, "ANTENNA", "one under each square, switched in one at a time",
                                       { 108, 247, 172, 255 }, REST + 0.2f, 0, false };                          /* F36 */
    Vector2 at;
    hw_callout(&reader, hw_rfid_part("U100", 0, &at) ? &at : NULL);
    hw_callout(&antenna, hw_rfid_point((Vector3){ -27.5f, -27.5f, 0.8f }, &at) ? &at : NULL);   /* the active coil (rfid.c) */
    hw_end();
}

const TalkPage page_rfid_board = { .id = "rfid_board", .enter = enter, .overlay = overlay,
                                   .needs = "the RFID scene's board (visual_lab/assets/boards/rfid.pcbviz)" };

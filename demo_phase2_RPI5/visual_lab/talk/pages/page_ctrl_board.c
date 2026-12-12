/*
 * page_ctrl_board.c - the overlay of the window slide ctrl_board, "Chessboard control board"
 * (SYSTEM 8.0 to 21.99: the camera flies to the board, then its copper layer by layer).
 *
 * It draws the slide's TITLE with the copper layer on show and three call-outs on the board's parts:
 * the PSoC 62 (U100), the FFC ports (J200) and the RJ45 to the input board (J400). The ribbons light
 * with the sweep's data in the scene itself (knob system.ffc_pinout, tree3d/system_scene.c); the pins'
 * key and the strip of three facts under the board are gone (the user, 2026-12-07). The chessboard
 * is the live one, as on ctrl_scan (live_board.h): the ribbons carry its reads. Every claim is a
 * row of TK/hw_facts.h (F01, F05, F06, F16, F17, F34), which tools/check_talk_facts.py checks against
 * the firmware. deck_hw.md 2.9 and 2.4 are the design.
 */
#include "../hw_captions.h"
#include "../hw_facts.h"
#include "../live_board.h"
#include "../talk_kit.h"
#include "../../tree3d/system_scene.h"

static void overlay(const TalkPageContext *ctx)
{
    hw_begin(ctx);
    hw_title(lab_system_nodes[SYS_CHESS].copper_layers, ctx->snapshot ? lab_system_visible_layer(ctx->snapshot) : 0);

    static const HwCallout mcu = { { 1100, 120, 440, 72 }, "PSoC 62  U100", "CY8C624AAZI-S2D44, FreeRTOS", { 108, 247, 172, 255 }, 2.5f, 0, false };  /* F05, F06 */
    static const HwCallout ffc = { { 1180, 230, 380, 72 }, "4 FFC PORTS", "one chain of 4 RFID boards each", { 108, 247, 172, 255 }, 3.2f, 0, false };       /* F01, F16 */
    static const HwCallout rj45 = { { 24, 200, 420, 72 }, "RJ45 TO THE INPUT BOARD", "two wires and two grounds", { 108, 247, 172, 255 }, 3.9f, 0, false };  /* F17, F34 */
    Vector2 at;
    hw_callout(&mcu, hw_system_part(SYS_CHESS, "U100", 0, &at) ? &at : NULL);
    hw_callout(&ffc, hw_system_part(SYS_CHESS, "J200", 1, &at) ? &at : NULL);
    hw_callout(&rj45, hw_system_part(SYS_CHESS, "J400", 0, &at) ? &at : NULL);
    hw_end();
}

const TalkPage page_ctrl_board = { .id = "ctrl_board", .overlay = overlay, .publish = live_board_publish,
                                   .needs = "the SYSTEM scene's control board (visual_lab/assets/boards/chessboard.pcbviz)" };

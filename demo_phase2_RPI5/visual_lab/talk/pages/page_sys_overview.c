/*
 * page_sys_overview.c - the overlay of the window slide sys_overview, "Every board" (SYSTEM 0 to 4,
 * the pull-back from the chessboard to the whole system, then 4 to 8 looped: the overview, every
 * link lit, the VGA adapter seated).
 *
 * It draws the slide's TITLE and, once the pull-back has settled (3.6 s), seven call-outs, one
 * every 0.4 s, in fixed places around the overview: the RFID boards, the control board, the input
 * board, the power board, the Pi 5 with its adapter, the main CRT and, with a dashed leader to the
 * Pi 5's Ethernet port, the second display, which the show's model does not draw (deck_hw.md 2.6); in
 * the real layout (system.real_layout) the scene draws it and the leader goes to the Pi 3B+, and an
 * eighth call-out names the second CRT. The leaders end on the scene's own points, projected every
 * frame. Every claim is a row of TK/hw_facts.h (F01, F08, F11-F15, F19, F22, F23); the power board's
 * input is the team's figure, read from HW_POWER_IN; the CRTs' sizes, 19 in (main) and 14 in (second),
 * are the user's (2026-12-09). deck_hw.md 2.11 and 2.4 are the design.
 */
#include "../hw_captions.h"
#include "../hw_facts.h"
#include "../live_board.h"
#include "../talk_kit.h"
#include "../../tree3d/crt_model.h"
#include "../../tree3d/system_scene.h"

#include <stdio.h>

static Vector3 node(int id)
{
    return system_scene_node(id);   /* where the scene drew it: the show's places or the real layout */
}

/* The middle of a CRT glass's lower edge: where a CRT's leader ends. */
static Vector3 glass_foot(CrtScreen glass)
{
    return (Vector3){ (glass.corners[2].x + glass.corners[3].x) / 2, (glass.corners[2].y + glass.corners[3].y) / 2,
                      (glass.corners[2].z + glass.corners[3].z) / 2 };
}

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    hw_title(0, 0);

    char power[64];
    snprintf(power, sizeof power, "%s in, 5 V and 3.3 V out", HW_POWER_IN);   /* F23, F23-IN */
    HwCallout callouts[8] = {
        { { 60, 900, 420, 72 }, "RFID BOARDS x16", "read the tag under every square", k->mint, 3.6f, 0, false },                 /* F01, F03 */
        { { 240, 430, 480, 72 }, "CHESSBOARD CONTROL BOARD", "scans 64 squares, lights their LEDs", k->mint, 4.0f, 0, false },   /* F02, F08 */
        { { 430, 320, 400, 72 }, "INPUT BOARD", "dial, buttons, digits; the bridge to USB", k->mint, 4.4f, 0, false },            /* F12, F14 */
        { { 520, 900, 420, 72 }, "POWER BOARD", power, k->gold, 4.8f, 0, false },
        { { 850, 200, 480, 72 }, "RASPBERRY PI 5 + VGA ADAPTER", "the game, the engine, the graphics", k->cyan, 5.2f, 0, false },  /* F15, F21 */
        { { 1130, 640, 400, 72 }, "MAIN CRT 19 IN", "1600 x 1200 at 70 Hz", k->cyan, 5.6f, 0, false },                            /* F15; 19 in: the user */
        { { 1040, 760, 500, 72 }, "SECOND DISPLAY", "Pi 3B+, adapter and CRT, over Ethernet", k->cyan, 6.0f, 0, true },          /* F19, F20, F22 */
        { { 60, 640, 380, 72 }, "SECOND CRT 14 IN", "1024 x 768 at 60 Hz", k->cyan, 6.4f, 0, false },                            /* F22; 14 in: the user */
    };
    int shown = 7;   /* the eighth, the second CRT, where the scene draws it */
    /* The real layout (system.real_layout): the boards as they stand on the table, the Pi 3B+ and the
     * second CRT drawn. The boxes go where the parts are: the left column's on the left, the board's
     * on the right, the main CRT's above right, the second CRT's left of it (system.crt_sizes: the 14 in
     * on the left of the 19 in); the second display's leader is solid, to the Pi 3B+. */
    Vector3 second_pi = { 0 };
    CrtScreen second_glass = { 0 };
    if (system_scene_second_display(&second_pi, NULL)) {
        static const Rectangle boxes[7] = { { 1230, 990, 340, 72 }, { 1150, 640, 420, 72 }, { 60, 1010, 420, 72 },
                                            { 60, 740, 420, 72 }, { 60, 830, 480, 72 }, { 1000, 420, 400, 72 },
                                            { 60, 920, 500, 72 } };
        for (int i = 0; i < 7; i++) callouts[i].box = boxes[i];
        callouts[6].dashed = false;
        if (system_scene_second_crt(&second_glass, NULL)) shown = 8;
    }
    Vector3 pi = node(SYS_PI);
    Vector3 second = callouts[6].dashed ? (Vector3){ pi.x + 36, pi.y - 18.5f, pi.z + 8.6f }   /* the Pi 5's Ethernet port (system_scene.c, ports[2]) */
                                        : second_pi;
    const Vector3 anchors[8] = {
        { 0, -220, 11 },                                   /* the array's near edge */
        node(SYS_CHESS), node(SYS_SENSOR), node(SYS_POWER), pi, glass_foot(crt_model_screen(node(SYS_CRT), 1, 0)), second,
        glass_foot(second_glass),
    };
    for (int i = 0; i < shown; i++) {
        Vector2 at;
        hw_callout(&callouts[i], hw_system_point(anchors[i], &at) ? &at : NULL);
    }
    hw_end();
}

/* publish: the overview's chessboard is the live one (live_board.h) */
const TalkPage page_sys_overview = { .id = "sys_overview", .overlay = overlay, .publish = live_board_publish,
                                     .needs = "the SYSTEM scene (visual_lab/assets/boards/*.pcbviz)" };

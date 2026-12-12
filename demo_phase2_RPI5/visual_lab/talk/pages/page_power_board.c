/*
 * page_power_board.c - the overlay of the window slide power_board, "Power board" (SYSTEM 38.0
 * to 51.99: the power board, then its two copper layers one by one).
 *
 * It draws the slide's TITLE with the copper layer on show, a STRIP of the three rails in gold
 * (the input, the buck converter's 5 V, the regulator's 3.3 V) and three call-outs on the parts
 * that make them: the buck TPS543820 (U300), the regulator TLV1117LV33 (U200) and the RJ45 that
 * carries the rails out (J602). Every claim is a row of TK/hw_facts.h (F23, F35); the input voltage
 * is the team's written figure and is read from HW_POWER_IN, so OPEN.md A9's fall-back is one
 * edit there. deck_hw.md 2.9 and 2.4 are the design.
 */
#include "../hw_captions.h"
#include "../hw_facts.h"
#include "../talk_kit.h"
#include "../../tree3d/system_scene.h"

#include <stdio.h>

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    hw_title(lab_system_nodes[SYS_POWER].copper_layers, ctx->snapshot ? lab_system_visible_layer(ctx->snapshot) : 0);

    char in[48], buck_job[64], rails[80];
    const HwCell cells[3] = {
        { "IN", hw_upper(HW_POWER_IN, in, sizeof in), "barrel jack J400" },               /* F23-IN, F35 */
        { "BUCK  TPS543820", "5 V", "switches at 2.2 MHz, 1 uH coil" },                     /* F23 */
        { "LDO  TLV1117LV33", "3.3 V", "from the 5 V rail" },                               /* F23 */
    };
    hw_strip(cells, (const float[3]){ 2.0f, 2.4f, 2.8f }, k->gold);

    snprintf(buck_job, sizeof buck_job, "%s to 5 V", HW_POWER_IN);
    snprintf(rails, sizeof rails, "3.3 V, 5 V, %s and ground", HW_POWER_IN);
    /* Stacked as their parts lie on the board (the RJ45 farthest up, the buck lowest), so the three
     * leaders run side by side and never cross; they appear in the order the power flows. */
    HwCallout buck = { { 24, 620, 380, 72 }, "BUCK TPS543820", buck_job, k->gold, 3.0f, 0, false };
    HwCallout ldo = { { 24, 470, 380, 72 }, "LDO TLV1117LV33", "5 V to 3.3 V", k->gold, 3.6f, 0, false };
    HwCallout out = { { 24, 320, 380, 72 }, "RJ45 POWER OUT", rails, k->gold, 4.2f, 0, false };
    if (system_scene_second_display(NULL, NULL)) {
        /* The real layout (system.real_layout): the board turned so that J602 faces the control board, on
         * the right of the picture; its call-out goes there, the buck's above the regulator's on the left. */
        buck.box.y = 470;
        ldo.box.y = 620;
        out.box = (Rectangle){ 1196, 700, 380, 72 };
    }
    Vector2 at;
    hw_callout(&buck, hw_system_part(SYS_POWER, "U300", 0, &at) ? &at : NULL);
    hw_callout(&ldo, hw_system_part(SYS_POWER, "U200", 0, &at) ? &at : NULL);
    hw_callout(&out, hw_system_part(SYS_POWER, "J602", 0, &at) ? &at : NULL);
    hw_end();
}

const TalkPage page_power_board = { .id = "power_board", .overlay = overlay,
                                    .needs = "the SYSTEM scene's power board (visual_lab/assets/boards/power.pcbviz)" };

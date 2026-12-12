/*
 * page_rfid_field.c - the overlay of the window slide rfid_field, "The field" (RFID 29.5 to 36.5,
 * looped: the tag's load edge, the change it makes in the field; the ring-up of 0 to 8 s that came
 * first was cut in the user's round 2, 2026-12-07, as rfid_board now shows the field at work).
 *
 * It draws one CARD under the scene's READER / TAG panel that says what the picture is: the
 * 13.56 MHz carrier, slowed down; the tag loading the reader's coil; and that it is a model
 * of one antenna and one tag, not a measurement, which the scene itself never says (its currents
 * come from tree3d/rfid_physics.c). The carrier is fact F04 of TK/hw_facts.h. deck_hw.md 2.12 is the
 * design. On entering, it has the scene draw the READER / TAG panel whole again, with its
 * INSTANTANEOUS block, which rfid_board leaves out (the team's round 1 asked that for slide 5 only).
 */
#include "../hw_captions.h"
#include "../talk_kit.h"
#include "../../tree3d/rfid_diagnostics.h"

static void enter(const TalkPageContext *ctx)
{
    (void)ctx;
    rfid_diagnostics_show_instantaneous(true);
}

static void overlay(const TalkPageContext *ctx)
{
    hw_begin(ctx);
    static const char *const lines[3] = { "the tag loads the reader's coil",
                                          "a model of one antenna and one tag,", "not a measurement" };
    hw_card((Rectangle){ 1095, 780, 480, 182 }, kit()->mint, 1.0f, "WHAT YOU SEE", "13.56 MHz, SLOWED", lines, 3);   /* F04 */
    hw_end();
}

const TalkPage page_rfid_field = { .id = "rfid_field", .enter = enter, .overlay = overlay,
                                   .needs = "the RFID scene (the field model, tree3d/rfid_physics.c)" };

/*
 * page_input_live.c - the overlay of the window slide input_live, "The input board, live" (SYSTEM 24.0
 * to 35.9 and back, for as long as the slide is up: the real board's traces light as the presenter
 * presses and turns it).
 *
 * It draws the slide's TITLE with the copper layer on show, a legend of the five signal colours the
 * scene uses (tree3d/sensor_live.c), for the first eleven seconds three call-outs on the board's
 * parts (the PSoC 6 module, the dial whose edges it catches in interrupts, the USB bridge), and the
 * board's own status strip in place of the scene's, whose hint would say the dial pauses the show:
 * LIVE, PORT OPEN / BOARD SILENT or NO BOARD from sensor_live_status, with its counters and what to
 * do; and a gold PLAYER'S CLOCK HELD while a visitor's timed game waits for the slide. The scene's own event tags stay
 * (at 22 px). Every claim is a row of TK/hw_facts.h (F11, F12, F13, F14, F37). deck_hw.md 2.8 is the
 * design; the call-outs are the review's addition (LANES.md, hw-boards).
 */
#include "../hw_captions.h"
#include "../talk_kit.h"
#include "../../tree3d/sensor_live.h"
#include "../../tree3d/system_scene.h"

#include <math.h>
#include <stdio.h>

#define LABELS_GONE 11.0f   /* slide seconds: the three call-outs fade from here (6 s until round 2) */

/* The scene's own signal colours (sensor_live.c's palette): inputs, I2C, UART, display segments, LEDs. */
static const struct { const char *name; Color colour; } legend[5] = {
    { "INPUTS", { 255, 165, 55, 255 } }, { "I2C", { 80, 215, 255, 255 } }, { "UART", { 190, 140, 255, 255 } },
    { "DIGITS", { 255, 46, 34, 255 } }, { "LAMPS", { 60, 255, 115, 255 } },
};

static void draw_legend(void)
{
    const TalkKit *k = kit();
    float x = 24, y = 186;
    for (int i = 0; i < 5; i++) {
        float w = kit_measure(k->mono, legend[i].name, KIT_NOTE).x + 46;
        Rectangle r = { x, y, w, 36 };
        kit_flatten(r);
        DrawRectangleRec(r, kit_alpha(BLACK, 0.88f));
        DrawRectangleRec((Rectangle){ x + 12, y + 11, 14, 14 }, legend[i].colour);
        kit_text(k->mono, legend[i].name, x + 34, y + 6, KIT_NOTE, legend[i].colour);
        x += w + 10;
    }
    hw_keep_clear((Rectangle){ 24, y, x - 34, 36 }, "LEGEND");
}

/* The status strip: the board's state on the left, what to do on the right; while a visitor's timed
 * game waits for the slide, a gold tag at the right end of the lower line says so. */
static void draw_status(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    const Color fill = { 3, 10, 7, 240 }, line_colour = { 40, 78, 54, 255 }, held_fill = { 64, 52, 29, 255 };
    char title[96], line[160], counts[192];
    int level = 0;
    sensor_live_status(title, sizeof title, line, sizeof line, counts, sizeof counts, &level);
    static int said = -1;            /* the log says each change of the board's state once */
    if (level != said) {
        printf("Talk: input_live: the input board is %s\n", title);
        fflush(stdout);
        said = level;
    }
    Color state = level == 2 ? k->mint : level == 1 ? k->gold : k->alarm;
    const char *hint = level == 2 ? "Turn the dial.  Press SW400 or SW900.  Push the dial."
                     : level == 1 ? "Is the input board powered?" : "Plug the input board's USB into the Pi 5.";
    const char *sub = level == 2 ? "REAL SIGNALS FROM THE BOARD, SLOWED TO BE SEEN"
                                 : "THE TRACES LIGHT ONLY FOR THE BOARD'S REAL SIGNALS";
    Rectangle r = { 24, 1006, 1552, 104 };
    kit_flatten(r);
    DrawRectangleRec(r, fill);
    DrawRectangleLinesEx(r, 1, line_colour);
    DrawRectangleRec((Rectangle){ 736, 1018, 1, 80 }, line_colour);
    DrawCircleV((Vector2){ 52, 1040 }, 8, state);
    if (level == 2) DrawCircleV((Vector2){ 52, 1040 }, 13, kit_alpha(state, 0.25f * (0.6f + 0.4f * sinf((float)ctx->idle * 3.0f))));
    kit_text_fit(k->mono, title, 72, 1022, 30, KIT_NOTE, 650, state);
    kit_text_fit(k->mono, counts, 44, 1070, KIT_NOTE, KIT_NOTE, 680, k->muted);
    kit_text_fit(k->body, hint, 760, 1020, 30, KIT_NOTE, 800, k->ink);
    float sub_room = 800;
    const PlayView *play = ctx->data ? ctx->data->play : NULL;
    if (play && play->held && play->timed) {
        const char *held = "PLAYER'S CLOCK HELD";
        float w = kit_measure(k->mono, held, KIT_NOTE).x + 20;
        Rectangle tag = { 1560 - w, 1064, w, 32 };
        DrawRectangleRec(tag, held_fill);
        DrawRectangleLinesEx(tag, 1, k->gold);
        kit_text(k->mono, held, tag.x + 10, tag.y + 5, KIT_NOTE, k->gold);
        sub_room = tag.x - 16 - 760;
    }
    kit_text_fit(k->mono, sub, 760, 1068, KIT_NOTE, KIT_NOTE, sub_room, k->cyan);
    hw_keep_clear(r, "STATUS");
}

static void overlay(const TalkPageContext *ctx)
{
    hw_begin(ctx);
    hw_title(lab_system_nodes[SYS_SENSOR].copper_layers, ctx->snapshot ? lab_system_visible_layer(ctx->snapshot) : 0);
    draw_legend();             /* the legend and the board's state are there from the first frame */
    draw_status(ctx);

    /* For the first eleven seconds (twice the first cut's, the user's round 2): what the board is made
     * of; then the live signals have the slide. The boxes are stacked as their parts lie on the board
     * from this side (the USB bridge farthest up, the dial lowest), so the leaders never cross; each
     * takes the colour of its signals in the legend. */
    static const HwCallout usb = { { 24, 252, 420, 72 }, "THE BRIDGE TO USB", "one cable to the Pi 5 for both boards", { 190, 140, 255, 255 }, 1.8f, LABELS_GONE, false };   /* F14, F37 */
    static const HwCallout mcu = { { 24, 342, 420, 72 }, "PSoC 6 MODULE", "CYBLE-416045-02", { 108, 247, 172, 255 }, 1.0f, LABELS_GONE, false };   /* F11 */
    static const HwCallout edges = { { 24, 432, 420, 72 }, "EDGES CAUGHT IN INTERRUPTS", "a 1 MHz clock stamps each one", { 255, 165, 55, 255 }, 1.4f, LABELS_GONE, false };   /* F13 */
    Rectangle tags[16];          /* the scene's live event tags, drawn just before: the call-outs keep off them */
    int n = sensor_live_tag_rects(tags, 16);
    for (int i = 0; i < n; i++) hw_keep_clear(tags[i], "a live event tag");
    Vector2 at;
    hw_callout(&mcu, hw_system_part(SYS_SENSOR, "U300", 0, &at) ? &at : NULL);
    hw_callout(&edges, hw_system_part(SYS_SENSOR, "S500", 0, &at) ? &at : NULL);
    hw_callout(&usb, hw_system_part(SYS_SENSOR, "U305", 0, &at) ? &at : NULL);
    hw_end();
}

const TalkPage page_input_live = { .id = "input_live", .overlay = overlay,
                                   .needs = "the SYSTEM scene's input board (visual_lab/assets/boards/sensor.pcbviz)" };

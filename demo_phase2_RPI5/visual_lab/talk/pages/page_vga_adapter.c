/*
 * page_vga_adapter.c - the overlay of the window slide vga_adapter, "VGA adapter" (SYSTEM 60.0 to
 * 67.98: the adapter seats on the Pi 5's 40 pins, its two layers, the camera closes in; then SYSTEM
 * 103 to 110 looped: the raster walks row by row, as on a real CRT).
 *
 * It draws the slide's TITLE with the copper layer on show. Its publish hook turns the loop through
 * the scope's four passes, one a loop: all three colours, then red, then green, then blue, then again
 * (vga_signal_cycle_time), so the adapter's LEDs, the picture and the second display's scope show each
 * colour while the presenter shows the real adapter in red, green and blue. deck_hw.md 2.10 and 2.4
 * are the design.
 */
#include "../hw_captions.h"
#include "../talk_page.h"
#include "../../tree3d/system_scene.h"
#include "../../tree3d/vga_signal.h"
#include <math.h>

static void overlay(const TalkPageContext *ctx)
{
    hw_begin(ctx);
    hw_title(lab_system_nodes[SYS_DAC].copper_layers, ctx->snapshot ? lab_system_visible_layer(ctx->snapshot) : 0);
    hw_end();
}

/* The loop's pass: the scene, the scope's sample, the one-colour picture and the second display all
 * read the snapshot's SYSTEM time, so the time of the pass is set there. The loop's plays are counted
 * from the slide's clock (this row plays its scene at the clock's own rate): the clock less the seating
 * window, less the way into this play, is a whole number of plays. */
static void publish(const TalkPageContext *ctx, LabSnapshot *state)
{
    const TalkWindow *seat = &ctx->slide->window[0], *loop = &ctx->slide->window[1];
    double loop_seconds = fabs(loop->end - loop->begin);
    if (state->phase != LAB_PHASE_SYSTEM || state->phase_time < VGA_RGB_END || !(loop_seconds > 0)) return;
    double into = state->phase_time - fmin(loop->begin, loop->end);
    int plays = (int)lround((ctx->t - fabs(seat->end - seat->begin) - into) / loop_seconds);
    double rate = 1, t = vga_signal_cycle_time(plays, state->phase_time, &rate);
    state->time += t - state->phase_time;
    state->phase_time = t;
    state->playback_rate *= rate;
}

const TalkPage page_vga_adapter = { .id = "vga_adapter", .overlay = overlay, .publish = publish,
                                    .needs = "the SYSTEM scene's VGA adapter (visual_lab/assets/boards/dac.pcbviz)" };

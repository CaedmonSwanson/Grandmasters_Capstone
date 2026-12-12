/*
 * display.h - the window or CRT a program draws on (visual_lab/display.c). Every program draws
 * a canvas of fixed size into a render texture and hands it to lab_display_present, which puts
 * it on the CRT 1:1 (with the adapter board's colour encoding where the program must apply it)
 * or, on this Mac, letterboxed into a window. The pointer is read here and mapped to canvas
 * pixels, so every scene and tool sees the same coordinates on every machine.
 */
#ifndef VISUAL_LAB_DISPLAY_H
#define VISUAL_LAB_DISPLAY_H

#include "raylib.h"
#include <stdbool.h>

// One transform for presentation and input. Window sizes are GLFW content
// coordinates; framebuffer sizes are physical pixels. UI coordinates are
// independent of both (PCB uses 1200x900, tree uses 1600x1200).
typedef struct {
    int canvas_width,canvas_height;
    int logical_width,logical_height;
    int window_width,window_height;
    int framebuffer_width,framebuffer_height;
    Rectangle destination; // physical framebuffer pixels, top-left origin
} LabDisplayMap;

LabDisplayMap lab_display_mapping(int canvas_w,int canvas_h,int logical_w,int logical_h,
                                  int window_w,int window_h,int framebuffer_w,int framebuffer_h);
Vector2 lab_display_window_to_logical(const LabDisplayMap *map,Vector2 position);
Vector2 lab_display_logical_to_window(const LabDisplayMap *map,Vector2 position);

bool lab_display_open(const char *title,int canvas_width,int canvas_height);
// 0 = existing centered viewer, 1 = large right window, 2 = smaller left window.
void lab_display_place(int role);
void lab_display_set_logical_size(int width,int height);
void lab_display_update(void); // once at the start of every application frame
Vector2 lab_display_mouse(void);
Vector2 lab_display_delta(void);
// Tests: the talk's script (visual_lab/talk/talk_script.c) owns the pointer. While on, the
// pointer is `at` in canvas pixels and the real cursor is ignored: lab_display_mouse returns
// `at`, lab_display_delta its move since the last frame, and direct to display no pointer is
// drawn. Applied at the end of lab_display_update. The old show and play mode never turn it on.
void lab_display_script_mouse(bool on,Vector2 at);
int lab_display_logical_width(void);
int lab_display_logical_height(void);
const LabDisplayMap *lab_display_state(void);
void lab_display_set_calibration(bool enabled);
// True when launched fullscreen on a CRT (CRT_FULLSCREEN=1 from platform/launcher.py).
bool lab_display_is_crt(void);
// True direct to display (the build/*_drm programs): page flips on the vertical
// blank pace the frames, so raylib's frame limiter must stay off: SetTargetFPS(0).
bool lab_display_paced(void);
// Direct to display: frames shown by page flips and refreshes that showed an old
// frame again, since start. Returns false (and zeros) where they are not known.
bool lab_display_flip_stats(unsigned long long *flips,unsigned long long *missed);
// LAB_FRAME_BUSY=1 (measurement): mean milliseconds from lab_display_update to the
// GPU having finished the frame, since the last call; -1 when not measured.
double lab_display_take_busy_ms(void);

// Optional behaviour of lab_display_present; none is set unless a program asks.
enum {
    LAB_PRESENT_COLOR_CLEAR=1,   // clear only the window's colour, not its unused depth buffer
    LAB_PRESENT_TIMED=2,         // wait for the GPU after the blit and note the time (lab_display_blit_done)
    LAB_PRESENT_TEST_NO_BLIT=4,  // measurement: present a black frame
    LAB_PRESENT_TEST_NO_SWAP=8   // measurement: render and finish, but never show the frame
};
void lab_display_set_present_options(unsigned options);
double lab_display_blit_done(void);
// Draw what is queued and wait until the GPU has finished it (pass timing).
void lab_display_finish(void);
// Call last in a pass: the bound target's depth buffer is not needed afterwards.
void lab_display_discard_depth(void);

// The canvas pass drawn straight into the window instead of into a canvas
// texture that is then copied to it: same arithmetic, one full-screen pass
// fewer. Possible only on the CRT (1:1, no packing) and only for a frame whose
// canvas nothing else needs as a texture. Use: if lab_display_direct_ready(),
// lab_display_begin_direct(clear colour), draw the canvas pass in canvas
// coordinates, then lab_display_present_direct() in place of lab_display_present().
bool lab_display_direct_ready(void);
int lab_display_texture_line_row(void); // 0 or -1: the row a texture lights for a line at an integer y
void lab_display_begin_direct(Color clear);
bool lab_display_present_direct(const char *window_capture_path);

// A rectangle of a render target (x, y from its top-left, in pixels) drawn into
// as if it were a target of its own of that size: binding, viewport, scissor,
// 2D coordinates and the 3D aspect are those of a w x h target. Renderer
// sources reach it through visual_lab/display_redirect.h. ClearBackground still
// clears the whole target. End with lab_display_end_region, which leaves the
// whole target bound (on a tile-based GPU: the same job, nothing reloaded).
void lab_display_begin_region(RenderTexture2D target,int x,int y,int w,int h);
void lab_display_end_region(RenderTexture2D target);
// The colour under a region's translucent drawing, as if that drawing had been
// made in a target of its own cleared opaque and then blended over this colour
// (the same two products; tests/colour_check.c proves the bytes equal).
void lab_display_blend_under(Rectangle area,Color colour);

// Calls BeginDrawing/EndDrawing. Bypasses raylib's cached macOS renderOffset
// and screenScale only for final presentation. Capture reads the actual
// default framebuffer before swap, not the offscreen canvas texture.
bool lab_display_present(RenderTexture2D canvas,const char *window_capture_path);

/* ---- what the adapter board receives (visual_lab/output_map.h, output_control.c) ----
 * codes[ch][v]: the 6-bit code on channel ch's six pins for 8-bit value v, with the
 * output curves; plain: the same without curves (the pointer and the CURVES window).
 * fast: the tables are exactly the corrected board without curves, which the Pi 5's
 * built-in final pass encodes without tables. Direct to display only (both CRTs):
 * the Pi 5 looks the tables up in its final pass, the Pi 3B+ loads codes into the
 * display controller's colour table (at most ~8 times a second while they change). */
void lab_display_set_output(const unsigned char codes[3][256],const unsigned char plain[3][256],bool fast);
bool lab_display_output_managed(void);  /* false: no direct-to-display encoding (or Mac window pass) to apply them to */
/* A window on this Mac (macOS, not a CRT window): an ordinary monitor, no adapter board,
 * so the curves alone: values[ch][v] is the 8-bit value channel ch shows for v
 * (lab_output_value), applied by the window's last pass (the copy of the canvas), with
 * the CURVES window (lab_display_set_overlay) above the picture without them, as on
 * the Pi 5. test: a colour test is up: values show its levels L (drawn as L<<2) as
 * L*255/63, and the canvas is copied unfiltered so that every pixel shows one level.
 * active false: the plain copy, nothing applied. Does nothing on any other build. */
void lab_display_set_window_output(const unsigned char values[3][256],bool active,bool test);
/* A picture read back from the canvas (top row first) as this Mac's window shows it: the table above
 * applied while one is, except under the CURVES window, which the window shows without it (not during a
 * colour test, whose pictures keep their levels). False, and the picture untouched, otherwise and on
 * every other build. */
bool lab_display_window_picture(Image *image);
/* Shown above the picture WITHOUT the curves (the CURVES window, or its button):
 * rect in canvas pixels, width 0 for none; the texture's top-left is the rect's top-left. */
void lab_display_set_overlay(Texture2D texture,Rectangle rect);
/* While true the arrow pointer (drawn direct to display while the mouse is in use)
 * is not drawn: a colour test's picture holds exact levels on every pixel. */
void lab_display_hide_pointer(bool hidden);

#endif

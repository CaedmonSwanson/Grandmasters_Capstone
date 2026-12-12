#ifndef LAB_CURVES_UI_H
#define LAB_CURVES_UI_H
/* The CURVES tool on the Pi 5 (primary): a button (in the header, or in the
 * interlude's bar under the video; the talk's header calls it COLOR) and a window
 * over the right half of the screen with two pages:
 *   CURVES       master/red/green/blue output curves for this CRT or the other one
 *                (visual_lab/output_control.h applies, sends and saves them), and the
 *                VGA adapter boards (SWAP BOARDS);
 *   COLOR TESTS  the earlier demo's make color tests on both CRTs (test_patterns.h):
 *                started here, shown by main.c until Esc.
 * All coordinates are the 1600x1200 canvas. The window is drawn into a target of
 * its own, which the final pass shows WITHOUT the curves, so the tool stays
 * readable whatever the curves do to the picture.
 *
 * Input: this file reads raylib's own mouse and keyboard (it undoes
 * lab_input_redirect.h); main.c hides the mouse from the presentation on the
 * frames curves_ui_update says the tool owns it, and the keys while
 * curves_ui_wants_keys (a number box has the keyboard). */
#include "raylib.h"
#include <stdbool.h>

#define CURVES_UI_MAX_W 800   /* the overlay target main.c allocates: the whole window */
#define CURVES_UI_MAX_H 1126

void curves_ui_init(Font body,Font code);
/* Once a frame before the presentation reads input; mouse in canvas coordinates.
 * True: the tool owns the mouse this frame (over its button or window, or a drag
 * that began there): the presentation must not see the mouse. */
bool curves_ui_update(Vector2 mouse);
/* Where the CURVES button is (the header's in the animation, the bar's in the
 * interlude) and whether it answers clicks; set every frame before curves_ui_update. */
void curves_ui_set_button(Rectangle where,bool visible);
Rectangle curves_ui_button_rect(void);
/* The button, drawn by the header or bar code in the canvas pass. */
void curves_ui_draw_button(Vector2 mouse,float opacity);
/* The button's label and its size (the code font's size, drawn at size*1.38 px as main.c does):
 * "CURVES" at 15 unless this is called. The talk calls it once with "COLOR", 16 (spine.md 2.9.4),
 * so its button reads like the talk's other header buttons; the old loops never call it, so the
 * old show's button keeps its picture. The final pass redraws the button with the same label. */
void curves_ui_set_button_label(const char *label,float size);
/* What the final pass shows without curves: the window while it is open, else the
 * button while some curve is active and the button is shown (so it can be found on
 * a picture the curves made dark). Width 0: nothing. */
Rectangle curves_ui_overlay_rect(bool button_visible);
/* Draws curves_ui_overlay_rect's content into the bound target with that rectangle's
 * top-left corner at 0,0 (main.c binds a CURVES_UI_MAX_W x CURVES_UI_MAX_H target). */
void curves_ui_draw_overlay(Vector2 mouse);
/* After curves_ui_overlay_rect: 0 while the overlay must be drawn every frame (the window);
 * for the button alone a key that changes only when its picture does (moved, hovered), so
 * the caller can keep the drawn target between frames. */
unsigned curves_ui_overlay_key(Vector2 mouse);
bool curves_ui_open(void);
/* Opens or closes the window as its own button does. The talk's COLOR button and its scripts use
 * it (CONTRACT.md 4.5); the old loops never call it. */
void curves_ui_set_open(bool open);
/* Esc: a number box that has the keyboard lets go of it, else the window closes; true
 * when it did either, so the key does nothing else this frame. */
bool curves_ui_escape(void);
/* A number box on the COLOR TESTS page has the keyboard: the presentation gets no keys. */
bool curves_ui_wants_keys(void);
#endif

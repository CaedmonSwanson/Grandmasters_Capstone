#ifndef LAB_INPUT_H
#define LAB_INPUT_H
/* One input source for every renderer on both displays.
 *
 * NATIVE: each device uses its own mouse and keyboard, exactly as the laptop
 * windows did. SHARED: one pointer crosses between the two CRTs. Every mouse
 * and keyboard on either Pi feeds the master, which owns the pointer, decides
 * which display it is on, and forwards it to the secondary when it is there.
 *
 * Renderer sources are compiled with lab_input_redirect.h force-included, so
 * their existing raylib input calls land here without being edited. */
#include "raylib.h"
#include <stdbool.h>

void lab_input_init(int role,int logical_width,int logical_height); /* LINK_ROLE_* */
void lab_input_begin_frame(void); /* once per frame, after lab_display_update() */
bool lab_input_shared(void);
bool lab_input_pointer_here(void);
/* Draw the software pointer in logical canvas coordinates (shared mode only). */
void lab_input_draw_cursor(void);

Vector2 lab_input_mouse(void);
Vector2 lab_input_delta(void);
float lab_input_wheel(void);
bool lab_input_button_pressed(int button);
bool lab_input_button_down(int button);
bool lab_input_button_released(int button);
bool lab_input_key_pressed(int key);
bool lab_input_key_down(int key);
/* While set (one frame at a time, by the CURVES tool) the presentation sees no mouse:
 * no buttons, no wheel, no motion, and the pointer far outside the canvas. */
void lab_input_block_mouse(bool block);
/* While set (the CURVES window's number box has the keyboard) the presentation sees
 * no keys, Esc included. */
void lab_input_block_keys(bool block);
#endif

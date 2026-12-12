#ifndef LAB_INPUT_REDIRECT_H
#define LAB_INPUT_REDIRECT_H
/* Force-included (-include) for renderer sources only, never for display.c or
 * lab_input.c. It renames the raylib input entry points the presentation uses
 * to the shim in lab_input.c, which merges local devices with input received
 * over the link. Signatures are identical, so raylib.h's own prototypes become
 * the shim's prototypes and no renderer source needs editing. */
#define IsMouseButtonPressed lab_input_button_pressed
#define IsMouseButtonDown lab_input_button_down
#define IsMouseButtonReleased lab_input_button_released
#define GetMouseWheelMove lab_input_wheel
#define IsKeyPressed lab_input_key_pressed
#define IsKeyDown lab_input_key_down
#define lab_display_mouse lab_input_mouse
#define lab_display_delta lab_input_delta
#endif

/* rfid.h - the RFID scene of the show and the talk: one real RFID board, its reader's field (a model,
 * computed live or played from the precomputed file) and the read-out panels. rfid.c says more. */
#ifndef ECE453_RFID_VIEW_H
#define ECE453_RFID_VIEW_H
#include "raylib.h"
#include <stdbool.h>
bool rfid_init(Font font,Font mono);
void rfid_interact(Vector2 mouse,bool clicked);
void rfid_set_playback(double factor);
void rfid_set_layer(int manual_layer);
double rfid_delta_reference(void); // adaptive load-view color scale for companion slice
void rfid_scene(float t,int width,int height,float orbit_x,float orbit_y,float zoom);
Camera3D rfid_camera(float t,int width,int height,float orbit_x,float orbit_y,float zoom);
const char *rfid_title(void);
const char *rfid_phase(float t);
void rfid_close(void);
/* The talk (CONTRACT.md 5.16; the talk never calls rfid_interact). */
void rfid_set_toggles(bool shown);   /* false: the [C] CLOUD and [F] LINES buttons are not drawn */
int  rfid_field_state(void);         /* 0 computed live, 1 the baked file is loading, 2 in memory */
bool rfid_project(Vector3 board_mm, Vector2 *canvas);   /* camera of the last draw; the scene's own canvas */
bool rfid_part(const char *designator, int instance, Vector3 *board_mm);   /* a part on the top copper */
#endif

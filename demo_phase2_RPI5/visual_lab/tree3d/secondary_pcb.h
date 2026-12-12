#ifndef LAB_SECONDARY_PCB_H
#define LAB_SECONDARY_PCB_H
#include "raylib.h"
#include <stdbool.h>

/* The presentation owns the top 64px and whether this inspection view is open.
 * Fonts are borrowed. Geometry is loaded only when inspection is requested. */
bool secondary_pcb_init(Font body,Font mono);
bool secondary_pcb_open(const char *board_id);
/* secondary.pcb_preload: start preparing every board on a background thread
 * (once; call while a light view is shown). */
void secondary_pcb_preload_start(void);
/* Call outside the parent render target: this prepares the PCB viewport. */
void secondary_pcb_update(int width,int height,Vector2 mouse,Vector2 delta,bool click);
/* Call inside the companion render target. Draws only below its top 64px. */
void secondary_pcb_draw(int width,int height);
void secondary_pcb_close(void);
bool secondary_pcb_schematic_shown(void);
/* Measurement only: show the schematic tab, and/or turn the board orbit
 * degrees every frame as a dragging user would. */
void secondary_pcb_test(bool schematic,float orbit);
#endif

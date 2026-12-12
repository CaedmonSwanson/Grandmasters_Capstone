#ifndef LAB_TREE_UI_H
#define LAB_TREE_UI_H
/* The TREE DETAIL panel on the Pi 5 (primary): a DETAIL button in the search tree's
 * header and a panel at the left of the tree with
 *   one slider per tree_detail_slider() (tree_detail.h: the renderer decides which
 *     sliders exist, their names, units, ranges and what they do): drag the knob, click
 *     the track to jump there, the wheel nudges (a log slider by ratios), Shift drags
 *     finely, a double-click puts that slider back to its default;
 *   RESET ALL;
 *   a read-out of what the last tree frame drew (tree_detail_stats) and the frame time.
 * It is shown in the tree phase only (the sliders change the live tree, nothing else);
 * leaving the tree phase closes it. It works paused and playing.
 *
 * Values persist in config/tree.conf, "NAME = value" lines with the sliders' names:
 * read once by tree_ui_load before the first tree frame (an unknown name is ignored, a
 * value out of range clamped), written about a second after the last change (a slider
 * at its default is written as a comment, so it follows the renderer's default).
 *
 * Input: like curves_ui.c this file reads raylib's own mouse (it undoes
 * lab_input_redirect.h); main.c hides the mouse from the presentation on the frames
 * tree_ui_update says the panel owns it. All coordinates are the 1600x1200 canvas. */
#include "raylib.h"
#include <stdbool.h>

/* config/tree.conf (path NULL) into the renderer's sliders. Needs no window. Later
 * saves go to the same file. */
void tree_ui_load(const char *path);
void tree_ui_init(Font body,Font code);
/* Where the DETAIL button is and whether the panel may show this frame (the tree phase,
 * not the interlude); set every frame before tree_ui_update. Not visible: it closes. */
void tree_ui_set_button(Rectangle where,bool visible);
/* Once a frame before the presentation reads input; mouse in canvas coordinates.
 * blocked: another tool (the CURVES window) has the mouse this frame; the panel then
 * only goes on with a drag it already has. True: the panel owns the mouse this frame
 * (over its button or panel, or a press that began there and is still held). Also
 * writes config/tree.conf when a change is a second old. */
bool tree_ui_update(Vector2 mouse,bool blocked);
/* The header button (idle: drawn closed and not under the pointer, for the frozen
 * pictures), and the panel while open; both in the canvas pass, after the header. */
void tree_ui_draw_button(Vector2 mouse,bool idle);
void tree_ui_draw_panel(Vector2 mouse);
bool tree_ui_open(void);
void tree_ui_set_open(bool open);
/* Esc: the open panel closes; true when it did, so the key does nothing else this frame. */
bool tree_ui_escape(void);
/* At exit: a change not yet written is written now. */
void tree_ui_flush(void);
#endif

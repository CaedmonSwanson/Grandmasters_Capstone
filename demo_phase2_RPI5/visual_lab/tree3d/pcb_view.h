/*
 * pcb_view.h - the PCB window on the main CRT: the boards' copper layer by layer, their
 * schematics and their bills of materials, one header button away (R16).
 *
 * The window is a tool of the talk (talk_tool.h): it shares the slot of the SOURCE CODE
 * window (tool_window.h) and opening one closes the other. The input board's dial turns
 * through the copper layers, the sheets or the BOM lines, and its push goes to the next
 * board (pcb_view_dial, every frame). Which board shows first follows the slide
 * (pcb_view_slide). The boards come from the system scene as it loaded them
 * (pcb_view_scene_boards, in pcb_view_boards.c), so nothing is loaded twice.
 *
 * The functions are pcb.md 2.2's ("Functions"). Lanes pcb-view-a, pcb-view-b and
 * pcb-view-c build the window; pcb-shared builds pcb_view_boards.c.
 */
#ifndef LAB_PCB_VIEW_H
#define LAB_PCB_VIEW_H

#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>
#include "presentation.h"
#include "../pcb/pcb.h"
#include "../talk/talk_tool.h"

typedef bool (*PcbViewBoards)(const char *board_id, int detail, PcbBoard *out);  /* detail 0 full, 1 mid */
void pcb_view_init(Font body, PcbViewBoards boards);  /* its four atlases, the five BOMs, the cards' pictures */
void pcb_view_warm(void);                 /* start-up: makes the view textures, draws every tab once off screen */
const TalkTool *pcb_view_tool(void);      /* { "pcb", set_button, update, escape, wants_keys, is_open, set_open, draw } */
void pcb_view_set_button(Rectangle where, bool shown);
bool pcb_view_update(Vector2 mouse, bool blocked);  /* input; redraws the view texture when needed; true: owns the mouse */
bool pcb_view_escape(void);               /* closes the window; true if it was open */
bool pcb_view_wants_keys(void);           /* false: Space and the letters stay the talk's */
bool pcb_view_is_open(void);
void pcb_view_set_open(bool open);
void pcb_view_draw(Vector2 mouse);        /* canvas coordinates, opaque */
void pcb_view_dial(const LabBoardIO *io, bool pushed);  /* every frame after board_link_poll, open or not */
void pcb_view_slide(const char *slide_id);              /* the slide now up */
bool pcb_view_script(const char *command);              /* tests, 4 */
void pcb_view_state(char *out, size_t size);            /* "board=sensor tab=bom layer=0 sheet=1 line=17 net=- marked=0";
                                                            layer 0 is ALL; sheet and line count from 1, as on screen */
void pcb_view_close(void);
bool pcb_view_scene_boards(const char *board_id, int detail, PcbBoard *out);   /* pcb_view_boards.c */

#endif

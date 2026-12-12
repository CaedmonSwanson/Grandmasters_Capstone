/*
 * talk_tool.h - what a tool window (GAME, PCB) gives the talk's loop.
 *
 * A tool window sits over the slide: the GAME window over the right half, the PCB
 * window in the slot it shares with SOURCE CODE. The loop asks each tool every frame,
 * in screen order (COLOR, GAME, CODE or PCB, DETAIL, then the GUI, then the slide),
 * whether it takes the mouse or Esc, and draws the open ones after the slide. A tool
 * says where its header button is; the talk draws every header button but COLOR's.
 *
 * A tool window stays inside {0,96,1600,1030}, reads raylib's own input (the #undef
 * block of T3/code_view.c) and draws opaque colours only. When CODE opens the loop
 * closes PCB, and the other way round (CONTRACT.md 5.5).
 */
#ifndef TALK_TOOL_H
#define TALK_TOOL_H

#include "raylib.h"
#include <stdbool.h>

typedef struct TalkTool {
    const char *id;                                   /* "game", "pcb" */
    void (*set_button)(Rectangle where, bool shown);  /* its header button this frame */
    bool (*update)(Vector2 mouse, bool blocked);      /* true: it owns the mouse this frame */
    bool (*escape)(void);  bool (*wants_keys)(void);
    bool (*is_open)(void); void (*set_open)(bool open);
    void (*draw)(Vector2 mouse);                      /* canvas coordinates, into the bound target, opaque */
} TalkTool;

enum { TALK_TOOL_COLOR, TALK_TOOL_GAME, TALK_TOOL_CODE, TALK_TOOL_PCB, TALK_TOOL_DETAIL, TALK_TOOL_COUNT };

#endif

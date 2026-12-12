/*
 * talk_controls.h - what a key or a click on the main CRT means, and where every
 * element of the talk's GUI is (pure C, no raylib).
 *
 * The loop reads this frame's input into a TalkInput (talk_gui_read), asks
 * talk_controls_command what it means given the state (a tool window open, a box
 * typed in, a card up), and applies the command to the engine. The rectangles of the
 * header and the footer live here too, by name, so the GUI draws them, the script's
 * "click @NAME" finds them and the tests check them from one table.
 *
 * Names: newgame game color code pcb detail second player slide pause back next strip
 * counter auto tick:<slide id>. The numbers are CONTRACT.md 5.4's, with the footer of the
 * team's feedback of 2026-12-06: no talk timer, a wider strip.
 */
#ifndef TALK_CONTROLS_H
#define TALK_CONTROLS_H

#include "talk_engine.h"

/* pressed[] is indexed by raylib's key numbers: Space 32, 0-9 48-57, A-Z 65-90, Esc 256, Enter 257, Tab 258,
 * Right 262, Left 263, Down 264, Up 265, PageUp 266, PageDown 267, Home 268, End 269. */
typedef struct { bool pressed[512]; bool shift, ctrl; bool click; float x, y; } TalkInput;   /* this frame, after the tools */
typedef enum { TALK_CMD_NONE, TALK_CMD_NEXT, TALK_CMD_PREV, TALK_CMD_GOTO, TALK_CMD_SECTION, TALK_CMD_SECTION_STEP,
               TALK_CMD_RESTART, TALK_CMD_PAUSE, TALK_CMD_TAKEOVER, TALK_CMD_TAKEOVER_SET, TALK_CMD_NEW_GAME,
               TALK_CMD_TOOL, TALK_CMD_AUTO, TALK_CMD_TIMER, TALK_CMD_TIMER_RESET, TALK_CMD_HELP,
               TALK_CMD_QUIT_ASK, TALK_CMD_QUIT_YES } TalkCommandKind;
typedef struct { TalkCommandKind kind; int arg; } TalkCommand;   /* arg: slide, section, step, 0/1, TALK_TOOL_* */
typedef struct { const TalkEngine *engine; bool code_open, pcb_open, typing, quit_card, help_card, tree_slide;
                 float gui_alpha; } TalkControlState;

TalkCommand talk_controls_command(const TalkInput *in, const TalkControlState *s);
bool talk_controls_rect(const TalkDeck *d, const char *name, float rect[4]);     /* names above */
int  talk_strip_layout(const TalkDeck *d, float tick[TALK_MAX_SLIDES][4]);

#endif

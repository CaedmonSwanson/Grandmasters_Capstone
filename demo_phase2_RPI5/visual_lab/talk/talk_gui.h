/*
 * talk_gui.h - the talk's GUI on the main CRT: the header with its buttons, the
 * footer with the slide strip and the timer, the cards, and the loading card.
 *
 * The loop fills a TalkGuiFrame each frame and calls talk_gui_draw inside the canvas
 * pass (the header band, or the floating buttons on a SYSTEM or TALK_FULL slide, and
 * the footer), then talk_gui_cards into the displayed frame after the tool windows
 * (the tick's hover panel, the help card, the quit card). talk_gui_read collects this
 * frame's keys and click into a TalkInput for talk_controls_command. The rectangles are
 * talk_controls.h's; the looks are spine.md 2.9 and pcb.md 2.2's.
 *
 * The quit card says what a quit does: QUIT THE TALK? / ENTER: YES   ESC: NO, and under
 * systemd (INVOCATION_ID set) THE SCREEN STAYS OFF UNTIL "make start" OR A REBOOT, because
 * the launcher then stops the service (platform/phase2_launcher.py; CONTRACT.md 5.10).
 */
#ifndef TALK_GUI_H
#define TALK_GUI_H

#include "raylib.h"
#include "talk_controls.h"

typedef struct {
    const TalkEngine *engine;
    bool floating;         /* SYSTEM window slide or TALK_FULL: no header band; buttons on the backing */
    bool tree_slide;       /* DETAIL is shown */
    bool link_up;          /* else the switch reads 2ND DISPLAY OFFLINE */
    const char *link_note; /* "" or LinkInfo.text while LinkInfo.oversize != 0 */
    bool fixture;          /* the section line gains " / RECORDED FIXTURE, DEPTH 8" */
    bool boards_swapped;   /* the gold " / BOARDS SWAPPED" tag */
    bool game_in_progress; /* the GAME button's dot (5.4); NEW GAME asks when new_game_confirm = 1 */
    unsigned tools_open;   /* bit TALK_TOOL_* per open window */
    float alpha;           /* 1; on TALK_CLEAN slides the fade */
    Vector2 mouse; bool mouse_free;   /* false: a tool window owns the mouse: no hover */
    bool help, quit;       /* the help card, the quit question */
    double now;            /* GetTime() */
} TalkGuiFrame;

void talk_gui_init(Font body, Font mono);
void talk_gui_read(TalkInput *out);              /* this frame's keys and click (the redirected raylib calls) */
void talk_gui_draw(const TalkGuiFrame *f);       /* canvas pass: header or floating buttons, and the footer */
void talk_gui_cards(const TalkGuiFrame *f);      /* into the displayed frame, after the tool windows:
                                                    the tick's hover panel, the help card, the quit card */
/* The loading card (spine.md 2.10 step 2). count steps; seconds[i] < 0: not done yet. */
void talk_gui_loading(const char *project, const char *const *steps, const double *seconds, int count, const char *note);

#endif

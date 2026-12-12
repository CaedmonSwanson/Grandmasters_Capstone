/*
 * talk_script.h - LAB_TALK_SCRIPT: a hidden run of the talk driven by a script, for
 * tests and pictures.
 *
 * A script is a list of steps, one a frame, separated by ";" or new lines, with "#"
 * comments; LAB_TALK_SCRIPT holds it, or "@FILE" names a file of them. The loop calls
 * talk_script_begin first thing in a frame (the step acts on the engine, or presses
 * keys and clicks) and talk_script_after once the frame is drawn (shot, expect, log,
 * quit). An expect compares one key of the loop's state line; a miss prints
 * TALK SCRIPT FAIL and the run ends with status 3. The steps are CONTRACT.md 5.11's;
 * the host gives the runner the engine, the tools and the loop's own callbacks.
 */
#ifndef TALK_SCRIPT_H
#define TALK_SCRIPT_H

#include "talk_engine.h"
#include "talk_tool.h"

typedef struct {
    TalkEngine *engine;
    const TalkTool *const *tool;                 /* by TALK_TOOL_*; NULL where the loop has no TalkTool */
    void (*tool_open)(int tool, bool open);      /* the loop's own way to open COLOR, CODE, DETAIL */
    void (*state)(char *out, size_t size);       /* the loop's state line (keys below) */
    bool (*shot)(const char *path);              /* saves the frame that was just drawn */
    void (*link)(bool up);                       /* pretend, for --single runs */
    bool (*words)(const char *who, const char *rest);  /* "game ...", "pcb ...": passed on */
} TalkScriptHost;

bool talk_script_init(const char *text, const TalkScriptHost *host);  /* text: LAB_TALK_SCRIPT, or "@FILE"; NULL: none */
void talk_script_begin(double now);   /* first thing in a frame: this frame's keys, clicks, pointer */
void talk_script_after(void);         /* after the frame is drawn: shot, expect, quit */
bool talk_script_running(void);
bool talk_script_wants_quit(void);
int  talk_script_status(void);        /* 0; 3 after a failed expect */

#endif

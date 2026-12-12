/*
 * companion.h - the second display's companions: what the Pi 3B+ draws when the
 * presenter takes its CRT over for a page slide.
 *
 * Each companion is one file in visual_lab/talk/companions that defines one Companion
 * object (companion_<name>); the build lists them (build/gen/talk_companion_list.c), so
 * adding one edits no shared line. The second display finds the slide's companion by
 * its number (talk_companions.h) and draws it into its 1024 x 768 canvas from a
 * CompanionContext: the slide's clock carried by the link, and the whole snapshot.
 *
 * The seven rules for a companion (second.md 2.5): OpenGL 2.1; 2D only; no engine
 * code; files read in init from visual_lab/talk/data/, never in draw; opaque colours,
 * text 18 px or more, ASCII; t = 0 is a complete picture and a large t is the held
 * frame; under 5 ms CPU and 9 ms GPU a frame on the Pi 3B+. companions_init loads the
 * talk's texts and the kit first, so every companion has the user's words and the kit.
 */
#ifndef TALK_COMPANION_H
#define TALK_COMPANION_H

#include "raylib.h"
#include "talk_companions.h"
#include "../tree3d/presentation.h"

typedef struct {
    double t;                  /* the slide's clock: link_second_time(&state->second, master now) */
    double rate;               /* state->second.rate: 0 while held, paused or warming */
    double idle;               /* seconds since this companion came on screen; never stops */
    uint32_t epoch;            /* state->second.epoch */
    int width, height;         /* 1024, 768 */
    Font body, mono;           /* 48 px atlases, ASCII */
    const LabSnapshot *state;  /* the whole snapshot, read only */
    bool warm;                 /* the start-up draw, off screen */
} CompanionContext;

typedef struct {
    int id; const char *name;                  /* TALK_COMPANION_*; talk_companion_name(id) */
    void (*init)(Font body, Font mono);        /* once, after the window exists; may be NULL */
    void (*draw)(const CompanionContext *c);   /* the whole picture, opaque */
    void (*close)(void);                       /* may be NULL */
} Companion;

extern const Companion *const talk_companion_list[];   /* build/gen/talk_companion_list.c; ends with NULL */
extern const int talk_companion_count;
const Companion *companion_find(int id);       /* NULL: this build does not have it */
void companions_init(Font body, Font mono);
void companions_warm(RenderTexture2D target, Font body, Font mono);
void companions_close(void);
void companion_header(const CompanionContext *c, const char *title, const char *subtitle);

#endif

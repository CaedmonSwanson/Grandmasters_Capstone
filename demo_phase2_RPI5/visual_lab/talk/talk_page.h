/*
 * talk_page.h - the interface every page of the talk implements.
 *
 * A page is one file in visual_lab/talk/pages that defines one TalkPage object with the
 * slide's id (page_<id>). The build finds it (tools/talk_registry.py writes
 * build/gen/talk_page_list.c), so adding a page edits no shared line. A page slide's
 * page draws the whole picture below the header; a window slide's page draws an
 * overlay over the scene. talk_pages.c holds talk_page_find and the stub card a slide
 * shows while its page is not built yet.
 *
 * Rules (spine.md 2.7.1 to 2.7.3): draw is a pure function of the context and of data
 * loaded in load, so the same t gives the same picture; it binds no render target, uses
 * no full-screen shader, does no file access and no malloc, and aims at under 1.5 ms of
 * render-thread CPU a frame on the Pi 5. Nothing under 22 px; titles 40 px and up.
 * Every number names its source; a missing source shows kit_missing, never a made-up
 * value. The loop reads length after load() returns.
 */
#ifndef TALK_PAGE_H
#define TALK_PAGE_H

#include "raylib.h"
#include <stdbool.h>
#include "talk_deck.h"
#include "talk_engine.h"
#include "../tree3d/presentation.h"
#include "../tree3d/trace_data.h"
#include "../live/live_data.h"

typedef struct {
    const Trace *trace;            /* the stored search or the fixture; NULL without one */
    const LabLiveState *session;   /* its boards, best lines and per-depth counters; NULL with the fixture */
    const PlayView *play;          /* the player's game now */
    const LabBoardIO *board;       /* the input board now */
    bool second_linked;
} TalkData;

typedef struct {
    double t;         /* slide clock: seconds played since entry; stops while paused; R sets it to 0. It runs at
                         the talk's animation_speed (config/talk.conf), not at true seconds */
    double idle;      /* never stops (seconds since the talk started, at each slide's pace): idle motion */
    double dt;
    double rate;      /* scene seconds a true second the slide plays at, paused or not (talk_slide_rate): an
                         overlay's scene, at animation_speed x its row's rate x the scene's own rate; a page,
                         animation_speed. A slide that states its timescale states this one */
    bool held, paused;
    float w, h;       /* draw inside 0,0..w,h. Page: 1600 x 1030. TALK_FULL page or SYSTEM overlay: 1600 x 1200 */
    Rectangle safe;   /* the part no header or footer covers */
    Vector2 mouse; bool pressed, down; float wheel;   /* local; far away while a tool has the mouse */
    int variant;      /* the slide's page_arg */
    const TalkSlide *slide;
    const LabSnapshot *snapshot;   /* overlay: the scene's state this frame; page: NULL */
    const TalkData *data;
    bool preview;     /* drawn for a capture or by a tool: no live data, no child processes */
} TalkPageContext;

typedef struct TalkPage {
    const char *id;
    double length;                              /* seconds of animation before the hold; load() may set it */
    double steps[TALK_MAX_STEPS - 1];           /* optional: where the page waits for Space, on its clock,
                                                   rising (0 ends the list); its last step runs to length.
                                                   Space plays the next step, AUTO plays them on (talk_engine.h) */
    bool (*load)(void);                         /* once at start-up; false: the slide shows the "not available" card */
    void (*enter)(const TalkPageContext *ctx);  /* entered or restarted */
    void (*draw)(const TalkPageContext *ctx);   /* the whole picture for ctx->t */
    void (*overlay)(const TalkPageContext *ctx);/* optional: over a window slide's scene */
    void (*publish)(const TalkPageContext *ctx, LabSnapshot *state);   /* optional: called after the frame's
                                                   snapshot is made, for a page slide and for an overlay */
    void (*unload)(void);
    const char *needs;                          /* what its data is and where it comes from, for the card */
} TalkPage;

extern const TalkPage *const talk_page_list[];  /* build/gen/talk_page_list.c; ends with NULL */
extern const int talk_page_count;
const TalkPage *talk_page_find(const char *id); /* NULL: none */
void talk_page_stub(const TalkPageContext *ctx);/* the card a slide draws while its page is not built */
/* The frame the loop kept at the last slide change (deck_hw.md section 3 need 4). Ask for it in enter();
 * it stays valid until the slide is left. id 0: none. Defined in talk_loop.inc: the foundation returns
 * (Texture2D){ 0 }; lane loop-c makes it real. */
Texture2D talk_frozen_texture(void);

#endif

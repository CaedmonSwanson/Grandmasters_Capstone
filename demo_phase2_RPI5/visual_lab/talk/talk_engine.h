/*
 * talk_engine.h - the slide engine: which slide is up, its clocks, the take-over of
 * the second display, the talk timer, AUTO, and saving the place (pure C, no raylib).
 *
 * The frame loop (visual_lab/tree3d/talk_loop.inc) owns one TalkEngine. Keys, clicks
 * and scripts move it (talk_goto, talk_next, talk_pause ...); once a frame talk_update
 * advances its clocks; the loop then reads slide, clock, position and play to draw.
 * Nothing here draws or reads a file. The rules (clocks, hold, loop, ping-pong, the
 * timer, AUTO, save and restore) are spine.md 2.4's, and while SOURCE CODE or PCB covers
 * the scene (talk_cover) the slide's clock holds (CONTRACT.md 5.3). The take-over is the
 * user's rule of 2026-12-06: second_slide is the presenter's override of the second
 * display, turned on and off only by T or the 2ND switch (talk_takeover_toggle, _set),
 * never by a slide change, AUTO, the link, a timer or a restore; while it is on the
 * second display shows every slide's own view. Every slide but the video plays at the
 * deck's animation_speed (config/talk.conf, the team's "speed up animations a bit" of
 * 2026-12-06): its clock runs that many seconds a true second, so a page, a window's scene
 * and an overlay all play faster together; the video and a TALK_REAL_TIME row (a race at
 * true speed) keep real time. A page may declare steps (the user's "space breaks" of
 * 2026-12-07): it holds at the end of each step until Space plays the next one, and AUTO
 * plays them one after the other.
 */
#ifndef TALK_ENGINE_H
#define TALK_ENGINE_H

#include "talk_deck.h"

#define TALK_MAX_STEPS 8    /* the most steps a page may have (TalkPage.steps) */

typedef struct {            /* per slide; the loop fills it once at start-up from the scenes' real lengths */
    int parts;              /* windows: 1 or 2; page, video: 1 */
    int phase;              /* windows: LAB_PHASE_* */
    double begin[2], end[2];/* windows: phase-local seconds, resolved; page, video: 0 and the animation's length */
    int steps;              /* a page's steps (TalkPage.steps): 1, or up to TALK_MAX_STEPS; a window or the video: 1 */
    double step_end[TALK_MAX_STEPS];   /* where each step ends on the page's clock, ascending; the last is end[0] */
    bool usable; char why[96]; /* false: its data is missing; the slide shows the "not available" card */
} TalkTiming;

typedef enum { TALK_RUN, TALK_HELD, TALK_PAUSED, TALK_WARMING } TalkPlay;
typedef enum { TALK_BY_NOBODY, TALK_BY_PRESENTER, TALK_BY_SLIDE } TalkTakenBy;

typedef struct {
    const TalkDeck *deck; TalkTiming timing[TALK_MAX_SLIDES];
    int slide;              /* the slide on screen */
    unsigned entry;         /* +1 at every enter and restart: the loop resets scene state when it changes */
    unsigned cuts;          /* +1 at a jump inside a slide (chained window, loop wrap): the loop dissolves */
    double speed;           /* the pace of every slide but the video (the deck's animation_speed): its clock runs
                               speed seconds a true second */
    double clock;           /* seconds of animation played since entry; stops while paused, warming, held or covered */
    double wall;            /* seconds since entry; never stops */
    double idle;            /* the clock of idle motion (TalkPageContext.idle): true seconds at each slide's pace,
                               from the engine's start; never stops, never jumps */
    double played;          /* windows: scene seconds along the windows */
    int part; int direction;/* the window playing; +1 or -1 */
    double position;        /* windows: phase-local scene seconds now; page, video: = clock */
    int step;               /* a page with steps: the step playing or held at its end (0 first) */
    TalkPlay play; bool user_paused, manual;
    bool covered;           /* SOURCE CODE or PCB is open over the scene: the clock holds (ruling 52) */
    bool second_slide;      /* the presenter's override: the second display shows the slide's own view */
    TalkTakenBy taken_by; bool declined, link_up, second_returned; double taken_for, takeover_seconds;
    unsigned second_epoch;  /* +1 at every change of slide, second view or companion clock base */
    bool timer_running; double elapsed, section_elapsed[TALK_SECTIONS];
    bool automatic; double dwell;
} TalkEngine;

void talk_engine_init(TalkEngine *e, const TalkDeck *deck, double takeover_seconds);
void talk_engine_set_timing(TalkEngine *e, int slide, const TalkTiming *t);
bool talk_goto(TalkEngine *e, int slide);          /* true: the slide changed (same slide: restart) */
/* Space, Right, NEXT, the clicker: a page's next step until its last, then the next slide. Left, BACK: back to
 * the end of a page's step before, held (the last Space undone); on its first step the slide before. Clamp at
 * the ends; AUTO wraps. */
bool talk_next(TalkEngine *e);  bool talk_prev(TalkEngine *e);
int  talk_step_count(const TalkEngine *e);         /* the slide's steps: 1 for a slide without */
bool talk_section(TalkEngine *e, int section);     /* its first slide */
bool talk_section_step(TalkEngine *e, int step);   /* Tab: +1, Shift+Tab: -1 */
void talk_restart(TalkEngine *e);                  /* R */
void talk_pause(TalkEngine *e, bool paused);       /* P, the PAUSE button */
void talk_hold_for_hand(TalkEngine *e);            /* the presenter moved a 3D camera or chose a layer: as a pause */
void talk_cover(TalkEngine *e, bool covered);      /* every frame, before talk_update: CODE or PCB is open */
void talk_seek(TalkEngine *e, double clock);       /* tests and previews: this clock, paused */
/* Once a frame. dt: the loop's limited step in true seconds (the engine plays it at the slide's pace).
 * wall_dt: true seconds. scene_rate: show_rate(timeline). ready: the slide's data is warm. */
void talk_update(TalkEngine *e, double dt, double wall_dt, double scene_rate, bool ready);
double talk_playback_rate(const TalkEngine *e, double scene_rate);  /* what the link publishes; 0 unless running forwards */
void talk_engine_set_speed(TalkEngine *e, double speed);  /* tests and tools: another pace than the deck's (<= 0: 1) */
double talk_speed(const TalkEngine *e);            /* the slide's pace: clock seconds a true second (1 on the video
                                                      and on a TALK_REAL_TIME row) */
/* Scene seconds a true second the slide plays at, paused or not: on a window its pace x the row's rate x
 * scene_rate (show_rate), on a page its pace, on the video 1; 0 without a deck. A slide that states its
 * timescale reads this (TalkPageContext.rate). */
double talk_slide_rate(const TalkEngine *e, double scene_rate);
void talk_set_link(TalkEngine *e, bool up);
bool talk_takeover_available(const TalkEngine *e);
void talk_takeover_set(TalkEngine *e, bool on);    void talk_takeover_toggle(TalkEngine *e);
void talk_timer_run(TalkEngine *e, bool run);      void talk_timer_reset(TalkEngine *e);
void talk_set_auto(TalkEngine *e, bool on);
int  talk_save(const TalkEngine *e, double unix_now, char *out, size_t size);
bool talk_restore(TalkEngine *e, const char *text, double unix_now, double max_age);

#endif

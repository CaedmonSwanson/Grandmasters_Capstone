/*
 * talk_loop_rules.h - the small timing rules of the talk's frame loop, in pure C so that
 * make check_talk_loop_rules tests them without a window (lane loop-c; spine.md 2.6.6, 2.8, 2.9.5).
 *
 * The dissolve: at a slide change and at a cut inside a slide the last frame is kept and fades out
 * over dissolve_seconds (config/talk.conf, 0.25 s; 0 gives hard cuts). The GUI's fade on TALK_CLEAN
 * slides: after 3 s without a key, a click, the wheel or a move of the pointer the header and the
 * footer fade out over 0.5 s; any input brings them back in 0.15 s; the video on the whole CRT starts
 * with them already gone, since the floating header would cover its own first seconds. The video's
 * clock: the slide engine's clock says where the video slide is; this keeps the decoder's schedule (a
 * LinkShow, the same record the old show's interlude and the second display use) in step with it:
 * started paused on its first frame beside the slide (the pre-roll), played on the wall clock while the
 * slide runs, paused where it stands, started again only at an entry, a restart or a seek, and stopped
 * on its last frame at the end. The video on the second display: the same schedule with an epoch of its
 * own, held a moment ahead when the presenter takes the display over during play, so it joins in step
 * without the black gap of show.c's join lead. What the second display is told to show: the visitor's
 * game while the presenter's override is off, the slide's own view while it is on (talk_second_view).
 */
#ifndef TALK_LOOP_RULES_H
#define TALK_LOOP_RULES_H

#include <stdbool.h>
#include <stdint.h>
#include "../link/link_proto.h"

/* ---- the dissolve ---- */

/* How much of the kept frame still shows, `since` seconds after the cut: 1 at the cut, 0 when the
 * dissolve is over (an ease in and out, so half way both pictures are at half). 0 when seconds <= 0. */
float talk_dissolve_share(double since, double seconds);

/* ---- the GUI's fade on TALK_CLEAN slides ---- */

#define TALK_CLEAN_QUIET 3.0     /* seconds without input before the GUI fades */
#define TALK_CLEAN_OUT 0.5       /* seconds to fade out */
#define TALK_CLEAN_IN 0.15       /* seconds to come back */

typedef struct {
    bool primed;                 /* a frame has been seen */
    double quiet_since;          /* the last input, or the slide's entry */
    float alpha;                 /* 1 shown, 0 gone */
} TalkCleanFade;

/* Once a frame. clean: the slide has TALK_CLEAN. hidden_at_entry: on such a slide the GUI is gone from
 * the entry's own frame (the input that entered the slide does not count), not only 3 s later: the video
 * on the whole CRT, whose own caption the floating header would cut; any later input brings it back as
 * on every TALK_CLEAN slide. awake: something keeps the GUI up (a tool window, the help card, the quit
 * question). input: a key, a click, the wheel or a move this frame. entered: the slide was entered (or
 * restarted) this frame. Returns the GUI's alpha for this frame. */
float talk_clean_step(TalkCleanFade *f, bool clean, bool hidden_at_entry, bool awake, bool input, bool entered, double now,
                      double dt);

/* ---- the video's clock ---- */

#define TALK_VIDEO_END_GAP 0.001 /* the video stops this far before its end: its last frame stays (spine.md 2.8) */
#define TALK_VIDEO_SEEK_SLACK 0.02  /* a clock that moves more than play could is a seek */

typedef struct {
    LinkShow show;               /* the decoders' schedule: no black, no title, video_start to video_end */
    double length;               /* video_end - video_start, seconds */
    unsigned entry;              /* the engine's entry the decoder was started for (0: a pre-roll or none) */
    bool warm;                   /* that entry's first frame has been up: the slide may run */
    bool rolled;                 /* started paused on its first frame and not played since */
    bool at_end;                 /* stopped on its last frame */
    bool seen;                   /* seen_clock holds last frame's engine clock on this slide */
    double seen_clock;
    unsigned restarts;           /* times the decoders were sent to a new place (each a new epoch) */
} TalkVideoClock;

/* epoch_seed: the first epoch's base, different for every run of the program (show.c's rule: a
 * display never takes a restarted master's schedule for the one it was playing). */
void talk_video_clock_init(TalkVideoClock *c, double video_start, double video_end, uint32_t epoch_seed);

/* Before the engine's update: may the video slide run? entry: the engine's entry now; frame_up: the
 * decoder shows the schedule's current frame. A pre-roll still on its first frame is taken over by
 * the entry that comes to it, so a slide entered after its pre-roll runs from its first frame. */
bool talk_video_clock_ready(TalkVideoClock *c, unsigned entry, bool frame_up);

typedef struct {
    bool on_slide;               /* the video slide is up */
    bool beside;                 /* a neighbour of the video slide has been up 2 s: start the decoder paused */
    bool entered;                /* the video slide was entered or restarted this frame */
    unsigned entry;              /* the engine's entry */
    double clock;                /* the engine's slide clock, seconds */
    double dt;                   /* this frame's step: the most the clock moves by playing */
    bool running;                /* the slide runs: not paused, held, warming or covered */
    bool held;                   /* the slide holds at its end: the video goes to its last frame */
    uint64_t now_us;             /* the master's clock (link_now_us) */
} TalkVideoFrame;

/* Once a frame, after the engine's update and the slide's entry. */
void talk_video_clock_step(TalkVideoClock *c, const TalkVideoFrame *f);

/* The video's time now, seconds from video_start: link_show_time of the record (link_timeline.c). */
double talk_video_clock_time(const TalkVideoClock *c, uint64_t now_us);

/* ---- the video on the second display ---- */

/* A display that joins a playing video starts its decoder show.c's join lead (2 s) ahead and shows
 * nothing until then. The talk avoids that black gap: when the presenter takes the second display over
 * while the video plays, it is sent the frame this far ahead, held still, which its decoder starts on at
 * once; when the slide's clock reaches that frame the schedule runs on in step. 1 s: about what the Pi
 * 3B+'s hardware decoder needs at a new place (optlog/show.txt: joining a video 1 s ahead, it started at
 * most 6 frames late and then kept step; a frame shown late is caught up, never waited for). */
#define TALK_VIDEO_JOIN_LEAD 1.0

typedef struct {
    bool on;                     /* the second display is being sent the video */
    uint32_t epoch;              /* the epoch it is sent: its own, so a take-over starts its decoder afresh */
    uint32_t slide_epoch;        /* the slide's own epoch last frame: a new one sends both to a new place */
    bool holding;                /* held on the join frame until the slide's clock reaches it */
    double hold_at;              /* that frame, seconds of the part */
    uint64_t hold_from_us, hold_until_us;
} TalkVideoShare;

/* epoch_seed: the first epoch's base, different for every run (as talk_video_clock_init's). */
void talk_video_share_init(TalkVideoShare *s, uint32_t epoch_seed);

/* Once a frame: what the link sends of the video (link_master_show). share: the presenter has taken the
 * second display over on the video slide. Otherwise an inactive schedule, so the second CRT keeps the
 * visitor's game. The record changes only when what it says changes (each change is sent at once). */
LinkShow talk_video_share_step(TalkVideoShare *s, const TalkVideoClock *c, bool share, uint64_t now_us);

/* ---- what the second display is told to show ---- */

/* LabSecond.view and .companion (presentation.h) for a slide with this companion (TALK_COMPANION_*),
 * with the presenter's override on or off (the user's rule, 2026-12-06: only T or the 2ND switch turns
 * it on or off). Off: the visitor's game (PLAYER). On: the slide's own view, slide after slide: the old
 * companion for the timeline's time (TIMELINE), a page companion (PAGE and its number); and for a slide
 * with no view of its own, or the video slide (whose picture the link sends beside it), PAGE with
 * companion TALK_COMPANION_NONE, which the second display draws as the presentation card (second_view.h).
 * So while the override is on the second CRT never shows the game. */
typedef struct { int32_t view, companion; } TalkSecondView;
TalkSecondView talk_second_view(int companion, bool override_on);

#endif

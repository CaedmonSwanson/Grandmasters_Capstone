#ifndef LAB_SHOW_H
#define LAB_SHOW_H
/* The show's interlude between presentation loops, on both CRTs:
 *   2 loops -> black -> "Color Test 1/2" -> video 0:00 to 4:20 -> next turn's tree
 *   2 loops -> black -> "Color Test 2/2" -> video 4:20 to end  -> next turn's tree -> ...
 * The game carries on across it (same game, next turn).
 *
 * The Pi 5 master runs the schedule (LabShowMaster) and publishes it in STATE
 * (LinkShow, link/link_proto.h). Each display draws it (LabShowView) into its
 * own frame from its own copy of the video, at the time given by the master's
 * clock, so title and video appear on both CRTs at the same moment. While the
 * interlude is up the presentation is not drawn. Only "--show" runs it. */
#include "raylib.h"
#include "../link/link_timeline.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char video[1024];             /* this display's copy of the video */
    char decoder[32];             /* software (Pi 5) | v4l2m2m (Pi 3B+ hardware decoder) */
    int loops;                    /* presentation loops before each interlude (2) */
    double black_seconds;         /* black before the title (1) */
    double title_seconds;         /* the title card (8) */
    double cut_seconds;           /* where part 1 ends and part 2 starts (260 = 4:20) */
    double prefetch_seconds;      /* the next turn's search starts this long before the cut into it (6) */
    double join_seconds;          /* a display joining mid-video starts decoding this far ahead (2) */
} LabShowConfig;
void lab_show_config_defaults(LabShowConfig *c,bool primary);
/* The show_* keys of a config/link.conf style file (show_video, show_decoder,
 * show_loops, show_black_seconds, show_title_seconds, show_cut_seconds,
 * show_prefetch_seconds, show_join_seconds). False if unreadable. */
bool lab_show_config_load(LabShowConfig *c,const char *path);

enum { LAB_SHOW_NONE, LAB_SHOW_BLACK, LAB_SHOW_TITLE, LAB_SHOW_VIDEO, LAB_SHOW_DONE };
int lab_show_stage(const LinkShow *s,double t);            /* t: seconds into the interlude */
double lab_show_video_time(const LinkShow *s,double t);    /* seconds of the file at t */
double lab_show_length(const LinkShow *s);                 /* black + title + video */
const char *lab_show_stage_name(int stage);

/* ---- master (Pi 5) ---- */
typedef struct {
    LabShowConfig config;bool enabled,persist;
    int loops_done,next_segment;
    LinkShow state;
    bool resume_after_seek;uint64_t seek_us; /* a seek while playing waits for the decoder (lab_show_master_buffered) */
} LabShowMaster;
/* persist: the part that comes next is kept in /dev/shm across restarts of
 * the program (not across a reboot); test runs pass false. */
void lab_show_master_init(LabShowMaster *m,const LabShowConfig *c,bool enabled,bool persist);
/* Will the next natural end of a loop start an interlude? */
bool lab_show_master_due(const LabShowMaster *m);
/* Call at every natural end of a loop: true when the interlude starts now. */
bool lab_show_master_loop_done(LabShowMaster *m);
/* video_seconds: length of this display's file (0: unknown or missing, title only). */
void lab_show_master_begin(LabShowMaster *m,uint64_t now_us,double video_seconds);
bool lab_show_master_active(const LabShowMaster *m);
double lab_show_master_time(const LabShowMaster *m,uint64_t now_us);
void lab_show_master_pause(LabShowMaster *m,bool paused,uint64_t now_us);
bool lab_show_master_paused(const LabShowMaster *m);
void lab_show_master_skip(LabShowMaster *m,uint64_t now_us); /* to the next stage */
/* The time bar on the primary: to `seconds` into the interlude, kept inside it
 * (a seek never ends it). A new epoch, so every display restarts its decoder
 * there. Playing, the clock waits at the target until this display shows that
 * frame (lab_show_master_buffered), so both CRTs go on from the same frame;
 * paused, it stays paused there. */
void lab_show_master_seek(LabShowMaster *m,double seconds,uint64_t now_us);
/* Once a frame while a seek waits: ready = this display shows the target frame
 * (lab_show_view_ready). Plays on when ready, or after 4 s regardless. */
void lab_show_master_buffered(LabShowMaster *m,bool ready,uint64_t now_us);
bool lab_show_master_seeking(const LabShowMaster *m);
/* Also the early end (BACK TO ANIMATION): the schedule goes on as after a full interlude. */
void lab_show_master_end(LabShowMaster *m);
/* Where a display (re)starts its decoder at interlude time t: the frame due now
 * while the interlude is paused (it waits there), else join_seconds ahead so a
 * running clock does not outpace it; during black and title the part's start. */
double lab_show_restart_from(const LinkShow *s,double t,double join_seconds,double fps);

/* ---- both displays ---- */
typedef struct LabShowView LabShowView;
/* Loads the title fonts for this display size and probes the video file. */
LabShowView *lab_show_view_create(const LabShowConfig *c,int width,int height,const char *name);
/* Once a frame: keeps this display's decoder in step with the interlude and
 * returns what to draw (LAB_SHOW_NONE: the presentation). */
int lab_show_view_update(LabShowView *v,const LinkShow *s,uint64_t master_now_us);
/* Into the current target, over a cleared black frame. */
void lab_show_view_draw(LabShowView *v,const LinkShow *s,int stage,int width,int height);
double lab_show_view_video_seconds(LabShowView *v);  /* the file's length, 0 until probed or if missing */
/* This display shows the interlude's current video frame (or there is nothing to wait for). */
bool lab_show_view_ready(LabShowView *v,const LinkShow *s);
/* Checking the picture: with LAB_SHOW_CAPTURE=PREFIX set, the file name for
 * one frame of each stage (PREFIX_title.png, PREFIX_video.png, taken 1.5 s
 * into it) when that frame is due, else NULL. The caller draws that frame
 * into its target (not straight into the window) and saves it. */
const char *lab_show_view_capture(LabShowView *v,const LinkShow *s,int stage,uint64_t master_now_us);
/* key=value figures for the statistics line (tools/crt.py). */
void lab_show_view_note(LabShowView *v,char *out,size_t size);
void lab_show_view_destroy(LabShowView *v);
#endif

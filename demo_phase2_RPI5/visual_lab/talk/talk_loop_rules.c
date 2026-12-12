/*
 * talk_loop_rules.c - the talk loop's timing rules that need no window (talk_loop_rules.h): the
 * dissolve's curve, the GUI's fade on TALK_CLEAN slides, the video slide's clock and what the second
 * display is sent of it. The frame loop (visual_lab/tree3d/talk_loop.inc) draws with them;
 * tests/talk_loop_rules_test.c proves each rule.
 *
 * The video's clock works on a LinkShow, the record the old show's interlude already sends to both
 * displays (show.c draws it from each display's own copy of the file): with no black and no title,
 * its time is the slide's time. The slide engine stays the authority on where the slide is; the
 * decoder follows it with as few new starts as possible, because each start of a decoder costs a
 * moment without a picture: a pause keeps the decoder where it stands, a resume goes on from there,
 * and only an entry, a restart (R) or a seek (scripts and previews) sends it to a new place. While
 * the slide runs the video keeps the wall clock, so it never drifts from its own frames; at its end
 * it stops just before the last frame's end, so that frame stays up (a clock that ran on would end
 * the picture two seconds later, show.c). The second display's view follows the presenter's override
 * alone: off, the visitor's game; on, every slide's own view, and the presentation card where a slide
 * has none.
 */
#include "talk_loop_rules.h"
#include "talk_companions.h"
#include "../tree3d/presentation.h"

#include <math.h>
#include <string.h>

/* ---- the dissolve ---- */

float talk_dissolve_share(double since, double seconds)
{
    if (!(seconds > 0) || !(since < seconds)) return 0;
    if (!(since > 0)) return 1;
    double k = since / seconds;
    double eased = k * k * k * (k * (k * 6 - 15) + 10);    /* smootherstep, as the kit's kit_ease */
    return (float)(1 - eased);
}

/* ---- the GUI's fade on TALK_CLEAN slides ---- */

float talk_clean_step(TalkCleanFade *f, bool clean, bool hidden_at_entry, bool awake, bool input, bool entered, double now,
                      double dt)
{
    if (!f->primed) {
        f->primed = true;
        f->quiet_since = now;
        f->alpha = 1;
    }
    if (entered && clean && hidden_at_entry && !awake) {   /* gone at once, as if the slide had been quiet for 3 s */
        f->quiet_since = now - TALK_CLEAN_QUIET;
        f->alpha = 0;
        return 0;
    }
    if (input || entered) f->quiet_since = now;
    bool shown = !clean || awake || now - f->quiet_since < TALK_CLEAN_QUIET;
    double step = dt > 0 && isfinite(dt) ? dt : 0;
    if (shown) f->alpha = (float)fmin(1, f->alpha + step / TALK_CLEAN_IN);
    else f->alpha = (float)fmax(0, f->alpha - step / TALK_CLEAN_OUT);
    return f->alpha;
}

/* ---- the video's clock ---- */

/* link_show_time's rule (link_timeline.c), which every display uses for the same record: the base,
 * and while the rate is above 0 the master's seconds since base_us times the rate. */
double talk_video_clock_time(const TalkVideoClock *c, uint64_t now_us)
{
    if (!(c->show.rate > 0)) return c->show.base_seconds;
    double elapsed = ((double)now_us - (double)c->show.base_us) / 1e6;
    return c->show.base_seconds + (elapsed > 0 ? elapsed : 0) * c->show.rate;
}

/* A time of the video, kept inside 0 .. its last frame. */
static double inside(const TalkVideoClock *c, double t)
{
    double last = c->length > TALK_VIDEO_END_GAP ? c->length - TALK_VIDEO_END_GAP : 0;
    if (!(t > 0)) return 0;
    return t > last ? last : t;
}

/* The decoders go to `at`, paused there: a new epoch, so every display starts its decoder again. */
static void send_to(TalkVideoClock *c, double at, uint64_t now_us)
{
    uint32_t epoch = c->show.epoch + 1;
    c->show.epoch = epoch ? epoch : 1;
    c->show.active = 1;
    c->show.base_seconds = inside(c, at);
    c->show.base_us = now_us;
    c->show.rate = 0;
    c->at_end = c->length > 0 && c->show.base_seconds >= inside(c, c->length);
    c->restarts++;
}

void talk_video_clock_init(TalkVideoClock *c, double video_start, double video_end, uint32_t epoch_seed)
{
    memset(c, 0, sizeof *c);
    if (!isfinite(video_start) || video_start < 0) video_start = 0;
    if (!isfinite(video_end) || video_end < video_start) video_end = video_start;
    c->length = video_end - video_start;
    c->show.segment = c->show.segments = 1;
    c->show.epoch = epoch_seed;
    c->show.video_start = video_start;
    c->show.video_end = video_end;
}

bool talk_video_clock_ready(TalkVideoClock *c, unsigned entry, bool frame_up)
{
    if (c->entry != entry && c->show.active && c->rolled) {      /* the pre-roll is this entry's now */
        c->entry = entry;
        c->warm = false;
    }
    if (c->entry != entry || !c->show.active) return false;      /* its decoder is asked for after the update */
    if (frame_up) c->warm = true;
    return c->warm;
}

void talk_video_clock_step(TalkVideoClock *c, const TalkVideoFrame *f)
{
    if (!f->on_slide) {
        c->seen = false;
        c->entry = 0;
        c->warm = false;
        if (!f->beside) {
            c->show.active = 0;                  /* show.c stops the decoder a second later */
            c->rolled = c->at_end = false;
        } else if (!c->show.active || !c->rolled) {
            send_to(c, 0, f->now_us);            /* the pre-roll: paused on the first frame */
            c->rolled = true;
        }
        return;
    }
    if (f->entered) {
        bool adopted = c->entry == f->entry && c->rolled && c->show.active;
        if (!adopted) {
            send_to(c, f->clock, f->now_us);
            c->entry = f->entry;
            c->warm = c->rolled = false;
        }
        c->seen = false;
    }
    /* a seek: the engine's clock moved back, or on by more than this frame's step (it may have
     * started to play in this very frame, so a step is always allowed) */
    if (c->seen) {
        double most = c->seen_clock + (f->dt > 0 ? f->dt : 0) + TALK_VIDEO_SEEK_SLACK;
        if (f->clock < c->seen_clock - 1e-6 || f->clock > most) {
            send_to(c, f->clock, f->now_us);
            c->rolled = false;
        }
    }
    double now = talk_video_clock_time(c, f->now_us);
    if (f->running) {
        if (!(c->show.rate > 0) && !c->at_end) {            /* play on from where it stands */
            c->show.base_us = f->now_us;
            c->show.rate = 1;
            c->rolled = false;
        } else if (c->show.rate > 0 && now >= inside(c, c->length)) {   /* its end: the last frame stays */
            c->show.base_seconds = inside(c, c->length);
            c->show.base_us = f->now_us;
            c->show.rate = 0;
            c->at_end = true;
        }
    } else if (c->show.rate > 0) {                          /* paused, held or covered: stop where it stands */
        c->show.base_seconds = inside(c, now);
        c->show.base_us = f->now_us;
        c->show.rate = 0;
    }
    if (f->held && !c->at_end) {                            /* the slide ended a moment before its video: */
        c->show.base_seconds = inside(c, c->length);        /* the last frame (a step of a frame or two, */
        c->show.base_us = f->now_us;                        /* inside what the decoder holds: no new start) */
        c->show.rate = 0;
        c->at_end = true;
    }
    c->seen = true;
    c->seen_clock = f->clock;
}

/* ---- the video on the second display ---- */

void talk_video_share_init(TalkVideoShare *s, uint32_t epoch_seed)
{
    memset(s, 0, sizeof *s);
    s->epoch = epoch_seed;
}

/* The second display starts its decoder again: a new epoch of its own (never 0), no hold. */
static void share_again(TalkVideoShare *s)
{
    uint32_t epoch = s->epoch + 1;
    s->epoch = epoch ? epoch : 1;
    s->holding = false;
}

LinkShow talk_video_share_step(TalkVideoShare *s, const TalkVideoClock *c, bool share, uint64_t now_us)
{
    if (!share || !c->show.active) {
        s->on = s->holding = false;
        return (LinkShow){ 0 };
    }
    if (!s->on) {                                       /* the take-over begins */
        s->on = true;
        share_again(s);
        s->slide_epoch = c->show.epoch;
        if (c->show.rate > 0) {                         /* playing: held on a frame a moment ahead */
            s->holding = true;
            s->hold_at = inside(c, talk_video_clock_time(c, now_us) + TALK_VIDEO_JOIN_LEAD);
            s->hold_from_us = now_us;
            s->hold_until_us = now_us + (uint64_t)(TALK_VIDEO_JOIN_LEAD * 1e6);
        }
    } else if (c->show.epoch != s->slide_epoch) {       /* the slide's video went to a new place: so does this */
        share_again(s);
        s->slide_epoch = c->show.epoch;
    }
    if (s->holding && now_us >= s->hold_until_us) s->holding = false;   /* the slide's clock is on the held frame */
    else if (s->holding && !(c->show.rate > 0)) share_again(s);         /* paused or ended meanwhile: from where it stands */
    LinkShow out = c->show;
    out.epoch = s->epoch;
    if (s->holding) {
        out.rate = 0;
        out.base_seconds = s->hold_at;
        out.base_us = s->hold_from_us;
    }
    return out;
}

/* ---- what the second display is told to show ---- */

TalkSecondView talk_second_view(int companion, bool override_on)
{
    if (!override_on) return (TalkSecondView){ LAB_SECOND_PLAYER, 0 };
    if (companion == TALK_COMPANION_TIMELINE) return (TalkSecondView){ LAB_SECOND_TIMELINE, 0 };
    if (companion >= 16) return (TalkSecondView){ LAB_SECOND_PAGE, companion };      /* a page companion */
    return (TalkSecondView){ LAB_SECOND_PAGE, TALK_COMPANION_NONE };                    /* the presentation card */
}

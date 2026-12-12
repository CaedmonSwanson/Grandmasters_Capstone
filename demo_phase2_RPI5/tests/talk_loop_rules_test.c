/*
 * talk_loop_rules_test.c - make check_talk_loop_rules: the talk loop's timing rules without a window
 * (visual_lab/talk/talk_loop_rules.c, lane loop-c; no raylib).
 *
 * The dissolve: the kept frame shows whole at the cut, half way at half the time, not at all at the
 * end; 0 seconds is a hard cut. The GUI's fade on TALK_CLEAN slides: shown for 3 s after the entry
 * and after any input, gone 0.5 s later, back within 0.15 s; never on other slides or while a tool
 * window or a card keeps it up; on the video shown whole, gone from the entry's own frame until a move
 * or a key. The video's clock, frame by frame as the loop drives it: a pre-roll beside the slide, the
 * entry that takes it over with no new start, an entry without one, warming, play on the wall clock,
 * pause and resume where it stands, covered, the end on the last frame, the slide's hold a moment
 * before the video's end, seeks backwards, forwards and past the end, a restart, leaving the slide, a
 * clock that moves by playing into its hold (not a seek), and odd settings that must not break it.
 * The video on the second display: nothing unless taken over; its own epoch; taken over during play
 * it is held a moment ahead, unchanged while it holds, and hands over to the slide's schedule exactly
 * when the slide's clock reaches the held frame; a pause, a seek, a pause inside the lead, the last
 * frame, leaving the slide. What the second display is told to show: the visitor's game while the
 * presenter's override is off, whatever the slide; while it is on, every slide's own view and the
 * presentation card for a slide without one and for the video slide, never the game.
 */
#include "visual_lab/talk/talk_loop_rules.h"
#include "visual_lab/talk/talk_companions.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static bool near(double a, double b, double tolerance) { return fabs(a - b) <= tolerance; }

/* ---- the dissolve ---- */

static void test_dissolve(void)
{
    CHECK(talk_dissolve_share(0, 0.25) == 1, "the kept frame shows whole at the cut");
    CHECK(near(talk_dissolve_share(0.125, 0.25), 0.5, 1e-6), "half way: both at half (%.4f)", talk_dissolve_share(0.125, 0.25));
    CHECK(talk_dissolve_share(0.25, 0.25) == 0, "gone at the end");
    CHECK(talk_dissolve_share(9, 0.25) == 0, "gone after the end");
    CHECK(talk_dissolve_share(-1, 0.25) == 1, "a time before the cut shows it whole");
    CHECK(talk_dissolve_share(0, 0) == 0 && talk_dissolve_share(0.1, -1) == 0, "0 seconds: hard cuts");
    CHECK(talk_dissolve_share(0.1, NAN) == 0 && talk_dissolve_share(NAN, 0.25) == 0, "not a number: no dissolve");
    float last = 1;
    bool falling = true;
    for (int i = 1; i <= 100; i++) {
        float k = talk_dissolve_share(0.25 * i / 100.0, 0.25);
        if (k > last) falling = false;
        last = k;
    }
    CHECK(falling, "it only falls");
    CHECK(talk_dissolve_share(0.01, 0.25) > 0.99f && talk_dissolve_share(0.24, 0.25) < 0.01f, "it starts and ends gently");
}

/* ---- the GUI's fade ---- */

/* Frames of 1/60 s from `from` to `to` (exclusive), with no input; the last alpha. */
static float quiet_frames(TalkCleanFade *f, bool clean, bool awake, double from, double to)
{
    float a = f->alpha;
    for (double t = from; t < to - 1e-9; t += 1.0 / 60) a = talk_clean_step(f, clean, false, awake, false, false, t, 1.0 / 60);
    return a;
}

static void test_clean(void)
{
    TalkCleanFade f = { 0 };
    CHECK(talk_clean_step(&f, true, false, false, false, true, 10.0, 1.0 / 60) == 1, "shown when the slide comes");
    CHECK(quiet_frames(&f, true, false, 10.0 + 1.0 / 60, 12.9) == 1, "still shown just before 3 s");
    float a = quiet_frames(&f, true, false, 12.9, 13.25);
    CHECK(a > 0.3f && a < 0.7f, "about half way out 0.25 s after the 3 s (%.3f)", a);
    CHECK(quiet_frames(&f, true, false, 13.25, 13.6) == 0, "gone 0.5 s after the 3 s");
    CHECK(quiet_frames(&f, true, false, 13.6, 30) == 0, "stays gone without input");
    a = talk_clean_step(&f, true, false, false, true, false, 30.0, 1.0 / 60);
    CHECK(a > 0 && a < 0.5f, "a key wakes it, but the first frame is still under half (%.3f): a click there only wakes it", a);
    a = quiet_frames(&f, true, false, 30.0 + 1.0 / 60, 30.16);
    CHECK(a == 1, "back within 0.15 s");
    CHECK(quiet_frames(&f, true, false, 30.16, 32.9) == 1, "and up for 3 s after the input");
    CHECK(quiet_frames(&f, true, false, 32.9, 34) == 0, "then gone again");
    CHECK(quiet_frames(&f, true, true, 34, 34.2) == 1, "a tool window or a card keeps it up");
    CHECK(quiet_frames(&f, true, true, 34.2, 60) == 1, "for as long as it is open");
    CHECK(quiet_frames(&f, true, false, 60, 63.6) == 0, "closed: the quiet time counts from the last input, not from the close");

    TalkCleanFade g = { 0 };
    CHECK(quiet_frames(&g, false, false, 0, 30) == 1, "a slide without TALK_CLEAN never fades");
    g.alpha = 0;
    CHECK(quiet_frames(&g, false, false, 30, 30.16) == 1, "from a faded slide to one without the flag: back within 0.15 s");
    TalkCleanFade h = { 0 };
    talk_clean_step(&h, true, false, false, false, true, 0, 1.0 / 60);
    quiet_frames(&h, true, false, 1.0 / 60, 5);
    CHECK(h.alpha == 0, "faded");
    CHECK(talk_clean_step(&h, true, false, false, false, true, 5, 1.0 / 60) > 0, "the next slide's entry wakes it");
    CHECK(talk_clean_step(&h, true, false, false, false, false, 6, 1e9) == 1 &&
          talk_clean_step(&h, true, false, false, false, false, 6.1, NAN) == 1, "a long or broken frame time neither overshoots nor breaks it");
}

/* The video on the whole CRT: the GUI is gone from the entry's own frame, the key or click that entered
 * the slide does not wake it, later input does, and it fades again 3 s after that. */
static void test_clean_hidden_at_entry(void)
{
    TalkCleanFade f = { 0 };
    CHECK(quiet_frames(&f, false, false, 0, 5) == 1, "the slide before (no TALK_CLEAN): shown");
    CHECK(talk_clean_step(&f, true, true, false, true, true, 5.0, 1.0 / 60) == 0, "gone in the entry's own frame, the entering key with it");
    CHECK(quiet_frames(&f, true, false, 5.0 + 1.0 / 60, 20) == 0, "stays gone while nothing moves");
    float a = talk_clean_step(&f, true, true, false, true, false, 20.0, 1.0 / 60);
    CHECK(a > 0 && a < 0.5f, "a move of the pointer brings it back (%.3f): COLOR and SWAP BOARDS are one move away", a);
    CHECK(quiet_frames(&f, true, false, 20.0 + 1.0 / 60, 20.16) == 1, "back within 0.15 s");
    CHECK(quiet_frames(&f, true, false, 20.16, 22.9) == 1, "up for 3 s after the input, as on every TALK_CLEAN slide");
    CHECK(quiet_frames(&f, true, false, 22.9, 23.6) == 0, "then gone again over 0.5 s");
    CHECK(talk_clean_step(&f, true, true, false, true, true, 30.0, 1.0 / 60) == 0, "R restarts the slide: gone again at once");

    TalkCleanFade g = { 0 };
    CHECK(talk_clean_step(&g, true, true, true, true, true, 0, 1.0 / 60) == 1, "entered with a tool window open: it stays up");
    CHECK(quiet_frames(&g, true, true, 1.0 / 60, 10) == 1, "for as long as the window is open");
    CHECK(quiet_frames(&g, true, false, 10, 13.6) == 0, "closed: it fades 3 s after the last input");

    TalkCleanFade h = { 0 };
    CHECK(talk_clean_step(&h, false, true, false, true, true, 0, 1.0 / 60) == 1 && quiet_frames(&h, false, true, 1.0 / 60, 10) == 1,
          "without TALK_CLEAN on the row nothing hides (the video framed, or a deck that keeps the GUI)");
    TalkCleanFade k = { 0 };
    CHECK(talk_clean_step(&k, true, true, false, false, true, 0, 1.0 / 60) == 0, "the run's first slide too (--talk-slide video)");
}

/* ---- the video's clock ---- */

#define US 1000000ull
static const double FRAME = 1.0 / 60;

typedef struct {
    TalkVideoClock c;
    uint64_t now_us;             /* the master's clock */
    double clock;                /* the engine's slide clock */
    unsigned entry;
} Run;

static void frame(Run *r, bool on, bool beside, bool entered, bool running, bool held)
{
    TalkVideoFrame f = { on, beside, entered, r->entry, r->clock, FRAME, running, held, r->now_us };
    talk_video_clock_step(&r->c, &f);
}

/* n frames of the slide running: the engine's clock and the master's clock move together */
static void play(Run *r, int n)
{
    for (int i = 0; i < n; i++) {
        r->now_us += (uint64_t)(FRAME * US);
        r->clock += FRAME;
        frame(r, true, false, false, true, false);
    }
}

static double video_time(const Run *r) { return talk_video_clock_time(&r->c, r->now_us); }

static void test_video_entry(void)
{
    Run r = { .now_us = 1000 * US };
    talk_video_clock_init(&r.c, 0, 30, 77);
    CHECK(r.c.show.active == 0 && near(r.c.length, 30, 1e-9) && r.c.show.segment == 1 && r.c.show.segments == 1,
          "a new clock: off, 30 s, one part");
    CHECK(r.c.show.black_seconds == 0 && r.c.show.title_seconds == 0, "no black, no title: its time is the slide's");

    /* an entry with no pre-roll: the decoder is asked for, the slide warms until its first frame */
    r.entry = 2;
    CHECK(!talk_video_clock_ready(&r.c, r.entry, false), "not ready before its decoder was asked for");
    frame(&r, true, false, true, false, false);
    uint32_t asked = r.c.show.epoch;
    CHECK(r.c.show.active && r.c.show.rate == 0 && r.c.show.base_seconds == 0 && asked == 78, "entered: paused on 0, a new epoch");
    for (int i = 0; i < 5; i++) {
        r.now_us += (uint64_t)(FRAME * US);
        CHECK(!talk_video_clock_ready(&r.c, r.entry, false), "warming while no frame is up");
        frame(&r, true, false, false, false, false);
    }
    CHECK(r.c.show.epoch == asked && r.c.show.rate == 0, "warming asks for nothing new");
    CHECK(talk_video_clock_ready(&r.c, r.entry, true), "ready once its first frame is up");
    CHECK(talk_video_clock_ready(&r.c, r.entry, false), "and stays ready for this entry");
    r.clock = FRAME;                                     /* the engine plays its first step */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    CHECK(r.c.show.rate == 1 && r.c.show.base_seconds == 0 && r.c.show.base_us == r.now_us, "running: from 0, on the wall clock");
    play(&r, 120);
    CHECK(near(video_time(&r), 2.0, 1e-3), "two seconds later the video is at 2 s (%.4f)", video_time(&r));
    CHECK(r.c.show.epoch == asked, "playing asks for no new start");

    /* pause and resume where it stands; covered is the same */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);
    double paused_at = r.c.show.base_seconds;
    CHECK(r.c.show.rate == 0 && near(paused_at, 2.0 + FRAME, 1e-3), "paused where it stands (%.4f)", paused_at);
    r.now_us += 5 * US;
    frame(&r, true, false, false, false, false);
    CHECK(near(video_time(&r), paused_at, 1e-9), "five seconds paused: it has not moved");
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    CHECK(r.c.show.rate == 1 && r.c.show.base_seconds == paused_at && r.c.show.epoch == asked, "resumed from there, no new start");

    /* the end: stopped on its last frame while the engine still runs, never played again */
    r.clock = 29.9;
    r.c.seen_clock = r.clock;                            /* (moved by hand: not a seek) */
    r.c.show.base_seconds = 29.9;
    r.c.show.base_us = r.now_us;
    play(&r, 12);
    CHECK(r.c.at_end && r.c.show.rate == 0 && near(r.c.show.base_seconds, 30 - TALK_VIDEO_END_GAP, 1e-9),
          "at the end: stopped %.3f s before it (%.4f)", TALK_VIDEO_END_GAP, r.c.show.base_seconds);
    play(&r, 30);
    CHECK(r.c.show.rate == 0 && r.c.at_end && r.c.show.epoch == asked, "the engine still running does not play it on");
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, true);
    CHECK(r.c.show.rate == 0 && r.c.at_end && near(video_time(&r), 30 - TALK_VIDEO_END_GAP, 1e-9), "held: the last frame stays");

    /* leaving: off; show.c stops the decoder itself a second later */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, false, false, false, false, false);
    CHECK(r.c.show.active == 0 && !r.c.at_end && r.c.entry == 0, "left: off");
}

static void test_video_preroll(void)
{
    Run r = { .now_us = 50 * US };
    talk_video_clock_init(&r.c, 120, 150, 5);
    r.entry = 7;                                         /* the slide before the video */
    frame(&r, false, false, false, true, false);
    CHECK(r.c.show.active == 0, "a neighbour up for less than 2 s: nothing yet");
    frame(&r, false, true, false, true, false);
    uint32_t rolled = r.c.show.epoch;
    CHECK(r.c.show.active && r.c.show.rate == 0 && r.c.show.base_seconds == 0 && r.c.rolled && rolled == 6,
          "beside the slide for 2 s: started paused on the first frame");
    for (int i = 0; i < 100; i++) frame(&r, false, true, false, true, false);
    CHECK(r.c.show.epoch == rolled, "only once");

    /* the next slide is the video: the pre-roll is taken over, no new start */
    r.entry = 8;
    r.clock = 0;
    CHECK(talk_video_clock_ready(&r.c, r.entry, true), "ready at once: its first frame is up already");
    r.clock = FRAME;                                     /* so the engine ran in this very frame */
    frame(&r, true, false, true, true, false);
    CHECK(r.c.show.epoch == rolled && r.c.show.rate == 1 && r.c.show.base_seconds == 0 && !r.c.rolled,
          "entered after the pre-roll: plays from its first frame, same epoch");
    play(&r, 60);
    CHECK(near(video_time(&r), 1.0, 1e-3), "and on the wall clock (%.4f)", video_time(&r));

    /* a pre-roll whose frame is not up yet when the slide comes: it waits, still without a new start */
    Run q = { .now_us = 50 * US };
    talk_video_clock_init(&q.c, 0, 30, 0);
    frame(&q, false, true, false, true, false);
    uint32_t e = q.c.show.epoch;
    q.entry = 3;
    CHECK(!talk_video_clock_ready(&q.c, q.entry, false), "not up yet: warming");
    frame(&q, true, false, true, false, false);
    CHECK(q.c.show.epoch == e && q.c.show.rate == 0, "kept: no new start");
    CHECK(talk_video_clock_ready(&q.c, q.entry, true), "ready when its frame comes");

    /* the neighbour left the other way: off again; back beside it: a new pre-roll */
    Run p = { .now_us = 50 * US };
    talk_video_clock_init(&p.c, 0, 30, 0);
    frame(&p, false, true, false, true, false);
    frame(&p, false, false, false, true, false);
    CHECK(p.c.show.active == 0 && !p.c.rolled, "away from the video: off");
    frame(&p, false, true, false, true, false);
    CHECK(p.c.show.active && p.c.rolled && p.c.show.epoch == 2, "beside it again: started again");
}

static void test_video_seeks(void)
{
    Run r = { .now_us = 10 * US };
    talk_video_clock_init(&r.c, 0, 30, 0);
    r.entry = 1;
    frame(&r, true, false, true, false, false);
    talk_video_clock_ready(&r.c, r.entry, true);
    play(&r, 30);
    uint32_t e = r.c.show.epoch;

    /* a seek forwards while paused (a preview: seek 15) */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);         /* paused first */
    CHECK(r.c.show.epoch == e, "a pause is no seek");
    r.clock = 15;
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);
    CHECK(r.c.show.epoch == e + 1 && r.c.show.base_seconds == 15 && r.c.show.rate == 0, "seek 15: the decoder goes there, paused");
    CHECK(talk_video_clock_ready(&r.c, r.entry, false), "a seek does not warm the slide again");
    frame(&r, true, false, false, false, false);
    CHECK(r.c.show.epoch == e + 1, "one start per seek");

    /* a seek backwards */
    r.clock = 3;
    frame(&r, true, false, false, false, false);
    CHECK(r.c.show.epoch == e + 2 && r.c.show.base_seconds == 3, "seek back to 3");

    /* a seek while it plays: the engine is paused by it at the new place */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    play(&r, 10);
    r.clock = 20;
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);
    CHECK(r.c.show.epoch == e + 3 && r.c.show.base_seconds == 20 && r.c.show.rate == 0, "a seek while playing: to 20, paused");

    /* past the end, then resumed: the last frame (the preview's held picture) */
    r.clock = 30 - 1e-4;
    frame(&r, true, false, false, false, false);
    CHECK(r.c.at_end && near(r.c.show.base_seconds, 30 - TALK_VIDEO_END_GAP, 1e-9) && r.c.show.epoch == e + 4, "seek past the end: its last frame");
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    CHECK(r.c.show.rate == 0, "resumed at the end: it stays");

    /* the clock moving by playing into the hold is no seek */
    Run h = { .now_us = 10 * US };
    talk_video_clock_init(&h.c, 0, 30, 0);
    h.entry = 1;
    frame(&h, true, false, true, false, false);
    talk_video_clock_ready(&h.c, h.entry, true);
    play(&h, 30);
    uint32_t he = h.c.show.epoch;
    h.clock += 0.01;                                     /* the last step of play, shorter than a frame */
    h.now_us += (uint64_t)(FRAME * US);
    frame(&h, true, false, false, false, true);
    CHECK(h.c.show.epoch == he, "played into the hold: no new start");

    /* the slide holds a moment before its video's end (the engine one step ahead): the last frame */
    Run k = { .now_us = 10 * US };
    talk_video_clock_init(&k.c, 0, 30, 0);
    k.entry = 1;
    frame(&k, true, false, true, false, false);
    talk_video_clock_ready(&k.c, k.entry, true);
    k.clock = FRAME;
    play(&k, 1798);                                      /* the engine at 29.98 s, the video one frame behind */
    k.now_us += (uint64_t)(FRAME * US);
    k.clock = 30 - 1e-4;
    uint32_t ke = k.c.show.epoch;
    frame(&k, true, false, false, false, true);
    CHECK(k.c.at_end && near(k.c.show.base_seconds, 30 - TALK_VIDEO_END_GAP, 1e-9) && k.c.show.epoch == ke,
          "held first: the video steps onto its last frame with no new start (%.4f)", k.c.show.base_seconds);

    /* R: a new entry of the same slide after playing: from 0, a new start */
    r.entry = 2;
    r.clock = 0;
    CHECK(!talk_video_clock_ready(&r.c, r.entry, true), "a restart waits for its own first frame");
    uint32_t before = r.c.show.epoch;
    frame(&r, true, false, true, false, false);
    CHECK(r.c.show.epoch == before + 1 && r.c.show.base_seconds == 0 && !r.c.at_end, "restarted: from 0");
    CHECK(talk_video_clock_ready(&r.c, r.entry, true), "ready once the new decoder shows its frame");

    /* entered at a clock that is not 0 (a slide clock set before the entry) */
    Run s = { .now_us = 10 * US };
    talk_video_clock_init(&s.c, 0, 30, 0);
    s.entry = 4;
    s.clock = 2;
    frame(&s, true, false, true, false, false);
    CHECK(s.c.show.base_seconds == 2, "entered at 2 s: the decoder starts there");
}

static void test_video_odd(void)
{
    Run r = { .now_us = 0 };
    talk_video_clock_init(&r.c, 40, 10, 0xffffffffu);
    CHECK(r.c.length == 0 && r.c.show.video_end == 40, "an end before the start: no length");
    r.entry = 1;
    frame(&r, true, false, true, true, false);
    CHECK(r.c.show.epoch == 1 && r.c.show.base_seconds == 0, "the epoch wraps past 0, never to 0; time stays 0");
    talk_video_clock_init(&r.c, NAN, INFINITY, 0);
    CHECK(r.c.length == 0 && r.c.show.video_start == 0, "not a number: 0");
    Run s = { .now_us = 0 };
    talk_video_clock_init(&s.c, 0, 30, 0);
    s.entry = 1;
    s.clock = -5;
    frame(&s, true, false, true, false, false);
    CHECK(s.c.show.base_seconds == 0, "a clock before 0 starts at 0");
    s.clock = NAN;
    frame(&s, true, false, false, false, false);
    frame(&s, true, false, false, true, false);
    CHECK(isfinite(s.c.show.base_seconds) && s.c.show.base_seconds >= 0, "a clock that is not a number does not break it");
    /* a slow first frame of play (a 50 ms step from 0) is play, not a seek */
    Run w = { .now_us = 0 };
    talk_video_clock_init(&w.c, 0, 30, 0);
    w.entry = 1;
    frame(&w, true, false, true, false, false);
    talk_video_clock_ready(&w.c, w.entry, true);
    uint32_t e = w.c.show.epoch;
    w.clock = 0.05;
    w.now_us += 50000;
    TalkVideoFrame slow = { true, false, false, w.entry, w.clock, 0.05, true, false, w.now_us };
    talk_video_clock_step(&w.c, &slow);
    CHECK(w.c.show.epoch == e && w.c.show.rate == 1, "a 50 ms first step: playing, no new start");
}

/* ---- the video on the second display ---- */

/* The time a display shows for a record (link_show_time, link_timeline.c): what both CRTs compute. */
static double shown_time(const LinkShow *s, uint64_t now_us)
{
    if (!(s->rate > 0)) return s->base_seconds;
    double elapsed = ((double)now_us - (double)s->base_us) / 1e6;
    return s->base_seconds + (elapsed > 0 ? elapsed : 0) * s->rate;
}

static bool same_record(const LinkShow *a, const LinkShow *b)
{
    return a->active == b->active && a->epoch == b->epoch && a->rate == b->rate && a->base_seconds == b->base_seconds &&
           a->base_us == b->base_us && a->video_start == b->video_start && a->video_end == b->video_end;
}

static void test_video_share(void)
{
    Run r = { .now_us = 100 * US };
    talk_video_clock_init(&r.c, 0, 30, 500);
    TalkVideoShare s;
    talk_video_share_init(&s, 9000);
    CHECK(!talk_video_share_step(&s, &r.c, true, r.now_us).active, "no video asked for yet: nothing is sent");
    r.entry = 1;
    frame(&r, true, false, true, false, false);          /* entered: its decoder asked for, paused on 0 */
    CHECK(!talk_video_share_step(&s, &r.c, false, r.now_us).active, "not taken over: an inactive schedule");

    /* taken over while it warms: the same frame, paused, with an epoch of its own */
    LinkShow a = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(a.active && a.rate == 0 && a.base_seconds == 0 && a.epoch == 9001 && a.epoch != r.c.show.epoch &&
          a.video_end == 30 && a.black_seconds == 0 && a.title_seconds == 0, "taken over while warming: paused on 0, its own epoch");
    talk_video_clock_ready(&r.c, r.entry, true);
    r.clock = FRAME;
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    LinkShow b = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(b.epoch == a.epoch && b.rate == 1 && b.base_us == r.c.show.base_us && b.base_seconds == r.c.show.base_seconds,
          "the slide plays: so does the second display, no new start");

    /* given back, then taken over again while it plays: held a moment ahead */
    play(&r, 120);
    CHECK(!talk_video_share_step(&s, &r.c, false, r.now_us).active, "given back: off");
    double at = video_time(&r);
    LinkShow h = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(h.epoch == a.epoch + 1 && h.rate == 0 && near(h.base_seconds, at + TALK_VIDEO_JOIN_LEAD, 1e-9),
          "taken over while playing: a new start, held %.1f s ahead (%.4f at %.4f)", TALK_VIDEO_JOIN_LEAD, h.base_seconds, at);
    CHECK(near(talk_video_clock_time(&r.c, s.hold_until_us), h.base_seconds, 1e-6),
          "the hold ends just as the slide's clock reaches the held frame");
    bool steady = true;
    for (int i = 0; i < 50; i++) {
        play(&r, 1);
        LinkShow x = talk_video_share_step(&s, &r.c, true, r.now_us);
        if (!same_record(&x, &h)) steady = false;
    }
    CHECK(steady, "the held record does not change while it holds (each change is sent at once)");
    play(&r, 11);                                        /* past the lead */
    LinkShow j = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(j.epoch == h.epoch && j.rate == 1 && j.base_us == r.c.show.base_us && j.base_seconds == r.c.show.base_seconds,
          "after the lead: the slide's own schedule, the same epoch (no new start)");
    CHECK(near(shown_time(&j, r.now_us), video_time(&r), 1e-9), "both CRTs at the same time (%.4f)", shown_time(&j, r.now_us));

    /* the slide's video goes to a new place (a seek): the second display's goes there too */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);         /* paused */
    LinkShow p = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(p.epoch == j.epoch && p.rate == 0 && p.base_seconds == r.c.show.base_seconds, "paused: paused where it stands, no new start");
    r.clock = 20;
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);
    LinkShow k = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(k.epoch == j.epoch + 1 && k.base_seconds == 20 && k.rate == 0, "the slide's seek to 20: a new start there");

    /* taken over while playing, then paused inside the lead: a new start where it stands */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    play(&r, 30);
    talk_video_share_step(&s, &r.c, false, r.now_us);
    LinkShow h2 = talk_video_share_step(&s, &r.c, true, r.now_us);
    play(&r, 10);
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, false, false);
    LinkShow q = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(h2.rate == 0 && q.epoch == h2.epoch + 1 && q.rate == 0 && q.base_seconds == r.c.show.base_seconds,
          "paused inside the lead: a new start on the paused frame (%.4f)", q.base_seconds);

    /* near the end: the held frame is the last one */
    r.now_us += (uint64_t)(FRAME * US);
    r.clock = 29.5;
    frame(&r, true, false, false, false, false);
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, true, false, false, true, false);
    talk_video_share_step(&s, &r.c, false, r.now_us);
    LinkShow e = talk_video_share_step(&s, &r.c, true, r.now_us);
    CHECK(e.rate == 0 && near(e.base_seconds, 30 - TALK_VIDEO_END_GAP, 1e-9), "taken over 0.5 s before the end: held on the last frame");

    /* the slide left: off */
    r.now_us += (uint64_t)(FRAME * US);
    frame(&r, false, false, false, false, false);
    CHECK(!talk_video_share_step(&s, &r.c, true, r.now_us).active, "the video slide left: off");
}

/* ---- what the second display is told to show (the user's rule, 2026-12-06) ---- */

static void test_second_view(void)
{
    static const int companions[] = { TALK_COMPANION_NONE, TALK_COMPANION_TIMELINE, TALK_COMPANION_VIDEO,
        TALK_COMPANION_RFID_MATCH, TALK_COMPANION_RFID_RINGDOWN, TALK_COMPANION_BOT_SEARCH, TALK_COMPANION_BOT_EVAL,
        TALK_COMPANION_THANKS, TALK_COMPANION_TESTCARD, 5 };
    for (size_t i = 0; i < sizeof companions / sizeof companions[0]; i++) {
        TalkSecondView off = talk_second_view(companions[i], false), on = talk_second_view(companions[i], true);
        CHECK(off.view == LAB_SECOND_PLAYER && off.companion == 0, "companion %d, override off: the visitor's game", companions[i]);
        CHECK(on.view != LAB_SECOND_PLAYER && on.view != LAB_SECOND_AUTO, "companion %d, override on: never the game", companions[i]);
    }
    TalkSecondView v = talk_second_view(TALK_COMPANION_TIMELINE, true);
    CHECK(v.view == LAB_SECOND_TIMELINE && v.companion == 0, "a window slide's companion: the timeline view");
    v = talk_second_view(TALK_COMPANION_RFID_MATCH, true);
    CHECK(v.view == LAB_SECOND_PAGE && v.companion == TALK_COMPANION_RFID_MATCH, "a page companion: PAGE and its number");
    v = talk_second_view(TALK_COMPANION_NONE, true);
    CHECK(v.view == LAB_SECOND_PAGE && v.companion == TALK_COMPANION_NONE, "no view of its own: the presentation card (PAGE, 0)");
    v = talk_second_view(TALK_COMPANION_VIDEO, true);
    CHECK(v.view == LAB_SECOND_PAGE && v.companion == TALK_COMPANION_NONE, "the video slide: the card, under the video itself");
}

int main(void)
{
    test_dissolve();
    test_clean();
    test_clean_hidden_at_entry();
    test_video_entry();
    test_video_preroll();
    test_video_seeks();
    test_video_odd();
    test_video_share();
    test_second_view();
    printf("talk_loop_rules_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

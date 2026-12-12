/*
 * second_resume_test.c - make check_second_resume: when the second display shows GAME
 * RESUMED (visual_lab/tree3d/second_resume.c), without a window.
 *
 * Each case is a little story told in segments of frames at 60 Hz: what the second CRT
 * shows (the visitor's game or something else), whether the link is down, whether the talk
 * holds the visitor's clock, and whether the Pi 5 names the view at all (talk mode). The
 * test plays the story through the rule and compares every card it puts up, when and with
 * which words, with the story's expected cards: after a take-over of half a second or more,
 * never after a flicker; with "Your clock was stopped meanwhile." exactly when the clock was
 * held while the game was away; held back while the clock still stands when the game comes
 * back (the live input board slide) and shown the frame it runs again; never over the offline
 * notice, never in the old loops, never twice. A second pass plays every story with uneven
 * frame times (a slow display) and must give the same cards.
 */
#include "visual_lab/tree3d/second_resume.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* What the second display is doing for a stretch of time. */
enum { GAME, AWAY };                            /* the player's view, or another view */
typedef struct { double seconds; int shown; bool offline, held, talk; } Segment;
/* A card the story expects: at the start of segment `segment` (its first frame), with these words. */
typedef struct { int segment; bool clock_was_held; } Card;
typedef struct { const char *name; Segment seg[8]; int segments; Card card[4]; int cards; } Story;

#define T true
#define F false
static const Story stories[] = {
    { "old loops: a colour test and the game, no talk",
      { { 2, GAME, F, F, F }, { 3, AWAY, F, F, F }, { 2, GAME, F, F, F } }, 3, { { 0 } }, 0 },
    { "the game alone, the clock held for a while: nothing left the screen",
      { { 2, GAME, F, F, T }, { 3, GAME, F, T, T }, { 2, GAME, F, F, T } }, 3, { { 0 } }, 0 },
    { "a take-over of 4 s, the clock running",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, F, T }, { 3, GAME, F, F, T } }, 3, { { 2, false } }, 1 },
    { "a take-over of 4 s, the clock held while away",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, T, T }, { 3, GAME, F, F, T } }, 3, { { 2, true } }, 1 },
    { "a flicker of 0.3 s: no card",
      { { 2, GAME, F, F, T }, { 0.3, AWAY, F, T, T }, { 3, GAME, F, F, T } }, 3, { { 0 } }, 0 },
    { "back with the clock still held (input_live, T off): the card waits until it runs",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, T, T }, { 3, GAME, F, T, T }, { 3, GAME, F, F, T } }, 4, { { 3, true } }, 1 },
    { "the clock held only after the game came back: still the clock's words",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, F, T }, { 0.05, GAME, F, T, T }, { 3, GAME, F, F, T } }, 4, { { 3, true } }, 1 },
    { "waiting for the clock, the link goes down: the card only once the link is back",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, T, T }, { 1, GAME, F, T, T }, { 2, GAME, T, F, T }, { 2, GAME, F, F, T } }, 5,
      { { 4, true } }, 1 },
    { "the link drops during a take-over: the game shows offline, the card when the link is back",
      { { 2, GAME, F, F, T }, { 3, AWAY, F, T, T }, { 4, GAME, T, T, T }, { 3, GAME, F, F, T } }, 4, { { 3, true } }, 1 },
    { "the link drops with the game on screen: no card when it is back",
      { { 2, GAME, F, F, T }, { 4, GAME, T, F, T }, { 3, GAME, F, F, T } }, 3, { { 0 } }, 0 },
    { "waiting for the clock, a second short take-over: one card, the clock's words",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, T, T }, { 1, GAME, F, T, T }, { 0.2, AWAY, F, T, T }, { 3, GAME, F, F, T } }, 5,
      { { 4, true } }, 1 },
    { "waiting for the clock, the talk ends: no card",
      { { 2, GAME, F, F, T }, { 4, AWAY, F, T, T }, { 1, GAME, F, T, T }, { 3, GAME, F, F, F } }, 4, { { 0 } }, 0 },
    { "two take-overs: held during the first only",
      { { 2, GAME, F, F, T }, { 3, AWAY, F, T, T }, { 4, GAME, F, F, T }, { 3, AWAY, F, F, T }, { 3, GAME, F, F, T } }, 5,
      { { 2, true }, { 4, false } }, 2 },
    { "the clock held on the game before a take-over that does not hold it",
      { { 2, GAME, F, T, T }, { 2, GAME, F, F, T }, { 3, AWAY, F, F, T }, { 3, GAME, F, F, T } }, 4, { { 3, false } }, 1 },
    { "the display starts during a take-over, then gets the game",
      { { 3, AWAY, F, T, T }, { 3, GAME, F, F, T } }, 2, { { 1, true } }, 1 },
};
#undef T
#undef F
enum { STORIES = sizeof stories / sizeof stories[0] };

/* Frame lengths: even 60 Hz, or uneven (a slow display: 1/60, then 50 ms, then 1/30 ... ). */
static double frame_length(int frame, bool uneven)
{
    static const double pattern[] = { 1.0 / 60, 0.050, 1.0 / 30, 1.0 / 60, 0.021 };
    return uneven ? pattern[frame % 5] : 1.0 / 60;
}

static void play(const Story *story, bool uneven)
{
    SecondResume r;
    second_resume_reset(&r);
    Card got[16];
    int cards = 0, frame = 0;
    double now = 1000, start = now;   /* a display that has been running for a while */
    for (int s = 0; s < story->segments; s++) {
        const Segment *g = &story->seg[s];
        double end = start + g->seconds;
        bool first = true;
        for (; now < end - 1e-9; now += frame_length(frame++, uneven)) {
            SecondResumeInput in = { .talk = g->talk, .player = g->shown == GAME, .offline = g->offline,
                                     .held = g->held, .now = now };
            bool words = false;
            if (second_resume_update(&r, &in, &words)) {
                CHECK(first, "%s%s: a card in the middle of segment %d (t %.3f s), not at its start", story->name,
                      uneven ? " (uneven frames)" : "", s, now - start);
                if (cards < 16) got[cards++] = (Card){ s, words };
                else cards++;
            }
            first = false;
        }
        start = end;
    }
    CHECK(cards == story->cards, "%s%s: %d card(s), expected %d", story->name, uneven ? " (uneven frames)" : "",
          cards, story->cards);
    for (int i = 0; i < cards && i < story->cards && i < 16; i++) {
        CHECK(got[i].segment == story->card[i].segment, "%s%s: card %d at segment %d, expected %d", story->name,
              uneven ? " (uneven frames)" : "", i + 1, got[i].segment, story->card[i].segment);
        CHECK(got[i].clock_was_held == story->card[i].clock_was_held, "%s%s: card %d says the clock %s, expected %s",
              story->name, uneven ? " (uneven frames)" : "", i + 1, got[i].clock_was_held ? "was stopped" : "ran",
              story->card[i].clock_was_held ? "was stopped" : "ran");
    }
}

/* The half-second rule at its edge: exactly 0.5 s away gives a card, just under it none. */
static void edge(void)
{
    for (int k = 0; k < 2; k++) {
        double away = k ? SECOND_RESUME_AWAY_SECONDS : SECOND_RESUME_AWAY_SECONDS - 0.001;
        SecondResume r;
        second_resume_reset(&r);
        bool words = true;
        SecondResumeInput in = { .talk = true, .player = true, .now = 10 };
        second_resume_update(&r, &in, &words);
        in.player = false;
        second_resume_update(&r, &in, &words);
        in.player = true;
        in.now = 10 + away;
        bool shown = second_resume_update(&r, &in, &words);
        CHECK(shown == (k == 1), "away %.3f s: card %s", away, shown ? "shown" : "not shown");
        CHECK(!k || !words, "away %.3f s, clock running: the words say it ran", away);
    }
}

int main(void)
{
    for (int i = 0; i < STORIES; i++) {
        play(&stories[i], false);
        play(&stories[i], true);
    }
    edge();
    if (failures) {
        printf("second_resume_test: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    printf("second_resume_test: %d stories, even and uneven frames, %d checks pass\n", STORIES, checks);
    return 0;
}

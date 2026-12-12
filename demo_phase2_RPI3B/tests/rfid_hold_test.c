/*
 * rfid_hold_test.c - make check_rfid_hold: where the second display's RFID view takes its field from
 * (rfid_secondary_source in visual_lab/tree3d/secondary_rfid.h), without a window.
 *
 * The Pi 5 sends the field's section only when it changes. A held or paused slide therefore sends
 * nothing more, and the second display used to start its own field model five seconds into every hold:
 * about 150 ms of the Pi 3B+'s render thread, a visible stall, for the same picture (second.md 2.5). The
 * rule now keeps the master's last section while the master holds its time still. Each story below is
 * played at 60 frames a second through the same bookkeeping as the view (a section is "streaming" for
 * half a second after it arrives; the time without one is counted from the first frame without) and the
 * source of every frame is compared with the story's: a hold of any length never starts the model; a
 * running stream that pauses gets its five seconds of grace as before; a display that joins a held slide
 * before any section has arrived, or that has no master, computes the field itself as before. Then the
 * rule's table at its edges.
 */
#include "visual_lab/tree3d/secondary_rfid.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *source_name(RfidFieldSource s)
{
    return s == RFID_FIELD_STREAMED ? "STREAMED" : s == RFID_FIELD_HELD ? "HELD" : s == RFID_FIELD_WAIT ? "WAIT" : "LOCAL";
}

/* A stretch of a story: the link, the master's playback rate, and whether a section arrives each frame. */
typedef struct { double seconds; bool linked; double playback; bool sections; } Stretch;
typedef struct {
    const char *name;
    Stretch part[6];
    int parts;
    bool local_ever;      /* the field model starts at some frame */
    double local_after;   /* ... first at this second of the story (when local_ever) */
    bool held_seen;       /* some frame keeps the master's last section because it holds */
} Story;

#define T true
#define F false
static const Story stories[] = {
    { "a held slide for 10 s (rfid_board's hold): never the local model",
      { { 2, T, 1, T }, { 10, T, 0, F } }, 2, F, 0, T },
    { "the old show paused on RFID for 60 s",
      { { 3, T, 1, T }, { 60, T, 0, F } }, 2, F, 0, T },
    { "held, then running again: the master's stream comes back",
      { { 2, T, 1, T }, { 8, T, 0, F }, { 3, T, 1, T } }, 3, F, 0, T },
    { "a running stream pauses for 3 s (the master busy): the grace keeps the last section",
      { { 2, T, 1, T }, { 3, T, 1, F }, { 2, T, 1, T } }, 3, F, 0, F },
    { "a running stream stops for 8 s with the playback on: the model starts after the grace, as before",
      { { 2, T, 1, T }, { 8, T, 1, F } }, 2, T, 2 + RFID_SECONDARY_FRESH_SECONDS + RFID_SECONDARY_GRACE_SECONDS, F },
    { "joining a running slide, the first section after 0.3 s: no model",
      { { 0.3, T, 1, F }, { 4, T, 1, T } }, 2, F, 0, F },
    { "joining a held slide before any section came: the model after half a second, as before",
      { { 6, T, 0, F } }, 1, T, RFID_SECONDARY_FRESH_SECONDS, F },
    { "no master at all: the model from the first frame",
      { { 3, F, 1, F } }, 1, T, 0, F },
    { "held, then the link drops: the model at once, as before (the old show's LINK LOST)",
      { { 2, T, 1, T }, { 3, T, 0, F }, { 2, F, 0, F } }, 3, T, 5, T },
    { "a hold with the playback rate not a number: read as held",
      { { 2, T, 1, T }, { 8, T, NAN, F } }, 2, F, 0, T },
};
#undef T
#undef F

/* The view's bookkeeping (secondary_rfid.c choose_slice), frame by frame at `hz`. */
static void play(const Story *s, double hz)
{
    bool have = false;
    double remote_at = -1e9, unfed_since = -1, now = 0;
    bool local_seen = false, held_seen = false;
    double local_at = -1;
    for (int p = 0; p < s->parts; p++) {
        const Stretch *part = &s->part[p];
        int frames = (int)llround(part->seconds * hz);
        for (int f = 0; f < frames; f++, now += 1.0 / hz) {
            if (part->sections) { have = true; remote_at = now; }
            bool streaming = have && now - remote_at < RFID_SECONDARY_FRESH_SECONDS;
            if (streaming) unfed_since = -1;
            else if (unfed_since < 0) unfed_since = now;
            RfidFieldSource source = rfid_secondary_source(part->linked, streaming, have, part->playback, now - unfed_since);
            if (source == RFID_FIELD_LOCAL && !local_seen) { local_seen = true; local_at = now; }
            if (source == RFID_FIELD_HELD) held_seen = true;
        }
    }
    CHECK(local_seen == s->local_ever, "%s (%.0f Hz): the local field model %s, expected %s", s->name, hz,
          local_seen ? "starts" : "never starts", s->local_ever ? "to start" : "never");
    if (local_seen && s->local_ever)
        CHECK(fabs(local_at - s->local_after) <= 1.5 / hz, "%s (%.0f Hz): the model starts at %.3f s, expected %.3f s", s->name, hz,
              local_at, s->local_after);
    CHECK(held_seen == s->held_seen, "%s (%.0f Hz): the master's hold %s, expected %s", s->name, hz, held_seen ? "seen" : "not seen",
          s->held_seen ? "seen" : "not seen");
}

/* The rule's table at its edges. */
static void table(void)
{
    const double grace = RFID_SECONDARY_GRACE_SECONDS, fresh = RFID_SECONDARY_FRESH_SECONDS, hold_for[] = { 0, 4.9, 5.1, 3600, 1e9 };
    for (int linked = 0; linked < 2; linked++)
        for (int have = 0; have < 2; have++)
            CHECK(rfid_secondary_source(linked, true, have, 0, 0) == RFID_FIELD_STREAMED, "streaming is the master's field");
    for (size_t i = 0; i < sizeof hold_for / sizeof hold_for[0]; i++) {
        RfidFieldSource s = rfid_secondary_source(true, false, true, 0, hold_for[i]);
        CHECK(s == RFID_FIELD_HELD, "held %.1f s: %s, expected HELD", hold_for[i], source_name(s));
        s = rfid_secondary_source(true, false, true, -1, hold_for[i]);
        CHECK(s == RFID_FIELD_HELD, "a negative rate, %.1f s: %s, expected HELD", hold_for[i], source_name(s));
        s = rfid_secondary_source(false, false, true, 0, hold_for[i]);
        CHECK(s == RFID_FIELD_LOCAL, "held but unlinked, %.1f s: %s, expected LOCAL", hold_for[i], source_name(s));
    }
    CHECK(rfid_secondary_source(true, false, true, 1, grace - 1e-6) == RFID_FIELD_WAIT, "a running stream's pause just inside the grace");
    CHECK(rfid_secondary_source(true, false, true, 1, grace) == RFID_FIELD_LOCAL, "a running stream's pause at the end of the grace");
    CHECK(rfid_secondary_source(true, false, true, 0.5, grace + 1) == RFID_FIELD_LOCAL, "half speed is running: no hold");
    for (int rate = 0; rate < 2; rate++) {
        CHECK(rfid_secondary_source(true, false, false, rate, fresh - 1e-6) == RFID_FIELD_WAIT, "no section yet, just inside");
        CHECK(rfid_secondary_source(true, false, false, rate, fresh) == RFID_FIELD_LOCAL, "no section yet, at the limit");
    }
}

int main(void)
{
    table();
    const double rates[] = { 60, 70, 23 };   /* the second CRT, the Pi 5's rate, a display that is struggling */
    for (size_t r = 0; r < sizeof rates / sizeof rates[0]; r++)
        for (size_t i = 0; i < sizeof stories / sizeof stories[0]; i++) play(&stories[i], rates[r]);
    printf("rfid_hold_test: %d stories at 60, 70 and 23 Hz and the rule's table: %d checks, %d failed\n",
           (int)(sizeof stories / sizeof stories[0]), checks, failures);
    return failures ? 1 : 0;
}

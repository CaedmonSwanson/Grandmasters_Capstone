/*
 * talk_engine.c - the slide engine (talk_engine.h): which slide is up, how far it has
 * played, who has the second display, the talk timer, AUTO, and the place a restart
 * comes back to (pure C, no raylib; make check_talk tests every rule). The frame loop
 * owns one engine: keys, clicks and scripts move it, talk_update advances it once a
 * frame, and the loop draws from slide, position, clock and play.
 *
 * A slide plays a timeline. A page or the video plays its own length; a window slide
 * plays one or two windows of a scene's clock end to end, at the row's rate times the
 * scene's own rate (spine.md 2.4). At the end the row's `end` holds the slide, loops its
 * last window (a cut, which the loop dissolves), plays both windows again from the first
 * (TALK_END_CYCLE, the user's round 4 for rfid_board: a cut too) or sweeps the last window
 * back and forth (no cut; the scene's time eases to rest at each turn, so a camera turns
 * there instead of bouncing back at full speed). A window or the video holds 1e-4 s inside its end, so the
 * scene never shows its next stage and the video never restarts; a page holds on exactly
 * its length, so draw(length) is its last picture. The second display follows one setting,
 * the presenter's override (the user's rule of 2026-12-06: "the toggle is always a manual
 * thing"): T or a click on the 2ND switch turns it on or off, and nothing else does, not a
 * slide change, AUTO, the link, a timer or a restart. While it is on, the second display shows
 * the view of whatever slide is on screen, slide after slide; while it is off, the visitor's
 * game. While SOURCE CODE or PCB covers the slide (talk_cover) its clock holds. second_epoch
 * moves once for every call that changes the slide, the override or the companion's clock line.
 * Every slide but the video and a TALK_REAL_TIME row plays at the deck's animation_speed (speed):
 * talk_update moves its clock speed x dt, and the idle clock of a page's idle motion as fast, so a
 * page's animation, a window's scene and its overlay keep together, and the rates the link publishes
 * carry the same factor (the RFID scene's stated time scale
 * reads the published rate, so it stays true). Where spine.md 2.4 leaves a choice open, the comment at the
 * code says what was chosen.
 *
 * A page may declare steps (TalkPage.steps; the user's "space breaks", 2026-12-07): its clock holds at the
 * end of each step as it holds at the end of a page, and Space (talk_next) plays the next step from where
 * the last one ended; only on the last step does it go to the next slide. Left (talk_prev) undoes the
 * last Space: back to the end of the step before, held. Space before a step has played out skips the
 * rest of it: a jump of the clock, counted as a cut, which the loop dissolves. AUTO plays the steps one
 * after the other and leaves the slide only once the last has played out.
 */
#include "talk_engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HOLD_GAP 1e-4     /* a window or the video holds this far inside its end */
#define CHAIN_GAP 1e-6    /* two chained windows closer than this at the joint are one motion */
#define AUTO_SECONDS 5.0  /* AUTO shows every slide at least this long */
#define PI 3.14159265358979323846   /* a sweep's ease (strict C11 has no M_PI) */

/* ---- the slide on screen ---- */

/* Slides the engine can play: none without a deck, never more than its timing table holds. */
static int slide_count(const TalkEngine *e)
{
    if (!e || !e->deck || !e->deck->slide || e->deck->count < 1) return 0;
    return e->deck->count < TALK_MAX_SLIDES ? e->deck->count : TALK_MAX_SLIDES;
}

static const TalkSlide *row(const TalkEngine *e) { return &e->deck->slide[e->slide]; }
static const TalkTiming *timing(const TalkEngine *e) { return &e->timing[e->slide]; }
static bool is_window(const TalkEngine *e) { return row(e)->kind == TALK_WINDOW; }

static int section_of(const TalkEngine *e)
{
    int s = row(e)->section;
    return s < 0 ? 0 : s >= TALK_SECTIONS ? TALK_SECTIONS - 1 : s;
}

/* A positive finite number, or the fallback: the row's rate 0 (left out) reads as 1 (ruling 42),
 * and so does a scene rate or a step the loop could not measure. */
static double positive_or(double x, double fallback)
{
    return x > 0 && isfinite(x) ? x : fallback;
}

/* The slide's pace: the deck's animation_speed, except the video and a TALK_REAL_TIME row (engine_speed's
 * race "at true speed"), which play at real time. */
static double pace(const TalkEngine *e)
{
    return row(e)->kind == TALK_VIDEO || (row(e)->flags & TALK_REAL_TIME) ? 1 : positive_or(e->speed, 1);
}

static int part_count(const TalkEngine *e) { return is_window(e) && timing(e)->parts == 2 ? 2 : 1; }
static double part_length(const TalkTiming *t, int i) { return fabs(t->end[i] - t->begin[i]); }
static int part_sign(const TalkTiming *t, int i) { return t->end[i] < t->begin[i] ? -1 : 1; }

/* The whole timeline in played units: the windows end to end, or a page's or the video's length. */
static double total_length(const TalkEngine *e)
{
    const TalkTiming *t = timing(e);
    if (!is_window(e)) return t->end[0] > 0 ? t->end[0] : 0;
    return part_count(e) == 2 ? part_length(t, 0) + part_length(t, 1) : part_length(t, 0);
}

/* A page's steps (1 for a slide without; a window and the video have none). */
static int step_count(const TalkEngine *e)
{
    return row(e)->kind == TALK_PAGE && timing(e)->steps > 1 ? timing(e)->steps : 1;
}

/* Where a page's step starts on its clock: where the step before ended. */
static double step_start(const TalkEngine *e, int step)
{
    return step > 0 ? timing(e)->step_end[step - 1] : 0;
}

/* Where the slide holds, in played units. A window plays to its end and its position stays
 * HOLD_GAP inside (place); the video stops HOLD_GAP before its end; a page on the end of the
 * step playing, its last step's on its length. */
static double hold_point(const TalkEngine *e)
{
    double length = total_length(e);
    if (row(e)->kind == TALK_VIDEO) return length > HOLD_GAP ? length - HOLD_GAP : 0;
    if (e->step < step_count(e) - 1) return fmin(timing(e)->step_end[e->step], length);
    return length;
}

/* What the end of the timeline does. Pages and the video hold; so does a still last window, and a cycle
 * of windows that are all stills. */
static TalkEnd end_mode(const TalkEngine *e)
{
    if (!is_window(e)) return TALK_END_HOLD;
    TalkEnd end = row(e)->end;
    if (end == TALK_END_CYCLE) return total_length(e) > 0 ? TALK_END_CYCLE : TALK_END_HOLD;
    if (part_length(timing(e), part_count(e) - 1) <= 0) return TALK_END_HOLD;
    return end == TALK_END_LOOP || end == TALK_END_PINGPONG ? end : TALK_END_HOLD;
}

/* +1 while the windows play out, -1 on the way back of a ping-pong (only on the last window). */
static int leg(const TalkEngine *e)
{
    if (!is_window(e) || e->part != part_count(e) - 1) return 1;
    return e->direction * part_sign(timing(e), e->part) < 0 ? -1 : 1;
}

/* A ping-pong's way along its window. played runs the triangle (0 at the window's begin,
 * `length` at its end) at a steady rate; the scene is shown at (1 - cos) / 2 of it, so the
 * scene's time slows to rest at each end and turns there instead of bouncing back at full
 * speed (input_live's camera). The ends, the middle and the time a sweep takes stay the
 * triangle's; through the middle the scene moves pi/2 times the window's mean rate. A sweep
 * also sets off from rest, so a first window that meets it would stop there (no row does). */
static double sweep_ease(double along, double length)
{
    return length > 0 ? length * (1 - cos(PI * along / length)) / 2 : along;
}

/* part, position and direction from played and the leg. direction is the way the scene's time
 * moves: -1 on a backwards window and on a ping-pong's way back. A ping-pong's window is eased
 * (sweep_ease). The last window never shows its very end (HOLD_GAP inside, after the ease): at
 * the end of a hold or at a ping-pong's turn the scene stays on its stage. */
static void place(TalkEngine *e, int way)
{
    if (!is_window(e)) {
        e->part = 0;
        e->direction = 1;
        e->position = e->clock;
        return;
    }
    const TalkTiming *t = timing(e);
    int n = part_count(e), i = n == 2 && e->played >= part_length(t, 0) ? 1 : 0;
    double length = part_length(t, i), along = i ? e->played - part_length(t, 0) : e->played;
    along = fmin(fmax(along, 0), length);
    if (i == n - 1 && end_mode(e) == TALK_END_PINGPONG) along = sweep_ease(along, length);
    if (i == n - 1 && length > HOLD_GAP && along > length - HOLD_GAP) along = length - HOLD_GAP;
    e->part = i;
    e->position = t->begin[i] + part_sign(t, i) * along;
    e->direction = (i == n - 1 ? way : 1) * part_sign(t, i);
}

/* Back to the first frame: every clock of the slide at 0, the first window or step at its begin. */
static void to_start(TalkEngine *e)
{
    e->clock = e->played = 0;
    e->part = e->step = 0;
    place(e, 1);
}

/* A slide with nothing to play holds at once: a still window (end == begin), a page or the video of length 0. */
static void hold_if_still(TalkEngine *e)
{
    if (e->play == TALK_RUN && end_mode(e) == TALK_END_HOLD && e->played >= hold_point(e)) e->play = TALK_HELD;
}

/* Two chained windows that do not meet are a jump in the scene: a cut, which the loop dissolves. */
static bool chained_cut(const TalkTiming *t)
{
    return fabs(t->begin[1] - t->end[0]) > CHAIN_GAP;
}

/* Moves the slide on by `step` seconds of its clock. A page or the video plays `step` seconds; a window
 * moves step x rate x scene_rate scene seconds along its windows. With count_cuts, a jump between two
 * chained windows and every loop or cycle wrap add 1 to cuts (a ping-pong's turn does not). Returns true when the
 * slide reached its hold: its clock then stops at the moment the end was reached. */
static bool play_step(TalkEngine *e, double step, double scene_rate, bool count_cuts)
{
    TalkEnd end = end_mode(e);
    if (step <= 0) return end == TALK_END_HOLD && e->played >= hold_point(e);
    if (!is_window(e)) {
        double hold = hold_point(e);
        bool held = e->played + step >= hold;
        e->played = held ? hold : e->played + step;
        e->clock = e->played;
        place(e, 1);
        return held;
    }
    const TalkTiming *t = timing(e);
    int n = part_count(e), way = leg(e);
    double move = step * positive_or(row(e)->rate, 1) * scene_rate;
    double length = total_length(e), last = part_length(t, n - 1), base = length - last;
    if (way > 0) {
        double before = e->played;
        bool chain = count_cuts && n == 2 && before < base && chained_cut(t);
        if (end == TALK_END_HOLD && before + move >= length) {
            e->clock += step * (length - before) / move;    /* only the time the windows still needed */
            e->played = length;
            if (chain) e->cuts++;
            place(e, 1);
            return true;
        }
        e->clock += step;
        e->played = before + move;
        if (chain && e->played >= base) e->cuts++;
        if (e->played < length) {
            place(e, 1);
            return false;
        }
        double over = e->played - length;
        if (end == TALK_END_LOOP || end == TALK_END_CYCLE) {
            /* back to the start of the last window (a cycle: of the first), once for every time the step
             * reaches the end; a cycle that goes on into its second window in the same step cuts there too */
            double span = end == TALK_END_CYCLE ? length : last, start = length - span;
            if (count_cuts) e->cuts += 1 + (unsigned)fmin(floor(over / span), 1e6);
            e->played = start + fmod(over, span);
            if (count_cuts && end == TALK_END_CYCLE && n == 2 && e->played >= base && chained_cut(t)) e->cuts++;
            place(e, 1);
            return false;
        }
        e->played = length;     /* PINGPONG: what is left of the step goes back */
        way = -1;
        move = over;
    } else {
        e->clock += step;
    }
    /* the ping-pong: a triangle over the last window, u = 0 at its begin, `last` at its end
     * (played stays linear; place eases the scene's time over it) */
    double x = e->played - base, u = fmod((way > 0 ? x : 2 * last - x) + move, 2 * last);
    if (u <= last) {
        e->played = base + u;
        way = 1;
    } else {
        e->played = base + 2 * last - u;
        way = -1;
    }
    place(e, way);
    return false;
}

/* ---- the second display's clock line and the epoch ---- */

/* The companion's clock moves (the loop publishes rate 1) while the slide runs and is not covered. */
static bool moving(const TalkEngine *e)
{
    return e->play == TALK_RUN && !e->covered;
}

typedef struct { bool moving, second; unsigned epoch; } Mark;

static Mark mark(const TalkEngine *e)
{
    return (Mark){ moving(e), e->second_slide, e->second_epoch };
}

/* One step of second_epoch for a call that changed the slide, the second display's view or the
 * companion's clock line (jumped, or started or stopped moving); none when nothing changed. */
static void settle_epoch(TalkEngine *e, Mark m, bool jumped)
{
    if (jumped || moving(e) != m.moving || e->second_slide != m.second) e->second_epoch = m.epoch + 1;
}

/* ---- the override (the user's rule, 2026-12-06) ---- */

/* The presenter's override of the second display, on or off. second_slide is the override itself:
 * on, the second display shows the slide's own view (talk_loop_rules.h's talk_second_view); off, the
 * visitor's game. taken_for counts the true seconds since it last changed. Turned off, second_returned
 * marks the game's return for the loop's next frame (talk_update). Only talk_takeover_toggle and
 * talk_takeover_set call this: nothing else turns the override on or off. */
static void set_override(TalkEngine *e, bool on)
{
    if (on == e->second_slide) return;
    e->second_slide = on;
    e->second_returned = !on;
    e->taken_by = on ? TALK_BY_PRESENTER : TALK_BY_NOBODY;
    e->taken_for = 0;
}

/* ---- entering a slide ---- */

/* Entering a slide or restarting it: its clocks from 0. The take-over is the caller's. */
static void enter(TalkEngine *e)
{
    e->entry++;
    e->wall = e->dwell = 0;
    e->play = TALK_RUN;
    e->user_paused = e->manual = false;
    to_start(e);
    hold_if_still(e);
}

/* The deck moves to another slide (a key, a click, a script, AUTO). The override stays as it is:
 * on, the second display goes on to the new slide's own view. The talk timer starts by itself the
 * first time the deck leaves the opening with nothing on it. */
static void change_slide(TalkEngine *e, int slide, bool may_start_timer)
{
    int section_left = section_of(e);
    e->slide = slide;
    enter(e);
    if (may_start_timer && !e->automatic && !e->timer_running && e->elapsed == 0 && section_left == 0 && section_of(e) > 0)
        e->timer_running = true;
}

/* The next row AUTO plays: the one after this, after the last the first, skipping rows not in the talk. */
static int auto_next(const TalkEngine *e)
{
    int n = slide_count(e);
    for (int k = 1; k <= n; k++) {
        int i = (e->slide + k) % n;
        if (!(e->deck->slide[i].flags & TALK_OFF)) return i;
    }
    return (e->slide + 1) % n;
}

/* ---- a page's steps ---- */

/* Space plays a page's next step from where the step before ended (play); Left goes back to the end of
 * the step before, held there, as if the last Space had not been pressed. The clock jumps when Space
 * comes before a step has played out, or Left after Space: a cut. A paused slide is not paused after
 * either, as a slide is not when it is entered. */
static bool step_to(TalkEngine *e, int step, bool play)
{
    Mark m = mark(e);
    double at = play ? step_start(e, step) : timing(e)->step_end[step];
    bool jumped = e->played != at;
    e->step = step;
    e->played = e->clock = at;
    place(e, 1);
    if (e->play != TALK_WARMING) e->play = play ? TALK_RUN : TALK_HELD;
    e->user_paused = false;
    if (jumped) e->cuts++;
    hold_if_still(e);
    settle_epoch(e, m, jumped);
    return true;
}

/* The step a page's clock falls in: the first that ends at or after it (the last one past the end). */
static int step_at(const TalkEngine *e, double clock)
{
    int last = step_count(e) - 1, step = 0;
    while (step < last && clock > timing(e)->step_end[step]) step++;
    return step;
}

/* AUTO may leave the slide: it has no steps, its last step has played out, or it is paused (a pause
 * does not stop AUTO). */
static bool steps_done(const TalkEngine *e)
{
    return step_count(e) == 1 || e->play == TALK_PAUSED || (e->step == step_count(e) - 1 && e->play == TALK_HELD);
}

/* A page's steps as the engine plays them: the ends the page declared that rise and lie inside its
 * length, then its length; one step for a window, the video, or a page without steps. */
static void clean_steps(TalkTiming *t, TalkKind kind)
{
    double length = t->end[0] > 0 ? t->end[0] : 0;
    int n = 0;
    for (int i = 0; kind == TALK_PAGE && i < t->steps - 1 && i < TALK_MAX_STEPS - 1; i++) {
        double end = t->step_end[i];
        if (isfinite(end) && end > (n ? t->step_end[n - 1] : 0) && end < length) t->step_end[n++] = end;
    }
    t->step_end[n] = length;
    t->steps = n + 1;
    for (int i = n + 1; i < TALK_MAX_STEPS; i++) t->step_end[i] = 0;
}

/* ---- the public calls ---- */

void talk_engine_init(TalkEngine *e, const TalkDeck *deck, double takeover_seconds)
{
    if (!e) return;
    memset(e, 0, sizeof *e);
    e->deck = deck;
    e->speed = positive_or(deck ? deck->animation_speed : 0, 1);
    e->takeover_seconds = positive_or(takeover_seconds, 0);
    e->direction = 1;
    for (int i = 0; i < TALK_MAX_SLIDES; i++) {
        TalkTiming *t = &e->timing[i];
        t->parts = t->steps = 1;
        t->usable = true;
        if (i >= slide_count(e) || deck->slide[i].kind != TALK_WINDOW) continue;   /* a page's length comes from the loop */
        const TalkSlide *s = &deck->slide[i];
        t->parts = s->window[1].scene != TALK_NO_SCENE ? 2 : 1;
        for (int w = 0; w < 2; w++) {
            t->begin[w] = isfinite(s->window[w].begin) ? s->window[w].begin : 0;
            t->end[w] = isfinite(s->window[w].end) ? s->window[w].end : 0;
        }
    }
    if (!slide_count(e)) return;
    enter(e);
    e->second_epoch = 1;
}

void talk_engine_set_timing(TalkEngine *e, int slide, const TalkTiming *t)
{
    if (!t || slide < 0 || slide >= slide_count(e)) return;
    TalkTiming c = *t;
    c.parts = c.parts == 2 ? 2 : 1;
    for (int i = 0; i < 2; i++) {
        if (!isfinite(c.begin[i])) c.begin[i] = 0;
        if (!isfinite(c.end[i])) c.end[i] = 0;
    }
    c.why[sizeof c.why - 1] = 0;
    clean_steps(&c, e->deck->slide[slide].kind);
    if (slide != e->slide) {
        e->timing[slide] = c;
        return;
    }
    /* the slide on screen keeps its place inside the new timing, and holds or runs on as that says */
    Mark m = mark(e);
    int way = leg(e);
    double clock = e->clock;
    e->timing[slide] = c;
    if (e->step > step_count(e) - 1) e->step = step_count(e) - 1;
    e->played = fmin(fmax(e->played, 0), is_window(e) ? total_length(e) : hold_point(e));
    if (!is_window(e)) e->clock = e->played;
    place(e, way);
    if (e->play == TALK_HELD && (end_mode(e) != TALK_END_HOLD || e->played < hold_point(e)))
        e->play = e->user_paused ? TALK_PAUSED : TALK_RUN;
    hold_if_still(e);
    settle_epoch(e, m, e->clock != clock);
}

bool talk_goto(TalkEngine *e, int slide)
{
    if (slide < 0 || slide >= slide_count(e)) return false;
    if (slide == e->slide) {
        talk_restart(e);           /* the slide on screen starts again; the take-over stays as it is */
        return true;
    }
    Mark m = mark(e);
    change_slide(e, slide, true);
    settle_epoch(e, m, true);
    return true;
}

bool talk_next(TalkEngine *e)
{
    int n = slide_count(e);
    if (!n) return false;
    if (e->step < step_count(e) - 1) return step_to(e, e->step + 1, true);
    if (e->slide + 1 < n) return talk_goto(e, e->slide + 1);
    return e->automatic ? talk_goto(e, 0) : false;
}

bool talk_prev(TalkEngine *e)
{
    int n = slide_count(e);
    if (!n) return false;
    if (e->step > 0) return step_to(e, e->step - 1, false);
    if (e->slide > 0) return talk_goto(e, e->slide - 1);
    return e->automatic ? talk_goto(e, n - 1) : false;
}

int talk_step_count(const TalkEngine *e)
{
    return slide_count(e) ? step_count(e) : 1;
}

bool talk_section(TalkEngine *e, int section)
{
    if (!slide_count(e) || section < 0 || section >= TALK_SECTIONS) return false;
    int first = talk_deck_section_first(e->deck, section);
    return first >= 0 && first < slide_count(e) ? talk_goto(e, first) : false;
}

/* |step| sections that have slides, forwards or backwards; as far as the deck goes. */
bool talk_section_step(TalkEngine *e, int step)
{
    if (!slide_count(e) || !step) return false;
    int way = step > 0 ? 1 : -1, left = step > 0 ? step : -step, target = -1;
    for (int s = section_of(e) + way; s >= 0 && s < TALK_SECTIONS && left > 0; s += way)
        if (talk_deck_section_first(e->deck, s) >= 0) {
            target = s;
            left--;
        }
    return target >= 0 ? talk_section(e, target) : false;
}

void talk_restart(TalkEngine *e)
{
    if (!slide_count(e)) return;
    Mark m = mark(e);
    enter(e);
    settle_epoch(e, m, true);
}

/* A held slide stays held (a pause changes nothing there); the GUI offers REPLAY instead. */
void talk_pause(TalkEngine *e, bool paused)
{
    if (!slide_count(e)) return;
    Mark m = mark(e);
    e->user_paused = paused;
    if (paused && e->play == TALK_RUN) e->play = TALK_PAUSED;
    if (!paused && e->play == TALK_PAUSED) e->play = TALK_RUN;
    settle_epoch(e, m, false);
}

/* manual stays set until the slide is left or restarted: the loop eases a moved camera home when
 * the slide is resumed (main.c:1431-1432) and may ask at any time whether the hand moved it. */
void talk_hold_for_hand(TalkEngine *e)
{
    if (!slide_count(e)) return;
    talk_pause(e, true);
    e->manual = true;
}

void talk_cover(TalkEngine *e, bool covered)
{
    if (!slide_count(e) || covered == e->covered) return;
    Mark m = mark(e);
    e->covered = covered;
    settle_epoch(e, m, true);
}

/* The scene's own rate is not known here, so a window's clock maps to played x the row's rate
 * alone (only the input board's stage plays its scene slower: show_rate 0.4, main.c:290). The clock
 * is the slide's own (at its pace), so a seek lands on the same picture whatever the pace. On a page
 * with steps it lands in the step that holds that time (on a step's end: that step, held there). */
void talk_seek(TalkEngine *e, double clock)
{
    if (!slide_count(e)) return;
    Mark m = mark(e);
    to_start(e);
    e->step = step_at(e, positive_or(clock, 0));
    play_step(e, positive_or(clock, 0), 1, false);
    e->user_paused = true;
    e->play = TALK_PAUSED;
    settle_epoch(e, m, true);
}

void talk_update(TalkEngine *e, double dt, double wall_dt, double scene_rate, bool ready)
{
    if (!slide_count(e)) return;
    Mark m = mark(e);
    double step = positive_or(dt, 0) * pace(e), wall = positive_or(wall_dt, 0);   /* step: at the slide's pace */
    e->wall += wall;
    e->idle += wall * pace(e);     /* a page's idle motion (a held slide's loop, a breathing mark) keeps the pace too */

    /* second_returned has been up for one frame of the loop, which reads it before the commands that
     * can set it: this update clears it once time has passed since the player's view came back */
    if (e->second_returned && !e->second_slide && e->taken_for > 0) e->second_returned = false;

    /* the talk timer counts true seconds: paused, warming or covered alike */
    if (e->timer_running) {
        e->elapsed += wall;
        e->section_elapsed[section_of(e)] += wall;
    }

    /* takeover_seconds is not read: the override ends only by the presenter's hand (the user's rule) */
    e->taken_for += wall;

    /* AUTO: every slide for max(planned, 5) true seconds and until its last step has played out, then the
     * next; a covered slide waits */
    if (e->automatic && !e->covered) {
        e->dwell += wall;
        if (e->dwell >= fmax(row(e)->planned, AUTO_SECONDS) && steps_done(e)) {
            change_slide(e, auto_next(e), false);
            settle_epoch(e, m, true);
            return;
        }
    }

    /* covered by SOURCE CODE or PCB: the clock holds and play keeps its value (ruling 52) */
    if (e->covered) {
        settle_epoch(e, m, false);
        return;
    }
    /* the slide's data is not warm yet: it waits on its first frame */
    if (!ready) {
        bool jumped = e->clock != 0 || e->played != 0;
        e->play = TALK_WARMING;
        to_start(e);
        settle_epoch(e, m, jumped);
        return;
    }
    if (e->play == TALK_WARMING) {
        e->play = e->user_paused ? TALK_PAUSED : TALK_RUN;
        hold_if_still(e);
    }
    if (e->user_paused && e->play == TALK_RUN) e->play = TALK_PAUSED;
    if (e->play == TALK_RUN && play_step(e, step, positive_or(scene_rate, 1), true)) e->play = TALK_HELD;
    /* AUTO walks a page's steps at their own lengths: a step that has played out goes on to the next one
     * from where it ended (no jump, no cut) */
    if (e->automatic && e->play == TALK_HELD && e->step < step_count(e) - 1) {
        e->step++;
        e->play = TALK_RUN;
    }
    settle_epoch(e, m, false);
}

/* What the link publishes as the timeline's rate: scene seconds a second while a window plays its
 * scene forwards. 0 while it stands still or moves backwards (link_timeline.c only runs forwards),
 * while its second_time puts the second display on a fixed time, and on pages and the video. While
 * a sweep's time runs forwards it is the window's mean rate, steady: the eased time moves about it
 * and the second display slews to each state's time (a rate that changed every frame would make
 * every state urgent, link_net.c). The deck's one sweep, input_live, gives it a fixed time instead. */
double talk_playback_rate(const TalkEngine *e, double scene_rate)
{
    if (!slide_count(e) || !is_window(e) || !moving(e) || e->direction < 0) return 0;
    if (row(e)->second_time[e->part] > 0 || part_length(timing(e), e->part) <= 0) return 0;
    return talk_slide_rate(e, scene_rate);
}

/* A test's or a tool's pace; the program keeps the deck's. The clock does not jump: only what it adds
 * from the next frame on changes. */
void talk_engine_set_speed(TalkEngine *e, double speed)
{
    if (e) e->speed = positive_or(speed, 1);
}

/* The companion's clock line runs at this (the loop publishes it as the second display's rate). */
double talk_speed(const TalkEngine *e)
{
    return slide_count(e) ? pace(e) : 1;
}

double talk_slide_rate(const TalkEngine *e, double scene_rate)
{
    if (!slide_count(e)) return 0;
    if (!is_window(e)) return pace(e);
    return pace(e) * positive_or(row(e)->rate, 1) * positive_or(scene_rate, 1);
}

/* The loop reports the link every frame. The override does not follow it: with the link down the second
 * display shows the game under its offline notice by itself (second_view.h), and when the link comes back
 * it shows what the override says again. */
void talk_set_link(TalkEngine *e, bool up)
{
    if (e) e->link_up = up;
}

/* T always acts while there is a deck: on a slide without a view of its own the override shows the
 * presentation card, in AUTO and with the link down it is still the presenter's setting. */
bool talk_takeover_available(const TalkEngine *e)
{
    return slide_count(e) > 0;
}

void talk_takeover_toggle(TalkEngine *e)
{
    if (slide_count(e)) talk_takeover_set(e, !e->second_slide);
}

void talk_takeover_set(TalkEngine *e, bool on)
{
    if (!slide_count(e) || on == e->second_slide) return;
    Mark m = mark(e);
    set_override(e, on);
    settle_epoch(e, m, false);
}

void talk_timer_run(TalkEngine *e, bool run)
{
    if (e) e->timer_running = run;
}

/* Back to 0:00 and stopped: it starts by itself again the next time the deck leaves the opening. */
void talk_timer_reset(TalkEngine *e)
{
    if (!e) return;
    e->timer_running = false;
    e->elapsed = 0;
    memset(e->section_elapsed, 0, sizeof e->section_elapsed);
}

/* AUTO is for an unattended table: a paused slide plays on, and the talk timer stops (keeping its time)
 * so that it is not counting when the presenter turns AUTO off for a talk. The override stays as the
 * presenter left it. */
void talk_set_auto(TalkEngine *e, bool on)
{
    if (!slide_count(e) || on == e->automatic) return;
    Mark m = mark(e);
    e->automatic = on;
    e->dwell = 0;
    if (on) {
        e->timer_running = false;
        e->user_paused = false;
        if (e->play == TALK_PAUSED) e->play = TALK_RUN;
    }
    settle_epoch(e, m, false);
}

/* ---- the saved place ---- */

int talk_save(const TalkEngine *e, double unix_now, char *out, size_t size)
{
    if (!out || !size) return 0;
    out[0] = 0;
    if (!slide_count(e)) return 0;
    int n = snprintf(out, size, "talk-state 1\nslide %s\nelapsed %.3f\nrunning %d\nsaved %.3f\nsections",
                     row(e)->id, e->elapsed, e->timer_running ? 1 : 0, unix_now);
    for (int s = 0; s < TALK_SECTIONS && n > 0 && (size_t)n < size; s++)
        n += snprintf(out + n, size - (size_t)n, " %.3f", e->section_elapsed[s]);
    if (n > 0 && (size_t)n < size) n += snprintf(out + n, size - (size_t)n, "\nauto %d\n", e->automatic ? 1 : 0);
    if (n <= 0 || (size_t)n >= size) {
        out[0] = 0;
        return 0;
    }
    return n;
}

/* A whole number of the line, nothing after it but blanks. */
static bool read_number(const char *text, double *out)
{
    char *end;
    double d = strtod(text, &end);
    if (end == text || !isfinite(d)) return false;
    while (*end == ' ' || *end == '\t') end++;
    if (*end) return false;
    *out = d;
    return true;
}

static bool read_flag(const char *text, int *out)
{
    double d;
    if (!read_number(text, &d) || (d != 0 && d != 1)) return false;
    *out = (int)d;
    return true;
}

/* Every field of talk_save's text, or false: a file that is not whole is not used. */
typedef struct { char slide[32]; double elapsed, saved, sections[TALK_SECTIONS]; int running, automatic; } Saved;

static bool parse_saved(const char *text, Saved *out)
{
    unsigned have = 0;
    bool header = false;
    memset(out, 0, sizeof *out);
    for (const char *p = text; *p;) {
        const char *stop = strchr(p, '\n');
        size_t length = stop ? (size_t)(stop - p) : strlen(p);
        char line[256];
        if (length >= sizeof line) return false;
        memcpy(line, p, length);
        line[length] = 0;
        p += length + (stop ? 1 : 0);
        while (length && (line[length - 1] == '\r' || line[length - 1] == ' ' || line[length - 1] == '\t')) line[--length] = 0;
        char *key = line;
        while (*key == ' ' || *key == '\t') key++;
        if (!*key) continue;
        if (!header) {
            if (strcmp(key, "talk-state 1")) return false;
            header = true;
            continue;
        }
        char *value = key;
        while (*value && *value != ' ' && *value != '\t') value++;
        if (*value) *value++ = 0;
        while (*value == ' ' || *value == '\t') value++;
        if (!strcmp(key, "slide")) {
            if (!*value || strlen(value) >= sizeof out->slide || strchr(value, ' ')) return false;
            memcpy(out->slide, value, strlen(value) + 1);
            have |= 1;
        } else if (!strcmp(key, "elapsed")) {
            if (!read_number(value, &out->elapsed) || out->elapsed < 0) return false;
            have |= 2;
        } else if (!strcmp(key, "running")) {
            if (!read_flag(value, &out->running)) return false;
            have |= 4;
        } else if (!strcmp(key, "saved")) {
            if (!read_number(value, &out->saved)) return false;
            have |= 8;
        } else if (!strcmp(key, "sections")) {
            char *at = value;
            for (int s = 0; s < TALK_SECTIONS; s++) {
                char *end;
                out->sections[s] = strtod(at, &end);
                if (end == at || !isfinite(out->sections[s]) || out->sections[s] < 0) return false;
                at = end;
            }
            while (*at == ' ' || *at == '\t') at++;
            if (*at) return false;
            have |= 16;
        } else if (!strcmp(key, "auto")) {
            if (!read_flag(value, &out->automatic)) return false;
            have |= 32;
        }                                    /* another key: a later version's, not ours to judge */
    }
    return header && have == 63;
}

/* The talk comes back on its slide, from that slide's start, with the talk timer as if it had run on
 * through the restart and AUTO as it was. The override is not in the saved text, so a restarted program
 * starts with it off (the visitor's game); a restore changes nothing about it. */
bool talk_restore(TalkEngine *e, const char *text, double unix_now, double max_age)
{
    Saved saved;
    if (!slide_count(e) || !text || !parse_saved(text, &saved)) return false;
    int slide = talk_deck_find(e->deck, saved.slide);
    if (slide < 0 || slide >= slide_count(e)) return false;
    double gap = unix_now - saved.saved;
    if (!isfinite(gap) || !(max_age >= 0) || gap > max_age || gap < -max_age) return false;
    if (gap < 0) gap = 0;                    /* the clock was set back: no time is taken away */

    Mark m = mark(e);
    e->automatic = saved.automatic != 0;
    e->dwell = 0;
    if (slide != e->slide) change_slide(e, slide, false);
    else enter(e);
    e->timer_running = saved.running != 0;
    e->elapsed = saved.elapsed;
    memcpy(e->section_elapsed, saved.sections, sizeof e->section_elapsed);
    if (e->timer_running) {
        e->elapsed += gap;
        e->section_elapsed[section_of(e)] += gap;
    }
    settle_epoch(e, m, true);
    return true;
}

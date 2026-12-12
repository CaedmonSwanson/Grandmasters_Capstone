/*
 * second_resume.h - when the second display puts up GAME RESUMED (talk mode).
 *
 * In the talk the visitor's game (secondary_player.c) leaves the second CRT while the
 * presenter takes it over for a slide, while the video plays there, or while a colour test
 * holds it. When the game comes back after at least half a second away, the player's view
 * shows GAME RESUMED for three seconds, with "Your clock was stopped meanwhile." when the
 * talk held the visitor's clock while the game was away (PlayView.held). If the game comes
 * back while the clock is still held (the presenter gave the CRT back with T on the live
 * input board slide, which still borrows the board), the card waits and shows when the
 * clock runs again. Nothing is shown over the offline notice, and the old loops (no talk)
 * never show the card.
 *
 * Pure C, no raylib: secondary_main.c feeds it once a frame and calls
 * secondary_player_resumed() when it says so; tests/second_resume_test.c walks it through
 * every case (LANES.md, lane second-main).
 */
#ifndef LAB_SECOND_RESUME_H
#define LAB_SECOND_RESUME_H

#include <stdbool.h>

#define SECOND_RESUME_AWAY_SECONDS 0.5   /* a shorter absence is a flicker, not a take-over */

typedef struct {
    double away_since;   /* when the game left the screen; < 0 while it is on screen */
    bool pending;        /* the game is back and the card waits for the clock to run */
    bool held_seen;      /* the talk held the visitor's clock since the game left the screen */
} SecondResume;

typedef struct {
    bool talk;           /* SecondChoice.talk: the Pi 5 names the view */
    bool player;         /* SecondChoice.show == SECOND_SHOW_PLAYER (offline or not) */
    bool offline;        /* SecondChoice.offline: the link is down or stale */
    bool held;           /* the newest STATE: play_mode and play.held != PLAY_HELD_NO */
    double now;          /* this display's clock, seconds */
} SecondResumeInput;

void second_resume_reset(SecondResume *r);
/* Once a frame. True: put GAME RESUMED up now; *clock_was_held tells which words it uses. */
bool second_resume_update(SecondResume *r, const SecondResumeInput *in, bool *clock_was_held);

#endif

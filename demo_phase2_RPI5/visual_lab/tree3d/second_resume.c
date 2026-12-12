/*
 * second_resume.c - the rule for GAME RESUMED on the second display (second_resume.h).
 *
 * Three facts are kept between frames: since when the visitor's game has been off the
 * screen, whether a card is waiting, and whether the talk held the visitor's clock since the
 * game left. The game counts as on screen whenever the player's view is drawn, the offline
 * notice included: a lost link is not a take-over, and the game never left. A card that is
 * waiting survives a lost link and a second short absence; it is dropped only when it is
 * shown or when the talk ends.
 */
#include "second_resume.h"

void second_resume_reset(SecondResume *r)
{
    r->away_since = -1;
    r->pending = false;
    r->held_seen = false;
}

bool second_resume_update(SecondResume *r, const SecondResumeInput *in, bool *clock_was_held)
{
    if (!in->talk) {                         /* the old loops: no card, nothing remembered */
        second_resume_reset(r);
        return false;
    }
    if (!in->player) {                       /* a take-over, the video or a colour test */
        if (r->away_since < 0) {
            r->away_since = in->now;
            if (!r->pending) r->held_seen = false;   /* a waiting card keeps what it saw */
        }
        if (in->held) r->held_seen = true;
        return false;
    }
    if (r->away_since >= 0) {                /* the game is back on screen */
        if (in->now - r->away_since >= SECOND_RESUME_AWAY_SECONDS) r->pending = true;
        r->away_since = -1;
    }
    if (!r->pending || in->offline) return false;    /* never over the offline notice */
    if (in->held) {                          /* the clock still stands: the card waits */
        r->held_seen = true;
        return false;
    }
    *clock_was_held = r->held_seen;
    r->pending = false;
    r->held_seen = false;
    return true;
}

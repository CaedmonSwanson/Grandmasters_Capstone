/*
 * second_view.c - the second display's view selector (second_view.h): the table of
 * second.md 2.3, first match wins.
 *
 * Talk mode is recognised by the snapshot itself: the Pi 5's talk loop always sends a
 * SECOND section, so a view other than AUTO means the presenter's machine decides what
 * this CRT shows and this display's own keyboard and mouse stay out of it. Everything the
 * old loops did is kept row for row: the interlude and the explorer with their keys, the
 * link screen before the first STATE (its pointer as before), the old companions with
 * their LINK LOST banner. The one change to an old mode is --play, whose keys here never
 * acted on the game (their commands only piled up on the Pi 5): it takes no input now.
 */
#include "second_view.h"
#include "presentation.h"

SecondChoice second_view_choose(const SecondInputs *in)
{
    SecondChoice c = { .show = SECOND_SHOW_LINK };
    c.talk = in->have && in->second_view != LAB_SECOND_AUTO;

    /* 1. A colour test owns the picture on both CRTs. Only the old loops let Esc here end it. */
    if (in->test) {
        c.show = SECOND_SHOW_TEST;
        c.local_input = !c.talk;
        return c;
    }

    if (c.talk) {
        /* 2. The link is down: any take-over ends; the last game stays, with the notice. */
        if (in->stale) {
            c.show = SECOND_SHOW_PLAYER;
            c.offline = true;
            return c;
        }
        /* 3. The video, when the Pi 5 sends it here (the video slide's take-over). */
        if (in->interlude) {
            c.show = SECOND_SHOW_INTERLUDE;
            return c;
        }
        /* 4. What the Pi 5 names. PAGE with companion 0: the presenter's override is on over a slide
         *    with no view of its own, so the presentation card. A companion this build does not have,
         *    or a view this build does not know, falls back to the game: never a blank screen. */
        if (in->second_view == LAB_SECOND_TIMELINE) c.show = SECOND_SHOW_TIMELINE;
        else if (in->second_view == LAB_SECOND_PAGE && in->presenting) c.show = SECOND_SHOW_CARD;
        else if (in->second_view == LAB_SECOND_PAGE && in->companion_known) c.show = SECOND_SHOW_PAGE;
        else c.show = SECOND_SHOW_PLAYER;
        return c;
    }

    /* 5 to 9: the old loops, in their old order. */
    if (in->interlude) {
        c.show = SECOND_SHOW_INTERLUDE;
        c.local_input = true;
        return c;
    }
    if (in->explorer) {
        c.show = SECOND_SHOW_EXPLORER;
        c.local_input = true;
        c.offline = in->have && in->stale;   /* the LINK LOST banner is drawn over the explorer too */
        return c;
    }
    if (!in->have) {
        c.local_input = true;                /* as today: no key acts before a STATE, the pointer shows */
        return c;
    }
    c.offline = in->stale;
    if (in->play_mode) {
        c.show = SECOND_SHOW_PLAYER;
        c.scaled_play = !in->player_native;
        return c;
    }
    c.show = SECOND_SHOW_TIMELINE;
    c.local_input = true;
    return c;
}

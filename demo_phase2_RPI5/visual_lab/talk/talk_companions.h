/*
 * talk_companions.h - the numbers and names of the second display's companions.
 *
 * A companion is what the second CRT shows when the presenter takes it over for a
 * slide (the T key, or the 2ND switch in the header). Both programs include this one
 * pure header: the Pi 5 writes the slide's companion number into the snapshot, and
 * the Pi 3B+ finds the companion with that number (companion.h) and draws it.
 *
 * Ids 16 and up are page companions, each drawn by one file in
 * visual_lab/talk/companions. A new one takes the next free number of its group and a
 * name here (CONTRACT.md 5.1; this header is frozen: the coordinator adds the line).
 */
#ifndef TALK_COMPANIONS_H
#define TALK_COMPANIONS_H

#include <stddef.h>

enum {
    TALK_COMPANION_NONE = 0,           /* no companion: the switch's SLIDE side is dark */
    TALK_COMPANION_TIMELINE = 1,       /* the existing second-display view for the published time */
    TALK_COMPANION_VIDEO = 2,          /* the video on both CRTs (the SHOW section) */
    TALK_COMPANION_RFID_MATCH = 16,    /* rf: the matching network as a schematic */
    TALK_COMPANION_RFID_RINGDOWN = 17, /* rf: the damping in time */
    TALK_COMPANION_BOT_SEARCH = 24,    /* bot: the search behind one move */
    TALK_COMPANION_BOT_EVAL = 25,      /* bot: the evaluation of the best line's last position */
    TALK_COMPANION_THANKS = 32,        /* deck_hw: the thank-you card */
    TALK_COMPANION_TESTCARD = 255      /* second: a test card (tests and device checks) */
};

/* "none", "timeline", "video", "rfid_match", "rfid_ringdown", "bot_search", "bot_eval", "thanks",
 * "testcard"; NULL for a number that is not in the list. A Companion's .name is this text. */
static inline const char *talk_companion_name(int id)
{
    switch (id) {
    case TALK_COMPANION_NONE:          return "none";
    case TALK_COMPANION_TIMELINE:      return "timeline";
    case TALK_COMPANION_VIDEO:         return "video";
    case TALK_COMPANION_RFID_MATCH:    return "rfid_match";
    case TALK_COMPANION_RFID_RINGDOWN: return "rfid_ringdown";
    case TALK_COMPANION_BOT_SEARCH:    return "bot_search";
    case TALK_COMPANION_BOT_EVAL:      return "bot_eval";
    case TALK_COMPANION_THANKS:        return "thanks";
    case TALK_COMPANION_TESTCARD:      return "testcard";
    default:                           return NULL;
    }
}

#endif

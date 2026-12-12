/*
 * second_view.h - which picture the second display (the Pi 3B+) draws this frame, and
 * whether its own keyboard and mouse may act.
 *
 * One pure function, no raylib: secondary_main.c fills in what it knows (a colour test,
 * the interlude, its PCB explorer, the link, the newest snapshot) and gets back the view to
 * draw. In talk mode the Pi 5 names the view in the snapshot's SECOND section
 * (LabSnapshot.second.view) and this display's own input is off, so a visitor at the second
 * CRT cannot disturb the talk; when the link goes quiet the visitor's game comes back with
 * the offline notice. The old loops (--show, --play) send no SECOND section (view AUTO) and
 * keep their old order. The table is second.md 2.3, with one view added for the presenter's
 * override (the user's rule of 2026-12-06): PAGE with companion 0 (TALK_COMPANION_NONE) names
 * a slide that has no view of its own, and this display draws the presentation card for it.
 * tests/second_view_test.c checks all 2,048 combinations of the inputs against it.
 */
#ifndef LAB_SECOND_VIEW_H
#define LAB_SECOND_VIEW_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { SECOND_SHOW_LINK,        /* nothing received yet: the link screen */
               SECOND_SHOW_TEST,        /* a colour test from the Pi 5's COLOR window */
               SECOND_SHOW_INTERLUDE,   /* the title card or the video (the SHOW section) */
               SECOND_SHOW_EXPLORER,    /* the local PCB explorer (old loops only) */
               SECOND_SHOW_PLAYER,      /* the player's game: secondary_player.c */
               SECOND_SHOW_TIMELINE,    /* the old companion for the timeline's time */
               SECOND_SHOW_PAGE,        /* a page companion: visual_lab/talk/companion.h */
               SECOND_SHOW_CARD         /* the presentation card: the main screen presents a slide with no view here */
} SecondShow;

typedef struct {
    bool test;              /* lab_output_test() != NULL */
    bool interlude;         /* lab_show_view_update() != LAB_SHOW_NONE */
    bool explorer;          /* the local PCB explorer is open */
    bool have;              /* a STATE of this build's schema has arrived */
    bool stale;             /* LinkFrame.stale: not connected, or the newest STATE is older than 1 s */
    int32_t second_view;    /* LabSnapshot.second.view (LAB_SECOND_*) */
    int32_t play_mode;      /* LabSnapshot.play_mode: a PLAY section is there */
    bool companion_known;   /* companion_find(LabSnapshot.second.companion) != NULL */
    bool presenting;        /* LabSnapshot.second.companion == TALK_COMPANION_NONE (0): a PAGE view is the card */
    bool player_native;     /* the knob secondary.player_native: --play uses the native view too */
} SecondInputs;

typedef struct {
    SecondShow show;
    bool talk;              /* the Pi 5 names the view: this display's keys, mouse and PCB VIEWER zone are off */
    bool local_input;       /* this display's keyboard and mouse act as in the old show */
    bool offline;           /* the picture is the last one received: say so (the player view's notice, or the LINK LOST banner) */
    bool scaled_play;       /* SECOND_SHOW_PLAYER drawn as the old 0.64 scale of play_screen.c (--play with the knob off) */
} SecondChoice;

/* The first row of second.md 2.3's table that matches wins:
 *   1 a colour test                      the test (Esc ends it only in the old loops)
 *   2 talk, link stale                   the player's game, offline (a take-over ends by itself)
 *   3 talk, interlude                    the interlude (the video, when the Pi 5 sends it here)
 *   4 talk                               TIMELINE; PAGE with companion 0: the presentation card; PAGE
 *                                        when this build has the companion; else the game
 *   5 interlude (old loops)              the interlude, local input as today
 *   6 the PCB explorer                   the explorer, as today
 *   7 nothing received                   the link screen, as today
 *   8 play mode (--play)                 the player's game, scaled unless the knob is on; no local input
 *   9 otherwise (--show)                 TIMELINE with local input; offline gives the LINK LOST banner
 * "talk" = a STATE arrived and it names a view (second_view != LAB_SECOND_AUTO). */
SecondChoice second_view_choose(const SecondInputs *in);

#endif

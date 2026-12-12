/*
 * talk_deck.h - the deck of the talk: what each slide is, in which order, and for how
 * long (pure C, no raylib).
 *
 * A slide is a window on an existing scene's clock (the search tree, RFID, the board
 * scan, the system tour), a page drawn by its own file in visual_lab/talk/pages, or the
 * video. Each row also names the second display's companion, the source code it opens
 * and its share of the eight minutes. The rows are in talk_deck.c (CONTRACT.md section
 * 6; DECK.md explains every one); talk_deck_check proves the rules below hold, and the
 * program refuses to start the talk when they do not.
 *
 * Rules of talk_deck_check: ids unique and at most 23 characters; titles at most 24;
 * sections never go down; each section's planned seconds, over the rows without
 * TALK_OFF, add up to its TalkSection.planned (0, 60, 120, 60, 60, 180, 0); two windows
 * share a phase; TALK_FULL only on pages and videos; a TALK_AUTO_TAKE slide has a
 * companion; a page slide has no window; a companion number has a name.
 */
#ifndef TALK_DECK_H
#define TALK_DECK_H

#include <stdbool.h>
#include <stddef.h>
#include "talk_companions.h"

#define TALK_MAX_SLIDES 64
#define TALK_SECTIONS 7            /* 0 opening, 1..5, 6 conclusion */
#define TALK_TO_END 1e9

typedef enum { TALK_WINDOW, TALK_PAGE, TALK_VIDEO } TalkKind;
typedef enum { TALK_NO_SCENE, TALK_TREE_FLIGHT, TALK_TREE_FINAL, TALK_TREE_REPLAY,
               TALK_RFID, TALK_SCAN, TALK_SYSTEM } TalkScene;
/* LOOP plays its last window again and again, PINGPONG sweeps it back and forth, CYCLE plays both windows
 * again and again (window 1, window 2, window 1, ...: rfid_board, the user's round 4); a jump back is a cut. */
typedef enum { TALK_END_HOLD, TALK_END_LOOP, TALK_END_PINGPONG, TALK_END_CYCLE } TalkEnd;
enum { TALK_AUTO_TAKE = 1,    /* takes the second display by itself; gives it back when the slide is left */
       TALK_BORROW_INPUT = 2, /* borrows the input board from the game */
       TALK_CLEAN = 4,        /* the GUI fades away after 3 s without input */
       TALK_FULL = 8,         /* page or video on the whole 1600 x 1200, GUI floating */
       TALK_OFF = 16,         /* the row is built but not in the talk (rfid_reply) */
       TALK_REAL_TIME = 32 }; /* plays at true seconds whatever animation_speed: its motion is a measurement
                                 shown at true speed (engine_speed's race); the video always does */

/* Seconds inside the scene (a tree segment: inside the segment). end < begin plays backwards.
 * end == begin is a still. A negative value of a tree window counts back from the segment's end. */
typedef struct { TalkScene scene; double begin, end; } TalkWindow;

typedef struct {
    const char *id;           /* unique, at most 23 characters; a page slide's page has the same id */
    int section;
    const char *title;        /* header title, at most 24 characters */
    const char *subtitle;     /* "" or one short line: SYSTEM overlays and the tick's hover show it */
    double planned;           /* seconds of the budget */
    TalkKind kind;
    TalkWindow window[2];     /* TALK_WINDOW: one or two windows of one phase; [1].scene TALK_NO_SCENE if unused */
    double second_time[2];    /* per window: > 0: the second display gets this phase-local time, rate 0;
                                 0: the window's own time */
    double rate;              /* scene seconds a second; 0 reads as 1 */
    TalkEnd end;              /* acts on the last window (TALK_END_CYCLE: on both) */
    const char *overlay;      /* TALK_WINDOW: id of the page whose overlay() is drawn over the scene, or NULL */
    int page_arg;             /* TALK_PAGE: ctx->variant */
    int companion;            /* TALK_COMPANION_* */
    unsigned flags;
    const char *source_file;  /* SOURCE CODE opens here: any path form of code.md 2.9, or NULL */
    int source_line;          /* from 1; 0 when source_text is used */
    const char *source_text;  /* or NULL: open at the first line that holds this text */
} TalkSlide;

typedef struct { const char *name, *label; double planned; } TalkSection;   /* label: at most 6 characters */
/* animation_speed: the pace every slide but the video plays at (config/talk.conf; 0 reads as 1). */
typedef struct { const TalkSlide *slide; int count; TalkSection section[TALK_SECTIONS]; double talk_seconds;
                 double animation_speed; } TalkDeck;

const TalkDeck *talk_deck(void);      /* the rows without TALK_OFF; with LAB_TALK_DECK_ALL=1 in the
                                         environment every row (to preview a row that is off) */
const TalkDeck *talk_deck_all(void);  /* every row */
int  talk_deck_find(const TalkDeck *d, const char *id);            /* -1: none */
int  talk_deck_section_first(const TalkDeck *d, int section);      /* -1: empty */
int  talk_deck_slide_at_system(const TalkDeck *d, double system_seconds);  /* the window slide that shows it, or -1 */
bool talk_deck_check(const TalkDeck *d, char *why, size_t size);

#endif

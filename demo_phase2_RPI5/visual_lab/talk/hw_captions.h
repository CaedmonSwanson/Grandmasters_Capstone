/*
 * hw_captions.h - the caption pieces of the hardware window slides, in one style (deck_hw.md 2.4):
 * TITLE (the slide's section, title, subtitle and copper layer on a SYSTEM slide, where the GUI
 * draws no title), STRIP (three facts along the bottom), CALLOUT (a named box with a leader to a
 * part of the 3D scene) and CARD (a box of a few lines with a colour bar).
 *
 * Every overlay page of a hardware slide (TK/pages/page_<slide>.c) calls hw_begin first and
 * hw_end last, and draws its pieces between them. Rectangles and points are canvas pixels
 * (1600 x 1200) as the design gives them, on every slide: on an RFID or SCAN overlay, whose
 * origin is the scene's top under the header, the pieces move themselves up by 96. The TITLE is
 * there from the first frame; every other piece appears at its time: it fades in over 0.35 s while
 * rising 12 px, and a leader grows from its box to its anchor in 0.3 s. With LAB_TALK_CAPTION_CHECK=1 the pieces check themselves as they are
 * drawn (inside x 0 to 1600 and y 104 to 1118, the TITLE apart; no two pieces of one picture
 * overlap; no text under 22 px), and a failure ends the program with status 4.
 */
#ifndef TALK_HW_CAPTIONS_H
#define TALK_HW_CAPTIONS_H
#include "raylib.h"
#include "talk_page.h"
#include <stdbool.h>

#define HW_FADE_IN 0.35f      /* seconds a piece takes to appear */
#define HW_RISE 12.0f         /* pixels it rises while it appears */
#define HW_LEADER_GROW 0.3f   /* seconds a leader takes to reach its anchor */

/* One fact of a STRIP: a head (mono 22, muted), a value (mono 30, the strip's colour), a line
 * under it (body 22, ink). */
typedef struct { const char *head, *value, *sub; } HwCell;

/* A CALLOUT: a box 72 px high with a name (mono 26, its colour) over a job (body 22, ink). It
 * appears at `at` (slide seconds) and, when gone > 0, fades out from `gone` over 0.6 s. */
typedef struct {
    Rectangle box;
    const char *name, *job;
    Color colour;             /* not drawn: every call-out is mint (hw_captions.c, callout_colour) */
    float at, gone;
    bool dashed;              /* a dashed leader: a part that is not in the model (the second display) */
} HwCallout;

/* Opens the captions of one picture: remembers the page's context (its clock, where its origin is)
 * and starts the picture's check. */
void hw_begin(const TalkPageContext *ctx);
/* Closes them: with the check on, a failure prints why and ends the program with status 4. */
void hw_end(void);

/* How far a piece is in (0..1) at slide time `at`, eased: the alpha and the rise of every piece. */
float hw_in(float at);

/* The TITLE of a SYSTEM slide: the section line, the slide's title and subtitle from the deck, and,
 * when layers > 0, the copper row (ALL, L1 ... L<layers>) with `layer` lit (0: ALL). */
void hw_title(int layers, int layer);

/* The STRIP of three facts; cell i appears at at[i]. */
void hw_strip(const HwCell cells[3], const float at[3], Color value_colour);

/* A CALLOUT; its leader runs to `anchor` (canvas pixels) when anchor is not NULL. */
void hw_callout(const HwCallout *c, const Vector2 *anchor);

/* A CARD at `box` that appears at `at`: a head (mono 22 muted; NULL: none), a value (mono 30 in
 * the colour; NULL: none) and up to six lines (body 22, ink). */
void hw_card(Rectangle box, Color colour, float at, const char *head, const char *value,
             const char *const *lines, int line_count);

/* A line of words (mono) that appears at `at`, checked as a piece; px >= 22. */
void hw_line(const char *text, float x, float y, float px, Color colour, float at);

/* A place the pieces keep clear of (canvas pixels): the scene's own live tag, a page's own panel. The
 * check fails when a piece overlaps it; places may overlap each other. */
void hw_keep_clear(Rectangle r, const char *what);

/* Where a part of the 3D scene is on the canvas, for a leader: a part of a tour board on a SYSTEM
 * slide (stage SYS_CHESS, SYS_SENSOR, SYS_POWER or SYS_DAC, its designator, the instance-th of that
 * name), any point of the tour (world millimetres), or a point of the RFID board (board
 * millimetres) on an RFID slide. False when it is not drawn, behind the camera, or off the scene. */
bool hw_system_part(int stage, const char *designator, int instance, Vector2 *canvas);
bool hw_system_point(Vector3 world_mm, Vector2 *canvas);
bool hw_rfid_part(const char *designator, int instance, Vector2 *canvas);
bool hw_rfid_point(Vector3 board_mm, Vector2 *canvas);

/* Upper-case copy of a fact's text into out ("3 to 5 sweeps a second" -> "3 TO 5 SWEEPS A SECOND"). */
const char *hw_upper(const char *text, char *out, int size);

#endif

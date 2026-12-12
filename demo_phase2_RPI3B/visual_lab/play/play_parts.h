/*
 * play_parts.h - what the game's screens are built from: the show's colours, text,
 * buttons, wrapped words, a clock as text and the board diagram.
 *
 * Two screens on the main CRT draw with them: the old play screen (play_screen.c,
 * --play, also scaled on the Pi 3B+) and the talk's GAME window (game_window.c). They
 * were part of play_screen.c and were moved here unchanged, so the old play screen
 * draws the same pixels as before; the sizes a helper had fixed are parameters now.
 * Nothing here knows the game: everything is drawn from a PlayView.
 */
#ifndef PLAY_PARTS_H
#define PLAY_PARTS_H

#include <stdbool.h>
#include <stddef.h>
#include "raylib.h"
#include "../tree3d/presentation.h"

/* The show's palette (the values of tree3d/main.c and the talk's kit), then the board's own
 * colours: its squares and the chessboard's LEDs. */
extern const Color play_bg, play_band, play_line, play_ink, play_muted, play_mint, play_gold, play_alarm;
extern const Color play_light_square, play_dark_square, play_led_red, play_led_green, play_led_both;

/* The new game's options, offered as buttons. */
#define PLAY_CLOCK_CHOICES 6
#define PLAY_THINK_CHOICES 8
extern const int play_clock_choices[PLAY_CLOCK_CHOICES];   /* the player's minutes; 0 = no limit */
extern const int play_think_choices[PLAY_THINK_CHOICES];   /* the bot's seconds a move */

/* The fonts every part draws with (the caller's 48 px atlases). */
void play_parts_init(Font body, Font mono);
Font play_body_font(void);
Font play_mono_font(void);

/* Text at its real size, spacing 0.5. */
void play_text(Font f, const char *s, float x, float y, float size, Color c);
/* A button: filled, framed (2 px mint when chosen), its label centred in mono, muted when
 * disabled, lighter under the mouse. label_size 0: the old play screen's rule, 24 px on a
 * button taller than 50, else 18. */
void play_button(Rectangle r, const char *label, float label_size, bool chosen, bool enabled, Vector2 mouse);
/* Words wrapped to a width; returns the y below the last line. With keep_last only the
 * last lines that fit above y_limit are drawn (the newest moves). */
float play_wrapped(Font f, const char *s, float x, float y, float size, float width, Color c, float y_limit, bool keep_last);
/* "4:55": a clock, rounded up as clocks are. */
void play_clock_text(double seconds, char *out, size_t size);
/* The board with its top-left corner at (x, y), `square` pixels a square, the pieces at
 * `scale` screen pixels a sprite pixel, from Black's side when the player is Black. It
 * mirrors the chessboard: a lit LED tints its square red, green or (both) amber, the last
 * move is framed gold, wrong squares red, squares without a reader are dimmed. Letters
 * and digits of label_size beside it (0: none). play_diagram(v, 70, 150, 105, 6, 22) is
 * the old play screen's board. */
void play_diagram(const PlayView *v, int x, int y, int square, int scale, float label_size);

#endif

/*
 * play_screen.h - the CRT side of the person-vs-bot game (V1).
 *
 * Draws a PlayView (presentation.h) on the primary display: a header with NEW GAME
 * and UNDO, the board diagram (the position, with the square LEDs mirrored on
 * it), and a panel with what to do now, the clocks, the new game options and
 * the moves so far. While the bot thinks, main.c shows the search tree instead
 * and play_screen_draw_bar() puts the bot's countdown over it. play_screen_click()
 * says which button a click hit. The second display draws the same screen from the
 * snapshot (scaled to its 1024 x 768), so nothing here calls the game itself.
 */
#ifndef PLAY_SCREEN_H
#define PLAY_SCREEN_H

#include "raylib.h"
#include "../tree3d/presentation.h"

void play_screen_init(Font body, Font mono);
/* The whole play screen, width x height (made for 1600 x 1200). */
void play_screen_draw(const PlayView *v, int width, int height, Vector2 mouse, double now);
/* The bar over the search tree while the bot thinks (the top `height` pixels). */
void play_screen_draw_bar(const PlayView *v, int width, int height, Vector2 mouse, double now);
/* What a click at mouse on either of them hits. PLAY_CLICK_OPTIONS: *options holds the
 * new choices. The screen only reports; play_loop.inc acts (the second display never does). */
typedef enum { PLAY_CLICK_NONE, PLAY_CLICK_NEW_GAME, PLAY_CLICK_UNDO, PLAY_CLICK_START,
               PLAY_CLICK_READ_TAGS, PLAY_CLICK_OPTIONS } PlayClick;
PlayClick play_screen_click(const PlayView *v, Vector2 mouse, PlayOptions *options);

#endif

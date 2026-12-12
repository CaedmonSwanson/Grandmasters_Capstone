/*
 * game_window.h - the GAME window of the talk: the visitor's game, its options and
 * its controls, over the right half of the main CRT.
 *
 * The presenter opens it with the header's GAME button or the G key, and NEW GAME
 * opens it on a fresh game. It shows the player's board with the LEDs as on the real
 * board, both clocks, the evaluation, the bot's search, and the buttons START, UNDO,
 * NEW GAME and READ TAGS with the game's options (game.md 2.6). It is a tool of the talk
 * (talk_tool.h): one function per TalkTool member, with that member's signature. It
 * reads raylib's mouse, draws opaque colours, and stays inside {800,96,800,1030} (make
 * check_game_window). The include guard is not GAME_WINDOW_H, which is a size.
 */
#ifndef PLAY_GAME_WINDOW_INCLUDED
#define PLAY_GAME_WINDOW_INCLUDED

#include "raylib.h"
#include <stdbool.h>

#define GAME_WINDOW_X 800
#define GAME_WINDOW_Y 96
#define GAME_WINDOW_W 800
#define GAME_WINDOW_H 1030

void game_window_init(Font body, Font mono);
void game_window_set_button(Rectangle where, bool shown);
bool game_window_update(Vector2 mouse, bool blocked);   /* acts on a click; true: it owns the mouse */
bool game_window_escape(void);
bool game_window_wants_keys(void);                      /* always false */
bool game_window_is_open(void);
void game_window_set_open(bool open);
void game_window_draw(Vector2 mouse);

#endif

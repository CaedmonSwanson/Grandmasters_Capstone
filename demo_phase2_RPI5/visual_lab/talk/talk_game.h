/*
 * talk_game.h - the visitor's game inside the talk: the hooks the frame loop calls.
 *
 * While the presenter talks on the main CRT, a visitor plays the bot on the real
 * chessboard and watches the game on the second CRT. The loop calls these once a frame
 * (after the board link is polled), puts the game into every published snapshot, and
 * gives the header's NEW GAME button and the GAME window (a TalkTool) to the game.
 * The game identifies pieces only by the fixed tag table (R17), never calls the live
 * search view or the tree, and never touches the trace (spine.md 3.1, game.md 2.2).
 *
 * input_borrowed is true while a TALK_BORROW_INPUT slide is up and AUTO is off (ruling
 * 53): the visitor's view then says ONE MOMENT. second_taken is true while a companion
 * or a colour test is on the second CRT. With --talk-fresh the loop removes game.state
 * before talk_game_init.
 */
#ifndef TALK_GAME_H
#define TALK_GAME_H

#include "raylib.h"
#include "talk_tool.h"
#include "../tree3d/presentation.h"

typedef struct { double now; bool input_borrowed; bool second_taken; bool second_returned; } TalkGameFrame;
bool talk_game_init(Font body, Font mono);           /* play_init, restore, lab_inspect_engine_init first */
void talk_game_update(const TalkGameFrame *frame);   /* once a frame, after board_link_poll */
void talk_game_publish(LabSnapshot *state);          /* play_mode = 1; play = *play_view() */
void talk_game_new(void);                            /* NEW GAME: new game and open the GAME window */
bool talk_game_in_progress(void);
const TalkTool *talk_game_tool(void);
bool talk_game_script(const char *command);          /* "game ..." lines; false: unknown */
void talk_game_stop(double now);

#endif

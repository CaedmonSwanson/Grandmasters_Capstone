/*
 * talk_game.c - the visitor's game inside the talk: the hooks of talk_game.h.
 *
 * The talk loop calls these at fixed places in its frame (CONTRACT.md 8.2): init once
 * at start, update once a frame after the input board is polled, publish into every
 * snapshot so the second CRT shows the player's view, and stop at the end. The game
 * itself runs in visual_lab/play/play_run.c, which needs no raylib and is tested
 * without a window; this file only passes the loop's frame on to it (game.md 2.2).
 *
 * The input board is borrowed only while a TALK_BORROW_INPUT slide is up and AUTO is
 * off (the loop works that out), the player's clock waits while the second CRT shows a
 * slide, and the dial is the PCB window's while that window is open (the visitor's
 * set-up then leaves it alone). NEW GAME puts the game into set-up and opens the GAME
 * window (game_window.c). The game is kept in the talk's state folder (game.state) and
 * comes back at the next start. Script lines "game ..." play without hands. The speaker
 * (board_io/speaker.h, on the input board) beeps when a game starts and ends, unless talk.conf
 * says speaker = 0; speaker_volume (1-100, 75) sets how loud.
 */
#include "talk_game.h"
#include "talk_text.h"
#include "../play/game_window.h"
#include "../play/play_game.h"
#include "../play/play_run.h"
#include "../board_io/speaker.h"
#include "../tree3d/inspect_position.h"
#include "../tree3d/pcb_view.h"

#include <stdio.h>

static const TalkTool game_tool = {
    "game", game_window_set_button, game_window_update, game_window_escape, game_window_wants_keys,
    game_window_is_open, game_window_set_open, game_window_draw,
};

bool talk_game_init(Font body, Font mono)
{
    char file[1024];
    lab_inspect_engine_init();            /* the engine's Zobrist keys and piece tables, once */
    bool kept = talk_state_path(file, sizeof file, "game.state");
    speaker_set_volume((int)talk_setting("speaker_volume", SPEAKER_VOLUME));
    speaker_init(talk_setting("speaker", 1) != 0);  /* a few beeps on the input board: a game starts, a game ends */
    play_run_init(kept ? file : NULL, GetTime());
    game_window_init(body, mono);
    return true;
}

void talk_game_update(const TalkGameFrame *frame)
{
    play_run_frame(frame->now, (PlayRunHold){ .second_taken = frame->second_taken, .board_borrowed = frame->input_borrowed,
                                              .dial_lent = pcb_view_is_open() });
}

void talk_game_publish(LabSnapshot *state)
{
    state->play_mode = 1;                 /* the PLAY section travels: the second CRT shows the player's view */
    state->play = *play_view();
}

void talk_game_new(void)
{
    play_new_game();
    game_window_set_open(true);
}

bool talk_game_in_progress(void) { return play_in_progress(); }

const TalkTool *talk_game_tool(void) { return &game_tool; }

bool talk_game_script(const char *command) { return play_run_command(command, GetTime()); }

void talk_game_stop(double now)
{
    play_run_close(now);
    speaker_close();
}

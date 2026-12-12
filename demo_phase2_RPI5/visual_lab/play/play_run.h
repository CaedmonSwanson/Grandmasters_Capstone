/*
 * play_run.h - the visitor's game for a frame loop that has other things to draw.
 *
 * The talk (visual_lab/talk) shows slides on the main CRT while a visitor plays the
 * bot on the real chessboard and watches the game on the second CRT. Its loop calls
 * play_run_frame() once a frame and gets everything the old play loop (play_loop.inc)
 * did for the game, without the 3D tree: the game itself (play_game.c) with the
 * visitor's GO, the bot's search in the worker with numbers only (bot_search.c), the
 * player view's numbers, and the two holds of the talk: a take-over of the second CRT
 * stops the player's clock, and the live input board slide borrows the input board.
 * Nothing here draws and nothing needs raylib: play_view() (play_game.h) is the result,
 * and tests/play_run_test.c runs it with the real worker and no window (game.md 2.2).
 */
#ifndef PLAY_RUN_H
#define PLAY_RUN_H

#include <stdbool.h>

typedef struct {
    bool second_taken;      /* the second display shows a slide (or a colour test): the player's clock waits */
    bool board_borrowed;    /* the live input board slide is up: the input board is the slide's */
    bool dial_lent;         /* the PCB window is open: the dial turns its layers, not the game's set-up */
} PlayRunHold;

/* Once, after lab_inspect_engine_init() (the engine's keys), with the program in its
 * project folder: the search's helper thread started, and the game in set-up, or the
 * game kept in `file` taken up again (play_store.h; NULL: nothing is kept). */
void play_run_init(const char *file, double now);
/* Once a frame, after board_link_poll(now). */
void play_run_frame(double now, PlayRunHold hold);
/* At exit: the search stopped, the LEDs, the lamp and the digits off. */
void play_run_close(double now);
/* One line of a test script ("game ..." in the talk's script): new, start, go, undo,
 * read (or teach), back (BACK TO GAME), white, black, clock MINUTES, think SECONDS, bot FUNCTION, left (the
 * left-hand button), turn N (the dial, N detents, - back), log (one line of the game's
 * state on stdout). False: not understood. */
bool play_run_command(const char *text, double now);

#endif

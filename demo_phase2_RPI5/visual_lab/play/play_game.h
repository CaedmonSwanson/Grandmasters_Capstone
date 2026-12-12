/*
 * play_game.h - a person plays the bot on the real chessboard (V1).
 *
 * The game itself, apart from any drawing. It holds the moves so far (chess.c's
 * rules, through bot_fight/rules.c), whose turn it is and the player's clock, and
 * it compares what the chessboard reads with the position. The pieces are named by
 * the fixed piece table (visual_lab/play/piece_tags.tsv; chessboard.c binds every
 * tag by it), so a new game starts only from a board whose every piece is known:
 * the start position as a new game, any other playable position as it stands (its
 * differences from the start are named when they are few). From all that it
 * decides what the hardware shows:
 *   - the square LEDs: green for the player's move and red for the bot's, each
 *     drawn as the path the piece takes (lit in sequence over 0.5 s, then held
 *     0.5 s); red where a piece was lifted; flashing red on the squares of a wrong
 *     move;
 *   - the lamp beside GO (the input board's right button): lit only while a legal
 *     move waits to be confirmed. A move counts only when GO is pressed;
 *   - the four 7-segment digits: the player's clock (minutes.seconds), or the
 *     bot's thinking time counting down (seconds.hundredths).
 *
 * play_screen.c draws a PlayView and turns clicks into the calls below. main.c
 * (play_loop.inc) runs the bot's search when play_search_wanted() asks for one,
 * with the live search worker, so the CRT can show the search tree as it grows.
 * In the talk, play_run.c runs the same game beside the slides with the calls at
 * the end of this file: the visitor's GO and words, the clock's holds, the borrowed
 * input board and the player view's numbers (game.md 2.4-2.8).
 */
#ifndef PLAY_GAME_H
#define PLAY_GAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tree3d/presentation.h"
#include "play_store.h"

/* PlayPhase, PlayOptions and PlayView are in presentation.h: the snapshot carries them to
 * the second display. */

void play_init(void);
/* At the end: the square LEDs, the lamp and the digits off. */
void play_stop(double now);
/* Once a frame, after board_link_poll(). */
void play_update(double now);
const PlayView *play_view(void);

/* The screen's buttons (and the keyboard). */
void play_new_game(void);                     /* NEW GAME: the menu; ends a game in progress */
void play_set_options(PlayOptions options);   /* the menu's choices */
void play_read_tags(void);                    /* READ TAGS: read every piece's tag again (the piece table names them) */
void play_start(double now);                  /* START: the position on the board (the start position: a new game) */
void play_undo(double now);                   /* UNDO: take back the player's last move (and the bot's reply) */
void play_press_go(void);                     /* GO from the keyboard, as the input board's right button */

/* The bot's search: while the bot is to move this returns true with an id, the
 * game so far (UCI moves, at most size bytes; a game from a set-up position as
 * "fen <FEN> moves <UCI moves>") and the thinking time. main.c starts
 * a search for each new id and reports back; when it turns false (UNDO, NEW GAME)
 * the search is abandoned. */
bool play_search_wanted(unsigned *id, char *moves, size_t size, int *think_ms);
void play_search_done(unsigned id, const char *uci);
void play_search_failed(unsigned id, const char *why);

/* ---- the talk (play_run.c): the same game beside a presentation (game.md 2.4-2.8) ---- */

/* The visitor's flow, off unless asked for: GO also starts a game from set-up (the
 * exact start position, or a position far from it; never one a few pieces off it),
 * goes back to set-up after a game or when the pieces stand on their start squares
 * again, and tries a failed search again. The words are a visitor's, and the lamp
 * beside GO is lit exactly when GO does something. */
void play_set_visitor(bool on);
/* Into set-up without the light show (at program start). */
void play_setup_quiet(void);
/* A game is on and has a move. */
bool play_in_progress(void);
/* The talk stops the player's clock while the second CRT shows a slide (a take-over).
 * Only the clock waits: the board, the LEDs, GO and the bot go on. */
void play_pause(double now);
void play_resume(double now);
/* The live input board slide borrows the input board (acts on a change only): GO is
 * ignored and the clock waits; the digits show the dial's number ("V n") and each lamp
 * lights while its button is held ("LAMP m"). Given back, the game's own digits and
 * lamp return at once. The view then says ONE MOMENT. */
void play_borrow_input_board(bool on, double now);
/* The bot to search with: its C function name (play_bots.h), for the worker's --bot. */
const char *play_bot_function(void);
/* Its search depth limit (options.depth, 1 to PLAY_DEPTH_MAX), for the worker's --depth. */
int play_bot_depth(void);
/* What the bot's search has reached, from the worker (bot_search.h), as often as it
 * changes; ignored unless id is the search the game wants. */
typedef struct {
    int32_t depth, working_depth, max_depth;   /* the newest completed depth (0: none yet), the one searched, the cap */
    int32_t score_cp;                          /* at depth: White-relative centipawns; mate is +-(32000 - plies) */
    int32_t pv_length; char pv_san[10][20];    /* at depth: the best line, the bot's move first */
    uint64_t nodes; double seconds;            /* so far: the running count and its search time */
    uint64_t tt_hits;                          /* at depth */
    PlayTree tree;                             /* the top of the search tree as it grows (depth 0: none yet) */
} PlayBotReport;
void play_search_progress(unsigned id, const PlayBotReport *report);
/* What only the main CRT's GAME window shows (not sent to the second display). */
enum { PLAY_GO_NOTHING, PLAY_GO_MOVE, PLAY_GO_START, PLAY_GO_SETUP, PLAY_GO_RETRY };
#define PLAY_RESUMED_SECONDS 3.0
typedef struct {
    int go_does;                     /* what a press of GO would do now (PLAY_GO_*) */
    bool can_resume, restored;       /* BACK TO GAME is possible; a restored game waits for the board */
    double resumed_for;              /* seconds since the clock's last hold ended, under 3; else -1 */
    char last_san[16]; bool last_by_bot;
    double bot_seconds, bot_total;   /* search time behind bot_nodes; the bot's seconds in this game */
} PlayLocal;
const PlayLocal *play_local(void);
/* +1 whenever the game, its phase or its options change (the game on disk follows it). */
unsigned play_changes(void);

/* ---- the game on disk and BACK TO GAME (play_store.h; game.md 2.6, 2.9) ---- */
/* The game as a record (set-up: only the options). */
void play_export(PlayRecord *out);
/* The game of a record, played through again from its start: true when it is back. It
 * waits for the board: the bot's move still to be made shows in red (PLAY_BOT_MOVE),
 * otherwise GAME RESTORED (PLAY_PUT_BACK) until the board, answering, shows the position;
 * then the player's clock runs on or the bot is asked again. A finished game is over. An
 * illegal move or a bad position: false, and only the record's options are taken. */
bool play_import(const PlayRecord *in, double now);
/* BACK TO GAME: the game NEW GAME ended (PlayLocal.can_resume), taken up again. */
void play_back_to_game(double now);

/* ---- the visitor's set-up with the input board alone (lanes game-settings, bots-dial) ---- */
/* In the visitor's set-up the dial turns one setting (PlayView.setup_row: the bot, its search
 * depth limit, the visitor's colour, the clock, the bot's time) through its choices, the dial's
 * push marks the next setting, the left-hand button (SW400) the one before, and GO starts the
 * game as before. The lamps beside the left-hand button and the dial are lit while they work;
 * the digits show the value being turned (the bot's place in the list, its depth, the clock's
 * minutes, the bot's seconds; nothing for the colour). Not while the live input board slide or
 * the PCB window has the board's input: the dial's push is the PCB window's while it is open
 * (talk_loop.inc hands it to play_setup_push only when the window is closed). */
#define PLAY_CLOCK_STEPS 6
#define PLAY_THINK_STEPS 8
extern const int play_clock_steps[PLAY_CLOCK_STEPS];   /* the player's minutes; 0 = no clock, last */
extern const int play_think_steps[PLAY_THINK_STEPS];   /* the bot's seconds a move */
/* The options with one setting (PLAY_ROW_*) turned by `steps` detents: the bot and the colour
 * go round, the clock, the bot's time and the depth stop at their ends (the depth at the deepest
 * the bot may go at its time, play_bots.h). Another bot takes its own default depth (depth 0,
 * resolved by play_set_options); a depth at its deepest follows a change of time. Pure. */
PlayOptions play_turn_setting(PlayOptions options, int row, int steps);
/* The PCB window has the dial (talk_game.c asks every frame): set-up leaves it alone. */
void play_lend_dial(bool lent);
/* As the board's left-hand button, the dial's push and the dial do, for a script ("game left",
 * "game push", "game turn N") and for the talk's frame loop (the push, when the PCB window is closed). */
void play_setup_left(void);
void play_setup_push(void);
void play_setup_turn(int steps);

#endif

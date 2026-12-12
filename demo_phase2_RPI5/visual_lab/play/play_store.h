/*
 * play_store.h - the visitor's game on disk, so that a restart of the talk (a deploy,
 * a crash) takes the game up again where it was (game.md 2.9, DECISIONS 4.6).
 *
 * A PlayRecord is the game as text: the options, the bot by its C function name, the
 * position the game began from ("startpos" or "fen <FEN>"), the moves in UCI, how many
 * of them stand on the real board, the player's clock and the bot's time. play_game.c
 * fills one (play_export) and rebuilds the game from one (play_import); this file only
 * writes and reads it, as "key = value" lines behind a two-line header, through a
 * temporary file and a rename, so a reader never sees half a file. The talk keeps it
 * in $LAB_TALK_STATE_DIR/game.state (talk_game.c); without that variable nothing is
 * kept. Pure C, no raylib: tests/play_test.c writes and reads it back.
 */
#ifndef PLAY_STORE_H
#define PLAY_STORE_H

#include <stdbool.h>
#include "../tree3d/presentation.h"

#define PLAY_STORE_VERSION 1
#define PLAY_STORE_DEPTH_MAX 16   /* written as depth_max: the deepest limit offered (PLAY_DEPTH_MAX) */

typedef struct {
    PlayOptions options;     /* options.bot is not read back: `bot` names the bot */
    char bot[64];            /* the bot's C function (play_bots.c) */
    bool has_game;           /* false: set-up; the fields below are not used */
    char phase[16];          /* "your_turn", "bot_thinking", "bot_move", "put_back", "over" */
    char start[120];         /* "startpos" or "fen <FEN>" */
    char moves[4096];        /* the moves so far, UCI, separated by spaces */
    int on_board;            /* how many of them are made on the real board */
    double clock_left;       /* the player's seconds left */
    double bot_total;        /* the bot's seconds of thinking in this game */
    bool out_of_time;
} PlayRecord;

/* Writes the record (a temporary file beside it, then a rename). False: not written. */
bool play_store_write(const char *path, const PlayRecord *record);
/* Reads a record. False: no file, not version 1, or a value out of its range. */
bool play_store_read(const char *path, PlayRecord *out);

#endif

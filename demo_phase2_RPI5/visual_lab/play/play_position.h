/*
 * play_position.h - a position the game can start from: engine state, FEN text,
 * and whether it can be played.
 *
 * START plays whatever position the chessboard shows (play_game.c), not only the
 * start position. The engine (chess.c) sets up just the standard start, so this
 * module builds its chess_state_t from 64 squares and the side to move. It writes
 * that as FEN for the bot's search worker, which is given "fen <FEN> moves <UCI
 * moves>" (live/worker.c), and reads it back there. Castling is allowed where the
 * king and the rook stand on their own squares; no en passant capture is possible
 * on the first move.
 *
 * play_position_problem() says in a sentence why a board cannot be played from (a
 * king missing, a pawn on the first or last rank, the side not to move in check, no
 * legal move), or returns NULL.
 */
#ifndef PLAY_POSITION_H
#define PLAY_POSITION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../chess.h"

/* The engine state of 64 squares (chess.h's piece codes) with `turn` to move. */
void play_position_state(const uint8_t board[64], int turn, chess_state_t *out);
/* NULL when the board can be played with `turn` to move; else why not. */
const char *play_position_problem(const uint8_t board[64], int turn);
/* A state as FEN, and FEN back to a state (placement, side to move and castling are
 * read; the en passant square and the move counters are ignored). */
void play_position_fen(const chess_state_t *state, char *out, size_t size);
bool play_position_from_fen(const char *fen, chess_state_t *out);

#endif

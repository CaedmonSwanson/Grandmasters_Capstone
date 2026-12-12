/*
 * play_rules.h - how the game reads the chessboard and draws moves on it (V1).
 *
 * Pure functions, no state, no hardware: play_game.c uses them every frame and
 * tests/play_test.c checks them. play_check_board() compares the 64 squares the
 * board reads with a position and the moves that may be made from it, and says
 * what the player has done: nothing, a move, lifted pieces (or a move half made),
 * a wrong move, or a board that needs restoring. play_path() gives the squares a
 * piece passes over, and play_animation_leds() lights them one after another over
 * half a second, then holds them all lit for half a second, so a path is seen as a
 * path.
 */
#ifndef PLAY_RULES_H
#define PLAY_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../../chess.h"

typedef enum {
    CHECK_SAME,         /* the board shows the position */
    CHECK_MOVE,         /* it shows the position after one of the moves */
    CHECK_LIFTED,       /* pieces are lifted, or a move is half made */
    CHECK_WRONG,        /* one or two pieces are in the wrong place (up to 3 squares) */
    CHECK_RESTORE,      /* several pieces are out of place */
} PlayVerdict;
typedef struct {
    PlayVerdict verdict;
    int move;           /* CHECK_MOVE: which of the moves */
    uint64_t lifted;    /* squares that should hold a piece but read empty */
    uint64_t wrong;     /* every square that disagrees with the position */
} PlayCheck;
/* Compare what the board reads (sensed squares only) with a position and the moves
 * that may be made from it. A tag the board cannot name agrees with any piece. */
PlayCheck play_check_board(const uint8_t read[64], uint64_t sensed, const uint8_t position[64],
                           const chess_move_t *moves, int count);
/* A square reads right: the same piece, or a tag the board cannot name (7) where a
 * piece should stand. */
bool play_agrees(uint8_t read, uint8_t expected);
/* Does the board show the position after move m? A pawn still standing on its
 * promotion square counts as a queen. */
bool play_board_shows(const uint8_t read[64], uint64_t sensed, const uint8_t position[64], chess_move_t m);
/* The squares a piece passes over from one square to another, both included, in
 * order (a knight: two along its longer leg, then one to the side). Returns the count. */
int play_path(int from, int to, bool knight, uint8_t out[10]);
/* The LEDs of an animation at t seconds after it began. Each path lights up in
 * sequence over 0.5 s (the first square at once, the last at 0.5 s, the others
 * evenly between), then stays fully lit for 0.5 s; the next path begins from a dark
 * board, and after the last the cycle starts again: 1 s a path, 2 s for castling. */
typedef struct {
    int count;                                                      /* paths, one after another */
    struct { uint8_t square[10]; int length; bool red; } path[4];
} PlayAnimation;
void play_animation_leds(const PlayAnimation *a, double t, uint64_t *red, uint64_t *green);
/* The NEW GAME light show, t seconds in (it lasts PLAY_INTRO_SECONDS): diagonal waves
 * of green, red and amber, then "matrix" rain falling down the files, then a wave the
 * other way and two green flashes. */
#define PLAY_INTRO_SECONDS 5.0
void play_intro_leds(double t, uint64_t *red, uint64_t *green);

/* The newest end of a game's move list ("1. e4 e5 2. Nf3 ...") that fits in size bytes,
 * cut at a move number so it reads "41. Kf2 Rb1 42. ..." (all of it when it fits). */
void play_moves_tail(const char *all, char *out, size_t size);
/* Adds a move's paths (castling: the king's, then the rook's), red or green. Backwards:
 * the move taken back, the rook's path first. At most 4 paths fit. */
void play_add_move(PlayAnimation *a, const uint8_t before[64], chess_move_t m, bool red, bool backwards);

#endif

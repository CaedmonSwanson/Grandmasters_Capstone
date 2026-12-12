/*
 * engine_trace.h - which squares each of the engine's two legality tests reads, in order.
 *
 * The engine cannot count its own reads, so this is a line-for-line mirror of the scans in the
 * handwritten chess.c that also lists the squares it looks at: under_attack's full scan
 * (chess.c:478-563: the two pawn squares, the eight rays, the eight knight squares, stopping at
 * the first attacker), the first draft's filter (that full scan for every candidate move, the
 * first branch of under_check_vectors applied to all of them) and under_check_vectors itself
 * (chess.c:747-832: a full scan for a king move, in check or en passant; else one ray from the
 * king when the mover was aligned with it; else nothing). The engine slide draws these squares;
 * the test checks every verdict against under_attack on every candidate of every sample position.
 *
 * "Squares read" counts board squares examined for an attacker. It leaves out the bytes written
 * to try the move and the one read of the mover's own byte. Pure C, no raylib (chess.h's WHITE
 * and BLACK clash with raylib's colours).
 */
#ifndef ENGINE_TRACE_H
#define ENGINE_TRACE_H

#include <stdbool.h>

enum { ENGINE_FULL_SCAN, ENGINE_ONE_RAY, ENGINE_NOT_ALIGNED };   /* how under_check_vectors treats a move */
#define ENGINE_TRACE_MAX 40                                       /* 2 + 28 + 8 squares at most, rounded up */

/* The full scan of square for an attacker of colour enemy. read gets the squares in order (at most
 * ENGINE_TRACE_MAX); returns how many. *attacked: an attacker was found (the scan stops there). */
int engine_trace_scan(const unsigned char board[64], int enemy, int square, unsigned char *read, bool *attacked);

/* The first draft's test of one candidate: try the move on a copy, scan the king's square (the
 * move's target when the king moves). *illegal: the king would be attacked. */
int engine_trace_naive(const unsigned char board[64], int turn, int king, int en_passant_sq,
                       int from, int to, int type, unsigned char *read, bool *illegal);

/* under_check_vectors' test of one candidate; *klass is ENGINE_FULL_SCAN, ENGINE_ONE_RAY or
 * ENGINE_NOT_ALIGNED. in_check: the side to move is in check before the move (chess.c:741). */
int engine_trace_vector(const unsigned char board[64], int turn, int king, int en_passant_sq, bool in_check,
                        int from, int to, int type, unsigned char *read, bool *illegal, int *klass);

#endif

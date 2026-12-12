/*
 * engine_trace.c - the mirror of the engine's two legality tests, listing every square each one
 * reads (engine_trace.h). Each function follows the lines of chess.c it names, in the same order,
 * so the squares come out in the order the engine reads them.
 *
 * Nothing here is used by the engine itself: chess.c stays as it was written. The test
 * (tests/engine_test.c) holds the mirror to the engine: for every candidate move of every sample
 * position its verdict must equal under_attack's, and its filter must keep exactly the moves
 * generate_legal_moves keeps.
 */
#include "engine_trace.h"
#include "../../chess.h"

#include <string.h>

static void add(unsigned char *read, int *n, int square)
{
    if (*n < ENGINE_TRACE_MAX) read[*n] = (unsigned char)square;
    (*n)++;
}

/* chess.c:478-563, under_attack after the move is applied: pawns, rays, knights. */
int engine_trace_scan(const unsigned char board[64], int enemy, int square, unsigned char *read, bool *attacked)
{
    int n = 0, row0 = square >> 3, col0 = square & 7;
    *attacked = false;

    /* the two squares an enemy pawn would attack from (chess.c:479-486) */
    int pawn_row = row0 + (enemy == WHITE ? -1 : 1);
    if (pawn_row >= 0 && pawn_row < 8)
        for (int dc = -1; dc <= 1; dc += 2) {
            int col = col0 + dc;
            if (col < 0 || col >= 8) continue;
            int sq = pawn_row * 8 + col;
            add(read, &n, sq);
            if ((board[sq] & 7) == PAWN && (board[sq] >> 3) == enemy) { *attacked = true; return n; }
        }

    /* the eight rays, in the engine's order; each stops at the first piece (chess.c:489-539) */
    static const signed char dir[8][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { -1, 1 }, { -1, -1 }, { 1, -1 }, { 1, 1 } };
    for (int d = 0; d < 8; d++)
        for (int i = 1; i < 8; i++) {
            int row = row0 + i * dir[d][1], col = col0 + i * dir[d][0];
            if (row < 0 || row > 7 || col < 0 || col > 7) break;
            int sq = row * 8 + col;
            add(read, &n, sq);
            if (board[sq] == EMPTY) continue;
            if ((board[sq] >> 3) == enemy) {
                int type = board[sq] & 7;
                if ((type == ROOK && d <= 3) || (type == BISHOP && d >= 4) || type == QUEEN || (type == KING && i == 1)) {
                    *attacked = true;
                    return n;
                }
            }
            break;
        }

    /* the eight knight squares (chess.c:541-563) */
    static const signed char knight[8][2] = { { -1, 2 }, { -1, -2 }, { 1, 2 }, { 1, -2 }, { -2, -1 }, { -2, 1 }, { 2, -1 }, { 2, 1 } };
    for (int d = 0; d < 8; d++) {
        int row = row0 + knight[d][1], col = col0 + knight[d][0];
        if (row < 0 || row > 7 || col < 0 || col > 7) continue;
        int sq = row * 8 + col;
        add(read, &n, sq);
        if ((board[sq] & 7) == KNIGHT && (board[sq] >> 3) == enemy) { *attacked = true; return n; }
    }
    return n;
}

/* under_attack(state, king, move, true) (chess.c:456): the move is tried on a copy of the board. */
int engine_trace_naive(const unsigned char board[64], int turn, int king, int en_passant_sq,
                       int from, int to, int type, unsigned char *read, bool *illegal)
{
    unsigned char b[64];
    memcpy(b, board, 64);
    int target = (b[from] & 7) == KING ? to : king;
    b[to] = b[from];
    b[from] = EMPTY;
    if (type == 32) b[en_passant_sq] = EMPTY;                 /* en passant takes the pawn beside */
    return engine_trace_scan(b, !turn, target, read, illegal);
}

/* under_check_vectors (chess.c:747-832) for one candidate. */
int engine_trace_vector(const unsigned char board[64], int turn, int king, int en_passant_sq, bool in_check,
                        int from, int to, int type, unsigned char *read, bool *illegal, int *klass)
{
    /* chess.c:747: a king move, a side already in check, or en passant: the full scan */
    if ((board[from] & 7) == KING || in_check || type == 32) {
        *klass = ENGINE_FULL_SCAN;
        return engine_trace_naive(board, turn, king, en_passant_sq, from, to, type, read, illegal);
    }
    /* chess.c:759-762: is the piece that moves on a line with the king? */
    int dr = (from >> 3) - (king >> 3), dc = (from & 7) - (king & 7);
    bool aligned = dr == 0 || dc == 0 || (dr < 0 ? -dr : dr) == (dc < 0 ? -dc : dc);
    *illegal = false;
    if (!aligned) { *klass = ENGINE_NOT_ALIGNED; return 0; }

    /* chess.c:766-829: walk the one line from the king, with the move made */
    *klass = ENGINE_ONE_RAY;
    unsigned char b[64];
    memcpy(b, board, 64);
    b[to] = b[from];
    b[from] = EMPTY;
    dr = (dr > 0) - (dr < 0);
    dc = (dc > 0) - (dc < 0);
    int n = 0;
    for (int step = 1; step <= 8; step++) {
        int row = (king >> 3) + dr * step, col = (king & 7) + dc * step;
        if (row < 0 || row >= 8 || col < 0 || col >= 8) break;
        int sq = row * 8 + col, piece = b[sq];
        add(read, &n, sq);
        if ((piece & 7) == EMPTY) continue;
        if ((piece >> 3) == turn) break;                      /* our own piece blocks the line */
        int t = piece & 7;
        if ((t == ROOK && dc != 0 && dr != 0) || (t == BISHOP && (dc == 0 || dr == 0)) || t == PAWN || t == KNIGHT || t == KING)
            break;                                            /* an enemy that cannot attack along it */
        *illegal = true;                                      /* a rook, bishop or queen: the move opens a check */
        break;
    }
    return n;
}

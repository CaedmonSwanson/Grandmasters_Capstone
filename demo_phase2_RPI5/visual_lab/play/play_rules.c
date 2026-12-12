/*
 * play_rules.c - how the game reads the chessboard and draws moves on it. See play_rules.h.
 */
#include "play_rules.h"
#include "chessboard.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GROW_SECONDS 0.5    /* a path lights up square by square over half a second... */
#define HOLD_SECONDS 0.5    /* ...then stays fully lit for half a second: a second a path */

/* ---- the board check --------------------------------------------------------- */

/* A square reads right: the same piece, or a tag the board cannot name on a square
 * that should hold a piece. */
bool play_agrees(uint8_t read, uint8_t expected)
{
    return read == expected || (read == CHESSBOARD_UNKNOWN && expected != EMPTY);
}

/* The 64 squares after move m (chess.h's move types). */
static void board_after(const uint8_t before[64], chess_move_t m, uint8_t after[64])
{
    memcpy(after, before, 64);
    uint8_t piece = after[m.from];
    after[m.from] = EMPTY;
    if (m.type >= 1 && m.type <= 4) piece = (uint8_t)((piece & 8) | (m.type + 1));   /* N B R Q */
    after[m.to] = piece;
    if (m.type == 32) after[(m.from & 56) | (m.to & 7)] = EMPTY;                       /* en passant */
    if (m.type == 16 || m.type == 17) {                                                /* castling */
        int rank = m.from & 56;
        int rook_from = rank + (m.type == 16 ? 7 : 0), rook_to = rank + (m.type == 16 ? 5 : 3);
        after[rook_to] = after[rook_from];
        after[rook_from] = EMPTY;
    }
}

bool play_board_shows(const uint8_t read[64], uint64_t sensed, const uint8_t position[64], chess_move_t m)
{
    uint8_t after[64];
    board_after(position, m, after);
    for (int s = 0; s < 64; s++) {
        if (!(sensed >> s & 1) || play_agrees(read[s], after[s])) continue;
        bool pawn_as_queen = m.type == 4 && s == m.to && read[s] == ((after[s] & 8) | PAWN);
        if (!pawn_as_queen) return false;
    }
    return true;
}

/* Is the board a move half made: every wrong square empty, or as it will be after m? */
static bool half_made(const uint8_t read[64], uint64_t wrong, const uint8_t position[64], chess_move_t m)
{
    uint8_t after[64];
    board_after(position, m, after);
    for (int s = 0; s < 64; s++)
        if ((wrong >> s & 1) && read[s] != EMPTY && !play_agrees(read[s], after[s])) return false;
    return true;
}

PlayCheck play_check_board(const uint8_t read[64], uint64_t sensed, const uint8_t position[64],
                           const chess_move_t *moves, int count)
{
    PlayCheck c = { CHECK_SAME, -1, 0, 0 };
    for (int s = 0; s < 64; s++) {
        if (!(sensed >> s & 1) || play_agrees(read[s], position[s])) continue;
        c.wrong |= 1ull << s;
        if (read[s] == EMPTY) c.lifted |= 1ull << s;
    }
    if (!c.wrong) return c;
    for (int i = 0; i < count; i++)
        if (play_board_shows(read, sensed, position, moves[i])) { c.verdict = CHECK_MOVE; c.move = i; return c; }
    c.verdict = CHECK_LIFTED;
    if (c.wrong == c.lifted) return c;                      /* only pieces in the air */
    for (int i = 0; i < count; i++)
        if (half_made(read, c.wrong, position, moves[i])) return c;
    c.verdict = __builtin_popcountll(c.wrong) <= 3 ? CHECK_WRONG : CHECK_RESTORE;
    return c;
}

/* ---- paths and animations ------------------------------------------------------ */

static int sign(int v) { return (v > 0) - (v < 0); }

int play_path(int from, int to, bool knight, uint8_t out[10])
{
    int file = from & 7, rank = from >> 3, n = 0;
    int df = (to & 7) - file, dr = (to >> 3) - rank;
    out[n++] = (uint8_t)from;
    if (knight) {
        /* two squares along the longer leg, then the one to the side lands on `to` */
        for (int i = 0; i < 2; i++) {
            if (abs(dr) == 2) rank += sign(dr); else file += sign(df);
            out[n++] = (uint8_t)(rank * 8 + file);
        }
        out[n++] = (uint8_t)to;
        return n;
    }
    while (file != (to & 7) || rank != (to >> 3)) {
        file += sign(df);
        rank += sign(dr);
        out[n++] = (uint8_t)(rank * 8 + file);
        if (n == 10) break;                         /* never longer for a legal move */
    }
    return n;
}

static void add_path(PlayAnimation *a, int from, int to, bool knight, bool red, bool backwards)
{
    if (a->count == 4) return;
    uint8_t squares[10];
    int n = play_path(from, to, knight, squares);
    a->path[a->count].length = n;
    a->path[a->count].red = red;
    for (int i = 0; i < n; i++) a->path[a->count].square[i] = squares[backwards ? n - 1 - i : i];
    a->count++;
}

/* A move as paths: castling is the king's path, then the rook's. Backwards: the
 * move taken back, the last path first. */
void play_add_move(PlayAnimation *a, const uint8_t before[64], chess_move_t m, bool red, bool backwards)
{
    bool knight = (before[m.from] & 7) == KNIGHT;
    if (m.type != 16 && m.type != 17) { add_path(a, m.from, m.to, knight, red, backwards); return; }
    int rank = m.from & 56;
    int rook_from = rank + (m.type == 16 ? 7 : 0), rook_to = rank + (m.type == 16 ? 5 : 3);
    if (!backwards) add_path(a, m.from, m.to, false, red, false);
    add_path(a, rook_from, rook_to, false, red, backwards);
    if (backwards) add_path(a, m.from, m.to, false, red, true);
}

/* Each path lights up in sequence over GROW_SECONDS: the first square at once, the
 * last exactly at GROW_SECONDS, the others evenly between. Then the whole path stays
 * lit for HOLD_SECONDS, and the next begins from a dark board. After the last path
 * the whole cycle starts again: one second a path, two for castling. */
void play_animation_leds(const PlayAnimation *a, double t, uint64_t *red, uint64_t *green)
{
    *red = *green = 0;
    if (a->count <= 0 || t < 0) return;
    double path_seconds = GROW_SECONDS + HOLD_SECONDS;
    double u = fmod(t, a->count * path_seconds);
    int i = (int)(u / path_seconds);
    if (i >= a->count) i = a->count - 1;                   /* rounding at the very end of a cycle */
    u -= i * path_seconds;
    int length = a->path[i].length;
    int lit = length > 1 ? (int)(u / GROW_SECONDS * (length - 1)) + 1 : length;
    if (lit > length) lit = length;
    uint64_t mask = 0;
    for (int k = 0; k < lit; k++) mask |= 1ull << a->path[i].square[k];
    if (a->path[i].red) *red = mask; else *green = mask;
}


/* ---- the NEW GAME light show --------------------------------------------------- */

static void light(int square, int colour, uint64_t *red, uint64_t *green)   /* 1 green, 2 red, 3 amber */
{
    if (colour & 1) *green |= 1ull << square;
    if (colour & 2) *red |= 1ull << square;
}

/* A fixed pseudo-random number for (a, b): the rain looks random but is the same every time. */
static unsigned scramble(unsigned a, unsigned b)
{
    unsigned x = a * 73856093u ^ b * 19349663u;
    x ^= x >> 13;
    x *= 0x5bd1e995u;
    return x ^ (x >> 15);
}

void play_intro_leds(double t, uint64_t *red, uint64_t *green)
{
    *red = *green = 0;
    if (t < 0 || t >= PLAY_INTRO_SECONDS) return;
    if (t < 1.8) {
        /* diagonal waves from a1 to h8: three bands, green, amber, red, chasing each other */
        double front = t * 14.0;                               /* diagonals per second */
        for (int s = 0; s < 64; s++) {
            double d = front - ((s & 7) + (s >> 3));
            if (d < 0) continue;
            int band = (int)d % 9;
            if (band < 2) light(s, 1, red, green);
            else if (band < 4) light(s, 3, red, green);
            else if (band < 6) light(s, 2, red, green);
        }
    } else if (t < 3.6) {
        /* matrix rain: on each file drops fall from rank 8, each with a bright (amber)
         * head and a green tail, at their own speed and start */
        double u = t - 1.8;
        for (int file = 0; file < 8; file++) {
            for (int drop = 0; drop < 3; drop++) {
                unsigned r = scramble((unsigned)file, (unsigned)drop);
                double speed = 14.0 + (r % 9);                     /* ranks per second */
                double start = (r >> 8) % 100 / 100.0 * 1.4;
                double head = 7.0 - (u - start) * speed;           /* the rank the head is on */
                for (int k = 0; k < 4; k++) {
                    int rank = (int)floor(head) + k;
                    if (rank < 0 || rank > 7 || u < start) continue;
                    light(rank * 8 + file, k == 0 ? 3 : 1, red, green);
                }
            }
        }
    } else if (t < 4.6) {
        /* a red-amber wave back the other way, from h1 to a8 */
        double front = (t - 3.6) * 18.0;
        for (int s = 0; s < 64; s++) {
            double d = front - ((7 - (s & 7)) + (s >> 3));
            if (d >= 0 && d < 3) light(s, d < 1.5 ? 2 : 3, red, green);
        }
    } else {
        /* the whole board flashes green twice (one colour: half the LED current), then dark */
        double u = t - 4.6;
        if (u < 0.12 || (u > 0.22 && u < 0.34)) *green = ~0ull;
    }
}

/* ---- the move list ---------------------------------------------------------------- */

void play_moves_tail(const char *all, char *out, size_t size)
{
    if (!size) return;
    size_t n = strlen(all);
    if (n < size) { memcpy(out, all, n + 1); return; }
    /* the longest end that fits, from the first move number in it (a digit that begins a
     * word: a move in SAN never does) */
    const char *p = all + (n - (size - 1));
    while (*p && !(isdigit((unsigned char)*p) && p[-1] == ' ')) p++;
    snprintf(out, size, "%s", p);
}

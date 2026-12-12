#ifndef LAB_EVAL_VIEW_H
#define LAB_EVAL_VIEW_H
/* The handwritten engine's static evaluation, broken into its terms for one position, and
 * its animated presentation (the end of the search tree's flight; the second display's
 * inspector for a final position).
 *
 * The evaluation is piece_tables.c's piece_table_eval (PeSTO tapered piece-square tables):
 * every piece adds a middlegame and an endgame value (its base value plus its table entry
 * for that square, the table mirrored for White) and a game-phase increment; the scores are
 * White minus Black, the phase is capped at 24, and the result is
 *     (mg_score * phase + eg_score * (24 - phase)) / 24      (integer division, as the engine)
 * in White-relative centipawns. lab_eval_compute uses the engine's own tables
 * (init_piece_tables, mg_table, eg_table, gamephaseInc): read only, never edited.
 *
 * Boards are the snapshot's ASCII boards (presentation.h): a1 = 0 .. h8 = 63; P N B R Q K
 * White, p n b r q k Black, ' ' empty. */
#include "raylib.h"
#include <stdbool.h>

#define LAB_EVAL_SECONDS 10.0f

typedef struct {
    bool valid;               /* false: the board holds something that is not a piece letter */
    int mg[64], eg[64];       /* each occupied square: the piece's middlegame / endgame value (base + table); 0 empty */
    int phase_inc[64];        /* each occupied square's game-phase increment (minor 1, rook 2, queen 4) */
    int mg_side[2], eg_side[2]; /* sums per side: [0] White, [1] Black */
    int phase_raw;            /* the increments' sum */
    int phase;                /* capped at 24 (24 = full middlegame, 0 = bare endgame) */
    int mg_score, eg_score;   /* White minus Black */
    int score;                /* piece_table_eval's result: White-relative centipawns */
} LabEvalBreakdown;

/* The terms of piece_table_eval for `board` (any side to move: the evaluation does not use it). */
void lab_eval_compute(const char board[64], LabEvalBreakdown *out);

/* Draws the animated breakdown of `b` (computed from `board`) into `area` of the current
 * target, t seconds into the animation (0 .. LAB_EVAL_SECONDS; past the end it holds the
 * finished picture). Any area from about 640 x 480 up; 4:3 or wider. `title` names the
 * position (e.g. "Final position of the best line, depth 10"); NULL for none. */
void lab_eval_draw(const char board[64], const LabEvalBreakdown *b, float t, Rectangle area,
                   Font body, Font code, const char *title);
/* The same animation in the big layout (eval_view.c): every text 24 px and up at a 1024 x 680 area, the
 * numbers on the squares left out and the column showing two pages in turn; for the second CRT's talk
 * companion bot_eval (the user's round 4: its text was too small to read on the 14 inch CRT). */
void lab_eval_draw_large(const char board[64], const LabEvalBreakdown *b, float t, Rectangle area,
                         Font body, Font code, const char *title);
/* Frees what the view keeps on the GPU (its piece sprites and the score's large digits, both
 * made on the first draw); call before CloseWindow. A later draw makes them again. */
void lab_eval_release(void);
#endif

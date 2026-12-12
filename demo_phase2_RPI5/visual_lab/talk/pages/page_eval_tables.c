/*
 * page_eval_tables.c - the page of the slide eval_tables, "Piece-square tables" (bot.md 2.13): one
 * piece at a time, its middlegame table beside its endgame table, the bare squares with the raw
 * numbers of piece_tables.c in them, the base values, the game-phase meter and the blend line.
 *
 * The numbers are the engine's own arrays, linked from piece_tables.c (never edited), drawn as they
 * are typed in the file: index 0 at the top left (a8, as White sees the board). The pawn tables type
 * in, then every 2.6 s the next piece flips in column by column (knight, bishop, rook, queen, king);
 * the meter fills to 24 and the blend line lights. Held on the king, whose two tables disagree most:
 * the meter runs 24 to 0 and back (16 s) and the two boards' frames follow it. The user's round 4
 * (2026-12-09: "double the time that it runs for (half the speed)"): every motion plays at half the
 * pace it was made at (SLOW), so the page runs 18 s before its hold, not 9; the times below are the
 * design's, on the page's own clock (anim_t). A click on a piece chip shows
 * that piece and stops the stepping until the slide restarts. As shipped the squares are plain
 * (ruling 55, the user's "just show the squares and put the raw numbers on them"); with
 * eval_tables.tint = 1 in config/talk.conf each square is tinted by its value and the two extremes ringed.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "bot_draw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* piece_tables.c (linked, read only); its header includes chess.h, which clashes with raylib. */
extern int mg_value[6], eg_value[6];
extern int *mg_pesto_table[6], *eg_pesto_table[6];
extern int gamephaseInc[12];

#define SLOW 2.0                        /* the user's round 4: half the speed, twice as long */
#define LENGTH (9.0 * SLOW)             /* slide seconds before the hold */
#define SQ 78                           /* a square of either table */
#define LEFT_X 48                       /* the middlegame table */
#define RIGHT_X 736                     /* the endgame table */
#define BOARD_Y 148
#define FLIP_SECONDS 0.3
#define HOLD_PERIOD 8.0

static const char *const piece_word[6] = { "pawn", "knight", "bishop", "rook", "queen", "king" };
static const char piece_letter[6] = { 'P', 'N', 'B', 'R', 'Q', 'K' };
static const double step_at[6] = { 0, 1.9, 3.2, 4.5, 5.8, 7.1 };  /* each piece's turn */

static struct {
    int picked;                 /* a chip clicked since entry, else -1 */
    int picked_from;            /* the piece shown when it was clicked */
    double picked_at;           /* on the clock below */
    double held_since;          /* idle time the hold began; -1 before */
    bool logged;                /* the king's numbers printed for this entry (captures) */
} S = { -1, 0, 0, -1, false };

/* The page's own clock, on which every time below is given: the slide clock at half its pace. */
static double anim_t(const TalkPageContext *ctx) { return ctx->t / SLOW; }

/* The clock for clicks and the hold: the idle clock, or the slide clock when drawn for a capture; at the
 * page's pace too. */
static double motion_clock(const TalkPageContext *ctx) { return (ctx->preview ? ctx->t : ctx->idle) / SLOW; }

static Rectangle chip_rect(int i) { return (Rectangle){ 48 + 84 * i, 60, 76, 44 }; }

/* The piece on show and the flip into it: from, to and how far each column has turned. */
typedef struct { int from, to; double start, now; } Flip;

static Flip flip_now(const TalkPageContext *ctx)
{
    if (S.picked >= 0) return (Flip){ S.picked_from, S.picked, S.picked_at, motion_clock(ctx) };
    int shown = 0;
    double t = anim_t(ctx);
    for (int i = 1; i < 6; i++)
        if (t >= step_at[i]) shown = i;
    return (Flip){ shown > 0 ? shown - 1 : 0, shown, step_at[shown], t };
}

static float column_turn(const Flip *f, int col)   /* 0: the old number, 1: the new */
{
    if (f->from == f->to) return 1;
    return kit_seg(f->now, f->start + 0.025 * col, FLIP_SECONDS - 0.175);
}

static int entry(int table_side, int piece, int index)
{
    return table_side == 0 ? mg_pesto_table[piece][index] : eg_pesto_table[piece][index];
}

/* ---- the two tables ---- */

static void draw_table(const TalkPageContext *ctx, const Flip *f, int side, float x, bool tint)
{
    const TalkKit *k = kit();
    Rectangle board = { x, BOARD_Y, 8 * SQ, 8 * SQ };
    bot_board(board, NULL, 1);
    bool typing = f->to == 0 && S.picked < 0;           /* the pawn tables type in rank by rank */
    for (int row = 0; row < 8; row++) {                 /* row 0 is the file's first line: rank 8 */
        float shown = typing ? kit_ease(kit_seg(anim_t(ctx), 0.07 * row, 0.14)) : 1;
        if (!(shown > 0)) continue;
        for (int col = 0; col < 8; col++) {
            int index = row * 8 + col;
            Rectangle sq = { x + col * SQ, BOARD_Y + row * SQ, SQ, SQ };
            float turn = column_turn(f, col);
            int now = entry(side, f->to, index), before = entry(side, f->from, index);
            if (tint) {
                int v = turn < 0.5f ? before : now;
                float a = 0.42f * fminf(abs(v) / 120.0f, 1) * shown;
                if (v) DrawRectangleRec(sq, kit_alpha(v > 0 ? BOT_GOOD : BOT_BAD, a));
            }
            char text[8];
            float cy = sq.y + (SQ - 30) / 2.0f;
            if (turn < 1) {                             /* the old number rolls up and out */
                snprintf(text, sizeof text, "%d", before);
                kit_text_centered(k->mono, text, sq.x + SQ / 2.0f, cy - 12 * turn, 30, kit_alpha(k->ink, (1 - turn) * shown));
            }
            if (turn > 0) {                             /* the new one rolls in from below */
                snprintf(text, sizeof text, "%d", now);
                kit_text_centered(k->mono, text, sq.x + SQ / 2.0f, cy + 12 * (1 - turn) + (typing ? -6 * (1 - shown) : 0), 30,
                                  kit_alpha(k->ink, turn * shown));
            }
        }
    }
    if (!tint) return;
    /* the extremes: the lowest and the highest entry, the first in file order on a tie */
    float ring = kit_ease(kit_seg(f->now, f->start + 0.4, 0.3));
    int low = 0, high = 0;
    for (int i = 1; i < 64; i++) {
        if (entry(side, f->to, i) < entry(side, f->to, low)) low = i;
        if (entry(side, f->to, i) > entry(side, f->to, high)) high = i;
    }
    if (typing) ring = kit_ease(kit_seg(anim_t(ctx), 0.8, 0.3));
    int marks[2] = { low, high };
    for (int m = 0; m < 2; m++) {
        Rectangle sq = { x + (marks[m] % 8) * SQ, BOARD_Y + (marks[m] / 8) * SQ, SQ, SQ };
        DrawRectangleLinesEx((Rectangle){ sq.x + 2, sq.y + 2, SQ - 4, SQ - 4 }, 3, kit_alpha(m ? BOT_GOOD : BOT_BAD, ring));
    }
}

static void draw_coordinates(float x)
{
    const TalkKit *k = kit();
    for (int i = 0; i < 8; i++) {
        char rank[2] = { (char)('8' - i), 0 }, file[2] = { (char)('a' + i), 0 };
        kit_text_centered(k->mono, rank, x - 18, BOARD_Y + i * SQ + (SQ - KIT_NOTE) / 2.0f, KIT_NOTE, k->muted);
        kit_text_centered(k->mono, file, x + i * SQ + SQ / 2.0f, BOARD_Y + 8 * SQ + 6, KIT_NOTE, k->muted);
    }
}

/* "mg_king_table  MIDDLEGAME", crossfading to the next piece's name with the flip. */
static void draw_titles(const Flip *f)
{
    const TalkKit *k = kit();
    float turn = kit_ease(kit_seg(f->now, f->start, FLIP_SECONDS));
    for (int side = 0; side < 2; side++) {
        float x = side ? RIGHT_X : LEFT_X;
        Color c = side ? k->cyan : k->gold;
        const char *phase = side ? "ENDGAME" : "MIDDLEGAME";
        char text[64];
        for (int which = 0; which < 2; which++) {
            int piece = which ? f->to : f->from;
            float a = which ? turn : 1 - turn;
            if (f->from == f->to) a = which ? 1 : 0;
            if (!(a > 0)) continue;
            snprintf(text, sizeof text, "%s_%s_table", side ? "eg" : "mg", piece_word[piece]);
            kit_text(k->mono, text, x, 112 + (which ? 8 * (1 - a) : -8 * (1 - a)), 26, kit_alpha(c, a));
            kit_text(k->mono, phase, x + kit_measure(k->mono, text, 26).x + 24, 112 + (which ? 8 * (1 - a) : -8 * (1 - a)), 26,
                     kit_alpha(k->muted, a));
        }
    }
}

/* ---- the chips, the base values, the phase ---- */

static void draw_chips(int shown)
{
    const TalkKit *k = kit();
    for (int i = 0; i < 6; i++) {
        Rectangle r = chip_rect(i);
        bool on = i == shown;
        DrawRectangleRec(r, on ? kit_mix(k->panel, k->gold, 0.16f) : k->panel);
        DrawRectangleLinesEx(r, on ? 2 : 1, on ? k->gold : k->rule);
        char letter[2] = { piece_letter[i], 0 };
        kit_text_centered(k->mono, letter, r.x + r.width / 2, r.y + (r.height - 26) / 2, 26, on ? k->gold : k->ink);
    }
    kit_text(k->mono, "THE RAW NUMBERS, AS TYPED IN THE FILE", 580, 70, KIT_NOTE, k->muted);
}

static void draw_base_values(const Flip *f)
{
    const TalkKit *k = kit();
    kit_text(k->mono, "BASE VALUE", 1392, 112, KIT_NOTE, k->muted);
    for (int i = 0; i < 6; i++) {
        float y = BOARD_Y + 104 * i;
        char cell = piece_letter[i], text[16];
        bot_piece((Rectangle){ 1396, y + 20, 64, 64 }, cell, 1);
        snprintf(text, sizeof text, "%d", mg_value[i]);
        kit_text_right(k->mono, text, 1552, y + 18, 28, k->gold);
        snprintf(text, sizeof text, "%d", eg_value[i]);
        kit_text_right(k->mono, text, 1552, y + 56, 28, k->cyan);
    }
    /* the frame moves down to the piece on show */
    float turn = kit_ease(kit_seg(f->now, f->start, FLIP_SECONDS));
    float y = BOARD_Y + 104 * (f->from + (f->to - f->from) * turn);
    DrawRectangleLinesEx((Rectangle){ 1388, y + 4, 172, 96 }, 2, k->gold);
}

/* The phase meter and the blend line; phase is 0..24 (24: the start position, all middlegame). */
static void draw_phase(double t, float phase, bool held)
{
    const TalkKit *k = kit();
    int knight = gamephaseInc[2], bishop = gamephaseInc[4], rook = gamephaseInc[6], queen = gamephaseInc[8];
    int start = 4 * knight + 4 * bishop + 4 * rook + 2 * queen;          /* the start position's pieces */
    char text[128];
    if (knight == bishop)
        snprintf(text, sizeof text, "GAME PHASE: KNIGHT, BISHOP %d / ROOK %d / QUEEN %d / START %d", knight, rook, queen, start);
    else
        snprintf(text, sizeof text, "GAME PHASE: KNIGHT %d / BISHOP %d / ROOK %d / QUEEN %d / START %d", knight, bishop, rook, queen, start);
    kit_text(k->mono, text, 48, 812, KIT_NOTE, k->muted);
    snprintf(text, sizeof text, "%d", (int)lroundf(phase));         /* the meter's value, after its last cell */
    kit_text(k->mono, text, 680, 844, 26, held ? k->ink : k->muted);
    for (int i = 0; i < 24; i++) {
        Rectangle c = { 48 + 26 * i, 842, 22, 30 };
        float lit = fminf(1, fmaxf(0, phase - i));
        DrawRectangleRec(c, kit_alpha(k->cyan, 0.16f));
        DrawRectangleLinesEx(c, 1, kit_alpha(k->cyan, 0.38f));
        if (lit > 0) DrawRectangleRec(c, kit_alpha(k->gold, 0.9f * lit));
    }

    float on = 0.4f + 0.6f * kit_ease(kit_seg(t, 8.0, 1.0));
    kit_text(k->mono, "piece_tables.c:228", RIGHT_X, 812, KIT_NOTE, k->muted);
    kit_text(k->mono, "mgPhase = GAME PHASE, egPhase = 24 - mgPhase", RIGHT_X + 236, 812, KIT_NOTE, kit_alpha(k->muted, on));
    kit_text(k->mono, "(mgScore * mgPhase + egScore * egPhase) / 24", RIGHT_X, 842, 28, kit_alpha(k->ink, on));
}

/* ---- the page ---- */

static void tables_enter(const TalkPageContext *ctx)
{
    (void)ctx;
    S.picked = -1;
    S.held_since = -1;
    S.logged = false;
}

static void log_king(void)
{
    printf("eval_tables: the king's 128 numbers as shown (mg_king_table, then eg_king_table, file order):\n");
    for (int side = 0; side < 2; side++)
        for (int row = 0; row < 8; row++) {
            printf("  %s row %d:", side ? "eg" : "mg", row + 1);
            for (int col = 0; col < 8; col++) printf(" %4d", entry(side, 5, row * 8 + col));
            printf("\n");
        }
    fflush(stdout);
}

static void tables_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    bool tint = talk_setting("eval_tables.tint", 0) >= 0.5;

    /* a click on a chip picks that piece; the stepping stops until the slide restarts */
    if (ctx->pressed)
        for (int i = 0; i < 6; i++)
            if (CheckCollisionPointRec(ctx->mouse, chip_rect(i))) {
                Flip f = flip_now(ctx);
                S.picked_from = f.to;
                S.picked = i;
                S.picked_at = motion_clock(ctx);
            }
    Flip f = flip_now(ctx);

    /* the phase: empty, filling at 8 s (the page's clock), then held running 24 to 0 and back */
    float phase = 24 * kit_ease(kit_seg(anim_t(ctx), 8.0, 1.0));
    bool held = ctx->held || ctx->t >= LENGTH;
    if (held && S.held_since < 0) S.held_since = ctx->idle;
    if (!held) S.held_since = -1;
    if (held && !ctx->preview && S.held_since >= 0) {
        double u = fmod((ctx->idle - S.held_since) / SLOW, HOLD_PERIOD) / HOLD_PERIOD;
        phase = (float)(24 * (u < 0.5 ? 1 - kit_ease((float)(u * 2)) : kit_ease((float)(u * 2 - 1))));
    }

    bot_frame(ctx, "EVALUATION / PIECE-SQUARE TABLES", "piece_tables.c:19", "eval_tables.line",
              "Every piece has a value for every square: one table for the middlegame, one for the endgame.",
              "piece_tables.c: \"the weights were shared online. PeSTO's Evaluation Function based on Pawel Koziol's implementation\"");
    draw_chips(f.to);
    draw_titles(&f);
    draw_table(ctx, &f, 0, LEFT_X, tint);
    draw_table(ctx, &f, 1, RIGHT_X, tint);
    draw_coordinates(LEFT_X);
    draw_coordinates(RIGHT_X);
    draw_base_values(&f);
    draw_phase(anim_t(ctx), phase, held);

    /* held: each board's frame shows its share of the blend */
    if (held) {
        float mg = phase / 24;
        DrawRectangleLinesEx((Rectangle){ LEFT_X - 5, BOARD_Y - 5, 8 * SQ + 10, 8 * SQ + 10 }, 2, kit_alpha(k->gold, mg));
        DrawRectangleLinesEx((Rectangle){ RIGHT_X - 5, BOARD_Y - 5, 8 * SQ + 10, 8 * SQ + 10 }, 2, kit_alpha(k->cyan, 1 - mg));
    }
    if (ctx->preview && f.to == 5 && f.from == 4 && column_turn(&f, 7) >= 1 && !S.logged) {
        log_king();
        S.logged = true;
    }
}

const TalkPage page_eval_tables = { .id = "eval_tables", .length = LENGTH, .load = bot_draw_load, .enter = tables_enter,
                                    .draw = tables_draw, .publish = bot_page_publish, .unload = bot_draw_unload,
                                    .needs = "piece_tables.c, linked into the program" };

/*
 * rf_draw.h - what the Smith and Bode pages share: their fonts with the engineering signs, the
 * words "ohm", "uH", "x", "+-" turned into those signs, curves with a soft glow, the moving head,
 * dashed lines, cards, and the claim strip that says on every picture where the numbers come from.
 *
 * The show's own fonts hold ASCII only, so rf_draw_load() loads the body face and JetBrains Mono
 * again with the signs the charts need (rf.md 2.8), and the mono face at 96 px for the big numbers.
 * Without the font files it falls back to the kit's fonts and plain words ("ohm", "uH"). Every
 * function draws through raylib inside the page's kit_begin block, so the page's origin and the
 * kit's blend apply; none of them holds a raylib TextFormat buffer.
 */
#ifndef LAB_RF_DRAW_H
#define LAB_RF_DRAW_H

#include "raylib.h"
#include "rf_data.h"

#include <stdbool.h>

/* The colour of everything measured (the team's network-analyser sweep at the U.FL) on both pages
 * and their companions: a lilac no other curve uses (ours cyan, the team's simulation ink, the
 * path gold, the target mint, the undamped ghost rose). */
#define RF_MEASURED ((Color){ 200, 160, 255, 255 })

typedef struct {
    Font body, mono, big;   /* big: the mono face at 96 px, for the numbers on the cards */
    bool signs;             /* the faces hold Ω µ × − ± → ° */
} RfFonts;

/* The pages' fonts, loaded once (both pages call it from load(); the second call keeps them). */
void rf_draw_load(void);
void rf_draw_unload(void);
const RfFonts *rf_fonts(void);

/* s with "ohm" -> Ω, "uH" / "us" -> µH / µs, " x " -> " × ", "+-" -> ±, "->" -> →, a minus before
 * a number -> −, "deg" -> °, when the fonts hold the signs; else s itself. Eight rotating buffers. */
const char *rf_units(const char *s);

/* "31.1 −j8.9" (with " Ω" when unit is true), decimals after the point. Eight rotating buffers. */
const char *rf_impedance(double r_ohm, double x_ohm, int decimals, bool unit);

/* A polyline with mitred joints (no overlap, so a translucent pass stays even); glow adds one
 * pass 7 px wider at 14 % under the core (rf.md 2.8). */
void rf_curve(const Vector2 *p, int n, float thick, Color c, bool glow);

/* The moving head of a curve that is drawing: a white dot of radius 6 with a 13 px halo at 25 %. */
void rf_head(Vector2 p, Color halo);

void rf_dashed(Vector2 a, Vector2 b, float thick, float on, float off, Color c);

/* A card: the kit's panel with a 4 px accent bar on its left. */
void rf_card(Rectangle r, Color accent);

/* The ring with a number, as the Smith page's list and chart mark the seven nodes. */
void rf_ring_number(Vector2 centre, int number, Color c, Color fill);

/* The claim strip at the bottom of a 1600 x 1030 page: a rule at y 974, a gold bar, the data
 * file's claim in capitals (mono 24, gold), visible from t = 0. */
void rf_claim(const RfData *d);

#endif

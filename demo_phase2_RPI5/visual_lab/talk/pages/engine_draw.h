/*
 * engine_draw.h - the drawing pieces the two engine pages share (engine_vectors, engine_speed),
 * and any other page that shows a measured engine number.
 *
 * Large digits in the show's code face (JetBrains Mono rasterised at 176 px for just "0-9 , . x"
 * and a few signs, as eval_view.c does for its score at 112 px, so a 168 px number is sharp); a
 * tile with a label and a value; a code strip that quotes the handwritten engine line by line,
 * with its line numbers, comments in muted ink and the lines being explained lit in gold; and the
 * origin line that says where a number was measured, with the gold NOT THIS COMPUTER tag when
 * the results file is another machine's. Everything draws through the kit (talk_kit.h), inside the
 * page's kit_begin block, in the page's local coordinates.
 */
#ifndef ENGINE_DRAW_H
#define ENGINE_DRAW_H

#include "raylib.h"
#include <stdbool.h>
#include "../engine_results.h"
#include "../engine_story.h"

bool  engine_draw_load(void);                 /* the 176 px digit face; safe to call twice */
void  engine_draw_unload(void);
void  engine_draw_digits(const char *s, float x, float y, float px, Color c);
float engine_draw_digits_width(const char *s, float px);
/* A tile: the label (mono 22, muted) over the value (mono 44, accent); k (0..1) fades it in. */
void  engine_draw_tile(Rectangle r, const char *label, const char *value, Color accent, float k);
/* A strip of quoted code: the file's name, then one 28 px row a line, its number right-aligned in
 * muted ink, its text in ink, a // comment in muted ink. lit is a bit mask over the rows (bit i:
 * row i): a lit row has a gold bar and gold text. k (0..1) fades the rows in. */
void  engine_draw_code(Rectangle strip, const char *file, const EngineCodeLine *line, int lines, int lit, float k);
/* The origin line (mono 22, muted), right-aligned at right; 26 px under it NOT THIS COMPUTER in
 * gold when the file is another machine's. Draws nothing without a file. */
void  engine_draw_origin(const EngineResults *r, float right, float y);

#endif

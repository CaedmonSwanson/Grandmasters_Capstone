/*
 * talk_kit.h - the drawing kit every page, overlay and companion draws with.
 *
 * One palette, three faces and a small set of pieces (text that fits, panels, chips,
 * call-outs, the "not available" frame, a chessboard with raw numbers, arrows, number
 * formats, easing), so that every new slide looks like it belongs to the same show.
 * Both programs link it: on the Pi 5 the calls are plain raylib 2D and the matrix of
 * kit_begin moves them; on the Pi 3B+ (OpenGL 2.1) the knob secondary.fast_lines sends
 * them through fast_lines.h, which ignores matrix transforms, so a companion calls
 * kit_begin(0, 0) and draws only through the kit inside the block.
 *
 * kit_begin sets a blend that leaves the canvas alpha alone (translucent drawing would
 * otherwise lower it, and the last pass multiplies colour by alpha). The kit's returned
 * strings (kit_count, kit_si, kit_clock) rotate through eight static buffers.
 * CONTRACT.md 5.7 is binding for lane kit, which makes every piece real.
 */
#ifndef TALK_KIT_H
#define TALK_KIT_H

#include "raylib.h"
#include <stdbool.h>

typedef struct { Font body, mono, head; Color bg, band, rule, ink, muted, mint, gold, cyan, alarm, panel; } TalkKit;
/* bg {4,13,11} band {5,18,13} rule {36,73,53} ink {203,235,219} muted {104,148,127} mint {108,247,172}
 * gold {255,209,115} cyan {104,220,238} alarm {255,92,76} panel {4,15,10} (main.c:61-62, :358, play_screen.c:22).
 * body, mono: the caller's 48 px fonts. head: the body face loaded at 96 px by talk_kit_init (LAB_FONT_BODY
 * first, then main.c:219's order); kit_text uses it by itself for body text above 56 px. */
void talk_kit_init(Font body, Font mono);   const TalkKit *kit(void);
enum { KIT_NOTE = 22, KIT_BODY = 30, KIT_HEAD = 44, KIT_TITLE = 64 };          /* px */
void kit_begin(float x, float y);   /* local origin; a blend that leaves the canvas alpha alone */
void kit_end(void);
void kit_flatten(Rectangle r);      /* makes r opaque with the colour it shows */
Vector2 kit_measure(Font f, const char *s, float px);
void  kit_text(Font f, const char *s, float x, float y, float px, Color c);     /* px is the real size; spacing 0.5 */
void  kit_text_centered(Font f, const char *s, float cx, float y, float px, Color c);
void  kit_text_right(Font f, const char *s, float right, float y, float px, Color c);
float kit_text_fit(Font f, const char *s, float x, float y, float px, float min_px, float max_w, Color c); /* returns px used */
float kit_paragraph(Font f, const char *s, Rectangle box, float px, Color c);   /* word wrap; returns the y below */
void  kit_typed(Font f, const char *s, float x, float y, float px, Color c, float k);  /* first k (0..1) of the text */
void  kit_label(const char *s, float x, float y, Color c);                      /* mono 22 px caption */
void  kit_source(const char *s, float x, float y);                              /* mono 22 px, muted: where a number is from */
void kit_panel(Rectangle r);                         /* kit_flatten, fill panel, 1 px rule */
void kit_panel_titled(Rectangle r, const char *label);
void kit_rule(float x1, float x2, float y, Color c);
void kit_chip(Rectangle r, const char *label, Color accent, bool on);
void kit_callout(Vector2 anchor, Rectangle box, const char *text, Color accent);  /* leader line, dot, panel, text */
void kit_missing(Rectangle r, const char *what, const char *needs);               /* gold frame: "NOT AVAILABLE: ..." */
void kit_warming(Rectangle r, const char *what, double idle);
void kit_keycap(float x, float y, const char *key);
typedef struct { Rectangle rect; bool black_at_bottom; const char *cells; bool numbers_only; } KitBoard;
void kit_board(const KitBoard *b);                   /* cells: presentation.h's ASCII, a1 first, ' ' empty */
Rectangle kit_board_square(const KitBoard *b, int square);
void kit_board_tint(const KitBoard *b, unsigned long long squares, Color c, float alpha);
void kit_board_ring(const KitBoard *b, int square, Color c, float thick);
void kit_board_number(const KitBoard *b, int square, int value, Color c);
void kit_arrow(Vector2 a, Vector2 b, float thick, Color c, float k);              /* k: share drawn, 0..1 */
void kit_polyline(const Vector2 *p, int n, float thick, Color c, float k);
void kit_pulse(const Vector2 *p, int n, float u, float radius, Color c);          /* a dot at share u of the path */
const char *kit_count(double v);                 /* 1,234,567 */
const char *kit_si(double v, const char *unit);  /* 34.2 ns, 1.21 M/s */
const char *kit_clock(double seconds);           /* 3:42 */
float kit_seg(double t, double start, double length);   /* 0..1: how far t is through a step */
float kit_ease(float k);  float kit_ease_out(float k);  /* smootherstep; 1-(1-k)^3 */
Color kit_alpha(Color c, float a);  Color kit_mix(Color a, Color b, float k);

#endif

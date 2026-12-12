/*
 * play_parts.c - what the game's screens are built from. See play_parts.h.
 *
 * Moved here from play_screen.c with the same code, so the old play screen draws the
 * same pixels as before (checked picture against picture, 0 of 1,920,000 pixels apart).
 * Where a helper had a size written into it (the button's label, the diagram's square,
 * piece scale, frame widths and letters), it takes the size as a parameter; the old
 * screen passes its old values.
 */
#include "play_parts.h"
#include "../../pieces.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static Font body, mono;

const Color play_bg = { 4, 13, 11, 255 }, play_band = { 5, 18, 13, 255 }, play_line = { 36, 73, 53, 255 };
const Color play_ink = { 203, 235, 219, 255 }, play_muted = { 104, 148, 127, 255 }, play_mint = { 108, 247, 172, 255 };
const Color play_gold = { 255, 209, 115, 255 }, play_alarm = { 255, 92, 76, 255 };
const Color play_light_square = { 52, 78, 64, 255 }, play_dark_square = { 25, 42, 34, 255 };
const Color play_led_red = { 235, 60, 45, 255 }, play_led_green = { 60, 225, 110, 255 }, play_led_both = { 245, 180, 40, 255 };

const int play_clock_choices[PLAY_CLOCK_CHOICES] = { 5, 10, 15, 30, 60, 0 };
const int play_think_choices[PLAY_THINK_CHOICES] = { 1, 3, 5, 10, 20, 30, 60, 99 };

void play_parts_init(Font body_font, Font mono_font)
{
    body = body_font;
    mono = mono_font;
}

Font play_body_font(void) { return body; }
Font play_mono_font(void) { return mono; }

void play_text(Font f, const char *s, float x, float y, float size, Color c)
{
    DrawTextEx(f, s, (Vector2){ x, y }, size, 0.5f, c);
}

void play_button(Rectangle r, const char *label, float label_size, bool chosen, bool enabled, Vector2 mouse)
{
    bool over = enabled && CheckCollisionPointRec(mouse, r);
    Color fill = chosen ? (Color){ 24, 65, 45, 255 } : over ? (Color){ 19, 42, 32, 255 } : (Color){ 9, 25, 19, 255 };
    DrawRectangleRec(r, fill);
    DrawRectangleLinesEx(r, chosen ? 2 : 1, chosen ? play_mint : enabled ? (Color){ 33, 66, 49, 255 } : (Color){ 20, 36, 28, 255 });
    float size = label_size > 0 ? label_size : r.height > 50 ? 24 : 18;
    Vector2 m = MeasureTextEx(mono, label, size, 0.5f);
    play_text(mono, label, r.x + (r.width - m.x) / 2, r.y + (r.height - m.y) / 2, size,
              chosen ? play_mint : enabled ? play_ink : play_muted);
}

float play_wrapped(Font f, const char *s, float x, float y, float size, float width, Color c, float y_limit, bool keep_last)
{
    char lines[40][160];
    int count = 0;
    char current[160] = "";
    char word[64];
    const char *p = s;
    while (*p && count < 40) {
        int n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && n < 63) word[n++] = *p++;
        word[n] = 0;
        if (!n) break;
        char trial[160];
        snprintf(trial, sizeof trial, "%s%s%s", current, current[0] ? " " : "", word);
        if (current[0] && MeasureTextEx(f, trial, size, 0.5f).x > width) {
            snprintf(lines[count++], sizeof lines[0], "%s", current);
            snprintf(current, sizeof current, "%s", word);
        } else snprintf(current, sizeof current, "%s", trial);
    }
    if (current[0] && count < 40) snprintf(lines[count++], sizeof lines[0], "%s", current);
    float step = size * 1.3f;
    int fit = (int)((y_limit - y) / step), first = keep_last && count > fit ? count - fit : 0;
    for (int i = first; i < count && i - first < fit; i++) play_text(f, lines[i], x, y + (i - first) * step, size, c);
    return y + (count - first < fit ? count - first : fit) * step;
}

void play_clock_text(double seconds, char *out, size_t size)
{
    int s = (int)ceil(seconds - 1e-6);
    snprintf(out, size, "%d:%02d", s / 60, s % 60);
}

void play_diagram(const PlayView *v, int x0, int y0, int square, int scale, float label_size)
{
    bool black = v->options.color == PLAY_BLACK;
    int last = square >= 90 ? 3 : 2, wrong = square >= 90 ? 5 : 3;      /* frame widths: the last move, a wrong square */
    for (int rank = 0; rank < 8; rank++) {
        for (int file = 0; file < 8; file++) {
            int sq = rank * 8 + file;
            int col = black ? 7 - file : file, row = black ? rank : 7 - rank;
            int x = x0 + col * square, y = y0 + row * square;
            DrawRectangle(x, y, square, square, (rank + file) % 2 ? play_light_square : play_dark_square);
            bool red = v->red >> sq & 1, green = v->green >> sq & 1;
            if (red || green) DrawRectangle(x, y, square, square, Fade(red && green ? play_led_both : red ? play_led_red : play_led_green, 0.55f));
            if (sq == v->last_from || sq == v->last_to)
                DrawRectangleLinesEx((Rectangle){ x + last, y + last, square - 2 * last, square - 2 * last }, last, Fade(play_gold, 0.7f));
            if (v->wrong >> sq & 1) DrawRectangleLinesEx((Rectangle){ x, y, square, square }, wrong, play_alarm);
            draw_piece_scaled(v->board[sq], x, y, square, scale);
            if (!(v->sensed >> sq & 1)) DrawRectangle(x, y, square, square, Fade(BLACK, 0.35f));
        }
    }
    DrawRectangleLines(x0 - 1, y0 - 1, square * 8 + 2, square * 8 + 2, play_line);
    if (label_size <= 0) return;
    int half = (int)(label_size * 0.27f + 0.5f);                         /* about half a letter's width */
    for (int i = 0; i < 8; i++) {
        char label[2] = { (char)('a' + (black ? 7 - i : i)), 0 };
        play_text(mono, label, x0 + i * square + square / 2 - half, y0 + 8 * square + 10, label_size, play_muted);
        label[0] = (char)('1' + (black ? i : 7 - i));
        play_text(mono, label, x0 - (12 + label_size), y0 + i * square + square / 2 - (label_size / 2 + 1), label_size, play_muted);
    }
}

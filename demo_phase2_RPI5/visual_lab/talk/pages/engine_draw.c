/*
 * engine_draw.c - what the two engine pages share (engine_draw.h): the large digits, the tiles,
 * the code strip and the origin line with its gold tag.
 *
 * The digit face is the show's code face (visual_lab/assets/fonts/JetBrainsMono-Regular.ttf, with
 * main.c's fall-backs) rasterised once at 176 px for only the characters a number needs, so the
 * big numbers on engine_speed stay sharp on the CRT instead of being enlarged from the 48 px atlas.
 * A string with any other character, or a program without the file, uses the kit's mono face. The
 * code strip quotes lines read from the engine's own files (engine_excerpt), so what the audience
 * reads is what the engine runs. No file access and no allocation happen while drawing.
 */
#include "engine_draw.h"
#include "../talk_kit.h"

#include <stdio.h>
#include <string.h>

#define DIGIT_PX 176
static const char digit_chars[] = "0123456789,.x -%";

static Font digits;
static bool digits_ready;

bool engine_draw_load(void)
{
    if (digits_ready) return true;
    if (!IsWindowReady()) return false;
    int glyphs[sizeof digit_chars - 1];
    for (size_t i = 0; i + 1 < sizeof digit_chars; i++) glyphs[i] = digit_chars[i];
    const char *paths[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", "/System/Library/Fonts/Monaco.ttf",
                            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf" };
    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
        if (!FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], DIGIT_PX, glyphs, (int)(sizeof glyphs / sizeof *glyphs));
        if (f.glyphCount > 0 && f.texture.id && f.texture.id != GetFontDefault().texture.id) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            digits = f;
            digits_ready = true;
            return true;
        }
        UnloadFont(f);
    }
    return false;                                       /* the kit's mono face draws the digits */
}

void engine_draw_unload(void)
{
    if (digits_ready) UnloadFont(digits);
    digits_ready = false;
}

/* The digit face when every character of s is in it, else the kit's mono face. */
static Font digit_face(const char *s)
{
    if (!digits_ready) return kit()->mono;
    for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
        bool in = false;
        for (const unsigned char *d = (const unsigned char *)digit_chars; *d && !in; d++) in = *d == *c;
        if (!in) return kit()->mono;
    }
    return digits;
}

void engine_draw_digits(const char *s, float x, float y, float px, Color c)
{
    if (!s || !*s) return;
    kit_text(digit_face(s), s, x, y, px, c);
}

float engine_draw_digits_width(const char *s, float px)
{
    if (!s || !*s) return 0;
    return kit_measure(digit_face(s), s, px).x;
}

void engine_draw_tile(Rectangle r, const char *label, const char *value, Color accent, float k)
{
    if (!(k > 0)) return;
    const TalkKit *K = kit();
    float a = k > 1 ? 1 : k;
    r.y += (1 - kit_ease(a)) * 10;                      /* a short rise as it appears */
    kit_flatten(r);
    DrawRectangleRec(r, kit_alpha(K->panel, a));
    DrawRectangleLinesEx(r, 1, kit_alpha(K->rule, a));
    DrawRectangleRec((Rectangle){ r.x, r.y, 4, r.height }, kit_alpha(accent, a * accent.a / 255.0f));
    if (label && *label) kit_text_fit(K->mono, label, r.x + 18, r.y + 9, KIT_NOTE, KIT_NOTE, r.width - 30, kit_alpha(K->muted, a));
    if (value && *value) kit_text_fit(K->mono, value, r.x + 18, r.y + r.height - 50, 44, 30, r.width - 30, kit_alpha(accent, a * accent.a / 255.0f));
}

/* One row of code: the text in ink, from "//" on in muted ink (in gold when the row is lit). */
static void code_text(const char *text, float x, float y, Color ink, Color comment)
{
    const TalkKit *K = kit();
    const char *slash = strstr(text, "//");
    if (!slash) { kit_text(K->mono, text, x, y, KIT_NOTE, ink); return; }
    char head[160];
    size_t n = (size_t)(slash - text) < sizeof head - 1 ? (size_t)(slash - text) : sizeof head - 1;
    memcpy(head, text, n);
    head[n] = 0;
    kit_text(K->mono, head, x, y, KIT_NOTE, ink);
    kit_text(K->mono, slash, x + kit_measure(K->mono, head, KIT_NOTE).x + (n ? 0.5f : 0), y, KIT_NOTE, comment);
}

void engine_draw_code(Rectangle strip, const char *file, const EngineCodeLine *line, int lines, int lit, float k)
{
    const TalkKit *K = kit();
    kit_panel(strip);
    if (file && *file) kit_text(K->mono, file, strip.x + 20, strip.y + 6, KIT_NOTE, K->muted);
    float a = k < 0 ? 0 : k > 1 ? 1 : k;
    if (!(a > 0) || !line) return;
    char number[12];
    for (int i = 0; i < lines; i++) {
        float y = strip.y + 34 + 28 * (float)i;
        if (y + 28 > strip.y + strip.height) break;
        bool on = lit >> i & 1;
        if (on) {
            DrawRectangleRec((Rectangle){ strip.x + 1, y - 3, strip.width - 2, 28 }, kit_alpha(K->gold, 0.07f * a));
            DrawRectangleRec((Rectangle){ strip.x + 8, y - 3, 4, 28 }, kit_alpha(K->gold, a));
        }
        snprintf(number, sizeof number, "%d", line[i].number);
        kit_text_right(K->mono, number, strip.x + 60, y, KIT_NOTE, kit_alpha(on ? K->gold : K->muted, a));
        code_text(line[i].text, strip.x + 80, y, kit_alpha(on ? K->gold : K->ink, a), kit_alpha(on ? K->gold : K->muted, on ? 0.75f * a : a));
    }
}

void engine_draw_origin(const EngineResults *r, float right, float y)
{
    if (!r) return;
    const TalkKit *K = kit();
    char origin[300];
    engine_results_origin(r, origin, sizeof origin);
    kit_text_right(K->mono, origin, right, y, KIT_NOTE, K->muted);
    if (engine_results_this_machine(r)) return;
    const char *tag = "NOT THIS COMPUTER";
    float w = kit_measure(K->mono, tag, KIT_NOTE).x + 28;
    kit_chip((Rectangle){ right - w, y + 28, w, 34 }, tag, K->gold, true);
}

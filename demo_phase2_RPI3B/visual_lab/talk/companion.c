/*
 * companion.c - the second display's companions (companion.h): finding one by its number,
 * loading, warming and closing them all, and the house header every companion starts with.
 *
 * The list of companions is written by the build (build/gen/talk_companion_list.c, from the
 * files in visual_lab/talk/companions), so this file never names one. companions_init loads
 * the talk's words and the drawing kit before any companion's own init, so every companion
 * has the user's texts and the kit's fonts and colours. companions_warm draws each one twice
 * off screen at start-up, at t = 0 and at its held frame, so that the first take-over on the
 * second CRT never waits for a shader or a texture upload; it prints one line with each
 * companion's time.
 *
 * companion_header is the second display's house header (secondary_system.c): the title in
 * mono 25 mint at (20,15), the subtitle in body 21 ink at (20,51), a 3 px rule at y 85, all
 * through the kit in a block of its own (it nests inside the companion's kit_begin(0, 0)).
 * While the talk holds a visitor's game clock (the snapshot's PLAY section: play_mode and
 * play.held), it also says so on the right of the subtitle's line, in gold, so a visitor who
 * finds the second CRT taken over knows the game is waiting (CONTRACT.md 5.12). The subtitle
 * is fitted into the room that line leaves, never under it.
 */
#include "companion.h"
#include "talk_kit.h"
#include "talk_text.h"
#include "../display.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAUSED_LINE "YOUR GAME IS PAUSED. IT WILL COME BACK."   /* the presenter gives it back with T */
#define HEADER_LEFT 20
#define HEADER_GUTTER 32        /* between the subtitle and the paused line, as the house header's columns */
#define MIN_PX 18               /* nothing on the second CRT is smaller */
#define WARM_HELD_SECONDS 3600  /* a large t: the held frame */

const Companion *companion_find(int id)
{
    for (int i = 0; talk_companion_list[i]; i++)
        if (talk_companion_list[i]->id == id) return talk_companion_list[i];
    return NULL;
}

void companions_init(Font body, Font mono)
{
    talk_text_load(NULL, NULL);
    talk_kit_init(body, mono);
    for (int i = 0; talk_companion_list[i]; i++)
        if (talk_companion_list[i]->init) talk_companion_list[i]->init(body, mono);
}

void companions_warm(RenderTexture2D target, Font body, Font mono)
{
    static LabSnapshot nothing;   /* no game and no slide: what a companion sees before the talk sends one */
    char names[1024] = "";
    size_t used = 0;
    int count = 0;
    double start = GetTime();
    for (int i = 0; talk_companion_list[i]; i++) {
        const Companion *companion = talk_companion_list[i];
        double began = GetTime();
        for (int held = 0; held < 2; held++) {
            double t = held ? WARM_HELD_SECONDS : 0;
            CompanionContext c = { .t = t, .rate = 0, .idle = t, .epoch = 0, .width = target.texture.width,
                                   .height = target.texture.height, .body = body, .mono = mono, .state = &nothing,
                                   .warm = true };
            BeginTextureMode(target);
            companion->draw(&c);
            EndTextureMode();
            lab_display_finish();   /* the GPU has really done it: shaders compiled, textures in place */
        }
        int n = snprintf(names + used, sizeof names - used, "%s%s %.1f ms", count ? ", " : "", companion->name,
                         (GetTime() - began) * 1000);
        if (n > 0 && (size_t)n < sizeof names - used) used += (size_t)n;
        count++;
    }
    printf("Companions warmed: %d in %.1f ms (%s)\n", count, (GetTime() - start) * 1000, names);
}

void companions_close(void)
{
    for (int i = 0; talk_companion_list[i]; i++)
        if (talk_companion_list[i]->close) talk_companion_list[i]->close();
}

/* ---- the house header ---- */

static bool visitor_clock_held(const CompanionContext *c)
{
    return c && c->state && c->state->play_mode && c->state->play.held != PLAY_HELD_NO;
}

/* s as it fits max_w at px: whole words dropped from the end and "..." put in their place; a
 * first word that is too long by itself is cut letter by letter. out holds the result. */
static const char *shortened(Font f, const char *s, float px, float max_w, char *out, size_t size)
{
    snprintf(out, size, "%s", s);
    if (kit_measure(f, out, px).x <= max_w) return out;
    for (size_t n = strlen(out); n > 0;) {
        while (n > 0 && out[n - 1] != ' ') n--;          /* back over the last word kept so far */
        while (n > 0 && out[n - 1] == ' ') n--;          /* and the spaces before it */
        if (n == 0 || n + 4 > size) break;
        memcpy(out + n, "...", 4);
        if (kit_measure(f, out, px).x <= max_w) return out;
    }
    snprintf(out, size, "%s", s);
    for (size_t n = strlen(out); n > 3 && kit_measure(f, out, px).x > max_w; n--) memcpy(out + n - 4, "...", 4);
    return out;
}

/* How far below the top of a line of text at px its baseline lies (the foot of an H); a font
 * without glyphs (the kit not loaded yet) gives a plain estimate. */
static float baseline(Font f, float px)
{
    if (f.glyphCount <= 0 || !f.glyphs || !f.recs || f.baseSize <= 0) return px * 0.8f;
    int i = GetGlyphIndex(f, 'H');
    return ((float)f.glyphs[i].offsetY + f.recs[i].height) * px / (float)f.baseSize;
}

/* x moved left by less than a pixel so that the first letter's ink (its glyph's left bearing) starts on a
 * whole pixel: a crisp left edge, with no faint column before it. */
static float ink_aligned(Font f, const char *s, float x, float px)
{
    if (!s || !*s || f.glyphCount <= 0 || !f.glyphs || f.baseSize <= 0) return floorf(x);
    float bearing = (float)f.glyphs[GetGlyphIndex(f, (unsigned char)s[0])].offsetX * px / (float)f.baseSize;
    return floorf(x + bearing) - bearing;
}

/* Text at px, smaller down to MIN_PX if it is too wide, and shortened if even that is too wide,
 * on the same baseline whatever its size. The size is the largest that kit_measure says fits:
 * the letter spacing does not scale with the size, so a width scaled in proportion would end a
 * few pixels past max_w. */
static void fitted_text(Font f, const char *s, float x, float y, float px, float max_w, Color c)
{
    char line[256];
    if (!s || !*s || max_w <= 0) return;
    shortened(f, s, MIN_PX, max_w, line, sizeof line);
    float w = kit_measure(f, line, px).x, used = px;
    if (w > max_w) {
        used = px * max_w / w;
        while (used > MIN_PX && kit_measure(f, line, used).x > max_w) used -= 0.25f;
        if (used < MIN_PX) used = MIN_PX;
    }
    kit_text(f, line, x, y + baseline(f, px) - baseline(f, used), used, c);
}

void companion_header(const CompanionContext *c, const char *title, const char *subtitle)
{
    const TalkKit *k = kit();
    float right = (float)(c && c->width > 0 ? c->width : 1024) - HEADER_LEFT;
    float room = right - HEADER_LEFT;   /* for the subtitle */
    kit_begin(0, 0);   /* inside a companion's own kit block this nests; on its own it keeps the canvas opaque */
    if (visitor_clock_held(c)) {
        /* The house header's right-hand column, on the subtitle's baseline (secondary_system.c:38). */
        float x = ink_aligned(k->mono, PAUSED_LINE, right - kit_measure(k->mono, PAUSED_LINE, MIN_PX).x, MIN_PX);
        kit_text(k->mono, PAUSED_LINE, x, 54, MIN_PX, k->gold);
        room = floorf(x) - HEADER_GUTTER - HEADER_LEFT;
    }
    fitted_text(k->mono, title, HEADER_LEFT, 15, 25, right - HEADER_LEFT, k->mint);
    fitted_text(k->body, subtitle, HEADER_LEFT, 51, 21, room, k->ink);
    for (int y = 85; y < 88; y++) kit_rule(HEADER_LEFT, right, (float)y, k->rule);
    kit_end();
}

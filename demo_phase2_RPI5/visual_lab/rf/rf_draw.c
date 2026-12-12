/*
 * rf_draw.c - the drawing pieces the Smith and Bode pages share (rf_draw.h): fonts with the
 * engineering signs, units, mitred glow curves, the moving head, dashes, cards, numbered rings
 * and the claim strip.
 *
 * Fonts. The show's faces are loaded with ASCII only, so the RF pages load their own copies of the
 * same files with the seven signs they print (Ω µ × − ± → °), at 48 px like the show's, and the mono
 * face again at 96 px for the big numbers (rf.md 2.8). The search order is the kit's: LAB_FONT_BODY,
 * then main.c's list; JetBrains Mono from the project's assets. If a file is missing the kit's own
 * faces stand in and rf_units() leaves the plain words ("ohm", "uH"). Loaded once for both pages.
 *
 * Curves. A curve is one triangle strip with mitred joints, so a translucent glow under it never
 * doubles up where two pieces meet; a joint sharper than about 145 degrees is clipped so it cannot
 * spike. Everything goes through raylib inside the page's kit_begin block (its origin and blend).
 */
#include "rf_draw.h"
#include "../talk/talk_kit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RfFonts fonts;
static bool loaded, own_body, own_mono, own_big;
static int users;

/* ---- fonts ---- */

static const int sign_codepoints[] = { 0xB0, 0xB1, 0xB5, 0xD7, 0x3A9, 0x2192, 0x2212 };

static Font load_face(const char *const *paths, int count, int px, bool digits_only)
{
    int cps[128], n = 0;
    if (digits_only) {
        for (const char *c = "0123456789.+- "; *c; c++) cps[n++] = *c;
        cps[n++] = 0x2212;
    } else {
        for (int c = 32; c < 127; c++) cps[n++] = c;
        for (size_t i = 0; i < sizeof sign_codepoints / sizeof *sign_codepoints; i++) cps[n++] = sign_codepoints[i];
    }
    for (int i = 0; i < count; i++) {
        if (!paths[i] || !*paths[i] || !FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], px, cps, n);
        if (f.glyphCount > 0 && f.texture.id && f.texture.id != GetFontDefault().texture.id) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            return f;
        }
        UnloadFont(f);
    }
    return (Font){ 0 };
}

void rf_draw_load(void)
{
    users++;
    if (loaded) return;
    loaded = true;
    const char *body[] = { getenv("LAB_FONT_BODY"), "/System/Library/Fonts/Supplemental/Arial.ttf",
                           "visual_lab/assets/fonts/LiberationSans-Regular.ttf",
                           "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
                           "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf" };
    const char *mono[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf",
                           "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf" };
    fonts.body = load_face(body, 5, 48, false);
    fonts.mono = load_face(mono, 2, 48, false);
    fonts.big = load_face(mono, 2, 96, true);
    own_body = fonts.body.texture.id != 0;
    own_mono = fonts.mono.texture.id != 0;
    own_big = fonts.big.texture.id != 0;
    fonts.signs = own_body && own_mono;
    if (!own_body) fonts.body = kit()->body;
    if (!own_mono) fonts.mono = kit()->mono;
    if (!own_big) fonts.big = fonts.mono;
}

void rf_draw_unload(void)
{
    if (users > 0) users--;
    if (users > 0 || !loaded) return;
    if (own_body) UnloadFont(fonts.body);
    if (own_mono) UnloadFont(fonts.mono);
    if (own_big) UnloadFont(fonts.big);
    memset(&fonts, 0, sizeof fonts);
    loaded = own_body = own_mono = own_big = false;
}

const RfFonts *rf_fonts(void)
{
    if (!loaded) {          /* drawn before any load(): the kit's faces, plain words */
        fonts.body = kit()->body;
        fonts.mono = kit()->mono;
        fonts.big = kit()->mono;
        fonts.signs = false;
    }
    return &fonts;
}

/* ---- words into signs ---- */

static char *next_buffer(void)
{
    static char buffers[8][256];
    static int turn;
    turn = (turn + 1) & 7;
    return buffers[turn];
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

const char *rf_units(const char *s)
{
    if (!rf_fonts()->signs) return s;
    char *out = next_buffer();
    size_t n = 0;
    for (const char *p = s; *p && n < 240;) {
        bool after_space = p == s || p[-1] == ' ' || p[-1] == '(';
        /* a unit follows a number ("3.3 ohm", "2.36us"), or stands alone at the start (a column's head) */
        bool after_number = p == s || is_digit(p[-1]) || (p[-1] == ' ' && p - 1 > s && is_digit(p[-2]));
        const char *sign = NULL;
        size_t skip = 0;
        if (!strncmp(p, "ohm", 3) && after_number && !is_letter(p[3])) { sign = "\xce\xa9"; skip = 3; }
        else if (p[0] == 'u' && (p[1] == 'H' || p[1] == 's') && after_number && !is_letter(p[2])) { sign = "\xc2\xb5"; skip = 1; }
        else if (!strncmp(p, " x ", 3)) { sign = " \xc3\x97 "; skip = 3; }
        else if (!strncmp(p, "+-", 2)) { sign = "\xc2\xb1"; skip = 2; }
        else if (!strncmp(p, "->", 2)) { sign = "\xe2\x86\x92"; skip = 2; }
        else if (!strncmp(p, "deg", 3) && p > s && is_digit(p[-1])) { sign = "\xc2\xb0"; skip = 3; }
        else if (p[0] == '-' && (is_digit(p[1]) || p[1] == 'j') && after_space) { sign = "\xe2\x88\x92"; skip = 1; }
        if (sign) {
            size_t len = strlen(sign);
            memcpy(out + n, sign, len);
            n += len;
            p += skip;
        } else {
            out[n++] = *p++;
        }
    }
    out[n] = 0;
    return out;
}

const char *rf_impedance(double r_ohm, double x_ohm, int decimals, bool unit)
{
    char *out = next_buffer();
    bool signs = rf_fonts()->signs;
    const char *minus = signs ? "\xe2\x88\x92" : "-";
    snprintf(out, 256, "%.*f %sj%.*f%s", decimals, r_ohm, x_ohm < 0 ? minus : "+", decimals, fabs(x_ohm),
             unit ? (signs ? " \xce\xa9" : " ohm") : "");
    return out;
}

/* ---- curves and marks ---- */

/* One strip of quads with mitred joints. */
static void strip(const Vector2 *p, int n, float thick, Color c)
{
    if (n < 2 || c.a == 0) return;
    float half = thick * 0.5f;
    Vector2 previous = { 0 };
    for (int i = 0; i < n; i++) {
        /* the normal of the pieces before and after this point, averaged; scaled by 1/cos */
        Vector2 a = p[i > 0 ? i - 1 : i], b = p[i < n - 1 ? i + 1 : i];
        Vector2 in = { p[i].x - a.x, p[i].y - a.y }, out = { b.x - p[i].x, b.y - p[i].y };
        float lin = hypotf(in.x, in.y), lout = hypotf(out.x, out.y);
        if (lin > 0) { in.x /= lin; in.y /= lin; } else in = out;
        if (lout > 0) { out.x /= lout; out.y /= lout; } else out = in;
        Vector2 normal = { -(in.y + out.y), in.x + out.x };
        float len = hypotf(normal.x, normal.y);
        if (len < 1e-6f) {                  /* the curve turns right round: take the piece after */
            normal = (Vector2){ -out.y, out.x };
            len = 1;
        }
        normal.x /= len;
        normal.y /= len;
        float cosine = normal.x * -out.y + normal.y * out.x;
        if (cosine < 0.3f) cosine = 0.3f;
        Vector2 offset = { normal.x * half / cosine, normal.y * half / cosine };
        if (i > 0) {
            Vector2 quad[4] = { { p[i - 1].x - previous.x, p[i - 1].y - previous.y },
                                { p[i - 1].x + previous.x, p[i - 1].y + previous.y },
                                { p[i].x - offset.x, p[i].y - offset.y },
                                { p[i].x + offset.x, p[i].y + offset.y } };
            DrawTriangleStrip(quad, 4, c);
        }
        previous = offset;
    }
}

void rf_curve(const Vector2 *p, int n, float thick, Color c, bool glow)
{
    if (glow) strip(p, n, thick + 7, kit_alpha(c, 0.14f * c.a / 255.0f));
    strip(p, n, thick, c);
}

void rf_head(Vector2 p, Color halo)
{
    DrawCircleV(p, 13, kit_alpha(halo, 0.25f));
    DrawCircleV(p, 6, WHITE);
}

void rf_dashed(Vector2 a, Vector2 b, float thick, float on, float off, Color c)
{
    float len = hypotf(b.x - a.x, b.y - a.y);
    if (!(len > 0)) return;
    Vector2 u = { (b.x - a.x) / len, (b.y - a.y) / len };
    for (float s = 0; s < len; s += on + off) {
        float e = fminf(s + on, len);
        DrawLineEx((Vector2){ a.x + u.x * s, a.y + u.y * s }, (Vector2){ a.x + u.x * e, a.y + u.y * e }, thick, c);
    }
}

void rf_card(Rectangle r, Color accent)
{
    kit_panel(r);
    DrawRectangleRec((Rectangle){ r.x, r.y, 4, r.height }, accent);
}

void rf_ring_number(Vector2 centre, int number, Color c, Color fill)
{
    char text[8];
    snprintf(text, sizeof text, "%d", number);
    DrawCircleV(centre, 15, fill);
    DrawRing(centre, 13.6f, 15.4f, 0, 360, 48, c);
    kit_text_centered(rf_fonts()->mono, text, centre.x, centre.y - 12, 24, c);
}

void rf_claim(const RfData *d)
{
    const TalkKit *k = kit();
    char upper[200];
    size_t n = 0;
    for (const char *p = d ? d->claim : ""; *p && n < sizeof upper - 1; p++)
        upper[n++] = (char)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    upper[n] = 0;
    kit_rule(48, 1552, 974, k->rule);
    DrawRectangleRec((Rectangle){ 48, 990, 10, 22 }, k->gold);
    kit_text(rf_fonts()->mono, upper, 70, 988, 24, k->gold);
}

/*
 * talk_kit.c - the drawing kit (talk_kit.h): the pieces every page, overlay and second-
 * display companion of the talk draws with, in the show's palette and faces, so that a new
 * slide looks like it belongs to the old show: text that fits its box, panels, chips,
 * call-outs, the "not available" and "warming up" frames, keycaps, a chessboard with tints,
 * rings and raw numbers, arrows, lines and pulses, number formats, easing and colours.
 *
 * How it draws. kit_begin(x, y) opens a block: it moves the origin with raylib's matrix and
 * sets a blend that leaves the canvas alpha alone (colour blends as usual, alpha keeps the
 * destination's), so translucent drawing never darkens the CRT's picture (the last pass
 * multiplies colour by alpha); kit_flatten makes a rectangle opaque with the colour it
 * shows. Inside a block every piece goes through fast_lines.h: plain raylib calls on the
 * Pi 5, and on the Pi 3B+ (knob secondary.fast_lines) one vertex array a texture run, with
 * the block's origin added by hand because fast_lines ignores the matrix; the pixels are
 * the same either way. talk_kit_init loads the body face again at 96 px (the head face,
 * used by itself for body text above 56 px) and paints pieces.c's twelve pieces once into
 * an atlas at the whole scales 1 to 8, so a board costs one quad a piece and still shows
 * draw_piece_scaled's own pixels; it must be called outside BeginTextureMode. Every
 * primitive is counted (talk_kit_stats.h). kit_count, kit_si and kit_clock return strings
 * that rotate through eight static buffers. CONTRACT.md 5.7 and spine.md 2.7.4.
 */
#include "talk_kit.h"
#include "talk_kit_stats.h"
#include "../tree3d/fast_lines.h"
#include "../../pieces.h"
#include "rlgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the palette (main.c:61-62, :358, play_screen.c:22) and the house's chip and board colours ---- */

static TalkKit K = {
    .bg = { 4, 13, 11, 255 }, .band = { 5, 18, 13, 255 }, .rule = { 36, 73, 53, 255 },
    .ink = { 203, 235, 219, 255 }, .muted = { 104, 148, 127, 255 }, .mint = { 108, 247, 172, 255 },
    .gold = { 255, 209, 115, 255 }, .cyan = { 104, 220, 238, 255 }, .alarm = { 255, 92, 76, 255 },
    .panel = { 4, 15, 10, 255 },
};
static const Color chip_off = { 9, 25, 19, 255 }, chip_line = { 33, 66, 49, 255 };          /* curves_ui.c:93-94 */
static const Color light_square = { 52, 78, 64, 255 }, dark_square = { 25, 42, 34, 255 };   /* play_screen.c:23 */
static const Color key_rim = { 33, 66, 49, 255 }, key_face = { 13, 32, 24, 255 }, key_shine = { 47, 88, 67, 255 };

#define HEAD_PX 96          /* the head face's atlas size */
#define LINE_GAP 2          /* raylib's own space between the lines of one text (rtext.c textLineSpacing) */
#define MAX_DEPTH 8         /* kit_begin blocks inside each other */
#define PIECE_SCALES 8      /* the atlas holds pieces.c's art at the whole scales 1 to 8 */

static bool head_owned;     /* K.head was loaded here (else it is the caller's body face) */
static KitStats stats;
static struct { int depth; Vector2 origin[MAX_DEPTH + 1]; } block;
static struct { Texture2D texture; int cell[PIECE_SCALES + 1], top[PIECE_SCALES + 1]; bool ready; } atlas;

static float clamp01(float k)
{
    if (!(k > 0)) return 0;          /* also NaN */
    return k > 1 ? 1 : k;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ---- the fonts and the piece atlas ---- */

/* The body face at 96 px, from the same files as main.c's load_font (LAB_FONT_BODY first). */
static Font load_head(void)
{
    const char *paths[] = { getenv("LAB_FONT_BODY"), "/System/Library/Fonts/Supplemental/Arial.ttf",
                            "visual_lab/assets/fonts/LiberationSans-Regular.ttf",
                            "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
                            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf" };
    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
        if (!paths[i] || !*paths[i] || !FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], HEAD_PX, NULL, 0);
        if (f.glyphCount > 0 && f.texture.id && f.texture.id != GetFontDefault().texture.id) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            printf("Font (head): %s at %d px\n", paths[i], HEAD_PX);
            return f;
        }
        UnloadFont(f);                                  /* a file raylib could not read gives its default font: not that */
    }
    return (Font){ 0 };
}

static int border_of(int scale) { return scale > 3 ? scale / 3 : 1; }            /* pieces.c's outline */
static int cell_of(int scale) { return 14 * scale + 2 * border_of(scale) + 2; }   /* the art, its outline, a margin */

/* Row s of the atlas holds the twelve pieces (white P N B R Q K, then black) painted by
 * draw_piece_scaled at scale s, each centred in its cell as it would be in a square. They are
 * painted through a framebuffer with a colour texture only (no depth buffer: 2D needs none),
 * and the framebuffer is deleted after: 1416 x 552 RGBA, about 3 MB of GPU memory, stays. */
static void build_atlas(void)
{
    int width = 0, height = 0;
    for (int s = 1; s <= PIECE_SCALES; s++) {
        atlas.cell[s] = cell_of(s);
        atlas.top[s] = height;
        height += atlas.cell[s];
        if (12 * atlas.cell[s] > width) width = 12 * atlas.cell[s];
    }
    unsigned int fbo = rlLoadFramebuffer();
    if (!fbo) return;
    Texture2D texture = { rlLoadTexture(NULL, width, height, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1), width, height, 1,
                          PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    if (texture.id) rlFramebufferAttach(fbo, texture.id, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
    if (!texture.id || !rlFramebufferComplete(fbo)) {
        rlUnloadFramebuffer(fbo);
        if (texture.id) UnloadTexture(texture);
        return;
    }
    SetTextureFilter(texture, TEXTURE_FILTER_POINT);
    BeginTextureMode((RenderTexture2D){ .id = fbo, .texture = texture });
    ClearBackground(BLANK);
    for (int s = 1; s <= PIECE_SCALES; s++)
        for (int i = 0; i < 12; i++)
            draw_piece_scaled((unsigned char)((i % 6 + 1) | (i >= 6 ? 8 : 0)), i * atlas.cell[s], atlas.top[s], atlas.cell[s], s);
    EndTextureMode();
    rlUnloadFramebuffer(fbo);                           /* the pieces stay in the texture */
    atlas.texture = texture;
    atlas.ready = true;
}

void talk_kit_init(Font body, Font mono)
{
    if (head_owned) UnloadFont(K.head);
    if (atlas.ready) UnloadTexture(atlas.texture);
    head_owned = false;
    atlas.ready = false;
    K.body = body;
    K.mono = mono;
    K.head = body;
    if (!IsWindowReady()) return;                       /* no GPU yet: the body face does the large text */
    if (body.texture.id && body.texture.id != GetFontDefault().texture.id) {
        Font head = load_head();
        if (head.texture.id) { K.head = head; head_owned = true; }
    }
    build_atlas();
}

const TalkKit *kit(void)
{
    return &K;
}

/* ---- the drawing block ---- */

static void kit_blend(void)
{
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD, RL_FUNC_ADD);
    rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
}

static Vector2 origin(void)
{
    return block.origin[block.depth < MAX_DEPTH ? block.depth : MAX_DEPTH];
}

void kit_begin(float x, float y)
{
    if (block.depth == 0) {
        rlDrawRenderBatchActive();
        kit_blend();
    }
    rlPushMatrix();
    rlTranslatef(x, y, 0);
    Vector2 o = origin();
    block.depth++;
    if (block.depth <= MAX_DEPTH) block.origin[block.depth] = (Vector2){ o.x + x, o.y + y };
    if (block.depth == 1) fast_lines_begin();
}

void kit_end(void)
{
    if (block.depth <= 0) return;                       /* an end without a begin changes nothing */
    if (block.depth == 1) fast_lines_end();
    rlPopMatrix();
    block.depth--;
    if (block.depth == 0) {
        rlDrawRenderBatchActive();
        rlSetBlendMode(RL_BLEND_ALPHA);
    }
}

/* Colour becomes colour times alpha, alpha becomes 255: what the CRT showed, now opaque. */
void kit_flatten(Rectangle r)
{
    if (!(r.width > 0) || !(r.height > 0)) return;
    bool inside = block.depth > 0;
    if (inside) fast_lines_end();                       /* what is queued is drawn under the kit's blend first */
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_ZERO, RL_DST_ALPHA, RL_ONE, RL_ZERO, RL_FUNC_ADD, RL_FUNC_ADD);
    rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
    DrawRectangleRec(r, WHITE);                         /* raylib's matrix places it */
    rlDrawRenderBatchActive();
    if (inside) {
        kit_blend();
        fast_lines_begin();
    } else {
        rlSetBlendMode(RL_BLEND_ALPHA);
    }
    stats.flattens++;
    stats.quads++;
}

/* ---- primitives: each counted; on the fast path moved by the block's origin ---- */

/* fast_lines ignores the matrix, so what a fast call queued is moved here, by the one
 * addition raylib's matrix makes to a vertex: the pixels are the same either way. */
static void shift_from(int first)
{
    if (!fast_lines_active()) return;
    Vector2 o = origin();
    if (o.x == 0 && o.y == 0) return;
    for (int i = first; i < fast_lines_state.count; i++)
        for (int k = 0; k < 4; k++) {
            fast_lines_state.quad[i].x[k] += o.x;
            fast_lines_state.quad[i].y[k] += o.y;
        }
}

static void emit_rect(Rectangle r, Color c)
{
    if (c.a == 0 || !(r.width > 0) || !(r.height > 0)) return;
    int first = fast_lines_state.count;
    fast_rect(r, c);
    shift_from(first);
    stats.quads++;
}

static void emit_frame(Rectangle r, float thick, Color c)
{
    if (c.a == 0 || !(r.width > 0) || !(r.height > 0) || !(thick > 0)) return;
    int first = fast_lines_state.count;
    fast_rect_lines(r, thick, c);
    shift_from(first);
    stats.quads += 4;
}

static void emit_line(Vector2 a, Vector2 b, float thick, Color c)
{
    if (c.a == 0 || !(thick > 0)) return;
    int first = fast_lines_state.count;
    fast_line(a, b, thick, c);
    shift_from(first);
    stats.quads++;
}

static void emit_circle(Vector2 centre, float radius, Color c)
{
    if (c.a == 0 || !(radius > 0)) return;
    int first = fast_lines_state.count;
    fast_circle(centre, radius, c);
    shift_from(first);
    stats.quads += 18;
}

/* Any four corners as one quad (two triangles, p0 p1 p2 and p0 p2 p3), turned to raylib's
 * winding (a rectangle's top-left, bottom-left, bottom-right, top-right) so it is never culled. */
static void emit_quad(Vector2 p0, Vector2 p1, Vector2 p2, Vector2 p3, Color c)
{
    if (c.a == 0) return;
    float area = (p0.x * p1.y - p1.x * p0.y) + (p1.x * p2.y - p2.x * p1.y) + (p2.x * p3.y - p3.x * p2.y) + (p3.x * p0.y - p0.x * p3.y);
    if (area > 0) { Vector2 t = p1; p1 = p3; p3 = t; }
    if (fast_lines_active()) {
        FastQuad *q = fast_lines_quad(rlGetTextureIdDefault(), c);
        if (q) {
            int first = fast_lines_state.count - 1;
            fast_lines_corners(q, p0.x, p0.y, p1.x, p1.y, p2.x, p2.y, p3.x, p3.y);
            shift_from(first);
            stats.quads++;
            return;
        }
    }
    Texture2D shapes = GetShapesTexture();
    Rectangle s = GetShapesTextureRectangle();
    float u0 = s.x / shapes.width, v0 = s.y / shapes.height;
    float u1 = (s.x + s.width) / shapes.width, v1 = (s.y + s.height) / shapes.height;
    rlSetTexture(shapes.id);
    rlBegin(RL_QUADS);
    rlNormal3f(0.0f, 0.0f, 1.0f);
    rlColor4ub(c.r, c.g, c.b, c.a);
    rlTexCoord2f(u0, v0); rlVertex2f(p0.x, p0.y);
    rlTexCoord2f(u0, v1); rlVertex2f(p1.x, p1.y);
    rlTexCoord2f(u1, v1); rlVertex2f(p2.x, p2.y);
    rlTexCoord2f(u1, v0); rlVertex2f(p3.x, p3.y);
    rlEnd();
    rlSetTexture(0);
    stats.quads++;
}

static void emit_triangle(Vector2 a, Vector2 b, Vector2 c, Color colour)
{
    emit_quad(a, b, b, c, colour);       /* as raylib's DrawTriangle: the quad a, b, b, c */
}

/* A part of a texture (rows counted from the top), copied 1:1 the right way up: a render
 * texture is stored bottom row first. The arithmetic is DrawTexturePro's, so both paths agree. */
static void emit_texture(Texture2D t, Rectangle src, Rectangle dest)
{
    Rectangle flipped = { src.x, (float)t.height - src.y - src.height, src.width, -src.height };
    if (fast_lines_active()) {
        FastQuad *q = fast_lines_quad(t.id, WHITE);
        if (q) {
            int first = fast_lines_state.count - 1;
            float width = (float)t.width, height = (float)t.height;
            Rectangle s = flipped;
            s.y -= s.height;
            float x = dest.x - 0.0f, y = dest.y - 0.0f;
            fast_lines_corners(q, x, y, x, y + dest.height, x + dest.width, y + dest.height, x + dest.width, y);
            q->u[0] = s.x / width; q->v[0] = s.y / height;
            q->u[1] = s.x / width; q->v[1] = (s.y + s.height) / height;
            q->u[2] = (s.x + s.width) / width; q->v[2] = (s.y + s.height) / height;
            q->u[3] = (s.x + s.width) / width; q->v[3] = s.y / height;
            shift_from(first);
            stats.quads++;
            return;
        }
    }
    DrawTexturePro(t, flipped, dest, (Vector2){ 0, 0 }, 0, WHITE);
    stats.quads++;
}

/* ---- text ---- */

/* Body text above 56 px uses the head face (the body face loaded at 96 px), so it stays sharp. */
static Font face(Font f, float px)
{
    return px > 56 && f.texture.id == K.body.texture.id && K.head.texture.id ? K.head : f;
}

static unsigned glyphs_in(const char *s)
{
    unsigned n = 0;
    for (; *s; s++) n += *s != ' ' && *s != '\t';
    return n;
}

/* One line of text. A byte outside ASCII goes to raylib's own DrawTextEx (fast_lines draws
 * ASCII only); inside a fast block the queue is drawn first, so the order stays. */
static void emit_text_line(Font f, const char *s, float x, float y, float px, Color c)
{
    if (!*s || c.a == 0) return;
    bool ascii = true;
    for (const char *p = s; *p; p++) ascii = ascii && (unsigned char)*p < 128;
    if (!ascii && fast_lines_active()) {
        fast_lines_end();
        DrawTextEx(f, s, (Vector2){ x, y }, px, 0.5f, c);
        fast_lines_begin();
    } else {
        int first = fast_lines_state.count;
        fast_text(f, s, (Vector2){ x, y }, px, 0.5f, c);
        shift_from(first);
    }
    unsigned g = glyphs_in(s);
    stats.glyphs += g;
    stats.quads += g;
}

/* The text of one line (up to a new line) into a buffer; returns where the next line starts. */
static const char *take_line(const char *s, char *out, size_t size)
{
    size_t n = 0;
    while (s[n] && s[n] != '\n') n++;
    size_t kept = n < size - 1 ? n : size - 1;
    memcpy(out, s, kept);
    out[kept] = 0;
    return s[n] ? s + n + 1 : NULL;
}

Vector2 kit_measure(Font f, const char *s, float px)
{
    if (!s || !*s || !(px > 0)) return (Vector2){ 0, 0 };
    Font use = face(f, px);
    if (!strchr(s, '\n')) return MeasureTextEx(use, s, px, 0.5f);
    char line[512];
    Vector2 size = { 0, px };
    int lines = 0;
    for (const char *at = s; at; lines++) {
        at = take_line(at, line, sizeof line);
        if (*line) size.x = fmaxf(size.x, MeasureTextEx(use, line, px, 0.5f).x);
    }
    size.y = px + (float)(lines - 1) * (px + LINE_GAP);
    return size;
}

void kit_text(Font f, const char *s, float x, float y, float px, Color c)
{
    if (!s || !*s || !(px > 0) || c.a == 0) return;
    Font use = face(f, px);
    stats.texts++;
    if (!strchr(s, '\n')) { emit_text_line(use, s, x, y, px, c); return; }
    char line[512];
    for (const char *at = s; at; y += px + LINE_GAP) {
        at = take_line(at, line, sizeof line);
        emit_text_line(use, line, x, y, px, c);
    }
}

void kit_text_centered(Font f, const char *s, float cx, float y, float px, Color c)
{
    kit_text(f, s, cx - kit_measure(f, s, px).x / 2, y, px, c);
}

void kit_text_right(Font f, const char *s, float right, float y, float px, Color c)
{
    kit_text(f, s, right - kit_measure(f, s, px).x, y, px, c);
}

/* The longest start of s that fits max_w with "..." after it, written into out. */
static void shorten(Font f, const char *s, float px, float max_w, char *out, size_t size)
{
    size_t n = strlen(s), lo = 0, hi = n < size - 4 ? n : size - 4;
    while (lo < hi) {                                   /* the largest count that fits */
        size_t mid = (lo + hi + 1) / 2;
        memcpy(out, s, mid);
        memcpy(out + mid, "...", 4);
        if (kit_measure(f, out, px).x <= max_w) lo = mid;
        else hi = mid - 1;
    }
    while (lo > 0 && s[lo - 1] == ' ') lo--;            /* no space before the dots */
    memcpy(out, s, lo);
    memcpy(out + lo, "...", 4);
}

float kit_text_fit(Font f, const char *s, float x, float y, float px, float min_px, float max_w, Color c)
{
    if (!s || !*s || !(px > 0)) return px;
    if (min_px > px) min_px = px;
    float used = px;
    if (max_w > 0 && kit_measure(f, s, used).x > max_w) {
        used = floorf(px * max_w / kit_measure(f, s, px).x);
        if (used < min_px) used = min_px;
        while (used > min_px && kit_measure(f, s, used).x > max_w) used -= 1;
        if (used < min_px) used = min_px;
        if (kit_measure(f, s, used).x > max_w) {        /* still too wide at the smallest size: shorten it */
            char short_text[512];
            shorten(f, s, used, max_w, short_text, sizeof short_text);
            kit_text(f, short_text, x, y, used, c);
            return used;
        }
    }
    kit_text(f, s, x, y, used, c);
    return used;
}

/* How many bytes of s (up to its first new line) fit width at px: whole words where it can,
 * else as much of one long word as fits (at least one byte). */
static size_t line_fit(Font f, const char *s, float px, float width)
{
    char line[512];
    size_t fit = 0, end = 0;
    for (;;) {
        while (s[end] && s[end] != ' ' && s[end] != '\n') end++;    /* the end of the next word */
        if (end >= sizeof line) break;
        memcpy(line, s, end);
        line[end] = 0;
        if (fit > 0 && kit_measure(f, line, px).x > width) break;
        fit = end;
        if (s[end] != ' ') break;                                     /* the text or the line ends */
        while (s[end] == ' ') end++;
    }
    if (!fit) fit = 1;
    memcpy(line, s, fit);
    line[fit] = 0;
    while (fit > 1 && kit_measure(f, line, px).x > width) line[--fit] = 0;   /* a word wider than the box */
    return fit;
}

/* Word wrap inside box (a box height of 0: no limit), each line from the left or centred.
 * Lines are 1.3 px apart a px of size; a new line in the text starts a new line. When the box
 * is full and text remains, the last line ends in "...". Returns the y where the next line
 * would start. */
static float paragraph(Font f, const char *s, Rectangle box, float px, Color c, bool draw, bool centre)
{
    if (!s || !(px > 0)) return box.y;
    float step = px * 1.3f, y = box.y;
    float bottom = box.height > 0 ? box.y + box.height : INFINITY;
    char line[512], whole[512];
    while (*s) {
        if (*s == '\n') { y += step; s++; continue; }              /* an empty line */
        while (*s == ' ') s++;
        if (!*s || y + px > bottom + 0.5f) break;
        size_t n = line_fit(f, s, px, box.width);
        const char *next = s + n;
        while (*next == ' ') next++;
        if (*next == '\n') next++;                                    /* this line's own end */
        bool full = *next && y + step + px > bottom + 0.5f;
        if (full) {                                                   /* text remains that cannot fit: say so */
            take_line(s, whole, sizeof whole);
            shorten(f, whole, px, box.width, line, sizeof line);
        } else {
            memcpy(line, s, n);
            line[n] = 0;
        }
        if (draw) kit_text(f, line, centre ? box.x + (box.width - kit_measure(f, line, px).x) / 2 : box.x, y, px, c);
        y += step;
        if (full) break;
        s = next;
    }
    return y;
}

float kit_paragraph(Font f, const char *s, Rectangle box, float px, Color c)
{
    return paragraph(f, s, box, px, c, true, false);
}

/* The first k of the text; while it is being typed (0 < k < 1) a cursor follows it: a block
 * one character wide in the mono face, a thin bar in the others. */
void kit_typed(Font f, const char *s, float x, float y, float px, Color c, float k)
{
    if (!s || !*s || !(px > 0)) return;
    char part[512];
    size_t n = strlen(s);
    k = clamp01(k);
    size_t shown = (size_t)floorf(k * (float)n + 0.5f);
    if (shown >= sizeof part) shown = sizeof part - 1;
    memcpy(part, s, shown);
    part[shown] = 0;
    kit_text(f, part, x, y, px, c);
    if (k <= 0 || k >= 1) return;
    const char *last = strrchr(part, '\n');
    int lines = 0;
    for (const char *p = part; *p; p++) lines += *p == '\n';
    float cx = x + kit_measure(f, last ? last + 1 : part, px).x + (shown ? 0.5f : 0);
    float cy = y + (float)lines * (px + LINE_GAP);
    bool block_cursor = f.texture.id == K.mono.texture.id;
    float w = block_cursor ? kit_measure(f, "0", px).x : fmaxf(2, roundf(px * 0.06f));
    emit_rect((Rectangle){ cx + (block_cursor ? 1 : 2), cy + px * 0.12f, w, px * 0.76f }, kit_alpha(c, 0.75f * c.a / 255.0f));
}

void kit_label(const char *s, float x, float y, Color c)
{
    kit_text(K.mono, s, x, y, KIT_NOTE, c);
}

void kit_source(const char *s, float x, float y)
{
    kit_text(K.mono, s, x, y, KIT_NOTE, K.muted);
}

/* ---- panels ---- */

void kit_panel(Rectangle r)
{
    kit_flatten(r);
    emit_rect(r, K.panel);
    emit_frame(r, 1, K.rule);
}

/* A panel with its name: mono 22 mint at (20, 14) inside, a rule under it at y + 48. What
 * the panel holds starts at y + 60. */
void kit_panel_titled(Rectangle r, const char *label)
{
    kit_panel(r);
    if (!label || !*label || r.height < 60) return;
    emit_rect((Rectangle){ r.x + 1, r.y + 13, 3, 24 }, K.mint);
    kit_text_fit(K.mono, label, r.x + 20, r.y + 14, KIT_NOTE, KIT_NOTE, r.width - 40, K.mint);
    emit_rect((Rectangle){ r.x + 20, r.y + 48, r.width - 40, 1 }, K.rule);
}

void kit_rule(float x1, float x2, float y, Color c)
{
    emit_rect((Rectangle){ fminf(x1, x2), y, fabsf(x2 - x1), 1 }, c);
}

/* A chip as the show's own (curves_ui.c chip, main.c draw_button): off, a dark fill and a
 * 1 px outline with ink at 0.85; on, the accent's own dark tint, a 2 px accent outline and
 * accent text. The accent's alpha fades the whole chip. */
void kit_chip(Rectangle r, const char *label, Color accent, bool on)
{
    if (!(r.width > 0) || !(r.height > 0)) return;
    float fade = accent.a / 255.0f;
    Color solid = accent;
    solid.a = 255;
    Color fill = on ? (Color){ (unsigned char)(solid.r / 4), (unsigned char)(solid.g / 4), (unsigned char)(solid.b / 4), 255 } : chip_off;
    emit_rect(r, kit_alpha(fill, fade));
    emit_frame(r, on ? 2 : 1, kit_alpha(on ? solid : chip_line, fade));
    if (!label || !*label) return;
    float px = r.height >= 60 ? KIT_BODY : KIT_NOTE;
    Color text = on ? kit_alpha(solid, fade) : kit_alpha(K.ink, 0.85f * fade);
    float w = kit_measure(K.mono, label, px).x;
    if (w <= r.width - 12) kit_text(K.mono, label, r.x + (r.width - w) / 2, r.y + (r.height - px) / 2, px, text);
    else kit_text_fit(K.mono, label, r.x + 6, r.y + (r.height - px) / 2, px, KIT_NOTE, r.width - 12, text);
}

/* A labelled box joined to a point: a 2 px leader from the box's nearest edge to the anchor,
 * a dot with a halo there, the box (opaque, outline in the accent at half, a 4 px accent bar on
 * the left), then the text: a first line before a new line is the name (mono 22, accent), the
 * rest wraps in the body face at 22 px, ink. The accent's alpha fades it all. */
void kit_callout(Vector2 anchor, Rectangle box, const char *text, Color accent)
{
    if (!(box.width > 0) || !(box.height > 0)) return;
    float fade = accent.a / 255.0f;
    Color solid = accent;
    solid.a = 255;
    Vector2 start = { clampf(anchor.x, box.x, box.x + box.width), clampf(anchor.y, box.y, box.y + box.height) };
    if (start.x != anchor.x || start.y != anchor.y) {
        emit_line(start, anchor, 2, kit_alpha(solid, 0.7f * fade));
        emit_circle(anchor, 10, kit_alpha(solid, 0.22f * fade));
        emit_circle(anchor, 5, kit_alpha(solid, fade));
    }
    kit_flatten(box);
    emit_rect(box, kit_alpha(K.panel, fade));
    emit_frame(box, 1, kit_alpha(solid, 0.5f * fade));
    emit_rect((Rectangle){ box.x, box.y, 4, box.height }, kit_alpha(solid, fade));
    if (!text || !*text) return;
    const char *rest = strchr(text, '\n');
    float y = box.y + 12;
    if (rest) {
        char name[160];
        take_line(text, name, sizeof name);
        kit_text_fit(K.mono, name, box.x + 18, y, KIT_NOTE, KIT_NOTE, box.width - 30, kit_alpha(solid, fade));
        y += 32;
        text = rest + 1;
    }
    paragraph(K.body, text, (Rectangle){ box.x + 18, y, box.width - 30, box.y + box.height - 8 - y }, KIT_NOTE,
              kit_alpha(K.ink, fade), true, false);
}

/* A warning sign: a gold triangle with a dark exclamation mark, size px high, its top left at x, y. */
static void warning_sign(float x, float y, float px)
{
    float w = px * 1.12f;
    emit_triangle((Vector2){ x + w / 2, y }, (Vector2){ x, y + px }, (Vector2){ x + w, y + px }, K.gold);
    float bar = fmaxf(2, roundf(px * 0.11f));
    emit_rect((Rectangle){ x + w / 2 - bar / 2, y + px * 0.34f, bar, px * 0.34f }, K.panel);
    emit_rect((Rectangle){ x + w / 2 - bar / 2, y + px * 0.76f, bar, bar }, K.panel);
}

/* What a picture shows when its data is missing: a gold frame, NOT AVAILABLE, what is
 * missing, and what it needs (never a made-up value in its place). Large frames get large
 * type; a strip under 120 px high gets one line. */
void kit_missing(Rectangle r, const char *what, const char *needs)
{
    if (!(r.width > 40) || !(r.height > 30)) return;
    const char *thing = what && *what ? what : "this picture";
    bool needs_text = needs && *needs;
    kit_flatten(r);
    emit_rect(r, K.panel);
    emit_frame(r, 2, K.gold);
    float pad = clampf(r.width * 0.045f, 16, 56), inner = r.width - 2 * pad;
    if (inner < 120) {                                  /* too narrow for words: the frame and the sign */
        warning_sign(r.x + (r.width - KIT_NOTE * 1.12f) / 2, r.y + (r.height - KIT_NOTE) / 2, KIT_NOTE);
        return;
    }
    if (r.height < 120) {
        char line[300];
        snprintf(line, sizeof line, "NOT AVAILABLE: %s", thing);
        bool two = needs_text && r.height >= 76;
        float y = r.y + (r.height - (two ? 2 * KIT_NOTE + 8 : KIT_NOTE)) / 2;
        warning_sign(r.x + pad, y, KIT_NOTE);
        kit_text_fit(K.mono, line, r.x + pad + 34, y, KIT_NOTE, KIT_NOTE, inner - 34, K.gold);
        if (two) kit_text_fit(K.mono, needs, r.x + pad + 34, y + KIT_NOTE + 8, KIT_NOTE, KIT_NOTE, inner - 34, K.ink);
        return;
    }
    /* a block, centred in the frame: the sign and NOT AVAILABLE, what is missing, a short gold
     * rule, what it needs. A frame of a page's size (800 x 400 or more) centres every line and
     * draws it larger; a smaller one keeps the lines on the left. */
    bool large = r.width >= 800 && r.height >= 400;
    float head = r.height >= 400 ? 30 : KIT_NOTE;                       /* NOT AVAILABLE, mono, gold */
    float big = clampf(floorf(r.height * 0.07f), KIT_BODY, KIT_TITLE);   /* what is missing, body, ink */
    float note = r.height >= 400 ? 26 : KIT_NOTE;                       /* what it needs, mono, ink */
    float sign = floorf(head * (large ? 1.5f : 1.15f)), rule = large ? 120 : 72;
    float above = sign + (large ? 28 : 18) + big, between = (large ? 20 : 12) + 2 + (large ? 24 : 18);
    if (large) inner = fminf(inner, 1100);
    float left = r.x + (r.width - inner) / 2;
    Rectangle needs_box = { left, 0, inner, 0 };
    float needs_h = 0;
    if (needs_text) {                                   /* its height, from a dry run of the wrap */
        needs_box.height = fmaxf(note, r.height - 1.2f * pad - above - between);
        needs_h = paragraph(K.mono, needs, needs_box, note, K.ink, false, large) - note * 0.3f;
    }
    float total = above + (needs_text ? between + needs_h : 0);
    float y = floorf(r.y + fmaxf(pad * 0.6f, (r.height - total) / 2));
    float label_w = kit_measure(K.mono, "NOT AVAILABLE", head).x, group = sign * 1.12f + 16 + label_w;
    float gx = large ? r.x + (r.width - group) / 2 : left;
    warning_sign(gx, y, sign);
    kit_text(K.mono, "NOT AVAILABLE", gx + sign * 1.12f + 16, y + (sign - head) / 2, head, K.gold);
    y += sign + (large ? 28 : 18);
    float tw = kit_measure(K.body, thing, big).x;
    if (large && tw <= inner) kit_text(K.body, thing, r.x + (r.width - tw) / 2, y, big, K.ink);
    else kit_text_fit(K.body, thing, left, y, big, KIT_BODY, inner, K.ink);
    if (!needs_text) return;
    y += big + (large ? 20 : 12);
    emit_rect((Rectangle){ large ? r.x + (r.width - rule) / 2 : left, y, rule, 2 }, kit_alpha(K.gold, 0.6f));
    needs_box.y = y + 2 + (large ? 24 : 18);
    paragraph(K.mono, needs, needs_box, note, K.ink, true, large);
}

/* Data on its way: what is coming (mono, mint) over a track where a bright segment sweeps
 * back and forth once every 1.8 s of idle. No panel: it sits on whatever is there. */
void kit_warming(Rectangle r, const char *what, double idle)
{
    if (!(r.width > 40) || !(r.height > 30)) return;
    const char *thing = what && *what ? what : "WARMING UP";
    float px = r.height >= 400 ? 30 : KIT_NOTE;
    float cx = r.x + r.width / 2, cy = r.y + r.height / 2;
    float w = fminf(kit_measure(K.mono, thing, px).x, r.width - 32);
    if (w < kit_measure(K.mono, thing, px).x) kit_text_fit(K.mono, thing, r.x + 16, cy - px - 8, px, KIT_NOTE, r.width - 32, K.mint);
    else kit_text(K.mono, thing, cx - w / 2, cy - px - 8, px, K.mint);
    float track = fminf(fmaxf(w, 200), r.width - 32), seg = track * 0.26f;
    Rectangle bar = { cx - track / 2, cy + 10, track, 4 };
    emit_rect(bar, K.rule);
    double t = isfinite(idle) && idle > 0 ? idle : 0;
    float phase = (float)fmod(t, 1.8) / 1.8f, there = phase < 0.5f ? phase * 2 : 2 - phase * 2;
    float x = bar.x + kit_ease(there) * (track - seg);
    emit_rect((Rectangle){ x - 6, bar.y - 2, seg + 12, 8 }, kit_alpha(K.mint, 0.22f));
    emit_rect((Rectangle){ x, bar.y, seg, 4 }, K.mint);
}

/* A key of the keyboard: 44 px high, max(44, text + 28) px wide; the label mono 22, ink. */
void kit_keycap(float x, float y, const char *key)
{
    const char *k = key && *key ? key : "?";
    float tw = kit_measure(K.mono, k, KIT_NOTE).x, w = fmaxf(44, tw + 28), h = 44;
    emit_rect((Rectangle){ x, y, w, h }, key_rim);
    emit_rect((Rectangle){ x + 2, y + 2, w - 4, h - 8 }, key_face);
    emit_rect((Rectangle){ x + 3, y + 3, w - 6, 1 }, key_shine);
    kit_text(K.mono, k, x + (w - tw) / 2, y + 2 + (h - 8 - KIT_NOTE) / 2, KIT_NOTE, K.ink);
}

/* ---- the chessboard ---- */

typedef struct { int x[9], y[9]; } Grid;    /* the column edges left to right and the row edges top to bottom */

static Grid grid_of(const KitBoard *b)
{
    Grid g;
    for (int i = 0; i <= 8; i++) {
        g.x[i] = (int)floorf(b->rect.x + b->rect.width * (float)i / 8 + 0.5f);
        g.y[i] = (int)floorf(b->rect.y + b->rect.height * (float)i / 8 + 0.5f);
    }
    return g;
}

/* a1 is square 0 and h8 is 63; White at the bottom puts a1 bottom left, Black at the bottom top right. */
static void place(const KitBoard *b, int square, int *col, int *row)
{
    int file = square & 7, rank = square >> 3;
    *col = b->black_at_bottom ? 7 - file : file;
    *row = b->black_at_bottom ? rank : 7 - rank;
}

/* The largest whole scale whose art and outline fit the square with 2 px to spare on each side
 * (76 px squares: 5, as engine.md asks; 105 px: 6, as the play screen draws). 0: none fits. */
static int piece_scale(const Grid *g)
{
    int size = 1 << 30;
    for (int i = 0; i < 8; i++) {
        size = g->x[i + 1] - g->x[i] < size ? g->x[i + 1] - g->x[i] : size;
        size = g->y[i + 1] - g->y[i] < size ? g->y[i + 1] - g->y[i] : size;
    }
    int scale = 0;
    for (int s = 1; s <= PIECE_SCALES; s++)
        if (14 * s + 2 * border_of(s) + 4 <= size) scale = s;
    return scale;
}

static unsigned char piece_byte(char cell)
{
    static const char types[] = "PNBRQK";
    for (int i = 0; i < 6; i++) {
        if (cell == types[i]) return (unsigned char)(i + 1);
        if (cell == types[i] + ('a' - 'A')) return (unsigned char)((i + 1) | 8);
    }
    return 0;
}

/* One piece in its square, where draw_piece_scaled puts it, copied from the atlas. Without
 * the atlas, draw_piece_scaled itself (inside a fast block: after the queue, so the order stays). */
static void board_piece(const KitBoard *b, const Grid *g, int square, int scale)
{
    if (b->numbers_only || !b->cells || scale < 1) return;
    unsigned char p = piece_byte(b->cells[square]);
    if (!p) return;
    int col, row;
    place(b, square, &col, &row);
    int x = g->x[col], y = g->y[row], w = g->x[col + 1] - x, h = g->y[row + 1] - y;
    if (!atlas.ready) {
        bool fast = fast_lines_active();
        if (fast) fast_lines_end();
        draw_piece_scaled(p, x, y, w < h ? w : h, scale);
        if (fast) fast_lines_begin();
        stats.quads += 140;                             /* about what pieces.c paints for a piece */
        return;
    }
    int border = border_of(scale), cell = atlas.cell[scale], type = p & 7, side = (p >> 3) & 1;
    int art_x = x + (w - 12 * scale) / 2, art_y = y + (h - 14 * scale) / 2;
    Rectangle dest = { (float)(art_x - border), (float)(art_y - border), (float)(12 * scale + 2 * border), (float)(14 * scale + 2 * border) };
    Rectangle src = { (float)((side * 6 + type - 1) * cell + (cell - 12 * scale) / 2 - border),
                      (float)(atlas.top[scale] + (cell - 14 * scale) / 2 - border), dest.width, dest.height };
    emit_texture(atlas.texture, src, dest);
}

Rectangle kit_board_square(const KitBoard *b, int square)
{
    if (!b || square < 0 || square > 63) return (Rectangle){ 0, 0, 0, 0 };
    Grid g = grid_of(b);
    int col, row;
    place(b, square, &col, &row);
    return (Rectangle){ (float)g.x[col], (float)g.y[row], (float)(g.x[col + 1] - g.x[col]), (float)(g.y[row + 1] - g.y[row]) };
}

/* The squares (as the play screen's: a1 dark), a 1 px rule just outside, and the pieces of
 * cells unless numbers_only. No coordinates: a page puts them where its layout wants them. */
void kit_board(const KitBoard *b)
{
    if (!b || !(b->rect.width >= 8) || !(b->rect.height >= 8)) return;
    Grid g = grid_of(b);
    Rectangle all = { (float)g.x[0], (float)g.y[0], (float)(g.x[8] - g.x[0]), (float)(g.y[8] - g.y[0]) };
    emit_frame((Rectangle){ all.x - 1, all.y - 1, all.width + 2, all.height + 2 }, 1, K.rule);
    emit_rect(all, dark_square);
    for (int square = 0; square < 64; square++)
        if (((square >> 3) + (square & 7)) % 2) emit_rect(kit_board_square(b, square), light_square);
    int scale = piece_scale(&g);
    for (int square = 0; square < 64; square++) board_piece(b, &g, square, scale);
}

/* A colour laid over the squares of a bit set (bit 0 = a1), under the pieces: a tinted
 * square's piece is drawn again on top. */
void kit_board_tint(const KitBoard *b, unsigned long long squares, Color c, float alpha)
{
    if (!b || !squares) return;
    Grid g = grid_of(b);
    int scale = piece_scale(&g);
    Color tint = kit_alpha(c, clamp01(alpha) * c.a / 255.0f);
    for (int square = 0; square < 64; square++) {
        if (!(squares >> square & 1)) continue;
        emit_rect(kit_board_square(b, square), tint);
        board_piece(b, &g, square, scale);
    }
}

/* A frame of the given thickness 2 px inside the square, under its piece. */
void kit_board_ring(const KitBoard *b, int square, Color c, float thick)
{
    if (!b || square < 0 || square > 63 || !(thick > 0)) return;
    Grid g = grid_of(b);
    Rectangle r = kit_board_square(b, square);
    emit_frame((Rectangle){ r.x + 2, r.y + 2, r.width - 4, r.height - 4 }, thick, c);
    board_piece(b, &g, square, piece_scale(&g));
}

/* A raw number in the middle of the square, mono, as large as the square allows (22 to 40 px). */
void kit_board_number(const KitBoard *b, int square, int value, Color c)
{
    if (!b || square < 0 || square > 63) return;
    Rectangle r = kit_board_square(b, square);
    char text[16];
    snprintf(text, sizeof text, "%d", value);
    float px = clampf(floorf(fminf(r.width, r.height) * 0.38f), KIT_NOTE, 40);
    float w = kit_measure(K.mono, text, px).x;
    if (w > r.width - 6) {
        kit_text_fit(K.mono, text, r.x + 3, r.y + (r.height - px) / 2, px, KIT_NOTE, r.width - 6, c);
        return;
    }
    kit_text(K.mono, text, r.x + (r.width - w) / 2, r.y + (r.height - px) / 2, px, c);
}

/* ---- arrows, lines and motion ---- */

static Vector2 add(Vector2 a, Vector2 b) { return (Vector2){ a.x + b.x, a.y + b.y }; }
static Vector2 sub(Vector2 a, Vector2 b) { return (Vector2){ a.x - b.x, a.y - b.y }; }
static Vector2 scale2(Vector2 a, float k) { return (Vector2){ a.x * k, a.y * k }; }
static float length2(Vector2 a) { return sqrtf(a.x * a.x + a.y * a.y); }

/* The shaft from a towards b, drawn to share k, and a head at its tip that grows with it. */
void kit_arrow(Vector2 a, Vector2 b, float thick, Color c, float k)
{
    k = clamp01(k);
    Vector2 d = sub(b, a);
    float len = length2(d);
    if (k <= 0 || len < 0.001f || !(thick > 0)) return;
    Vector2 u = scale2(d, 1 / len), n = { -u.y, u.x };
    float shown = len * k, head = fmaxf(thick * 3.2f, 14), half = fmaxf(thick * 1.9f, 7);
    if (head > shown) { half *= shown / head; head = shown; }
    Vector2 tip = add(a, scale2(u, shown)), base = sub(tip, scale2(u, head));
    if (shown - head > 0.5f) emit_line(a, base, thick, c);
    emit_triangle(tip, add(base, scale2(n, half)), sub(base, scale2(n, half)), c);
}

/* A stroke along a path, joint by joint: when the point after a joint is known, the segment
 * before it is drawn up to the joint's mitre (or bevel). Repeated points are dropped. */
typedef struct {
    float h;                    /* half the thickness */
    Color c;
    int count;                  /* points kept */
    Vector2 a, b;               /* the last two points kept, a before b */
    Vector2 a_left, a_right;    /* where the segment from a to b starts */
} Stroke;

static Vector2 unit_normal(Vector2 d)
{
    float l = length2(d);
    return (Vector2){ -d.y / l, d.x / l };
}

static void stroke_point(Stroke *s, Vector2 p)
{
    if (s->count > 0 && length2(sub(p, s->b)) < 0.001f) return;
    if (s->count < 2) {
        if (s->count == 1) {                            /* the first segment starts square */
            Vector2 n = unit_normal(sub(p, s->b));
            s->a = s->b;
            s->a_left = add(s->a, scale2(n, s->h));
            s->a_right = sub(s->a, scale2(n, s->h));
        }
        s->b = p;
        s->count++;
        return;
    }
    Vector2 n_in = unit_normal(sub(s->b, s->a)), n_out = unit_normal(sub(p, s->b));
    Vector2 sum = add(n_in, n_out);
    float sl = length2(sum), cosine = 0;
    Vector2 mitre = { 0, 0 };
    if (sl > 0.001f) {
        mitre = scale2(sum, 1 / sl);
        cosine = mitre.x * n_out.x + mitre.y * n_out.y;
    }
    if (cosine > 0.34f) {                               /* a mitre: the two segments share an edge */
        Vector2 left = add(s->b, scale2(mitre, s->h / cosine)), right = sub(s->b, scale2(mitre, s->h / cosine));
        emit_quad(s->a_left, s->a_right, right, left, s->c);
        s->a_left = left;
        s->a_right = right;
    } else {                                            /* a turn of more than 140 degrees: a bevel */
        emit_quad(s->a_left, s->a_right, sub(s->b, scale2(n_in, s->h)), add(s->b, scale2(n_in, s->h)), s->c);
        Vector2 d_in = sub(s->b, s->a), d_out = sub(p, s->b);
        float outer = d_in.x * d_out.y - d_in.y * d_out.x > 0 ? -1.0f : 1.0f;
        emit_triangle(s->b, add(s->b, scale2(n_in, s->h * outer)), add(s->b, scale2(n_out, s->h * outer)), s->c);
        s->a_left = add(s->b, scale2(n_out, s->h));
        s->a_right = sub(s->b, scale2(n_out, s->h));
    }
    s->a = s->b;
    s->b = p;
    s->count++;
}

static void stroke_end(Stroke *s)
{
    if (s->count < 2) return;
    Vector2 n = unit_normal(sub(s->b, s->a));          /* the last segment ends square */
    emit_quad(s->a_left, s->a_right, sub(s->b, scale2(n, s->h)), add(s->b, scale2(n, s->h)), s->c);
}

static float path_length(const Vector2 *p, int n)
{
    float total = 0;
    for (int i = 0; i + 1 < n; i++) total += length2(sub(p[i + 1], p[i]));
    return total;
}

/* A thick path with mitred joints, drawn to share k of its length. No quad covers another, so
 * a translucent line is even along its whole length. */
void kit_polyline(const Vector2 *p, int n, float thick, Color c, float k)
{
    if (!p || n < 2 || !(thick > 0) || c.a == 0) return;
    float total = path_length(p, n), want = total * clamp01(k), walked = 0;
    if (!(total > 0) || !(want > 0)) return;
    Stroke s = { .h = thick / 2, .c = c };
    stroke_point(&s, p[0]);
    for (int i = 0; i + 1 < n; i++) {
        float step = length2(sub(p[i + 1], p[i]));
        if (step > 0 && walked + step >= want) {        /* the path ends inside this segment */
            stroke_point(&s, add(p[i], scale2(sub(p[i + 1], p[i]), (want - walked) / step)));
            break;
        }
        walked += step;
        stroke_point(&s, p[i + 1]);
    }
    stroke_end(&s);
}

/* A dot at share u of the path's length, with a soft halo: the moving part of a signal. */
void kit_pulse(const Vector2 *p, int n, float u, float radius, Color c)
{
    if (!p || n < 1 || !(radius > 0) || c.a == 0) return;
    Vector2 at = p[0];
    float total = n > 1 ? path_length(p, n) : 0, want = total * clamp01(u), walked = 0;
    for (int i = 0; i + 1 < n && want > 0; i++) {
        float step = length2(sub(p[i + 1], p[i]));
        at = p[i + 1];
        if (step > 0 && walked + step >= want) {
            at = add(p[i], scale2(sub(p[i + 1], p[i]), (want - walked) / step));
            break;
        }
        walked += step;
    }
    float fade = c.a / 255.0f;
    emit_circle(at, radius * 2.3f, kit_alpha(c, 0.14f * fade));
    emit_circle(at, radius * 1.55f, kit_alpha(c, 0.3f * fade));
    emit_circle(at, radius, c);
}

/* ---- numbers: eight buffers in turn, so one line may use several ---- */

static char *next_buffer(void)
{
    static char buffers[8][48];
    static int at;
    at = (at + 1) % 8;
    return buffers[at];
}

const char *kit_count(double v)
{
    char *out = next_buffer();
    if (!isfinite(v)) { snprintf(out, 48, "-"); return out; }
    char digits[40];
    int n = snprintf(digits, sizeof digits, "%.0f", fabs(v)), o = 0;
    if (n < 0 || n >= (int)sizeof digits) { snprintf(out, 48, "-"); return out; }  /* not a count */
    if (v <= -0.5) out[o++] = '-';
    for (int i = 0; i < n && o < 46; i++) {
        if (i && (n - i) % 3 == 0) out[o++] = ',';
        out[o++] = digits[i];
    }
    out[o] = 0;
    return out;
}

const char *kit_si(double v, const char *unit)
{
    static const char *const prefix[] = { "p", "n", "u", "m", "", "k", "M", "G", "T" };
    char *out = next_buffer();
    if (!unit) unit = "";
    if (!isfinite(v)) { snprintf(out, 48, "- %s", unit); return out; }
    if (v == 0) { snprintf(out, 48, "0 %s", unit); return out; }
    int p = 4;                                   /* index of "" */
    double a = fabs(v);
    while (a >= 999.5 && p < 8) { a /= 1000; v /= 1000; p++; }
    while (a < 0.9995 && p > 0) { a *= 1000; v *= 1000; p--; }
    int decimals = a >= 99.95 ? 0 : a >= 9.995 ? 1 : 2;
    if (snprintf(out, 48, "%.*f %s%s", decimals, v, prefix[p], unit) >= 48) out[47] = 0;
    return out;
}

const char *kit_clock(double seconds)
{
    char *out = next_buffer();
    long s = isfinite(seconds) && seconds > 0 ? (long)floor(seconds + 1e-6) : 0;
    snprintf(out, 48, "%ld:%02ld", s / 60, s % 60);
    return out;
}

/* ---- time and colour ---- */

float kit_seg(double t, double start, double length)
{
    if (!(length > 0)) return t >= start ? 1.0f : 0.0f;
    return clamp01((float)((t - start) / length));
}

float kit_ease(float k)
{
    k = clamp01(k);
    return k * k * k * (k * (k * 6 - 15) + 10);
}

float kit_ease_out(float k)
{
    k = clamp01(k);
    return 1 - (1 - k) * (1 - k) * (1 - k);
}

Color kit_alpha(Color c, float a)
{
    c.a = (unsigned char)(255 * clamp01(a) + 0.5f);
    return c;
}

Color kit_mix(Color a, Color b, float k)
{
    k = clamp01(k);
    return (Color){ (unsigned char)(a.r + (b.r - a.r) * k + 0.5f), (unsigned char)(a.g + (b.g - a.g) * k + 0.5f),
                    (unsigned char)(a.b + (b.b - a.b) * k + 0.5f), (unsigned char)(a.a + (b.a - a.a) * k + 0.5f) };
}

/* ---- what has been drawn (talk_kit_stats.h) ---- */

void kit_stats_reset(void)
{
    stats = (KitStats){ 0 };
}

KitStats kit_stats(void)
{
    return stats;
}

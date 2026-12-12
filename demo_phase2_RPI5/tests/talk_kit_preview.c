/*
 * talk_kit_preview.c - the drawing kit's test and its pictures (make check_talk_kit), in a
 * hidden window. It draws the kit_sheet page (every piece of talk_kit.h) the way the talk's
 * loop draws a page: into a 1600 x 1200 canvas cleared to the show's background, inside
 * kit_begin(0, 96). The same source is built twice, against the Pi 5 project's raylib
 * (OpenGL 3.3) and against the Pi 3B+ project's (OpenGL 2.1), and make compares the two.
 *
 * It checks: the canvas alpha stays 255 at twenty points under translucent kit drawing (and
 * everywhere on the sheet), where raylib's own blend would lower it; kit_flatten turns
 * (133,138,143, alpha 191) into (100,103,107, alpha 255) within 1; kit_measure(mono,
 * "NEW GAME", 22.08).x is 80.8 within 0.5; kit_board_square puts a1 bottom left for White
 * and top right with black_at_bottom, and its squares tile the board; the pieces from the
 * kit's atlas are draw_piece_scaled's own pixels; blocks inside blocks add their origins on
 * both paths; the sheet drawn twice is byte-identical, and the same through fast_lines (the
 * Pi 3B+'s path) as through raylib's calls; the number formats, fitting and wrapping; the
 * sheet's primitive count and draw time.
 *   talk_kit_preview [--captures DIR] [--expect-same PNG] [--page PNG]
 * --captures saves kit_sheet.png (the held sheet), a series of the build-up and a gallery
 * (the loop's page-sized "not available" card, the warm-up over a scene, a 1024 x 768 card
 * as a companion draws it); --expect-same compares the held sheet with another build's PNG,
 * byte for byte; --page compares the page band (canvas rows 96 to 1125) of a capture made
 * by phase2_primary.
 */
#include "../visual_lab/talk/talk_kit.h"
#include "../visual_lab/talk/talk_kit_stats.h"
#include "../visual_lab/talk/talk_page.h"
#include "../visual_lab/talk/talk_text.h"
#include "../visual_lab/quality.h"
#include "../pieces.h"
#include "rlgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const TalkPage page_kit_sheet;

enum { W = 1600, H = 1200, PAGE_Y = 96, PAGE_H = 1030 };

static int failures, checks;

static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) { failures++; fprintf(stderr, "FAIL: %s\n", what); }
}

/* The fonts as main.c loads them (load_font): LAB_FONT_BODY first for the body face. */
static Font load_font(bool code)
{
    const char *body_env = getenv("LAB_FONT_BODY");
    const char *paths_code[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", "/System/Library/Fonts/Monaco.ttf",
                                 "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", NULL };
    const char *paths_text[] = { body_env && *body_env ? body_env : "", "/System/Library/Fonts/Supplemental/Arial.ttf",
                                 "visual_lab/assets/fonts/LiberationSans-Regular.ttf",
                                 "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
                                 "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", NULL };
    const char **paths = code ? paths_code : paths_text;
    for (int i = 0; paths[i]; i++) {
        if (!*paths[i] || !FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], 48, NULL, 0);
        if (f.glyphCount > 0) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            printf("Font (%s): %s\n", code ? "code" : "body", paths[i]);
            return f;
        }
    }
    return GetFontDefault();
}

/* The canvas's pixels, top row first. The caller frees them with UnloadImageColors. */
static Color *pixels_of(RenderTexture2D target)
{
    Image im = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&im);                             /* a render texture reads back bottom row first */
    Color *p = LoadImageColors(im);
    UnloadImage(im);
    return p;
}

static Color pixel_at(RenderTexture2D target, int x, int y)
{
    Color *p = pixels_of(target);
    Color c = p ? p[(size_t)y * (size_t)target.texture.width + (size_t)x] : (Color){ 0 };
    if (p) UnloadImageColors(p);
    return c;
}

static bool save_png(const Color *pixels, int w, int h, const char *path)
{
    size_t bytes = (size_t)w * (size_t)h * sizeof(Color);
    void *copy = malloc(bytes);
    if (!copy) return false;
    memcpy(copy, pixels, bytes);
    Image im = { .data = copy, .width = w, .height = h, .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    bool ok = ExportImage(im, path);
    UnloadImage(im);
    if (ok) printf("  %s\n", path);
    return ok;
}

/* The sheet as the loop draws a page slide: background, kit_begin(0, 96), the page, kit_end. */
static double draw_ms;
static void draw_sheet(RenderTexture2D canvas, double t)
{
    static const TalkSlide slide = { .id = "kit_sheet", .section = 6, .title = "Kit test sheet", .kind = TALK_PAGE, .flags = TALK_OFF };
    static const TalkData data = { 0 };
    TalkPageContext ctx = { .t = t, .idle = t, .dt = 1.0 / 70, .held = t >= page_kit_sheet.length, .w = W, .h = PAGE_H,
                            .safe = { 0, 0, W, PAGE_H }, .mouse = { -10000, -10000 }, .slide = &slide, .data = &data,
                            .preview = true };
    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    kit_begin(0, PAGE_Y);
    double start = GetTime();
    page_kit_sheet.draw(&ctx);
    draw_ms = (GetTime() - start) * 1000;
    kit_end();
    EndTextureMode();
}

static size_t differing(const Color *a, const Color *b, size_t count)
{
    size_t n = 0;
    for (size_t i = 0; i < count; i++) n += memcmp(&a[i], &b[i], sizeof(Color)) != 0;
    return n;
}

/* Twenty translucent kit pieces in the canvas's top band (the page never draws there): with
 * the kit's blend the alpha stays 255; drawn the same way under raylib's own blend it drops. */
static void translucent_probes(void)
{
    const TalkKit *k = kit();
    Color colours[5] = { k->mint, k->gold, k->cyan, k->alarm, k->ink };
    for (int i = 0; i < 20; i++) {
        float x = 20 + i * 78.0f, a = 0.15f + 0.04f * i;
        Color c = kit_alpha(colours[i % 5], a);
        switch (i % 4) {
        case 0: { KitBoard b = { .rect = { x, 20, 64, 64 }, .numbers_only = true };
                  kit_board_tint(&b, ~0ull, c, 1); break; }
        case 1: { Vector2 p[2] = { { x + 32, 52 }, { x + 33, 52 } }; kit_pulse(p, 2, 0, 12, c); break; }
        case 2: kit_chip((Rectangle){ x, 30, 64, 44 }, "", c, true); break;
        default: { Vector2 p[3] = { { x, 30 }, { x + 32, 74 }, { x + 64, 30 } }; kit_polyline(p, 3, 18, c, 1); break; }
        }
    }
}

/* a point each probe covers: the middle of the tint, the pulse, the chip; on the polyline's first leg */
static int probe_x(int i) { return 20 + i * 78 + (i % 4 == 3 ? 16 : 32); }
static int probe_y(int i) { (void)i; return 52; }

static void test_alpha(RenderTexture2D canvas)
{
    /* the control: raylib's own blend lowers the canvas alpha under the same pieces */
    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    translucent_probes();
    EndTextureMode();
    Color *before = pixels_of(canvas);
    int lowered = 0;
    for (int i = 0; i < 20; i++) lowered += before[probe_y(i) * W + probe_x(i)].a < 255;
    UnloadImageColors(before);
    printf("Alpha: raylib's own blend leaves %d of the 20 probe points below 255\n", lowered);
    check(lowered >= 15, "the control: raylib's blend should lower the alpha at the probe points");

    /* the kit: the sheet and the probes inside kit_begin(0, 96), alpha 255 everywhere */
    draw_sheet(canvas, page_kit_sheet.length);
    BeginTextureMode(canvas);
    kit_begin(0, 0);
    translucent_probes();
    kit_end();
    EndTextureMode();
    Color *after = pixels_of(canvas);
    int kept = 0;
    size_t below = 0;
    for (int i = 0; i < 20; i++) kept += after[probe_y(i) * W + probe_x(i)].a == 255;
    for (size_t i = 0; i < (size_t)W * H; i++) below += after[i].a != 255;
    UnloadImageColors(after);
    printf("Alpha: the kit keeps %d of the 20 probe points at 255; %zu of the canvas's %d pixels are not 255\n", kept, below, W * H);
    check(kept == 20, "alpha 255 at the twenty points under translucent kit drawing");
    check(below == 0, "alpha 255 over the whole sheet");
}

static bool near(Color c, int r, int g, int b, int a)
{
    return abs(c.r - r) <= 1 && abs(c.g - g) <= 1 && abs(c.b - b) <= 1 && abs(c.a - a) <= 1;
}

static void test_flatten(RenderTexture2D target)
{
    for (int inside = 0; inside < 2; inside++) {
        BeginTextureMode(target);
        ClearBackground((Color){ 10, 20, 30, 255 });
        DrawRectangle(0, 0, 64, 64, (Color){ 255, 255, 255, 128 });   /* raylib's blend: alpha drops to 191 */
        EndTextureMode();
        Color before = pixel_at(target, 8, 8);
        BeginTextureMode(target);
        if (inside) kit_begin(0, 0);
        kit_flatten((Rectangle){ 0, 0, 64, 64 });
        if (inside) kit_end();
        EndTextureMode();
        Color after = pixel_at(target, 8, 8), outside = pixel_at(target, 100, 100);
        printf("Flatten (%s a kit block): (%d,%d,%d, alpha %d) -> (%d,%d,%d, alpha %d)\n", inside ? "inside" : "outside", before.r,
               before.g, before.b, before.a, after.r, after.g, after.b, after.a);
        check(near(before, 133, 138, 143, 191), "the flatten fixture is (133,138,143, alpha 191)");
        check(near(after, 100, 103, 107, 255), "kit_flatten turns it into (100,103,107, alpha 255) within 1");
        check(near(outside, 10, 20, 30, 255), "kit_flatten leaves the rest alone");
    }
}

static void test_measure(void)
{
    float w = kit_measure(kit()->mono, "NEW GAME", 22.08f).x;
    printf("Measure: mono \"NEW GAME\" at 22.08 px is %.2f px wide (spine.md V9: 80.8)\n", w);
    check(fabsf(w - 80.8f) <= 0.5f, "kit_measure(mono, \"NEW GAME\", 22.08).x is 80.8 within 0.5");
    check(kit_measure(kit()->body, "", 30).x == 0, "an empty text measures 0");
    Vector2 two = kit_measure(kit()->body, "a\nbb", 30);
    check(two.y == 30 + 30 + 2 && two.x == kit_measure(kit()->body, "bb", 30).x, "two lines measure as raylib's: px + (px + 2)");
}

static void test_board_geometry(void)
{
    KitBoard b = { .rect = { 100, 200, 400, 400 } };
    Rectangle a1 = kit_board_square(&b, 0), h8 = kit_board_square(&b, 63), h1 = kit_board_square(&b, 7);
    check(a1.x == 100 && a1.y == 550 && a1.width == 50 && a1.height == 50, "White at the bottom: a1 bottom left");
    check(h8.x == 450 && h8.y == 200, "White at the bottom: h8 top right");
    check(h1.x == 450 && h1.y == 550, "White at the bottom: h1 bottom right");
    b.black_at_bottom = true;
    a1 = kit_board_square(&b, 0);
    h8 = kit_board_square(&b, 63);
    check(a1.x == 450 && a1.y == 200, "black_at_bottom: a1 top right");
    check(h8.x == 100 && h8.y == 550, "black_at_bottom: h8 bottom left");
    /* a board of an odd size: the squares cover it with whole pixels, no gap, no overlap */
    KitBoard odd = { .rect = { 10.3f, 20.6f, 301.0f, 297.5f } };
    static unsigned char cover[400][400];
    memset(cover, 0, sizeof cover);
    bool whole = true;
    for (int sq = 0; sq < 64; sq++) {
        Rectangle r = kit_board_square(&odd, sq);
        whole = whole && r.x == floorf(r.x) && r.y == floorf(r.y) && r.width == floorf(r.width) && r.height == floorf(r.height);
        for (int y = (int)r.y; y < (int)(r.y + r.height); y++)
            for (int x = (int)r.x; x < (int)(r.x + r.width); x++) cover[y][x]++;
    }
    int once = 0, other = 0;
    for (int y = 21; y < 318; y++)
        for (int x = 10; x < 311; x++) {
            if (cover[y][x] == 1) once++;
            else other++;
        }
    check(whole, "board squares have whole-pixel edges");
    check(once == 301 * 297 && other == 0, "the 64 squares tile the board once");
    check(kit_board_square(&odd, -1).width == 0 && kit_board_square(&odd, 64).width == 0, "a square off the board is empty");
}

/* The kit's atlas against pieces.c itself, at 76 px squares (scale 5, engine.md) and 105 px
 * squares (scale 6, the play screen). */
static void test_pieces(RenderTexture2D canvas)
{
    static const char start[65] = "RNBQKBNR" "PPPPPPPP" "        " "        " "        " "        " "pppppppp" "rnbqkbnr";
    static const struct { float square; int scale; } sizes[2] = { { 76, 5 }, { 105, 6 } };
    for (int s = 0; s < 2; s++) {
        float sq = sizes[s].square;
        KitBoard b = { .rect = { 40, 40, 8 * sq, 8 * sq }, .cells = start };
        BeginTextureMode(canvas);
        ClearBackground(kit()->bg);
        kit_begin(0, 0);
        kit_board(&b);
        kit_end();
        EndTextureMode();
        Color *atlas = pixels_of(canvas);
        KitBoard plain = b;
        plain.numbers_only = true;
        BeginTextureMode(canvas);
        ClearBackground(kit()->bg);
        kit_begin(0, 0);
        kit_board(&plain);
        for (int i = 0; i < 64; i++) {
            Rectangle r = kit_board_square(&b, i);
            const char *types = " PNBRQK", *found = start[i] != ' ' ? strchr(types, start[i] & ~32) : NULL;
            if (!found) continue;
            unsigned char piece = (unsigned char)((found - types) | (start[i] >= 'a' ? 8 : 0));
            draw_piece_scaled(piece, (int)r.x, (int)r.y, (int)r.width, sizes[s].scale);
        }
        kit_end();
        EndTextureMode();
        Color *direct = pixels_of(canvas);
        size_t diff = differing(atlas, direct, (size_t)W * H);
        printf("Pieces: %g px squares, the atlas against draw_piece_scaled at scale %d: %zu pixels differ\n", sq, sizes[s].scale, diff);
        check(diff == 0, "the atlas's pieces are draw_piece_scaled's pixels");
        UnloadImageColors(atlas);
        UnloadImageColors(direct);
    }
    /* numbers_only draws no pieces: the same as a board without cells */
    KitBoard with = { .rect = { 40, 40, 480, 480 }, .cells = start, .numbers_only = true }, without = with;
    without.cells = NULL;
    Color *pictures[2];
    for (int i = 0; i < 2; i++) {
        BeginTextureMode(canvas);
        ClearBackground(kit()->bg);
        kit_begin(0, 0);
        kit_board(i ? &without : &with);
        kit_end();
        EndTextureMode();
        pictures[i] = pixels_of(canvas);
    }
    check(differing(pictures[0], pictures[1], (size_t)W * H) == 0, "numbers_only draws no pieces");
    UnloadImageColors(pictures[0]);
    UnloadImageColors(pictures[1]);
}

/* kit_begin inside kit_begin: the origins add up, on raylib's path (the matrix) and on the
 * fast_lines path (the kit adds the origin itself), and an unmatched kit_end changes nothing. */
static void test_nesting(RenderTexture2D canvas)
{
    Color *pictures[2] = { NULL, NULL };
    for (int fast = 0; fast < 2; fast++) {
        if (fast) lab_quality_toggle_original();
        BeginTextureMode(canvas);
        ClearBackground(BLACK);
        kit_begin(0, PAGE_Y);
        kit_begin(100, 50);
        kit_chip((Rectangle){ 10, 10, 40, 30 }, "", kit()->gold, true);
        kit_end();
        Vector2 p[2] = { { 10, 10 }, { 60, 10 } };
        kit_polyline(p, 2, 4, kit()->mint, 1);
        kit_end();
        kit_end();                                      /* one too many: ignored */
        EndTextureMode();
        if (fast) lab_quality_toggle_original();
        pictures[fast] = pixels_of(canvas);
    }
    Color chip = pictures[0][(PAGE_Y + 50 + 25) * W + 100 + 30], line = pictures[0][(PAGE_Y + 10) * W + 35];
    Color outside = pictures[0][(PAGE_Y + 25) * W + 30];
    check(chip.r > 0 && line.g > 200 && outside.r == 0 && outside.g == 0, "nested blocks: the origins add up");
    check(differing(pictures[0], pictures[1], (size_t)W * H) == 0, "nested blocks: the same through fast_lines");
    UnloadImageColors(pictures[0]);
    UnloadImageColors(pictures[1]);
}

static void test_formats(void)
{
    check(!strcmp(kit_count(1234567), "1,234,567"), "kit_count 1,234,567");
    check(!strcmp(kit_count(-1234), "-1,234"), "kit_count -1,234");
    check(!strcmp(kit_count(999), "999"), "kit_count 999");
    check(!strcmp(kit_si(34.2e-9, "s"), "34.2 ns"), "kit_si 34.2 ns");
    check(!strcmp(kit_si(1.21e6, "/s"), "1.21 M/s"), "kit_si 1.21 M/s");
    check(!strcmp(kit_si(1.0 / 70, "s"), "14.3 ms"), "kit_si 14.3 ms");
    check(!strcmp(kit_si(0, "s"), "0 s"), "kit_si 0 s");
    check(!strcmp(kit_clock(222), "3:42"), "kit_clock 3:42");
    check(!strcmp(kit_clock(480), "8:00"), "kit_clock 8:00");
    const char *a = kit_count(1), *b = kit_count(2);
    check(strcmp(a, b) != 0, "the returned strings rotate: two in one line stay apart");
    check(kit_ease(0) == 0 && kit_ease(1) == 1 && fabsf(kit_ease(0.5f) - 0.5f) < 1e-6f, "kit_ease: 0, 0.5, 1");
    check(fabsf(kit_ease_out(0.5f) - 0.875f) < 1e-6f, "kit_ease_out(0.5) = 0.875");
    check(kit_seg(1, 2, 2) == 0 && kit_seg(3, 2, 2) == 0.5f && kit_seg(9, 2, 2) == 1 && kit_seg(2, 2, 0) == 1, "kit_seg");
    check(kit_alpha(kit()->mint, NAN).a == 0 && kit_alpha(kit()->mint, 2).a == 255, "kit_alpha clamps");
    Color m = kit_mix((Color){ 0, 0, 0, 255 }, (Color){ 200, 100, 50, 255 }, 0.5f);
    check(m.r == 100 && m.g == 50 && m.b == 25 && m.a == 255, "kit_mix halfway");
}

/* kit_text_fit and kit_paragraph stay inside their boxes. */
static void test_fitting(RenderTexture2D canvas)
{
    const TalkKit *k = kit();
    BeginTextureMode(canvas);
    kit_begin(0, 0);
    const char *title = "Chessboard control board";
    float used = kit_text_fit(k->body, title, 0, 0, 40, 22, 300, k->ink);
    check(used < 40 && used >= 22 && kit_measure(k->body, title, used).x <= 300, "kit_text_fit shrinks to fit");
    float same = kit_text_fit(k->body, title, 0, 0, 40, 40, 300, k->ink);
    check(same == 40, "kit_text_fit keeps the smallest size and shortens the text instead");
    check(kit_text_fit(k->body, "AB", 0, 0, 40, 22, 300, k->ink) == 40, "kit_text_fit leaves a fitting text alone");
    float below = kit_paragraph(k->body, "one two three four five six seven eight nine ten", (Rectangle){ 0, 100, 200, 0 }, 30, k->ink);
    check(below > 100 + 2 * 39 - 0.01f, "kit_paragraph wraps a long line into three or more");
    float held = kit_paragraph(k->body, "one two three four five six seven eight nine ten", (Rectangle){ 0, 100, 200, 70 }, 30, k->ink);
    check(held <= 100 + 2 * 39 + 0.01f, "kit_paragraph stops at the box's height");
    kit_end();
    EndTextureMode();
}

/* Saves the canvas (w x h from the top left) as DIR/NAME. */
static void save_canvas(RenderTexture2D target, const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    Color *p = pixels_of(target);
    check(p && save_png(p, target.texture.width, target.texture.height, path), "a gallery picture saved");
    if (p) UnloadImageColors(p);
}

/* The second display's own layout at 1024 x 768, as a companion draws it: kit_begin(0, 0). */
static void second_display_card(void)
{
    const TalkKit *k = kit();
    static const char start[65] = "RNBQKBNR" "PPPPPPPP" "        " "        " "        " "        " "pppppppp" "rnbqkbnr";
    kit_label("ECE453 / THE KIT ON THE SECOND DISPLAY", 20, 20, k->mint);
    kit_rule(20, 1004, 60, k->rule);
    KitBoard b = { .rect = { 56, 92, 480, 480 }, .cells = start, .black_at_bottom = true };
    kit_board(&b);
    for (int i = 0; i < 8; i++) {
        char file[2] = { (char)('h' - i), 0 }, rank[2] = { (char)('1' + i), 0 };
        Rectangle sq = kit_board_square(&b, 7 - i);
        kit_text_centered(k->mono, file, sq.x + sq.width / 2, b.rect.y + b.rect.height + 6, KIT_NOTE, k->muted);
        sq = kit_board_square(&b, i * 8);
        kit_text_right(k->mono, rank, b.rect.x - 12, sq.y + (sq.height - KIT_NOTE) / 2, KIT_NOTE, k->muted);
    }
    kit_board_tint(&b, (1ull << 42) | (1ull << 40), k->mint, 0.32f);   /* the knight on b8: a6, c6 */
    kit_board_ring(&b, 57, k->gold, 3);
    Rectangle b8 = kit_board_square(&b, 57), c6 = kit_board_square(&b, 42);
    kit_arrow((Vector2){ b8.x + b8.width / 2, b8.y + b8.height / 2 }, (Vector2){ c6.x + c6.width / 2, c6.y + c6.height / 2 }, 6,
              kit_alpha(k->cyan, 0.9f), 1);
    kit_label("BLACK AT THE BOTTOM: a1 TOP RIGHT", 56, 612, k->muted);
    float x = 576;
    kit_panel_titled((Rectangle){ x, 92, 424, 220 }, "kit_panel_titled");
    kit_chip((Rectangle){ x + 20, 160, 120, 44 }, "PLAYER", k->mint, true);
    kit_chip((Rectangle){ x + 152, 160, 120, 44 }, "SLIDE", k->gold, false);
    kit_keycap(x + 20, 216, "SPACE");
    kit_keycap(x + 130, 216, "T");
    kit_text(k->body, "the body face at 30 px", x + 20, 272, KIT_BODY, k->ink);
    kit_missing((Rectangle){ x, 336, 424, 92 }, "the stored search", "make talk_session");
    kit_warming((Rectangle){ x, 444, 424, 72 }, "CONNECTING", 0.4);
    kit_text(k->mono, kit_count(1024.0 * 768.0), x, 540, KIT_BODY, k->gold);
    kit_label("PIXELS ON THE SECOND CRT", x, 578, k->muted);
}

/* Pictures of the pieces where other lanes use them: the loop's "not available" card over a
 * whole page, the video's warm-up, a strip, and the second display's 1024 x 768 layout drawn
 * on the Pi 3B+'s path (fast_lines on), checked against raylib's own calls. */
static void gallery(RenderTexture2D canvas, const char *dir)
{
    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    kit_begin(0, PAGE_Y);
    kit_missing((Rectangle){ 64, 64, W - 128, PAGE_H - 128 }, "Matching the antenna", "lane rf-smith");
    kit_end();
    EndTextureMode();
    save_canvas(canvas, dir, "gallery_missing_page.png");

    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    kit_begin(0, PAGE_Y);
    kit_warming((Rectangle){ 0, 0, W, PAGE_H }, "STARTING THE VIDEO", 0.5);
    kit_missing((Rectangle){ 120, 820, 900, 96 }, "NO EXAMPLE IN THIS SEARCH", "lane bot-cuts-b");
    kit_end();
    EndTextureMode();
    save_canvas(canvas, dir, "gallery_warming_strip.png");

    RenderTexture2D second = LoadRenderTexture(1024, 768);
    if (!IsRenderTextureValid(second)) { check(false, "a 1024 x 768 target"); return; }
    Color *pictures[2] = { NULL, NULL };
    for (int fast = 0; fast < 2; fast++) {
        if (fast) lab_quality_toggle_original();       /* the Pi 3B+'s path */
        BeginTextureMode(second);
        ClearBackground(kit()->bg);
        kit_begin(0, 0);
        second_display_card();
        kit_end();
        EndTextureMode();
        if (fast) lab_quality_toggle_original();
        pictures[fast] = pixels_of(second);
    }
    size_t diff = pictures[0] && pictures[1] ? differing(pictures[0], pictures[1], 1024 * 768) : 1024 * 768;
    printf("Second display card: fast_lines against raylib's own calls: %zu pixels differ\n", diff);
    check(diff == 0, "the second display's card is the same through fast_lines");
    save_canvas(second, dir, "gallery_second_1024.png");
    for (int i = 0; i < 2; i++) if (pictures[i]) UnloadImageColors(pictures[i]);
    UnloadRenderTexture(second);
}

int main(int argc, char **argv)
{
    const char *captures = NULL, *expect = NULL, *page = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--captures") && i + 1 < argc) captures = argv[++i];
        else if (!strcmp(argv[i], "--expect-same") && i + 1 < argc) expect = argv[++i];
        else if (!strcmp(argv[i], "--page") && i + 1 < argc) page = argv[++i];
    }
    /* the knob of the Pi 3B+'s drawing path, on; its original (off) is the Pi 5's. No settings file. */
    setenv("LAB_QUALITY_FILE", "/nonexistent", 1);
    setenv("LAB_QUALITY", "secondary.fast_lines=1", 1);
    unsetenv("LAB_QUALITY_PRESET");
    lab_quality_toggle_original();                      /* start on the Pi 5's path: raylib's own calls */
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED);
    InitWindow(32, 32, "Talk kit test (hidden)");
    if (!IsWindowReady()) { fputs("FAIL: no hidden OpenGL context\n", stderr); return 1; }
    printf("OpenGL: %s (rlgl version %d)\n", rlGetVersion() == RL_OPENGL_21 ? "2.1" : rlGetVersion() == RL_OPENGL_33 ? "3.3" : "other",
           rlGetVersion());
    RenderTexture2D canvas = LoadRenderTexture(W, H);
    if (!IsRenderTextureValid(canvas)) { fputs("FAIL: no canvas\n", stderr); CloseWindow(); return 1; }
    talk_text_load(NULL, NULL);
    Font body = load_font(false), mono = load_font(true);
    talk_kit_init(body, mono);
    check(kit()->head.texture.id != body.texture.id && kit()->head.baseSize == 96, "the head face is loaded at 96 px");
    if (page_kit_sheet.load) check(page_kit_sheet.load(), "the sheet loads");

    test_measure();
    test_board_geometry();
    test_formats();
    test_flatten(canvas);
    test_fitting(canvas);
    test_pieces(canvas);
    test_nesting(canvas);
    test_alpha(canvas);

    /* the held sheet: twice the same; the same through fast_lines; its cost */
    double held = page_kit_sheet.length;
    if (page_kit_sheet.enter) page_kit_sheet.enter(NULL);
    draw_sheet(canvas, held);                           /* prints the counts once (preview) */
    KitStats stats = kit_stats();
    Color *one = pixels_of(canvas);
    draw_sheet(canvas, held);
    Color *two = pixels_of(canvas);
    check(differing(one, two, (size_t)W * H) == 0, "the sheet drawn twice is byte-identical");
    lab_quality_toggle_original();                      /* the Pi 3B+'s path */
    bool fast = lab_quality("secondary.fast_lines", 0) > 0.5f;
    draw_sheet(canvas, held);
    Color *through_fast = pixels_of(canvas);
    lab_quality_toggle_original();
    size_t fast_diff = differing(one, through_fast, (size_t)W * H);
    printf("Sheet: fast_lines %s against raylib's own calls: %zu pixels differ\n", fast ? "on" : "(not on)", fast_diff);
    check(fast, "the fast_lines path is exercised");
    check(fast_diff == 0, "the sheet is the same through fast_lines");
    printf("Sheet: %u primitives (quads), %u glyphs in %u texts, %u flattens (spine.md 2.7.3: under 4,000)\n", stats.quads,
           stats.glyphs, stats.texts, stats.flattens);
    check(stats.quads > 0 && stats.quads < 4000, "the sheet is under 4,000 primitives");
    double total = 0, worst = 0;
    for (int i = 0; i < 40; i++) {
        draw_sheet(canvas, held);
        total += draw_ms;
        worst = fmax(worst, draw_ms);
    }
    double load[3] = { 0 };
    getloadavg(load, 3);
    printf("Sheet: draw call %.3f ms on average, %.3f ms at worst, over 40 frames (render-thread CPU on this Mac; load average %.2f)\n",
           total / 40, worst, load[0]);
    check(total / 40 < 15.0, "the sheet's draw call is under 15 ms on this Mac (ten times the page aim of 1.5 ms)");

    if (expect) {
        Image other = LoadImage(expect);
        Color *theirs = other.data ? LoadImageColors(other) : NULL;
        bool same_size = other.width == W && other.height == H;
        size_t diff = theirs && same_size ? differing(one, theirs, (size_t)W * H) : (size_t)W * H;
        printf("Sheet against %s: %zu pixels differ\n", expect, diff);
        check(diff == 0, "the sheet is the same picture as the other build's");
        if (theirs) UnloadImageColors(theirs);
        UnloadImage(other);
    }
    if (page) {
        Image shot = LoadImage(page);
        Color *theirs = shot.data ? LoadImageColors(shot) : NULL;
        bool same_size = shot.width == W && shot.height == H;
        size_t diff = theirs && same_size ? differing(one + (size_t)PAGE_Y * W, theirs + (size_t)PAGE_Y * W, (size_t)PAGE_H * W)
                                          : (size_t)PAGE_H * W;
        printf("Page band (rows %d to %d) against %s: %zu pixels differ\n", PAGE_Y, PAGE_Y + PAGE_H - 1, page, diff);
        check(diff == 0, "the program's page shows the same sheet");
        if (theirs) UnloadImageColors(theirs);
        UnloadImage(shot);
    }
    if (captures) {
        gallery(canvas, captures);
        char path[1024];
        snprintf(path, sizeof path, "%s/kit_sheet.png", captures);
        check(save_png(one, W, H, path), "kit_sheet.png saved");
        static const double series[] = { 0, 0.5, 1.0, 1.5, 2.0, 2.6, 3.0 };
        for (size_t i = 0; i < sizeof series / sizeof *series; i++) {
            draw_sheet(canvas, series[i]);
            Color *p = pixels_of(canvas);
            snprintf(path, sizeof path, "%s/kit_sheet_t%05.1f.png", captures, series[i]);
            check(save_png(p, W, H, path), "a build-up picture saved");
            UnloadImageColors(p);
        }
    }
    UnloadImageColors(one);
    UnloadImageColors(two);
    UnloadImageColors(through_fast);
    UnloadRenderTexture(canvas);
    CloseWindow();
    printf("%s: %d checks, %d failed\n", failures ? "TALK KIT FAILED" : "TALK KIT OK", checks, failures);
    return failures ? 1 : 0;
}

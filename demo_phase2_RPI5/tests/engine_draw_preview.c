/*
 * engine_draw_preview.c - make check_engine_draw: the drawing pieces the engine pages share
 * (visual_lab/talk/pages/engine_draw.c), in a hidden window (CHECKS_MAC, this Mac only).
 *
 * It checks that the digit face at 168 px holds every character a big number uses ("0-9 , . x"),
 * that the code strip of the slide engine_vectors (chess.c lines 741, 747, 759, 760, 762, read from
 * the file and stripped of their common indent) shows every line whole at 22 px inside the strip,
 * and that the origin line carries the gold NOT THIS COMPUTER tag for another machine's results
 * file and not for this machine's. It draws one sheet of all of it, as the loop draws a page
 * (kit_begin at the page's origin), and with --captures DIR saves it as DIR/engine_draw_sheet.png.
 * Run from demo_phase2_RPI5.
 */
#include "raylib.h"
#include "../visual_lab/talk/talk_kit.h"
#include "../visual_lab/talk/engine_results.h"
#include "../visual_lab/talk/engine_story.h"
#include "../visual_lab/talk/pages/engine_draw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define W 1600
#define H 1200
#define PAGE_Y 96

static int checks, failures;

static void check(bool ok, const char *what)
{
    checks++;
    if (!ok) { failures++; fprintf(stderr, "FAIL: %s\n", what); }
}

/* The fonts as main.c loads them (load_font): LAB_FONT_BODY first for the body face. */
static Font load_font(bool code)
{
    const char *body_env = getenv("LAB_FONT_BODY");
    const char *paths_code[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", "/System/Library/Fonts/Monaco.ttf", NULL };
    const char *paths_text[] = { body_env && *body_env ? body_env : "", "/System/Library/Fonts/Supplemental/Arial.ttf",
                                 "visual_lab/assets/fonts/LiberationSans-Regular.ttf", NULL };
    const char **paths = code ? paths_code : paths_text;
    for (int i = 0; paths[i]; i++) {
        if (!*paths[i] || !FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], 48, NULL, 0);
        if (f.glyphCount > 0) { SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR); return f; }
    }
    return GetFontDefault();
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

int main(int argc, char **argv)
{
    const char *captures = argc > 2 && !strcmp(argv[1], "--captures") ? argv[2] : NULL;
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(320, 240, "engine_draw_preview");
    talk_kit_init(load_font(false), load_font(true));
    const TalkKit *k = kit();
    check(engine_draw_load(), "the digit face loads (visual_lab/assets/fonts/JetBrainsMono-Regular.ttf)");

    /* 1. the digit face: every character of a big number has its own glyph, and 168 px is wider than 44 px */
    const char *needed = "0123456789,.x";
    for (const char *c = needed; *c; c++) {
        char one[2] = { *c, 0 };
        check(engine_draw_digits_width(one, 168) > engine_draw_digits_width(one, 44) * 3, "a digit glyph scales to 168 px");
    }
    check(engine_draw_digits_width("2,700,000", 168) < 960, "2,700,000 at 168 px fits the left half of the page");

    /* 2. the code strip: every line whole inside {32, 850, 1536, 174} */
    static const int lines[] = { 741, 747, 759, 760, 762 };
    EngineCodeLine code[5];
    check(engine_excerpt("chess.c", lines, NULL, 5, code) == 5, "chess.c's lines 741-762 read");
    Rectangle strip = { 32, 850, 1536, 174 };
    float widest = 0;
    for (int i = 0; i < 5; i++) {
        float w = kit_measure(k->mono, code[i].text, KIT_NOTE).x;
        if (w > widest) widest = w;
        check(strip.x + 80 + w <= strip.x + strip.width - 12, "a code line ends inside the strip");
    }
    printf("engine_draw: the widest strip line (747, %zu characters) is %.0f px at 22 px; the strip's text area is %.0f px\n",
           strlen(code[1].text), widest, strip.width - 92);

    /* 3. the origin line: this machine's file and another machine's */
    char key[16], machine[128], text[512];
    engine_host(key, sizeof key, machine, sizeof machine);
    mkdir("build", 0755);
    snprintf(text, sizeof text, "format = engine-bench 1\nhost.key = %s\nhost.machine = %s\nwhen.local = 2026-12-06T13:50:13-0600\n"
             "build.compiler = Apple LLVM 21.0.0 (clang-2100.1.1.101)\nbuild.flags = -std=c11 -O2\n", key, machine);
    write_file("build/engine_draw_here.txt", text);
    write_file("build/engine_draw_pi5.txt", "format = engine-bench 1\nhost.key = pi5\nhost.machine = Raspberry Pi 5 Model B Rev 1.0\n"
                                             "when.local = 2026-12-06T21:14:03-0600\nbuild.compiler = 12.2.0\nbuild.flags = -std=c11 -O2\n"
                                             "host.pinned_cpu = 3\n");
    EngineResults *here = engine_results_read("build/engine_draw_here.txt", ENGINE_BENCH);
    EngineResults *pi5 = engine_results_read("build/engine_draw_pi5.txt", ENGINE_BENCH);
    check(here && engine_results_this_machine(here), "this machine's file is this machine's (no tag)");
    check(pi5 && !engine_results_this_machine(pi5), "another machine's file gets the tag");
    char origin[300];
    engine_results_origin(pi5, origin, sizeof origin);
    check(!strcmp(origin, "MEASURED ON RASPBERRY PI 5 MODEL B REV 1.0 / 2026-12-06 / GCC 12.2.0 -O2 / CPU 3"), "the Pi's origin line");

    /* the sheet */
    RenderTexture2D canvas = LoadRenderTexture(W, H);
    BeginTextureMode(canvas);
    ClearBackground(k->bg);
    kit_begin(0, PAGE_Y);
    kit_label("ENGINE_DRAW  /  THE PIECES BOTH ENGINE PAGES SHARE", 32, 12, k->mint);
    engine_draw_origin(here, 1568, 12);
    engine_draw_origin(pi5, 1568, 60);
    engine_draw_digits("2,700,000", 32, 120, 168, k->mint);
    engine_draw_digits("107x", 1000, 120, 168, k->gold);
    engine_draw_digits("0123456789,.x", 32, 330, 96, k->ink);
    engine_draw_tile((Rectangle){ 32, 480, 296, 80 }, "SQUARES SCANNED", "610", k->gold, 1);
    engine_draw_tile((Rectangle){ 344, 480, 296, 80 }, "VERDICT", "ILLEGAL", k->alarm, 1);
    engine_draw_tile((Rectangle){ 656, 480, 296, 80 }, "VERDICT", "LEGAL", k->mint, 1);
    engine_draw_tile((Rectangle){ 968, 480, 296, 80 }, "HALF FADED", "0.5", k->cyan, 0.5f);
    engine_draw_code(strip, "chess.c  under_check_vectors()", code, 5, (1 << 2) | (1 << 3) | (1 << 4), 1);
    kit_end();
    EndTextureMode();
    if (captures) {
        mkdir(captures, 0755);
        Image im = LoadImageFromTexture(canvas.texture);
        ImageFlipVertical(&im);
        char path[1024];
        snprintf(path, sizeof path, "%s/engine_draw_sheet.png", captures);
        check(ExportImage(im, path), "the sheet is saved");
        printf("  %s\n", path);
        UnloadImage(im);
    }
    UnloadRenderTexture(canvas);
    engine_results_free(here);
    engine_results_free(pi5);
    remove("build/engine_draw_here.txt");
    remove("build/engine_draw_pi5.txt");
    engine_draw_unload();
    CloseWindow();
    printf("engine_draw_preview: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

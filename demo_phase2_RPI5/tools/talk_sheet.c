/*
 * talk_sheet.c - several pictures of one slide or companion on one contact sheet, so that an
 * animation can be judged at a glance: four across, each under its file's name, on the show's
 * background (platform.md 2.3.4). For engineers, not for a CRT, but in the show's colours.
 *
 *   build/talk_sheet OUT.png "TITLE" IN.png [IN.png ...]
 *
 * The sheet is 2000 px wide for four or more pictures: the title in JetBrains Mono 28 px mint at
 * (16,18); cells 480 px wide and 16 px apart, each under its label (the file name without
 * ".png", mono 20 px ink) and framed by a 1 px rule. A cell has the first picture's shape (360 px
 * tall for both CRTs); a picture of another shape is fitted inside it, centred. Pictures are
 * scaled down by raylib's resampler (stb_image_resize2, a smooth filter). Every step works on
 * images in memory: the tool opens no window and uses no GPU, so nothing can appear on screen.
 * Paths are taken as the caller meant them, from the folder it was started in.
 */
#include "raylib.h"
#include "visual_lab/link/lab_paths.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { CELL_W = 480, GUTTER = 16, TOP = 64, LABEL = 30, ACROSS = 4, MAX_PICTURES = 256, TITLE_PX = 28, LABEL_PX = 20 };
static const Color bg = { 4, 13, 11, 255 }, ink = { 203, 235, 219, 255 }, mint = { 108, 247, 172, 255 },
                   rule = { 36, 73, 53, 255 };
#define MONO_FONT "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf"

/* path, relative to folder unless it is absolute. */
static void absolute(const char *folder, const char *path, char *out, size_t size)
{
    if (path[0] == '/') snprintf(out, size, "%s", path);
    else snprintf(out, size, "%s/%s", folder, path);
}

/* The mono face at px, for drawing into images: without a window raylib keeps the glyphs in
 * memory and uploads nothing. glyphCount is 0 when the file is missing. */
static Font mono_at(int px)
{
    return FileExists(MONO_FONT) ? LoadFontEx(MONO_FONT, px, NULL, 0) : (Font){ 0 };
}

/* A file's name without its folder and ".png", shortened with "..." to fit width. */
static void label_of(const char *path, Font f, float px, float width, char *out, size_t size)
{
    const char *name = strrchr(path, '/');
    snprintf(out, size, "%s", name ? name + 1 : path);
    char *dot = strrchr(out, '.');
    if (dot && !strcmp(dot, ".png")) *dot = 0;
    for (size_t n = strlen(out); n > 3 && MeasureTextEx(f, out, px, 0).x > width; n--) memcpy(out + n - 4, "...", 4);
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s OUT.png \"TITLE\" IN.png [IN.png ...]\n", argv[0]);
        return 2;
    }
    static char folder[PATH_MAX], out[PATH_MAX], in[MAX_PICTURES][PATH_MAX];
    int count = argc - 3;
    if (count > MAX_PICTURES) {
        fprintf(stderr, "talk_sheet: %d pictures; the first %d are used\n", count, MAX_PICTURES);
        count = MAX_PICTURES;
    }
    if (!getcwd(folder, sizeof folder)) { perror("getcwd"); return 1; }
    absolute(folder, argv[1], out, sizeof out);
    for (int i = 0; i < count; i++) absolute(folder, argv[3 + i], in[i], sizeof in[i]);
    if (!lab_paths_enter_project(argv[0])) return 1;   /* for the font */

    SetTraceLogLevel(LOG_WARNING);
    Font title_font = mono_at(TITLE_PX), label_font = mono_at(LABEL_PX);   /* freed when the tool ends */
    if (!title_font.glyphCount || !label_font.glyphCount) { fprintf(stderr, "cannot load %s\n", MONO_FONT); return 1; }
    Image first = LoadImage(in[0]);
    if (!first.data) { fprintf(stderr, "cannot read %s\n", in[0]); return 1; }
    int cell_h = CELL_W * first.height / first.width;
    UnloadImage(first);
    int across = count < ACROSS ? count : ACROSS, rows = (count + across - 1) / across;
    Image sheet = GenImageColor(GUTTER + across * (CELL_W + GUTTER), TOP + rows * (LABEL + cell_h + GUTTER), bg);
    ImageDrawTextEx(&sheet, title_font, argv[2], (Vector2){ GUTTER, 18 }, TITLE_PX, 0, mint);

    for (int i = 0; i < count; i++) {
        Image picture = LoadImage(in[i]);
        if (!picture.data) { fprintf(stderr, "cannot read %s\n", in[i]); UnloadImage(sheet); return 1; }
        int x = GUTTER + (i % across) * (CELL_W + GUTTER), y = TOP + (i / across) * (LABEL + cell_h + GUTTER);
        char label[256];
        label_of(in[i], label_font, LABEL_PX, CELL_W, label, sizeof label);
        ImageDrawTextEx(&sheet, label_font, label, (Vector2){ (float)x, (float)y + 4 }, LABEL_PX, 0, ink);

        /* Fitted into the cell, its shape kept, centred. */
        float scale = (float)CELL_W / picture.width;
        if (picture.height * scale > cell_h) scale = (float)cell_h / picture.height;
        int w = (int)(picture.width * scale + 0.5f), h = (int)(picture.height * scale + 0.5f);
        ImageFormat(&picture, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
        ImageResize(&picture, w, h);
        Rectangle place = { (float)(x + (CELL_W - w) / 2), (float)(y + LABEL + (cell_h - h) / 2), (float)w, (float)h };
        ImageDraw(&sheet, picture, (Rectangle){ 0, 0, (float)w, (float)h }, place, WHITE);
        ImageDrawRectangleLines(&sheet, (Rectangle){ (float)x - 1, (float)(y + LABEL) - 1, CELL_W + 2, (float)cell_h + 2 }, 1, rule);
        UnloadImage(picture);
    }
    bool saved = ExportImage(sheet, out);
    UnloadImage(sheet);
    if (!saved) { fprintf(stderr, "cannot write %s\n", out); return 1; }
    printf("talk_sheet: %d pictures on %s\n", count, out);
    return 0;
}

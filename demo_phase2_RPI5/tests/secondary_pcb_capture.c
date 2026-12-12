/*
 * secondary_pcb_capture.c - twenty pictures of the second display's PCB explorer
 * (visual_lab/tree3d/secondary_pcb.c), drawn in a hidden window: for each of the five boards its
 * top view, 3D, exploded view and first schematic sheet, 1024 x 768 as that CRT shows them.
 *
 * It proves design/pcb.md test T6: the camera gestures moved into visual_lab/pcb/render.c and
 * the sheet drawing split in visual_lab/schematic/schematic.c for the main CRT's PCB VIEWER must
 * leave the explorer's pictures byte-identical. Build it from the old sources and from the new,
 * run both from one folder (the same assets, fonts and quality.conf), then cmp the twenty files
 * (build/secondary_pcb_capture, pcb-data.rules.mk). Usage: secondary_pcb_capture OUT_DIR; or
 * secondary_pcb_capture OUT_DIR BOARD SHEET for one sheet of one board (<board>_sheet<n>.png, the
 * sheet counted from 0 as in <board>.index.tsv), to look at a sheet before and after it was made
 * again. The window is hidden; nothing appears on the screen.
 */
#include "raylib.h"
#include "visual_lab/tree3d/secondary_pcb.h"
#include "visual_lab/schematic/schematic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 1024, H = 768 };

/* The explorer reads the pointer through the display layer; here nobody points. */
Vector2 lab_display_mouse(void) { return (Vector2){ -100, -100 }; }
Vector2 lab_display_delta(void) { return (Vector2){ 0, 0 }; }
int lab_display_logical_width(void) { return W; }
int lab_display_logical_height(void) { return H; }

/* The second display's own faces (secondary_main.c loads them at 48 px, bilinear). */
static Font load_font(const char *path)
{
    Font font = LoadFontEx(path, 48, NULL, 0);
    SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
    return font;
}

static bool save(RenderTexture2D target, const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    Image image = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&image);
    bool ok = ExportImage(image, path);
    UnloadImage(image);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 2 && argc != 4) {
        fprintf(stderr, "usage: %s OUT_DIR [BOARD SHEET]\n", argv[0]);
        return 2;
    }
    const char *dir = argv[1];
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED);
    InitWindow(64, 64, "secondary pcb capture (hidden)");
    RenderTexture2D target = LoadRenderTexture(W, H);
    Font body = load_font("visual_lab/assets/fonts/LiberationSans-Regular.ttf");
    Font mono = load_font("visual_lab/assets/fonts/JetBrainsMono-Regular.ttf");
    if (!secondary_pcb_init(body, mono)) {
        fprintf(stderr, "the explorer found no boards (run from demo_phase2_RPI5)\n");
        CloseWindow();
        return 1;
    }
    const char *boards[] = { "rfid", "chessboard", "sensor", "power", "dac" };
    const char *views[] = { "top", "3d", "exploded", "schematic" };
    /* The explorer's own buttons (secondary_pcb.c: tool_rect, tab_rect), pressed by a click. */
    const Vector2 three_d = { W - 563 + 1 * 109 + 10, 125 }, explode = { W - 563 + 2 * 109 + 10, 125 };
    const Vector2 sheets_tab = { W - 163 + 10, 87 }, board_tab = { W - 264 + 10, 87 }, nowhere = { -100, -100 };
    int saved = 0;
    if (argc == 4) {                             /* one sheet: the schematic tab, then that sheet */
        secondary_pcb_open(argv[2]);
        BeginDrawing();
        EndDrawing();
        secondary_pcb_update(W, H, sheets_tab, (Vector2){ 0, 0 }, true);
        bool chosen = sch_select(atoi(argv[3]));
        secondary_pcb_update(W, H, nowhere, (Vector2){ 0, 0 }, false);
        BeginTextureMode(target);
        ClearBackground((Color){ 3, 11, 8, 255 });
        secondary_pcb_draw(W, H);
        EndTextureMode();
        char name[96];
        snprintf(name, sizeof(name), "%s_sheet%d", argv[2], atoi(argv[3]));
        saved = chosen && save(target, dir, name);
        printf("secondary pcb capture: %s/%s.png%s\n", dir, name, saved ? "" : " FAILED");
    }
    for (int b = 0; b < 5 && argc == 2; b++) {
        secondary_pcb_open(boards[b]);
        for (int v = 0; v < 4; v++) {
            Vector2 at = v == 1 ? three_d : v == 2 ? explode : v == 3 ? sheets_tab : nowhere;
            BeginDrawing();
            EndDrawing();
            secondary_pcb_update(W, H, at, (Vector2){ 0, 0 }, v != 0);
            secondary_pcb_update(W, H, nowhere, (Vector2){ 0, 0 }, false);
            BeginTextureMode(target);
            ClearBackground((Color){ 3, 11, 8, 255 });
            secondary_pcb_draw(W, H);
            EndTextureMode();
            char name[64];
            snprintf(name, sizeof(name), "%s_%s", boards[b], views[v]);
            saved += save(target, dir, name);
            if (v == 2) secondary_pcb_update(W, H, explode, (Vector2){ 0, 0 }, true);    /* fold the layers again */
            if (v == 3) secondary_pcb_update(W, H, board_tab, (Vector2){ 0, 0 }, true);  /* back to the board */
        }
    }
    secondary_pcb_close();
    UnloadRenderTexture(target);
    UnloadFont(body);
    UnloadFont(mono);
    CloseWindow();
    if (argc == 4) return saved ? 0 : 1;
    printf("secondary pcb capture: %d of 20 pictures in %s\n", saved, dir);
    return saved == 20 ? 0 : 1;
}

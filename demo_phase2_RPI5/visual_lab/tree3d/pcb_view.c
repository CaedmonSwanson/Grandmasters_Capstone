/*
 * pcb_view.c - the PCB window on the main CRT (pcb_view.h, R16): the team's five boards as their
 * real copper, their schematic sheets and their bills of materials, in the SOURCE CODE window's
 * frame (tool_window.h), one header button (PCB) or the key B away. pcb.md is the design.
 *
 * Three tabs. BOARD draws the copper of the chosen board from the Altium export the scenes loaded
 * (pcb_view_boards.c borrows them: nothing is loaded twice): top, 3D or exploded, all layers or one,
 * pours, pads, holes and silk on or off; a click on copper lights its whole net in gold. SCHEMATICS
 * shows the board's sheets (visual_lab/schematic). BOM lists the parts the Altium files hold
 * (visual_lab/pcb/bom.c), with every field of the chosen line, and marks its parts on the copper.
 * The input board's dial steps the copper layer, the sheet or the BOM line, and its push goes to the
 * next board (pcb_view_dial, every frame); a knob on screen turns with it. Nothing is invented: every
 * name, size and count comes from the board, sheet and BOM files.
 *
 * The copper and the sheets are drawn into view textures in pcb_view_update (the loop's step 4,
 * outside any other target): while anything moves, a 1:1 texture at middle detail; 0.2 s after it
 * comes to rest, one at twice the size (full detail when zoomed in), shown at half size so its edges
 * are smooth. In the canvas the window draws opaque colours only and copies the textures without
 * blending, so the canvas alpha stays 255 (pcb.md 2.4.3). The window reads raylib's own input.
 */
#include "pcb_view.h"
#include "pcb_view_logic.h"
#include "tool_window.h"
#include "../pcb/bom.h"
#include "../schematic/schematic.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This file reads raylib's own input (as code_view.c): undo lab_input_redirect.h. */
#undef IsMouseButtonPressed
#undef IsMouseButtonDown
#undef IsMouseButtonReleased
#undef GetMouseWheelMove
#undef IsKeyPressed
#undef IsKeyDown
#undef lab_display_mouse
#undef lab_display_delta
bool IsMouseButtonPressed(int button);
bool IsMouseButtonDown(int button);
bool IsMouseButtonReleased(int button);
bool IsKeyPressed(int key);
bool IsKeyDown(int key);
float GetMouseWheelMove(void);

/* ---- the boards (card titles and long names: USER MAY CHANGE, pcb.md 2.3) ---- */
#define BOARDS 5
static const struct { const char *id, *title, *name; } board_names[BOARDS] = {
    { "rfid", "RFID MODULE", "RFID module" },
    { "chessboard", "CHESSBOARD CONTROL", "Chessboard control board" },
    { "sensor", "INPUT BOARD", "Input board" },
    { "power", "POWER BOARD", "Power board" },
    { "dac", "VGA ADAPTER", "VGA adapter" },
};
enum { TAB_BOARD, TAB_SCHEMATICS, TAB_BOM, TABS };
static const char *const tab_names[TABS] = { "board", "schematics", "bom" };

/* ---- the layout, canvas pixels (pcb.md 2.3 to 2.6) ---- */
static const Rectangle win = { TOOL_WINDOW_X, TOOL_WINDOW_Y, TOOL_WINDOW_W, TOOL_WINDOW_H };
static const Rectangle close_box = { TOOL_WINDOW_CLOSE_X, TOOL_WINDOW_Y, TOOL_WINDOW_CLOSE_W, TOOL_WINDOW_TITLE_H };
static const Rectangle board_area = { 36, 356, 1000, 718 };     /* the copper */
static const Rectangle side_area = { 1048, 356, 516, 718 };     /* its facts */
static const Rectangle sheet_list = { 36, 304, 360, 770 };
static const Rectangle sheet_area = { 408, 304, 1156, 770 };
static const Rectangle bom_table = { 36, 304, 1060, 770 };
static const Rectangle bom_detail = { 1108, 304, 456, 770 };
static const Rectangle bom_button = { 1124, 1014, 424, 44 };
static const Rectangle fit_chip = { 52, 1014, 160, 44 }, paper_chip = { 224, 1014, 160, 44 };
#define STATUS_Y (TOOL_WINDOW_Y + TOOL_WINDOW_H - TOOL_WINDOW_STATUS_H)
#define BOM_HEAD_H 44
#define BOM_ROW_H 34
#define BOM_ROWS 20
#define SHEET_ROWS 9
#define EXPLODED_MM 8.0f       /* the layers' distance in the exploded view (secondary_pcb.c's) */
static Rectangle card_rect(int i) { return (Rectangle){ 44 + 304.0f * i, 160, 296, 80 }; }
static Rectangle tab_rect(int t)
{
    static const float x[TABS] = { 44, 202, 420 }, w[TABS] = { 150, 210, 120 };
    return (Rectangle){ x[t], 248, w[t], 44 };
}
static Rectangle layer_chip(int k)   /* 0: ALL, 1..n: one copper layer */
{
    return k == 0 ? (Rectangle){ 190, 304, 84, 44 } : (Rectangle){ 282 + 158.0f * (k - 1), 304, 150, 44 };
}
enum { MODE_TOP, MODE_3D, MODE_EXPLODED, MODE_RESET, MODES };
static Rectangle mode_chip(int m)
{
    static const float x[MODES] = { 1100, 1204, 1288, 1436 }, w[MODES] = { 96, 76, 140, 116 };
    return (Rectangle){ x[m], 304, w[m], 44 };
}
static Rectangle show_chip(int k) { return (Rectangle){ 1064 + 246.0f * (k % 2), 974 + 50.0f * (k / 2), 238, 44 }; }
static Rectangle sheet_row(int i) { return (Rectangle){ 36, 352 + 44.0f * i, 360, 44 }; }
static Rectangle bom_row(int k) { return (Rectangle){ bom_table.x + 1, bom_table.y + BOM_HEAD_H + 1 + BOM_ROW_H * (float)k, bom_table.width - 16, BOM_ROW_H }; }
static const float bom_col_x[5] = { 100, 120, 372, 584, 856 };   /* canvas x: QTY's right edge, then each column's left */
static const int bom_col_chars[5] = { 4, 24, 20, 26, 21 };

/* ---- the palette: the show's (talk_kit.h), the button looks of spine.md 2.9.1 ---- */
static const Color c_bg = { 4, 13, 11, 255 }, c_band = { 5, 18, 13, 255 }, c_rule = { 36, 73, 53, 255 },
                   c_ink = { 203, 235, 219, 255 }, c_muted = { 104, 148, 127, 255 }, c_mint = { 108, 247, 172, 255 },
                   c_gold = { 255, 209, 115, 255 }, c_alarm = { 255, 92, 76, 255 }, c_panel = { 4, 15, 10, 255 };
static const Color c_idle = { 9, 25, 19, 255 }, c_hover = { 19, 42, 32, 255 }, c_active = { 24, 65, 45, 255 },
                   c_line = { 33, 66, 49, 255 }, c_off = { 7, 18, 14, 255 }, c_off_line = { 20, 36, 28, 255 },
                   c_off_text = { 58, 84, 71, 255 }, c_gold_fill = { 64, 50, 16, 255 }, c_gold_hover = { 84, 66, 22, 255 };
static const Color c_view = { 2, 8, 6, 255 };          /* behind the copper and the sheets */
static const Color c_stripe = { 6, 20, 14, 255 };      /* every second BOM row */
static const Color c_knob_off = { 58, 84, 71, 255 };   /* the knob while the input board is not live */

/* ---- the window's state ---- */
typedef struct { RenderTexture2D rest, move; bool rest_valid, move_valid; double changed; float scale; } ViewPair;
typedef struct { int board, net, line; bool marked; PcbView view; } BoardKey;
typedef struct { int board, sheet; bool paper; unsigned moves; } SheetKey;
static struct {
    bool ready;                         /* pcb_view_init ran */
    PcbViewBoards borrow;
    Font body, m22, m24, m48, m96;
    float cw22, cw24;                   /* the mono faces' advance, px */
    bool fonts;
    /* the boards, borrowed (never unloaded here), their BOMs, their cards' pictures */
    PcbBoard full[BOARDS], mid[BOARDS];
    bool have[BOARDS], have_mid[BOARDS];
    Bom bom[BOARDS];
    bool bom_loaded[BOARDS];
    int sheets[BOARDS];                 /* schematic sheets in each board's index */
    RenderTexture2D card[BOARDS];
    char project[BOARDS][96], pcbdoc[BOARDS][96];
    /* what is shown */
    bool open;
    int board, tab, layer;              /* layer 0: ALL, 1..n */
    PcbView view;
    int net;                            /* the lit net, -1: none */
    PcbBoard net_board;                 /* its copper as its own meshes */
    bool net_meshes;
    int net_tracks, net_pads, net_vias;
    unsigned net_layers;
    int hover_net;                      /* the net under the resting pointer, -1: none */
    Vector2 hover_at;
    struct { int tracks, pour; } facts[PCB_MAX_LAYERS];
    int routing;                        /* tracks on the copper layers */
    int sheet;
    bool paper;
    unsigned sheet_moves;               /* +1 at every pan or zoom of the sheet */
    int line, top;                      /* the chosen BOM line (in the shown order) and the first row shown */
    bool marked;                        /* the chosen line's parts are outlined on the copper */
    /* the view textures */
    ViewPair board_tex, sheet_tex;
    BoardKey board_drawn;
    SheetKey sheet_drawn;
    bool immediate;                     /* a script changed the view: draw the rest picture at once */
    /* the dial */
    PcbDial dial;
    bool live;
    int knob;                           /* detents turned, for the knob's pointer */
    double turned_at, pushed_at;
    /* the pointer */
    Rectangle button;
    bool button_shown, blocked, pressed_in, dragging, moved;
    int drag_button;                    /* MOUSE_BUTTON_LEFT or _RIGHT */
    Vector2 press_at, last_mouse;
    Rectangle sheet_link;               /* the BOM detail's SHEET row, as last drawn */
    int sheet_link_index;
    /* the slide */
    char slide[64], opened_on[64];
    double now;
} pv = { .net = -1, .hover_net = -1, .board = 1, .sheet_link_index = -1, .turned_at = -100, .pushed_at = -100 };

/* ---- small helpers ---- */
static bool inside(Vector2 m, Rectangle r) { return m.x >= r.x && m.x < r.x + r.width && m.y >= r.y && m.y < r.y + r.height; }
static const PcbBoard *board(void) { return &pv.full[pv.board]; }
static const Bom *bom(void) { return pv.bom_loaded[pv.board] ? &pv.bom[pv.board] : NULL; }
static int points(const char *s)        /* UTF-8 code points: the mono faces' width in characters */
{
    int n = 0;
    for (; s && *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}
/* s cut to at most max characters, ending in "..." when cut (code points, UTF-8 safe). Four
 * rotating buffers, so a call may take the results of three others. */
static const char *fit(const char *s, int max)
{
    static char out[4][256];
    static int turn;
    char *o = out[turn = (turn + 1) % 4];
    if (!s) s = "";
    if (points(s) <= max || max < 4) { snprintf(o, 256, "%s", s); return o; }
    size_t n = 0;
    int seen = 0;
    for (const char *p = s; *p && n < 250; p++) {
        if (((unsigned char)*p & 0xC0) != 0x80 && seen++ == max - 3) break;
        o[n++] = *p;
    }
    memcpy(o + n, "...", 4);
    return o;
}
static const char *count_text(long v)   /* 1,739 */
{
    static char out[4][24];
    static int turn;
    char *o = out[turn = (turn + 1) % 4];
    if (v >= 1000) snprintf(o, 24, "%ld,%03ld", v / 1000, v % 1000);
    else snprintf(o, 24, "%ld", v);
    return o;
}
/* ---- text, held back to the end of the window's pass: every text is drawn after every rectangle and
 * stroke, one batch per face, so the canvas pass keeps to a few draws (pcb.md 2.2, code.md 2.6). Text
 * always lies on top in this window, so the picture is the same; the queue is off outside the pass. ---- */
#define QUEUED_TEXTS 768
#define QUEUED_CHARS 49152
typedef struct { const Font *font; Vector2 at; float px, spacing; Color color; int text; } QueuedText;
static struct { QueuedText item[QUEUED_TEXTS]; char chars[QUEUED_CHARS]; int count, used; bool on; } queue;
static void text_out(const Font *f, const char *s, Vector2 at, float px, float spacing, Color c)
{
    size_t n = strlen(s) + 1;
    if (!queue.on || queue.count == QUEUED_TEXTS || queue.used + n > sizeof queue.chars) {
        DrawTextEx(*f, s, at, px, spacing, c);        /* outside the pass, or the queue is full: now */
        return;
    }
    memcpy(queue.chars + queue.used, s, n);
    queue.item[queue.count++] = (QueuedText){ f, at, px, spacing, c, queue.used };
    queue.used += (int)n;
}
static void flush_texts(void)
{
    const Font *faces[] = { &pv.m22, &pv.m24, &pv.m48, &pv.m96, &pv.body };
    for (size_t k = 0; k < sizeof faces / sizeof faces[0]; k++)
        for (int i = 0; i < queue.count; i++) {
            const QueuedText *q = &queue.item[i];
            if (q->font == faces[k]) DrawTextEx(*q->font, queue.chars + q->text, q->at, q->px, q->spacing, q->color);
        }
    queue.count = queue.used = 0;
}
/* The mono faces at the size they were loaded, at whole pixels: crisp on the CRT. */
static void t22(const char *s, float x, float y, Color c) { text_out(&pv.m22, s, (Vector2){ floorf(x), floorf(y) }, 22, 0, c); }
static void t24(const char *s, float x, float y, Color c) { text_out(&pv.m24, s, (Vector2){ floorf(x), floorf(y) }, 24, 0, c); }
static void t22_right(const char *s, float right, float y, Color c) { t22(s, right - points(s) * pv.cw22, y, c); }
static void t24_right(const char *s, float right, float y, Color c) { t24(s, right - points(s) * pv.cw24, y, c); }
static void big(const char *s, float x, float y, float px, Color c) { text_out(&pv.m48, s, (Vector2){ x, y }, px, 0, c); }

/* Translucent drawing that leaves the target's alpha alone: the CRT's last pass shows colour times
 * alpha, so the canvas and the view textures must stay opaque (spine.md V4, pcb.md V11). */
static void keep_alpha_begin(void)
{
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD, RL_FUNC_ADD);
    rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
}
static void keep_alpha_end(void)
{
    rlDrawRenderBatchActive();
    rlSetBlendMode(RL_BLEND_ALPHA);
}
/* A view texture onto the canvas as it is: no blending, so its pixels arrive unchanged. */
static void copy_texture(Texture2D t, Rectangle to)
{
    rlDrawRenderBatchActive();
    rlDisableColorBlend();
    DrawTexturePro(t, (Rectangle){ 0, 0, (float)t.width, -(float)t.height }, to, (Vector2){ 0, 0 }, 0, WHITE);
    rlDrawRenderBatchActive();
    rlEnableColorBlend();
}

/* A chip in the button looks of spine.md 2.9.1: idle, hover, active (mint), off. swatch: a layer's colour. */
static void chip(Rectangle r, const char *label, bool on, bool enabled, Vector2 mouse, const Color *swatch)
{
    bool over = enabled && !pv.blocked && inside(mouse, r);
    DrawRectangleRec(r, !enabled ? c_off : on ? c_active : over ? c_hover : c_idle);
    DrawRectangleLinesEx(r, 1, !enabled ? c_off_line : on ? c_mint : c_line);
    float x = r.x + (r.width - points(label) * pv.cw24) / 2;
    if (swatch) {
        DrawRectangle((int)r.x + 12, (int)(r.y + (r.height - 24) / 2), 6, 24, *swatch);
        x += 9;
    }
    t24(label, x, r.y + (r.height - 24) / 2, !enabled ? c_off_text : on ? c_mint : c_ink);
}
static void gold_button(Rectangle r, const char *label, Vector2 mouse)
{
    bool over = !pv.blocked && inside(mouse, r);
    DrawRectangleRec(r, over ? c_gold_hover : c_gold_fill);
    DrawRectangleLinesEx(r, 2, c_gold);
    t24(label, r.x + (r.width - points(label) * pv.cw24) / 2, r.y + (r.height - 24) / 2, c_gold);
}

/* ---- the fonts: JetBrains Mono, 100 code points (ASCII and µ Ω ± ° ™, which the files hold; pcb.md V12) ---- */
static Font load_mono(int size, bool smooth)
{
    static const int extra[] = { 0xB5, 0x3A9, 0xB1, 0xB0, 0x2122 };
    int codes[100], n = 0;
    for (int c = 32; c < 127; c++) codes[n++] = c;
    for (size_t i = 0; i < sizeof extra / sizeof extra[0]; i++) codes[n++] = extra[i];
    const char *path = "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf";
    Font f = FileExists(path) ? LoadFontEx(path, size, codes, n) : GetFontDefault();
    if (f.texture.id == GetFontDefault().texture.id) return f;
    if (smooth) {
        GenTextureMipmaps(&f.texture);
        SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
    } else SetTextureFilter(f.texture, TEXTURE_FILTER_POINT);
    return f;
}

/* ---- the boards: borrowed from the scenes once they have loaded them ---- */
static uint32_t all_layers(const PcbBoard *b) { return b->copper_count >= 32 ? 0xFFFFFFFFu : (1u << b->copper_count) - 1; }
static int copper_index(const PcbBoard *b, int rank)   /* the layer index of the rank-th copper layer, from 0 */
{
    for (int l = 0, k = 0; l < b->layer_count; l++)
        if (b->layers[l].copper && k++ == rank) return l;
    return -1;
}
/* The card's picture: the board's copper, all layers, from above, drawn once at twice its size. */
static void draw_card_picture(int i)
{
    const PcbBoard *b = pv.have_mid[i] ? &pv.mid[i] : &pv.full[i];
    if (!pv.card[i].id) {
        pv.card[i] = LoadRenderTexture(136, 136);
        SetTextureFilter(pv.card[i].texture, TEXTURE_FILTER_BILINEAR);
    }
    PcbView v;
    pcb_view_reset(&v, b);
    v.visible = all_layers(b);
    v.substrate = v.grid = v.labels = false;
    pcb_view_fit(&v, b, (Rectangle){ 0, 0, 136, 136 });
    v.span *= 0.92f;
    BeginTextureMode(pv.card[i]);
    ClearBackground((Color){ 3, 11, 8, 255 });
    keep_alpha_begin();
    BeginMode3D(pcb_camera(&v, 1));
    pcb_scene(b, &v, pv.m48);
    EndMode3D();
    keep_alpha_end();
    EndTextureMode();
}
/* "altium_files/<project>/<file>.PcbDoc" (the asset's SOURCE line) into its two names. */
static void source_names(int i)
{
    const char *s = pv.full[i].source, *slash = strrchr(s, '/');
    snprintf(pv.pcbdoc[i], sizeof pv.pcbdoc[i], "%s", slash ? slash + 1 : s);
    const char *from = strncmp(s, "altium_files/", 13) ? s : s + 13;
    int n = slash && slash > from ? (int)(slash - from) : 0;
    snprintf(pv.project[i], sizeof pv.project[i], "%.*s", n, from);
}
static int count_sheets(const char *id)
{
    char path[256], line[512];
    snprintf(path, sizeof path, "visual_lab/assets/schematics/%s.index.tsv", id);
    FILE *f = fopen(path, "r");
    int n = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) n += strchr(line, '\t') != NULL;
    fclose(f);
    return n;
}
/* Takes every board the scenes have loaded by now (a board missing at start-up is asked for again
 * at the next opening), with its BOM and its card's picture. */
static void borrow_boards(void)
{
    if (!pv.ready || !pv.borrow) return;
    for (int i = 0; i < BOARDS; i++) {
        if (pv.have[i]) continue;
        if (!pv.borrow(board_names[i].id, 0, &pv.full[i]) || !pv.full[i].valid) continue;
        pv.have[i] = true;
        pv.have_mid[i] = pv.borrow(board_names[i].id, 1, &pv.mid[i]) && pv.mid[i].valid;
        if (!pv.have_mid[i]) pv.mid[i] = pv.full[i];
        source_names(i);
        char path[256];
        snprintf(path, sizeof path, "visual_lab/assets/bom/%s.bom.tsv", board_names[i].id);
        pv.bom_loaded[i] = bom_load(&pv.bom[i], path, pv.full[i].origin_x, pv.full[i].origin_y);
        if (pv.bom_loaded[i]) bom_sort(&pv.bom[i], BOM_SORT_PARTS, false);
        else printf("PCB view: %s: %s\n", path, pv.bom[i].error[0] ? pv.bom[i].error : "not loaded");
        draw_card_picture(i);
    }
}

/* ---- the BOARD tab: layers, views, the net ---- */
static void choose_layer(int layer)
{
    const PcbBoard *b = board();
    pv.layer = layer < 0 || layer > b->copper_count ? 0 : layer;
    pv.view.visible = pv.layer ? 1u << (pv.layer - 1) : all_layers(b);
}
/* The board as turned, a little smaller and higher than the tightest fit, so that the scale bar
 * and the pointer's read-out keep the bottom strip of the viewport. */
static void fit_board(void)
{
    pcb_view_fit(&pv.view, board(), board_area);
    pv.view.span *= 1.06f;
    pcb_view_pan(&pv.view, board_area, (Vector2){ 0, -18 });
}
static void view_mode(int mode)
{
    pv.view.yaw = mode == MODE_TOP ? 0 : -25;
    pv.view.tilt = mode == MODE_TOP ? 0 : 50;
    pv.view.separation = mode == MODE_EXPLODED ? EXPLODED_MM : 0;
    fit_board();
}
static void release_net(void)
{
    if (pv.net_meshes) {
        for (int l = 0; l < pv.net_board.layer_count; l++)
            for (int g = 0; g < PCB_GROUPS; g++)
                if (pv.net_board.layers[l].uploaded[g]) UnloadMesh(pv.net_board.layers[l].mesh[g]);
        free(pv.net_board.items);
    }
    memset(&pv.net_board, 0, sizeof pv.net_board);
    pv.net_meshes = false;
    pv.net = -1;
    pv.view.selected_net = -1;
}
/* The chosen net's own copper as meshes (as system_scene.c makes the adapter's nets), every layer's
 * colour gold; its counts are made while its primitives are copied. */
static void light_net(int net)
{
    const PcbBoard *b = board();
    release_net();
    if (net < 0 || !pv.have[pv.board]) return;
    PcbBoard *f = &pv.net_board;
    f->layer_count = b->layer_count;
    f->copper_count = b->copper_count;
    f->thickness = b->thickness;
    f->valid = true;
    for (int l = 0; l < b->layer_count; l++) {
        f->layers[l] = b->layers[l];
        memset(f->layers[l].mesh, 0, sizeof f->layers[l].mesh);
        memset(f->layers[l].uploaded, 0, sizeof f->layers[l].uploaded);
        f->layers[l].color = c_gold;
    }
    f->items = malloc((size_t)(b->count > 0 ? b->count : 1) * sizeof *f->items);
    if (!f->items) return;
    pv.net_tracks = pv.net_pads = pv.net_vias = 0;
    pv.net_layers = 0;
    for (int i = 0; i < b->count; i++) {
        const PcbPrimitive *p = &b->items[i];
        if (p->net != net || p->kind == PCB_HOLE) continue;
        f->items[f->count++] = *p;
        if (p->kind == PCB_SEGMENT || p->kind == PCB_ARC) pv.net_tracks++;
        else if (p->kind == PCB_PAD_SHAPE) pv.net_pads++;
        else if (p->kind == PCB_VIA_SHAPE) pv.net_vias++;
        int li = pcb_layer_index(b, p->layer);
        if (p->kind == PCB_VIA_SHAPE || p->layer == 74) pv.net_layers |= all_layers(b);   /* 74: multi-layer pads */
        else if (li >= 0 && b->layers[li].copper) {
            int rank = 0;
            for (int k = 0; k < li; k++) rank += b->layers[k].copper;
            pv.net_layers |= 1u << rank;
        }
    }
    f->capacity = f->count;
    pcb_upload(f);
    pv.net_meshes = true;
    pv.net = net;
    pv.view.selected_net = net;
}
/* What each copper layer carries: its tracks, and the net with the largest poured area (over 25 mm2). */
static void layer_facts(void)
{
    const PcbBoard *b = board();
    memset(pv.facts, 0, sizeof pv.facts);
    pv.routing = 0;
    double *area = calloc((size_t)(b->net_count > 0 ? b->net_count : 1) + 1, sizeof *area);
    for (int l = 0, rank = 0; l < b->layer_count; l++) {
        if (!b->layers[l].copper) continue;
        int raw = b->layers[l].raw_id, tracks = 0, best = -1;
        double best_area = 0;
        if (area) memset(area, 0, ((size_t)(b->net_count > 0 ? b->net_count : 1) + 1) * sizeof *area);
        for (int i = 0; i < b->count; i++) {
            const PcbPrimitive *p = &b->items[i];
            if (p->layer != raw) continue;
            if (p->kind == PCB_SEGMENT || p->kind == PCB_ARC) tracks++;
            else if (area && p->kind == PCB_TRIANGLE && p->net >= 0 && p->net < b->net_count) {
                area[p->net] += fabs((double)(p->x2 - p->x) * (p->y3 - p->y) - (double)(p->x3 - p->x) * (p->y2 - p->y)) / 2;
                if (area[p->net] > best_area) { best_area = area[p->net]; best = p->net; }
            }
        }
        pv.facts[rank].tracks = tracks;
        pv.facts[rank].pour = best_area > 25 ? best : -1;
        pv.routing += tracks;               /* PcbBoard.tracks counts the silkscreen's strokes too (data.c:73) */
        rank++;
    }
    free(area);
}
/* The sheet's drawing, not its whole page, fills the view (Altium's Fit All Objects): a sparse sheet
 * is not left in a corner. At most 4 screen pixels a sheet unit, so a nearly empty sheet keeps its scale. */
#define SHEET_FIT_ZOOM 4.0f
static void fit_sheet(void)
{
    sch_view_fit_content(sheet_area, SHEET_FIT_ZOOM);
    pv.sheet_moves++;
}
static void select_board(int index)
{
    index = pcb_wrap(index, BOARDS);
    release_net();
    pv.board = index;
    pv.marked = false;
    pv.hover_net = -1;
    pv.line = pv.top = 0;
    pv.sheet = 0;
    pv.sheet_moves++;
    if (!pv.have[index]) return;
    pcb_view_reset(&pv.view, board());
    pv.view.substrate = pv.view.grid = false;
    choose_layer(0);
    view_mode(MODE_TOP);
    layer_facts();
    if (sch_open(board_names[index].id) && sch_sheet() != 0) sch_select(0);   /* a new board opens on its first sheet */
    fit_sheet();
}
/* A click that missed tracks, pads and vias: the pour under the pointer, nearest layer first. */
static int pick_pour(Vector2 pointer)
{
    const PcbBoard *b = board();
    Camera3D camera = pcb_camera(&pv.view, board_area.width / board_area.height);
    Ray ray = GetScreenToWorldRayEx((Vector2){ pointer.x - board_area.x, pointer.y - board_area.y }, camera,
                                    (int)board_area.width, (int)board_area.height);
    if (fabsf(ray.direction.z) < .001f) return -1;
    int result = -1;
    float best = 1e9f;
    for (int l = 0; l < b->layer_count; l++) {
        if (!b->layers[l].copper || !pcb_layer_visible(b, &pv.view, l)) continue;
        float depth = (pcb_layer_z(b, &pv.view, l) - ray.position.z) / ray.direction.z;
        if (depth >= best) continue;
        float x = ray.position.x + ray.direction.x * depth, y = ray.position.y + ray.direction.y * depth;
        for (int i = 0; i < b->count; i++) {
            const PcbPrimitive *t = &b->items[i];
            if (t->kind != PCB_TRIANGLE || t->net < 0 || t->layer != b->layers[l].raw_id) continue;
            float d1 = (x - t->x2) * (t->y - t->y2) - (t->x - t->x2) * (y - t->y2);
            float d2 = (x - t->x3) * (t->y2 - t->y3) - (t->x2 - t->x3) * (y - t->y3);
            float d3 = (x - t->x) * (t->y3 - t->y) - (t->x3 - t->x) * (y - t->y);
            if (!((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0))) { best = depth; result = t->net; break; }
        }
    }
    return result;
}
static int pick(Vector2 pointer)
{
    if (!pv.have[pv.board]) return -1;
    int net = pcb_pick_screen(board(), &pv.view, board_area, pointer, 5);
    return net >= 0 || !pv.view.pours ? net : pick_pour(pointer);
}

/* ---- the view textures ---- */
static float supersample(void) { return Clamp(lab_quality("pcb.supersample", 2), 1, 2); }
static void make_pair(ViewPair *p, Rectangle area)
{
    float s = supersample();
    if (p->rest.id && p->scale == s) return;
    if (p->rest.id) { UnloadRenderTexture(p->rest); UnloadRenderTexture(p->move); }
    p->scale = s;
    p->rest = LoadRenderTexture((int)(area.width * s), (int)(area.height * s));
    SetTextureFilter(p->rest.texture, TEXTURE_FILTER_BILINEAR);
    p->move = LoadRenderTexture((int)area.width, (int)area.height);
    SetTextureFilter(p->move.texture, TEXTURE_FILTER_POINT);
    p->rest_valid = p->move_valid = false;
}
static void free_pair(ViewPair *p)
{
    if (p->rest.id) { UnloadRenderTexture(p->rest); UnloadRenderTexture(p->move); }
    memset(p, 0, sizeof *p);
}
/* The copper into a target: the board, then, with a net lit, a veil and the net in gold layer by
 * layer (each alone, so its pours get one layer's strength); with BOM parts marked, a lighter veil. */
static void render_board(RenderTexture2D t, const PcbBoard *b, bool moving)
{
    double start = GetTime();
    BeginTextureMode(t);
    ClearBackground(c_view);
    keep_alpha_begin();
    Camera3D camera = pcb_camera(&pv.view, board_area.width / board_area.height);
    PcbView base = pv.view;
    base.selected_net = -1;
    if (moving && lab_quality("pcb.move_pours", 1) < .5f) base.pours = false;
    BeginMode3D(camera);
    pcb_scene(b, &base, pv.m48);
    pcb_labels(b, &base, pv.m48);
    EndMode3D();
    if (pv.net_meshes || pv.marked) {
        DrawRectangle(0, 0, t.texture.width, t.texture.height, Fade(c_view, pv.net_meshes ? .66f : .5f));
        rlDrawRenderBatchActive();
    }
    if (pv.net_meshes) {
        BeginMode3D(camera);
        PcbView lit = pv.view;
        lit.grid = lit.substrate = lit.holes = lit.labels = false;
        lit.pours = true;
        for (int rank = 0; rank < b->copper_count; rank++)
            if (pv.view.visible & (1u << rank)) {
                lit.visible = 1u << rank;
                pcb_scene(&pv.net_board, &lit, pv.m48);
            }
        EndMode3D();
    }
    keep_alpha_end();
    EndTextureMode();
    if (!moving) {
        rlDrawRenderBatchActive();
        printf("PCB view: rest frame %.1f ms (%s, %s, x%.1f)\n", (GetTime() - start) * 1000, board_names[pv.board].id,
               b == &pv.full[pv.board] ? "full" : "mid", t.texture.width / board_area.width);
    }
}
static void render_sheet(RenderTexture2D t)
{
    BeginTextureMode(t);
    ClearBackground(c_view);
    keep_alpha_begin();
    Font faces[3] = { pv.m24, pv.m48, pv.m96 };
    sch_view_draw(sheet_area, t.texture.width / sheet_area.width, !pv.paper, faces, 3);
    keep_alpha_end();
    EndTextureMode();
}
static BoardKey board_key(void)
{
    BoardKey k;
    memset(&k, 0, sizeof k);
    k.board = pv.board;
    k.net = pv.net;
    k.line = pv.line;
    k.marked = pv.marked;
    k.view = pv.view;
    return k;
}
static bool same_board_key(const BoardKey *a, const BoardKey *b)
{
    return a->board == b->board && a->net == b->net && a->line == b->line && a->marked == b->marked && pcb_view_same(&a->view, &b->view);
}
/* Draws what the tab shows when it changed: the 1:1 moving picture now, the sharp one once the view
 * has rested for pcb.settle_ms (at full detail from pcb.full_px_per_mm up). A script's change draws
 * the sharp one at once, so a test's pictures do not depend on time. */
static void prepare_views(double now)
{
    double settle = lab_quality("pcb.settle_ms", 200) / 1000.0;
    if (pv.tab == TAB_BOARD && pv.have[pv.board]) {
        ViewPair *p = &pv.board_tex;
        make_pair(p, board_area);
        BoardKey key = board_key();
        bool changed = !same_board_key(&key, &pv.board_drawn);
        if (changed) {
            pv.board_drawn = key;
            p->rest_valid = p->move_valid = false;
            p->changed = now;
        }
        float px_per_mm = board_area.height / fmaxf(pv.view.span, .001f);
        const PcbBoard *sharp = px_per_mm < lab_quality("pcb.full_px_per_mm", 12) ? &pv.mid[pv.board] : board();
        if (!p->rest_valid && (pv.immediate || now - p->changed >= settle)) {
            render_board(p->rest, sharp, false);
            p->rest_valid = true;
        } else if (!p->rest_valid && !p->move_valid) {
            render_board(p->move, &pv.mid[pv.board], true);
            p->move_valid = true;
        }
    } else if (pv.tab == TAB_SCHEMATICS) {
        ViewPair *p = &pv.sheet_tex;
        make_pair(p, sheet_area);
        SheetKey key = { pv.board, pv.sheet, pv.paper, pv.sheet_moves };
        if (memcmp(&key, &pv.sheet_drawn, sizeof key)) {
            pv.sheet_drawn = key;
            p->rest_valid = p->move_valid = false;
            p->changed = now;
        }
        if (!p->rest_valid && (pv.immediate || now - p->changed >= settle)) {
            render_sheet(p->rest);
            p->rest_valid = true;
        } else if (!p->rest_valid && !p->move_valid) {
            render_sheet(p->move);
            p->move_valid = true;
        }
    }
    pv.immediate = false;
}

/* ---- the SCHEMATICS and BOM tabs: their steps ---- */
static void choose_sheet(int index)
{
    int count = sch_sheet_count();
    if (count < 1) return;
    pv.sheet = pcb_wrap(index, count);
    sch_select(pv.sheet);
    fit_sheet();
}
static int bom_lines(void) { return bom() ? bom()->line_count : 0; }
static void choose_line(int line)
{
    int count = bom_lines();
    if (count < 1) return;
    pv.line = pcb_wrap(line, count);
    if (pv.line < pv.top) pv.top = pv.line;                       /* the list follows the chosen line */
    if (pv.line >= pv.top + BOM_ROWS) pv.top = pv.line - BOM_ROWS + 1;
}
static const BomLine *chosen_line(void)
{
    const Bom *m = bom();
    return m && m->line_count ? &m->lines[m->order[pcb_wrap(pv.line, m->line_count)]] : NULL;
}
/* The chosen line's parts outlined on the copper: the BOARD tab, from the top. */
static void mark_parts(void)
{
    if (!chosen_line() || !pv.have[pv.board]) return;
    pv.tab = TAB_BOARD;
    release_net();
    choose_layer(0);
    view_mode(MODE_TOP);
    pv.marked = true;
}
static void reset_view(void)
{
    if (!pv.have[pv.board]) return;
    release_net();
    pv.marked = false;
    pcb_view_reset(&pv.view, board());
    pv.view.substrate = pv.view.grid = false;
    choose_layer(0);
    view_mode(MODE_TOP);
}
/* One dial step (or arrow key) on the tab shown: the copper layer, the sheet or the BOM line, round. */
static void step(int n)
{
    if (!n) return;
    if (pv.tab == TAB_BOARD && pv.have[pv.board]) {
        choose_layer(pcb_wrap(pv.layer + n, board()->copper_count + 1));
    } else if (pv.tab == TAB_SCHEMATICS) choose_sheet(pv.sheet + n);
    else if (pv.tab == TAB_BOM) choose_line(pv.line + n);
}
static void step_to(bool last)   /* Home, End */
{
    if (pv.tab == TAB_BOARD && pv.have[pv.board]) choose_layer(last ? board()->copper_count : 0);
    else if (pv.tab == TAB_SCHEMATICS) choose_sheet(last ? sch_sheet_count() - 1 : 0);
    else if (pv.tab == TAB_BOM) choose_line(last ? bom_lines() - 1 : 0);
}
static void set_tab(int tab)
{
    pv.tab = pcb_wrap(tab, TABS);
    if (pv.tab == TAB_SCHEMATICS && sch_open(board_names[pv.board].id) && sch_sheet() != pv.sheet) choose_sheet(pv.sheet);
}

/* The note chip over the copper while a BOM line's parts are marked: "9 x 10k   CLEAR"; a click ends the marks. */
static const char *note_words(void)
{
    const BomLine *line = chosen_line();
    return line ? TextFormat("%d x %s", line->quantity, fit(line->field[BOM_VALUE][0] ? line->field[BOM_VALUE] : line->field[BOM_COMMENT], 18)) : "";
}
static Rectangle note_chip(void) { return (Rectangle){ 52, 364, (points(note_words()) + 8) * pv.cw24 + 32, 40 }; }

/* ---- input ---- */
static void board_input(Vector2 mouse, bool press, bool shift)
{
    if (!pv.have[pv.board]) return;
    const PcbBoard *b = board();
    if (press) {
        if (inside(mouse, layer_chip(0))) choose_layer(0);
        for (int k = 1; k <= b->copper_count; k++)
            if (inside(mouse, layer_chip(k))) choose_layer(k);
        for (int m = 0; m < MODES; m++)
            if (inside(mouse, mode_chip(m))) { if (m == MODE_RESET) reset_view(); else view_mode(m); }
        bool *shows[4] = { &pv.view.pours, &pv.view.pads, &pv.view.holes, &pv.view.labels };
        for (int k = 0; k < 4; k++)
            if (inside(mouse, show_chip(k))) *shows[k] = !*shows[k];
        if (pv.marked && inside(mouse, note_chip())) pv.marked = false;   /* the note chip ends the marks */
    }
    /* the copper: drag orbits (Shift or the right button pans), a click picks, the wheel zooms */
    if (pv.dragging) {
        Vector2 delta = Vector2Subtract(mouse, pv.last_mouse);
        if (Vector2Distance(mouse, pv.press_at) > 3) pv.moved = true;
        if (pv.moved && (delta.x || delta.y)) {
            if (shift || pv.drag_button == MOUSE_BUTTON_RIGHT) pcb_view_pan(&pv.view, board_area, delta);
            else pcb_view_orbit(&pv.view, delta);
        }
        if (IsMouseButtonReleased(pv.drag_button)) {
            if (!pv.moved && pv.drag_button == MOUSE_BUTTON_LEFT) {
                int net = pick(mouse);
                if (net < 0 || net == pv.net) release_net();          /* off copper, or the same net again: none */
                else light_net(net);
            }
            pv.dragging = false;
        }
    }
    if (inside(mouse, board_area)) {
        float wheel = GetMouseWheelMove();
        if (wheel) pcb_view_zoom(&pv.view, board_area, mouse, wheel);
        /* the net under a resting pointer, once */
        bool still = mouse.x == pv.last_mouse.x && mouse.y == pv.last_mouse.y;
        bool held = IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
        if (still && !held && (mouse.x != pv.hover_at.x || mouse.y != pv.hover_at.y)) {
            pv.hover_net = pick(mouse);
            pv.hover_at = mouse;
        }
    } else pv.hover_net = -1;
}
static void sheet_input(Vector2 mouse, bool press)
{
    if (press) {
        for (int i = 0; i < sch_sheet_count() && i < SHEET_ROWS; i++)
            if (inside(mouse, sheet_row(i)) && i != pv.sheet) choose_sheet(i);
        if (inside(mouse, fit_chip)) fit_sheet();
        if (inside(mouse, paper_chip)) pv.paper = !pv.paper;
    }
    if (pv.dragging) {
        Vector2 delta = Vector2Subtract(mouse, pv.last_mouse);
        if (Vector2Distance(mouse, pv.press_at) > 3) pv.moved = true;
        if (pv.moved && (delta.x || delta.y)) { sch_view_pan(delta); pv.sheet_moves++; }
        if (IsMouseButtonReleased(pv.drag_button)) pv.dragging = false;
    }
    float wheel = GetMouseWheelMove();
    if (wheel && inside(mouse, sheet_area)) { sch_view_zoom(mouse, powf(1.15f, wheel), 8); pv.sheet_moves++; }
}
static void bom_input(Vector2 mouse, bool press)
{
    const Bom *m = bom();
    if (!m || !m->line_count) return;
    if (press) {
        static const int sorts[5] = { BOM_SORT_QTY, BOM_SORT_VALUE, BOM_SORT_COMMENT, BOM_SORT_FOOTPRINT, BOM_SORT_PARTS };
        for (int c = 0; c < 5; c++) {
            float x0 = c == 0 ? bom_table.x : bom_col_x[c] - 16, x1 = c == 4 ? bom_table.x + bom_table.width : bom_col_x[c + 1] - 16;
            if (!inside(mouse, (Rectangle){ x0, bom_table.y, x1 - x0, BOM_HEAD_H })) continue;
            const BomLine *was = chosen_line();
            bool descending = m->sort == sorts[c] ? !m->descending : false;
            bom_sort(&pv.bom[pv.board], sorts[c], descending);
            for (int k = 0; k < m->line_count; k++)               /* the chosen line stays chosen */
                if (&m->lines[m->order[k]] == was) { pv.line = k; break; }
            choose_line(pv.line);
        }
        for (int k = 0; k < BOM_ROWS && pv.top + k < m->line_count; k++)
            if (inside(mouse, bom_row(k))) {
                if (pv.top + k == pv.line) mark_parts();           /* a click on the chosen line: on the board */
                else choose_line(pv.top + k);
            }
        if (inside(mouse, bom_button)) mark_parts();
        if (pv.sheet_link_index >= 0 && inside(mouse, pv.sheet_link)) {
            set_tab(TAB_SCHEMATICS);
            choose_sheet(pv.sheet_link_index);
        }
    }
    float wheel = GetMouseWheelMove();
    if (wheel && inside(mouse, bom_table)) {
        int most = m->line_count > BOM_ROWS ? m->line_count - BOM_ROWS : 0;
        pv.top = (int)Clamp((float)(pv.top - (int)wheel * 3), 0, (float)most);
    }
}
static void keys(void)
{
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (IsKeyPressed(KEY_DOWN)) step(1);
    if (IsKeyPressed(KEY_UP)) step(-1);
    if (IsKeyPressed(KEY_PAGE_DOWN)) step(10);
    if (IsKeyPressed(KEY_PAGE_UP)) step(-10);
    if (IsKeyPressed(KEY_HOME)) step_to(false);
    if (IsKeyPressed(KEY_END)) step_to(true);
    if (IsKeyPressed(KEY_RIGHT)) { if (shift) select_board(pv.board + 1); else set_tab(pv.tab + 1); }
    if (IsKeyPressed(KEY_LEFT)) { if (shift) select_board(pv.board - 1); else set_tab(pv.tab - 1); }
    if ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) && pv.tab == TAB_BOM) mark_parts();
}

/* ---- the tool (talk_tool.h) ---- */
static void open_window(bool open)
{
    if (open == pv.open) return;
    pv.open = open;
    pv.dragging = pv.pressed_in = false;
    if (!open) return;
    borrow_boards();
    /* opened on another slide than last time, on a hardware slide: that slide's board */
    if (strcmp(pv.slide, pv.opened_on)) {
        const char *id = pcb_board_for_slide(pv.slide);
        for (int i = 0; id && i < BOARDS; i++)
            if (!strcmp(board_names[i].id, id) && i != pv.board) select_board(i);
        snprintf(pv.opened_on, sizeof pv.opened_on, "%s", pv.slide);
    }
    if (pv.have[pv.board] && !pv.view.span) select_board(pv.board);
}
static const TalkTool tool = {
    "pcb", pcb_view_set_button, pcb_view_update, pcb_view_escape, pcb_view_wants_keys,
    pcb_view_is_open, pcb_view_set_open, pcb_view_draw,
};
const TalkTool *pcb_view_tool(void) { return &tool; }
void pcb_view_set_button(Rectangle where, bool shown) { pv.button = where; pv.button_shown = shown; }
bool pcb_view_escape(void)
{
    if (!pv.open) return false;
    open_window(false);
    return true;
}
bool pcb_view_wants_keys(void) { return false; }   /* the arrows are not the talk's while the window is open (talk_controls.c) */
bool pcb_view_is_open(void) { return pv.open; }
void pcb_view_set_open(bool open) { open_window(open); }

bool pcb_view_update(Vector2 mouse, bool blocked)
{
    double now = GetTime();
    pv.now = now;
    pv.blocked = blocked;
    bool press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT), press_right = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    bool held = IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
    bool on_button = pv.button_shown && inside(mouse, pv.button);
    bool owned;
    if (blocked) {
        if (!held) pv.pressed_in = pv.dragging = false;
        owned = pv.pressed_in && held;
    } else if (press && on_button) {
        open_window(!pv.open);
        pv.pressed_in = true;
        owned = true;
    } else if (!pv.open) {
        if (!held) pv.pressed_in = false;
        owned = on_button || (pv.pressed_in && held);
    } else {
        bool over = inside(mouse, win);
        if (press || press_right) pv.pressed_in = over;
        if (!held && !pv.dragging) pv.pressed_in = false;
        keys();
        if ((press || press_right) && over) {
            if (press && inside(mouse, close_box)) open_window(false);
            for (int i = 0; press && i < BOARDS; i++)
                if (inside(mouse, card_rect(i)) && i != pv.board) select_board(i);
            for (int t = 0; press && t < TABS; t++)
                if (inside(mouse, tab_rect(t))) set_tab(t);
            Rectangle view = pv.tab == TAB_BOARD ? board_area : sheet_area;
            if (pv.tab != TAB_BOM && inside(mouse, view)) {
                pv.dragging = true;
                pv.moved = false;
                pv.drag_button = press ? MOUSE_BUTTON_LEFT : MOUSE_BUTTON_RIGHT;
                pv.press_at = mouse;
            }
        }
        if (pv.open) {
            bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            if (pv.tab == TAB_BOARD) board_input(mouse, press && over, shift);
            else if (pv.tab == TAB_SCHEMATICS) sheet_input(mouse, press && over);
            else bom_input(mouse, press && over);
        }
        if (pv.dragging && !IsMouseButtonDown(pv.drag_button)) pv.dragging = false;   /* released, whatever the tab is now */
        owned = over || on_button || (pv.pressed_in && held) || pv.dragging;          /* the X's click too */
    }
    if (pv.open) prepare_views(now);
    pv.last_mouse = mouse;
    return owned;
}

/* ---- drawing ---- */
/* The knob: a ring of 24 detents (every sixth longer, the real encoder's 24 a turn) and a pointer that
 * turns 15 degrees a detent; the ring is mint for 0.3 s after a detent, the centre gold after a push. */
static void knob(float cx, float cy, float r)
{
    bool live = pv.live;
    bool turned = pv.now - pv.turned_at < .3, pushed = pv.now - pv.pushed_at < .3;
    Color ring = !live ? c_knob_off : turned ? c_mint : c_muted;
    if (pushed) DrawCircleV((Vector2){ cx, cy }, r - 4, c_gold_fill);
    DrawRing((Vector2){ cx, cy }, r - 3, r, 0, 360, 48, ring);
    for (int k = 0; k < 24; k++) {
        float a = (k * 15 - 90) * DEG2RAD, len = k % 6 ? 4 : 7;
        Color tick = !live ? c_off_line : k % 6 ? c_rule : c_muted;
        DrawLineEx((Vector2){ cx + cosf(a) * (r + 2), cy + sinf(a) * (r + 2) },
                   (Vector2){ cx + cosf(a) * (r + 2 + len), cy + sinf(a) * (r + 2 + len) }, 1.5f, tick);
    }
    float a = (pcb_wrap(pv.knob, 24) * 15 - 90) * DEG2RAD;     /* the pointer, from near the centre to the ring */
    DrawLineEx((Vector2){ cx + cosf(a) * r * .15f, cy + sinf(a) * r * .15f }, (Vector2){ cx + cosf(a) * (r - 4), cy + sinf(a) * (r - 4) },
               3, !live ? c_knob_off : pushed ? c_gold : c_mint);
}
static void scale_bar(void)
{
    float mm_per_px = pv.view.span / board_area.height, wanted = mm_per_px * 140;
    float unit = powf(10, floorf(log10f(fmaxf(wanted, .001f))));
    if (wanted / unit >= 5) unit *= 5;
    else if (wanted / unit >= 2) unit *= 2;
    float length = roundf(unit / mm_per_px), x = 56, y = 1052;
    const char *label = TextFormat("%g mm", unit);
    DrawRectangle((int)x - 12, (int)y - 26, (int)length + 24 + 12 + points(label) * (int)pv.cw22, 44, c_view);
    DrawRectangle((int)x, (int)y - 1, (int)length, 2, c_muted);
    DrawRectangle((int)x - 1, (int)y - 7, 2, 14, c_muted);
    DrawRectangle((int)(x + length) - 1, (int)y - 7, 2, 14, c_muted);
    t22(label, x + length + 12, y - 12, c_muted);
}
static void fact_row(const char *label, const char *value, float y)
{
    t22(label, 1064, y + 2, c_muted);
    t24(value, 1174, y, c_ink);
}
/* The chosen line's parts on the copper: the box around each part's pads, grown 0.45 mm, in gold; up
 * to 16 parts get their designator above the box, else below, else none when another is in the way. */
static void draw_marks(void)
{
    const Bom *m = bom();
    const BomLine *line = chosen_line();
    const PcbBoard *b = board();
    if (!m || !line) return;
    Camera3D camera = pcb_camera(&pv.view, board_area.width / board_area.height);
    int top = copper_index(b, 0), bottom = copper_index(b, b->copper_count - 1);
    BeginScissorMode((int)board_area.x + 1, (int)board_area.y + 1, (int)board_area.width - 2, (int)board_area.height - 2);
    bool queued = queue.on;
    queue.on = false;                                  /* the designators are clipped with the outlines: drawn now */
    Rectangle placed[16];
    int placed_count = 0;
    for (int i = 0; i < line->quantity; i++) {
        const BomPart *p = &m->parts[line->first + i];
        float z = top >= 0 ? pcb_layer_z(b, &pv.view, p->bottom && bottom >= 0 ? bottom : top) : 0, g = .45f;
        Vector3 corner[4] = { { p->x0 - g, p->y0 - g, z }, { p->x1 + g, p->y0 - g, z }, { p->x1 + g, p->y1 + g, z }, { p->x0 - g, p->y1 + g, z } };
        Vector2 s[4];
        float top_y = 1e9f, bottom_y = -1e9f, mid_x = 0;
        for (int k = 0; k < 4; k++) {
            s[k] = GetWorldToScreenEx(corner[k], camera, (int)board_area.width, (int)board_area.height);
            s[k].x += board_area.x;
            s[k].y += board_area.y;
            top_y = fminf(top_y, s[k].y);
            bottom_y = fmaxf(bottom_y, s[k].y);
            mid_x += s[k].x / 4;
        }
        for (int k = 0; k < 4; k++) DrawLineEx(s[k], s[(k + 1) % 4], 2.5f, c_gold);
        if (line->quantity > 16) continue;
        float w = points(p->designator) * pv.cw22 + 10;
        Rectangle spot[2] = { { floorf(mid_x - w / 2), floorf(top_y - 30), w, 26 }, { floorf(mid_x - w / 2), floorf(bottom_y + 4), w, 26 } };
        for (int k = 0; k < 2; k++) {
            bool clear = true;
            for (int q = 0; q < placed_count; q++) clear = clear && !CheckCollisionRecs(spot[k], placed[q]);
            if (!clear) continue;
            DrawRectangleRec(spot[k], c_view);
            t22(p->designator, spot[k].x + 5, spot[k].y + 2, c_gold);
            placed[placed_count++] = spot[k];
            break;
        }
    }
    EndScissorMode();
    queue.on = queued;
}
static void draw_board_tab(Vector2 mouse)
{
    if (!pv.have[pv.board]) {
        DrawRectangleRec(board_area, c_view);
        DrawRectangleLinesEx(board_area, 1, c_rule);
        t24("BOARD NOT LOADED", board_area.x + 32, board_area.y + 32, c_gold);
        t22("The scenes have not loaded this board's copper:", board_area.x + 32, board_area.y + 72, c_muted);
        t22(TextFormat("visual_lab/assets/boards/%s.pcbviz", board_names[pv.board].id), board_area.x + 32, board_area.y + 102, c_muted);
        return;
    }
    const PcbBoard *b = board();
    /* the layer row, with the knob that steps along it, and the views */
    knob(64, 326, 17);
    t22("COPPER", 100, 315, c_muted);
    chip(layer_chip(0), "ALL", pv.layer == 0, true, mouse, NULL);
    for (int k = 1; k <= b->copper_count && k <= 5; k++) {
        int index = copper_index(b, k - 1);
        const char *where = k == 1 ? "TOP" : k == b->copper_count ? "BOTTOM" : "INNER";
        chip(layer_chip(k), TextFormat("L%d %s", k, where), pv.layer == k, true, mouse, &b->layers[index].color);
    }
    static const char *const modes[MODES] = { "TOP", "3D", "EXPLODED", "RESET" };
    bool flat = fabsf(pv.view.tilt) < .01f, apart = pv.view.separation > .01f;
    bool lit[MODES] = { flat && !apart, !flat && !apart, apart, false };
    for (int m = 0; m < MODES; m++) chip(mode_chip(m), modes[m], lit[m], true, mouse, NULL);
    /* the copper */
    ViewPair *p = &pv.board_tex;
    if (p->rest_valid) copy_texture(p->rest.texture, board_area);
    else if (p->move_valid) copy_texture(p->move.texture, board_area);
    else DrawRectangleRec(board_area, c_view);
    DrawRectangleLinesEx(board_area, 1, c_rule);
    if (pv.marked) draw_marks();
    scale_bar();
    if (pv.marked && chosen_line()) {
        const char *what = note_words();
        Rectangle note = note_chip();
        DrawRectangleRec(note, inside(mouse, note) && !pv.blocked ? c_gold_hover : c_gold_fill);
        DrawRectangleLinesEx(note, 2, c_gold);
        t24(what, note.x + 16, note.y + 8, c_gold);
        t24("CLEAR", note.x + note.width - 16 - 5 * pv.cw24, note.y + 8, c_gold);
    } else if (apart) {
        const char *note = TextFormat("EXPLODED: the layers are drawn %.0f mm apart", EXPLODED_MM);
        DrawRectangle(52, 366, points(note) * (int)pv.cw22 + 8, 30, c_view);
        t22(note, 56, 372, c_gold);
    }
    if (inside(mouse, board_area) && !pv.blocked) {
        Vector2 at = pcb_pointer(&pv.view, board_area, mouse);
        const char *s = TextFormat("X %.2f  Y %.2f mm", at.x + b->origin_x, at.y + b->origin_y);
        float w = points(s) * pv.cw22;
        DrawRectangle((int)(1016 - w - 12), 1028, (int)w + 24, 34, c_view);
        t22(s, 1016 - w, 1034, c_muted);
    }
    /* the facts beside it */
    float x = side_area.x + 16, right = side_area.x + side_area.width - 16;
    text_out(&pv.body, board_names[pv.board].name, (Vector2){ 1064, 364 }, 40, .5f, c_ink);
    t22(fit(pv.pcbdoc[pv.board], 48), 1064, 414, c_muted);
    DrawRectangle((int)x, 450, (int)(right - x), 1, c_rule);
    float w = b->x1 - b->x0, h = b->y1 - b->y0;
    fact_row("SIZE", TextFormat("%.1f x %.1f mm", w, h), 462);
    fact_row("PARTS", TextFormat("%s      NETS  %s", count_text(b->component_count), count_text(b->net_count)), 496);
    fact_row("ROUTING", TextFormat("%s tracks  %s vias", count_text(pv.routing), count_text(b->vias)), 530);
    fact_row("", TextFormat("%s pads", count_text(b->pads)), 564);
    DrawRectangle((int)x, 604, (int)(right - x), 1, c_rule);
    t22("LAYER", 1064, 616, c_muted);
    t22("TRACKS", 1314, 616, c_muted);
    t22("POUR", 1400, 616, c_muted);
    for (int rank = 0; rank < b->copper_count && rank < 8; rank++) {
        int l = copper_index(b, rank);
        float ry = 648 + 34.0f * rank;
        bool on = pv.layer == 0 || pv.layer == rank + 1;
        Color c = on ? c_ink : c_muted;
        if (pv.layer == rank + 1) DrawRectangle(1056, (int)ry - 4, 500, 32, c_active);
        DrawRectangle(1064, (int)ry + 2, 6, 20, on ? b->layers[l].color : Fade(b->layers[l].color, .45f));
        t24(TextFormat("L%d", rank + 1), 1080, ry, c);
        t24(fit(b->layers[l].name, 18), 1120, ry, c);
        t24_right(count_text(pv.facts[rank].tracks), 1374, ry, c);
        if (pv.facts[rank].pour >= 0) t24(fit(pcb_net_name(b, pv.facts[rank].pour), 15), 1400, ry, c);
    }
    float ny = 648 + 34.0f * (b->copper_count < 8 ? b->copper_count : 8) + 6;
    DrawRectangle((int)x, (int)ny, (int)(right - x), 1, c_rule);
    t22("NET", 1064, ny + 12, c_muted);
    if (pv.net >= 0) {
        big(fit(pcb_net_name(b, pv.net), 21), 1064, ny + 40, 44, c_gold);
        char on[48] = "";
        for (int k = 0; k < b->copper_count && k < 8; k++)
            if (pv.net_layers & (1u << k)) snprintf(on + strlen(on), sizeof on - strlen(on), " L%d", k + 1);
        t22(TextFormat("%d tracks  %d pads  %d vias  on%s", pv.net_tracks, pv.net_pads, pv.net_vias, on), 1064, ny + 94, c_ink);
    } else if (pv.hover_net >= 0) {
        big(fit(pcb_net_name(b, pv.hover_net), 21), 1064, ny + 40, 44, c_ink);
        t22("under the pointer: click to light it", 1064, ny + 94, c_muted);
    } else {
        t22("Click copper to light its net:", 1064, ny + 44, c_ink);
        t22("every track, pad, via and pour on it.", 1064, ny + 74, c_ink);
    }
    t22("SHOW", 1064, 942, c_muted);
    static const char *const shows[4] = { "POURS", "PADS + VIAS", "DRILL HOLES", "SILK" };
    bool on[4] = { pv.view.pours, pv.view.pads, pv.view.holes, pv.view.labels };
    for (int k = 0; k < 4; k++) chip(show_chip(k), shows[k], on[k], true, mouse, NULL);
}
static void draw_schematics_tab(Vector2 mouse)
{
    Rectangle l = sheet_list;
    DrawRectangleRec(l, c_panel);
    DrawRectangleLinesEx(l, 1, c_rule);
    knob(64, 328, 15);
    t22("SHEETS", 96, 317, c_muted);
    int count = sch_sheet_count();
    if (count < 1) {
        DrawRectangleRec(sheet_area, c_view);
        DrawRectangleLinesEx(sheet_area, 1, c_rule);
        t24("NO SHEETS", sheet_area.x + 32, sheet_area.y + 32, c_gold);
        t22(TextFormat("visual_lab/assets/schematics/%s.index.tsv could not be read.", board_names[pv.board].id),
            sheet_area.x + 32, sheet_area.y + 72, c_muted);
        return;
    }
    t22_right(TextFormat("%d of %d", pv.sheet + 1, count), 382, 317, c_muted);
    for (int i = 0; i < count && i < SHEET_ROWS; i++) {
        Rectangle r = sheet_row(i);
        bool on = i == pv.sheet, over = !pv.blocked && inside(mouse, r);
        if (on || over) DrawRectangleRec((Rectangle){ r.x + 1, r.y, r.width - 2, r.height }, on ? c_active : c_hover);
        if (on) DrawRectangle((int)r.x + 1, (int)r.y, 4, (int)r.height, c_mint);
        t24(TextFormat("%d", i + 1), 52, r.y + 10, on ? c_mint : c_muted);
        t24(fit(sch_sheet_name(i), 29), 92, r.y + 10, on ? c_mint : c_ink);
    }
    DrawRectangle(50, 878, 332, 1, c_rule);
    t22(fit(TextFormat("%s.SchDoc", sch_sheet_name(pv.sheet)), 33), 52, 890, c_ink);
    t22(TextFormat("%s lines, boxes and texts", count_text(sch_sheet_items())), 52, 920, c_muted);
    t22(TextFormat("zoom %.0f %%", sch_view_scale() * 100), 52, 950, c_muted);
    chip(fit_chip, "FIT", false, true, mouse, NULL);
    chip(paper_chip, "PAPER", pv.paper, true, mouse, NULL);
    ViewPair *p = &pv.sheet_tex;
    if (p->rest_valid) copy_texture(p->rest.texture, sheet_area);
    else if (p->move_valid) copy_texture(p->move.texture, sheet_area);
    else DrawRectangleRec(sheet_area, c_view);
    DrawRectangleLinesEx(sheet_area, 1, c_rule);
}
/* The bytes of the next line of p at most chars characters long, broken after a word when one fits
 * (UTF-8: characters are code points, never cut in two). */
static int line_bytes(const char *p, int chars)
{
    int bytes = 0, seen = 0, space = -1;
    while (p[bytes]) {
        if (((unsigned char)p[bytes] & 0xC0) != 0x80) {
            if (seen == chars) return space > 0 ? space : bytes;
            if (p[bytes] == ' ') space = bytes;
            seen++;
        }
        bytes++;
    }
    return bytes;
}
/* One labelled row of the BOM detail, the value wrapped at chars characters a line; nothing when the
 * files hold no such field. Returns the row's rectangle. */
static Rectangle detail_row(const char *label, const char *value, float *y, int chars, float bottom)
{
    Rectangle r = { 1116, *y - 4, 440, 0 };
    if (!value || !*value) return r;
    t22(label, 1124, *y + 1, c_muted);
    const char *p = value;
    while (*p && *y + 28 <= bottom) {
        int cut = line_bytes(p, chars);
        char text[200];
        snprintf(text, sizeof text, "%.*s", cut, p);
        t22(text, 1274, *y + 1, c_ink);
        *y += 28;
        p += cut;
        while (*p == ' ') p++;
    }
    *y += 8;
    r.height = *y - 4 - r.y;
    return r;
}
static void draw_bom_tab(Vector2 mouse)
{
    const Bom *m = bom();
    Rectangle t = bom_table;
    DrawRectangleRec(t, c_panel);
    DrawRectangleLinesEx(t, 1, c_rule);
    DrawRectangleRec(bom_detail, c_panel);
    DrawRectangleLinesEx(bom_detail, 1, c_rule);
    if (!m || !m->line_count) {
        t24("NO BILL OF MATERIALS", t.x + 24, t.y + 24, c_gold);
        t22(TextFormat("visual_lab/assets/bom/%s.bom.tsv: %s", board_names[pv.board].id,
                       pv.bom[pv.board].error[0] ? pv.bom[pv.board].error : "not loaded"), t.x + 24, t.y + 64, c_muted);
        pv.sheet_link_index = -1;
        return;
    }
    /* the head: a click sorts by that column, again reverses; the triangle shows the order */
    static const char *const heads[5] = { "QTY", "VALUE", "COMMENT", "FOOTPRINT", "PARTS" };
    static const int sorts[5] = { BOM_SORT_QTY, BOM_SORT_VALUE, BOM_SORT_COMMENT, BOM_SORT_FOOTPRINT, BOM_SORT_PARTS };
    DrawRectangle((int)t.x + 1, (int)t.y + 1, (int)t.width - 2, BOM_HEAD_H - 1, c_band);
    DrawRectangle((int)t.x, (int)t.y + BOM_HEAD_H, (int)t.width, 1, c_rule);
    for (int c = 0; c < 5; c++) {
        bool on = m->sort == sorts[c];
        float x = c == 0 ? bom_col_x[0] - 3 * pv.cw22 : bom_col_x[c];
        t22(heads[c], x, t.y + 11, on ? c_mint : c_muted);
        if (on) {
            float ax = x - 16, ay = t.y + 22;
            if (m->descending) DrawTriangle((Vector2){ ax, ay - 4 }, (Vector2){ ax + 5, ay + 5 }, (Vector2){ ax + 10, ay - 4 }, c_mint);
            else DrawTriangle((Vector2){ ax, ay + 4 }, (Vector2){ ax + 10, ay + 4 }, (Vector2){ ax + 5, ay - 5 }, c_mint);
        }
    }
    /* the lines */
    for (int k = 0; k < BOM_ROWS && pv.top + k < m->line_count; k++) {
        int index = pv.top + k;
        const BomLine *line = &m->lines[m->order[index]];
        Rectangle r = bom_row(k);
        bool on = index == pv.line, over = !pv.blocked && inside(mouse, r);
        if (on) DrawRectangleRec(r, c_active);
        else if (over) DrawRectangleRec(r, c_hover);
        else if (index % 2) DrawRectangleRec(r, c_stripe);
        if (on) DrawRectangle((int)r.x, (int)r.y, 4, (int)r.height, c_mint);
        bool dnp = !strcmp(line->field[BOM_VALUE], "DNP") || !strcmp(line->field[BOM_COMMENT], "DNP");
        Color first = on ? c_mint : dnp ? c_muted : c_ink, second = on ? c_mint : c_muted;
        float y = r.y + 5;
        t24_right(TextFormat("%d", line->quantity), bom_col_x[0], y, first);
        t24(fit(line->field[BOM_VALUE], bom_col_chars[1]), bom_col_x[1], y, first);
        t24(fit(line->field[BOM_COMMENT], bom_col_chars[2]), bom_col_x[2], y, second);
        t24(fit(line->field[BOM_FOOTPRINT], bom_col_chars[3]), bom_col_x[3], y, second);
        char refs[64];
        bom_designators(m, line, refs, bom_col_chars[4]);
        t24(refs, bom_col_x[4], y, first);
    }
    if (m->line_count > BOM_ROWS) {   /* the scroll bar */
        Rectangle bar = { 1083, 350, 10, BOM_ROWS * BOM_ROW_H - 4 };
        float h = bar.height * BOM_ROWS / m->line_count, y = bar.y + (bar.height - h) * pv.top / (m->line_count - BOM_ROWS);
        DrawRectangleRec(bar, c_off);
        DrawRectangleRec((Rectangle){ bar.x + 2, floorf(y), 6, floorf(h) }, c_rule);
    }
    /* the count line */
    float fy = t.y + t.height - 44;
    DrawRectangle((int)t.x, (int)fy, (int)t.width, 1, c_rule);
    knob(64, 1052, 13);
    t22(TextFormat("LINE %d OF %d", pv.line + 1, m->line_count), 92, 1041, c_mint);
    t22_right(TextFormat("%d parts on the board   maker named on %d, part number on %d", m->part_count, m->has[BOM_MAKER], m->has[BOM_PART]),
              1080, 1041, c_muted);
    /* the chosen line: every field the files hold */
    const BomLine *line = chosen_line();
    float x = 1124, y = 318, bottom = bom_button.y - 12;
    t22(TextFormat("%d x", line->quantity), x, y, c_muted);
    const char *value = line->field[BOM_VALUE][0] ? line->field[BOM_VALUE] : line->field[BOM_COMMENT];
    if (points(value) <= 21) big(value, x, 346, 44, c_gold);     /* m48 at 44 px holds 21 characters in 424 px, at 30 px 32 */
    else big(fit(value, 32), x, 354, 30, c_gold);
    y = 404;
    if (line->field[BOM_DESCRIPTION][0]) {
        const char *p = line->field[BOM_DESCRIPTION];   /* five lines of 42 characters; the fifth ends in "..." when cut */
        for (int lines = 0; *p && lines < 5; lines++) {
            int cut = line_bytes(p, 42);
            char text[200];
            snprintf(text, sizeof text, "%.*s", cut, p);
            t22(lines == 4 && p[cut] ? fit(TextFormat("%s %s", text, p + cut), 42) : text, x, y, c_ink);
            y += 28;
            p += cut;
            while (*p == ' ') p++;
        }
        y += 8;
    }
    DrawRectangle((int)x, (int)y, 424, 1, c_rule);
    y += 14;
    if (strcmp(line->field[BOM_COMMENT], value)) detail_row("COMMENT", line->field[BOM_COMMENT], &y, 27, bottom);
    detail_row("FOOTPRINT", line->field[BOM_FOOTPRINT], &y, 27, bottom);
    detail_row("MAKER", line->field[BOM_MAKER], &y, 27, bottom);
    detail_row("PART NUMBER", line->field[BOM_PART], &y, 27, bottom);
    if (line->purchased && y + 28 <= bottom) {   /* CONTRACT.md ruling 49: the Altium file has none */
        t22("* from the purchase list", 1274, y - 7, c_muted);      /* 27 characters fit the column */
        y += 26;
    }
    if (line->field[BOM_SUPPLIER][0])
        detail_row("SUPPLIER", TextFormat("%s %s", line->field[BOM_SUPPLIER], line->field[BOM_SUPPLIER_PART]), &y, 27, bottom);
    /* the sheets and the sides its parts are on */
    char sheets[200] = "";
    int top = 0, under = 0;
    pv.sheet_link_index = -1;
    for (int i = 0; i < line->quantity; i++) {
        const BomPart *p = &m->parts[line->first + i];
        if (p->bottom) under++;
        else top++;
        if (p->sheet[0] && !strstr(sheets, p->sheet) && strlen(sheets) + strlen(p->sheet) + 3 < sizeof sheets)
            snprintf(sheets + strlen(sheets), sizeof sheets - strlen(sheets), "%s%s", sheets[0] ? ", " : "", p->sheet);
        if (pv.sheet_link_index < 0 && p->sheet[0] && sch_open(board_names[pv.board].id))
            for (int s = 0; s < sch_sheet_count(); s++)
                if (!strcmp(sch_sheet_name(s), p->sheet)) { pv.sheet_link_index = s; break; }
    }
    float sheet_y = y;
    pv.sheet_link = detail_row("SHEET", sheets, &y, 27, bottom);
    if (pv.sheet_link_index >= 0 && sheets[0] && !pv.blocked && inside(mouse, pv.sheet_link))
        DrawRectangle(1274, (int)sheet_y + 25, points(fit(sheets, 27)) * (int)pv.cw22, 2, c_mint);   /* it opens the sheet */
    detail_row("SIDE", top && under ? TextFormat("%d top, %d bottom", top, under) : top ? "top" : "bottom", &y, 27, bottom);
    /* all its designators, wrapped; what does not fit is counted */
    if (y + 28 <= bottom) {
        t22("PARTS", x, y + 1, c_muted);
        char text[64] = "";
        int col = 0, shown = 0;
        for (int i = 0; i < line->quantity;) {
            const char *name = m->parts[line->first + i].designator;
            int same = 1;
            while (i + same < line->quantity && !strcmp(m->parts[line->first + i + same].designator, name)) same++;
            char item[48];
            snprintf(item, sizeof item, same > 1 ? "%s x%d" : "%s", name, same);
            int n = points(item);
            if (col && col + 1 + n > 27) {
                if (y + 56 > bottom) break;                  /* the last line says how many more */
                t22(text, 1274, y + 1, c_ink);
                y += 28;
                text[0] = 0;
                col = 0;
            }
            snprintf(text + strlen(text), sizeof text - strlen(text), "%s%s", col ? " " : "", item);
            col += n + (col ? 1 : 0);
            shown += same;
            i += same;
        }
        if (text[0]) { t22(text, 1274, y + 1, c_ink); y += 28; }
        if (shown < line->quantity) t22(TextFormat("+%d more", line->quantity - shown), 1274, y + 1, c_muted);
    }
    gold_button(bom_button, "SHOW ON THE BOARD", mouse);
}

void pcb_view_draw(Vector2 mouse)
{
    if (!pv.open || !pv.fonts) return;
    if (pv.blocked) mouse = (Vector2){ -10000, -10000 };
    /* the frame, opaque over whatever the slide left in the canvas (its alpha too), then the rest with
     * the canvas alpha kept at that 255 */
    rlDrawRenderBatchActive();
    rlSetBlendMode(RL_BLEND_ALPHA);
    DrawRectangle((int)win.x - 1, (int)win.y - 1, (int)win.width + 2, (int)win.height + 2, c_rule);
    DrawRectangleRec(win, c_bg);
    keep_alpha_begin();
    queue.on = true;
    /* the title bar, as the source viewer's: name and place left, totals right */
    DrawRectangle((int)win.x, (int)win.y, (int)win.width, TOOL_WINDOW_TITLE_H, c_band);
    DrawRectangle((int)win.x, (int)win.y + TOOL_WINDOW_TITLE_H, (int)win.width, 1, c_rule);
    t24("PCB VIEWER", 48, 116, c_mint);
    t24("/", 168, 116, c_muted);
    t24(board_names[pv.board].title, 198, 116, c_ink);
    int sheets = 0, parts = 0, boms = 0;
    for (int i = 0; i < BOARDS; i++) {
        sheets += pv.sheets[i];
        if (pv.bom_loaded[i]) { parts += pv.bom[i].part_count; boms++; }
    }
    t24_right(boms == BOARDS ? TextFormat("%d boards   %d sheets   %d parts", BOARDS, sheets, parts) : TextFormat("%d boards   %d sheets", BOARDS, sheets),
              1483, 116, c_muted);
    bool over_close = !pv.blocked && inside(mouse, close_box);
    if (over_close) DrawRectangleRec(close_box, c_alarm);
    float cx = close_box.x + close_box.width / 2, cy = close_box.y + close_box.height / 2, k = 9;
    DrawLineEx((Vector2){ cx - k, cy - k }, (Vector2){ cx + k, cy + k }, 2.5f, over_close ? c_bg : c_ink);
    DrawLineEx((Vector2){ cx + k, cy - k }, (Vector2){ cx - k, cy + k }, 2.5f, over_close ? c_bg : c_ink);
    /* the five boards */
    for (int i = 0; i < BOARDS; i++) {
        Rectangle r = card_rect(i);
        bool on = i == pv.board, over = !pv.blocked && inside(mouse, r);
        DrawRectangleRec(r, on ? c_active : over ? c_hover : c_idle);
        DrawRectangleLinesEx(r, on ? 2 : 1, on ? c_mint : c_line);
        Rectangle picture = { r.x + 6, r.y + 6, 68, 68 };
        if (pv.card[i].id)      /* opaque: under the pass's blend its pixels arrive as they are, in the batch */
            DrawTexturePro(pv.card[i].texture, (Rectangle){ 0, 0, 136, -136 }, picture, (Vector2){ 0, 0 }, 0, WHITE);
        else DrawRectangleRec(picture, c_view);
        t24(board_names[i].title, r.x + 86, r.y + 12, on ? c_mint : c_ink);
        if (pv.have[i]) {
            const PcbBoard *b = &pv.full[i];
            float w = b->x1 - b->x0, h = b->y1 - b->y0;
            bool round = fabsf(w - roundf(w)) < .05f && fabsf(h - roundf(h)) < .05f;
            t22(round ? TextFormat("%.0f x %.0f mm  %dL", w, h, b->copper_count) : TextFormat("%.1f x %.1f mm  %dL", w, h, b->copper_count),
                r.x + 86, r.y + 44, on ? c_ink : c_muted);
        } else t22("not loaded", r.x + 86, r.y + 44, c_off_text);
    }
    /* the tabs, and where the files come from */
    static const char *const labels[TABS] = { "BOARD", "SCHEMATICS", "BOM" };
    for (int t = 0; t < TABS; t++) {
        Rectangle r = tab_rect(t);
        bool on = t == pv.tab, over = !pv.blocked && inside(mouse, r);
        DrawRectangleRec(r, on ? c_active : over ? c_hover : c_idle);
        DrawRectangleLinesEx(r, 1, on ? c_mint : c_line);
        if (on) DrawRectangle((int)r.x, 292, (int)r.width, 4, c_mint);
        t24(labels[t], r.x + (r.width - points(labels[t]) * pv.cw24) / 2, r.y + 10, on ? c_mint : c_ink);
    }
    if (pv.project[pv.board][0]) t22_right(TextFormat("Altium project  %s", fit(pv.project[pv.board], 40)), 1556, 259, c_muted);
    DrawRectangle((int)win.x, 296, (int)win.width, 1, c_rule);
    if (pv.tab == TAB_BOARD) draw_board_tab(mouse);
    else if (pv.tab == TAB_SCHEMATICS) draw_schematics_tab(mouse);
    else draw_bom_tab(mouse);
    /* the status bar: what the dial does here, then what the pointer does */
    DrawRectangle((int)win.x, STATUS_Y, (int)win.width, TOOL_WINDOW_STATUS_H, c_band);
    DrawRectangle((int)win.x, STATUS_Y, (int)win.width, 1, c_rule);
    const char *turn = pv.tab == TAB_BOARD ? "copper layer" : pv.tab == TAB_SCHEMATICS ? "sheet" : "line";
    const char *dial = TextFormat("turn: %s   push: next board", turn);
    t22("DIAL", 40, STATUS_Y + 7, pv.live ? c_mint : c_muted);
    t22(dial, 40 + 5 * pv.cw22, STATUS_Y + 7, c_ink);
    if (!pv.live) t22("(input board offline: Up, Down, Shift+Right)", 40 + (6 + points(dial)) * pv.cw22, STATUS_Y + 7, c_gold);
    const char *hint = pv.tab == TAB_BOARD ? "DRAG orbit  SHIFT+DRAG pan  WHEEL zoom  CLICK copper"
                     : pv.tab == TAB_SCHEMATICS ? "DRAG pan   WHEEL zoom   CLICK a sheet" : "WHEEL scroll   CLICK a line   ENTER on the board";
    t22_right(hint, 1560, STATUS_Y + 7, c_muted);
    flush_texts();
    queue.on = false;
    keep_alpha_end();
}

/* ---- the dial, the slide, the script, the state ---- */
void pcb_view_dial(const LabBoardIO *io, bool pushed)
{
    int steps = pcb_dial_steps(&pv.dial, io);      /* every frame, open or not: nothing is replayed on opening */
    pv.live = io && io->status == LAB_BOARD_LIVE;
    if (!pv.open) return;
    double now = GetTime();
    if (steps) {
        pv.knob += steps;
        pv.turned_at = now;
        step(steps);
    }
    if (pushed) {
        pv.pushed_at = now;
        int tab = pv.tab;
        select_board(pv.board + 1);                 /* the tab stays; layer ALL, first sheet, first line */
        set_tab(tab);
    }
}

void pcb_view_slide(const char *slide_id) { snprintf(pv.slide, sizeof pv.slide, "%s", slide_id ? slide_id : ""); }

static bool word_is(const char *a, const char *b) { return a && !strcmp(a, b); }
/* One script step (pcb.md 3.2): board ID, tab NAME, layer N, view top|3d|exploded|reset, net NAME|none,
 * show pours|pads|holes|silk on|off, sheet N, paper on|off, line N, sort parts|qty|value|comment|footprint
 * [down], mark, dial N, push. A word the window does not know, or a number out of range, is a miss. */
static bool script_word(char *w[4], int n)
{
    if (n < 1) return false;
    const char *verb = w[0], *a = n > 1 ? w[1] : NULL, *b = n > 2 ? w[2] : NULL;
    if (word_is(verb, "board") && a) {
        for (int i = 0; i < BOARDS; i++)
            if (!strcmp(board_names[i].id, a)) {
                int tab = pv.tab;
                borrow_boards();
                select_board(i);
                set_tab(tab);
                return true;
            }
        return false;
    }
    if (word_is(verb, "tab") && a) {
        for (int t = 0; t < TABS; t++)
            if (!strcmp(tab_names[t], a)) { set_tab(t); return true; }
        return false;
    }
    if (word_is(verb, "layer") && a && pv.have[pv.board]) {
        int k = atoi(a);
        if (k < 0 || k > board()->copper_count) return false;
        choose_layer(k);
        return true;
    }
    if (word_is(verb, "view") && a && pv.have[pv.board]) {
        if (!strcmp(a, "top")) view_mode(MODE_TOP);
        else if (!strcmp(a, "3d")) view_mode(MODE_3D);
        else if (!strcmp(a, "exploded")) view_mode(MODE_EXPLODED);
        else if (!strcmp(a, "reset")) reset_view();
        else return false;
        return true;
    }
    if (word_is(verb, "net") && a && pv.have[pv.board]) {
        if (!strcmp(a, "none")) { release_net(); return true; }
        const PcbBoard *bd = board();
        for (int k = 0; k < bd->net_count; k++)
            if (bd->nets[k].name && !strcmp(bd->nets[k].name, a)) { light_net(bd->nets[k].id); return true; }
        return false;
    }
    if (word_is(verb, "show") && a && b) {
        bool on = !strcmp(b, "on");
        if (!on && strcmp(b, "off")) return false;
        if (!strcmp(a, "pours")) pv.view.pours = on;
        else if (!strcmp(a, "pads")) pv.view.pads = on;
        else if (!strcmp(a, "holes")) pv.view.holes = on;
        else if (!strcmp(a, "silk")) pv.view.labels = on;
        else return false;
        return true;
    }
    if (word_is(verb, "sheet") && a) {
        if (!sch_open(board_names[pv.board].id)) return false;
        int k = atoi(a);
        if (k < 1 || k > sch_sheet_count()) return false;
        choose_sheet(k - 1);
        return true;
    }
    if (word_is(verb, "paper") && a) { pv.paper = !strcmp(a, "on"); return true; }
    if (word_is(verb, "line") && a) {
        int k = atoi(a);
        if (k < 1 || k > bom_lines()) return false;
        choose_line(k - 1);
        return true;
    }
    if (word_is(verb, "sort") && a && bom()) {
        static const char *const names[5] = { "parts", "qty", "value", "comment", "footprint" };
        static const int sorts[5] = { BOM_SORT_PARTS, BOM_SORT_QTY, BOM_SORT_VALUE, BOM_SORT_COMMENT, BOM_SORT_FOOTPRINT };
        for (int c = 0; c < 5; c++)
            if (!strcmp(a, names[c])) {
                bom_sort(&pv.bom[pv.board], sorts[c], b && !strcmp(b, "down"));
                choose_line(0);
                return true;
            }
        return false;
    }
    if (word_is(verb, "mark")) { mark_parts(); return pv.marked; }
    if (word_is(verb, "dial") && a) {
        int k = atoi(a);
        pv.knob += k;
        pv.turned_at = GetTime();
        step(k);
        return true;
    }
    if (word_is(verb, "push")) {
        int tab = pv.tab;
        pv.pushed_at = GetTime();
        select_board(pv.board + 1);
        set_tab(tab);
        return true;
    }
    return false;
}
bool pcb_view_script(const char *command)
{
    if (!command) return false;
    char copy[256], *w[4] = { 0 };
    snprintf(copy, sizeof copy, "%s", command);
    int n = 0;
    for (char *s = strtok(copy, " \t"); s && n < 4; s = strtok(NULL, " \t")) w[n++] = s;
    bool ok = script_word(w, n);
    pv.immediate = true;
    if (pv.open) prepare_views(GetTime());
    return ok;
}

void pcb_view_state(char *out, size_t size)
{
    if (!out || !size) return;
    char net[64] = "-";
    if (pv.net >= 0 && pv.have[pv.board]) {
        snprintf(net, sizeof net, "%s", pcb_net_name(board(), pv.net));
        for (char *c = net; *c; c++)
            if (*c == ' ' || *c == '=') *c = '_';
    }
    snprintf(out, size, "board=%s tab=%s layer=%d sheet=%d line=%d net=%s marked=%d", board_names[pv.board].id, tab_names[pv.tab],
             pv.layer, pv.sheet + 1, pv.line + 1, net, pv.marked ? 1 : 0);
}

/* ---- start and stop ---- */
void pcb_view_init(Font body, PcbViewBoards boards)
{
    pv.body = body;
    pv.borrow = boards;
    pv.m22 = load_mono(22, false);
    pv.m24 = load_mono(24, false);
    pv.m48 = load_mono(48, true);
    pv.m96 = load_mono(96, true);
    pv.cw22 = MeasureTextEx(pv.m22, "M", 22, 0).x;
    pv.cw24 = MeasureTextEx(pv.m24, "M", 24, 0).x;
    pv.fonts = true;
    for (int i = 0; i < BOARDS; i++) pv.sheets[i] = count_sheets(board_names[i].id);
    pv.ready = true;
}

/* Start-up: the boards, the view textures, and every tab drawn once off screen, so that the first B in
 * the talk does not stall (pcb.md K1). LAB_PCB_VIEW="board sensor; tab bom; line 17" then opens the
 * window with those words applied (as LAB_CODE_VIEW does for the source viewer). */
void pcb_view_warm(void)
{
    if (!pv.ready) return;
    double start = GetTime();
    borrow_boards();
    if (pv.have[pv.board]) select_board(pv.board);
    RenderTexture2D scratch = LoadRenderTexture(1600, 1200);
    bool was = pv.open;
    int tab = pv.tab;
    pv.open = true;
    for (int t = TABS - 1; t >= 0; t--) {
        pv.tab = t;
        pv.immediate = true;
        prepare_views(GetTime());
        BeginTextureMode(scratch);
        ClearBackground(BLACK);
        pcb_view_draw((Vector2){ -10000, -10000 });
        EndTextureMode();
    }
    pv.open = was;
    pv.tab = tab;
    UnloadRenderTexture(scratch);
    printf("PCB view: warmed in %.0f ms (%d of %d boards from the scenes)\n", (GetTime() - start) * 1000,
           pv.have[0] + pv.have[1] + pv.have[2] + pv.have[3] + pv.have[4], BOARDS);
    const char *words = getenv("LAB_PCB_VIEW");
    if (words && *words) {
        char copy[512];
        snprintf(copy, sizeof copy, "%s", words);
        open_window(true);
        for (char *s = copy, *end; s; s = end ? end + 1 : NULL) {     /* "; " between the words (no strtok: */
            end = strchr(s, ';');                                       /* pcb_view_script uses it) */
            if (end) *end = 0;
            while (*s == ' ') s++;
            if (*s && !pcb_view_script(s)) printf("PCB view: LAB_PCB_VIEW: \"%s\" not understood\n", s);
        }
    }
}

void pcb_view_close(void)
{
    release_net();
    free_pair(&pv.board_tex);
    free_pair(&pv.sheet_tex);
    for (int i = 0; i < BOARDS; i++) {
        if (pv.card[i].id) UnloadRenderTexture(pv.card[i]);
        pv.card[i] = (RenderTexture2D){ 0 };
        if (pv.bom_loaded[i]) bom_unload(&pv.bom[i]);
        pv.bom_loaded[i] = pv.have[i] = pv.have_mid[i] = false;
    }
    if (pv.fonts) {
        Font *faces[4] = { &pv.m22, &pv.m24, &pv.m48, &pv.m96 };
        for (int i = 0; i < 4; i++)
            if (faces[i]->texture.id != GetFontDefault().texture.id) UnloadFont(*faces[i]);
    }
    pv.fonts = pv.ready = pv.open = false;
}

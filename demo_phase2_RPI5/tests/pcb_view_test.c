/* The PCB window (visual_lab/tree3d/pcb_view.c) in a hidden window, on boards this test loads
 * itself from visual_lab/assets/boards and hands over as the window's PcbViewBoards (pcb.md T3):
 * every board on every tab and view draws into a 1600 x 1200 canvas; each picture differs from
 * the others; the same state drawn twice gives the same bytes; the canvas alpha stays 255 inside
 * the window; the script words, the state line, the dial (detents and a push through a LabBoardIO
 * built here) and the BOM's last line. make check_pcb_view [ARGS="--captures DIR"] keeps the 25
 * pictures (and a few more) in DIR for the engineer to look at. */
#include "raylib.h"
#include "../visual_lab/tree3d/pcb_view.h"
#include "../visual_lab/tree3d/tool_window.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* schematic.c reads these from visual_lab/display.c, which this test does not link */
Vector2 lab_display_mouse(void) { return (Vector2){ -10000, -10000 }; }
Vector2 lab_display_delta(void) { return (Vector2){ 0, 0 }; }
int lab_display_logical_width(void) { return 1600; }
int lab_display_logical_height(void) { return 1200; }

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                              printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *const ids[5] = { "rfid", "chessboard", "sensor", "power", "dac" };
static PcbBoard full[5], mid[5];
static bool loaded[5];

/* The window's boards, as pcb_view_boards.c hands over the scenes' ones: a shallow copy. */
static bool test_boards(const char *id, int detail, PcbBoard *out)
{
    for (int i = 0; i < 5; i++)
        if (loaded[i] && !strcmp(ids[i], id)) {
            *out = detail ? mid[i] : full[i];
            return true;
        }
    return false;
}
static void load_boards(void)
{
    PcbEntry entries[PCB_MAX_BOARDS];
    int n = pcb_catalog("visual_lab/assets/boards", entries, PCB_MAX_BOARDS);
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < n; k++)
            if (!strcmp(entries[k].id, ids[i]) && pcb_load(&full[i], &entries[k])) {
                pcb_upload(&full[i]);
                mid[i] = full[i];
                for (int l = 0; l < mid[i].layer_count; l++) {
                    memset(mid[i].layers[l].mesh, 0, sizeof mid[i].layers[l].mesh);
                    memset(mid[i].layers[l].uploaded, 0, sizeof mid[i].layers[l].uploaded);
                }
                pcb_upload_mid(&mid[i]);
                loaded[i] = true;
                break;
            }
}

static RenderTexture2D canvas;
static const char *captures;
/* The window drawn over a stand-in slide; its pixels, and the PNG when asked. */
static Image draw(const char *name)
{
    BeginTextureMode(canvas);
    ClearBackground((Color){ 4, 13, 11, 255 });
    for (int i = 0; i < 46; i++) DrawRectangle(0, 96 + i * 26, 1600, 1, (Color){ 8, 24, 18, 120 });   /* translucent: alpha < 255 */
    pcb_view_draw((Vector2){ -10000, -10000 });
    EndTextureMode();
    Image im = LoadImageFromTexture(canvas.texture);
    ImageFlipVertical(&im);
    if (captures && name) {
        char path[1024];
        snprintf(path, sizeof path, "%s/pcb_%s.png", captures, name);
        ExportImage(im, path);
    }
    return im;
}
static unsigned long long digest(Image im)
{
    unsigned long long h = 1469598103934665603ULL;
    const unsigned char *p = im.data;
    for (int i = 0; i < im.width * im.height * 4; i++) h = (h ^ p[i]) * 1099511628211ULL;
    return h;
}
static bool opaque_window(Image im)
{
    const unsigned char *p = im.data;
    for (int y = TOOL_WINDOW_Y - 1; y < TOOL_WINDOW_Y + TOOL_WINDOW_H + 1; y++)
        for (int x = TOOL_WINDOW_X - 1; x < TOOL_WINDOW_X + TOOL_WINDOW_W + 1; x++)
            if (p[(y * im.width + x) * 4 + 3] != 255) return false;
    return true;
}
static bool word(const char *w) { return pcb_view_script(w); }
static bool state_has(const char *key_value)
{
    char line[256];
    pcb_view_state(line, sizeof line);
    char want[96];
    snprintf(want, sizeof want, " %s ", key_value);
    char padded[300];
    snprintf(padded, sizeof padded, " %s ", line);
    return strstr(padded, want) != NULL;
}

static unsigned long long seen[64];
static int seen_count;
static void picture_of(const char *name, bool distinct)
{
    Image a = draw(name), b = draw(NULL);
    unsigned long long d = digest(a);
    CHECK(d == digest(b), "%s: the same state twice gives the same picture", name);
    CHECK(opaque_window(a), "%s: alpha 255 inside the window", name);
    for (int i = 0; distinct && i < seen_count; i++) CHECK(seen[i] != d, "%s: differs from every picture before it (same as #%d)", name, i);
    if (distinct && seen_count < 64) seen[seen_count++] = d;
    UnloadImage(a);
    UnloadImage(b);
}
static void picture(const char *name) { picture_of(name, true); }

/* A LabBoardIO with n detents (a = 1 up, 2 down) after the given sequence number. */
static LabBoardIO board_io(uint32_t *seq, int n, bool live)
{
    LabBoardIO io;
    memset(&io, 0, sizeof io);
    io.status = live ? LAB_BOARD_LIVE : LAB_BOARD_ABSENT;
    for (int i = 0; i < abs(n) && i < LAB_BOARD_EVENTS; i++) {
        LabBoardEvent *e = &io.events[io.count++];
        e->seq = ++*seq;
        e->kind = LAB_BEV_DETENT;
        e->a = n > 0 ? 1 : 2;
    }
    if (!io.count) {               /* the newest event stays listed, as board_link.c keeps it */
        io.events[0].seq = *seq;
        io.events[0].kind = LAB_BEV_HEARTBEAT;
        io.count = *seq ? 1 : 0;
    }
    return io;
}

int main(int argc, char **argv)
{
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--captures")) captures = argv[i + 1];
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(64, 64, "pcb view test (hidden)");
    canvas = LoadRenderTexture(1600, 1200);
    load_boards();
    for (int i = 0; i < 5; i++) CHECK(loaded[i], "board %s loads", ids[i]);
    Font body = LoadFontEx("visual_lab/assets/fonts/LiberationSans-Regular.ttf", 48, NULL, 0);
    SetTextureFilter(body.texture, TEXTURE_FILTER_BILINEAR);
    pcb_view_init(body, test_boards);
    pcb_view_warm();
    CHECK(!pcb_view_is_open(), "closed after the warm-up");
    CHECK(pcb_view_tool() && !strcmp(pcb_view_tool()->id, "pcb"), "the tool is \"pcb\"");
    pcb_view_set_open(true);
    CHECK(pcb_view_is_open(), "opens");

    /* every board x {top, 3D, exploded, schematics, BOM} */
    for (int i = 0; i < 5; i++) {
        char name[64], w[64];
        snprintf(w, sizeof w, "board %s", ids[i]);
        CHECK(word("tab board") && word(w), "%s", w);
        snprintf(w, sizeof w, "board=%s", ids[i]);
        CHECK(state_has(w), "state says %s", w);
        CHECK(word("view top"), "view top");
        snprintf(name, sizeof name, "%s_board_top", ids[i]);
        picture(name);
        CHECK(word("view 3d"), "view 3d");
        snprintf(name, sizeof name, "%s_board_3d", ids[i]);
        picture(name);
        CHECK(word("view exploded"), "view exploded");
        snprintf(name, sizeof name, "%s_board_exploded", ids[i]);
        picture(name);
        CHECK(word("view top") && word("tab schematics") && state_has("tab=schematics") && state_has("sheet=1"), "schematics");
        snprintf(name, sizeof name, "%s_schematics", ids[i]);
        picture(name);
        CHECK(word("tab bom") && state_has("tab=bom") && state_has("line=1"), "bom");
        snprintf(name, sizeof name, "%s_bom", ids[i]);
        picture(name);
    }

    /* the BOARD tab's words: a layer, a net by name, the show toggles, a reset */
    CHECK(word("board chessboard") && word("tab board") && word("layer 2") && state_has("layer=2"), "layer 2");
    picture("chessboard_layer_l2");
    CHECK(!word("layer 9") && state_has("layer=2"), "a layer the board does not have is a miss");
    CHECK(word("layer 0") && word("net GND") && state_has("net=GND"), "net GND lights");
    picture("chessboard_net_gnd");
    CHECK(word("net none") && state_has("net=-"), "net none");
    CHECK(word("show pours off") && word("show silk off"), "show words");
    picture("chessboard_no_pours_no_silk");
    CHECK(word("view reset") && word("view exploded"), "reset, exploded");
    picture_of("chessboard_exploded_note", false);         /* the state of chessboard_board_exploded again */
    CHECK(word("view reset") && state_has("layer=0") && state_has("net=-") && state_has("marked=0"), "reset clears");

    /* the dial: two detents step the layer, a push goes to the next board with ALL; one back wraps */
    uint32_t seq = 0;
    LabBoardIO io = board_io(&seq, 0, true);
    pcb_view_dial(&io, false);                                   /* the first look only primes */
    io = board_io(&seq, 2, true);
    pcb_view_dial(&io, false);
    CHECK(state_has("layer=2"), "the dial: ALL + 2 = L2");
    io = board_io(&seq, 0, true);
    pcb_view_dial(&io, true);
    CHECK(state_has("board=sensor") && state_has("layer=0") && state_has("tab=board"), "a push: the next board, ALL, the tab stays");
    io = board_io(&seq, -1, true);
    pcb_view_dial(&io, false);
    CHECK(state_has("layer=2"), "one back from ALL wraps to L2, the input board's last of two");
    CHECK(word("tab schematics") && word("dial 1") && state_has("sheet=2"), "the dial steps the sheet");
    CHECK(word("dial -2") && state_has("sheet=4"), "and wraps back to the last of four");
    pcb_view_set_open(false);
    io = board_io(&seq, 3, true);
    pcb_view_dial(&io, true);
    CHECK(state_has("sheet=4") && state_has("board=sensor"), "closed: turns and pushes are dropped");
    pcb_view_set_open(true);
    io = board_io(&seq, 0, true);
    pcb_view_dial(&io, false);
    CHECK(state_has("sheet=4"), "nothing is replayed on opening");

    /* the BOM: the last line, a sort, the parts marked on the copper, a paper sheet */
    CHECK(word("board sensor") && word("tab bom") && word("line 41") && state_has("line=41"), "the input board's BOM has 41 lines");
    CHECK(!word("line 42"), "no line 42");
    picture("sensor_bom_last_line");
    CHECK(word("line 17") && word("mark") && state_has("marked=1") && state_has("tab=board"), "mark: the BOARD tab with the parts");
    picture("sensor_marked");
    CHECK(word("tab bom") && word("sort qty down") && state_has("line=1"), "sort by quantity");
    picture("sensor_bom_by_qty");
    CHECK(word("tab schematics") && word("sheet 2") && word("paper on"), "paper");
    picture("sensor_sheet2_paper");
    CHECK(!word("board nothing") && !word("tab nothing") && !word("frobnicate"), "unknown words are misses");

    CHECK(pcb_view_escape() && !pcb_view_is_open() && !pcb_view_escape(), "Esc closes it once");
    pcb_view_close();
    UnloadFont(body);
    UnloadRenderTexture(canvas);
    CloseWindow();
    printf("pcb_view_test: %d checks, %d failed%s%s\n", checks, failures, captures ? "; pictures in " : "", captures ? captures : "");
    return failures ? 1 : 0;
}

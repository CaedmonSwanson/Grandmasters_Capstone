/*
 * page_sys_blocks.c - the pages of the slides sys_blocks, "What talks to what", and
 * sys_two_mcus, "Two microcontrollers": one block diagram of the whole system in two states
 * (deck_hw.md 2.5; CONTRACT.md section 3 lets this one file hold both pages). sys_blocks builds
 * the diagram in signal order, every block from a faint ghost so the slide is never blank: the
 * sixteen RFID boards, the chessboard's control board, the input board, the Pi 5 with its VGA
 * adapter and CRT, the Ethernet to the Pi 3B+ with its adapter and CRT, the power board and its
 * rails. From 7 s one real exchange runs as a loop of five 2 s steps: a pawn lifted from e2, its
 * square event crossing the UART, the same bytes as a text line over USB, the Pi 5's answer that
 * lights e2 red, the pictures going out to both CRTs; a ticker gives each step's sentence and the
 * bytes on the wire. sys_two_mcus is the same diagram with the rest stepped back: the two
 * microcontrollers get a fact panel each, then WHY TWO? with the two lines of
 * config/talk_text.conf (two_mcus.why1, the team poster's sentence; two_mcus.why2, the designer's
 * reason; both the user's to confirm, OPEN.md A6).
 *
 * Every other word is a fact of hw_facts.h or of the file a comment beside it names; the bytes are
 * the protocol documents' own examples. Motion runs on the slide clock, then on from there on the
 * idle clock once the slide holds, so the loop never jumps; drawn for a capture it stays on the
 * slide clock, so one time always gives one picture. Plain raylib 2D inside the loop's kit block
 * (the Pi 5 only), no allocation, no file access.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "../hw_facts.h"

#include <math.h>
#include <stdio.h>

/* ---- timing: seconds of the slide clock (deck_hw.md 2.5) ---- */

#define BLOCKS_SECONDS 17.0     /* the build-up to 6.4 s, then one round of the message loop */
#define MCUS_SECONDS 7.4        /* the panels, then WHY TWO?: the last line is in by 7.4 s */
#define LIGHT_SECONDS 0.5       /* a block lights up in this long */
#define GROW_SECONDS 0.4        /* a link grows from its source in this long */
#define LOOP_START 7.0
#define STEP_SECONDS 2.0
#define STEPS 5
#define ROUND_SECONDS (STEP_SECONDS * STEPS)
#define STEP_BACK_SECONDS 0.6   /* sys_two_mcus: the rest of the diagram steps back */
#define GHOST 0.12f             /* a block before its turn */
#define BACKGROUND 0.22f        /* sys_two_mcus: the RFID boards and the Pi 5 */
#define LIFT 32.0f              /* the whole page sits this much higher than deck_hw.md 2.5's numbers,
                                   so the diagram and its ticker are centred between header and footer */

/* ---- colours: the kit's, and three that the show itself already uses ---- */

static const Color block_fill = { 9, 25, 19, 255 };     /* the show's chip fill, curves_ui.c:95 */
static const Color glass = { 2, 8, 6, 255 };            /* its graph background, curves_ui.c:94 */
static const Color usb_violet = { 190, 140, 255, 255 }; /* the UART to the KitProg3, sensor_live.c:17 */
static const Color digit_red = { 255, 46, 34, 255 };    /* the VDMR10C0 digits, sensor_live.c:19 */

/* ---- the blocks. Page coordinates: deck_hw.md 2.5's canvas coordinates less the 96 px header ---- */

enum { RFID, CTRL, INPUT, PI5, DAC1, CRT1, PI3, DAC2, CRT2, POWER, BLOCKS };
enum { ON_MINT, ON_CYAN, ON_GOLD };      /* a block's accent: the chessboard's boards; computers and screens; power */

typedef struct {
    Rectangle r;
    const char *title[2];       /* one or two lines */
    float px;                   /* the title's size */
    int accent;
    double lit;                 /* when it lights up in sys_blocks */
} Block;

static const Block blocks[BLOCKS] = {
    [RFID]  = { { 40, 80, 270, 340 },   { "RFID BOARDS", NULL },            30, ON_MINT, 0.0 },
    [CTRL]  = { { 436, 80, 300, 340 },  { "CHESSBOARD", "CONTROL BOARD" }, 30, ON_MINT, 0.8 },
    [INPUT] = { { 862, 80, 270, 340 },  { "INPUT BOARD", NULL },            30, ON_MINT, 1.6 },
    [PI5]   = { { 1258, 80, 300, 340 }, { "RASPBERRY PI 5", NULL },         30, ON_CYAN, 2.4 },
    [DAC1]  = { { 1258, 460, 300, 70 }, { "VGA ADAPTER", NULL },            24, ON_CYAN, 3.0 },
    [CRT1]  = { { 1258, 570, 300, 344 },{ "MAIN CRT", NULL },               30, ON_CYAN, 3.4 },
    [PI3]   = { { 862, 570, 270, 150 }, { "RASPBERRY PI 3B+", NULL },       24, ON_CYAN, 4.2 },
    [DAC2]  = { { 862, 760, 270, 70 },  { "VGA ADAPTER", NULL },            24, ON_CYAN, 4.7 },
    [CRT2]  = { { 436, 570, 300, 344 }, { "SECOND CRT", NULL },             30, ON_CYAN, 5.0 },
    [POWER] = { { 40, 570, 270, 344 },  { "POWER BOARD", NULL },            30, ON_GOLD, 5.6 },
};

/* ---- the links: where they run and when they grow ---- */

#define LANE_Y(n) (229.0f + 14.0f * (n))          /* L1: one lane a chain, A0 at the top */
static const Vector2 link_l2[2] = { { 736, 250 }, { 862, 250 } };      /* control board - input board */
static const Vector2 link_l3[2] = { { 1132, 250 }, { 1258, 250 } };    /* input board - Pi 5 */
static const Vector2 link_l4a[2] = { { 1408, 420 }, { 1408, 460 } };   /* Pi 5 - its adapter */
static const Vector2 link_l4b[2] = { { 1408, 530 }, { 1408, 570 } };   /* adapter - main CRT */
static const Vector2 link_l5[4] = { { 1258, 345 }, { 1195, 345 }, { 1195, 645 }, { 1132, 645 } };  /* Ethernet */
static const Vector2 link_l6a[2] = { { 997, 720 }, { 997, 760 } };     /* Pi 3B+ - its adapter */
static const Vector2 link_l6b[2] = { { 862, 795 }, { 736, 795 } };     /* adapter - second CRT */
static const Vector2 rail[3] = { { 175, 570 }, { 175, 500 }, { 997, 500 } };   /* power, to both MCU boards */
#define RISER_CTRL_X 586.0f                        /* where the rail rises to the control board */
#define RISER_INPUT_X 997.0f                       /* ... and to the input board */

#define L1_AT 0.5
#define L2_AT 1.3
#define L3_AT 2.1
#define L5_AT 3.9
#define RAIL_AT 5.8
#define RAIL_SECONDS 0.6

/* ---- the RFID boards' grid: a module a board, a dot a square ---- */

#define GRID_X 94.0f
#define GRID_Y 136.0f
#define MODULE 36.0f
#define PITCH 42.0f            /* 36 px modules, 6 px gaps */

/* The dot of a square. The boards sit as the built chessboard has them (chessboard_play
 * source/app/board_map.c:21-43): chain An is a column of files 2n and 2n+1, its chip selects
 * CS0..CS3 run up the ranks; square = rank * 8 + file (packet.md section 6). */
static Vector2 square_dot(int square)
{
    int file = square % 8, rank = square / 8;
    int chain = file / 2, row = 3 - rank / 2;          /* CS3 (ranks 7-8) is the top row */
    float x = GRID_X + chain * PITCH + 10 + 16 * (file % 2);
    float y = GRID_Y + row * PITCH + 26 - 16 * (rank % 2);
    return (Vector2){ x, y };
}

#define E2 12                                      /* packet.md 6: e2 = 12 */

/* ---- the message loop: five steps of one real exchange ---- */

typedef struct { const char *say, *wire; } Step;
static const Step steps[STEPS] = {
    /* F25: a tag read counts at once, an empty square needs two reads (app_config.h:241-242) */
    { "A PAWN IS LIFTED FROM e2: ITS TAG STOPS ANSWERING", "an empty square needs two empty reads in a row" },
    /* a board frame (packet.md section 4): sof 5A, version 01, type 86 EVT_SQUARE, seq, ack,
     * len 04, the payload square 0C (e2), kind 00 (removed), piece 01 (a white pawn), 0 */
    { "THE CHANGE CROSSES THE UART IN AN 80-BYTE FRAME", "5A 01 86 .. .. 04 0C 00 01 00 .. CRC" },
    /* the same message as PROTOCOL.txt's own example of an @CB line */
    { "THE INPUT BOARD PASSES IT TO THE PI 5 AS A LINE OF TEXT", "@CB 86 0C000100" },
    /* play/README.txt: "Lift a piece: its square turns red"; chessboard.c sends SET_LEDS (03) as
     * "CB 03" and 16 bytes: the red mask (bit 12 = e2: 00 10 00 ..), then the green */
    { "THE PI 5 ANSWERS: LIGHT e2 RED", "CB 03 00100000000000000000000000000000" },
    /* F15, F21, F30: 1600 x 1200 at 70 Hz, 18 bits a pixel, a 189 MHz pixel clock; F19: the state
     * over Ethernet 30 times a second */
    { "MEANWHILE, 70 PICTURES A SECOND GO TO THE MAIN CRT, AND THE STATE TO THE PI 3B+",
      "18 bits a pixel at 189 MHz  /  the state 30 times a second over Ethernet" },
};

/* ---- small helpers ---- */

static float lit(double t, double at)            /* a block: ghost before its time, whole after */
{
    return GHOST + (1 - GHOST) * kit_ease(kit_seg(t, at, LIGHT_SECONDS));
}

static float grow(double t, double at)           /* a link: the share drawn from its source */
{
    return kit_ease(kit_seg(t, at, GROW_SECONDS));
}

static float len2(Vector2 a, Vector2 b) { return sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y)); }

static float path_length(const Vector2 *p, int n)
{
    float total = 0;
    for (int i = 0; i + 1 < n; i++) total += len2(p[i], p[i + 1]);
    return total;
}

/* The point at distance d along a path (clamped to its ends). */
static Vector2 path_point(const Vector2 *p, int n, float d)
{
    if (d <= 0) return p[0];
    for (int i = 0; i + 1 < n; i++) {
        float step = len2(p[i], p[i + 1]);
        if (d <= step && step > 0) {
            float k = d / step;
            return (Vector2){ p[i].x + (p[i + 1].x - p[i].x) * k, p[i].y + (p[i + 1].y - p[i].y) * k };
        }
        d -= step;
    }
    return p[n - 1];
}

/* A message on the wire: a 40 px tail that fades out behind it, then the kit's pulse. u is the
 * share of the path travelled; outside 0..1 nothing is drawn. */
static void packet(const Vector2 *p, int n, float u, Color c)
{
    if (u <= 0 || u >= 1) return;
    float total = path_length(p, n), d = total * u;
    for (int i = 0; i < 8; i++) {
        float d0 = d - 40.0f * (i + 1) / 8, d1 = d - 40.0f * i / 8;
        if (d1 <= 0) break;
        DrawLineEx(path_point(p, n, fmaxf(d0, 0)), path_point(p, n, d1), 4 - 0.3f * i, kit_alpha(c, 0.55f * (1 - i / 8.0f)));
    }
    Vector2 at = path_point(p, n, d);
    kit_pulse(&at, 1, 0, 5, c);
    DrawCircleV(at, 2, kit_alpha(WHITE, 0.9f));
}

/* A link: the faint whole path, then the share k grown from its source; alpha fades both
 * (sys_two_mcus steps a link back with its blocks). */
static void link_path(const Vector2 *p, int n, float thick, Color c, float k, float alpha)
{
    if (alpha <= 0.004f) return;
    kit_polyline(p, n, thick, kit_alpha(c, 0.75f * GHOST * alpha), 1);
    kit_polyline(p, n, thick, kit_alpha(c, 0.8f * alpha), k);
}

/* A link's three-line label, centred on x, its first line in the link's colour. */
static void link_label(float cx, float y, const char *a, const char *b, const char *c, Color colour, float alpha)
{
    const TalkKit *k = kit();
    const char *line[3] = { a, b, c };
    for (int i = 0; i < 3; i++)
        if (line[i]) kit_text_centered(k->mono, line[i], cx, y + 26 * i, KIT_NOTE, kit_alpha(i ? k->muted : colour, alpha));
}

static Color accent_of(int accent)
{
    const TalkKit *k = kit();
    return accent == ON_GOLD ? k->gold : accent == ON_CYAN ? k->cyan : k->mint;
}

/* A block's frame and title: the fill, a 2 px outline, the show's corner ticks top-left and
 * bottom-right. glow brightens the outline (a block lighting up, a block a message reaches). */
static void block_frame(const Block *b, float a, float glow)
{
    const TalkKit *k = kit();
    Rectangle r = b->r;
    Color c = accent_of(b->accent);
    DrawRectangleRec(r, kit_alpha(block_fill, 0.94f * a));
    DrawRectangleLinesEx(r, 2, kit_alpha(c, a * (0.5f + 0.5f * glow)));
    if (glow > 0.02f) DrawRectangleLinesEx((Rectangle){ r.x - 4, r.y - 4, r.width + 8, r.height + 8 }, 1, kit_alpha(c, 0.35f * a * glow));
    Color tick = kit_alpha(c, a);
    DrawRectangleRec((Rectangle){ r.x - 1, r.y - 1, 14, 3 }, tick);
    DrawRectangleRec((Rectangle){ r.x - 1, r.y - 1, 3, 14 }, tick);
    DrawRectangleRec((Rectangle){ r.x + r.width - 13, r.y + r.height - 2, 14, 3 }, tick);
    DrawRectangleRec((Rectangle){ r.x + r.width - 2, r.y + r.height - 13, 3, 14 }, tick);
    Color ink = b->accent == ON_GOLD ? k->gold : k->ink;
    for (int i = 0; i < 2 && b->title[i]; i++)
        kit_text(k->body, b->title[i], r.x + 16, r.y + 12 + i * (b->px + 4), b->px, kit_alpha(ink, a));
}

/* The three kinds of line inside a block (deck_hw.md 2.5): a fact, a part number, a kind. */
static void fact(const char *s, float x, float y, float a) { kit_text(kit()->body, s, x, y, KIT_NOTE, kit_alpha(kit()->ink, 0.9f * a)); }
static void part(const char *s, float x, float y, float a) { kit_text(kit()->mono, s, x, y, KIT_NOTE, kit_alpha(kit()->mint, a)); }
static void kind(const char *s, float x, float y, float a) { kit_text(kit()->body, s, x, y, KIT_NOTE, kit_alpha(kit()->muted, a)); }

/* A port's tag on the Pi 5: mono 22 in a thin box of the link's colour. */
static void port_tag(Rectangle r, const char *s, Color c, float a)
{
    DrawRectangleRec(r, kit_alpha(BLACK, 0.55f * a));
    DrawRectangleLinesEx(r, 1, kit_alpha(c, 0.75f * a));
    kit_text(kit()->mono, s, r.x + 8, r.y + 3, KIT_NOTE, kit_alpha(c, a));
}

/* ---- what each block holds ---- */

/* The sixteen boards as a 4 x 4 grid, a dot an antenna. Squares with a piece (the start position:
 * ranks 1, 2, 7, 8) are lit; e2 empties in step 1 and its red LED lights in step 4. */
static void rfid_content(float a, float e2_present, float e2_red, float ring, float chain_glow)
{
    if (a <= 0.004f) return;
    const TalkKit *k = kit();
    const Block *b = &blocks[RFID];
    float x16 = b->r.x + 16 + kit_measure(k->body, b->title[0], b->px).x + 10;
    kit_text(k->mono, "x16", x16, b->r.y + 16, 26, kit_alpha(k->gold, a));   /* F01 */
    for (int chain = 0; chain < 4; chain++) {
        for (int row = 0; row < 4; row++) {
            Rectangle m = { GRID_X + chain * PITCH, GRID_Y + row * PITCH, MODULE, MODULE };
            DrawRectangleRec(m, kit_alpha(k->panel, a));
            DrawRectangleLinesEx(m, 1, kit_alpha(k->mint, (0.5f + 0.4f * (chain == 2 ? chain_glow : 0)) * a));
        }
        char name[4];
        snprintf(name, sizeof name, "A%d", chain);
        Color label = kit_mix(k->muted, k->gold, chain == 2 ? chain_glow : 0);
        kit_text_centered(k->mono, name, GRID_X + chain * PITCH + MODULE / 2, GRID_Y + 4 * PITCH - 2, KIT_NOTE, kit_alpha(label, a));
    }
    for (int sq = 0; sq < 64; sq++) {
        int rank = sq / 8;
        bool piece = rank <= 1 || rank >= 6;
        Vector2 p = square_dot(sq);
        if (sq == E2) {
            DrawCircleV(p, 3.5f, kit_alpha(k->muted, 0.45f * a));
            DrawCircleV(p, 3.5f, kit_alpha(k->mint, 0.95f * a * e2_present));
            if (e2_red > 0) {
                DrawCircleV(p, 9, kit_alpha(k->alarm, 0.25f * a * e2_red));
                DrawCircleV(p, 4.5f, kit_alpha(k->alarm, a * e2_red));
            }
            if (ring > 0 && ring < 1) DrawRing(p, 6 + 10 * ring, 8 + 10 * ring, 0, 360, 36, kit_alpha(k->gold, a * (1 - ring)));
        } else {
            DrawCircleV(p, 3.5f, piece ? kit_alpha(k->mint, 0.95f * a) : kit_alpha(k->muted, 0.45f * a));
        }
    }
    float y = b->r.y + 254;
    fact("64 squares, 4 per board", b->r.x + 16, y, a);          /* F02 */
    fact("one ST25R100 per board", b->r.x + 16, y + 26, a);       /* F03 */
    fact("13.56 MHz NFC-A tags", b->r.x + 16, y + 52, a);         /* F04 */
}

static void ctrl_content(float a)
{
    const Block *b = &blocks[CTRL];
    float x = b->r.x + 16;
    kind("PSoC 62 microcontroller", x, 168, a);                    /* F05 */
    part("CY8C624AAZI-S2D44", x, 196, a);                          /* F05 */
    fact("FreeRTOS, six tasks", x, 238, a);                        /* F06 */
    fact("scans four chains at once", x, 266, a);                  /* F07 */
    fact("lights 128 square LEDs", x, 294, a);                     /* F08 */
    fact("reports every change", x, 322, a);                       /* F09 */
    fact("knows no chess rules", x, 350, a);                       /* F10 */
}

/* One 7-segment digit, segments a-g (bit 0 = A ... bit 6 = G, PROTOCOL.txt MASKS), the point. */
static void seven_segment(float x, float y, float w, float h, unsigned segments, bool point, float a)
{
    float s = 3.5f, half = h / 2;
    Color on = kit_alpha(digit_red, a), off = kit_alpha(digit_red, 0.1f * a);
    Rectangle seg[7] = {
        { x + s, y, w - 2 * s, s },                     /* A */
        { x + w - s, y + s, s, half - 1.5f * s },       /* B */
        { x + w - s, y + half + s / 2, s, half - 1.5f * s }, /* C */
        { x + s, y + h - s, w - 2 * s, s },             /* D */
        { x, y + half + s / 2, s, half - 1.5f * s },    /* E */
        { x, y + s, s, half - 1.5f * s },               /* F */
        { x + s, y + half - s / 2, w - 2 * s, s },      /* G */
    };
    for (int i = 0; i < 7; i++) DrawRectangleRec(seg[i], (segments >> i & 1) ? on : off);
    DrawRectangleRec((Rectangle){ x + w + 2.5f, y + h - s, s, s }, point ? on : off);
}

/* The input board: its facts, then its face: the dial with its 24 detents (PROTOCOL.txt: Bourns
 * PEC11R-4220F-S0024), the dial's lamp, SW400 and SW900 with theirs, and the four digits showing
 * a new game's clock, 30 minutes as minutes.seconds (play/README.txt). */
static void input_content(float a, double m)
{
    const TalkKit *k = kit();
    const Block *b = &blocks[INPUT];
    float x = b->r.x + 16;
    kind("PSoC 6 module", x, 134, a);                              /* F11 */
    part("CYBLE-416045-02", x, 162, a);                            /* F11 */
    fact("a push dial, two buttons", x, 204, a);                   /* F12 */
    fact("four digits, three lamps", x, 232, a);                   /* F12 */
    fact("inputs time-stamped", x, 260, a);                        /* F13 */
    fact("the bridge to USB", x, 288, a);                          /* F14 */

    Vector2 dial = { x + 26, 366 };
    DrawCircleV(dial, 24, kit_alpha(k->panel, a));
    DrawRing(dial, 23, 25, 0, 360, 48, kit_alpha(k->gold, 0.9f * a));
    for (int i = 0; i < 24; i++) {
        float ang = i * (2 * PI / 24);
        Vector2 o = { dial.x + 29 * cosf(ang), dial.y + 29 * sinf(ang) }, e = { dial.x + 32 * cosf(ang), dial.y + 32 * sinf(ang) };
        DrawLineEx(o, e, 1.5f, kit_alpha(k->gold, 0.45f * a));
    }
    float detent = floorf((float)fmod(m * 3.0, 24.0));           /* the pointer steps a detent at a time */
    float ang = -PI / 2 + detent * (2 * PI / 24);
    DrawLineEx(dial, (Vector2){ dial.x + 18 * cosf(ang), dial.y + 18 * sinf(ang) }, 3, kit_alpha(k->gold, a));
    DrawCircleV(dial, 3, kit_alpha(k->gold, a));

    /* the lamps, dark: D510 beside the dial, D401 and D900 above the buttons SW400 and SW900 */
    Vector2 lamps[3] = { { dial.x + 38, dial.y - 22 }, { x + 92, 352 }, { x + 122, 352 } };
    for (int i = 0; i < 3; i++) {
        DrawCircleV(lamps[i], 4, kit_alpha(k->panel, a));
        DrawRing(lamps[i], 3.5f, 5, 0, 360, 20, kit_alpha(k->muted, 0.9f * a));
    }
    for (int i = 0; i < 2; i++) {
        Vector2 cap = { x + 92 + i * 30, 376 };
        DrawCircleV(cap, 9, kit_alpha(k->panel, a));
        DrawRing(cap, 8, 10, 0, 360, 24, kit_alpha(k->mint, 0.75f * a));
    }
    static const unsigned three = 0x4F, zero = 0x3F;   /* A B C D G; A B C D E F */
    float dx = x + 152;
    seven_segment(dx, 346, 16, 30, three, false, a);
    seven_segment(dx + 22, 346, 16, 30, zero, true, a);
    seven_segment(dx + 50, 346, 16, 30, zero, false, a);
    seven_segment(dx + 72, 346, 16, 30, zero, false, a);
}

static void pi5_content(float a)
{
    if (a <= 0.004f) return;
    const TalkKit *k = kit();
    const Block *b = &blocks[PI5];
    float x = b->r.x + 16;
    kind("the main computer", x, 134, a);
    fact("the game and its rules", x, 176, a);                     /* F15, F27 */
    fact("the chess engine", x, 204, a);                           /* F15 */
    fact("every picture on this CRT", x, 232, a);                  /* F15 */
    fact("1600 x 1200 at 70 Hz", x, 260, a);                       /* F15 */
    port_tag((Rectangle){ 1266, 331, 126, 28 }, "ETHERNET", k->cyan, a);    /* L5 leaves here */
    port_tag((Rectangle){ 1352, 384, 112, 28 }, "40 GPIO", k->cyan, a);     /* F21: L4 */
}

/* A CRT: the case, the glass with its raster and the line being drawn, the stand. */
static void crt_glyph(Rectangle r, float a, float sweep, bool chessboard)
{
    const TalkKit *k = kit();
    DrawRectangleRoundedLinesEx(r, 0.12f, 8, 2, kit_alpha(k->cyan, 0.8f * a));
    Rectangle screen = { r.x + 16, r.y + 14, r.width - 32, r.height - 40 };
    DrawRectangleRec(screen, kit_alpha(glass, a));
    DrawRectangleLinesEx(screen, 1, kit_alpha(k->cyan, 0.5f * a));
    if (chessboard) {                                    /* the player's game: a board, its squares */
        float side = screen.height - 28, sq = side / 8;
        float bx = screen.x + (screen.width - side) / 2, by = screen.y + 14;
        for (int i = 0; i < 64; i++)
            if ((i / 8 + i % 8) % 2 == 0)
                DrawRectangleRec((Rectangle){ bx + (i % 8) * sq, by + (i / 8) * sq, sq, sq }, kit_alpha(k->mint, 0.16f * a));
        DrawRectangleLinesEx((Rectangle){ bx, by, side, side }, 1, kit_alpha(k->mint, 0.35f * a));
    } else {
        for (int i = 0; i < 9; i++) {
            float y = screen.y + 6 + i * (screen.height - 12) / 8;
            DrawRectangleRec((Rectangle){ screen.x + 6, y, screen.width - 12, 1 }, kit_alpha(k->cyan, 0.1f * a));
        }
    }
    float sy = screen.y + 4 + (screen.height - 10) * sweep;
    DrawRectangleRec((Rectangle){ screen.x + 4, sy, screen.width - 8, 2 }, kit_alpha(k->mint, 0.9f * a));
    DrawRectangleRec((Rectangle){ screen.x + 4, sy - 6, screen.width - 8, 6 }, kit_alpha(k->mint, 0.12f * a));
    DrawRectangleRec((Rectangle){ r.x + r.width / 2 - 34, r.y + r.height, 68, 10 }, kit_alpha(k->cyan, 0.5f * a));
    DrawRectangleRec((Rectangle){ r.x + r.width / 2 - 58, r.y + r.height + 10, 116, 4 }, kit_alpha(k->cyan, 0.5f * a));
    DrawCircleV((Vector2){ r.x + r.width - 22, r.y + r.height - 12 }, 3, kit_alpha(k->mint, a));
}

static void screens_content(const float *a, double m)
{
    const Block *c1 = &blocks[CRT1], *c2 = &blocks[CRT2], *p3 = &blocks[PI3];
    crt_glyph((Rectangle){ 1288, 616, 240, 186 }, a[CRT1], (float)fmod(m / 1.4, 1.0), false);
    part("1600 x 1200 / 70 Hz", c1->r.x + 16, 834, a[CRT1]);      /* F15 */
    kind("the talk (this screen)", c1->r.x + 16, 864, a[CRT1]);
    crt_glyph((Rectangle){ 466, 616, 240, 186 }, a[CRT2], (float)fmod(m / 1.6 + 0.4, 1.0), true);
    part("1024 x 768 / 60 Hz", c2->r.x + 16, 834, a[CRT2]);       /* F22 */
    kind("the player's game", c2->r.x + 16, 864, a[CRT2]);
    kind("second display", p3->r.x + 16, 608, a[PI3]);
    fact("draws the Pi 5's state", p3->r.x + 16, 638, a[PI3]);    /* F19 */
    fact("no rules, no engine", p3->r.x + 16, 666, a[PI3]);       /* F20 */
    /* F21; the Pi 3B+'s own display.ini: "bus_format = rgb666" on BCM 4-21 */
    part("18 bits > R G B", blocks[DAC1].r.x + 16, 496, a[DAC1]);
    part("18 bits > R G B", blocks[DAC2].r.x + 16, 796, a[DAC2]);
}

/* The power board (F23): the buck, the LDO, the rails on RJ45; then its three rails, as long as
 * their voltages (V_USR, 5V and 3V3 on the RJ45 pins: circuit_sources.txt). */
static void power_content(float a)
{
    const TalkKit *k = kit();
    float x = blocks[POWER].r.x + 16;
    char line[48];
    fact("buck TPS543820", x, 620, a);
    snprintf(line, sizeof line, "%s to 5 V at 2.2 MHz", HW_POWER_IN);
    kind(line, x, 648, a);
    fact("LDO TLV1117LV33", x, 690, a);
    kind("5 V to 3.3 V", x, 718, a);
    fact("rails on RJ45 cables", x, 760, a);
    kind("(they are not Ethernet)", x, 788, a);
    static const struct { const char *name; float volts; } rails[3] = { { HW_POWER_IN, 12 }, { "5 V", 5 }, { "3.3 V", 3.3f } };
    for (int i = 0; i < 3; i++) {
        float y = 838 + i * 24, w = 150 * rails[i].volts / 12;
        DrawRectangleRec((Rectangle){ x, y, w, 10 }, kit_alpha(k->gold, (0.85f - 0.15f * i) * a));
        kit_text(k->mono, rails[i].name, x + w + 12, y - 6, KIT_NOTE, kit_alpha(k->gold, a));
    }
}

/* ---- the message loop ---- */

typedef struct {
    int step;                   /* 0..4 while the loop runs, -1 before it */
    float s;                    /* 0..1 through the step */
    float e2_present;           /* e2's tag answers (the pawn stands there) */
    float e2_red;               /* e2's red LED */
    float ring;                 /* the gold ring on e2: 0..1 while it grows */
    float chain;                /* chain A2 (lane and label) carries the message */
} Loop;

/* A block a message has just reached: bright, then back to normal in 0.4 s. */
static float arrival(float s, float at)
{
    return s < at ? 0 : 1 - kit_ease(kit_seg(s, at, 0.2));
}

static Loop loop_at(double m)
{
    Loop L = { .step = -1, .e2_present = 1 };
    if (m < LOOP_START) return L;
    double u = fmod(m - LOOP_START, ROUND_SECONDS);
    L.step = (int)(u / STEP_SECONDS);
    if (L.step >= STEPS) L.step = STEPS - 1;
    L.s = (float)(u / STEP_SECONDS - L.step);
    float s = L.s;
    switch (L.step) {
    case 0:     /* lifted: the tag stops answering, the change goes down chain A2 */
        L.ring = kit_seg(s, 0.0, 0.55);
        L.e2_present = 1 - kit_ease(kit_seg(s, 0.15, 0.25));
        L.chain = kit_ease(kit_seg(s, 0.3, 0.15)) * (1 - kit_ease(kit_seg(s, 0.9, 0.1)));
        break;
    case 1:
    case 2:
        L.e2_present = 0;
        break;
    case 3:     /* the answer comes back to e2's board, and its red LED lights */
        L.e2_present = 0;
        L.chain = kit_ease(kit_seg(s, 0.55, 0.1)) * (1 - kit_ease(kit_seg(s, 0.88, 0.1)));
        L.e2_red = kit_ease(kit_seg(s, 0.82, 0.08));
        break;
    default:    /* the pictures go out; at its end the pawn is back for the next round */
        L.e2_red = 1 - kit_ease(kit_seg(s, 0.84, 0.12));
        L.e2_present = kit_ease(kit_seg(s, 0.84, 0.12));
        break;
    }
    return L;
}

/* The loop's messages on their wires, and the blocks they reach. */
static void loop_packets(const Loop *L, float glow[BLOCKS])
{
    const TalkKit *k = kit();
    float s = L->s;
    Vector2 lane[2] = { { 310, LANE_Y(2) }, { 436, LANE_Y(2) } }, lane_back[2] = { lane[1], lane[0] };
    Vector2 l2_back[2] = { link_l2[1], link_l2[0] }, l3_back[2] = { link_l3[1], link_l3[0] };
    switch (L->step) {
    case 0:
        packet(lane, 2, kit_seg(s, 0.4, 0.45), k->mint);
        glow[CTRL] = fmaxf(glow[CTRL], arrival(s, 0.85));
        break;
    case 1:
        packet(link_l2, 2, kit_seg(s, 0.1, 0.6), k->cyan);
        glow[INPUT] = fmaxf(glow[INPUT], arrival(s, 0.7));
        break;
    case 2:
        packet(link_l3, 2, kit_seg(s, 0.1, 0.55), usb_violet);
        glow[PI5] = fmaxf(glow[PI5], arrival(s, 0.65));
        break;
    case 3:
        packet(l3_back, 2, kit_seg(s, 0.0, 0.22), usb_violet);
        packet(l2_back, 2, kit_seg(s, 0.3, 0.22), k->cyan);
        packet(lane_back, 2, kit_seg(s, 0.6, 0.2), k->mint);
        glow[INPUT] = fmaxf(glow[INPUT], arrival(s, 0.22));
        glow[CTRL] = fmaxf(glow[CTRL], arrival(s, 0.52));
        glow[RFID] = fmaxf(glow[RFID], arrival(s, 0.8));
        break;
    case 4:
        packet(link_l4a, 2, kit_seg(s, 0.05, 0.2), k->cyan);
        packet(link_l4b, 2, kit_seg(s, 0.3, 0.2), k->cyan);
        packet(link_l5, 4, kit_seg(s, 0.05, 0.55), k->cyan);
        packet(link_l6a, 2, kit_seg(s, 0.62, 0.12), k->cyan);
        packet(link_l6b, 2, kit_seg(s, 0.76, 0.16), k->cyan);
        glow[DAC1] = fmaxf(glow[DAC1], arrival(s, 0.25));
        glow[CRT1] = fmaxf(glow[CRT1], arrival(s, 0.5));
        glow[PI3] = fmaxf(glow[PI3], arrival(s, 0.6));
        glow[DAC2] = fmaxf(glow[DAC2], arrival(s, 0.74));
        glow[CRT2] = fmaxf(glow[CRT2], arrival(s, 0.92));
        break;
    default:
        break;
    }
}

/* The ticker under the diagram: the step's number, its sentence, the bytes on the wire (typed
 * as they go out), and five pips for where the round is. */
static void ticker(const Loop *L, float a)
{
    const TalkKit *k = kit();
    Rectangle r = { 40, 934, 1520, 80 };
    DrawRectangleRec(r, kit_alpha(block_fill, 0.94f * a));
    DrawRectangleLinesEx(r, 1, kit_alpha(k->rule, a));
    DrawRectangleRec((Rectangle){ r.x, r.y, 4, r.height }, kit_alpha(k->gold, a));
    if (L->step < 0) return;
    float s = L->s, in = kit_ease(kit_seg(s, 0, 0.08)) * (1 - kit_ease(kit_seg(s, 0.95, 0.05))) * a;
    char n[4];
    snprintf(n, sizeof n, "%d", L->step + 1);
    kit_text(k->mono, n, 62, r.y + 18, 40, kit_alpha(k->gold, in));
    kit_text(k->body, steps[L->step].say, 112, r.y + 10, 28, kit_alpha(k->ink, in));
    bool bytes = L->step >= 1 && L->step <= 3;
    kit_typed(k->mono, steps[L->step].wire, 112, r.y + 46, KIT_NOTE, kit_alpha(k->cyan, in), bytes ? kit_seg(s, 0.08, 0.45) : 1);
    for (int i = 0; i < STEPS; i++) {
        Color c = i == L->step ? k->gold : i < L->step ? k->muted : k->rule;
        DrawRectangleRec((Rectangle){ r.x + r.width - 132 + 24 * i, r.y + 34, 12, 12 }, kit_alpha(c, a));
    }
}

/* ---- sys_two_mcus: a panel for each microcontroller, then WHY TWO? ---- */

typedef struct {
    Rectangle r;
    Vector2 tie;                /* where it hangs from its board */
    const char *head, *line[3], *source;
    double at;                  /* when it starts to grow */
} Panel;

static const Panel panels[2] = {
    { { 40, 500, 720, 290 }, { 586, 420 }, "MCU 1  /  SCANS THE BOARD",
      { "4 SPI and 4 I2C buses, 16 chip selects",             /* F33 */
        "four tasks read four chains at once",                /* F07 */
        "each read waits 2 + 2 + 5 ms on the field" },        /* F28 */
      "board_pins.h  /  task_chain.c  /  app_config.h", 0.6 },
    { { 840, 500, 720, 290 }, { 997, 420 }, "MCU 2  /  LISTENS TO THE PLAYER",
      { "dial and buttons caught in interrupts",              /* F13 */
        "digits and lamps over I2C",                          /* F12; PROTOCOL.txt HARDWARE: SCB6, TCA9534 */
        "one USB cable to the Pi 5, for both boards" },       /* F14, F37 */
      "hw_psoc6.c  /  PROTOCOL.txt", 2.6 },
};

/* A line that fades in over 0.35 s while it rises 12 px (deck_hw.md 2.4's motion). */
static float rise(double t, double at)
{
    return kit_ease(kit_seg(t, at, 0.35));
}

static void panel(const Panel *p, double t)
{
    const TalkKit *k = kit();
    float drop = kit_ease(kit_seg(t, p->at, 0.25));
    if (drop <= 0) return;
    DrawLineEx(p->tie, (Vector2){ p->tie.x, p->tie.y + (p->r.y - p->tie.y) * drop }, 2, k->mint);
    DrawCircleV(p->tie, 4, k->mint);
    float open = kit_ease(kit_seg(t, p->at + 0.15, 0.35));
    if (open <= 0) return;
    Rectangle r = p->r;
    r.height *= open;
    DrawRectangleRec(r, kit_alpha(block_fill, 0.97f));
    DrawRectangleLinesEx(r, 2, kit_alpha(k->mint, 0.85f));
    DrawRectangleRec((Rectangle){ r.x - 1, r.y - 1, 14, 3 }, k->mint);
    DrawRectangleRec((Rectangle){ r.x - 1, r.y - 1, 3, 14 }, k->mint);
    if (open >= 1) {
        DrawRectangleRec((Rectangle){ r.x + r.width - 13, r.y + r.height - 2, 14, 3 }, k->mint);
        DrawRectangleRec((Rectangle){ r.x + r.width - 2, r.y + r.height - 13, 3, 14 }, k->mint);
    }
    float x = p->r.x + 20, y = p->r.y;
    float h = rise(t, p->at + 0.3);
    kit_text(k->mono, p->head, x, y + 18 + 12 * (1 - h), 24, kit_alpha(k->mint, h * open));
    for (int i = 0; i < 3; i++) {
        float f = rise(t, p->at + 0.3 + 0.5 * i);
        kit_text(k->body, p->line[i], x, y + 70 + 46 * i + 12 * (1 - f), KIT_BODY, kit_alpha(k->ink, f * open));
    }
    float f = rise(t, p->at + 1.3);                     /* the files, with the last line */
    kit_text(k->mono, p->source, x, y + 240 + 12 * (1 - f), KIT_NOTE, kit_alpha(k->muted, f * open));
}

/* One line centred on the page, made smaller only if the user's text would not fit. */
static float centred_line(Font font, const char *s, float y, float px, float room, Color c)
{
    float w = kit_measure(font, s, px).x;
    if (w > room && w > 0) px = floorf(px * room / w);
    kit_text_centered(font, s, 800, y, px, c);
    return px;
}

static bool report;             /* print the WHY TWO? fit once after each entry, when drawn for a capture */

static void why_two(double t, bool preview)
{
    const TalkKit *k = kit();
    const char *why1 = talk_text_or("two_mcus.why1", "The 64 chess squares are powered by one MCU, the I/O behavior by the other.");
    const char *why2 = talk_text_or("two_mcus.why2", "The scan never waits for the controls, and the controls never wait for the scan.");
    float room = 1520, h = rise(t, 5.0), r1 = rise(t, 5.4), r2 = rise(t, 6.4);
    float y = 836 + 12 * (1 - h), half = kit_measure(k->mono, "WHY TWO?", 28).x / 2;
    kit_text_centered(k->mono, "WHY TWO?", 800, y, 28, kit_alpha(k->gold, h));
    for (int side = -1; side <= 1; side += 2) {          /* a short gold rule either side */
        float inner = 800 + side * (half + 22), outer = inner + side * 140 * kit_ease_out(h);
        DrawRectangleRec((Rectangle){ fminf(inner, outer), y + 14, fabsf(outer - inner), 1 }, kit_alpha(k->gold, 0.55f * h));
    }
    float px1 = centred_line(k->body, why1, 880 + 12 * (1 - r1), 34, room, kit_alpha(k->ink, r1));
    float px2 = centred_line(k->body, why2, 926 + 12 * (1 - r2), 30, room, kit_alpha(k->ink, 0.8f * r2));
    if (preview && report) {
        printf("sys_two_mcus: WHY TWO? line 1 %.0f px wide at %.0f px (asked 34), line 2 %.0f px at %.0f px (asked 30); room %.0f px\n",
               kit_measure(k->body, why1, px1).x, px1, kit_measure(k->body, why2, px2).x, px2, room);
        fflush(stdout);
        report = false;
    }
}

/* ---- the page ---- */

static double hold_idle = -1;   /* the idle clock when the slide began to hold; -1 while it runs */

/* The clock of the motion: the slide clock, and once the slide holds, on from there on the idle
 * clock, so the loop never jumps. Drawn for a capture it is the slide clock: one t, one picture. */
static double motion_clock(const TalkPageContext *ctx)
{
    if (ctx->preview || !ctx->held) {
        hold_idle = -1;
        return ctx->t;
    }
    if (hold_idle < 0) hold_idle = ctx->idle;
    return ctx->t + (ctx->idle - hold_idle);
}

static void sys_enter(const TalkPageContext *ctx)
{
    (void)ctx;
    hold_idle = -1;
    report = true;
}

/* Both slides: variant 0 is sys_blocks, 1 sys_two_mcus (the deck's page_arg). */
static void sys_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    bool mcus = ctx->variant == 1;
    double t = ctx->t, m = motion_clock(ctx);

    /* how lit each block is and how far each link has grown; sys_two_mcus starts built */
    float a[BLOCKS], glow[BLOCKS];
    for (int i = 0; i < BLOCKS; i++) {
        a[i] = mcus ? 1 : lit(t, blocks[i].lit);
        glow[i] = mcus || t < blocks[i].lit ? 0 : 1 - kit_ease(kit_seg(t, blocks[i].lit + 0.3, 0.7));
    }
    float g1 = mcus ? 1 : grow(t, L1_AT), g2 = mcus ? 1 : grow(t, L2_AT), g3 = mcus ? 1 : grow(t, L3_AT);
    float g4a = mcus ? 1 : grow(t, blocks[DAC1].lit), g4b = mcus ? 1 : grow(t, blocks[CRT1].lit);
    float g5 = mcus ? 1 : kit_ease(kit_seg(t, L5_AT, 0.6)), g6a = mcus ? 1 : grow(t, blocks[DAC2].lit);
    float g6b = mcus ? 1 : grow(t, blocks[CRT2].lit);
    /* the rail runs out at one speed from the power board; each riser grows when it is passed */
    float rail_total = path_length(rail, 3);
    float along = mcus ? 2 * rail_total : (float)((t - RAIL_AT) / RAIL_SECONDS) * rail_total;
    float gr = fminf(fmaxf(along / rail_total, 0), 1);
    float gr_ctrl = kit_seg(along, 70 + (RISER_CTRL_X - rail[0].x), 80), gr_input = kit_seg(along, rail_total, 80);

    /* sys_two_mcus: the rest steps back, the bottom row and its links go */
    float back = mcus ? kit_ease(kit_seg(t, 0, STEP_BACK_SECONDS)) : 0;
    float behind = 1 - (1 - BACKGROUND) * back, gone = 1 - back;
    a[RFID] *= behind;
    a[PI5] *= behind;
    for (int i = DAC1; i < BLOCKS; i++) a[i] *= gone;
    glow[CTRL] = fmaxf(glow[CTRL], back);
    glow[INPUT] = fmaxf(glow[INPUT], back);
    Loop L = mcus ? (Loop){ .step = -1, .e2_present = 1 } : loop_at(m);

    kit_begin(0, -LIFT);

    /* the links, under the blocks' edges */
    for (int n = 0; n < 4; n++) {
        Vector2 lane[2] = { { 310, LANE_Y(n) }, { 436, LANE_Y(n) } };
        float hot = n == 2 ? L.chain : 0;
        link_path(lane, 2, 2 + hot, kit_mix(k->mint, k->gold, hot), g1, behind);
    }
    link_path(link_l2, 2, 2, k->cyan, g2, 1);
    link_path(link_l3, 2, 2, usb_violet, g3, behind);
    link_path(link_l4a, 2, 2, k->cyan, g4a, gone);
    link_path(link_l4b, 2, 2, k->cyan, g4b, gone);
    link_path(link_l5, 4, 2, k->cyan, g5, gone);
    link_path(link_l6a, 2, 2, k->cyan, g6a, gone);
    link_path(link_l6b, 2, 2, k->cyan, g6b, gone);
    link_path(rail, 3, 3, k->gold, gr, gone);
    Vector2 riser_ctrl[2] = { { RISER_CTRL_X, 500 }, { RISER_CTRL_X, 420 } };
    Vector2 riser_input[2] = { { RISER_INPUT_X, 500 }, { RISER_INPUT_X, 420 } };
    link_path(riser_ctrl, 2, 3, k->gold, gr_ctrl, gone);
    link_path(riser_input, 2, 3, k->gold, gr_input, gone);

    /* their labels */
    link_label(373, 126, "4 x FFC", "SPI 2 MHz", "+ I2C", k->mint, g1 * behind);           /* F16 */
    link_label(799, 156, "RJ45", "UART", "115200", k->cyan, g2);                           /* F17 */
    link_label(1195, 156, "USB", "UART", "115200", usb_violet, g3 * behind);               /* F18 */
    static const char *const ethernet[3] = { "ETHERNET", "STATE", "30 / s" };              /* F19 */
    for (int i = 0; i < 3; i++)
        kit_text_right(k->mono, ethernet[i], 1183, 464 + 26 * i, KIT_NOTE, kit_alpha(i ? k->muted : k->cyan, g5 * gone));
    kit_text_centered(k->mono, "VGA", 799, 762, KIT_NOTE, kit_alpha(k->cyan, g6b * gone));     /* F21 */
    char power[64];                                                                        /* F23, F23-IN */
    snprintf(power, sizeof power, "RJ45 POWER  %s / 5 V / 3.3 V", HW_POWER_IN);
    kit_text(k->mono, power, 204, 464, KIT_NOTE, kit_alpha(k->gold, gr * gone));

    /* the messages on the wires (they enter the blocks under their edges), then the blocks */
    if (!mcus) loop_packets(&L, glow);
    for (int i = 0; i < BLOCKS; i++) if (a[i] > 0.004f) block_frame(&blocks[i], a[i], glow[i]);
    rfid_content(a[RFID], L.e2_present, L.e2_red, L.ring, L.chain);
    ctrl_content(a[CTRL]);
    input_content(a[INPUT], m);
    pi5_content(a[PI5]);
    if (gone > 0.004f) {
        screens_content(a, m);
        power_content(a[POWER]);
    }

    if (!mcus) {
        float in = kit_ease(kit_seg(m, LOOP_START - 0.3, 0.3));
        if (in > 0) ticker(&L, in);
    } else {
        /* a message crosses L2 every 2 s: the input board's poll, then the control board's answer */
        double p = fmod(m, 2.0);
        bool answer = fmod(floor(m / 2.0), 2.0) >= 1;
        Vector2 poll[2] = { link_l2[1], link_l2[0] };
        packet(answer ? link_l2 : poll, 2, kit_seg(p, 0.4, 0.9), k->cyan);
        for (int i = 0; i < 2; i++) panel(&panels[i], t);
        why_two(t, ctx->preview);
    }
    kit_end();
}

const TalkPage page_sys_blocks = { .id = "sys_blocks", .length = BLOCKS_SECONDS, .enter = sys_enter, .draw = sys_draw,
                                   .needs = "nothing: the facts of hw_facts.h" };
const TalkPage page_sys_two_mcus = { .id = "sys_two_mcus", .length = MCUS_SECONDS, .enter = sys_enter, .draw = sys_draw,
                                     .needs = "config/talk_text.conf: two_mcus.why1 and two_mcus.why2" };

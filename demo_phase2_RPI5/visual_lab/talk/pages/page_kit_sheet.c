/*
 * page_kit_sheet.c - the page of the slide kit_sheet, "Kit test sheet": every piece of the
 * drawing kit (talk_kit.h) on one page. The deck row is off (LAB_TALK_DECK_ALL=1 shows it);
 * it is there so the first deploy can time the kit on the Pi 5 through the real loop before
 * any page lane builds on it, and so the kit's test (tests/talk_kit_preview.c) and the
 * program draw the very same sheet.
 *
 * Six cards on titled panels, each piece named under it in mono: type at 22, 30, 44, 64 and
 * 124 px (the last two in the head face); a chessboard with a tint, a ring, an arrow, raw
 * numbers and a call-out; the five chip states and keycaps; the three number formats; lines,
 * a pulse and arrows in motion; the "not available" and "warming up" frames. Every word and
 * number is real: titles of the deck, the slide keys talk_controls.c has, presentation.h's
 * square numbers, the CRT's size and refresh, the talk's budget from config/talk.conf. The sheet
 * builds up over 4 s and holds; the pulse and the warming sweep move on the idle clock (on
 * the slide clock when drawn for a capture, so a capture is the same every time). Drawn for
 * a capture (ctx->preview), it prints what it handed the GPU (talk_kit_stats.h).
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_kit_stats.h"
#include "../talk_text.h"

#include <math.h>
#include <stdio.h>

#define SHEET_SECONDS 4.0
#define ROW1_TOP 64             /* two wide cards */
#define ROW1_H 520
#define ROW2_TOP 608            /* four narrow ones */
#define ROW2_H 398
#define NARROW 358              /* (1504 - 3 x 24) / 4 */

static bool report;             /* print the counts once after each entry, when drawn for a capture */

/* A caption under a piece: the kit function's name, mono 22, muted. */
static void name(const char *s, float x, float y)
{
    kit_label(s, x, y, kit()->muted);
}

static Rectangle narrow_card(int i)
{
    return (Rectangle){ 48 + i * (NARROW + 24), ROW2_TOP, NARROW, ROW2_H };
}

/* ---- TYPE: the five sizes, typed in one after another ---- */

static void card_type(double t)
{
    const TalkKit *k = kit();
    Rectangle r = { 48, ROW1_TOP, 640, ROW1_H };
    kit_panel_titled(r, "TYPE   kit_text");
    static const struct { float px; const char *size, *text; } rows[] = {
        { KIT_NOTE, "22", "four antennas, one reader" },   /* the deck's subtitle of rfid_board */
        { KIT_BODY, "30", "one move, byte by byte" },      /* ... of sys_blocks */
        { KIT_HEAD, "44", "Iterative deepening" },         /* the title of bot_deepening */
        { KIT_TITLE, "64", "Move ordering" },              /* ... of bot_ordering */
        { 124, "124", "Chess" },                           /* ... of title, "Chess System" */
    };
    float y = r.y + 76;
    for (int i = 0; i < 5; i++) {
        float px = rows[i].px;
        /* the size on the sample's baseline (0.81 of a body line, 0.77 of a mono line down) */
        kit_text_right(k->mono, rows[i].size, r.x + 92, y + 0.81f * px - 0.773f * KIT_NOTE, KIT_NOTE, k->muted);
        kit_typed(k->body, rows[i].text, r.x + 120, y, px, i == 4 ? k->mint : k->ink, kit_seg(t, 0.2 + 0.3 * i, 0.5));
        y += px + (i < 3 ? 20 : 8);
    }
    name("px: the body face at its real size;", r.x + 24, r.y + r.height - 70);
    name("64 and 124 px: the head face, a 96 px atlas", r.x + 24, r.y + r.height - 42);
}

/* ---- CHESSBOARD: the start position, where the knight on g1 can go, raw square numbers ---- */

static void card_board(double t)
{
    const TalkKit *k = kit();
    Rectangle r = { 720, ROW1_TOP, 832, ROW1_H };
    kit_panel_titled(r, "CHESSBOARD   kit_board");
    static const char start[65] = "RNBQKBNR" "PPPPPPPP" "        " "        " "        " "        " "pppppppp" "rnbqkbnr";
    KitBoard b = { .rect = { r.x + 64, r.y + 64, 416, 416 }, .cells = start };
    kit_board(&b);
    for (int i = 0; i < 8; i++) {                       /* coordinates, as the play screen puts them */
        char file[2] = { (char)('a' + i), 0 }, rank[2] = { (char)('8' - i), 0 };
        Rectangle sq = kit_board_square(&b, i);
        kit_text_centered(k->mono, file, sq.x + sq.width / 2, b.rect.y + b.rect.height + 6, KIT_NOTE, k->muted);
        sq = kit_board_square(&b, (7 - i) * 8);
        kit_text_right(k->mono, rank, b.rect.x - 14, sq.y + (sq.height - KIT_NOTE) / 2, KIT_NOTE, k->muted);
    }
    /* a1 is square 0 (presentation.h): the empty middle squares show their numbers */
    float numbers = kit_seg(t, 1.0, 0.6);
    for (int sq = 16; sq < 48; sq++) kit_board_number(&b, sq, sq, kit_alpha(k->muted, numbers));
    /* g1 = 6; its knight can go to f3 = 21 and h3 = 23 */
    kit_board_tint(&b, (1ull << 21) | (1ull << 23), k->mint, 0.32f * kit_ease(kit_seg(t, 1.4, 0.5)));
    if (t >= 1.8) kit_board_ring(&b, 6, k->gold, 3);
    Rectangle g1 = kit_board_square(&b, 6), f3 = kit_board_square(&b, 21);
    kit_arrow((Vector2){ g1.x + g1.width / 2, g1.y + g1.height / 2 - 10 }, (Vector2){ f3.x + f3.width / 2 + 4, f3.y + f3.height / 2 + 12 },
              6, kit_alpha(k->cyan, 0.9f), kit_ease_out(kit_seg(t, 2.0, 0.7)));

    /* the side: what each mark is, and a call-out on h4 */
    float side = b.rect.x + b.rect.width + 48, w = r.x + r.width - 24 - side, y = b.rect.y;
    static const char *const marks[4][2] = {
        { "kit_board_tint", "the knight's moves" },
        { "kit_board_ring", "g1, the knight" },
        { "kit_arrow", "Ng1-f3, to share k" },
        { "kit_board_number", "squares 16 to 47" },
    };
    Color swatch[4] = { kit_alpha(k->mint, 0.5f), k->gold, k->cyan, k->muted };
    for (int i = 0; i < 4; i++) {
        kit_chip((Rectangle){ side, y + 1, 20, 20 }, "", swatch[i], i != 3);
        kit_label(marks[i][0], side + 32, y, k->ink);
        y = kit_paragraph(k->mono, marks[i][1], (Rectangle){ side + 32, y + 28, w - 32, 0 }, KIT_NOTE, k->muted) + 10;
    }
    Rectangle h4 = kit_board_square(&b, 31);
    float callout = kit_ease(kit_seg(t, 2.6, 0.4));
    Rectangle box = { side, b.rect.y + b.rect.height - 112, w, 112 };
    if (callout > 0)
        kit_callout((Vector2){ h4.x + h4.width - 9, h4.y + h4.height - 9 }, box, "h4 IS SQUARE 31\na1 = 0 and h8 = 63,\neight squares a rank",
                    kit_alpha(k->cyan, callout));
    kit_label("kit_callout", side, box.y + box.height + 6, kit_alpha(k->muted, callout));    /* arrives with it */
}

/* ---- CHIPS AND KEYS: the five chip states, keycaps ---- */

static void card_chips(double t)
{
    const TalkKit *k = kit();
    Rectangle r = narrow_card(0);
    kit_panel_titled(r, "CHIPS   kit_chip");
    static const char *const label[5] = { "OFF", "MINT", "GOLD", "CYAN", "ALARM" };
    Color accent[5] = { k->mint, k->mint, k->gold, k->cyan, k->alarm };
    float x = r.x + 24, w = (r.width - 48 - 2 * 12) / 3;
    for (int i = 0; i < 5; i++) {                       /* three, then two centred under them */
        float cx = i < 3 ? x + i * (w + 12) : x + (w + 12) / 2 + (i - 3) * (w + 12);
        kit_chip((Rectangle){ cx, r.y + 68 + (i / 3) * 56, w, 44 }, label[i], accent[i], i > 0 && t >= 0.6 + 0.25 * i);
    }
    name("off, and on in each accent", x, r.y + 180);

    static const struct { const char *key, *does; } keys[3] = { { "SPACE", "NEXT" }, { "HOME", "FIRST" }, { "END", "LAST" } };
    float kx = x;
    for (int i = 0; i < 3; i++) {
        float cap = fmaxf(44, kit_measure(k->mono, keys[i].key, KIT_NOTE).x + 28);
        kit_keycap(kx, r.y + 236, keys[i].key);
        kit_text_centered(k->mono, keys[i].does, kx + cap / 2, r.y + 288, KIT_NOTE, k->ink);
        kx += cap + 20;
    }
    name("kit_keycap: the slide keys", x, r.y + 330);
    kit_source("talk_controls.c", x, r.y + 358);
}

/* ---- NUMBERS: the three formats, with real values and where they come from ---- */

static void card_numbers(double t)
{
    const TalkKit *k = kit();
    Rectangle r = narrow_card(1);
    kit_panel_titled(r, "NUMBERS   kit_count");
    const char *value[3] = { kit_count(1600.0 * 1200.0), kit_si(1.0 / 70, "s"), kit_clock(talk_setting("talk_seconds", 480)) };
    static const char *const what[3] = { "kit_count", "kit_si", "kit_clock" };
    static const char *const from[3] = { "pixels on the main CRT\n1600 x 1200 (main.c)", "one refresh at 70 Hz\nplatform/display.ini",
                                         "the talk's budget\nconfig/talk.conf" };
    float y = r.y + 68, show = kit_ease(kit_seg(t, 1.6, 0.5));
    for (int i = 0; i < 3; i++) {
        kit_text(k->mono, value[i], r.x + 24, y, KIT_BODY, kit_alpha(k->gold, show));
        kit_text_right(k->mono, what[i], r.x + r.width - 24, y + KIT_BODY - KIT_NOTE - 1, KIT_NOTE, kit_alpha(k->mint, show));
        y = kit_paragraph(k->mono, from[i], (Rectangle){ r.x + 24, y + 40, r.width - 48, 0 }, KIT_NOTE, kit_alpha(k->muted, show)) + 12;
    }
}

/* ---- LINES: a mitred polyline, a pulse on it, a translucent one, arrows ---- */

static void card_lines(double t, double idle)
{
    const TalkKit *k = kit();
    Rectangle r = narrow_card(2);
    kit_panel_titled(r, "LINES   kit_polyline");
    const Vector2 path[6] = { { r.x + 32, r.y + 214 }, { r.x + 96, r.y + 112 }, { r.x + 160, r.y + 178 },
                              { r.x + 222, r.y + 92 }, { r.x + 270, r.y + 204 }, { r.x + 326, r.y + 128 } };
    float drawn = kit_ease(kit_seg(t, 0.6, 1.6));
    kit_polyline(path, 6, 14, kit_alpha(k->cyan, 0.35f), 1);
    kit_polyline(path, 6, 5, k->cyan, drawn);
    if (drawn >= 1) kit_pulse(path, 6, (float)fmod(idle, 2.4) / 2.4f, 7, k->gold);
    name("14 px at 0.35; 5 px to a share", r.x + 24, r.y + 244);
    name("kit_pulse: a dot on the path", r.x + 24, r.y + 272);
    float go = kit_ease_out(kit_seg(t, 2.2, 0.6));
    kit_arrow((Vector2){ r.x + 24, r.y + 326 }, (Vector2){ r.x + 164, r.y + 326 }, 4, k->mint, go);
    kit_arrow((Vector2){ r.x + r.width - 24, r.y + 326 }, (Vector2){ r.x + 194, r.y + 326 }, 4, k->alarm, go);
    name("kit_arrow", r.x + 24, r.y + 350);
}

/* ---- STATES: kit_missing and kit_warming ---- */

static void card_states(double idle)
{
    Rectangle r = narrow_card(3);
    kit_panel_titled(r, "STATES   kit_missing");
    kit_missing((Rectangle){ r.x + 24, r.y + 68, r.width - 48, 196 }, "The stored search", "config/talk.conf:\nsession = talk_session");
    kit_warming((Rectangle){ r.x + 24, r.y + 276, r.width - 48, 72 }, "LOADING THE FIELD", idle);
    name("kit_warming", r.x + 24, r.y + 350);
}

/* ---- the page ---- */

static void sheet_enter(const TalkPageContext *ctx)
{
    (void)ctx;
    report = true;
}

static void sheet_draw(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    double t = ctx->t, idle = ctx->preview ? ctx->t : ctx->idle;
    kit_stats_reset();
    kit_label("DRAWING KIT  /  EVERY PIECE, ONE SHEET", 48, 20, k->mint);
    kit_text_right(k->mono, "visual_lab/talk/talk_kit.h", 1552, 20, KIT_NOTE, k->muted);
    card_type(t);
    card_board(t);
    card_chips(t);
    card_numbers(t);
    card_lines(t, idle);
    card_states(idle);
    if (ctx->preview && report) {
        KitStats s = kit_stats();
        printf("Kit sheet at t = %.2f s: %u primitives (quads), %u glyphs in %u texts, %u flattens\n", t, s.quads, s.glyphs,
               s.texts, s.flattens);
        fflush(stdout);
        report = false;
    }
}

const TalkPage page_kit_sheet = { .id = "kit_sheet", .length = SHEET_SECONDS, .enter = sheet_enter, .draw = sheet_draw,
                                  .needs = "nothing: the kit, its fonts and pieces.c" };

/*
 * comp_testcard.c - the second display's test card (TALK_COMPANION_TESTCARD, 255): the
 * companion that proves a take-over and the slide's clock on the real hardware, and serves
 * the tests. No slide of the talk uses it; a device check or a test master asks for it.
 *
 * It shows only what this display receives or works out: the slide's clock t (this
 * display's own copy, from the link's clock base and rate), large, with a bar of ten cells
 * that fills once a second while the clock runs and stands still while it is held; RUNNING
 * or HELD (from rate); what the Pi 5 sent in the SECOND section (view, companion, slide,
 * epoch, clock base); how long this picture has been up (idle, which never stops, with a
 * turning dot) and the canvas size. The epoch lights up for a moment whenever it changes
 * (idle starts again at every new epoch). A row of colour pairs checks the kit's blend on the
 * real driver: the left half of each pair is a translucent colour over the panel, the right
 * half the same mix drawn opaque, so the halves match only while the canvas alpha stays 255
 * (the last pass multiplies colour by alpha). Corner marks show the picture's own edges.
 *
 * How it draws: the clock's digits come from a large mono atlas loaded once in init, so they
 * are sharp at their size; every shape is drawn first, in this file's own fast_lines block,
 * then every word through the kit, all inside one kit_begin(0, 0) block (CONTRACT.md 5.7).
 * The picture is a pure function of the context: the same context gives the same pixels on
 * OpenGL 2.1 (the Pi 3B+) and 3.3, which make check_companions compares byte for byte.
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../../tree3d/fast_lines.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define DIGIT_FONT "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf"   /* the secondary's mono face */
#define DIGIT_PX 180          /* the clock's size: digits about 100 px tall */
#define FRESH_SECONDS 0.8     /* how long a new epoch stays lit */

/* The layout, on the 1024 x 768 canvas. Columns start at 20 and end at 1004, as the house header. */
static const Rectangle chip = { 784, 112, 220, 56 };          /* RUNNING or HELD */
static const Rectangle bar = { 20, 258, 984, 38 };            /* one second of t, ten cells */
static const Rectangle sent = { 20, 344, 482, 224 };          /* what the Pi 5 sent */
static const Rectangle here = { 522, 344, 482, 224 };         /* what this display works out */
static const float pairs_y = 622, pairs_h = 50;               /* the blend check's colour pairs */
static const float footer_y = 728;                            /* the footer's rule */
enum { CELLS = 10, CELL_GAP = 4, ROW_FIRST = 60, ROW_STEP = 32, PAIRS = 4, PAIR_W = 228, PAIR_GAP = 24 };

/* The blend check: a colour of the palette at a share of alpha, over the panel colour. */
typedef struct { const char *name; int colour; float alpha; } BlendPair;
enum { PAIR_MINT, PAIR_CYAN, PAIR_GOLD };
static const BlendPair blend_pairs[PAIRS] = {
    { "mint 25%", PAIR_MINT, 0.25f }, { "mint 75%", PAIR_MINT, 0.75f },
    { "cyan 50%", PAIR_CYAN, 0.50f }, { "gold 50%", PAIR_GOLD, 0.50f },
};

static Font digits;          /* the clock's glyphs at DIGIT_PX; its texture id is 0 when it could not be loaded */

static void card_init(Font body, Font mono)
{
    (void)body;
    (void)mono;
    int codepoints[] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '.' };
    if (digits.texture.id) return;
    if (!FileExists(DIGIT_FONT)) return;
    digits = LoadFontEx(DIGIT_FONT, DIGIT_PX, codepoints, (int)(sizeof codepoints / sizeof codepoints[0]));
    if (digits.glyphCount > 0 && digits.texture.id) SetTextureFilter(digits.texture, TEXTURE_FILTER_BILINEAR);
    else digits = (Font){ 0 };
}

static void card_close(void)
{
    if (digits.texture.id) UnloadFont(digits);
    digits = (Font){ 0 };
}

static Color pair_colour(const TalkKit *k, int which)
{
    return which == PAIR_CYAN ? k->cyan : which == PAIR_GOLD ? k->gold : k->mint;
}

static Rectangle pair_rect(int i)
{
    return (Rectangle){ 20.0f + (float)i * (PAIR_W + PAIR_GAP), pairs_y, PAIR_W, pairs_h };
}

static Rectangle cell_rect(int i)
{
    float inner = bar.width - 8, w = (inner - (CELLS - 1) * CELL_GAP) / CELLS;
    return (Rectangle){ bar.x + 4 + (float)i * (w + CELL_GAP), bar.y + 4, w, bar.height - 8 };
}

/* ---- shapes: one fast_lines block, drawn before any word ---- */

static void panel(Rectangle r, const TalkKit *k)
{
    fast_rect(r, k->panel);
    fast_rect_lines(r, 1, k->rule);
    fast_rect((Rectangle){ r.x + 1, r.y + 13, 3, 24 }, k->mint);                   /* the title's mark */
    fast_rect((Rectangle){ r.x + 20, r.y + 48, r.width - 40, 1 }, k->rule);        /* under the title */
}

/* A ring and a dot that goes round it once a second of idle: this display is drawing. */
static void spinner(Vector2 centre, float radius, double idle, const TalkKit *k)
{
    Color ring = kit_mix(k->panel, k->muted, 0.45f);
    for (int i = 0; i < 32; i++) {
        float a0 = (float)i / 32 * 2 * PI, a1 = (float)(i + 1) / 32 * 2 * PI;
        fast_line((Vector2){ centre.x + cosf(a0) * radius, centre.y + sinf(a0) * radius },
                  (Vector2){ centre.x + cosf(a1) * radius, centre.y + sinf(a1) * radius }, 2, ring);
    }
    float turn = (float)(idle - floor(idle)) * 2 * PI - PI / 2;   /* from 12 o'clock, clockwise */
    fast_circle((Vector2){ centre.x + cosf(turn) * radius, centre.y + sinf(turn) * radius }, 5, k->mint);
}

static void shapes(const CompanionContext *c, const TalkKit *k, bool running, float second)
{
    Color state = running ? k->mint : k->gold;
    float w = (float)c->width, h = (float)c->height;
    fast_lines_begin();

    /* Corner marks: the picture's own edges, for a look at the CRT's borders. */
    const float arm = 16, thick = 2;
    fast_rect((Rectangle){ 0, 0, arm, thick }, k->muted);          fast_rect((Rectangle){ 0, 0, thick, arm }, k->muted);
    fast_rect((Rectangle){ w - arm, 0, arm, thick }, k->muted);    fast_rect((Rectangle){ w - thick, 0, thick, arm }, k->muted);
    fast_rect((Rectangle){ 0, h - thick, arm, thick }, k->muted);  fast_rect((Rectangle){ 0, h - arm, thick, arm }, k->muted);
    fast_rect((Rectangle){ w - arm, h - thick, arm, thick }, k->muted);
    fast_rect((Rectangle){ w - thick, h - arm, thick, arm }, k->muted);

    /* RUNNING or HELD. */
    fast_rect(chip, kit_mix(k->bg, state, 0.14f));
    fast_rect_lines(chip, 2, state);

    /* One second of t in ten cells: filled while the clock runs, standing still while held. */
    fast_rect_lines(bar, 1, k->rule);
    for (int i = 0; i < CELLS; i++) {
        Rectangle cell = cell_rect(i);
        fast_rect(cell, kit_mix(k->bg, k->rule, 0.55f));
        float share = second * CELLS - (float)i;
        if (share > 0) fast_rect((Rectangle){ cell.x, cell.y, cell.width * (share < 1 ? share : 1), cell.height }, state);
    }

    panel(sent, k);
    panel(here, k);
    spinner((Vector2){ here.x + here.width - 42, here.y + ROW_FIRST + 15 }, 13, c->idle, k);

    /* The blend check: left half translucent over the panel colour, right half the same mix, opaque. */
    for (int i = 0; i < PAIRS; i++) {
        Rectangle r = pair_rect(i), left = { r.x, r.y, r.width / 2, r.height }, right = { r.x + r.width / 2, r.y, r.width / 2, r.height };
        Color colour = pair_colour(k, blend_pairs[i].colour);
        fast_rect(left, k->panel);
        fast_rect(left, kit_alpha(colour, blend_pairs[i].alpha));
        fast_rect(right, kit_mix(k->panel, colour, blend_pairs[i].alpha));
        fast_rect_lines((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 1, k->rule);
        fast_rect((Rectangle){ right.x - 1, r.y - 9, 2, 7 }, k->muted);            /* where the halves meet */
    }

    /* The footer's rule. */
    fast_rect((Rectangle){ 20, footer_y, w - 40, 1 }, k->rule);
    fast_lines_end();
}

/* ---- words: everything through the kit ---- */

static const char *view_name(int32_t view)
{
    switch (view) {
    case LAB_SECOND_AUTO:     return "auto (the old loops)";
    case LAB_SECOND_PLAYER:   return "player";
    case LAB_SECOND_TIMELINE: return "timeline";
    case LAB_SECOND_PAGE:     return "page";
    default:                  return "not known";
    }
}

/* A label and its value on one row of a panel. */
static void row(Rectangle r, int i, const char *label, const char *value, Color c, const TalkKit *k)
{
    float y = r.y + ROW_FIRST + (float)i * ROW_STEP;
    kit_text(k->mono, label, r.x + 20, y + 3, KIT_NOTE, k->muted);
    kit_text_fit(k->mono, value, r.x + 168, y, 26, 18, r.width - 188, c);
}

/* Where a glyph's ink begins (left) and ends (bottom), from the top left of its text at px:
 * the font's own metrics, so that two faces or sizes line up on the ink, not on their boxes.
 * A font without glyphs (the kit not loaded yet) gives plain estimates. */
static bool has_glyphs(Font f)
{
    return f.glyphCount > 0 && f.glyphs && f.recs && f.baseSize > 0;
}

static float glyph_left(Font f, int codepoint, float px)
{
    if (!has_glyphs(f)) return 0;
    int i = GetGlyphIndex(f, codepoint);
    return (float)f.glyphs[i].offsetX * px / (float)f.baseSize;
}

static float glyph_bottom(Font f, int codepoint, float px)
{
    if (!has_glyphs(f)) return px * 0.8f;
    int i = GetGlyphIndex(f, codepoint);
    return ((float)f.glyphs[i].offsetY + f.recs[i].height) * px / (float)f.baseSize;
}

/* t as 0012.34 with its ink starting at x, the leading zeros dim, and the unit after it. */
static void clock_digits(double t, float x, float y, Color bright, const TalkKit *k)
{
    Font f = digits.texture.id ? digits : k->mono;
    char text[32], zeros[32];
    snprintf(text, sizeof text, "%07.2f", t);
    size_t dim = 0;
    while (text[dim] == '0' && text[dim + 1] && text[dim + 1] != '.') dim++;
    memcpy(zeros, text, dim);
    zeros[dim] = 0;
    x -= glyph_left(f, '0', DIGIT_PX);
    float rest = dim ? x + kit_measure(f, zeros, DIGIT_PX).x + 0.5f : x;   /* one more spacing: the next glyph's place */
    kit_text(f, zeros, x, y, DIGIT_PX, kit_mix(k->bg, bright, 0.24f));
    kit_text(f, text + dim, rest, y, DIGIT_PX, bright);
    float end = x + kit_measure(f, text, DIGIT_PX).x;
    float unit_y = y + glyph_bottom(f, '0', DIGIT_PX) - glyph_bottom(k->mono, 's', 60);   /* on the digits' baseline */
    kit_text(k->mono, "s", end + 18, unit_y, 60, k->muted);
}

static void words(const CompanionContext *c, const TalkKit *k, bool running, double t)
{
    const LabSecond *s = &c->state->second;
    Color state = running ? k->mint : k->gold;
    char value[96];

    /* The clock, and its state. */
    kit_text(k->mono, "SLIDE CLOCK  t", 20, 104, KIT_NOTE, k->muted);
    clock_digits(t, 20, 100, running ? k->ink : k->gold, k);
    kit_text_centered(k->mono, running ? "RUNNING" : "HELD", chip.x + chip.width / 2, chip.y + 13, KIT_BODY, state);
    kit_text(k->mono, "rate", chip.x, 192, KIT_NOTE, k->muted);
    snprintf(value, sizeof value, "%.2f", c->rate);
    kit_text_right(k->mono, value, chip.x + chip.width, 186, KIT_BODY, k->ink);

    float below = bar.y + bar.height + 8;
    kit_text(k->mono, "0", bar.x, below, KIT_NOTE, k->muted);
    kit_text_centered(k->mono, "0.5", bar.x + bar.width / 2, below, KIT_NOTE, k->muted);
    kit_text_right(k->mono, "1 s", bar.x + bar.width, below, KIT_NOTE, k->muted);

    /* What the Pi 5 sent. */
    kit_text(k->mono, "FROM THE MAIN COMPUTER", sent.x + 20, sent.y + 14, KIT_NOTE, k->mint);
    row(sent, 0, "view", view_name(s->view), k->ink, k);
    const char *name = talk_companion_name(s->companion);
    snprintf(value, sizeof value, "%d  %s", (int)s->companion, name ? name : "(not in this build)");
    row(sent, 1, "companion", value, k->ink, k);
    if (s->slide_id[0] && s->slides > 0) snprintf(value, sizeof value, "%.23s  %d of %d", s->slide_id, (int)s->slide + 1, (int)s->slides);
    else snprintf(value, sizeof value, "%s", s->slide_id[0] ? s->slide_id : "not known");
    row(sent, 2, "slide", value, s->slide_id[0] ? k->ink : k->muted, k);
    float fresh = c->idle < FRESH_SECONDS ? (float)(c->idle / FRESH_SECONDS) : 1;
    snprintf(value, sizeof value, "%u", (unsigned)c->epoch);
    row(sent, 3, "epoch", value, kit_mix(k->mint, k->ink, fresh), k);
    snprintf(value, sizeof value, "%.2f s", s->base_seconds);
    row(sent, 4, "clock base", value, k->ink, k);

    /* What this display works out. */
    kit_text(k->mono, "ON THIS DISPLAY", here.x + 20, here.y + 14, KIT_NOTE, k->mint);
    snprintf(value, sizeof value, "%.2f s", c->idle);
    row(here, 0, "idle", value, k->ink, k);
    kit_text(k->mono, "the time this picture is up;", here.x + 168, here.y + ROW_FIRST + ROW_STEP + 3, KIT_NOTE, k->muted);
    kit_text(k->mono, "it runs on while t is held", here.x + 168, here.y + ROW_FIRST + 2 * ROW_STEP + 3, KIT_NOTE, k->muted);
    snprintf(value, sizeof value, "%d x %d", c->width, c->height);
    row(here, 3, "picture", value, k->ink, k);

    /* The blend check. */
    kit_text(k->mono, "BLEND CHECK", 20, pairs_y - 38, KIT_NOTE, k->mint);
    kit_text_right(k->mono, "left translucent, right mixed: each pair matches", 1004, pairs_y - 38, KIT_NOTE, k->muted);
    for (int i = 0; i < PAIRS; i++) {
        Rectangle r = pair_rect(i);
        kit_text_centered(k->mono, blend_pairs[i].name, r.x + r.width / 2, r.y + r.height + 10, KIT_NOTE, k->muted);
    }

    /* Where t comes from. */
    kit_text(k->mono, "t = clock base + (master's clock now - its reading at the base) x rate", 20, footer_y + 9, 20, k->muted);
    kit_text_right(k->mono, "link_second_time()", 1004, footer_y + 9, 20, k->muted);
}

static void card_draw(const CompanionContext *c)
{
    static const LabSnapshot nothing;
    CompanionContext card = *c;
    if (!card.state) card.state = &nothing;
    if (card.width <= 0 || card.height <= 0) { card.width = 1024; card.height = 768; }
    const TalkKit *k = kit();
    bool running = card.rate > 0;
    double t = isfinite(card.t) && card.t > 0 ? fmin(card.t, 9999.99) : 0;
    double shown = floor(t * 100 + 1e-7) / 100;   /* hundredths, cut as a stopwatch does: never ahead of the bar */
    float second = (float)(t - floor(t));

    ClearBackground(k->bg);
    kit_begin(0, 0);
    shapes(&card, k, running, second);
    companion_header(&card, "ECE453 / PAGE COMPANION TEST", "The slide's clock, as the link carries it to this display");
    words(&card, k, running, shown);
    kit_end();
}

const Companion companion_testcard = { .id = TALK_COMPANION_TESTCARD, .name = "testcard", .init = card_init,
                                       .draw = card_draw, .close = card_close };

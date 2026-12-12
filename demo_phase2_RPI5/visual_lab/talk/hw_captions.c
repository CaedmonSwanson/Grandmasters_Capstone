/*
 * hw_captions.c - the caption pieces of the hardware window slides (hw_captions.h): TITLE, STRIP,
 * CALLOUT and CARD in one style, deck_hw.md 2.4, and the check that keeps them readable.
 *
 * The look. Every piece is a dark box over the 3D scene with words in the kit's faces and colours
 * (talk_kit.h): the TITLE is black at 0.82 with no outline, like the GUI's floating buttons beside
 * it; STRIP and CARD are a near-black green at 0.94 with a 1 px green rule, the CARD with a 4 px bar
 * in its colour; a CALLOUT, always mint, is black at 0.88 with an outline at half, and a leader that
 * grows to a dot on its part. Each box is made opaque first (kit_flatten), so the scene's own alpha
 * never dims the words on the CRT. The TITLE is there from the first frame (the slide change
 * dissolves it in, and it must not wait for a clock held at 0); every other piece fades in over
 * 0.35 s while rising 12 px, its words on whole pixels, so they stay sharp once in. All positions
 * are canvas pixels; on an RFID or SCAN overlay (origin under the 96 px header) they are moved up
 * by 96 here.
 *
 * The check (LAB_TALK_CAPTION_CHECK=1, for scripted runs): every piece drawn in a picture is noted
 * with its resting rectangle; a piece outside x 0 to 1600 and y 104 to 1118 (the TITLE apart), two
 * pieces that overlap, a piece over a place a page keeps clear (the input board's status strip and
 * legend, the scene's live event tags), or a text under 22 px
 * prints CAPTION CHECK FAIL with the slide, the time and the reason, and ends the program with status
 * 4. The pages are drawn by the program's own loop, so ending there is the only way a page can fail
 * a run; it happens only with the variable set.
 */
#include "hw_captions.h"
#include "talk_kit.h"
#include "talk_text.h"
#include "../tree3d/rfid.h"
#include "../tree3d/system_scene.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CANVAS_W 1600
#define CAPTION_TOP 104         /* captions stay below the header's rule ... */
#define CAPTION_BOTTOM 1118     /* ... and above the footer */
#define MIN_TEXT_PX 22.0f
#define MAX_NOTES 32
#define LEADER_PX 2.0f          /* a leader's width: deck_hw.md's 1.5 px reads thin on the CRT */

/* The pieces' own colours (deck_hw.md 2.4; the scenes' labels use the same). */
static const Color strip_fill = { 3, 10, 7, 240 };     /* {3,10,7} at 0.94 */
static const Color strip_line = { 40, 78, 54, 255 };

/* The picture being drawn. */
static struct {
    const TalkPageContext *ctx;
    float oy;                   /* canvas y of the overlay's origin: 0 on SYSTEM, 96 under the header */
} pic;

/* The check: the pieces of this picture (and the places they must keep clear of), and whether it runs
 * at all (-1: not read yet). */
static int check_state = -1;
static int note_count;
static Rectangle note_rect[MAX_NOTES];
static const char *note_name[MAX_NOTES];
static bool note_zone[MAX_NOTES];

static bool check_on(void)
{
    if (check_state < 0) {
        const char *v = getenv("LAB_TALK_CAPTION_CHECK");
        check_state = v && v[0] == '1';
        if (check_state) { printf("Caption check: on (LAB_TALK_CAPTION_CHECK=1)\n"); fflush(stdout); }
    }
    return check_state == 1;
}

static void fail(const char *why)
{
    const TalkPageContext *c = pic.ctx;
    printf("CAPTION CHECK FAIL: %s at t = %.2f s: %s\n", c && c->slide ? c->slide->id : "?", c ? c->t : 0.0, why);
    fflush(stdout);
    exit(4);
}

static bool overlap(Rectangle a, Rectangle b)
{
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

/* Something at rest at r (canvas pixels) is in this picture: a piece (inside the caption area unless
 * it is the TITLE), or a zone, a place the pieces keep clear of. A piece may overlap no other piece and
 * no zone; zones may overlap each other. */
typedef enum { PIECE, TITLE_PIECE, ZONE } NoteKind;
static void note(Rectangle r, const char *name, NoteKind kind)
{
    if (!check_on()) return;
    char why[200];
    if (kind == PIECE && (r.x < 0 || r.y < CAPTION_TOP || r.x + r.width > CANVAS_W || r.y + r.height > CAPTION_BOTTOM)) {
        snprintf(why, sizeof why, "%s {%.0f,%.0f,%.0f,%.0f} leaves x 0-1600, y 104-1118", name, r.x, r.y, r.width, r.height);
        fail(why);
    }
    for (int i = 0; i < note_count; i++)
        if (!(kind == ZONE && note_zone[i]) && overlap(r, note_rect[i])) {
            snprintf(why, sizeof why, "%s {%.0f,%.0f,%.0f,%.0f} overlaps %s", name, r.x, r.y, r.width, r.height, note_name[i]);
            fail(why);
        }
    if (note_count < MAX_NOTES) {
        note_rect[note_count] = r;
        note_name[note_count] = name;
        note_zone[note_count++] = kind == ZONE;
    }
}

void hw_keep_clear(Rectangle r, const char *what)
{
    note(r, what, ZONE);
}

void hw_begin(const TalkPageContext *ctx)
{
    pic.ctx = ctx;
    pic.oy = ctx ? 96.0f - ctx->safe.y : 0;   /* the safe area starts at canvas y 96 */
    note_count = 0;
}

void hw_end(void)
{
    pic.ctx = NULL;
}

float hw_in(float at)
{
    double t = pic.ctx ? pic.ctx->t : 0;
    return kit_ease_out(kit_seg(t, at, HW_FADE_IN));
}

/* How far a piece that leaves at `gone` still shows (1 until then, 0 after 0.6 s). */
static float still_out(float gone)
{
    if (!(gone > 0) || !pic.ctx) return 1;
    return 1 - kit_ease(kit_seg(pic.ctx->t, gone, 0.6));
}

/* ---- drawing, in canvas pixels ---- */

/* The check's size rule: no text under 22 px. */
static void check_size(const char *s, float px)
{
    if (!check_on() || px >= MIN_TEXT_PX) return;
    char why[160];
    snprintf(why, sizeof why, "\"%.40s\" at %.1f px (22 px at least)", s, px);
    fail(why);
}

/* Words at canvas (x, y): the y moved to the overlay's origin and onto a whole pixel. */
static void text(Font f, const char *s, float x, float y, float px, Color c)
{
    if (!s || !*s) return;
    check_size(s, px);
    kit_text(f, s, roundf(x), roundf(y - pic.oy), px, c);
}

/* Words fitted into max_w, never under 22 px (too long even then: shortened with "..."). */
static void text_fit(Font f, const char *s, float x, float y, float px, float max_w, Color c)
{
    if (!s || !*s) return;
    check_size(s, px);
    kit_text_fit(f, s, roundf(x), roundf(y - pic.oy), px, MIN_TEXT_PX, max_w, c);
}

static float width_of(Font f, const char *s, float px)
{
    return kit_measure(f, s, px).x;
}

/* A box at canvas r: made opaque with what it shows, then filled, then outlined (line.a 0: none). */
static void box(Rectangle r, Color fill, Color line)
{
    Rectangle local = { r.x, r.y - pic.oy, r.width, r.height };
    kit_flatten(local);
    if (fill.a) DrawRectangleRec(local, fill);
    if (line.a) DrawRectangleLinesEx(local, 1, line);
}

static void rect(Rectangle r, Color c)
{
    if (c.a) DrawRectangleRec((Rectangle){ r.x, r.y - pic.oy, r.width, r.height }, c);
}

static void line(Vector2 a, Vector2 b, float thick, Color c)
{
    if (c.a) DrawLineEx((Vector2){ a.x, a.y - pic.oy }, (Vector2){ b.x, b.y - pic.oy }, thick, c);
}

static void dot(Vector2 p, float r, Color c)
{
    if (c.a) DrawCircleV((Vector2){ p.x, p.y - pic.oy }, r, c);
}

/* ---- anchors: parts of the 3D scenes on the canvas ---- */

/* A leader ends only inside the scene's own picture (under the header, above the footer). */
static bool on_scene(Vector2 p)
{
    return p.x >= 0 && p.x <= CANVAS_W && p.y >= 96 && p.y <= 1126;
}

bool hw_system_point(Vector3 world_mm, Vector2 *canvas)
{
    return system_scene_project(world_mm, canvas) && on_scene(*canvas);
}

bool hw_system_part(int stage, const char *designator, int instance, Vector2 *canvas)
{
    Vector3 world;
    return system_scene_part(stage, designator, instance, 1.0f, &world) && hw_system_point(world, canvas);
}

/* The RFID scene projects into its own picture, which starts under the 96 px header. */
bool hw_rfid_point(Vector3 board_mm, Vector2 *canvas)
{
    if (!rfid_project(board_mm, canvas)) return false;
    canvas->y += 96;
    return on_scene(*canvas);
}

bool hw_rfid_part(const char *designator, int instance, Vector2 *canvas)
{
    Vector3 board;
    return rfid_part(designator, instance, &board) && hw_rfid_point(board, canvas);
}

const char *hw_upper(const char *s, char *out, int size)
{
    int n = 0;
    for (; s && s[n] && n < size - 1; n++) out[n] = (char)toupper((unsigned char)s[n]);
    out[n] = 0;
    return out;
}

/* ---- TITLE ---- */

void hw_title(int layers, int layer)
{
    if (!pic.ctx || !pic.ctx->slide) return;
    const TalkKit *k = kit();
    const TalkSlide *s = pic.ctx->slide;
    const TalkSection *sec = &talk_deck_all()->section[s->section];

    char section[128];
    if (sec->name && sec->name[0]) snprintf(section, sizeof section, "ECE453 / %d %s", s->section, sec->name);
    else snprintf(section, sizeof section, "%s", talk_text_or("project_name", "ECE453 / CHESS SYSTEM"));

    /* The box fills the canvas's top left corner up to the GUI's floating buttons (x 464), so with
     * their backing it reads as one dark band; its words fit 392 px. */
    const float left = 36, max_w = 392;
    float h = layers > 0 ? 169 : (s->subtitle && s->subtitle[0] ? 139 : 109);
    Rectangle r = { 0, 0, 464, h };
    box(r, kit_alpha(BLACK, 0.82f), (Color){ 0 });
    note(r, "TITLE", TITLE_PIECE);

    text_fit(k->mono, section, left, 28, KIT_NOTE, max_w, k->mint);
    text_fit(k->body, s->title, left - 1, 54, 40, max_w, k->ink);
    if (s->subtitle && s->subtitle[0]) text_fit(k->body, s->subtitle, left, 100, 23, max_w, k->muted);
    if (layers <= 0) return;

    /* The copper row, as the RFID scene's own: COPPER, then ALL L1 ... with the shown one lit. */
    float x = left, y = 132;
    text(k->mono, "COPPER", x, y, KIT_NOTE, k->muted);
    x += width_of(k->mono, "COPPER", KIT_NOTE) + 22;
    for (int i = 0; i <= layers && i <= 9; i++) {
        char name[8];
        snprintf(name, sizeof name, i ? "L%d" : "ALL", i);
        float w = width_of(k->mono, name, KIT_NOTE);
        bool lit = i == layer;
        text(k->mono, name, x, y, KIT_NOTE, lit ? k->mint : kit_alpha(k->muted, 0.8f));
        if (lit) rect((Rectangle){ roundf(x) - 2, roundf(y) + 26, w + 4, 2 }, k->mint);
        x += w + 20;
    }
}

/* ---- STRIP ---- */

void hw_strip(const HwCell cells[3], const float at[3], Color value_colour)
{
    const TalkKit *k = kit();
    const Rectangle r = { 24, 1006, 1552, 104 };
    float a = hw_in(at[0]);
    if (a <= 0) return;
    float rise = (1 - a) * HW_RISE;
    Rectangle shown = { r.x, r.y + rise, r.width, r.height };
    box(shown, kit_alpha(strip_fill, 0.94f * a), kit_alpha(strip_line, a));
    note(r, "STRIP", PIECE);
    for (int i = 0; i < 3; i++) {
        float c = hw_in(at[i]);
        if (c <= 0) continue;
        float x = 44 + i * 517, up = (1 - c) * HW_RISE * 0.5f;
        if (i) rect((Rectangle){ x - 16, 1018 + rise, 1, 80 }, kit_alpha(strip_line, c));
        text_fit(k->mono, cells[i].head, x, 1014 + rise + up, KIT_NOTE, 490, kit_alpha(k->muted, c));
        text_fit(k->mono, cells[i].value, x, 1040 + rise + up, 30, 490, kit_alpha(value_colour, c));
        text_fit(k->body, cells[i].sub, x, 1078 + rise + up, KIT_NOTE, 490, kit_alpha(k->ink, 0.9f * c));
    }
}

/* ---- CALLOUT ---- */

/* Every call-out is drawn in one colour, whatever its page gives (the team's feedback of 2026-12-06,
 * round 1: "Make all IC point-outs the same color"): the kit's mint, the talk's own accent (the section
 * line, the lit copper layer). It stands clear on every board the slides show (the purple input and
 * power boards, the control board's gold copper, the RFID field, the dark overview), and it is none of
 * the colours of the input board's live event tags, which are boxes with leaders too (cyan for I2C,
 * orange for the dial and buttons, red for a fault; tree3d/sensor_live.c); gold would also sink into
 * the control board's copper. */
static Color callout_colour(void)
{
    return kit()->mint;
}

/* Where a leader leaves its box: the edge that faces the anchor, 20 px in from the corners. */
static Vector2 leader_start(Rectangle b, Vector2 anchor)
{
    float x = fminf(fmaxf(anchor.x, b.x + 20), b.x + b.width - 20);
    float y = fminf(fmaxf(anchor.y, b.y + 16), b.y + b.height - 16);
    if (anchor.y < b.y) return (Vector2){ x, b.y };
    if (anchor.y > b.y + b.height) return (Vector2){ x, b.y + b.height };
    return (Vector2){ anchor.x < b.x ? b.x : b.x + b.width, y };
}

static void leader(Vector2 from, Vector2 to, Color c, float grow, bool dashed)
{
    Vector2 d = { to.x - from.x, to.y - from.y };
    float len = sqrtf(d.x * d.x + d.y * d.y);
    if (len < 1) return;
    float shown = len * grow;
    if (!dashed) {
        line(from, (Vector2){ from.x + d.x * grow, from.y + d.y * grow }, LEADER_PX, c);
        return;
    }
    for (float s = 0; s < shown; s += 14) {
        float e = fminf(s + 8, shown);
        line((Vector2){ from.x + d.x * s / len, from.y + d.y * s / len },
             (Vector2){ from.x + d.x * e / len, from.y + d.y * e / len }, LEADER_PX, c);
    }
}

void hw_callout(const HwCallout *c, const Vector2 *anchor)
{
    const TalkKit *k = kit();
    float a = hw_in(c->at) * still_out(c->gone);
    if (a <= 0) return;
    float rise = (1 - hw_in(c->at)) * HW_RISE;
    Rectangle b = { c->box.x, c->box.y + rise, c->box.width, c->box.height };
    Color solid = callout_colour();
    if (anchor) {
        float grow = kit_ease(kit_seg(pic.ctx->t, c->at + 0.15, HW_LEADER_GROW));
        Vector2 from = leader_start(b, *anchor);
        if (grow > 0) leader(from, *anchor, kit_alpha(solid, 0.7f * a), grow, c->dashed);
        if (grow >= 1) {
            dot(*anchor, 9, kit_alpha(solid, 0.22f * a));
            dot(*anchor, 4, kit_alpha(solid, a));
        }
    }
    box(b, kit_alpha(BLACK, 0.88f * a), kit_alpha(solid, 0.5f * a));
    note(c->box, c->name, PIECE);
    text_fit(k->mono, c->name, b.x + 14, b.y + 8, 26, b.width - 28, kit_alpha(solid, a));
    text_fit(k->body, c->job, b.x + 14, b.y + 40, KIT_NOTE, b.width - 28, kit_alpha(k->ink, 0.9f * a));
}

/* ---- CARD ---- */

void hw_card(Rectangle r, Color colour, float at, const char *head, const char *value,
             const char *const *lines, int line_count)
{
    const TalkKit *k = kit();
    float a = hw_in(at);
    if (a <= 0) return;
    float rise = (1 - a) * HW_RISE;
    Rectangle b = { r.x, r.y + rise, r.width, r.height };
    Color solid = colour;
    solid.a = 255;
    box(b, kit_alpha(strip_fill, 0.94f * a), kit_alpha(strip_line, a));
    rect((Rectangle){ b.x, b.y, 4, b.height }, kit_alpha(solid, a));
    note(r, head ? head : "CARD", PIECE);
    float x = b.x + 20, y = b.y + 12, w = b.width - 36;
    if (head) {
        text_fit(k->mono, head, x, y, KIT_NOTE, w, kit_alpha(value ? k->muted : solid, a));
        y += 28;
    }
    if (value) {
        text_fit(k->mono, value, x, y, 30, w, kit_alpha(solid, a));
        y += 40;
    } else {
        y += 6;
    }
    for (int i = 0; i < line_count && i < 6; i++, y += 27)
        text_fit(k->body, lines[i], x, y, KIT_NOTE, w, kit_alpha(k->ink, 0.9f * a));
}

/* ---- a line of words ---- */

void hw_line(const char *s, float x, float y, float px, Color colour, float at)
{
    const TalkKit *k = kit();
    float a = hw_in(at);
    if (a <= 0 || !s) return;
    float rise = (1 - a) * HW_RISE * 0.5f;
    Vector2 size = kit_measure(k->mono, s, px);
    note((Rectangle){ x, y, size.x, size.y }, "LINE", PIECE);
    text(k->mono, s, x, y + rise, px, kit_alpha(colour, a));
}

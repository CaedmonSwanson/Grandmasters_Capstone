/*
 * talk_gui.c - the talk's GUI on the main CRT (talk_gui.h): the header with the slide's section and
 * title and its buttons, the footer with BACK, the deck's strip, NEXT, the slide's number and AUTO,
 * the cards over everything (a hover panel, the link note, the help card, the quit question), the
 * loading card, and the frame's keys and click (talk_gui_read). The looks are spine.md 2.9 with
 * pcb.md 2.2's header; the words of the quit card are CONTRACT.md 5.10's. The talk timer is not
 * shown since the team's feedback of 2026-12-06 ("we won't need it during the demo"): the strip
 * has its room (talk_controls.c).
 *
 * Every rectangle comes from talk_controls_rect, so what is drawn is what a click hits. A button has
 * one of spine.md 2.9.1's five looks (idle, hover, active, disabled, gold) and a mono 22.08 px label;
 * COLOR is drawn by the COLOR window's own code (curves_ui_draw_button, labelled COLOR here), because
 * its final pass redraws that button above the curves. On a SYSTEM window or a TALK_FULL slide there
 * is no header band: the buttons float on a black backing. All of it is drawn inside a kit block, so
 * the canvas alpha stays 255, with every colour multiplied by the frame's alpha (TALK_CLEAN's fade),
 * shapes first and words after, so the GPU gets a few draws. The motion of spine.md 2.9.3 keeps a
 * little memory between frames, timed by the frame's own clock: a new slide's section line and title
 * fade in over 0.2 s and the strip's mint tick slides over from the slide before; a change of the
 * second display flashes the switch's outline white for 0.15 s; NEXT breathes while the slide is
 * held.
 *
 * The 2ND switch is the presenter's override of the second CRT (the user's rule of 2026-12-06: "the
 * toggle is always a manual thing"): it reads 2ND OVERRIDE and a lamp that says OFF, or ON in gold
 * with the label gold too, at all times; with the link down the label reads 2ND OFFLINE in alarm and
 * the lamp still shows the setting. T or a click anywhere on it turns it on or off, and nothing else
 * does; while it is on the second CRT shows every slide's own view. Its hover card and the help card
 * say so.
 */
#include "talk_gui.h"
#include "talk_kit.h"
#include "talk_text.h"
#include "talk_tool.h"
#include "../display.h"
#include "../tree3d/curves_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* talk_controls.h indexes TalkInput.pressed by raylib's key numbers, which it can only name in a
 * comment (it is pure C). Here, where raylib is read, the numbers are proved (CONTRACT.md 5.4). */
_Static_assert(KEY_SPACE == 32 && KEY_ZERO == 48 && KEY_NINE == 57 && KEY_A == 65 && KEY_Z == 90 &&
               KEY_ESCAPE == 256 && KEY_ENTER == 257 && KEY_TAB == 258 && KEY_RIGHT == 262 &&
               KEY_LEFT == 263 && KEY_DOWN == 264 && KEY_UP == 265 && KEY_PAGE_UP == 266 &&
               KEY_PAGE_DOWN == 267 && KEY_HOME == 268 && KEY_END == 269,
               "raylib's key numbers are the ones talk_controls.h names (CONTRACT.md 5.4)");
_Static_assert(MOUSE_BUTTON_LEFT == 0, "the click is raylib's button 0");

/* Type sizes: main.c draws the mono face at size x 1.38 (its text()), and the talk keeps its steps. */
#define LABEL_PX 22.08f      /* every button's label: mono 16 (spine.md V9, pcb.md V2) */
#define SMALL_PX 16.56f      /* mono 12: the strip's section labels, AUTO, TALK; for the presenter */
#define BIG_PX 30.36f        /* mono 22: the slide's number */
#define QUIT_PX 33.12f       /* mono 24: QUIT THE TALK? */
#define TITLE_PX 40.0f       /* the slide's title, fitted down to 32 within 420 px */
#define STRIP_LABEL_Y 1130   /* the strip's section labels: 4 px above spine.md's 1134, so that the
                                companion dots under them (y 1149 to 1153) stand clear of the letters */
#define STEP_LIFT 8          /* NEXT's arrow moves up this much on a slide with steps, over the step (2/5) */

/* Motion (spine.md 2.9.3, CONTRACT.md 5.4), in seconds. */
#define FADE_IN 0.2          /* a new slide's section line and title fade in */
#define TICK_SLIDE 0.2       /* the strip's mint tick slides from the slide before */
#define FLASH 0.15           /* the 2ND switch's outline flashes white when the second display changes hands */
#define HINT_SECONDS 2.0     /* SHIFT+CLICK on AUTO after a plain click on it */
#define CONFIRM_SECONDS 3.0  /* END GAME? on NEW GAME, with new_game_confirm = 1 */

/* The five looks of a button (spine.md 2.9.1, as main.c's draw_button and curves_ui.c's chips). */
typedef enum { LOOK_IDLE, LOOK_HOVER, LOOK_ACTIVE, LOOK_DISABLED, LOOK_GOLD } Look;
static const struct { Color fill, line, text; float thick; } looks[] = {
    [LOOK_IDLE]     = { { 9, 25, 19, 255 },  { 33, 66, 49, 255 },    { 203, 235, 219, 255 }, 1 },
    [LOOK_HOVER]    = { { 19, 42, 32, 255 }, { 33, 66, 49, 255 },    { 203, 235, 219, 255 }, 1 },
    [LOOK_ACTIVE]   = { { 24, 65, 45, 255 }, { 108, 247, 172, 255 }, { 108, 247, 172, 255 }, 1 },
    [LOOK_DISABLED] = { { 7, 18, 14, 255 },  { 20, 36, 28, 255 },    { 58, 84, 71, 255 }, 1 },
    [LOOK_GOLD]     = { { 64, 50, 16, 255 }, { 255, 209, 115, 255 }, { 255, 209, 115, 255 }, 2 },
};
static const Color tick_past = { 30, 64, 45, 255 }, tick_coming = { 33, 58, 43, 255 };   /* spine.md 2.9.2 */
static const Color rail = { 7, 20, 15, 255 };            /* the 2ND switch, behind its label and lamp */
static const Color white = { 255, 255, 255, 255 };
#define SWITCH_LABEL "2ND OVERRIDE"     /* the switch's label (the user's word: override the 2nd display) */
#define OFFLINE "2ND OFFLINE"           /* the label while the link is down, in alarm */
#define LAMP_W 112                      /* the ON / OFF lamp at the switch's right end, 4 px inside it (SLIDE's old place) */

/* What the GUI remembers between frames. talk_gui_read runs before the frame is drawn, so it reads
 * the last frame's state (the time, the fade, AUTO, the game, the quit question). */
static struct {
    Font body, mono;
    bool primed;                    /* a frame was drawn: the motion has a "before" */
    int slide; double slide_at;     /* the slide shown, and when it came */
    Rectangle tick_from;            /* where the mint tick slides from */
    bool second; double flash_at;   /* the second display's side, and when it changed */
    double now; float alpha; bool automatic, game, quit;   /* the last frame */
    double hint_at, confirm_at;     /* set by talk_gui_read: AUTO's hint, NEW GAME's question */
} gui = { .slide = -1, .slide_at = -1e9, .flash_at = -1e9, .alpha = 1, .hint_at = -1e9, .confirm_at = -1e9 };

/* ---- small pieces ---- */

static Color faded(Color c, float a)
{
    return kit_alpha(c, (c.a / 255.0f) * a);
}

static bool inside(Vector2 p, Rectangle r)
{
    return p.x >= r.x && p.x < r.x + r.width && p.y >= r.y && p.y < r.y + r.height;
}

static Rectangle element(const TalkDeck *d, const char *name)
{
    float r[4];
    if (!talk_controls_rect(d, name, r)) return (Rectangle){ 0, 0, 0, 0 };
    return (Rectangle){ r[0], r[1], r[2], r[3] };
}

static Rectangle lerp_rect(Rectangle a, Rectangle b, float k)
{
    return (Rectangle){ a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k, a.width + (b.width - a.width) * k,
                        a.height + (b.height - a.height) * k };
}

/* Text on whole pixels, so the glyphs of every frame land on the same pixels. */
static void text_at(Font f, const char *s, float x, float y, float px, Color c)
{
    kit_text(f, s, roundf(x), roundf(y), px, c);
}

static float width_of(Font f, const char *s, float px)
{
    return kit_measure(f, s, px).x;
}

static void text_in(Font f, const char *s, Rectangle r, float px, Color c)
{
    text_at(f, s, r.x + (r.width - width_of(f, s, px)) / 2, r.y + (r.height - px) / 2, px, c);
}

/* A filled triangle whatever the order of its corners (raylib culls one winding). */
static void triangle(Vector2 a, Vector2 b, Vector2 c, Color colour)
{
    float area = a.x * b.y - b.x * a.y + b.x * c.y - c.x * b.y + c.x * a.y - a.x * c.y;
    if (area > 0) { Vector2 t = b; b = c; c = t; }
    DrawTriangle(a, b, c, colour);
}

static void box(Rectangle r, Color fill, Color line, float thick, float a)
{
    DrawRectangleRec(r, faded(fill, a));
    if (thick > 0) DrawRectangleLinesEx(r, thick, faded(line, a));
}

/* ---- this frame, laid out once ---- */

enum { B_NEWGAME, B_GAME, B_CODE, B_PCB, B_DETAIL, B_LAMP, B_PAUSE, B_BACK, B_NEXT, B_AUTO, B_COUNT };
typedef struct { Rectangle r; const char *text; Look look; bool shown; } Button;

typedef struct {
    const TalkGuiFrame *f;
    const TalkEngine *e;
    const TalkDeck *d;
    const TalkSlide *s;
    const TalkKit *k;
    float a;                        /* the frame's alpha: 1, or TALK_CLEAN's fade */
    bool talk_hover, tool_hover;    /* the pointer may light the talk's own buttons / a tool's button */
    Button b[B_COUNT];
    Rectangle second;               /* the 2ND switch */
    bool offline;                   /* the link is down: the label reads 2ND OFFLINE */
    bool second_hover;              /* the pointer is on the switch: a click toggles the override */
    float flash;                    /* white on the switch's outline: 1 at a change, 0 after FLASH s */
    float breathe;                  /* NEXT's outline while the slide is held, 0.5..1; 0 otherwise */
    float fade;                     /* the section line and the title, 0..1 */
    int ticks; float tick[TALK_MAX_SLIDES][4];
    Rectangle mint; bool sliding;   /* the current tick's mint fill, and whether it is still on its way */
    bool hint;                      /* AUTO shows SHIFT+CLICK after a plain click on it */
    int hover_tick;                 /* the tick under the pointer; -1: none */
} Frame;

static Rectangle tick_rect(const Frame *L, int i)
{
    return (Rectangle){ L->tick[i][0], L->tick[i][1], L->tick[i][2], L->tick[i][3] };
}

/* The current tick is 4 px taller than the others. */
static Rectangle current_tick(const Frame *L, int i)
{
    Rectangle r = tick_rect(L, i);
    return (Rectangle){ r.x, r.y - 2, r.width, r.height + 4 };
}

/* A button of the talk's own: hover only when the pointer is free and the GUI takes clicks. */
static Look own_look(const Frame *L, Rectangle r, bool enabled)
{
    if (!enabled) return LOOK_DISABLED;
    return L->talk_hover && inside(L->f->mouse, r) ? LOOK_HOVER : LOOK_IDLE;
}

/* A tool's button: the tool owns the mouse while the pointer is on its own button, so mouse_free says
 * nothing here; only the COLOR window, which covers the header's right half when open, hides it. */
static Look tool_look(const Frame *L, Rectangle r, int tool)
{
    if (L->f->tools_open & (1u << tool)) return LOOK_ACTIVE;
    return L->tool_hover && inside(L->f->mouse, r) ? LOOK_HOVER : LOOK_IDLE;
}

static bool new_game_asks(void)
{
    return talk_setting("new_game_confirm", 0) >= 0.5;
}

static void lay_out(const TalkGuiFrame *f, Frame *L)
{
    const TalkEngine *e = f->engine;
    memset(L, 0, sizeof *L);
    L->f = f;
    L->e = e;
    L->d = e->deck;
    L->s = &e->deck->slide[e->slide];
    L->k = kit();
    L->a = f->alpha > 0 ? (f->alpha < 1 ? f->alpha : 1) : 0;
    L->talk_hover = f->mouse_free && L->a > 0.5f && !f->quit;
    bool color_open = (f->tools_open & (1u << TALK_TOOL_COLOR)) != 0;
    L->tool_hover = L->a > 0.5f && !f->quit && !(color_open && f->mouse.x >= 800 && f->mouse.y < 1126);
    const TalkDeck *d = L->d;
    int last = d->count - 1;

    /* the header */
    Button *b = L->b;
    bool asking = new_game_asks() && f->game_in_progress && f->now - gui.confirm_at < CONFIRM_SECONDS && f->now >= gui.confirm_at;
    b[B_NEWGAME] = (Button){ element(d, "newgame"), asking ? "END GAME?" : "NEW GAME", LOOK_IDLE, true };
    b[B_NEWGAME].look = asking ? LOOK_GOLD : own_look(L, b[B_NEWGAME].r, true);
    b[B_GAME] = (Button){ element(d, "game"), "GAME", LOOK_IDLE, true };
    b[B_GAME].look = tool_look(L, b[B_GAME].r, TALK_TOOL_GAME);
    b[B_CODE] = (Button){ element(d, "code"), "SOURCE CODE", LOOK_IDLE, true };
    b[B_CODE].look = tool_look(L, b[B_CODE].r, TALK_TOOL_CODE);
    b[B_PCB] = (Button){ element(d, "pcb"), "PCB", LOOK_IDLE, true };
    b[B_PCB].look = tool_look(L, b[B_PCB].r, TALK_TOOL_PCB);
    b[B_DETAIL] = (Button){ element(d, "detail"), "DETAIL", LOOK_IDLE, f->tree_slide };
    b[B_DETAIL].look = tool_look(L, b[B_DETAIL].r, TALK_TOOL_DETAIL);

    /* the 2ND switch: one lamp, ON in gold or OFF, lit by hovering anywhere on the switch (a click there
     * toggles the override, talk_controls.c) */
    L->second = element(d, "second");
    L->offline = !f->link_up;
    L->second_hover = L->talk_hover && inside(f->mouse, L->second);
    Rectangle lamp = { L->second.x + L->second.width - 4 - LAMP_W, L->second.y + 4, LAMP_W, L->second.height - 8 };
    b[B_LAMP] = (Button){ lamp, e->second_slide ? "ON" : "OFF", LOOK_IDLE, true };
    b[B_LAMP].look = e->second_slide ? LOOK_GOLD : L->second_hover ? LOOK_HOVER : LOOK_IDLE;
    L->flash = gui.primed ? 1 - kit_seg(f->now, gui.flash_at, FLASH) : 0;

    bool held = e->play == TALK_HELD, paused = e->play == TALK_PAUSED;
    b[B_PAUSE] = (Button){ element(d, "pause"), held ? "REPLAY" : paused ? "RESUME" : "PAUSE", LOOK_IDLE, true };
    b[B_PAUSE].look = paused && !held ? LOOK_ACTIVE : own_look(L, b[B_PAUSE].r, true);

    /* the footer */
    b[B_BACK] = (Button){ element(d, "back"), "", LOOK_IDLE, true };
    b[B_BACK].look = own_look(L, b[B_BACK].r, e->slide > 0 || e->step > 0 || e->automatic);
    b[B_NEXT] = (Button){ element(d, "next"), "", LOOK_IDLE, true };
    b[B_NEXT].look = own_look(L, b[B_NEXT].r, e->slide < last || e->step < talk_step_count(e) - 1 || e->automatic);
    if (held && !e->automatic && b[B_NEXT].look != LOOK_DISABLED)
        L->breathe = 0.75f + 0.25f * cosf(2 * PI * (float)fmod(f->now, 1.0));
    L->hint = !e->automatic && f->now - gui.hint_at < HINT_SECONDS && f->now >= gui.hint_at;
    b[B_AUTO] = (Button){ element(d, "auto"), L->hint ? "SHIFT+CLICK" : "AUTO", LOOK_IDLE, true };
    b[B_AUTO].look = e->automatic ? LOOK_GOLD : own_look(L, b[B_AUTO].r, true);

    /* the strip and the mint tick on its way */
    L->ticks = talk_strip_layout(d, L->tick);
    L->hover_tick = -1;
    Rectangle strip = element(d, "strip");
    if (L->talk_hover && inside(f->mouse, strip))
        for (int i = 0; i < L->ticks; i++)
            if (f->mouse.x >= L->tick[i][0] && f->mouse.x < L->tick[i][0] + L->tick[i][2]) L->hover_tick = i;
    if (e->slide < L->ticks) {
        Rectangle to = current_tick(L, e->slide);
        float k = gui.primed ? kit_seg(f->now, gui.slide_at, TICK_SLIDE) : 1;
        L->sliding = k < 1;
        L->mint = L->sliding ? lerp_rect(gui.tick_from, to, kit_ease(k)) : to;
    }
    L->fade = gui.primed ? kit_seg(f->now, gui.slide_at, FADE_IN) : 1;
}

/* After the frame is laid out: what the next frame's motion starts from. A slide that changes while
 * the mint tick is still moving sends it on from where it is. */
static void remember(const TalkGuiFrame *f, const Frame *L)
{
    const TalkEngine *e = f->engine;
    if (!gui.primed) {
        gui.primed = true;
        gui.slide = e->slide;
        gui.slide_at = -1e9;
        gui.second = e->second_slide;
        gui.flash_at = -1e9;
    }
    gui.now = f->now;
    gui.alpha = L->a;
    gui.automatic = e->automatic;
    gui.game = f->game_in_progress;
    gui.quit = f->quit;
    if (e->automatic) gui.hint_at = -1e9;               /* AUTO came on: its hint has done its job */
    if (!f->game_in_progress) gui.confirm_at = -1e9;    /* no game: nothing to ask about */
}

/* Called first in talk_gui_draw: notes a new slide or a change of the second display, so this
 * frame already draws the start of their motion. */
static void notice(const TalkGuiFrame *f)
{
    const TalkEngine *e = f->engine;
    if (!gui.primed) return;
    if (e->slide != gui.slide) {
        Frame before;
        int now_slide = e->slide;
        /* where the mint tick is now, on the old slide's way */
        memset(&before, 0, sizeof before);
        before.d = e->deck;
        before.ticks = talk_strip_layout(e->deck, before.tick);
        Rectangle at = gui.tick_from;
        if (gui.slide >= 0 && gui.slide < before.ticks) {
            Rectangle to = current_tick(&before, gui.slide);
            float k = kit_seg(f->now, gui.slide_at, TICK_SLIDE);
            at = k < 1 ? lerp_rect(gui.tick_from, to, kit_ease(k)) : to;
        }
        gui.tick_from = at;
        gui.slide = now_slide;
        gui.slide_at = f->now;
    }
    if (e->second_slide != gui.second) {
        gui.second = e->second_slide;
        gui.flash_at = f->now;
    }
}

/* ---- the header ---- */

static void button_shape(const Button *b, float a)
{
    if (!b->shown) return;
    box(b->r, looks[b->look].fill, looks[b->look].line, looks[b->look].thick, a);
}

static void button_words(const Frame *L, const Button *b)
{
    if (!b->shown || !b->text[0]) return;
    text_in(L->k->mono, b->text, b->r, LABEL_PX, faded(looks[b->look].text, L->a));
}

/* "ECE453 / 5 CRTS + CHESS" (the opening's and the conclusion's: the project's name), then " / RECORDED
 * FIXTURE, DEPTH 8" on a tree slide drawn from the fixture, then " / BOARDS SWAPPED" in gold after SWAP
 * BOARDS. It must end left of NEW GAME at 22 px: when the tags make it too long, the project mark goes
 * first, then the section's name becomes its short label, then the section goes (the strip under the
 * slide still names it) and the two tags stay whole; only past that is the mint part shortened. */
static void section_line(const Frame *L, Color mint, Color gold)
{
    const TalkGuiFrame *f = L->f;
    const TalkSection *sec = &L->d->section[L->s->section];
    const char *fixture = f->fixture ? " / RECORDED FIXTURE, DEPTH 8" : "";
    const char *swapped = f->boards_swapped ? " / BOARDS SWAPPED" : "";
    float limit = element(L->d, "newgame").x - 8 - 36;
    float tag = width_of(L->k->mono, swapped, KIT_NOTE);
    char line[160];
    for (int attempt = 0; attempt < 4; attempt++) {
        if (attempt == 3 && fixture[0])
            snprintf(line, sizeof line, "%s", fixture + 3);              /* without its " / " */
        else if (!sec->name || !sec->name[0])
            snprintf(line, sizeof line, "%s%s", talk_text_or("project_name", "ECE453 / CHESS SYSTEM"), fixture);
        else if (attempt == 0)
            snprintf(line, sizeof line, "ECE453 / %d %s%s", L->s->section, sec->name, fixture);
        else if (attempt == 1)
            snprintf(line, sizeof line, "%d %s%s", L->s->section, sec->name, fixture);
        else
            snprintf(line, sizeof line, "%d %s%s", L->s->section, sec->label, fixture);
        if (width_of(L->k->mono, line, KIT_NOTE) + tag <= limit) break;
    }
    float w = width_of(L->k->mono, line, KIT_NOTE);
    if (w + tag > limit) {
        kit_text_fit(L->k->mono, line, 36, 10, KIT_NOTE, KIT_NOTE, limit - tag, mint);
        w = fminf(w, limit - tag);
    } else {
        text_at(L->k->mono, line, 36, 10, KIT_NOTE, mint);
    }
    if (swapped[0]) text_at(L->k->mono, swapped, 36 + w, 10, KIT_NOTE, gold);
}

static void header_shapes(const Frame *L)
{
    const TalkGuiFrame *f = L->f;
    const TalkKit *k = L->k;
    float a = L->a;
    if (f->floating) {
        DrawRectangleRec(element(L->d, "backing"), faded((Color){ 0, 0, 0, 217 }, a));   /* black at 0.85 */
    } else {
        DrawRectangleRec(element(L->d, "header"), faded(k->band, a));
        DrawRectangle(32, 95, 1536, 1, faded(k->rule, a));                            /* as main.c:394 */
    }
    for (int i = B_NEWGAME; i <= B_DETAIL; i++) button_shape(&L->b[i], a);
    /* the GAME button's dot while a visitor's game is on: NEW GAME would end it (CONTRACT.md 5.4) */
    if (f->game_in_progress) {
        Rectangle g = L->b[B_GAME].r;
        Vector2 at = { g.x + g.width - 10, g.y + 10 };
        kit_pulse(&at, 1, 0, 4, faded(k->mint, a));
    }
    /* the 2ND switch: its rail (gold edged while the override is on, alarm while the link is down), then
     * its lamp */
    Color line = L->offline ? k->alarm : L->e->second_slide ? k->gold : looks[LOOK_IDLE].line;
    box(L->second, rail, kit_mix(line, white, L->flash), 1, a);
    button_shape(&L->b[B_LAMP], a);
    button_shape(&L->b[B_PAUSE], a);
}

static void header_words(const Frame *L)
{
    const TalkGuiFrame *f = L->f;
    const TalkKit *k = L->k;
    float a = L->a;
    if (!f->floating) {
        float in = L->a * L->fade;
        section_line(L, faded(k->mint, in), faded(k->gold, in));
        kit_text_fit(k->body, L->s->title, 35, 38, TITLE_PX, 32, 420, faded(k->ink, in));
    }
    for (int i = B_NEWGAME; i <= B_DETAIL; i++) button_words(L, &L->b[i]);
    /* the switch's label: gold with the override on, alarm while the link is down, else muted */
    const char *label = L->offline ? OFFLINE : SWITCH_LABEL;
    Color tint = L->offline ? k->alarm : L->e->second_slide ? k->gold : L->second_hover ? k->ink : k->muted;
    text_at(k->mono, label, L->second.x + 12, L->second.y + (L->second.height - LABEL_PX) / 2, LABEL_PX, faded(tint, a));
    button_words(L, &L->b[B_LAMP]);
    button_words(L, &L->b[B_PAUSE]);
}

/* ---- the footer ---- */

/* BACK's and NEXT's 22 px triangle, pointing the way it goes. */
static void arrow(Rectangle r, int way, Color c)
{
    float cx = roundf(r.x + r.width / 2), cy = roundf(r.y + r.height / 2);
    float tip = cx + way * 11, base = cx - way * 8;
    triangle((Vector2){ base, cy - 11 }, (Vector2){ base, cy + 11 }, (Vector2){ tip, cy }, c);
}

static void footer_shapes(const Frame *L)
{
    const TalkEngine *e = L->e;
    const TalkKit *k = L->k;
    float a = L->a;
    DrawRectangleRec(element(L->d, "footer"), faded(k->band, a));
    DrawRectangle(32, 1126, 1536, 1, faded(k->rule, a));

    /* BACK and NEXT; NEXT breathes in mint while the slide is held: "press Space". On a slide with steps
     * NEXT's arrow moves up for the step under it (footer_words) */
    const Button *back = &L->b[B_BACK], *next = &L->b[B_NEXT];
    button_shape(back, a);
    arrow(back->r, -1, faded(looks[back->look].text, a));
    button_shape(next, a);
    Rectangle up = next->r;
    if (talk_step_count(e) > 1) up.y -= STEP_LIFT;
    if (L->breathe > 0) {
        DrawRectangleLinesEx(next->r, 2, faded(k->mint, a * L->breathe));
        arrow(up, 1, faded(k->mint, a * (0.55f + 0.45f * L->breathe)));
    } else {
        arrow(up, 1, faded(looks[next->look].text, a));
    }

    /* the ticks: past slides filled, coming ones outlined, the current one mint (drawn last, as it
     * may be on its way from the slide before); a cyan dot above a slide with a second-display view of
     * its own (the others show the presentation card while the override is on) */
    for (int i = 0; i < L->ticks; i++) {
        Rectangle r = tick_rect(L, i);
        if (i == e->slide && !L->sliding) continue;
        if (i < e->slide) DrawRectangleRec(r, faded(tick_past, a));
        else DrawRectangleLinesEx(r, 1, faded(tick_coming, a));
    }
    for (int i = 0; i < L->ticks; i++) {
        const TalkSlide *s = &L->d->slide[i];
        if (s->companion == TALK_COMPANION_NONE) continue;
        Color dot = faded(k->cyan, a);
        float x = floorf(L->tick[i][0] + L->tick[i][2] / 2), y = L->tick[i][1] - 5;   /* a 4 px dot, round at its corners */
        DrawRectangleRec((Rectangle){ x - 2, y - 1, 4, 2 }, dot);
        DrawRectangleRec((Rectangle){ x - 1, y - 2, 2, 1 }, dot);
        DrawRectangleRec((Rectangle){ x - 1, y + 1, 2, 1 }, dot);
    }
    if (e->slide < L->ticks) DrawRectangleRec(L->mint, faded(k->mint, a));
    if (L->hover_tick >= 0) {
        Rectangle r = L->hover_tick == e->slide ? current_tick(L, L->hover_tick) : tick_rect(L, L->hover_tick);
        DrawRectangleLinesEx((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 1, faded(k->ink, a));
    }
    button_shape(&L->b[B_AUTO], a);
}

static void footer_words(const Frame *L)
{
    const TalkEngine *e = L->e;
    const TalkDeck *d = L->d;
    const TalkKit *k = L->k;
    float a = L->a;
    char line[48];
    /* each section's number and short label over its block of ticks; the current section's in mint */
    for (int i = 0; i < L->ticks; i++) {
        int n = d->slide[i].section;
        if (i > 0 && d->slide[i - 1].section == n) continue;
        const char *label = d->section[n].label;
        if (label && label[0]) snprintf(line, sizeof line, "%d %s", n, label);
        else snprintf(line, sizeof line, "%d", n);
        bool here = n == L->s->section;
        text_at(k->mono, line, L->tick[i][0], STRIP_LABEL_Y, SMALL_PX, faded(here ? k->mint : k->muted, a));
    }
    snprintf(line, sizeof line, "%d/%d", e->slide + 1, d->count);
    text_in(k->mono, line, element(d, "counter"), BIG_PX, faded(k->ink, a));
    /* a slide with steps: the step inside NEXT, beside the counter, under its raised arrow */
    if (talk_step_count(e) > 1) {
        Rectangle next = L->b[B_NEXT].r;
        snprintf(line, sizeof line, "%d/%d", e->step + 1, talk_step_count(e));
        text_in(k->mono, line, (Rectangle){ next.x, next.y + next.height - 22, next.width, SMALL_PX }, SMALL_PX, faded(k->mint, a));
    }
    const Button *au = &L->b[B_AUTO];
    text_in(k->mono, au->text, au->r, SMALL_PX, faded(L->hint ? k->gold : looks[au->look].text, a));
}

/* ---- the calls of talk_gui.h ---- */

void talk_gui_init(Font body, Font mono)
{
    gui.body = body;
    gui.mono = mono;
    gui.primed = false;
    gui.slide = -1;
    gui.slide_at = gui.flash_at = gui.hint_at = gui.confirm_at = -1e9;
    gui.now = 0;
    gui.alpha = 1;
    gui.automatic = gui.game = gui.quit = false;
    curves_ui_set_button_label("COLOR", 16);    /* spine.md 2.9.4: the COLOR window's button, as the talk names it */
}

void talk_gui_read(TalkInput *out)
{
    static const int keys[] = { KEY_SPACE, KEY_ESCAPE, KEY_ENTER, KEY_TAB, KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP,
                                KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_HOME, KEY_END };
    memset(out, 0, sizeof *out);
    for (int i = 0; i < (int)(sizeof keys / sizeof keys[0]); i++) out->pressed[keys[i]] = IsKeyPressed(keys[i]);
    for (int key = KEY_ZERO; key <= KEY_NINE; key++) out->pressed[key] = IsKeyPressed(key);
    for (int key = KEY_A; key <= KEY_Z; key++) out->pressed[key] = IsKeyPressed(key);
    out->shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    out->ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    out->click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    Vector2 m = lab_display_mouse();
    out->x = m.x;
    out->y = m.y;

    /* A click the GUI answers itself, as the last frame showed it (a click while the GUI is faded to
     * half or the quit question is up does nothing: talk_controls). */
    if (!out->click || !gui.primed || gui.alpha <= 0.5f || gui.quit) return;
    float r[4];
    /* AUTO sits 16 px from NEXT: a plain click while it is off starts nothing, and says how */
    if (!gui.automatic && !out->shift && talk_controls_rect(NULL, "auto", r) &&
        inside(m, (Rectangle){ r[0], r[1], r[2], r[3] }))
        gui.hint_at = gui.now;
    /* new_game_confirm = 1: while a visitor's game is on, the first click asks END GAME? and only a
     * second click within 3 s goes on to the loop (spine.md 2.9.1) */
    if (gui.game && new_game_asks() && talk_controls_rect(NULL, "newgame", r) &&
        inside(m, (Rectangle){ r[0], r[1], r[2], r[3] })) {
        bool asking = gui.now - gui.confirm_at < CONFIRM_SECONDS && gui.now >= gui.confirm_at;
        if (asking) {
            gui.confirm_at = -1e9;
        } else {
            gui.confirm_at = gui.now;
            out->click = false;
        }
    }
}

void talk_gui_draw(const TalkGuiFrame *f)
{
    if (!f || !f->engine || !f->engine->deck || f->engine->deck->count < 1) return;
    if (f->engine->slide < 0 || f->engine->slide >= f->engine->deck->count) return;
    notice(f);
    Frame L;
    lay_out(f, &L);
    kit_begin(0, 0);
    header_shapes(&L);
    footer_shapes(&L);
    /* COLOR is the COLOR window's own button (its final pass redraws it above the curves) */
    Vector2 color_mouse = L.tool_hover ? f->mouse : (Vector2){ -10000, -10000 };
    curves_ui_draw_button(color_mouse, L.a);
    header_words(&L);
    footer_words(&L);
    kit_end();
    remember(f, &L);
}

/* ---- the cards ---- */

/* A one- or two-line panel above the footer (below_header: under the header), centred over x: a hover's words. */
static void hover_card_at(float x, bool below_header, const char *head, Color head_c, const char *body, const char *tail,
                          const char *second)
{
    const TalkKit *k = kit();
    float gap = 16, w1 = width_of(k->mono, head, KIT_NOTE), w2 = body[0] ? width_of(k->mono, body, KIT_NOTE) : 0;
    float w3 = tail[0] ? width_of(k->mono, tail, KIT_NOTE) : 0;
    float line = w1 + (w2 > 0 ? gap + w2 : 0) + (w3 > 0 ? gap + w3 : 0);
    float sub = second && second[0] ? width_of(k->mono, second, KIT_NOTE) : 0;
    float w = roundf(fmaxf(line, sub) + 36), h = sub > 0 ? 70 : 38;
    float left = roundf(fminf(fmaxf(x - w / 2, 16), 1584 - w)), top = below_header ? 104 : 1122 - h;
    Rectangle r = { left, top, w, h };
    kit_panel(r);
    DrawRectangleRec((Rectangle){ r.x, r.y, 3, r.height }, head_c);
    float tx = r.x + 18, ty = r.y + 8;
    text_at(k->mono, head, tx, ty, KIT_NOTE, head_c);
    if (w2 > 0) text_at(k->mono, body, tx + w1 + gap, ty, KIT_NOTE, k->ink);
    if (w3 > 0) text_at(k->mono, tail, tx + w1 + gap + w2 + gap, ty, KIT_NOTE, k->muted);
    if (sub > 0) text_at(k->mono, second, tx, ty + 32, KIT_NOTE, k->muted);
}

static void hover_card(float x, const char *head, Color head_c, const char *body, const char *tail, const char *second)
{
    hover_card_at(x, false, head, head_c, body, tail, second);
}

/* "5.8  Transposition table  0:10" and the subtitle: a slide by its section and place in it. */
static void slide_card(const TalkDeck *d, int i, float x, const char *verb)
{
    const TalkSlide *s = &d->slide[i];
    int place = 1;
    for (int j = i - 1; j >= 0 && d->slide[j].section == s->section; j--) place++;
    char head[48], tail[24] = "";
    snprintf(head, sizeof head, "%s%d.%d", verb, s->section, place);
    if (s->planned > 0) snprintf(tail, sizeof tail, "%s", kit_clock(s->planned));
    hover_card(x, head, kit()->mint, s->title, tail, s->subtitle);
}

/* BACK or NEXT on a slide with a step to go to: "NEXT  step 3 of 5", over the button. */
static void step_card(Rectangle button, const char *head, int step, int steps, const char *words)
{
    char body[64];
    snprintf(body, sizeof body, "%s %d of %d", words, step, steps);
    hover_card(button.x + button.width / 2, head, kit()->mint, body, "", "");
}

static void hover_cards(const TalkGuiFrame *f, const Frame *L)
{
    const TalkEngine *e = L->e;
    const TalkDeck *d = L->d;
    Vector2 m = f->mouse;
    if (!L->talk_hover) return;
    if (L->hover_tick >= 0) {
        slide_card(d, L->hover_tick, L->tick[L->hover_tick][0] + L->tick[L->hover_tick][2] / 2, "");
        return;
    }
    const Button *back = &L->b[B_BACK], *next = &L->b[B_NEXT], *au = &L->b[B_AUTO];
    int n = d->count;
    if (L->second_hover) {           /* the override: what a click does and what ON means (the user's rule) */
        bool on = e->second_slide;
        hover_card_at(L->second.x + L->second.width / 2, true, on ? "2ND OVERRIDE ON" : "2ND OVERRIDE OFF",
                      on ? kit()->gold : kit()->mint, on ? "T or a click: off" : "T or a click: on", "",
                      on ? "Every slide's view on the second CRT until you turn it off; the visitor's game waits."
                         : "Off: the visitor's game. On: every slide's view there, until T again.");
    } else if (inside(m, back->r) && back->look != LOOK_DISABLED) {
        if (e->step > 0) step_card(back->r, "BACK", e->step, talk_step_count(e), "back to the end of step");
        else slide_card(d, e->slide > 0 ? e->slide - 1 : n - 1, back->r.x + back->r.width / 2, "BACK  ");
    } else if (inside(m, next->r) && next->look != LOOK_DISABLED) {
        if (e->step < talk_step_count(e) - 1) step_card(next->r, "NEXT", e->step + 2, talk_step_count(e), "step");
        else slide_card(d, e->slide + 1 < n ? e->slide + 1 : 0, next->r.x + next->r.width / 2, "NEXT  ");
    } else if (inside(m, au->r)) {
        if (e->automatic) hover_card(au->r.x + au->r.width / 2, "AUTO", kit()->gold, "a click turns it off", "", "");
        else hover_card(au->r.x + au->r.width / 2, "AUTO", kit()->gold, "SHIFT+CLICK: the deck plays by itself", "", "");
    }
}

/* LinkInfo.text while a STATE is too large to send: the second display is not being updated. */
static void link_note_card(const char *note)
{
    const TalkKit *k = kit();
    Rectangle r = { 1004, 104, 572, 0 };
    float inner = r.width - 44;
    /* its height from a dry run (a clear colour draws nothing): the y under the last line, less the
     * space kit_paragraph leaves after a line */
    float lines = kit_paragraph(k->mono, note, (Rectangle){ 0, 0, inner, 0 }, KIT_NOTE, BLANK) - KIT_NOTE * 0.3f;
    r.height = roundf(16 + KIT_NOTE + 12 + lines + 18);
    kit_flatten(r);
    DrawRectangleRec(r, k->panel);
    DrawRectangleLinesEx(r, 2, k->alarm);
    DrawRectangleRec((Rectangle){ r.x, r.y, 5, r.height }, k->alarm);
    text_at(k->mono, "SECOND DISPLAY NOT UPDATED", r.x + 22, r.y + 16, KIT_NOTE, k->alarm);
    kit_paragraph(k->mono, note, (Rectangle){ r.x + 22, r.y + 16 + KIT_NOTE + 12, inner, 0 }, KIT_NOTE, k->ink);
}

/* A key of the help card: a keycap, an arrow key, or a word between keys ("~to"). Returns its width. */
static float help_key(float x, float y, const char *key)
{
    const TalkKit *k = kit();
    if (key[0] == '~') {
        text_at(k->mono, key + 1, x + 6, y + 9, KIT_NOTE, k->muted);
        return width_of(k->mono, key + 1, KIT_NOTE) + 12;
    }
    if (!strcmp(key, "<") || !strcmp(key, ">")) {
        kit_keycap(x, y, " ");
        int way = key[0] == '>' ? 1 : -1;
        float cx = x + 22, cy = y + 20;
        triangle((Vector2){ cx - way * 6, cy - 8 }, (Vector2){ cx - way * 6, cy + 8 }, (Vector2){ cx + way * 8, cy }, k->ink);
        return 44;
    }
    kit_keycap(x, y, key);
    return fmaxf(44, width_of(k->mono, key, KIT_NOTE) + 28);
}

static void help_card(void)
{
    static const struct { const char *keys[4]; const char *what; } rows[] = {
        { { "SPACE", ">", "PAGE DOWN" }, "next step of the slide, else next slide" },
        { { "<", "PAGE UP" }, "back a step, else previous slide" },
        { { "HOME", "END" }, "first slide, last slide" },
        { { "TAB", "SHIFT+TAB" }, "next section, previous section" },
        { { "0", "~to", "6" }, "that section's first slide" },
        { { "T" }, "2ND OVERRIDE: on until T again, on every slide" },
        { { "P", "R" }, "pause or resume, restart the slide" },
        { { "C", "B", "G" }, "SOURCE CODE, PCB, GAME window" },
        { { "H" }, "this card" },
        { { "ESC" }, "closes the top window or card; it never quits" },
        { { "CTRL+Q", "ENTER" }, "quit the talk: CTRL+Q asks, ENTER answers" },
    };
    const TalkKit *k = kit();
    DrawRectangle(0, 0, 1600, 1200, (Color){ 0, 0, 0, 115 });     /* the picture behind dims to 0.55 */
    Rectangle r = element(NULL, "help");
    kit_panel_titled(r, "KEYS OF THE TALK");
    float y = r.y + 64, keys_x = r.x + 36, what_x = r.x + 340;
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++, y += 48) {
        float x = keys_x;
        for (int j = 0; j < 4 && rows[i].keys[j]; j++) x += help_key(x, y, rows[i].keys[j]) + 8;
        text_at(k->mono, rows[i].what, what_x, y + 9, KIT_NOTE, k->ink);
    }
    kit_rule(r.x + 20, r.x + r.width - 20, y + 4, k->rule);
    float mouse_x = keys_x + width_of(k->mono, "MOUSE", KIT_NOTE) + 24;
    text_at(k->mono, "MOUSE", keys_x, y + 18, KIT_NOTE, k->mint);
    text_at(k->mono, "a tick goes to its slide; SHIFT+CLICK on AUTO plays the deck by itself.", mouse_x, y + 18,
            KIT_NOTE, k->ink);
    text_at(k->mono, "SOURCE CODE and PCB keep the arrows, PAGE UP/DOWN, HOME and END for themselves.", keys_x,
            y + 52, KIT_NOTE, k->muted);
}

/* CONTRACT.md 5.10: what a quit does. Under systemd (INVOCATION_ID set) the launcher stops the service
 * after a status-0 exit (platform/phase2_launcher.py), so the CRT stays dark until make start. */
static void quit_card(void)
{
    const TalkKit *k = kit();
    const char *service = getenv("INVOCATION_ID");
    bool systemd = service && *service;
    const char *head = "QUIT THE TALK?", *answer = "ENTER: YES   ESC: NO";
    const char *dark = "THE SCREEN STAYS OFF UNTIL \"make start\" OR A REBOOT";
    float w = fmaxf(width_of(k->mono, head, QUIT_PX), width_of(k->mono, answer, KIT_NOTE));
    if (systemd) w = fmaxf(w, width_of(k->mono, dark, KIT_NOTE));
    float h = 36 + QUIT_PX + 20 + KIT_NOTE + (systemd ? 18 + KIT_NOTE : 0) + 36;
    Rectangle r = { roundf(800 - (w + 112) / 2), roundf(480 - h / 2), roundf(w + 112), roundf(h) };
    DrawRectangle(0, 0, 1600, 1200, (Color){ 0, 0, 0, 140 });     /* the picture behind dims to 0.45 */
    kit_flatten(r);
    DrawRectangleRec(r, k->panel);
    DrawRectangleLinesEx(r, 2, k->gold);
    float y = r.y + 36;
    text_at(k->mono, head, 800 - width_of(k->mono, head, QUIT_PX) / 2, y, QUIT_PX, k->gold);
    y += QUIT_PX + 20;
    text_at(k->mono, answer, 800 - width_of(k->mono, answer, KIT_NOTE) / 2, y, KIT_NOTE, k->ink);
    if (systemd) text_at(k->mono, dark, 800 - width_of(k->mono, dark, KIT_NOTE) / 2, y + KIT_NOTE + 18, KIT_NOTE, k->gold);
}

void talk_gui_cards(const TalkGuiFrame *f)
{
    if (!f || !f->engine || !f->engine->deck || f->engine->deck->count < 1) return;
    if (f->engine->slide < 0 || f->engine->slide >= f->engine->deck->count) return;
    Frame L;
    lay_out(f, &L);
    kit_begin(0, 0);
    if (!f->quit) hover_cards(f, &L);
    if (f->link_note && f->link_note[0]) link_note_card(f->link_note);
    if (f->help) help_card();
    if (f->quit) quit_card();
    kit_end();
}

/* ---- the loading card (spine.md 2.10 step 2) ----
 * The whole picture, into the target the caller has bound (the canvas, shown by lab_display_present):
 * the project's name, the team line of config/talk_text.conf, the resume note in gold, a 600 x 4 bar of
 * the steps done, and one line a step with a mint tick and its measured time when it is done. */

/* A mint tick for a step that is done. */
static void check_mark(float x, float y, Color c)
{
    Vector2 p[3] = { { x + 1, y + 11 }, { x + 7, y + 17 }, { x + 19, y + 4 } };
    kit_polyline(p, 3, 3.5f, c, 1);
}

void talk_gui_loading(const char *project, const char *const *steps, const double *seconds, int count, const char *note)
{
    const TalkKit *k = kit();
    ClearBackground(k->bg);                       /* the card is the whole picture */
    kit_begin(0, 0);
    const char *name = project && project[0] ? project : talk_text_or("project_name", "ECE453 / CHESS SYSTEM");
    if (count < 0) count = 0;
    int done = 0, next = -1;
    for (int i = 0; i < count; i++) {
        if (seconds && seconds[i] >= 0) done++;
        else if (next < 0) next = i;
    }
    /* the bar: 600 x 4 at y 700, done steps over all */
    float bar_x = 500, bar_w = 600, bar_y = 700;
    DrawRectangleRec((Rectangle){ bar_x, bar_y, bar_w, 4 }, k->rule);
    if (count > 0) DrawRectangleRec((Rectangle){ bar_x, bar_y, roundf(bar_w * done / count), 4 }, k->mint);
    /* one line a step under the bar: a mint tick and its seconds when done, a mint dot on the step
     * being done now, the steps to come dimmed */
    float pitch = count > 0 ? fminf(34, (1170 - 744) / (float)count) : 34;
    for (int i = 0; i < count; i++) {
        float y = 744 + i * pitch;
        if (seconds && seconds[i] >= 0) check_mark(bar_x, y, k->mint);
        else if (i == next) DrawCircleV((Vector2){ bar_x + 10, y + 11 }, 5, k->mint);
        else DrawRectangleRec((Rectangle){ bar_x + 6, y + 10, 8, 2 }, k->rule);
    }
    /* words */
    float px = 64;
    while (px > 40 && width_of(k->body, name, px) > 1400) px -= 2;
    text_at(k->body, name, 800 - width_of(k->body, name, px) / 2, 420, px, k->ink);
    const char *team = talk_text("team_line");
    if (team[0]) text_at(k->mono, team, 800 - width_of(k->mono, team, KIT_NOTE) / 2, 504, KIT_NOTE, k->muted);
    if (note && note[0]) {
        float w = width_of(k->mono, note, 26);
        text_at(k->mono, note, 800 - fminf(w, 1500) / 2, 576, 26, k->gold);
    }
    if (count > 0) {
        char line[32];
        snprintf(line, sizeof line, "%d / %d", done, count);
        text_at(k->mono, "STARTING", bar_x, bar_y - 34, KIT_NOTE, k->muted);
        kit_text_right(k->mono, line, bar_x + bar_w, bar_y - 34, KIT_NOTE, k->muted);
    }
    for (int i = 0; i < count; i++) {
        float y = 744 + i * pitch;
        bool is_done = seconds && seconds[i] >= 0;
        const char *what = steps && steps[i] ? steps[i] : "";
        Color c = is_done || i == next ? k->ink : kit_alpha(k->muted, 0.75f);
        kit_text_fit(k->mono, what, bar_x + 32, roundf(y), KIT_NOTE, KIT_NOTE, bar_w - 32 - 110, c);
        if (is_done) kit_text_right(k->mono, kit_si(seconds[i], "s"), bar_x + bar_w, roundf(y), KIT_NOTE, k->muted);
    }
    kit_end();
}

/*
 * talk_gui_preview.c - the talk GUI's test and its pictures (make check_talk_gui), in a hidden window.
 * It builds slide engines by hand in every state the GUI shows (a page, a SYSTEM slide with the
 * buttons floating, the tools open, the 2ND switch (the presenter's override) off, on, and offline either way, the engine's
 * timer before, during and past its budget (no longer drawn since the team's feedback of 2026-12-06: the footer must look
 * the same whatever it holds), AUTO, hovers, the help and quit cards, the loading card, TALK_CLEAN's fade)
 * and draws the GUI as the talk's loop does: into a 1600 x 1200 canvas cleared to the show's
 * background, talk_gui_draw in the canvas pass, then talk_gui_cards in a second pass. On a floating
 * slide the canvas first gets a real SYSTEM picture (--backdrop: the old show's input board at T = 127
 * from talk-ref-shots, enlarged 1.5x so that none of the old show's own buttons are in it).
 *
 * It checks: each button's fill and outline for its state against spine.md 2.9.1's table (typed again
 * here), the 2ND switch in its four states, every state drawn twice byte-identical, the canvas alpha
 * 255 everywhere, the label widths against spine.md V9 and pcb.md V2, the 2ND switch's label clear of its
 * ON / OFF lamp and the lamp's look in each state (the user's rule of 2026-12-06), the section line clear of NEW
 * GAME in the worst case, the floating backing and TALK_CLEAN's half fade by their colours, the motion
 * (the title's fade, the tick's slide, the switch's flash, NEXT's breathing), talk_gui_read through
 * raylib's own automation events (every key of CONTRACT.md 5.4 through talk_controls_command to its
 * command, a click and where it was), AUTO's SHIFT+CLICK hint, NEW GAME's question with
 * new_game_confirm = 1, the quit card's third line under systemd, the loading card's bar, and what a
 * frame of the GUI costs.   talk_gui_preview [--captures DIR] [--backdrop PNG]
 */
#include "../visual_lab/talk/talk_gui.h"
#include "../visual_lab/talk/talk_kit.h"
#include "../visual_lab/talk/talk_kit_stats.h"
#include "../visual_lab/talk/talk_text.h"
#include "../visual_lab/talk/talk_tool.h"
#include "../visual_lab/tree3d/curves_ui.h"
#include "../visual_lab/output_control.h"
#include "../visual_lab/display.h"
#include "rlgl.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 1600, H = 1200 };

static int checks, failures;

static void check(bool ok, const char *what, ...)
{
    checks++;
    if (ok) return;
    failures++;
    va_list args;
    va_start(args, what);
    fprintf(stderr, "FAIL: ");
    vfprintf(stderr, what, args);
    fprintf(stderr, "\n");
    va_end(args);
}

/* ---- stand-ins for what the program links around the GUI ---- */

/* The pointer talk_gui_read sees: display.c gives the canvas's pointer in the program. */
static Vector2 pointer = { -1000, -1000 };
Vector2 lab_display_mouse(void) { return pointer; }

/* The COLOR window's button reads this display's output for its gold dot (curves_ui.c); without the
 * link and the output there is nothing to read: straight curves, no other display. */
static LabCurves straight;
const LabCurves *lab_output_curves(int target) { (void)target; return &straight; }
void lab_output_set_curves(int target, const LabCurves *curves) { (void)target; (void)curves; }
void lab_output_set_bypass(int target, bool bypass) { (void)target; (void)bypass; }
bool lab_output_bypass(int target) { (void)target; return false; }
bool lab_output_peer_linked(void) { return false; }
void lab_output_swap_boards(void) {}
int lab_output_peer_board(void) { return -1; }
int lab_output_board(void) { return LAB_BOARD_CORRECTED; }
const char *lab_output_swap_state(double *age) { if (age) *age = 0; return "none"; }
void lab_output_set_test(const LabTest *test) { (void)test; }

/* ---- the canvas ---- */

static RenderTexture2D canvas;
static Texture2D backdrop;           /* a real SYSTEM picture for the floating slides; id 0: none */
static const TalkDeck *deck;
static TalkEngine engine;
static double now = 100;             /* the frames' clock; each state moves it on, so motion settles */

static Color *pixels_of(RenderTexture2D target)
{
    Image im = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&im);                             /* a render texture reads back bottom row first */
    Color *p = LoadImageColors(im);
    UnloadImage(im);
    return p;
}

static bool save_png(const Color *pixels, const char *dir, const char *name)
{
    if (!dir) return true;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.png", dir, name);
    size_t bytes = (size_t)W * H * sizeof(Color);
    void *copy = malloc(bytes);
    if (!copy) return false;
    memcpy(copy, pixels, bytes);
    Image im = { .data = copy, .width = W, .height = H, .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    bool ok = ExportImage(im, path);
    UnloadImage(im);
    if (ok) printf("  %s\n", path);
    return ok;
}

static bool same_colour(Color a, Color b, int tolerance)
{
    return abs(a.r - b.r) <= tolerance && abs(a.g - b.g) <= tolerance && abs(a.b - b.b) <= tolerance && abs(a.a - b.a) <= tolerance;
}

static size_t differing(const Color *a, const Color *b)
{
    size_t n = 0;
    for (size_t i = 0; i < (size_t)W * H; i++) n += memcmp(&a[i], &b[i], sizeof(Color)) != 0;
    return n;
}

static Color at(const Color *p, int x, int y)
{
    return p[(size_t)y * W + (size_t)x];
}

/* The real SYSTEM picture behind a floating slide: rows 180 to 980 of the old show's frame, which hold
 * the scene alone, over the whole canvas. */
static void draw_backdrop(void)
{
    if (!backdrop.id) return;
    DrawTexturePro(backdrop, (Rectangle){ 267, 180, 1067, 800 }, (Rectangle){ 0, 0, W, H }, (Vector2){ 0, 0 }, 0, WHITE);
}

/* One frame as the loop draws it (talk_loop.inc steps 10 and 11): the canvas cleared to the show's
 * background, the slide (here: nothing on a page, the SYSTEM picture on a floating slide), the GUI;
 * then the tool windows (none here) and the cards. */
static Color *render(const TalkGuiFrame *f)
{
    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    if (f->floating) draw_backdrop();
    talk_gui_draw(f);
    EndTextureMode();
    BeginTextureMode(canvas);
    talk_gui_cards(f);
    EndTextureMode();
    return pixels_of(canvas);
}

/* ---- the engine in a state ---- */

/* As the loop makes it: every slide's timing (a page 5 s long, as the stub pages are; the video the
 * 30 s of config/talk.conf), the link up, the title on screen. */
static void fresh_engine(double takeover_seconds)
{
    talk_engine_init(&engine, deck, takeover_seconds);
    for (int i = 0; i < deck->count; i++) {
        if (deck->slide[i].kind == TALK_WINDOW) continue;
        TalkTiming t = engine.timing[i];
        t.end[0] = deck->slide[i].kind == TALK_VIDEO ? 30 : 5;
        talk_engine_set_timing(&engine, i, &t);
    }
    talk_set_link(&engine, true);
}

static int slide_index(const char *id)
{
    int i = talk_deck_find(deck, id);
    if (i < 0) { fprintf(stderr, "FAIL: no slide %s in the deck\n", id); exit(1); }
    return i;
}

static void go(const char *id)
{
    talk_goto(&engine, slide_index(id));
}

/* The talk timer: so long since the start, so long in this slide's section, running or not. */
static void timer_at(double elapsed, double in_section, bool running)
{
    engine.elapsed = elapsed;
    memset(engine.section_elapsed, 0, sizeof engine.section_elapsed);
    engine.section_elapsed[deck->slide[engine.slide].section] = in_section;
    engine.timer_running = running;
}

static TalkGuiFrame frame_now(void)
{
    const TalkSlide *s = &deck->slide[engine.slide];
    TalkGuiFrame f = { 0 };
    f.engine = &engine;
    f.floating = (s->kind == TALK_WINDOW && s->window[0].scene == TALK_SYSTEM) || (s->flags & TALK_FULL);
    f.tree_slide = s->kind == TALK_WINDOW && (s->window[0].scene == TALK_TREE_FLIGHT || s->window[0].scene == TALK_TREE_REPLAY);
    f.link_up = engine.link_up;
    f.link_note = "";
    f.alpha = 1;
    f.mouse = (Vector2){ -1000, -1000 };
    f.mouse_free = true;
    f.now = now;
    return f;
}

/* ---- what the spine's table says each look is (spine.md 2.9.1, typed again) ---- */

typedef struct { const char *name; Color fill, line; } Expect;
static const Color IDLE_FILL = { 9, 25, 19, 255 }, IDLE_LINE = { 33, 66, 49, 255 };
static const Color HOVER_FILL = { 19, 42, 32, 255 };
static const Color ACTIVE_FILL = { 24, 65, 45, 255 }, MINT = { 108, 247, 172, 255 };
static const Color DISABLED_FILL = { 7, 18, 14, 255 }, DISABLED_LINE = { 20, 36, 28, 255 };
static const Color GOLD_FILL = { 64, 50, 16, 255 }, GOLD_LINE = { 255, 209, 115, 255 };
#define IDLE IDLE_FILL, IDLE_LINE
#define HOVER HOVER_FILL, IDLE_LINE
#define ACTIVE ACTIVE_FILL, MINT
#define DISABLED DISABLED_FILL, DISABLED_LINE
#define GILT GOLD_FILL, GOLD_LINE

static Rectangle rect_of(const char *name)
{
    float r[4] = { 0 };
    check(talk_controls_rect(deck, name, r), "talk_controls_rect knows %s", name);
    return (Rectangle){ r[0], r[1], r[2], r[3] };
}

/* The 2ND switch's ON / OFF lamp, as talk_gui.c lays it out: 112 px wide, 4 px inside the switch (where its
 * old SLIDE side was, CONTRACT.md 5.4). */
static Rectangle lamp_of(void)
{
    Rectangle sw = rect_of("second");
    return (Rectangle){ sw.x + sw.width - 4 - 112, sw.y + 4, 112, sw.height - 8 };
}

/* The lamp's fill 4 px inside its left edge, half way down, and its outline: the look it should have. */
static void check_lamp(const Color *p, const char *state, Color fill, Color line)
{
    Rectangle r = lamp_of();
    int y = (int)(r.y + r.height / 2);
    Color f = at(p, (int)r.x + 4, y), l = at(p, (int)r.x, y);
    check(same_colour(f, fill, 0) && same_colour(l, line, 0), "%s: the 2ND lamp's fill (%d,%d,%d) and outline (%d,%d,%d) are "
          "(%d,%d,%d) and (%d,%d,%d)", state, f.r, f.g, f.b, l.r, l.g, l.b, fill.r, fill.g, fill.b, line.r, line.g, line.b);
}

/* A button's fill 4 px inside its left edge, half way down (clear of its label), and its outline. */
static void check_looks(const Color *p, const char *state, const Expect *expect, int n)
{
    for (int i = 0; i < n; i++) {
        Rectangle r = rect_of(expect[i].name);
        int y = (int)(r.y + r.height / 2);
        Color fill = at(p, (int)r.x + 4, y), line = at(p, (int)r.x, y);
        check(same_colour(fill, expect[i].fill, 0) && same_colour(line, expect[i].line, 0),
              "%s: %s's fill (%d,%d,%d) and outline (%d,%d,%d) are its look's (%d,%d,%d) and (%d,%d,%d)", state,
              expect[i].name, fill.r, fill.g, fill.b, line.r, line.g, line.b, expect[i].fill.r, expect[i].fill.g,
              expect[i].fill.b, expect[i].line.r, expect[i].line.g, expect[i].line.b);
    }
}

static int state_count;

/* A state: drawn once five seconds earlier (so its motion has settled), then twice now: the two must
 * be byte-identical and opaque everywhere; the buttons must have their looks. Returns the picture. */
static Color *shoot(const char *dir, const char *name, TalkGuiFrame f, const Expect *expect, int n)
{
    TalkGuiFrame early = f;
    early.now = f.now - 5;
    UnloadImageColors(render(&early));
    Color *one = render(&f), *two = render(&f);
    size_t diff = differing(one, two), clear = 0;
    for (size_t i = 0; i < (size_t)W * H; i++) clear += one[i].a != 255;
    check(diff == 0, "%s: drawn twice, %zu pixels differ", name, diff);
    check(clear == 0, "%s: %zu pixels of the canvas are not opaque", name, clear);
    if (expect) check_looks(one, name, expect, n);
    check(save_png(one, dir, name), "%s saved", name);
    UnloadImageColors(two);
    state_count++;
    now += 10;
    return one;
}

/* ---- raylib's automation events: real keys and clicks for talk_gui_read ---- */

enum { EV_KEY_UP = 1, EV_KEY_DOWN = 2, EV_BUTTON_UP = 5, EV_BUTTON_DOWN = 6 };   /* rcore.c:392 */

static void play(int type, int a)
{
    PlayAutomationEvent((AutomationEvent){ .frame = 0, .type = (unsigned)type, .params = { a, 0, 0, 0 } });
}

/* A frame where the key goes down (with Shift or Ctrl held), read by talk_gui_read; then all up. */
static TalkInput press(int key, bool shift, bool ctrl)
{
    PollInputEvents();
    if (shift) play(EV_KEY_DOWN, KEY_LEFT_SHIFT);
    if (ctrl) play(EV_KEY_DOWN, KEY_LEFT_CONTROL);
    if (key) play(EV_KEY_DOWN, key);
    TalkInput in;
    talk_gui_read(&in);
    if (key) play(EV_KEY_UP, key);
    if (ctrl) play(EV_KEY_UP, KEY_LEFT_CONTROL);
    if (shift) play(EV_KEY_UP, KEY_LEFT_SHIFT);
    PollInputEvents();
    return in;
}

static TalkInput click_at(Vector2 where, bool shift)
{
    pointer = where;
    PollInputEvents();
    if (shift) play(EV_KEY_DOWN, KEY_LEFT_SHIFT);
    play(EV_BUTTON_DOWN, MOUSE_BUTTON_LEFT);
    TalkInput in;
    talk_gui_read(&in);
    play(EV_BUTTON_UP, MOUSE_BUTTON_LEFT);
    if (shift) play(EV_KEY_UP, KEY_LEFT_SHIFT);
    PollInputEvents();
    pointer = (Vector2){ -1000, -1000 };
    return in;
}

static Vector2 centre_of(const char *name)
{
    Rectangle r = rect_of(name);
    return (Vector2){ r.x + r.width / 2, r.y + r.height / 2 };
}

/* ---- the checks ---- */

/* Every label's width at mono 22.08 px against spine.md V9 and pcb.md V2, and the space beside it. */
static void test_labels(void)
{
    static const struct { const char *text, *button; float width; } labels[] = {
        { "NEW GAME", "newgame", 80.8f }, { "GAME", "game", 40.1f }, { "COLOR", "color", 50.3f },
        { "SOURCE CODE", "code", 111.3f }, { "PCB", "pcb", 30.0f }, { "DETAIL", "detail", 60.5f },
        { "PAUSE", "pause", 50.3f }, { "RESUME", "pause", 60.5f }, { "REPLAY", "pause", 60.5f },
        { "END GAME?", "newgame", 0 },
    };
    printf("Label widths, mono at 22.08 px (spine.md V9, pcb.md V2):\n");
    for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++) {
        float w = kit_measure(kit()->mono, labels[i].text, 22.08f).x;
        float pad = labels[i].button ? (rect_of(labels[i].button).width - w) / 2 : 0;
        printf("  %-20s %6.1f px (design %5.1f)", labels[i].text, w, labels[i].width);
        if (labels[i].button) printf("   %5.1f px each side in %s", pad, labels[i].button);
        printf("\n");
        if (labels[i].width > 0) check(fabsf(w - labels[i].width) <= 0.5f, "%s is %.1f px wide, not %.1f", labels[i].text, w, labels[i].width);
        if (labels[i].button) check(pad >= 19.0f, "%s keeps 19 px or more each side in %s (%.1f)", labels[i].text, labels[i].button, pad);
    }
    /* the 2ND switch: its label from 12 px in, then at least 12 px of rail, then the lamp (112 px, 4 px inside
     * the switch's right end, SLIDE's old place) with ON or OFF in it, 19 px or more each side */
    Rectangle old_side = rect_of("slide");
    Rectangle sw = rect_of("second"), lamp = lamp_of();
    static const char *const switch_labels[] = { "2ND OVERRIDE", "2ND OFFLINE" };
    for (int i = 0; i < 2; i++) {
        float w = kit_measure(kit()->mono, switch_labels[i], 22.08f).x;
        printf("  %-20s %6.1f px, %5.1f px of rail before the lamp\n", switch_labels[i], w, lamp.x - (sw.x + 12 + w));
        check(sw.x + 12 + w + 12 <= lamp.x, "%s ends 12 px or more before the lamp (%.1f)", switch_labels[i], lamp.x - (sw.x + 12 + w));
    }
    check(lamp.x == old_side.x && lamp.width == old_side.width, "the lamp is where SLIDE was");
    static const char *const lamp_words[] = { "ON", "OFF" };
    for (int i = 0; i < 2; i++) {
        float w = kit_measure(kit()->mono, lamp_words[i], 22.08f).x;
        check((lamp.width - w) / 2 >= 19.0f, "%s keeps 19 px or more each side in the lamp (%.1f)", lamp_words[i], (lamp.width - w) / 2);
    }
}

/* Every key of CONTRACT.md 5.4, pressed through raylib's own input, read by talk_gui_read and given
 * to talk_controls_command: its command. */
static void test_keys(void)
{
    fresh_engine(0);
    go("bot_tt");
    TalkControlState state = { .engine = &engine, .gui_alpha = 1 };
    enum { LAST = 9999 };                               /* the arg of End: the last slide */
    int last = deck->count - 1;
    static const struct { int key; bool shift, ctrl; TalkCommandKind kind; int arg; } keys[] = {
        { KEY_SPACE, 0, 0, TALK_CMD_NEXT, 0 }, { KEY_RIGHT, 0, 0, TALK_CMD_NEXT, 0 }, { KEY_PAGE_DOWN, 0, 0, TALK_CMD_NEXT, 0 },
        { KEY_LEFT, 0, 0, TALK_CMD_PREV, 0 }, { KEY_PAGE_UP, 0, 0, TALK_CMD_PREV, 0 }, { KEY_HOME, 0, 0, TALK_CMD_GOTO, 0 },
        { KEY_END, 0, 0, TALK_CMD_GOTO, LAST }, { KEY_TAB, 0, 0, TALK_CMD_SECTION_STEP, 1 },
        { KEY_TAB, 1, 0, TALK_CMD_SECTION_STEP, -1 }, { KEY_ZERO, 0, 0, TALK_CMD_SECTION, 0 },
        { KEY_THREE, 0, 0, TALK_CMD_SECTION, 3 }, { KEY_SIX, 0, 0, TALK_CMD_SECTION, 6 }, { KEY_T, 0, 0, TALK_CMD_TAKEOVER, 0 },
        { KEY_P, 0, 0, TALK_CMD_PAUSE, 1 }, { KEY_R, 0, 0, TALK_CMD_RESTART, 0 }, { KEY_C, 0, 0, TALK_CMD_TOOL, TALK_TOOL_CODE },
        { KEY_B, 0, 0, TALK_CMD_TOOL, TALK_TOOL_PCB }, { KEY_G, 0, 0, TALK_CMD_TOOL, TALK_TOOL_GAME },
        { KEY_H, 0, 0, TALK_CMD_HELP, 0 }, { KEY_Q, 0, 1, TALK_CMD_QUIT_ASK, 0 }, { KEY_ESCAPE, 0, 0, TALK_CMD_NONE, 0 },
        { KEY_X, 0, 0, TALK_CMD_NONE, 0 }, { KEY_ENTER, 0, 0, TALK_CMD_NONE, 0 },
    };
    int right = 0;
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        TalkInput in = press(keys[i].key, keys[i].shift, keys[i].ctrl);
        TalkCommand c = talk_controls_command(&in, &state);
        int arg = keys[i].arg == LAST ? last : keys[i].arg;
        bool ok = in.pressed[keys[i].key] && in.shift == keys[i].shift && in.ctrl == keys[i].ctrl && c.kind == keys[i].kind &&
                  (keys[i].kind == TALK_CMD_NONE || c.arg == arg);
        check(ok, "key %d%s%s reads as pressed and gives command %d (%d), not %d (%d)", keys[i].key,
              keys[i].shift ? " with Shift" : "", keys[i].ctrl ? " with Ctrl" : "", keys[i].kind, arg, c.kind, c.arg);
        right += ok;
    }
    /* Enter answers the quit question */
    state.quit_card = true;
    TalkInput in = press(KEY_ENTER, false, false);
    check(talk_controls_command(&in, &state).kind == TALK_CMD_QUIT_YES, "Enter with the quit question up quits");
    /* nothing pressed: nothing read */
    in = press(0, false, false);
    bool any = in.click || in.shift || in.ctrl;
    for (int k = 0; k < 512; k++) any = any || in.pressed[k];
    check(!any, "a frame with nothing pressed reads nothing");
    printf("Keys: %d of %zu keys of CONTRACT.md 5.4 went through raylib, talk_gui_read and talk_controls_command to their command\n",
           right, sizeof keys / sizeof keys[0]);
    /* a click: where it was, and NEXT's command */
    state.quit_card = false;
    in = click_at(centre_of("next"), false);
    check(in.click && fabsf(in.x - centre_of("next").x) < 0.01f && fabsf(in.y - centre_of("next").y) < 0.01f,
          "a click reads with its place");
    check(talk_controls_command(&in, &state).kind == TALK_CMD_NEXT, "a click on NEXT goes on");
}

/* AUTO's hint: a plain click on it while it is off shows SHIFT+CLICK on it for 2 s; Shift+click
 * does not (it turns AUTO on). */
static void test_auto_hint(const char *dir)
{
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    TalkGuiFrame f = frame_now();
    Color *plain = shoot(dir, "gui_auto_plain", f, NULL, 0);
    f = frame_now();
    UnloadImageColors(render(&f));                      /* the last frame talk_gui_read knows */
    TalkInput in = click_at(centre_of("auto"), false);
    check(in.click, "the click on AUTO still reaches talk_controls (which gives no command)");
    TalkControlState state = { .engine = &engine, .gui_alpha = 1 };
    check(talk_controls_command(&in, &state).kind == TALK_CMD_NONE, "a plain click on AUTO while it is off gives no command");
    f.now += 0.5;
    Color *hint = render(&f);
    Rectangle a = rect_of("auto");
    int changed = 0, gold = 0;
    for (int y = (int)a.y; y < (int)(a.y + a.height); y++)
        for (int x = (int)a.x; x < (int)(a.x + a.width); x++) {
            changed += !same_colour(at(hint, x, y), at(plain, x, y), 0);
            Color c = at(hint, x, y);
            gold += c.r > 150 && c.g > 120 && c.b < 110;
        }
    check(changed > 40 && gold > 20, "the AUTO chip shows SHIFT+CLICK in gold after a plain click (%d pixels changed, %d gold)", changed, gold);
    check(save_png(hint, dir, "gui_auto_hint"), "gui_auto_hint saved");
    UnloadImageColors(hint);
    f.now += 2.0;                                       /* 2.5 s after the click */
    Color *gone = render(&f);
    check(differing(gone, plain) == 0, "the hint is gone after 2 s");
    UnloadImageColors(gone);
    /* Shift+click: no hint */
    f.now += 1;
    UnloadImageColors(render(&f));
    in = click_at(centre_of("auto"), true);
    check(talk_controls_command(&in, &state).kind == TALK_CMD_AUTO, "Shift+click on AUTO turns it on");
    f.now += 0.5;
    Color *none = render(&f);
    check(differing(none, plain) == 0, "Shift+click shows no hint");
    UnloadImageColors(none);
    /* a plain click starts the hint; AUTO turned on within its 2 s ends it, and it does not come back
     * when AUTO goes off again */
    f.now += 3;
    UnloadImageColors(render(&f));
    click_at(centre_of("auto"), false);
    f.now += 0.3;
    talk_set_auto(&engine, true);
    UnloadImageColors(render(&f));
    talk_set_auto(&engine, false);
    timer_at(331, 72, true);                            /* AUTO stopped the timer; as before it */
    f.now += 0.3;
    Color *after = render(&f);
    check(differing(after, plain) == 0, "the hint does not come back after AUTO was on");
    UnloadImageColors(after);
    UnloadImageColors(plain);
    now = f.now + 10;
}

/* NEW GAME with new_game_confirm = 1 (a scratch settings file): while a game is on, the first click
 * asks END GAME? in gold and goes no further; a second within 3 s goes on; after 3 s it asks again;
 * without a game, and with new_game_confirm = 0, one click goes on. */
static void test_confirm(const char *dir)
{
    const char *path = "build/talk_gui_test_confirm.conf";
    FILE *file = fopen(path, "w");
    check(file != NULL, "the scratch settings file %s", path);
    if (!file) return;
    fputs("new_game_confirm = 1\n", file);
    fclose(file);
    talk_text_load(NULL, path);
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    TalkGuiFrame f = frame_now();
    f.game_in_progress = true;
    UnloadImageColors(render(&f));
    TalkInput in = click_at(centre_of("newgame"), false);
    check(!in.click, "with a game on, the first click on NEW GAME is answered by the GUI (END GAME?)");
    f.now += 0.5;
    Expect asks[] = { { "newgame", GILT } };
    Color *p = render(&f);
    check_looks(p, "END GAME?", asks, 1);
    check(save_png(p, dir, "gui_new_game_confirm"), "gui_new_game_confirm saved");
    UnloadImageColors(p);
    in = click_at(centre_of("newgame"), false);
    check(in.click, "a second click within 3 s goes on to NEW GAME");
    f.now += 0.5;
    UnloadImageColors(render(&f));
    in = click_at(centre_of("newgame"), false);
    check(!in.click, "the next click asks again");
    f.now += 3.5;                                       /* past the 3 s */
    p = render(&f);
    Expect idle[] = { { "newgame", IDLE } };
    check_looks(p, "END GAME? after 3 s", idle, 1);
    UnloadImageColors(p);
    in = click_at(centre_of("newgame"), false);
    check(!in.click, "after 3 s the question starts again");
    f.game_in_progress = false;
    f.now += 4;
    UnloadImageColors(render(&f));
    in = click_at(centre_of("newgame"), false);
    check(in.click, "without a game, one click goes on");
    talk_text_load(NULL, NULL);                         /* back to config/talk.conf: new_game_confirm = 0 */
    f.game_in_progress = true;
    f.now += 4;
    UnloadImageColors(render(&f));
    in = click_at(centre_of("newgame"), false);
    check(in.click, "with new_game_confirm = 0, one click goes on even with a game on");
    remove(path);
    now = f.now + 10;
}

/* The motion of spine.md 2.9.3. */
static void test_motion(const char *dir)
{
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    TalkGuiFrame f = frame_now();
    UnloadImageColors(render(&f));
    UnloadImageColors(render(&f));
    double t0 = f.now + 1;
    go("bot_deepening");
    f = frame_now();
    Rectangle title = { 35, 38, 420, 44 };
    double ink[3];
    float mint_x[3];
    int from = slide_index("bot_tt"), to = slide_index("bot_deepening");
    float tick[TALK_MAX_SLIDES][4];
    talk_strip_layout(deck, tick);
    const double times[3] = { 0, 0.1, 0.4 };
    for (int s = 0; s < 3; s++) {
        f.now = t0 + times[s];
        Color *p = render(&f);
        ink[s] = 0;
        for (int y = (int)title.y; y < (int)(title.y + title.height); y++)
            for (int x = (int)title.x; x < (int)(title.x + title.width); x++) ink[s] += at(p, x, y).g - kit()->band.g;
        mint_x[s] = -1;                                 /* the mint tick's left edge on the strip's middle row */
        for (int x = 108; x < 1380 && mint_x[s] < 0; x++)
            if (same_colour(at(p, x, 1170), MINT, 2)) mint_x[s] = (float)x;
        if (s == 1) check(save_png(p, dir, "gui_motion_mid"), "gui_motion_mid saved");
        UnloadImageColors(p);
    }
    printf("Motion: the title's light %.0f, %.0f, %.0f at 0, 0.1 and 0.4 s; the mint tick's left edge at x %.0f, %.0f, %.0f "
           "(from %.0f to %.0f)\n", ink[0], ink[1], ink[2], mint_x[0], mint_x[1], mint_x[2], tick[from][0], tick[to][0]);
    check(ink[0] < 0.02 * ink[2], "a new slide's title starts dark");
    check(ink[1] > 0.3 * ink[2] && ink[1] < 0.7 * ink[2], "half way through its 0.2 s the title is half lit");
    check(fabsf(mint_x[0] - tick[from][0]) <= 1, "the mint tick starts on the slide before");
    check(mint_x[1] > tick[from][0] + 1 && mint_x[1] < tick[to][0] - 1, "half way it is between the two ticks");
    check(fabsf(mint_x[2] - tick[to][0]) <= 1, "after 0.2 s it is on the new slide");

    /* the switch flashes white for 0.15 s when the second display changes hands */
    f.now = t0 + 2;
    UnloadImageColors(render(&f));
    talk_takeover_toggle(&engine);
    Rectangle sw = rect_of("second");
    int y = (int)(sw.y + sw.height / 2);
    f.now = t0 + 3;
    Color *p = render(&f);
    Color edge0 = at(p, (int)sw.x, y);
    UnloadImageColors(p);
    f.now = t0 + 3.2;
    p = render(&f);
    Color edge1 = at(p, (int)sw.x, y);
    UnloadImageColors(p);
    check(edge0.r > 200 && edge0.g > 200 && edge0.b > 200, "the switch's outline flashes white at the change (%d,%d,%d)",
          edge0.r, edge0.g, edge0.b);
    check(same_colour(edge1, GOLD_LINE, 0), "0.2 s later it is the outline again, gold while the override is on");

    /* NEXT breathes while the slide is held: mint at full and at half, half a second apart */
    talk_seek(&engine, 5);
    talk_pause(&engine, false);
    talk_update(&engine, 0.1, 0.1, 1, true);
    check(engine.play == TALK_HELD, "the page holds at its end");
    Rectangle next = rect_of("next");
    double breath[2];
    for (int i = 0; i < 2; i++) {
        f.now = 200.0 + 0.5 * i;                        /* cos at 0 and at pi */
        p = render(&f);
        Color c = at(p, (int)next.x, (int)(next.y + next.height / 2));
        breath[i] = c.g;
        if (i == 0) check(save_png(p, dir, "gui_next_breathing"), "gui_next_breathing saved");
        UnloadImageColors(p);
    }
    printf("Motion: NEXT's outline (green) %.0f and %.0f half a second apart while held\n", breath[0], breath[1]);
    check(breath[0] > 200 && breath[1] < breath[0] - 40, "NEXT's outline breathes while the slide is held");
    now = 300;
}

/* The floating backing and TALK_CLEAN's fade, by their colours over the SYSTEM picture. */
static void test_floating(const Color *gui, const Color *half)
{
    if (!backdrop.id) return;
    BeginTextureMode(canvas);
    ClearBackground(kit()->bg);
    draw_backdrop();
    EndTextureMode();
    Color *scene = pixels_of(canvas);
    Color s = at(scene, 200, 60), g = at(gui, 200, 60);
    check(same_colour(g, s, 0), "floating: no header band, the scene shows at (200,60)");
    int dark = 0, total = 0;                            /* the backing between its edge and NEW GAME */
    for (int y = 20; y < 76; y++)
        for (int x = 465; x < 471; x++) {
            Color c = at(gui, x, y), b = at(scene, x, y);
            total++;
            dark += abs(c.r - (int)(b.r * 0.15f + 0.5f)) <= 2 && abs(c.g - (int)(b.g * 0.15f + 0.5f)) <= 2;
        }
    check(dark == total, "floating: the backing is black at 0.85 over the scene (%d of %d pixels)", dark, total);
    /* half faded: the footer band over the scene at half */
    Color band = kit()->band, f = at(half, 600, 1194), b = at(scene, 600, 1194);
    int r = (band.r + b.r + 1) / 2, gg = (band.g + b.g + 1) / 2;
    check(abs(f.r - r) <= 2 && abs(f.g - gg) <= 2, "TALK_CLEAN at 0.5: the footer band at half over the scene");
    UnloadImageColors(scene);
}

/* The section line in the worst case (a tree slide from the fixture, boards swapped) ends left of
 * NEW GAME and keeps the gold tag. */
static void test_section_line(const Color *p)
{
    int marks = 0, gold = 0;
    for (int y = 8; y < 36; y++)
        for (int x = 465; x < 472; x++) marks += !same_colour(at(p, x, y), kit()->band, 0);
    for (int y = 10; y < 32; y++)
        for (int x = 36; x < 470; x++) {
            Color c = at(p, x, y);
            gold += c.r > 200 && c.g > 160 && c.b < 140;
        }
    check(marks == 0, "the longest section line stops 8 px before NEW GAME (%d marks there)", marks);
    check(gold > 30, "the gold BOARDS SWAPPED tag is drawn (%d gold pixels)", gold);
}

/* The quit card: CONTRACT.md 5.10's words; under systemd a third line in gold. */
static void test_quit(const char *dir)
{
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    TalkGuiFrame f = frame_now();
    f.quit = true;
    unsetenv("INVOCATION_ID");
    Color *plain = shoot(dir, "gui_quit", f, NULL, 0);
    setenv("INVOCATION_ID", "0123456789abcdef0123456789abcdef", 1);
    f = frame_now();
    f.quit = true;
    Color *service = shoot(dir, "gui_quit_service", f, NULL, 0);
    unsetenv("INVOCATION_ID");
    int gold = 0;
    for (int y = 480; y < 540; y++)
        for (int x = 500; x < 1100; x++) {
            Color c = at(service, x, y);
            gold += c.r > 200 && c.g > 160 && c.b < 140 && !same_colour(c, at(plain, x, y), 0);
        }
    check(differing(plain, service) > 0 && gold > 100, "under systemd the quit card has its third line in gold (%d pixels)", gold);
    UnloadImageColors(plain);
    UnloadImageColors(service);
}

/* The loading card: the steps this test itself went through, with their measured seconds; the last
 * one is still to come (seconds < 0). */
static void test_loading(const char *dir, const char *const *steps, const double *seconds, int count)
{
    int done = 0;
    for (int i = 0; i < count; i++) done += seconds[i] >= 0;
    char note[96];
    for (int resume = 0; resume < 2; resume++) {
        if (resume) {                                   /* the words a restart shows, from a saved place */
            fresh_engine(0);
            go("bot_tt");
            timer_at(252, 40, true);
            char text[512];
            talk_save(&engine, 1000, text, sizeof text);
            fresh_engine(0);
            check(talk_restore(&engine, text, 1000 + 0.5, 1800), "a saved place restores");
            snprintf(note, sizeof note, "RESUMING AT SLIDE %d / %d", engine.slide + 1, deck->count);   /* no timer (2026-12-06) */
        }
        Color *p[2];
        for (int k = 0; k < 2; k++) {
            BeginTextureMode(canvas);
            ClearBackground(BLANK);                     /* the card makes the whole picture itself */
            talk_gui_loading(talk_text_or("project_name", "ECE453 / CHESS SYSTEM"), steps, seconds, count, resume ? note : NULL);
            EndTextureMode();
            p[k] = pixels_of(canvas);
        }
        const char *name = resume ? "gui_loading_resume" : "gui_loading";
        size_t clear = 0;
        for (size_t i = 0; i < (size_t)W * H; i++) clear += p[0][i].a != 255;
        check(differing(p[0], p[1]) == 0 && clear == 0, "%s: twice the same, opaque (%zu clear pixels)", name, clear);
        int lit = 0;
        for (int x = 500; x < 1100; x++) lit += same_colour(at(p[0], x, 701), MINT, 0);
        int want = (int)roundf(600.0f * done / count);
        check(abs(lit - want) <= 1, "%s: the bar shows %d of %d steps (%d px lit, %d wanted)", name, done, count, lit, want);
        check(save_png(p[0], dir, name), "%s saved", name);
        UnloadImageColors(p[0]);
        UnloadImageColors(p[1]);
    }
}

/* What a frame of the GUI costs on this Mac's CPU (the calls; the GPU's share is not in it). */
static void test_cost(void)
{
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    TalkGuiFrame f = frame_now();
    double total = 0, worst = 0;
    kit_stats_reset();
    BeginTextureMode(canvas);
    talk_gui_draw(&f);
    talk_gui_cards(&f);
    EndTextureMode();
    KitStats stats = kit_stats();
    for (int i = 0; i < 60; i++) {
        f.now += 1.0 / 70;
        BeginTextureMode(canvas);
        ClearBackground(kit()->bg);
        double start = GetTime();
        talk_gui_draw(&f);
        talk_gui_cards(&f);
        rlDrawRenderBatchActive();
        double ms = (GetTime() - start) * 1000;
        EndTextureMode();
        if (i >= 10) { total += ms; worst = fmax(worst, ms); }
    }
    double load[3] = { 0 };
    getloadavg(load, 3);
    printf("Cost: a page's GUI (header, footer, cards) %.3f ms of CPU on average, %.3f ms at worst over 50 frames "
           "(load average %.2f); %u text calls, %u glyphs through the kit\n", total / 50, worst, load[0], stats.texts, stats.glyphs);
    check(total / 50 < 5.0, "the GUI's calls take under 5 ms a frame on this Mac (ten times the 0.5 ms aim)");
    now = f.now + 10;
}

/* Fonts as main.c loads them (load_font): LAB_FONT_BODY first for the body face. */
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
        if (f.glyphCount > 0) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            printf("Font (%s): %s\n", code ? "code" : "body", paths[i]);
            return f;
        }
    }
    return GetFontDefault();
}

int main(int argc, char **argv)
{
    const char *dir = NULL, *backdrop_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--captures") && i + 1 < argc) dir = argv[++i];
        else if (!strcmp(argv[i], "--backdrop") && i + 1 < argc) backdrop_path = argv[++i];
    }
    /* no settings but the talk's own files: no quality file, the real talk.conf and talk_text.conf */
    setenv("LAB_QUALITY_FILE", "/nonexistent", 1);
    unsetenv("LAB_QUALITY");
    unsetenv("LAB_QUALITY_PRESET");
    unsetenv("LAB_TALK_TEXT");
    unsetenv("LAB_TALK_CONF");
    unsetenv("INVOCATION_ID");
    const char *step_names[12];
    double step_seconds[12];
    int steps = 0;
    double mark = GetTime();
#define STEP(name) do { double t = GetTime(); step_names[steps] = (name); step_seconds[steps++] = t - mark; mark = t; } while (0)

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED);
    InitWindow(32, 32, "Talk GUI test (hidden)");
    if (!IsWindowReady()) { fputs("FAIL: no hidden OpenGL context\n", stderr); return 1; }
    mark = GetTime();
    canvas = LoadRenderTexture(W, H);
    if (!IsRenderTextureValid(canvas)) { fputs("FAIL: no canvas\n", stderr); CloseWindow(); return 1; }
    STEP("Canvas 1600 x 1200");
    talk_text_load(NULL, NULL);
    STEP("Words and settings (config/talk*.conf)");
    Font body = load_font(false), mono = load_font(true);
    STEP("Fonts: body and mono at 48 px");
    talk_kit_init(body, mono);
    STEP("Drawing kit: head face, piece atlas");
    curves_ui_init(body, mono);
    curves_ui_set_button((Rectangle){ 700, 25, 92, 46 }, true);   /* as the loop does every frame */
    talk_gui_init(body, mono);
    STEP("GUI and the COLOR button");
    lab_curves_identity(&straight);
    deck = talk_deck();
    char why[200];
    check(talk_deck_check(deck, why, sizeof why), "the deck is valid: %s", why);
    STEP("Deck: 23 slides checked");
    if (backdrop_path) {          /* as the CRT showed it: the old canvas's colour times its alpha, opaque */
        Image im = LoadImage(backdrop_path);
        check(im.data && im.width == W && im.height == H, "the backdrop %s is a 1600 x 1200 picture", backdrop_path);
        if (im.data) {
            ImageFormat(&im, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
            Color *px = im.data;
            for (int i = 0; i < im.width * im.height; i++) {
                px[i] = (Color){ (unsigned char)((px[i].r * px[i].a + 127) / 255), (unsigned char)((px[i].g * px[i].a + 127) / 255),
                                 (unsigned char)((px[i].b * px[i].a + 127) / 255), 255 };
            }
            backdrop = LoadTextureFromImage(im);
            UnloadImage(im);
        }
    }
    STEP("Scene picture for the floating slides");
    printf("OpenGL: %s; %d slides in the talk\n", rlGetVersion() == RL_OPENGL_33 ? "3.3" : rlGetVersion() == RL_OPENGL_21 ? "2.1" : "other",
           deck->count);

    test_labels();
    test_keys();

    /* ---- the states, each with its buttons' looks ---- */
    if (dir) printf("Pictures:\n");
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    Expect page[] = { { "newgame", IDLE }, { "game", IDLE }, { "color", IDLE }, { "code", IDLE }, { "pcb", IDLE },
                      { "pause", IDLE }, { "back", IDLE }, { "next", IDLE }, { "auto", IDLE } };
    UnloadImageColors(shoot(dir, "gui_page", frame_now(), page, sizeof page / sizeof page[0]));

    fresh_engine(0);
    go("ctrl_board");
    timer_at(182, 33, true);
    Color *floating = shoot(dir, "gui_floating", frame_now(), page, sizeof page / sizeof page[0]);

    fresh_engine(0);
    go("tree_real");
    timer_at(452, 152, true);
    talk_takeover_set(&engine, true);
    talk_pause(&engine, true);
    TalkGuiFrame f = frame_now();
    f.tools_open = (1u << TALK_TOOL_GAME) | (1u << TALK_TOOL_PCB);
    f.mouse = centre_of("code");
    f.mouse_free = false;                               /* the CODE tool owns the pointer over its own button */
    Expect states[] = { { "newgame", IDLE }, { "game", ACTIVE }, { "color", IDLE }, { "code", HOVER }, { "pcb", ACTIVE },
                        { "detail", IDLE }, { "pause", ACTIVE } };
    Color *buttons = shoot(dir, "gui_buttons_states", f, states, sizeof states / sizeof states[0]);
    check_lamp(buttons, "gui_buttons_states", GOLD_FILL, GOLD_LINE);
    UnloadImageColors(buttons);

    curves_ui_set_open(true);                           /* COLOR open: its button active, drawn by curves_ui */
    f = frame_now();
    Expect colour_open[] = { { "color", ACTIVE } };
    UnloadImageColors(shoot(dir, "gui_color_open", f, colour_open, 1));
    curves_ui_set_open(false);

    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    f = frame_now();
    f.game_in_progress = true;
    UnloadImageColors(shoot(dir, "gui_game_dot", f, page, sizeof page / sizeof page[0]));

    /* the 2ND switch, the presenter's override (the user's rule, 2026-12-06): OFF on a slide without a view of
     * its own and on one with a view, ON (gold label, edge and lamp), the pointer on it, and offline either way */
    fresh_engine(0);
    go("engine_vectors");
    timer_at(300, 41, true);
    Color *p = shoot(dir, "gui_second_off", frame_now(), NULL, 0);
    check_lamp(p, "gui_second_off", IDLE_FILL, IDLE_LINE);
    UnloadImageColors(p);
    go("bot_tt");
    timer_at(331, 72, true);
    p = shoot(dir, "gui_second_off_view", frame_now(), NULL, 0);
    check_lamp(p, "gui_second_off_view", IDLE_FILL, IDLE_LINE);
    UnloadImageColors(p);
    f = frame_now();
    f.mouse = centre_of("second");
    p = shoot(dir, "gui_second_hover", f, NULL, 0);
    check_lamp(p, "gui_second_hover", HOVER_FILL, IDLE_LINE);
    UnloadImageColors(p);
    talk_takeover_set(&engine, true);
    Rectangle sw = rect_of("second");
    int mid = (int)(sw.y + sw.height / 2);
    p = shoot(dir, "gui_second_on", frame_now(), NULL, 0);
    check_lamp(p, "gui_second_on", GOLD_FILL, GOLD_LINE);
    check(same_colour(at(p, (int)sw.x, mid), GOLD_LINE, 0), "on: the switch's edge is gold");
    int gold = 0;
    for (int y = (int)sw.y; y < (int)(sw.y + sw.height); y++)
        for (int x = (int)sw.x + 8; x < (int)(sw.x + 150); x++) gold += same_colour(at(p, x, y), GOLD_LINE, 40);
    check(gold > 60, "on: the label is gold (%d pixels)", gold);
    UnloadImageColors(p);
    f = frame_now();
    f.mouse = centre_of("second");
    UnloadImageColors(shoot(dir, "gui_second_on_hover", f, NULL, 0));
    go("engine_speed");
    timer_at(340, 75, true);
    p = shoot(dir, "gui_second_on_no_view", frame_now(), NULL, 0);
    check_lamp(p, "gui_second_on_no_view", GOLD_FILL, GOLD_LINE);
    UnloadImageColors(p);
    talk_set_link(&engine, false);
    Color *offline = shoot(dir, "gui_second_offline_on", frame_now(), NULL, 0);
    check_lamp(offline, "gui_second_offline_on", GOLD_FILL, GOLD_LINE);
    Color edge = at(offline, (int)sw.x, mid);
    check(edge.r > 200 && edge.g < 120, "offline: the switch's edge is the alarm colour (%d,%d,%d)", edge.r, edge.g, edge.b);
    int alarm = 0;
    for (int y = (int)sw.y; y < (int)(sw.y + sw.height); y++)
        for (int x = (int)sw.x + 8; x < (int)(sw.x + 150); x++) alarm += at(offline, x, y).r > 180 && at(offline, x, y).g < 140;
    check(alarm > 60, "offline: the label reads in the alarm colour (%d pixels)", alarm);
    UnloadImageColors(offline);
    talk_takeover_set(&engine, false);
    offline = shoot(dir, "gui_second_offline_off", frame_now(), NULL, 0);
    check_lamp(offline, "gui_second_offline_off", IDLE_FILL, IDLE_LINE);
    UnloadImageColors(offline);

    /* the footer: before the talk, during it, past its budget, at the end, in AUTO */
    fresh_engine(0);
    Expect start[] = { { "back", DISABLED }, { "next", IDLE }, { "auto", IDLE } };
    UnloadImageColors(shoot(dir, "gui_footer_start", frame_now(), start, 3));
    go("rfid_smith");
    timer_at(130, 50, true);
    UnloadImageColors(shoot(dir, "gui_footer_mid", frame_now(), NULL, 0));
    go("bot_ladder");
    timer_at(492, 192, true);
    UnloadImageColors(shoot(dir, "gui_footer_over", frame_now(), NULL, 0));
    go("finale");
    timer_at(492, 0, true);
    Expect end[] = { { "back", IDLE }, { "next", DISABLED } };
    UnloadImageColors(shoot(dir, "gui_footer_finale", frame_now(), end, 2));
    go("bot_tt");
    timer_at(331, 72, false);
    UnloadImageColors(shoot(dir, "gui_footer_stopped", frame_now(), NULL, 0));
    talk_set_auto(&engine, true);
    Expect automatic[] = { { "auto", GILT }, { "back", IDLE }, { "next", IDLE } };
    Color *in_auto = shoot(dir, "gui_footer_auto", frame_now(), automatic, 3);
    check_lamp(in_auto, "gui_footer_auto", IDLE_FILL, IDLE_LINE);   /* AUTO leaves the override as it was: off */
    UnloadImageColors(in_auto);

    test_auto_hint(dir);

    /* hovers: a tick (spine.md 2.9.2's panel), NEXT, a button */
    fresh_engine(0);
    go("bot_deepening");
    timer_at(342, 83, true);
    float tick[TALK_MAX_SLIDES][4];
    talk_strip_layout(deck, tick);
    int tt = slide_index("bot_tt");
    f = frame_now();
    f.mouse = (Vector2){ tick[tt][0] + tick[tt][2] / 2, 1170 };
    UnloadImageColors(shoot(dir, "gui_hover", f, NULL, 0));
    f = frame_now();
    f.mouse = centre_of("next");
    Expect hover_next[] = { { "next", HOVER } };
    UnloadImageColors(shoot(dir, "gui_hover_next", f, hover_next, 1));
    f = frame_now();
    f.mouse = centre_of("pause");
    Expect hover_pause[] = { { "pause", HOVER } };
    UnloadImageColors(shoot(dir, "gui_hover_pause", f, hover_pause, 1));
    f.mouse_free = false;                               /* a tool owns the pointer: no hover on the talk's own */
    Expect no_hover[] = { { "pause", IDLE } };
    UnloadImageColors(shoot(dir, "gui_hover_owned", f, no_hover, 1));

    /* the cards */
    f = frame_now();
    f.help = true;
    UnloadImageColors(shoot(dir, "gui_help", f, NULL, 0));
    test_quit(dir);
    fresh_engine(0);
    go("bot_tt");
    timer_at(331, 72, true);
    f = frame_now();
    f.link_note = "LINK ERROR / 3 STATE messages too large to send (LINK_STATE_MAX_BYTES)";
    UnloadImageColors(shoot(dir, "gui_link_note", f, NULL, 0));

    /* TALK_CLEAN half way faded, on the title over the SYSTEM picture */
    fresh_engine(0);
    f = frame_now();
    f.alpha = 0.5f;
    Color *half = shoot(dir, "gui_clean_half", f, NULL, 0);
    test_floating(floating, half);
    UnloadImageColors(half);
    UnloadImageColors(floating);

    /* the longest section line: a tree slide from the fixture with the boards swapped */
    fresh_engine(0);
    go("tree_real");
    timer_at(452, 152, true);
    f = frame_now();
    f.fixture = true;
    f.boards_swapped = true;
    Color *longest = shoot(dir, "gui_section_tags", f, NULL, 0);
    test_section_line(longest);
    UnloadImageColors(longest);

    test_confirm(dir);
    test_motion(dir);
    STEP("The states of the GUI");
    step_names[steps] = "The loading card";
    step_seconds[steps++] = -1;
    test_loading(dir, step_names, step_seconds, steps);
    test_cost();

    if (backdrop.id) UnloadTexture(backdrop);
    UnloadRenderTexture(canvas);
    CloseWindow();
    printf("%s: %d states drawn, %d checks, %d failed\n", failures ? "TALK GUI FAILED" : "TALK GUI OK", state_count, checks, failures);
    return failures ? 1 : 0;
}

/*
 * talk_controls_test.c - make check_talk_controls: what every key and every click on the main CRT
 * means, and where every element of the talk's GUI is (visual_lab/talk/talk_controls.c), against the
 * real deck and the slide engine, without a window. raylib.h is read for its key numbers only, so a
 * key is pressed here by the same number talk_gui_read uses; nothing of raylib is linked.
 *
 * Keys: each key of CONTRACT.md 5.4's table gives its command; every other of the 512 gives none,
 * alone, with Shift and with Ctrl; the eight navigation keys give none while SOURCE CODE or PCB is
 * open; no key counts while a box is typed in; only Enter while the quit question is up. Clicks:
 * every rectangle has the contract's numbers (typed again here from CONTRACT.md 5.4 and spine.md
 * 2.9.2); every pixel of the 1600 x 1200 canvas gives the command of the element under it and
 * nothing elsewhere; disabled elements, a faded GUI and the quit question give none; AUTO starts
 * only with Shift+click; the 2ND switch is the presenter's override (the user's rule of 2026-12-06):
 * a click anywhere on it toggles it, like T, with the link down, in AUTO and on any slide. The talk
 * timer has no place since the team's feedback of 2026-12-06: no "timer" name, nothing where it was
 * but the wider strip. The strip: 23 ticks (26 with every row) inside {108,1132,1272,62}, at least
 * 12 px, widths in proportion to planned seconds, 2 and 8 px gaps on whole pixels, hit columns that
 * never overlap; and odd decks that still fit. Last, what a call costs.
 */
#include "raylib.h"                         /* KEY_* only */
#include "visual_lab/talk/talk_controls.h"
#include "visual_lab/talk/talk_text.h"
#include "visual_lab/talk/talk_tool.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static const TalkDeck *deck;   /* the talk: 23 slides */
static TalkEngine engine;

static const char *kind_name(TalkCommandKind kind)
{
    static const char *const names[] = { "NONE", "NEXT", "PREV", "GOTO", "SECTION", "SECTION_STEP", "RESTART", "PAUSE",
        "TAKEOVER", "TAKEOVER_SET", "NEW_GAME", "TOOL", "AUTO", "TIMER", "TIMER_RESET", "HELP", "QUIT_ASK", "QUIT_YES" };
    return (unsigned)kind <= TALK_CMD_QUIT_YES ? names[kind] : "?";
}

static TalkCommand cmd(TalkCommandKind kind, int arg)
{
    return (TalkCommand){ kind, arg };
}

static bool same(TalkCommand a, TalkCommand b)
{
    return a.kind == b.kind && a.arg == b.arg;
}

/* A state with nothing open and the GUI at full strength. */
static TalkControlState plain(void)
{
    return (TalkControlState){ .engine = &engine, .gui_alpha = 1 };
}

static TalkCommand key(int k, bool shift, bool ctrl, const TalkControlState *s)
{
    TalkInput in;
    memset(&in, 0, sizeof in);
    if (k >= 0 && k < 512) in.pressed[k] = true;
    in.shift = shift;
    in.ctrl = ctrl;
    in.x = in.y = -1000;            /* the parked pointer */
    return talk_controls_command(&in, s);
}

static TalkCommand click(float x, float y, bool shift, const TalkControlState *s)
{
    TalkInput in;
    memset(&in, 0, sizeof in);
    in.click = true;
    in.shift = shift;
    in.x = x;
    in.y = y;
    return talk_controls_command(&in, s);
}

/* The slide engine as the controls read it: a slide, the link, AUTO, the take-over, the timer. */
static void at_slide(int slide)
{
    talk_goto(&engine, slide);
    engine.link_up = true;
    engine.automatic = false;
    engine.second_slide = false;
    engine.timer_running = false;
    engine.user_paused = false;
    engine.play = TALK_RUN;
}

/* ---- the rectangles: CONTRACT.md 5.4 (the header) and spine.md 2.9.2 (the footer), typed again ---- */

typedef struct { const char *name; float x, y, w, h; } Rect;

static const Rect contract[] = {
    { "newgame", 472, 25, 132, 46 }, { "game", 612, 25, 80, 46 }, { "color", 700, 25, 92, 46 },
    { "code", 808, 25, 152, 46 }, { "pcb", 968, 25, 72, 46 }, { "detail", 1048, 25, 100, 46 },
    { "second", 1160, 25, 284, 46 }, { "player", 1212, 29, 112, 38 }, { "slide", 1328, 29, 112, 38 },
    { "pause", 1456, 25, 108, 46 },
    /* the footer without the talk timer (2026-12-06): the strip takes its room, NEXT, the counter and AUTO
     * move right as one group, the counter ending at the footer's right margin, x 1576 */
    { "back", 24, 1136, 72, 54 }, { "strip", 108, 1132, 1272, 62 }, { "next", 1392, 1136, 72, 54 },
    { "counter", 1476, 1132, 100, 34 }, { "auto", 1480, 1170, 92, 24 },
    { "header", 0, 0, 1600, 96 }, { "footer", 0, 1126, 1600, 74 }, { "backing", 464, 17, 1108, 62 },
    { "help", 300, 220, 1000, 692 },
};
enum { CONTRACT_COUNT = sizeof contract / sizeof contract[0] };

static const Rect *rect_of(const char *name)
{
    for (int i = 0; i < CONTRACT_COUNT; i++)
        if (!strcmp(contract[i].name, name)) return &contract[i];
    return NULL;
}

static bool in_rect(const Rect *r, float x, float y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static bool overlap(const Rect *a, const Rect *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

static void test_rects(void)
{
    for (int i = 0; i < CONTRACT_COUNT; i++) {
        const Rect *c = &contract[i];
        float r[4] = { -1, -1, -1, -1 }, q[4];
        bool found = talk_controls_rect(deck, c->name, r);
        CHECK(found && r[0] == c->x && r[1] == c->y && r[2] == c->w && r[3] == c->h,
              "%s is {%g,%g,%g,%g}: got %s {%g,%g,%g,%g}", c->name, c->x, c->y, c->w, c->h, found ? "" : "nothing", r[0], r[1], r[2], r[3]);
        CHECK(talk_controls_rect(NULL, c->name, q) && !memcmp(q, r, sizeof q), "%s needs no deck", c->name);
    }
    static const char *const unknown[] = { "nothing", "", "NEWGAME", "next ", "tick", "tick:", "tick:nothing", "tick:rfid_reply",
                                           "timer", "tick:sys_two_mcus", "tick:rfid_bode" };
    for (int i = 0; i < (int)(sizeof unknown / sizeof unknown[0]); i++) {
        float r[4] = { 7, 7, 7, 7 };
        CHECK(!talk_controls_rect(deck, unknown[i], r) && !r[0] && !r[1] && !r[2] && !r[3], "'%s' is not a name: false and zeros", unknown[i]);
    }
    float r[4] = { 7, 7, 7, 7 };
    CHECK(!talk_controls_rect(deck, NULL, r) && !r[0] && !r[3], "no name: false and zeros");
    CHECK(!talk_controls_rect(NULL, "tick:bot_tt", r), "a tick needs the deck");
    CHECK(talk_controls_rect(deck, "next", NULL) && !talk_controls_rect(deck, "nothing", NULL), "no rectangle asked: only the answer");
    CHECK(talk_controls_rect(talk_deck_all(), "tick:rfid_reply", r), "rfid_reply has a tick in the deck of every row");

    /* the reasons behind the numbers (CONTRACT.md 5.4, spine.md 2.9) */
    static const char *const header[] = { "newgame", "game", "color", "code", "pcb", "detail", "second", "player", "slide", "pause" };
    static const char *const footer[] = { "back", "strip", "next", "counter", "auto" };
    const Rect *backing = rect_of("backing"), *head = rect_of("header"), *foot = rect_of("footer");
    for (int i = 0; i < 10; i++) {
        const Rect *b = rect_of(header[i]);
        CHECK(b->x >= backing->x && b->x + b->w <= backing->x + backing->w && b->y >= backing->y && b->y + b->h <= backing->y + backing->h,
              "%s sits on the floating backing", header[i]);
        CHECK(b->y >= head->y && b->y + b->h <= head->y + head->h, "%s is inside the header", header[i]);
    }
    for (int i = 0; i < 5; i++) {
        const Rect *b = rect_of(footer[i]);
        CHECK(b->y >= foot->y && b->y + b->h <= foot->y + foot->h && b->x >= 0 && b->x + b->w <= 1600, "%s is inside the footer", footer[i]);
    }
    const Rect *color = rect_of("color"), *second = rect_of("second"), *player = rect_of("player"), *slide = rect_of("slide");
    const Rect *back = rect_of("back"), *strip = rect_of("strip"), *next = rect_of("next"), *aut = rect_of("auto");
    const Rect *counter = rect_of("counter"), *help = rect_of("help");
    CHECK(color->x + color->w <= 800, "COLOR ends left of the COLOR window at x 800 (curves_ui.c:54)");
    CHECK(in_rect(second, player->x, player->y) && in_rect(second, slide->x + slide->w - 1, slide->y + slide->h - 1),
          "PLAYER and SLIDE are inside the 2ND switch");
    CHECK(player->x - second->x == 52, "the 2ND label has 52 px left of PLAYER");
    CHECK(aut->x - (next->x + next->w) == 16, "AUTO sits 16 px from NEXT");
    CHECK(strip->x - (back->x + back->w) == 12 && next->x - (strip->x + strip->w) == 12, "the strip is 12 px from BACK and NEXT");
    CHECK(counter->y + counter->h <= aut->y, "the counter sits above AUTO");
    CHECK(counter->x - next->x == 84 && aut->x + aut->w <= counter->x + counter->w, "the counter and AUTO sit right of NEXT, as one group");
    CHECK(back->x == 1600 - (counter->x + counter->w), "the footer's margins are equal (24 px): the counter ends at x 1576");
    CHECK(help->y >= head->h && help->y + help->h <= foot->y, "the help card is between the header and the footer");
    /* no two elements a click can reach overlap (PLAYER and SLIDE are inside the switch on purpose) */
    static const char *const clickable[] = { "newgame", "game", "color", "code", "pcb", "detail", "player", "slide", "pause",
                                             "back", "strip", "next", "counter", "auto" };
    int overlaps = 0;
    for (int i = 0; i < 14; i++)
        for (int j = i + 1; j < 14; j++)
            if (overlap(rect_of(clickable[i]), rect_of(clickable[j]))) { overlaps++; printf("  %s overlaps %s\n", clickable[i], clickable[j]); }
    CHECK(overlaps == 0, "no two elements overlap: %d do", overlaps);
}

/* ---- keys ---- */

typedef struct { int key; TalkCommandKind kind; int arg; const char *name; } KeyRow;

/* CONTRACT.md 5.4's key table, on a slide in the middle of the talk (End: the last of 23). */
static const KeyRow key_table[] = {
    { KEY_SPACE, TALK_CMD_NEXT, 0, "Space" }, { KEY_RIGHT, TALK_CMD_NEXT, 0, "Right" }, { KEY_PAGE_DOWN, TALK_CMD_NEXT, 0, "PageDown" },
    { KEY_LEFT, TALK_CMD_PREV, 0, "Left" }, { KEY_PAGE_UP, TALK_CMD_PREV, 0, "PageUp" },
    { KEY_HOME, TALK_CMD_GOTO, 0, "Home" }, { KEY_END, TALK_CMD_GOTO, 22, "End" },
    { KEY_TAB, TALK_CMD_SECTION_STEP, 1, "Tab" },
    { KEY_ZERO, TALK_CMD_SECTION, 0, "0" }, { KEY_ONE, TALK_CMD_SECTION, 1, "1" }, { KEY_TWO, TALK_CMD_SECTION, 2, "2" },
    { KEY_THREE, TALK_CMD_SECTION, 3, "3" }, { KEY_FOUR, TALK_CMD_SECTION, 4, "4" }, { KEY_FIVE, TALK_CMD_SECTION, 5, "5" },
    { KEY_SIX, TALK_CMD_SECTION, 6, "6" },
    { KEY_T, TALK_CMD_TAKEOVER, 0, "T" }, { KEY_P, TALK_CMD_PAUSE, 1, "P" }, { KEY_R, TALK_CMD_RESTART, 0, "R" },
    { KEY_C, TALK_CMD_TOOL, TALK_TOOL_CODE, "C" }, { KEY_B, TALK_CMD_TOOL, TALK_TOOL_PCB, "B" },
    { KEY_G, TALK_CMD_TOOL, TALK_TOOL_GAME, "G" }, { KEY_H, TALK_CMD_HELP, 0, "H" },
};
enum { KEY_ROWS = sizeof key_table / sizeof key_table[0] };

static const int navigation[8] = { KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_PAGE_UP, KEY_PAGE_DOWN, KEY_HOME, KEY_END };

static const KeyRow *table_row(int k)
{
    for (int i = 0; i < KEY_ROWS; i++)
        if (key_table[i].key == k) return &key_table[i];
    return NULL;
}

static bool is_navigation(int k)
{
    for (int i = 0; i < 8; i++)
        if (navigation[i] == k) return true;
    return false;
}

static void test_keys(void)
{
    at_slide(5);
    TalkControlState s = plain();
    for (int i = 0; i < KEY_ROWS; i++) {
        const KeyRow *row = &key_table[i];
        TalkCommand c = key(row->key, false, false, &s), shifted = key(row->key, true, false, &s), ctrl = key(row->key, false, true, &s);
        CHECK(same(c, cmd(row->kind, row->arg)), "%s gives %s %d: got %s %d", row->name, kind_name(row->kind), row->arg, kind_name(c.kind), c.arg);
        int arg = row->key == KEY_TAB ? -1 : row->arg;
        CHECK(same(shifted, cmd(row->kind, arg)), "Shift+%s gives %s %d: got %s %d", row->name, kind_name(row->kind), arg, kind_name(shifted.kind), shifted.arg);
        CHECK(ctrl.kind == TALK_CMD_NONE, "Ctrl+%s gives nothing: got %s", row->name, kind_name(ctrl.kind));
    }
    /* every key of raylib's 512 outside the table: nothing, alone, with Shift, with Ctrl (but Ctrl+Q) */
    int wrong[3] = { 0 }, first[3] = { -1, -1, -1 };
    for (int k = 0; k < 512; k++) {
        if (table_row(k)) continue;
        TalkCommand c[3] = { key(k, false, false, &s), key(k, true, false, &s), key(k, false, true, &s) };
        for (int m = 0; m < 3; m++) {
            bool ok = m == 2 && k == KEY_Q ? same(c[m], cmd(TALK_CMD_QUIT_ASK, 0)) : c[m].kind == TALK_CMD_NONE;
            if (!ok && !wrong[m]++) first[m] = k;
        }
    }
    CHECK(!wrong[0], "every key outside the table gives nothing: %d do not (first %d)", wrong[0], first[0]);
    CHECK(!wrong[1], "every key outside the table gives nothing with Shift: %d do not (first %d)", wrong[1], first[1]);
    CHECK(!wrong[2], "every Ctrl key but Q gives nothing: %d do not (first %d)", wrong[2], first[2]);
    CHECK(same(key(KEY_Q, false, true, &s), cmd(TALK_CMD_QUIT_ASK, 0)) && key(KEY_Q, false, false, &s).kind == TALK_CMD_NONE,
          "Ctrl+Q asks to quit; Q alone is nothing");
    CHECK(key(KEY_ENTER, false, false, &s).kind == TALK_CMD_NONE, "Enter is not GO in talk mode, and not a quit without the question");
    CHECK(key(KEY_ESCAPE, false, false, &s).kind == TALK_CMD_NONE && key(KEY_ESCAPE, true, true, &s).kind == TALK_CMD_NONE,
          "Esc is never a command here: the loop closes the top thing with it, and it never quits");
    static const int old_show[] = { KEY_X, KEY_E, KEY_W, KEY_A, KEY_S, KEY_D, KEY_F, KEY_Q, KEY_UP, KEY_DOWN, KEY_SEVEN,
                                    KEY_EIGHT, KEY_NINE, KEY_KP_ENTER, KEY_KP_1, KEY_F5 };
    int old = 0;
    for (int i = 0; i < (int)(sizeof old_show / sizeof old_show[0]); i++) old += key(old_show[i], false, false, &s).kind != TALK_CMD_NONE;
    CHECK(!old, "the old show's keys (X, E, W A S D Q F, Up, Down) and 7 8 9 are off: %d act", old);
    CHECK(key(-1, false, false, &s).kind == TALK_CMD_NONE, "no key, no click: nothing");

    /* End goes to the last slide of the deck that is up; P resumes a paused slide */
    TalkEngine every;
    talk_engine_init(&every, talk_deck_all(), 0);
    TalkControlState s_every = { .engine = &every, .gui_alpha = 1 };
    CHECK(same(key(KEY_END, false, false, &s_every), cmd(TALK_CMD_GOTO, 25)), "End in the deck of every row: slide 26");
    engine.user_paused = true;
    engine.play = TALK_PAUSED;
    CHECK(same(key(KEY_P, false, false, &s), cmd(TALK_CMD_PAUSE, 0)), "P on a paused slide resumes it");
    at_slide(5);

    /* keys act in AUTO, on a faded GUI and under the help card (H closes it) */
    engine.automatic = true;
    CHECK(same(key(KEY_SPACE, false, false, &s), cmd(TALK_CMD_NEXT, 0)) && same(key(KEY_T, false, false, &s), cmd(TALK_CMD_TAKEOVER, 0)),
          "keys act in AUTO");
    engine.automatic = false;
    TalkControlState faded = plain();
    faded.gui_alpha = 0;
    CHECK(same(key(KEY_RIGHT, false, false, &faded), cmd(TALK_CMD_NEXT, 0)), "keys always work, the GUI faded or not");
    TalkControlState help = plain();
    help.help_card = true;
    CHECK(same(key(KEY_H, false, false, &help), cmd(TALK_CMD_HELP, 0)) && same(key(KEY_SPACE, false, false, &help), cmd(TALK_CMD_NEXT, 0)),
          "under the help card H closes it and Space still goes on");
}

static void test_key_states(void)
{
    at_slide(5);
    /* SOURCE CODE or PCB open: the eight navigation keys are the window's; Space and the letters still act */
    for (int w = 0; w < 2; w++) {
        TalkControlState s = plain();
        if (w) s.pcb_open = true;
        else s.code_open = true;
        const char *window = w ? "PCB" : "SOURCE CODE";
        int nav = 0, others = 0;
        for (int i = 0; i < 8; i++)
            nav += key(navigation[i], false, false, &s).kind != TALK_CMD_NONE || key(navigation[i], true, false, &s).kind != TALK_CMD_NONE;
        CHECK(!nav, "%s open: the eight navigation keys give nothing (%d do)", window, nav);
        for (int i = 0; i < KEY_ROWS; i++)
            if (!is_navigation(key_table[i].key) && !same(key(key_table[i].key, false, false, &s), cmd(key_table[i].kind, key_table[i].arg))) others++;
        CHECK(!others, "%s open: Space, Tab, the digits and the letters still act (%d do not)", window, others);
        CHECK(same(key(KEY_SPACE, false, false, &s), cmd(TALK_CMD_NEXT, 0)), "%s open: Space still goes on", window);
        CHECK(same(key(KEY_Q, false, true, &s), cmd(TALK_CMD_QUIT_ASK, 0)), "%s open: Ctrl+Q still asks", window);
        const Rect *back = rect_of("back"), *next = rect_of("next");
        CHECK(same(click(back->x + 36, back->y + 27, false, &s), cmd(TALK_CMD_PREV, 0)) &&
              same(click(next->x + 36, next->y + 27, false, &s), cmd(TALK_CMD_NEXT, 0)), "%s open: BACK and NEXT stay clickable", window);
    }

    /* a box has the keyboard (COLOR's number, SOURCE CODE's FIND): no key, with any modifier, even under the quit card */
    TalkControlState typing = plain();
    typing.typing = true;
    int typed = 0;
    for (int k = 0; k < 512; k++)
        typed += key(k, false, false, &typing).kind != TALK_CMD_NONE || key(k, true, false, &typing).kind != TALK_CMD_NONE ||
                 key(k, false, true, &typing).kind != TALK_CMD_NONE;
    CHECK(!typed, "typing: no key is a command (%d are)", typed);
    typing.quit_card = true;
    CHECK(key(KEY_ENTER, false, false, &typing).kind == TALK_CMD_NONE, "typing under the quit card: Enter is the box's, not a quit");
    typing.quit_card = false;
    const Rect *next = rect_of("next");
    CHECK(same(click(next->x + 36, next->y + 27, false, &typing), cmd(TALK_CMD_NEXT, 0)), "typing: a click on NEXT still acts");

    /* the quit question: Enter quits (Esc is the loop's: it closes the question); nothing else counts */
    TalkControlState quit = plain();
    quit.quit_card = true;
    CHECK(same(key(KEY_ENTER, false, false, &quit), cmd(TALK_CMD_QUIT_YES, 0)), "the quit question: Enter quits");
    CHECK(same(key(KEY_ENTER, false, true, &quit), cmd(TALK_CMD_QUIT_YES, 0)), "the quit question: Ctrl still held, Enter quits");
    int answered = 0;
    for (int k = 0; k < 512; k++)
        if (k != KEY_ENTER)
            answered += key(k, false, false, &quit).kind != TALK_CMD_NONE || key(k, true, false, &quit).kind != TALK_CMD_NONE ||
                        key(k, false, true, &quit).kind != TALK_CMD_NONE;
    CHECK(!answered, "the quit question: no other key acts (%d do)", answered);
    int clicked = 0;
    for (int i = 0; i < CONTRACT_COUNT; i++)
        clicked += click(contract[i].x + contract[i].w / 2, contract[i].y + contract[i].h / 2, false, &quit).kind != TALK_CMD_NONE;
    CHECK(!clicked, "the quit question: no click acts (%d do)", clicked);

    /* nothing to act on */
    TalkInput in;
    memset(&in, 0, sizeof in);
    in.pressed[KEY_SPACE] = true;
    TalkControlState s = plain(), no_engine = plain(), no_deck = plain();
    no_engine.engine = NULL;
    TalkEngine empty;
    memset(&empty, 0, sizeof empty);
    no_deck.engine = &empty;
    CHECK(talk_controls_command(NULL, &s).kind == TALK_CMD_NONE && talk_controls_command(&in, NULL).kind == TALK_CMD_NONE &&
          talk_controls_command(&in, &no_engine).kind == TALK_CMD_NONE && talk_controls_command(&in, &no_deck).kind == TALK_CMD_NONE,
          "no input, no state, no engine or no deck: nothing");
    TalkDeck none = { .slide = deck->slide, .count = 0 };
    empty.deck = &none;
    CHECK(talk_controls_command(&in, &no_deck).kind == TALK_CMD_NONE, "an empty deck: nothing");
}

/* ---- clicks ---- */

/* What a click on an element gives, as the contract words it, with the engine as it is. */
static TalkCommand expected_click(const char *name, const TalkControlState *s, bool shift)
{
    const TalkEngine *e = s->engine;
    if (!strcmp(name, "newgame")) return cmd(TALK_CMD_NEW_GAME, 0);
    if (!strcmp(name, "game")) return cmd(TALK_CMD_TOOL, TALK_TOOL_GAME);
    if (!strcmp(name, "color")) return cmd(TALK_CMD_TOOL, TALK_TOOL_COLOR);
    if (!strcmp(name, "code")) return cmd(TALK_CMD_TOOL, TALK_TOOL_CODE);
    if (!strcmp(name, "pcb")) return cmd(TALK_CMD_TOOL, TALK_TOOL_PCB);
    if (!strcmp(name, "detail")) return s->tree_slide ? cmd(TALK_CMD_TOOL, TALK_TOOL_DETAIL) : cmd(TALK_CMD_NONE, 0);
    if (!strcmp(name, "second") || !strcmp(name, "player") || !strcmp(name, "slide"))   /* the override's switch, all of it */
        return talk_takeover_available(e) ? cmd(TALK_CMD_TAKEOVER, 0) : cmd(TALK_CMD_NONE, 0);
    if (!strcmp(name, "pause")) return e->play == TALK_HELD ? cmd(TALK_CMD_RESTART, 0) : cmd(TALK_CMD_PAUSE, e->user_paused ? 0 : 1);
    if (!strcmp(name, "back")) return e->slide > 0 || e->step > 0 || e->automatic ? cmd(TALK_CMD_PREV, 0) : cmd(TALK_CMD_NONE, 0);
    if (!strcmp(name, "next"))
        return e->slide < e->deck->count - 1 || e->step < talk_step_count(e) - 1 || e->automatic ? cmd(TALK_CMD_NEXT, 0) : cmd(TALK_CMD_NONE, 0);
    if (!strcmp(name, "auto")) return e->automatic ? cmd(TALK_CMD_AUTO, 0) : shift ? cmd(TALK_CMD_AUTO, 1) : cmd(TALK_CMD_NONE, 0);
    return cmd(TALK_CMD_NONE, 0);   /* the counter, the bands */
}

static const char *const buttons[] = { "newgame", "game", "color", "code", "pcb", "detail", "second", "pause",
                                       "back", "next", "counter", "auto" };
enum { BUTTONS = sizeof buttons / sizeof buttons[0] };

/* The command under one point of the canvas, from the contract's table and the strip's layout. */
typedef struct { const Rect *rect[BUTTONS], *strip; TalkCommand want[BUTTONS]; float tick[TALK_MAX_SLIDES][4]; int ticks; } Oracle;

static void oracle_make(Oracle *o, const TalkControlState *s, bool shift)
{
    for (int i = 0; i < BUTTONS; i++) {
        o->rect[i] = rect_of(buttons[i]);
        o->want[i] = expected_click(buttons[i], s, shift);
    }
    o->strip = rect_of("strip");
    o->ticks = talk_strip_layout(s->engine->deck, o->tick);
}

static TalkCommand oracle(const Oracle *o, float x, float y)
{
    for (int i = 0; i < BUTTONS; i++)
        if (in_rect(o->rect[i], x, y)) return o->want[i];
    if (in_rect(o->strip, x, y))
        for (int i = 0; i < o->ticks; i++)
            if (x >= o->tick[i][0] && x < o->tick[i][0] + o->tick[i][2]) return cmd(TALK_CMD_GOTO, i);
    return cmd(TALK_CMD_NONE, 0);
}

/* Every pixel of the canvas, clicked at its centre: the element's command under it, nothing elsewhere. */
static void scan_canvas(const TalkControlState *s, bool shift, const char *what)
{
    Oracle o;
    oracle_make(&o, s, shift);
    int wrong = 0, acting = 0, fx = -1, fy = -1;
    for (int y = 0; y < 1200; y++)
        for (int x = 0; x < 1600; x++) {
            TalkCommand got = click(x + 0.5f, y + 0.5f, shift, s), want = oracle(&o, x + 0.5f, y + 0.5f);
            acting += got.kind != TALK_CMD_NONE;
            if (!same(got, want) && !wrong++) { fx = x; fy = y; }
        }
    CHECK(!wrong, "%s: every pixel of the canvas gives the command under it: %d do not (first at %d,%d)", what, wrong, fx, fy);
    printf("  %s: %d of 1,920,000 pixels act\n", what, acting);
}

/* Every pixel of one element gives want; the ring of pixels just around it does not. Edges are half open. */
static void scan_element(const char *name, const TalkControlState *s, bool shift, TalkCommand want)
{
    const Rect *r = rect_of(name);
    int bad_in = 0, bad_ring = 0, n_in = 0, n_ring = 0;
    for (int y = (int)r->y - 1; y <= (int)(r->y + r->h); y++)
        for (int x = (int)r->x - 1; x <= (int)(r->x + r->w); x++) {
            bool in = in_rect(r, x + 0.5f, y + 0.5f);
            bool match = same(click(x + 0.5f, y + 0.5f, shift, s), want);
            if (in) { n_in++; bad_in += !match; }
            else { n_ring++; bad_ring += match && want.kind != TALK_CMD_NONE; }
        }
    CHECK(!bad_in, "every pixel of %s gives %s %d: %d of %d do not", name, kind_name(want.kind), want.arg, bad_in, n_in);
    CHECK(!bad_ring, "no pixel around %s gives %s: %d of %d do", name, kind_name(want.kind), bad_ring, n_ring);
    /* the exact edges: x and y themselves are in, x + w and y + h are out */
    TalkCommand corner = click(r->x, r->y, shift, s), right = click(r->x + r->w, r->y + 1, shift, s), below = click(r->x + 1, r->y + r->h, shift, s);
    TalkCommand last = click(r->x + r->w - 0.01f, r->y + r->h - 0.01f, shift, s);
    CHECK(same(corner, want) && same(last, want) && (want.kind == TALK_CMD_NONE || (!same(right, want) && !same(below, want))),
          "%s's edges: {x,y} in, {x+w,y+h} out", name);
}

static void test_clicks(void)
{
    /* rfid_field, the link up, the timer stopped, a tree slide as far as DETAIL is concerned */
    at_slide(5);
    TalkControlState s = plain();
    s.tree_slide = true;
    bool available = talk_takeover_available(&engine);
    if (!available)
        printf("  note: talk_takeover_available() says no with the link up on a slide with a companion: the engine is the\n"
               "        foundation's stub (lane slides), so SLIDE is checked as disabled here; its other side once it is real\n");
    scan_canvas(&s, false, "a click");
    scan_canvas(&s, true, "a Shift+click");
    for (int i = 0; i < BUTTONS; i++) {
        scan_element(buttons[i], &s, false, expected_click(buttons[i], &s, false));
        scan_element(buttons[i], &s, true, expected_click(buttons[i], &s, true));
    }
    /* the centre of every name, as the script's click @NAME clicks it: the element under it */
    Oracle o;
    oracle_make(&o, &s, false);
    for (int i = 0; i < CONTRACT_COUNT; i++) {
        const Rect *r = &contract[i];
        TalkCommand got = click(r->x + r->w / 2, r->y + r->h / 2, false, &s), want = oracle(&o, r->x + r->w / 2, r->y + r->h / 2);
        CHECK(same(got, want), "click @%s: %s %d, %s %d expected", r->name, kind_name(got.kind), got.arg, kind_name(want.kind), want.arg);
    }
    CHECK(same(click(1302, 48, false, &s), cmd(TALK_CMD_TAKEOVER, 0)), "click @second toggles the override");
    CHECK(click(800, 580, false, &s).kind == TALK_CMD_NONE, "click @help: the card is over the page, not a button");
    for (int i = 0; i < deck->count; i++) {
        char name[40];
        float r[4];
        snprintf(name, sizeof name, "tick:%s", deck->slide[i].id);
        CHECK(talk_controls_rect(deck, name, r) && same(click(r[0] + r[2] / 2, r[1] + r[3] / 2, false, &s), cmd(TALK_CMD_GOTO, i)),
              "click @%s goes to slide %d", name, i + 1);
    }
    CHECK(same(click(rect_of("game")->x + 4, 40, false, &s), cmd(TALK_CMD_TOOL, TALK_TOOL_GAME)) &&
          same(click(rect_of("color")->x + 4, 40, false, &s), cmd(TALK_CMD_TOOL, TALK_TOOL_COLOR)) &&
          same(click(rect_of("detail")->x + 4, 40, false, &s), cmd(TALK_CMD_TOOL, TALK_TOOL_DETAIL)),
          "the tool numbers are talk_tool.h's");

    /* the 2ND switch: every pixel of it, its label and frame too, toggles the override */
    const Rect *second = rect_of("second");
    int toggles = 0, pixels = 0;
    for (int y = (int)second->y; y < (int)(second->y + second->h); y++)
        for (int x = (int)second->x; x < (int)(second->x + second->w); x++, pixels++)
            toggles += same(click(x + 0.5f, y + 0.5f, false, &s), cmd(TALK_CMD_TAKEOVER, 0));
    CHECK(toggles == pixels, "every pixel of the 2ND switch toggles the override (%d of %d do)", toggles, pixels);

    /* disabled elements give nothing: BACK on the first slide, NEXT on the last (AUTO wraps: then they act) */
    at_slide(0);
    CHECK(click(60, 1163, false, &s).kind == TALK_CMD_NONE, "BACK on the first slide: nothing");
    engine.automatic = true;
    CHECK(same(click(60, 1163, false, &s), cmd(TALK_CMD_PREV, 0)), "BACK on the first slide in AUTO: it wraps");
    at_slide(deck->count - 1);
    scan_element("next", &s, false, cmd(TALK_CMD_NONE, 0));
    CHECK(click(1428, 1163, false, &s).kind == TALK_CMD_NONE, "NEXT on the last slide: nothing");
    engine.automatic = true;
    CHECK(same(click(1428, 1163, false, &s), cmd(TALK_CMD_NEXT, 0)), "NEXT on the last slide in AUTO: it wraps");
    at_slide(5);
    TalkControlState off_tree = plain();
    scan_element("detail", &off_tree, false, cmd(TALK_CMD_NONE, 0));
    /* the override's switch acts everywhere, as T does: the link down, a slide with no view, AUTO, on or off */
    engine.link_up = false;
    scan_element("second", &s, false, cmd(TALK_CMD_TAKEOVER, 0));
    CHECK(talk_takeover_available(&engine), "the link down: the override still toggles");
    at_slide(talk_deck_find(deck, "engine_speed"));
    CHECK(same(click(1384, 48, false, &s), cmd(TALK_CMD_TAKEOVER, 0)) && same(click(1268, 48, false, &s), cmd(TALK_CMD_TAKEOVER, 0)),
          "a slide with no view of its own: the switch toggles (the presentation card)");
    at_slide(talk_deck_find(deck, "bot_tt"));
    engine.second_slide = true;
    CHECK(same(click(1384, 48, false, &s), cmd(TALK_CMD_TAKEOVER, 0)), "on: a click turns it off");
    engine.second_slide = false;
    engine.automatic = true;
    CHECK(same(click(1200, 48, false, &s), cmd(TALK_CMD_TAKEOVER, 0)), "AUTO: the switch still toggles");

    /* PAUSE: pause, resume, and REPLAY on a held slide */
    at_slide(5);
    CHECK(same(click(1510, 48, false, &s), cmd(TALK_CMD_PAUSE, 1)), "PAUSE pauses a running slide");
    engine.user_paused = true;
    engine.play = TALK_PAUSED;
    CHECK(same(click(1510, 48, false, &s), cmd(TALK_CMD_PAUSE, 0)), "RESUME resumes it");
    engine.user_paused = false;
    engine.play = TALK_HELD;
    CHECK(same(click(1510, 48, false, &s), cmd(TALK_CMD_RESTART, 0)), "REPLAY restarts a held slide");
    engine.play = TALK_WARMING;
    CHECK(same(click(1510, 48, false, &s), cmd(TALK_CMD_PAUSE, 1)), "PAUSE while the slide warms up");

    /* AUTO: a plain click while off gives nothing, Shift+click starts it, any click while on stops it */
    at_slide(5);
    CHECK(click(1526, 1182, false, &s).kind == TALK_CMD_NONE, "AUTO off: a plain click gives nothing (the GUI says SHIFT+CLICK)");
    CHECK(same(click(1526, 1182, true, &s), cmd(TALK_CMD_AUTO, 1)), "AUTO off: Shift+click starts it");
    engine.automatic = true;
    CHECK(same(click(1526, 1182, false, &s), cmd(TALK_CMD_AUTO, 0)), "AUTO on: a plain click stops it");
    CHECK(same(click(1526, 1182, true, &s), cmd(TALK_CMD_AUTO, 0)), "AUTO on: a Shift+click stops it too");

    /* the talk timer has no place (2026-12-06): no click anywhere gives its commands, running or not */
    engine.automatic = false;
    for (int run = 0; run < 2; run++) {
        engine.timer_running = run;
        int timer_clicks = 0;
        for (int y = 1126; y < 1200; y++)
            for (int x = 0; x < 1600; x++)
                for (int shift = 0; shift < 2; shift++) {
                    TalkCommandKind k = click(x + 0.5f, y + 0.5f, shift, &s).kind;
                    timer_clicks += k == TALK_CMD_TIMER || k == TALK_CMD_TIMER_RESET;
                }
        CHECK(!timer_clicks, "the timer %s: no click in the footer starts, stops or resets it (%d do)", run ? "running" : "stopped",
              timer_clicks);
    }
    engine.timer_running = false;

    /* a faded GUI (TALK_CLEAN): at alpha 0.5 or below a click only wakes it */
    at_slide(5);
    static const float alphas[] = { 0, 0.25f, 0.5f };
    for (int a = 0; a < 3; a++) {
        TalkControlState faded = s;
        faded.gui_alpha = alphas[a];
        int acted = 0;
        for (int i = 0; i < CONTRACT_COUNT; i++)
            acted += click(contract[i].x + contract[i].w / 2, contract[i].y + contract[i].h / 2, true, &faded).kind != TALK_CMD_NONE;
        CHECK(!acted, "alpha %g: no click acts (%d do)", alphas[a], acted);
    }
    TalkControlState bright = s;
    bright.gui_alpha = 0.51f;
    CHECK(same(click(1428, 1163, false, &bright), cmd(TALK_CMD_NEXT, 0)), "alpha 0.51: clicks act");
    scan_canvas(&bright, false, "a click at alpha 0.51");

    /* a key and a click in one frame: the key's command */
    TalkInput both;
    memset(&both, 0, sizeof both);
    both.pressed[KEY_LEFT] = true;
    both.click = true;
    both.x = 1428;
    both.y = 1163;
    CHECK(same(talk_controls_command(&both, &s), cmd(TALK_CMD_PREV, 0)), "a key and a click in one frame: the key wins");
    both.pressed[KEY_LEFT] = false;
    both.pressed[KEY_UP] = true;
    CHECK(same(talk_controls_command(&both, &s), cmd(TALK_CMD_NEXT, 0)), "a key that is nothing leaves the click its command");
    TalkInput far;
    memset(&far, 0, sizeof far);
    far.click = true;
    far.x = far.y = NAN;
    CHECK(talk_controls_command(&far, &s).kind == TALK_CMD_NONE, "a click at no place gives nothing");
}

/* ---- the strip ---- */

static void check_strip(const TalkDeck *d, const char *what, bool real)
{
    float t[TALK_MAX_SLIDES][4];
    int n = talk_strip_layout(d, t);
    CHECK(n == d->count, "%s: %d ticks for %d slides", what, n, d->count);
    if (n != d->count || n < 1) return;
    int outside = 0, narrow = 0, fractional = 0, gaps = 0, blocks = 1, overlaps = 0;
    for (int i = 0; i < n; i++) {
        outside += t[i][0] < 108 || t[i][0] + t[i][2] > 1380 || t[i][1] != 1156 || t[i][3] != 28;
        narrow += t[i][2] < (real ? 12 : 1);
        fractional += t[i][0] != floorf(t[i][0]) || t[i][2] != floorf(t[i][2]);
        if (i == 0) continue;
        float gap = t[i][0] - (t[i - 1][0] + t[i - 1][2]);
        bool new_block = d->slide[i].section != d->slide[i - 1].section;
        blocks += new_block;
        gaps += gap != (new_block ? 8 : 2);
        for (int j = 0; j < i; j++) overlaps += t[i][0] < t[j][0] + t[j][2] && t[j][0] < t[i][0] + t[i][2];
    }
    CHECK(!outside, "%s: every tick inside {108,1132,1272,62}, y 1156 to 1184 (%d are not)", what, outside);
    CHECK(!narrow, "%s: every tick at least %d px wide (%d are not)", what, real ? 12 : 1, narrow);
    CHECK(!fractional, "%s: every edge on a whole pixel (%d are not)", what, fractional);
    CHECK(!gaps, "%s: 2 px between ticks, 8 px between sections (%d gaps differ)", what, gaps);
    CHECK(!overlaps, "%s: no two ticks overlap (%d do)", what, overlaps);
    CHECK(t[0][0] == 108 && t[n - 1][0] + t[n - 1][2] == 1380, "%s: the ticks fill the strip, %g to %g", what, t[0][0], t[n - 1][0] + t[n - 1][2]);
    if (!real) return;

    /* the opening and the conclusion: 40 px blocks */
    float opening = 0, conclusion = 0;
    for (int i = 0; i < n; i++) {
        if (d->slide[i].section == 0) opening = t[i][0] + t[i][2] - 108;
        if (d->slide[i].section == TALK_SECTIONS - 1 && conclusion == 0) conclusion = 1380 - t[i][0];
    }
    CHECK(opening == 40 && conclusion == 40, "%s: the opening and the conclusion are 40 px (%g, %g)", what, opening, conclusion);
    CHECK(blocks == 7, "%s: seven blocks (%d)", what, blocks);
    /* the others in proportion to planned seconds: a tick and its 2 px gap are planned * k, each rounded
     * on its own (the widest take the last pixels: within two), and slides of equal length get equal ticks */
    double pitch = 0, planned = 0;
    for (int i = 0; i < n; i++)
        if (d->slide[i].section > 0 && d->slide[i].section < TALK_SECTIONS - 1 && t[i][2] > 12) { pitch += t[i][2] + 2; planned += d->slide[i].planned; }
    double k = pitch / planned;
    int off = 0, tens = 0, minimum = 0, unequal = 0;
    for (int i = 0; i < n; i++) {
        const TalkSlide *s = &d->slide[i];
        if (s->section == 0 || s->section == TALK_SECTIONS - 1) continue;
        if (t[i][2] > 12) off += fabs(t[i][2] + 2 - s->planned * k) > (s->planned * k < 50 ? 1.0 : 2.0);
        else { minimum++; off += s->planned * k > 14 + 1.0; }
        if (s->planned == 10) tens += t[i][2] < 21 || t[i][2] > 23;
        for (int j = 0; j < i; j++)
            if (d->slide[j].section > 0 && d->slide[j].planned == s->planned && t[j][2] != t[i][2]) {
                unequal++;
                printf("  %s is %g px, %s %g px, both %g s\n", d->slide[j].id, t[j][2], s->id, t[i][2], s->planned);
            }
    }
    CHECK(!off, "%s: widths in proportion to planned seconds, %.4f px a second (%d ticks are not)", what, k, off);
    CHECK(!tens, "%s: a 10 s slide is about 22 px (%d are not 21 to 23)", what, tens);
    CHECK(!unequal, "%s: slides of equal length have equal ticks (%d pairs do not)", what, unequal);
    printf("  %s: %.4f px a planned second; a 10 s tick %g px; %d tick(s) at the 12 px minimum\n", what, k,
           t[talk_deck_find(d, "bot_tt")][2], minimum);

    /* hit columns: each tick's whole column over the strip's height is its own, a gap is nothing */
    TalkEngine e;
    talk_engine_init(&e, d, 0);
    TalkControlState s = { .engine = &e, .gui_alpha = 1 };
    int wrong = 0;
    for (int x = 100; x < 1388; x++)
        for (int y = 1130; y < 1196; y++) {
            int want = -1;
            for (int i = 0; i < n; i++)
                if (x >= t[i][0] && x < t[i][0] + t[i][2] && y >= 1132 && y < 1194) want = i;
            TalkCommand c = click(x + 0.5f, y + 0.5f, false, &s);
            bool ok = want >= 0 ? same(c, cmd(TALK_CMD_GOTO, want)) : (c.kind != TALK_CMD_GOTO);
            wrong += !ok;
        }
    CHECK(!wrong, "%s: every column of the strip goes to its own tick, gaps to none (%d pixels do not)", what, wrong);
    for (int i = 0; i < n; i++) {
        char name[40];
        float r[4];
        snprintf(name, sizeof name, "tick:%s", d->slide[i].id);
        if (!talk_controls_rect(d, name, r) || memcmp(r, t[i], sizeof r)) { wrong++; printf("  %s differs from the layout\n", name); }
    }
    CHECK(!wrong, "%s: tick:<id> is the layout's tick", what);
}

static TalkSlide rows[TALK_MAX_SLIDES];
static char ids[TALK_MAX_SLIDES][12];

/* A deck of n slides: section[i], planned[i]. */
static TalkDeck make_deck(int n, const int *section, const double *planned)
{
    for (int i = 0; i < n; i++) {
        snprintf(ids[i], sizeof ids[i], "s%d", i);
        rows[i] = (TalkSlide){ .id = ids[i], .section = section[i], .title = ids[i], .subtitle = "", .planned = planned[i], .kind = TALK_PAGE };
    }
    TalkDeck d = { .slide = rows, .count = n, .talk_seconds = 480 };
    return d;
}

/* A deck of two pages, the last with three steps: NEXT and BACK act while a step is left to play or to go
 * back to, even on the last slide and the first step's slide before; Space and Left stay NEXT and PREV (the
 * engine plays the step). */
static void test_steps(void)
{
    static const int section[2] = { 1, 1 };
    static const double planned[2] = { 30, 30 };
    TalkDeck d = make_deck(2, section, planned);
    TalkEngine e;
    talk_engine_init(&e, &d, 0);
    TalkTiming t = e.timing[1];
    t.end[0] = 9;
    t.steps = 3;
    t.step_end[0] = 2;
    t.step_end[1] = 5;
    talk_engine_set_timing(&e, 1, &t);
    talk_goto(&e, 1);
    TalkControlState s = plain();
    s.engine = &e;
    CHECK(talk_step_count(&e) == 3 && e.step == 0, "the last slide has three steps, the first playing");
    CHECK(same(click(1428, 1163, false, &s), cmd(TALK_CMD_NEXT, 0)), "NEXT on the last slide with steps left: the next step");
    CHECK(same(key(KEY_SPACE, false, false, &s), cmd(TALK_CMD_NEXT, 0)) && same(key(KEY_LEFT, false, false, &s), cmd(TALK_CMD_PREV, 0)),
          "Space and Left: NEXT and PREV");
    talk_next(&e);
    talk_next(&e);
    CHECK(e.slide == 1 && e.step == 2, "two steps on: the last step");
    CHECK(click(1428, 1163, false, &s).kind == TALK_CMD_NONE, "NEXT on the last step of the last slide: nothing");
    talk_goto(&e, 0);
    CHECK(click(60, 1163, false, &s).kind == TALK_CMD_NONE, "BACK on the first slide, a page without steps: nothing");
    talk_goto(&e, 1);
    talk_next(&e);
    talk_goto(&e, 0);
    talk_goto(&e, 1);
    CHECK(e.step == 0, "a slide is always entered on its first step");
}

static void test_strip(void)
{
    check_strip(talk_deck(), "the talk (23)", true);
    check_strip(talk_deck_all(), "every row (26)", true);
    const TalkDeck *d = talk_deck();
    float t[TALK_MAX_SLIDES][4];
    talk_strip_layout(d, t);
    int ladder = talk_deck_find(d, "bot_ladder");
    CHECK(t[ladder][2] == 12, "the 5 s slide (bot_ladder) keeps the 12 px minimum: %g", t[ladder][2]);
    CHECK(talk_strip_layout(NULL, t) == 0 && talk_strip_layout(d, NULL) == 0, "no deck or no room: no ticks");

    int section[TALK_MAX_SLIDES];
    double planned[TALK_MAX_SLIDES];
    /* the most a deck can hold: 64 slides, 58 between the opening and the conclusion (on the wider strip of 2026-12-06,
     * 12 px still fits: the ticks follow their planned seconds) */
    for (int i = 0; i < 64; i++) { section[i] = i < 3 ? 0 : i >= 61 ? 6 : 1 + (i - 3) * 5 / 58; planned[i] = 1 + i % 10; }
    TalkDeck big = make_deck(64, section, planned);
    check_strip(&big, "64 slides", false);
    talk_strip_layout(&big, t);
    float lo = 1e9f, hi = 0;
    for (int i = 3; i < 61; i++) { lo = fminf(lo, t[i][2]); hi = fmaxf(hi, t[i][2]); }
    CHECK(lo >= 12 && hi > lo, "64 slides: every middle tick at least 12 px, by planned seconds, %g to %g px", lo, hi);
    /* a middle slide with no planned seconds keeps 12 px; one with many still leaves the others 12 */
    for (int i = 0; i < 8; i++) { section[i] = i == 0 ? 0 : i == 7 ? 6 : 1 + (i - 1) / 2; planned[i] = i == 3 ? 0 : i == 4 ? 800 : 10; }
    TalkDeck odd = make_deck(8, section, planned);
    check_strip(&odd, "a slide of 0 s and one of 800 s", false);
    talk_strip_layout(&odd, t);
    CHECK(t[3][2] == 12 && t[1][2] == 12 && t[4][2] == 1094, "0 s: 12 px; 10 s beside 800 s: 12 px; 800 s: the rest, %g px", t[4][2]);
    /* no opening and no conclusion: the five sections fill the strip */
    for (int i = 0; i < 10; i++) { section[i] = 1 + i / 2; planned[i] = 10 + i; }
    TalkDeck middle = make_deck(10, section, planned);
    check_strip(&middle, "five sections only", false);
    /* one slide: the whole strip */
    section[0] = 2;
    planned[0] = 20;
    TalkDeck one = make_deck(1, section, planned);
    check_strip(&one, "one slide", false);
    talk_strip_layout(&one, t);
    CHECK(t[0][0] == 108 && t[0][2] == 1272, "one slide: one tick of 1272 px (%g, %g)", t[0][0], t[0][2]);
    /* an opening of four slides grows its block to keep 12 px each */
    for (int i = 0; i < 8; i++) { section[i] = i < 4 ? 0 : i - 3; planned[i] = 10; }
    TalkDeck opening = make_deck(8, section, planned);
    check_strip(&opening, "an opening of four", false);
    talk_strip_layout(&opening, t);
    CHECK(t[3][0] + t[3][2] - 108 == 4 * 14 - 2 && t[0][2] == 12 && t[3][2] == 12, "an opening of four: a 54 px block of 12 px ticks");
    /* sections out of order (no valid deck): every tick alike, still inside and apart */
    for (int i = 0; i < 40; i++) { section[i] = i % 2 ? 0 : 6; planned[i] = 0; }
    TalkDeck broken = make_deck(40, section, planned);
    talk_strip_layout(&broken, t);
    int bad = 0;
    for (int i = 0; i < 40; i++) bad += t[i][0] < 108 || t[i][0] + t[i][2] > 1380 || t[i][2] < 1 || (i && t[i][0] < t[i - 1][0] + t[i - 1][2]);
    CHECK(!bad && t[39][0] + t[39][2] == 1380, "sections out of order: 40 ticks alike, inside and apart (%d are not)", bad);
}

/* ---- what a call costs (printed with the load: up to six lanes build on this Mac at once) ---- */

static void test_cost(void)
{
    at_slide(5);
    TalkControlState s = plain();
    TalkInput space, strip, page;
    memset(&space, 0, sizeof space);
    space.pressed[KEY_SPACE] = true;
    memset(&strip, 0, sizeof strip);
    strip.click = true;
    strip.x = 1000;
    strip.y = 1170;
    memset(&page, 0, sizeof page);
    page.click = true;
    page.x = 800;
    page.y = 600;
    const int rounds = 200000;
    volatile int sink = 0;
    float t[TALK_MAX_SLIDES][4];
    clock_t c0 = clock();
    for (int i = 0; i < rounds; i++) sink += talk_controls_command(&space, &s).kind;
    clock_t c1 = clock();
    for (int i = 0; i < rounds; i++) sink += talk_controls_command(&strip, &s).kind;
    clock_t c2 = clock();
    for (int i = 0; i < rounds; i++) sink += talk_controls_command(&page, &s).kind;
    clock_t c3 = clock();
    for (int i = 0; i < rounds; i++) sink += talk_strip_layout(deck, t);
    clock_t c4 = clock();
    (void)sink;
    double ns = 1e9 / CLOCKS_PER_SEC / rounds;
    double key_ns = (c1 - c0) * ns, strip_ns = (c2 - c1) * ns, page_ns = (c3 - c2) * ns, layout_ns = (c4 - c3) * ns;
    double load[1] = { -1 };
    getloadavg(load, 1);
    printf("  cost a call: a key %.0f ns, a click on the page %.0f ns, a click on the strip %.0f ns, the strip's layout %.0f ns "
           "(load average %.2f)\n", key_ns, page_ns, strip_ns, layout_ns, load[0]);
    CHECK(strip_ns < 1e6 && layout_ns < 1e6, "a frame's call stays far under 0.1 ms (bound 1 ms, ten times, LANES.md 1.1)");
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    unsetenv("LAB_TALK_DECK_ALL");
    talk_text_load("config/talk_text.conf", "config/talk.conf");
    deck = talk_deck();
    talk_engine_init(&engine, deck, 0);
    if (deck->count != 23) { printf("talk_controls_test: the talk has %d slides, 23 expected\n", deck->count); return 1; }
    printf("rectangles\n");
    test_rects();
    printf("keys\n");
    test_keys();
    test_key_states();
    printf("clicks\n");
    test_clicks();
    printf("steps\n");
    test_steps();
    printf("strip\n");
    test_strip();
    printf("cost\n");
    test_cost();
    printf("talk_controls_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

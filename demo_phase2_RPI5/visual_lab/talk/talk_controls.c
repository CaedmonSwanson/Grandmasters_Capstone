/*
 * talk_controls.c - what a key or a click on the main CRT means, and where every element of the
 * talk's GUI is (talk_controls.h). Pure C with no raylib, so make check_talk_controls proves every
 * key, every rectangle and the strip without a window. Keys (CONTRACT.md 5.4): Space, Right and
 * PageDown go on, Left and PageUp back, Home and End to the ends, Tab and Shift+Tab by section, 0 to
 * 6 to a section, T the take-over, P pause, R restart, C B G the SOURCE CODE, PCB and GAME windows,
 * H help, Ctrl+Q then Enter quit (Esc is the loop's and never quits). While SOURCE CODE or PCB is
 * open the eight navigation keys are the window's; while a box has the keyboard no key counts;
 * while the quit question is up only Enter answers it; any other Ctrl key is nothing.
 *
 * Clicks: one table of named rectangles (the header of pcb.md 2.2, the footer of spine.md 2.9.2,
 * plus header, footer, backing and help for the GUI), and tick:<slide id> from the strip. A click
 * gives its element's command unless the element is disabled: BACK on the first and NEXT on the
 * last slide (not in AUTO, which wraps, nor while that slide has a step to go back or on to: Space,
 * Right, PageDown and NEXT play a page's next step, Left, PageUp and BACK go back to the end of its
 * step before: the engine's talk_next and talk_prev), DETAIL off the tree slides. AUTO starts only with
 * Shift+click. The talk timer has no place on the CRT since the team's feedback of 2026-12-06 ("we
 * won't need it during the demo"): the strip took its room, and NEXT, the counter and AUTO moved to
 * the footer's right end; the script's timer commands still drive the engine's timer. The 2ND
 * switch is the presenter's override of the second display (the
 * user's rule of 2026-12-06): a click anywhere on it toggles the override, as T does, always (its
 * old PLAYER and SLIDE sides keep their names for scripts and toggle too). Nothing counts on the
 * counter or a gap of the strip, nor while the GUI is faded to half or the quit question is up; a
 * key wins over a click in the same frame. The strip: seven blocks 8 px
 * apart, the opening and conclusion 40 px, the rest by planned seconds (planned * k - 2 px, at
 * least 12), every edge on a whole pixel; a tick's hit area is its column over the strip's height.
 */
#include "talk_controls.h"

#include <math.h>
#include <string.h>

/* raylib's key numbers (talk_controls.h lists them; this file includes no raylib). */
enum { K_SPACE = 32, K_0 = 48, K_A = 65, K_ENTER = 257, K_TAB = 258, K_RIGHT = 262, K_LEFT = 263,
       K_PAGE_UP = 266, K_PAGE_DOWN = 267, K_HOME = 268, K_END = 269 };
#define K_LETTER(c) (K_A + ((c) - 'A'))

/* talk_tool.h's TALK_TOOL_* (that header brings raylib in); tests/talk_controls_test.c checks them. */
enum { TOOL_COLOR, TOOL_GAME, TOOL_CODE, TOOL_PCB, TOOL_DETAIL };

/* ---- where every element is ---- */

enum { E_NEWGAME, E_GAME, E_COLOR, E_CODE, E_PCB, E_DETAIL, E_SECOND, E_PLAYER, E_SLIDE, E_PAUSE,
       E_BACK, E_STRIP, E_NEXT, E_COUNTER, E_AUTO, E_HEADER, E_FOOTER, E_BACKING, E_HELP, E_COUNT };

typedef struct { const char *name; float x, y, w, h; } Element;

static const Element elements[E_COUNT] = {
    /* the header, y 0..96: buttons 46 px high at y 25, mono 22 */
    [E_NEWGAME] = { "newgame",  472,   25,  132,  46 },
    [E_GAME]    = { "game",     612,   25,   80,  46 },
    [E_COLOR]   = { "color",    700,   25,   92,  46 },   /* ends left of the COLOR window at x 800 */
    [E_CODE]    = { "code",     808,   25,  152,  46 },   /* SOURCE CODE */
    [E_PCB]     = { "pcb",      968,   25,   72,  46 },
    [E_DETAIL]  = { "detail",  1048,   25,  100,  46 },   /* tree flight and REPLAY slides only */
    [E_SECOND]  = { "second",  1160,   25,  284,  46 },   /* the 2ND switch: a click anywhere toggles the override */
    [E_PLAYER]  = { "player",  1212,   29,  112,  38 },   /* the switch's two old sides (CONTRACT.md 5.4), inside it: */
    [E_SLIDE]   = { "slide",   1328,   29,  112,  38 },   /*   a click there toggles the override as well */
    [E_PAUSE]   = { "pause",   1456,   25,  108,  46 },   /* PAUSE, RESUME, or REPLAY when held */
    /* the footer, y 1126..1200 (the strip has the talk timer's old room, 2026-12-06) */
    [E_BACK]    = { "back",      24, 1136,   72,  54 },
    [E_STRIP]   = { "strip",    108, 1132, 1272,  62 },   /* the ticks: talk_strip_layout */
    [E_NEXT]    = { "next",    1392, 1136,   72,  54 },
    [E_COUNTER] = { "counter", 1476, 1132,  100,  34 },   /* 12/24, shown only; ends at the footer's 24 px margin */
    [E_AUTO]    = { "auto",    1480, 1170,   92,  24 },   /* 16 px from NEXT */
    /* areas the GUI draws */
    [E_HEADER]  = { "header",     0,    0, 1600,  96 },
    [E_FOOTER]  = { "footer",     0, 1126, 1600,  74 },
    [E_BACKING] = { "backing",  464,   17, 1108,  62 },   /* behind the buttons on a floating slide */
    [E_HELP]    = { "help",     300,  220, 1000, 692 },   /* the help card (28 px shorter without the timer's line) */
};

/* The strip (spine.md 2.9.2): ticks y 1156..1184 in seven blocks, one a section. */
#define STRIP_X 108
#define STRIP_W 1272
#define TICK_Y 1156
#define TICK_H 28
#define TICK_GAP 2                    /* between two ticks of a block */
#define BLOCK_GAP 8                   /* between two blocks */
#define TICK_MIN 12
#define MIN_PITCH (TICK_MIN + TICK_GAP)
#define END_BLOCK 40                  /* the opening's and the conclusion's */

static bool inside(int element, float x, float y)
{
    const Element *e = &elements[element];
    return x >= e->x && x < e->x + e->w && y >= e->y && y < e->y + e->h;
}

/* ---- the strip ---- */

/* The opening and the conclusion have no planned seconds: 40 px, or more when they hold more than
 * three ticks (each keeps its 12 px). */
static bool end_section(int section)
{
    return section <= 0 || section >= TALK_SECTIONS - 1;
}

static int end_block(int ticks)
{
    int need = ticks * MIN_PITCH - TICK_GAP;
    return need > END_BLOCK ? need : END_BLOCK;
}

/* k for the ticks between the opening and the conclusion: the largest with
 * sum(max(planned * k, 14)) == total, so a tick's pitch (its width and the 2 px after it) follows
 * its planned seconds and none is under 12 px. Ticks that would be narrower are set to the minimum
 * and k is found again for the others, until none changes. 0: no tick has planned seconds, or
 * 14 px each do not fit; then every tick gets the same pitch. */
static double share(const TalkDeck *d, int n, int total)
{
    bool at_min[TALK_MAX_SLIDES] = { false };
    for (;;) {
        double fixed = 0, planned = 0;
        for (int i = 0; i < n; i++) {
            if (end_section(d->slide[i].section)) continue;
            double p = d->slide[i].planned;
            if (at_min[i] || !(p > 0)) fixed += MIN_PITCH;
            else planned += p;
        }
        if (planned <= 0 || fixed >= total) return 0;
        double k = (total - fixed) / planned;
        bool moved = false;
        for (int i = 0; i < n; i++) {
            double p = d->slide[i].planned;
            if (end_section(d->slide[i].section) || at_min[i] || !(p > 0) || p * k >= MIN_PITCH) continue;
            at_min[i] = true;
            moved = true;
        }
        if (!moved) return k;
    }
}

int talk_strip_layout(const TalkDeck *d, float tick[TALK_MAX_SLIDES][4])
{
    if (!d || !d->slide || !tick || d->count < 1) return 0;
    int n = d->count < TALK_MAX_SLIDES ? d->count : TALK_MAX_SLIDES;

    /* the blocks: runs of one section, in the deck's order */
    int run_first[TALK_MAX_SLIDES], run_ticks[TALK_MAX_SLIDES], runs = 0;
    for (int i = 0; i < n; i++) {
        if (i == 0 || d->slide[i].section != d->slide[i - 1].section) {
            run_first[runs] = i;
            run_ticks[runs++] = 0;
        }
        run_ticks[runs - 1]++;
    }
    int ends = 0, middle_runs = 0, middle = 0;
    for (int r = 0; r < runs; r++) {
        if (end_section(d->slide[run_first[r]].section)) ends += end_block(run_ticks[r]);
        else { middle_runs++; middle += run_ticks[r]; }
    }
    /* what the middle ticks share: their pitches add up to this (each block drops its last 2 px gap) */
    int rest = STRIP_W - BLOCK_GAP * (runs - 1) - ends, total = rest + TICK_GAP * middle_runs;
    if (rest < 0 || (middle && total < middle * (1 + TICK_GAP))) {
        /* a deck no valid talk has (its sections out of order): every tick alike, no blocks */
        for (int i = 0; i < n; i++) {
            int left = STRIP_X + (int)floor((STRIP_W + TICK_GAP) * (double)i / n + 0.5);
            int next = STRIP_X + (int)floor((STRIP_W + TICK_GAP) * (double)(i + 1) / n + 0.5);
            tick[i][0] = (float)left; tick[i][1] = TICK_Y; tick[i][2] = (float)(next - left - TICK_GAP); tick[i][3] = TICK_H;
        }
        return n;
    }
    double k = middle ? share(d, n, total) : 0;

    /* Whole pixels. Each pitch is rounded on its own, so slides of equal length get equal ticks; the
     * few pixels then too many or too few come off or go onto the widest ticks, where one pixel does
     * not show (widest first, the earlier slide first among equals), and the strip ends at x 1380. */
    int pitch[TALK_MAX_SLIDES], order[TALK_MAX_SLIDES], sorted = 0, sum = 0;
    double exact[TALK_MAX_SLIDES];
    for (int i = 0; i < n; i++) {
        double p = d->slide[i].planned;
        if (end_section(d->slide[i].section)) continue;
        exact[i] = k > 0 ? fmax(p > 0 ? p * k : 0, MIN_PITCH) : (double)total / middle;
        pitch[i] = (int)floor(exact[i] + 0.5);
        sum += pitch[i];
        int j = sorted++;
        while (j > 0 && exact[order[j - 1]] < exact[i]) { order[j] = order[j - 1]; j--; }
        order[j] = i;
    }
    int least = k > 0 ? MIN_PITCH : 1 + TICK_GAP, diff = total - sum;   /* at most half a pixel a tick */
    for (int pass = 0; diff != 0 && pass < TALK_MAX_SLIDES; pass++)
        for (int j = 0; j < sorted && diff != 0; j++) {
            int i = order[j];
            if (diff > 0) { pitch[i]++; diff--; }
            else if (pitch[i] > least) { pitch[i]--; diff++; }
        }

    int x = STRIP_X;
    for (int r = 0; r < runs; r++) {
        int first = run_first[r], count = run_ticks[r];
        bool end = end_section(d->slide[first].section);
        for (int i = first; i < first + count; i++) {
            int p = end ? (end_block(count) + TICK_GAP) / count : pitch[i];   /* 42, 21, then 14 a tick */
            tick[i][0] = (float)x; tick[i][1] = TICK_Y; tick[i][2] = (float)(p - TICK_GAP); tick[i][3] = TICK_H;
            x += p;
        }
        x += BLOCK_GAP - TICK_GAP;
    }
    return n;
}

bool talk_controls_rect(const TalkDeck *d, const char *name, float rect[4])
{
    float r[4] = { 0, 0, 0, 0 };
    bool found = false;
    if (name && !strncmp(name, "tick:", 5)) {
        float tick[TALK_MAX_SLIDES][4];
        int slide = talk_deck_find(d, name + 5);
        if (slide >= 0 && slide < talk_strip_layout(d, tick)) {
            memcpy(r, tick[slide], sizeof r);
            found = true;
        }
    } else if (name) {
        for (int e = 0; e < E_COUNT && !found; e++)
            if (!strcmp(name, elements[e].name)) {
                r[0] = elements[e].x; r[1] = elements[e].y; r[2] = elements[e].w; r[3] = elements[e].h;
                found = true;
            }
    }
    if (rect) memcpy(rect, r, sizeof r);
    return found;
}

/* ---- commands ---- */

static TalkCommand command(TalkCommandKind kind, int arg)
{
    return (TalkCommand){ kind, arg };
}

/* P and the PAUSE button: arg 1 pauses, 0 resumes. */
static TalkCommand pause_command(const TalkEngine *e)
{
    return command(TALK_CMD_PAUSE, e->user_paused ? 0 : 1);
}

static TalkCommand key_command(const TalkInput *in, const TalkControlState *s)
{
    const bool *k = in->pressed;
    const TalkEngine *e = s->engine;
    if (s->typing) return command(TALK_CMD_NONE, 0);                   /* a box has the keyboard */
    if (s->quit_card) return command(k[K_ENTER] ? TALK_CMD_QUIT_YES : TALK_CMD_NONE, 0);
    if (in->ctrl) return command(k[K_LETTER('Q')] ? TALK_CMD_QUIT_ASK : TALK_CMD_NONE, 0);
    if (k[K_SPACE]) return command(TALK_CMD_NEXT, 0);
    if (!s->code_open && !s->pcb_open) {     /* else the arrows, the pages, Home and End are the window's */
        if (k[K_RIGHT] || k[K_PAGE_DOWN]) return command(TALK_CMD_NEXT, 0);
        if (k[K_LEFT] || k[K_PAGE_UP]) return command(TALK_CMD_PREV, 0);
        if (k[K_HOME]) return command(TALK_CMD_GOTO, 0);
        if (k[K_END]) return command(TALK_CMD_GOTO, e->deck->count - 1);
    }
    if (k[K_TAB]) return command(TALK_CMD_SECTION_STEP, in->shift ? -1 : 1);
    for (int section = 0; section < TALK_SECTIONS; section++)
        if (k[K_0 + section]) return command(TALK_CMD_SECTION, section);
    if (k[K_LETTER('T')]) return command(TALK_CMD_TAKEOVER, 0);
    if (k[K_LETTER('P')]) return pause_command(e);
    if (k[K_LETTER('R')]) return command(TALK_CMD_RESTART, 0);
    if (k[K_LETTER('C')]) return command(TALK_CMD_TOOL, TOOL_CODE);
    if (k[K_LETTER('B')]) return command(TALK_CMD_TOOL, TOOL_PCB);
    if (k[K_LETTER('G')]) return command(TALK_CMD_TOOL, TOOL_GAME);
    if (k[K_LETTER('H')]) return command(TALK_CMD_HELP, 0);
    return command(TALK_CMD_NONE, 0);
}

/* The tick whose column holds x; nothing in a gap. */
static TalkCommand tick_command(const TalkDeck *d, float x)
{
    float tick[TALK_MAX_SLIDES][4];
    int n = talk_strip_layout(d, tick);
    for (int i = 0; i < n; i++)
        if (x >= tick[i][0] && x < tick[i][0] + tick[i][2]) return command(TALK_CMD_GOTO, i);
    return command(TALK_CMD_NONE, 0);
}

static TalkCommand click_command(const TalkInput *in, const TalkControlState *s)
{
    const TalkEngine *e = s->engine;
    const TalkCommand none = command(TALK_CMD_NONE, 0);
    float x = in->x, y = in->y;
    /* the header */
    if (inside(E_NEWGAME, x, y)) return command(TALK_CMD_NEW_GAME, 0);
    if (inside(E_GAME, x, y)) return command(TALK_CMD_TOOL, TOOL_GAME);
    if (inside(E_COLOR, x, y)) return command(TALK_CMD_TOOL, TOOL_COLOR);
    if (inside(E_CODE, x, y)) return command(TALK_CMD_TOOL, TOOL_CODE);
    if (inside(E_PCB, x, y)) return command(TALK_CMD_TOOL, TOOL_PCB);
    if (inside(E_DETAIL, x, y)) return s->tree_slide ? command(TALK_CMD_TOOL, TOOL_DETAIL) : none;
    if (inside(E_SECOND, x, y)) return talk_takeover_available(e) ? command(TALK_CMD_TAKEOVER, 0) : none;
    if (inside(E_PAUSE, x, y)) return e->play == TALK_HELD ? command(TALK_CMD_RESTART, 0) : pause_command(e);
    /* the footer */
    if (inside(E_BACK, x, y)) return e->slide > 0 || e->step > 0 || e->automatic ? command(TALK_CMD_PREV, 0) : none;
    if (inside(E_NEXT, x, y))
        return e->slide < e->deck->count - 1 || e->step < talk_step_count(e) - 1 || e->automatic ? command(TALK_CMD_NEXT, 0) : none;
    if (inside(E_AUTO, x, y))      /* a slipped click from NEXT must not start it */
        return e->automatic ? command(TALK_CMD_AUTO, 0) : in->shift ? command(TALK_CMD_AUTO, 1) : none;
    if (inside(E_STRIP, x, y)) return tick_command(e->deck, x);
    return none;
}

TalkCommand talk_controls_command(const TalkInput *in, const TalkControlState *s)
{
    TalkCommand none = command(TALK_CMD_NONE, 0);
    if (!in || !s || !s->engine || !s->engine->deck || s->engine->deck->count < 1) return none;
    TalkCommand c = key_command(in, s);
    if (c.kind == TALK_CMD_NONE && in->click && !s->quit_card && s->gui_alpha > 0.5f) c = click_command(in, s);
    return c;
}

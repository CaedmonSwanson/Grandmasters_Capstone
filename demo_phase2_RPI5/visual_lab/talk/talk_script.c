/*
 * talk_script.c - LAB_TALK_SCRIPT (talk_script.h): the talk driven by a script of steps, for the
 * tests, the pictures and the checks on the Pis. At start the whole script is read and every step
 * is checked: a step that cannot run (an unknown word, a slide, key or GUI element that does not
 * exist, a number missing or out of range) ends the run before anything is pressed. Then the loop
 * runs one step a frame: talk_script_begin, first thing in a frame, takes the next step or plays
 * this frame's part of a key or mouse step; talk_script_after, once the frame is drawn, saves a
 * shot, compares an expect with the loop's state line, prints the log line or asks to quit. A wrong
 * step, a missed expect, an until still waiting after 60 s, a shot not saved: TALK SCRIPT FAIL and
 * status 3.
 *
 * Keys, mouse buttons and the wheel reach the program as real input, through raylib's automation
 * events (PlayAutomationEvent; CONTRACT.md 5.11, spine.md V3), so the GUI, the input shim and every
 * tool window read them as they read a keyboard and a mouse. A key goes down in one frame and up in
 * the next; a click is a move, a press and a release on three frames; a drag moves with the clock
 * while its button stays pressed. A button or a modifier that must stay down is pressed again every
 * frame: the Pi's direct-to-display raylib reads its buttons from the device at every poll (spine.md
 * K5) and, until a real keyboard has sent a key, clears every key. The pointer is the script's own
 * (lab_display_script_mouse): parked at (-1000,-1000), off every button, while a script runs and in
 * every hidden run, and moved only by the mouse steps. Once the last step has run, the device's
 * pointer works again (a hidden run keeps the script's). Before the first step a press of key 313
 * (inside raylib's key table, bound to nothing; ruling 46) must reach raylib, or the run stops
 * instead of playing a script that presses nothing. Built with TALK_SCRIPT_PARSER_ONLY (the test,
 * tests/talk_script_test.c, includes this file) the input is written down instead of played.
 *
 * Steps (";" or a new line between them; "#" starts a comment that runs to the end of its line):
 *   slide ID, next, prev, section N, restart, pause, resume, seek S    to the engine
 *   wait S, frames N, until held, until ready   hold the script (frames N: N frames, this one first)
 *   shot PATH         the frame just drawn, as PNG; a relative name goes into $LAB_TALK_CAPTURE
 *   expect KEY=VALUE  one key of the state line; also KEY!=VALUE, and for numbers < <= > >=
 *   log, quit         the state line to stdout; the end of the run (after this frame)
 *   key NAME          SPACE LEFT RIGHT UP DOWN PAGEUP PAGEDOWN HOME END TAB ESC ENTER BACKSPACE
 *                     DELETE A..Z 0..9 MINUS EQUAL LEFTBRACKET RIGHTBRACKET BACKSLASH SEMICOLON
 *                     APOSTROPHE COMMA PERIOD SLASH GRAVE SHIFT CTRL, after SHIFT+ or CTRL+
 *   move X Y, click X Y, rclick X Y, drag X1 Y1 X2 Y2 [S], wheel N [X Y]
 *                     canvas pixels; @NAME for X Y is the centre of a GUI element (talk_controls_rect:
 *                     @next, @code, @tick:bot_tt); SHIFT+ or CTRL+ before the word holds that key
 *                     through the step (SHIFT+click @auto); a drag takes S seconds (0.5 if not
 *                     given); a wheel turns N notches in one frame (negative scrolls down)
 *   takeover on|off, auto on|off, timer start|stop|reset, link up|down,
 *   tool color|game|code|pcb|detail open|close
 *   game WORDS, pcb WORDS   handed to the game and to the PCB window; one they do not know is a miss
 */
#include "talk_script.h"
#include "talk_controls.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if !defined(TALK_SCRIPT_PARSER_ONLY)
#include "../display.h"
/* The self-test reads raylib's own key state, not the input shim's (the build's redirect renames it). */
#undef IsKeyDown
bool IsKeyDown(int key);
#endif

#define UNTIL_LIMIT 60.0          /* seconds an "until" may wait; then it is a miss */
#define STATE_CHARS 1200          /* the loop's state line */
#define SELF_TEST_KEY 313         /* inside raylib's 512 keys and bound to nothing (ruling 46) */
#define DRAG_SECONDS 0.5          /* a drag that gives no length */
#define KEY_CHARS 64              /* the longest key an expect may name */

/* raylib 5.5's automation event types (rcore.c:392; private there, so written out here) */
enum { EVENT_KEY_UP = 1, EVENT_KEY_DOWN = 2, EVENT_BUTTON_UP = 5, EVENT_BUTTON_DOWN = 6, EVENT_WHEEL = 8 };
enum { MOD_SHIFT = 1, MOD_CTRL = 2 };
enum { WAIT_NONE, WAIT_SECONDS, WAIT_FRAMES, WAIT_HELD, WAIT_READY };
enum { OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE };
static const Vector2 PARKED = { -1000, -1000 };   /* off every button and every window: no hover */

typedef enum {
    STEP_SLIDE, STEP_NEXT, STEP_PREV, STEP_SECTION, STEP_RESTART, STEP_PAUSE, STEP_RESUME, STEP_SEEK,
    STEP_WAIT, STEP_FRAMES, STEP_UNTIL_HELD, STEP_UNTIL_READY, STEP_SHOT, STEP_EXPECT, STEP_LOG, STEP_QUIT,
    STEP_KEY, STEP_MOVE, STEP_CLICK, STEP_DRAG, STEP_WHEEL,
    STEP_TAKEOVER, STEP_AUTO, STEP_TIMER, STEP_LINK, STEP_TOOL, STEP_GAME, STEP_PCB
} StepKind;

/* One step, as checked at start. */
typedef struct {
    StepKind kind;
    const char *text;     /* as written (the log line), inside the script's own copy */
    const char *arg;      /* inside text: what follows the step's word (a shot's path, an expect, words) */
    int n;                /* slide, section, frames, key, button, notches, tool; the choice of an on|off step */
    unsigned mods;        /* MOD_SHIFT, MOD_CTRL: held through a key or a mouse step */
    double seconds;       /* seek, wait, drag */
    Vector2 from, to;     /* the mouse steps, canvas pixels; a wheel's point when `at` */
    bool at, open;        /* wheel: a point was given; tool: open or close */
    int op, key_chars;    /* expect: the comparison, the length of the key at the start of arg */
    const char *value;    /* expect: inside arg */
} Step;

static struct {
    bool on, done, quit;
    int status;
    TalkScriptHost host;
    char *text;                 /* the script, cut into its steps in place */
    Step *step;                 /* every step, checked */
    int count, next;            /* how many, and the one to run next */
    int wait; double until, since; int frames_left;
    const Step *action;         /* the key or mouse step being played; NULL: none */
    int action_frame;           /* its frames played so far */
    double drag_start;          /* when a drag's button went down */
    bool drag_there;            /* the drag's pointer has reached its end */
    char shot[1024];            /* for talk_script_after: the PNG to save, */
    const Step *expect;         /* the expect to compare, */
    bool log;                   /* the state line to print */
    double now, started;
    char why[400];              /* the last miss, as printed */
} S;

/* ---- what reaches raylib and the display ---- */

#if defined(TALK_SCRIPT_PARSER_ONLY)
/* The test build: every event and pointer move is written down for the test to read. */
typedef struct { int type, a, b; } RecordedEvent;
static RecordedEvent recorded[32];
static int recorded_count;
static bool recorded_pointer_on;
static Vector2 recorded_pointer;
static bool recorded_keys_work = true;   /* what the self-test finds */

static void input_event(int type, int a, int b)
{
    if (recorded_count < (int)(sizeof recorded / sizeof recorded[0])) recorded[recorded_count++] = (RecordedEvent){ type, a, b };
}

static void input_pointer(bool on, Vector2 at)
{
    recorded_pointer_on = on;
    recorded_pointer = at;
}

static bool input_self_test(void)
{
    return recorded_keys_work;
}
#else
static void input_event(int type, int a, int b)
{
    PlayAutomationEvent((AutomationEvent){ .frame = 0, .type = (unsigned)type, .params = { a, b, 0, 0 } });
}

static void input_pointer(bool on, Vector2 at)
{
    lab_display_script_mouse(on, at);
}

/* A press of key 313 must reach raylib, and its release too. raylib also queued the press for
 * GetKeyPressed; the queue is emptied so that nothing of the test is left behind. */
static bool input_self_test(void)
{
    input_event(EVENT_KEY_DOWN, SELF_TEST_KEY, 0);
    bool down = IsKeyDown(SELF_TEST_KEY);
    input_event(EVENT_KEY_UP, SELF_TEST_KEY, 0);
    bool up = !IsKeyDown(SELF_TEST_KEY);
    for (int i = 0; i < 64 && GetKeyPressed() != 0; i++) {}
    return down && up;
}
#endif

/* ---- misses ---- */

static void fail(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void fail(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(S.why, sizeof S.why, format, args);
    va_end(args);
    printf("TALK SCRIPT FAIL: %s\n", S.why);
    fflush(stdout);
    S.status = 3;
    S.quit = S.done = true;
    S.action = NULL;
}

/* A parse error: the reason into why; always false. */
static bool bad(char *why, size_t size, const char *format, ...) __attribute__((format(printf, 3, 4)));
static bool bad(char *why, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(why, size, format, args);
    va_end(args);
    return false;
}

/* ---- reading the script ---- */

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = size >= 0 && size < (1 << 20) ? malloc((size_t)size + 1) : NULL;
    if (text) text[fread(text, 1, (size_t)size, f)] = 0;
    fclose(f);
    return text;
}

/* Cuts the script into its steps, in place: a step ends at ";" or at the end of its line, "#"
 * starts a comment that runs to the end of its line, blanks around a step go, empty steps are
 * skipped. Their starts go into start[], which has room for every ";" and new line plus one. */
static int cut_steps(char *text, char **start)
{
    int count = 0;
    for (char *p = text; *p;) {
        char *begin = p;
        while (*p && *p != ';' && *p != '\n' && *p != '#') p++;
        char *end = p;
        if (*p == '#')
            while (*p && *p != '\n') p++;
        if (*p) p++;
        while (begin < end && isspace((unsigned char)*begin)) begin++;
        while (end > begin && isspace((unsigned char)end[-1])) end--;
        *end = 0;
        if (end > begin) start[count++] = begin;
    }
    return count;
}

/* a and b alike but for case */
static bool same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
    return *a == *b;
}

/* The blank-separated words of s, copied into buf: up to max of them in word[]. Returns how many
 * there are (more than max: too many). */
static int split(const char *s, char *buf, size_t size, char **word, int max)
{
    snprintf(buf, size, "%s", s);
    int n = 0;
    for (char *p = buf; *p;) {
        while (*p && isspace((unsigned char)*p)) *p++ = 0;
        if (!*p) break;
        if (n < max) word[n] = p;
        n++;
        while (*p && !isspace((unsigned char)*p)) p++;
    }
    return n;
}

static bool number(const char *s, double *out)
{
    char *end;
    double v = strtod(s, &end);
    if (end == s || *end || !isfinite(v)) return false;
    *out = v;
    return true;
}

static bool whole(const char *s, int *out)
{
    double v;
    if (!number(s, &v) || v != floor(v) || fabs(v) > 1e6) return false;
    *out = (int)v;
    return true;
}

/* SHIFT or CTRL as a modifier; 0: neither. */
static unsigned modifier(const char *name)
{
    return same(name, "SHIFT") ? MOD_SHIFT : same(name, "CTRL") ? MOD_CTRL : 0;
}

typedef struct { const char *name; int key; } KeyName;
static const KeyName key_names[] = {
    { "SPACE", KEY_SPACE }, { "ESC", KEY_ESCAPE }, { "ENTER", KEY_ENTER }, { "TAB", KEY_TAB },
    { "BACKSPACE", KEY_BACKSPACE }, { "DELETE", KEY_DELETE }, { "RIGHT", KEY_RIGHT }, { "LEFT", KEY_LEFT },
    { "DOWN", KEY_DOWN }, { "UP", KEY_UP }, { "PAGEUP", KEY_PAGE_UP }, { "PAGEDOWN", KEY_PAGE_DOWN },
    { "HOME", KEY_HOME }, { "END", KEY_END }, { "MINUS", KEY_MINUS }, { "EQUAL", KEY_EQUAL },
    { "LEFTBRACKET", KEY_LEFT_BRACKET }, { "RIGHTBRACKET", KEY_RIGHT_BRACKET }, { "BACKSLASH", KEY_BACKSLASH },
    { "SEMICOLON", KEY_SEMICOLON }, { "APOSTROPHE", KEY_APOSTROPHE }, { "COMMA", KEY_COMMA },
    { "PERIOD", KEY_PERIOD }, { "SLASH", KEY_SLASH }, { "GRAVE", KEY_GRAVE },
    { "SHIFT", KEY_LEFT_SHIFT }, { "CTRL", KEY_LEFT_CONTROL },
};

/* raylib's number for a key's name, in any case, "_" left out (PAGE_UP is PAGEUP); 0: none.
 * The bytes are read as unsigned char: the same code on the Pis, whose plain char is unsigned. */
static int key_number(const char *name)
{
    char n[24];
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
        if (*p == '_') continue;
        if (k == sizeof n - 1) return 0;
        n[k++] = (char)toupper(*p);
    }
    n[k] = 0;
    unsigned c = (unsigned char)n[0];
    if (k == 1 && c >= 'A' && c <= 'Z') return KEY_A + (int)(c - 'A');
    if (k == 1 && c >= '0' && c <= '9') return KEY_ZERO + (int)(c - '0');
    for (size_t i = 0; i < sizeof key_names / sizeof key_names[0]; i++)
        if (!strcmp(n, key_names[i].name)) return key_names[i].key;
    return 0;
}

/* "CTRL+SHIFT+TAB": the modifiers and the key. */
static bool parse_key(const char *text, int *key, unsigned *mods, char *why, size_t size)
{
    char buf[64];
    if (snprintf(buf, sizeof buf, "%s", text) >= (int)sizeof buf) return bad(why, size, "%.40s... is not a key", text);
    *mods = 0;
    char *name = buf, *plus;
    while ((plus = strchr(name, '+'))) {
        *plus = 0;
        unsigned m = modifier(name);
        if (!m) return bad(why, size, "%s: only SHIFT+ and CTRL+ go before a key", text);
        *mods |= m;
        name = plus + 1;
    }
    *key = key_number(name);
    if (!*key)
        return bad(why, size, "%s is not a key (SPACE LEFT RIGHT UP DOWN PAGEUP PAGEDOWN HOME END TAB ESC ENTER "
                   "BACKSPACE DELETE A..Z 0..9, punctuation by name, after SHIFT+ or CTRL+)", text);
    return true;
}

/* A point of the canvas from word[0] on: "X Y", or "@NAME", the centre of a GUI element.
 * *used: how many words it took. */
static bool parse_point(const TalkDeck *deck, char **word, int words, int *used, Vector2 *at, char *why, size_t size)
{
    if (words < 1) return bad(why, size, "a point is missing: X Y in canvas pixels, or @NAME");
    if (word[0][0] == '@') {
        float r[4];
        if (!talk_controls_rect(deck, word[0] + 1, r))
            return bad(why, size, "%s is not an element of the GUI (@newgame @game @color @code @pcb @detail @second "
                       "@player @slide @pause @back @next @strip @counter @auto @tick:ID)", word[0]);
        *at = (Vector2){ r[0] + r[2] / 2, r[1] + r[3] / 2 };
        *used = 1;
        return true;
    }
    double x, y;
    if (words < 2 || !number(word[0], &x) || !number(word[1], &y))
        return bad(why, size, "a point is X Y in canvas pixels, or @NAME");
    *at = (Vector2){ (float)x, (float)y };
    *used = 2;
    return true;
}

/* A shot's file: an absolute path as it is, a relative one inside $LAB_TALK_CAPTURE (else
 * build/captures/talk), whose folder is made when make_it. False: too long. */
static bool shot_path(const char *name, char *out, size_t size, bool make_it)
{
    const char *dir = getenv("LAB_TALK_CAPTURE");
    if (!dir || !*dir) dir = "build/captures/talk";
    int n = name[0] == '/' ? snprintf(out, size, "%s", name) : snprintf(out, size, "%s/%s", dir, name);
    if (n <= 0 || (size_t)n >= size) return false;
    if (make_it && name[0] != '/') {
        char part[1024];
        snprintf(part, sizeof part, "%s", dir);
        for (char *p = part + 1; *p; p++) {
            if (*p != '/') continue;
            *p = 0;
            mkdir(part, 0755);
            *p = '/';
        }
        mkdir(part, 0755);
    }
    return true;
}

/* expect KEY=VALUE, KEY!=VALUE, or for numbers KEY<V, KEY<=V, KEY>V, KEY>=V. */
static bool parse_expect(Step *s, char *why, size_t size)
{
    const char *a = s->arg;
    size_t k = strcspn(a, "=!<>");
    if (!a[k] || k == 0) return bad(why, size, "expect needs KEY=VALUE (or KEY!=VALUE, or < <= > >= and a number)");
    if (k >= KEY_CHARS || strpbrk(a, " \t")) return bad(why, size, "expect %s: a key and a value without blanks", a);
    static const struct { const char *text; int op; } ops[] = {
        { "!=", OP_NE }, { "<=", OP_LE }, { ">=", OP_GE }, { "<", OP_LT }, { ">", OP_GT }, { "=", OP_EQ },
    };
    for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
        size_t n = strlen(ops[i].text);
        if (strncmp(a + k, ops[i].text, n)) continue;
        s->op = ops[i].op;
        s->key_chars = (int)k;
        s->value = a + k + n;
        double v;
        if (s->op >= OP_LT && !number(s->value, &v)) return bad(why, size, "expect %s: %s compares numbers", a, ops[i].text);
        return true;
    }
    return bad(why, size, "expect %s: the comparison is = != < <= > or >=", a);
}

static const char *const step_words =
    "slide next prev section restart pause resume seek wait frames until shot expect log quit key move click rclick "
    "drag wheel takeover auto timer link tool game pcb";
static const char *const tool_names[TALK_TOOL_COUNT] = { "color", "game", "code", "pcb", "detail" };

/* One step from its text, checked against the deck and the GUI. False with the reason in why. */
static bool parse_step(const char *text, const TalkDeck *deck, Step *s, char *why, size_t size)
{
    memset(s, 0, sizeof *s);
    s->text = text;

    /* the step's word, with SHIFT+ or CTRL+ before a mouse step's word */
    char name_buf[32], buf[256], *w[8];
    size_t n = strcspn(text, " \t");
    if (n >= sizeof name_buf) return bad(why, size, "'%.24s...' is not a step (%s)", text, step_words);
    memcpy(name_buf, text, n);
    name_buf[n] = 0;
    const char *arg = text + n;
    while (isspace((unsigned char)*arg)) arg++;
    s->arg = arg;
    char *name = name_buf, *plus;
    while ((plus = strchr(name, '+'))) {
        *plus = 0;
        unsigned m = modifier(name);
        if (!m) return bad(why, size, "'%.*s' is not a step (%s)", (int)n, text, step_words);
        s->mods |= m;
        name = plus + 1;
    }
    bool mouse = same(name, "click") || same(name, "rclick") || same(name, "drag") || same(name, "wheel");
    if (s->mods && !mouse) return bad(why, size, "SHIFT+ and CTRL+ go before click, rclick, drag and wheel (a key: key SHIFT+TAB)");
    int words = split(arg, buf, sizeof buf, w, 8);

    /* the steps that take nothing */
    static const struct { const char *name; StepKind kind; } plain[] = {
        { "next", STEP_NEXT }, { "prev", STEP_PREV }, { "restart", STEP_RESTART }, { "pause", STEP_PAUSE },
        { "resume", STEP_RESUME }, { "log", STEP_LOG }, { "quit", STEP_QUIT },
    };
    for (size_t i = 0; i < sizeof plain / sizeof plain[0]; i++) {
        if (!same(name, plain[i].name)) continue;
        s->kind = plain[i].kind;
        return words == 0 || bad(why, size, "%s takes nothing after it", plain[i].name);
    }

    /* the steps that choose one word of a few: s->n is its place in the list */
    static const struct { const char *name; StepKind kind; const char *choice[3]; } choose[] = {
        { "takeover", STEP_TAKEOVER, { "off", "on" } }, { "auto", STEP_AUTO, { "off", "on" } },
        { "timer", STEP_TIMER, { "stop", "start", "reset" } }, { "link", STEP_LINK, { "down", "up" } },
        { "until", STEP_UNTIL_HELD, { "held", "ready" } },
    };
    for (size_t i = 0; i < sizeof choose / sizeof choose[0]; i++) {
        if (!same(name, choose[i].name)) continue;
        s->kind = choose[i].kind;
        for (int c = 0; words == 1 && c < 3 && choose[i].choice[c]; c++)
            if (same(w[0], choose[i].choice[c])) {
                s->n = c;
                if (s->kind == STEP_UNTIL_HELD && c == 1) s->kind = STEP_UNTIL_READY;
                return true;
            }
        return bad(why, size, "%s takes one of: %s %s%s%s", choose[i].name, choose[i].choice[0], choose[i].choice[1],
                   choose[i].choice[2] ? " " : "", choose[i].choice[2] ? choose[i].choice[2] : "");
    }

    if (same(name, "slide")) {
        s->kind = STEP_SLIDE;
        if (words != 1) return bad(why, size, "slide takes one slide's id");
        s->n = talk_deck_find(deck, w[0]);
        return s->n >= 0 || bad(why, size, "slide %s is not in the deck (--talk-list lists them)", w[0]);
    }
    if (same(name, "section")) {
        s->kind = STEP_SECTION;
        return (words == 1 && whole(w[0], &s->n) && s->n >= 0 && s->n < TALK_SECTIONS) ||
               bad(why, size, "section takes a section's number, 0 to %d", TALK_SECTIONS - 1);
    }
    if (same(name, "seek") || same(name, "wait")) {
        s->kind = same(name, "seek") ? STEP_SEEK : STEP_WAIT;
        return (words == 1 && number(w[0], &s->seconds) && s->seconds >= 0) ||
               bad(why, size, "%s takes seconds, 0 or more", s->kind == STEP_SEEK ? "seek" : "wait");
    }
    if (same(name, "frames")) {
        s->kind = STEP_FRAMES;
        return (words == 1 && whole(w[0], &s->n) && s->n >= 1) || bad(why, size, "frames takes a whole number, 1 or more");
    }
    if (same(name, "shot")) {
        char path[1024];
        s->kind = STEP_SHOT;
        if (!*arg) return bad(why, size, "shot takes the PNG's path");
        return shot_path(arg, path, sizeof path, false) || bad(why, size, "shot %.40s...: the path is too long", arg);
    }
    if (same(name, "expect")) {
        s->kind = STEP_EXPECT;
        return parse_expect(s, why, size);
    }
    if (same(name, "key")) {
        s->kind = STEP_KEY;
        if (words != 1) return bad(why, size, "key takes one key, like SPACE or CTRL+Q");
        return parse_key(w[0], &s->n, &s->mods, why, size);
    }
    if (same(name, "move") || same(name, "click") || same(name, "rclick")) {
        s->kind = same(name, "move") ? STEP_MOVE : STEP_CLICK;
        s->n = same(name, "rclick") ? MOUSE_BUTTON_RIGHT : MOUSE_BUTTON_LEFT;
        int used = 0;
        if (!parse_point(deck, w, words, &used, &s->from, why, size)) return false;
        return words == used || bad(why, size, "%s takes one point: X Y, or @NAME", name);
    }
    if (same(name, "drag")) {
        s->kind = STEP_DRAG;
        int a = 0, b = 0;
        if (!parse_point(deck, w, words, &a, &s->from, why, size)) return false;
        if (!parse_point(deck, w + a, words - a, &b, &s->to, why, size)) return false;
        s->seconds = DRAG_SECONDS;
        if (words == a + b) return true;
        return (words == a + b + 1 && number(w[a + b], &s->seconds) && s->seconds >= 0) ||
               bad(why, size, "drag takes two points (X Y or @NAME) and its seconds");
    }
    if (same(name, "wheel")) {
        s->kind = STEP_WHEEL;
        if (words < 1 || !whole(w[0], &s->n) || s->n == 0) return bad(why, size, "wheel takes its notches, not 0 (negative: down)");
        if (words == 1) return true;
        int used = 0;
        s->at = true;
        if (!parse_point(deck, w + 1, words - 1, &used, &s->from, why, size)) return false;
        return words == 1 + used || bad(why, size, "wheel takes its notches and one point");
    }
    if (same(name, "tool")) {
        s->kind = STEP_TOOL;
        s->n = -1;
        for (int t = 0; words == 2 && t < TALK_TOOL_COUNT; t++)
            if (same(w[0], tool_names[t])) s->n = t;
        if (s->n < 0 || !(same(w[1], "open") || same(w[1], "close")))
            return bad(why, size, "tool takes color, game, code, pcb or detail, then open or close");
        s->open = same(w[1], "open");
        return true;
    }
    if (same(name, "game") || same(name, "pcb")) {
        s->kind = same(name, "game") ? STEP_GAME : STEP_PCB;
        return *arg || bad(why, size, "%s takes the words to hand on", name);
    }
    return bad(why, size, "'%.*s' is not a step (%s)", (int)n, text, step_words);
}

/* Every step of the script, checked; false after a miss that names the step. */
static bool parse_script(void)
{
    int most = 1;
    for (const char *p = S.text; *p; p++)
        if (*p == ';' || *p == '\n') most++;
    char **start = malloc(sizeof *start * (size_t)most);
    S.step = malloc(sizeof *S.step * (size_t)most);
    if (!start || !S.step) {
        free(start);
        fail("out of memory for a script of %d steps", most);
        return false;
    }
    S.count = cut_steps(S.text, start);
    char why[300];
    for (int i = 0; i < S.count; i++) {
        if (parse_step(start[i], S.host.engine->deck, &S.step[i], why, sizeof why)) continue;
        fail("step %d of %d, \"%s\": %s", i + 1, S.count, start[i], why);
        free(start);
        return false;
    }
    free(start);
    return true;
}

/* ---- start ---- */

static bool hidden_window(void)
{
    const char *v = getenv("LAB_HIDDEN_WINDOW");
    return v && *v && atoi(v) != 0;
}

bool talk_script_init(const char *text, const TalkScriptHost *host)
{
    free(S.text);
    free(S.step);
    memset(&S, 0, sizeof S);
    S.started = -1;
    bool scripted = text && *text;
    /* the Mac's own cursor must never hover or click a button of a test run */
    if (scripted || hidden_window()) input_pointer(true, PARKED);
    if (!scripted) return false;
    S.on = true;
    if (!host || !host->engine || !host->engine->deck) {
        fail("the script has no engine to drive");
        return false;
    }
    S.host = *host;
    const char *source = text[0] == '@' ? text + 1 : "LAB_TALK_SCRIPT";
    if (text[0] == '@') S.text = read_file(text + 1);
    else if ((S.text = malloc(strlen(text) + 1))) memcpy(S.text, text, strlen(text) + 1);
    if (!S.text) {
        fail("cannot read the script %s", source);
        return false;
    }
    if (!parse_script()) return false;
    if (!input_self_test()) {
        fail("scripted input does not reach raylib: key %d was played down and raylib did not see it "
             "(is raylib built with SUPPORT_AUTOMATION_EVENTS?)", SELF_TEST_KEY);
        return false;
    }
    printf("Talk script: %s, %d steps; scripted keys reach raylib (key %d)\n", source, S.count, SELF_TEST_KEY);
    fflush(stdout);
    return true;
}

/* ---- one frame ---- */

/* SHIFT and CTRL down or up around a key or a mouse step. Down is played again on every frame
 * they must stay down: until a real keyboard has sent a key, the Pi's direct-to-display raylib
 * clears every key at each poll (SUPPORT_SSH_KEYBOARD_RPI, config.h:53; rcore_drm.c:664-667). */
static void hold_modifiers(unsigned mods, bool down)
{
    int type = down ? EVENT_KEY_DOWN : EVENT_KEY_UP;
    if (mods & MOD_SHIFT) input_event(type, KEY_LEFT_SHIFT, 0);
    if (mods & MOD_CTRL) input_event(type, KEY_LEFT_CONTROL, 0);
}

/* This frame's part of the key or mouse step being played. False once its last part is played. */
static bool play_action(void)
{
    const Step *s = S.action;
    int f = S.action_frame++;
    switch (s->kind) {
    case STEP_KEY:      /* down now, up next frame */
        if (f == 0) {
            hold_modifiers(s->mods, true);
            input_event(EVENT_KEY_DOWN, s->n, 0);
            return true;
        }
        input_event(EVENT_KEY_UP, s->n, 0);
        hold_modifiers(s->mods, false);
        return false;
    case STEP_MOVE:
        input_pointer(true, s->from);
        return false;
    case STEP_CLICK:    /* move, press, release */
        if (f == 0) {
            input_pointer(true, s->from);
            hold_modifiers(s->mods, true);
            return true;
        }
        if (f == 1) {
            hold_modifiers(s->mods, true);
            input_event(EVENT_BUTTON_DOWN, s->n, 0);
            return true;
        }
        input_event(EVENT_BUTTON_UP, s->n, 0);
        hold_modifiers(s->mods, false);
        return false;
    case STEP_WHEEL:    /* (move), turn, (the modifiers up) */
        if (s->at && f == 0) {
            input_pointer(true, s->from);
            hold_modifiers(s->mods, true);
            return true;
        }
        if (f == (s->at ? 1 : 0)) {
            hold_modifiers(s->mods, true);
            input_event(EVENT_WHEEL, 0, s->n);
            return s->mods != 0;
        }
        hold_modifiers(s->mods, false);
        return false;
    case STEP_DRAG:     /* move, press, move with the clock, release */
        if (f == 0) {
            input_pointer(true, s->from);
            hold_modifiers(s->mods, true);
            S.drag_there = false;
            return true;
        }
        if (f == 1) {
            hold_modifiers(s->mods, true);
            input_event(EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0);
            S.drag_start = S.now;
            return true;
        }
        if (S.drag_there) {
            input_event(EVENT_BUTTON_UP, MOUSE_BUTTON_LEFT, 0);
            hold_modifiers(s->mods, false);
            return false;
        } else {
            double k = s->seconds > 0 ? (S.now - S.drag_start) / s->seconds : 1;
            if (k >= 1) {
                k = 1;
                S.drag_there = true;
            }
            input_pointer(true, (Vector2){ s->from.x + (s->to.x - s->from.x) * (float)k, s->from.y + (s->to.y - s->from.y) * (float)k });
            hold_modifiers(s->mods, true);
            input_event(EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0);   /* still held (spine.md K5) */
            return true;
        }
    default:
        return false;
    }
}

/* The step's own window: through the loop's way when it has one (it keeps SOURCE CODE and PCB in
 * one slot), else the tool's. */
static void set_tool(int tool, bool open)
{
    if (S.host.tool_open) S.host.tool_open(tool, open);
    else if (S.host.tool && S.host.tool[tool]) S.host.tool[tool]->set_open(open);
    else fail("tool %s: this run has no %s window", tool_names[tool], tool_names[tool]);
}

static void run_step(const Step *s)
{
    TalkEngine *e = S.host.engine;
    printf("Talk script %.2f s: %s\n", S.now - S.started, s->text);
    fflush(stdout);
    switch (s->kind) {
    case STEP_SLIDE:       talk_goto(e, s->n); break;
    case STEP_NEXT:        talk_next(e); break;
    case STEP_PREV:        talk_prev(e); break;
    case STEP_SECTION:     talk_section(e, s->n); break;
    case STEP_RESTART:     talk_restart(e); break;
    case STEP_PAUSE:       talk_pause(e, true); break;
    case STEP_RESUME:      talk_pause(e, false); break;
    case STEP_SEEK:        talk_seek(e, s->seconds); break;
    case STEP_WAIT:        S.wait = WAIT_SECONDS; S.until = S.now + s->seconds; break;
    case STEP_FRAMES:      S.wait = WAIT_FRAMES; S.frames_left = s->n; break;
    case STEP_UNTIL_HELD:  /* a seek paused the slide: it runs on to its hold */
        S.wait = WAIT_HELD;
        S.since = S.now;
        if (e->user_paused) talk_pause(e, false);
        break;
    case STEP_UNTIL_READY: S.wait = WAIT_READY; S.since = S.now; break;
    case STEP_SHOT:        shot_path(s->arg, S.shot, sizeof S.shot, true); break;
    case STEP_EXPECT:      S.expect = s; break;
    case STEP_LOG:         S.log = true; break;
    case STEP_QUIT:        S.quit = true; break;
    case STEP_KEY: case STEP_MOVE: case STEP_CLICK: case STEP_DRAG: case STEP_WHEEL:
        S.action = s;
        S.action_frame = 0;
        if (!play_action()) S.action = NULL;
        break;
    case STEP_TAKEOVER:    talk_takeover_set(e, s->n == 1); break;
    case STEP_AUTO:        talk_set_auto(e, s->n == 1); break;
    case STEP_TIMER:       if (s->n == 2) talk_timer_reset(e); else talk_timer_run(e, s->n == 1); break;
    case STEP_LINK:
        if (S.host.link) S.host.link(s->n == 1);
        else fail("%s: this run cannot pretend the link", s->text);
        break;
    case STEP_TOOL:        set_tool(s->n, s->open); break;
    case STEP_GAME:
    case STEP_PCB: {
        const char *who = s->kind == STEP_GAME ? "game" : "pcb";
        if (!S.host.words || !S.host.words(who, s->arg))
            fail("%s: the %s does not know \"%s\"", s->text, s->kind == STEP_GAME ? "game" : "PCB window", s->arg);
        break;
    }
    }
}

/* True while the step in progress holds the script. */
static bool waiting(void)
{
    const TalkEngine *e = S.host.engine;
    switch (S.wait) {
    case WAIT_SECONDS: if (S.now < S.until) return true; break;
    case WAIT_FRAMES:  if (--S.frames_left > 0) return true; break;
    case WAIT_HELD:
    case WAIT_READY: {
        bool met = S.wait == WAIT_HELD ? e->play == TALK_HELD : e->play != TALK_WARMING;
        if (met) break;
        if (S.now - S.since > UNTIL_LIMIT)
            fail("until %s not met within %.0f s (slide %s is %s)", S.wait == WAIT_HELD ? "held" : "ready", UNTIL_LIMIT,
                 e->deck->slide[e->slide].id, e->play == TALK_RUN ? "running" : e->play == TALK_PAUSED ? "paused" : "warming");
        return true;
    }
    default: break;
    }
    S.wait = WAIT_NONE;
    return false;
}

void talk_script_begin(double now)
{
    if (!S.on || S.done) return;
    S.now = now;
    if (S.started < 0) S.started = now;
    if (S.action) {
        if (!play_action()) S.action = NULL;
        return;
    }
    if (S.wait != WAIT_NONE && waiting()) return;
    if (S.next >= S.count) {
        S.done = true;
        /* the script is over: the real mouse works again, unless no one can see the window */
        if (!hidden_window()) input_pointer(false, PARKED);
        printf("Talk script: done (%d steps)\n", S.count);
        fflush(stdout);
        return;
    }
    run_step(&S.step[S.next++]);
}

/* ---- after the frame ---- */

/* The value of key in "key=value key=value ...", into out. */
static bool state_value(const char *line, const char *key, char *out, size_t size)
{
    size_t n = strlen(key);
    for (const char *p = line; *p;) {
        while (*p == ' ') p++;
        const char *end = strchr(p, ' ');
        if (!end) end = p + strlen(p);
        if ((size_t)(end - p) > n && !strncmp(p, key, n) && p[n] == '=') {
            size_t v = (size_t)(end - p) - n - 1;
            if (v >= size) v = size - 1;
            memcpy(out, p + n + 1, v);
            out[v] = 0;
            return true;
        }
        p = end;
    }
    return false;
}

static bool compare(int op, const char *got, const char *want)
{
    if (op == OP_EQ) return !strcmp(got, want);
    if (op == OP_NE) return strcmp(got, want) != 0;
    double g, w;
    if (!number(got, &g) || !number(want, &w)) return false;
    return op == OP_LT ? g < w : op == OP_LE ? g <= w : op == OP_GT ? g > w : g >= w;
}

static void check_expect(const Step *s, const char *line)
{
    char key[KEY_CHARS], got[STATE_CHARS];
    snprintf(key, sizeof key, "%.*s", s->key_chars, s->arg);
    if (!state_value(line, key, got, sizeof got)) fail("expect %s: the state line has no %s", s->arg, key);
    else if (!compare(s->op, got, s->value)) fail("expect %s, the state line says %s=%s", s->arg, key, got);
}

void talk_script_after(void)
{
    if (!S.on) return;
    char line[STATE_CHARS] = "";
    if ((S.expect || S.log) && S.host.state) S.host.state(line, sizeof line);
    if (S.shot[0]) {
        bool saved = S.host.shot && S.host.shot(S.shot);
        if (saved) printf("Talk script: saved %s\n", S.shot);
        else fail("shot %s was not saved", S.shot);
        S.shot[0] = 0;
    }
    if (S.log) {
        printf("TALK STATE %s\n", line);
        S.log = false;
    }
    if (S.expect) {
        if (!S.host.state) fail("expect %s: the loop gives no state line", S.expect->arg);
        else check_expect(S.expect, line);
        S.expect = NULL;
    }
    fflush(stdout);
}

bool talk_script_running(void)
{
    return S.on && !S.done;
}

bool talk_script_wants_quit(void)
{
    return S.quit;
}

int talk_script_status(void)
{
    return S.status;
}

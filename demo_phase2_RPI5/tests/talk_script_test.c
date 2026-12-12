/*
 * talk_script_test.c - make check_talk_script: the talk's script runner (visual_lab/talk/
 * talk_script.c) without a window. The runner is included here, built with TALK_SCRIPT_PARSER_ONLY,
 * so every key, button, wheel turn and pointer move it would give raylib and the display is written
 * down instead, and the test reads them frame by frame. The slide engine and the deck are the real
 * ones; the loop's side (the state line, shots, the tools, the link, the game's words) is a small
 * stand-in that notes what it is asked. raylib.h is read for its key numbers only.
 *
 * It checks every step of CONTRACT.md 5.11: each parses with its arguments, and each wrong form (an
 * unknown word, a slide, key or GUI element that does not exist, a number missing or out of range,
 * too many words) stops the run at start with status 3, the step and the reason, before anything is
 * pressed. The frames of the input steps: a key down then up, with SHIFT+ and CTRL+; a click as a
 * move, a press and a release; a drag that follows the clock; the wheel with and without a point;
 * @NAME at the centre of every GUI element and tick. The same frames as raylib's state after them,
 * polled as on this Mac and as on the Pi's direct-to-display raylib (buttons read from the device,
 * keys cleared): each step must mean the same on both. The pointer parked while a script runs and in
 * a hidden run; the self-test with key 313; the engine steps; wait, frames, until and until's 60 s;
 * shot, expect with each comparison, log, quit; one step a frame; comments, blank steps and a script
 * read from a file. Last, what a frame of the runner costs.
 */
#define TALK_SCRIPT_PARSER_ONLY 1
#include "visual_lab/talk/talk_script.c"

#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* stderr: the runner's own lines (one a step) go to /dev/null while the checks run */
static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

#define TEST_DIR "build/talk_script_test_files"   /* the test's own files: the shots' folder, a script file */

/* ---- the loop's side ---- */

static TalkEngine engine;
static double clock_now;                     /* the frames' clock, seconds */
static int tool_opened[TALK_TOOL_COUNT], tool_closed[TALK_TOOL_COUNT];
static bool tool_open_now[TALK_TOOL_COUNT];
static int link_calls;
static bool link_said;
static int shots;
static bool shots_work;
static char shot_asked[1024];
static char words_heard[400];
static bool words_known;
static int state_calls;

static void host_tool_open(int tool, bool open)
{
    if (tool < 0 || tool >= TALK_TOOL_COUNT) return;
    if (open) tool_opened[tool]++;
    else tool_closed[tool]++;
    tool_open_now[tool] = open;
}

/* The loop's state line (talk_loop.inc writes the same keys), from the engine and the stand-in tools. */
static void host_state(char *out, size_t size)
{
    const TalkSlide *s = &engine.deck->slide[engine.slide];
    const char *play = engine.play == TALK_RUN ? "run" : engine.play == TALK_HELD ? "held" : engine.play == TALK_PAUSED ? "paused" : "warming";
    state_calls++;
    snprintf(out, size, "slide=%s slide_n=%d play=%s covered=%d second=%s available=%d timer=%d auto=%d "
             "tool.color=%d tool.game=%d tool.code=%d tool.pcb=%d tool.detail=%d code.open=%d pcb.board=- pcb.tab=board",
             s->id, engine.slide + 1, play, engine.covered ? 1 : 0, engine.second_slide ? "slide" : "player",
             talk_takeover_available(&engine) ? 1 : 0, (int)engine.elapsed, engine.automatic ? 1 : 0,
             tool_open_now[0], tool_open_now[1], tool_open_now[2], tool_open_now[3], tool_open_now[4], tool_open_now[2]);
}

static bool host_shot(const char *path)
{
    shots++;
    snprintf(shot_asked, sizeof shot_asked, "%s", path);
    return shots_work;
}

static void host_link(bool up)
{
    link_calls++;
    link_said = up;
    talk_set_link(&engine, up);
}

static bool host_words(const char *who, const char *rest)
{
    snprintf(words_heard, sizeof words_heard, "%s|%s", who, rest);
    return words_known;
}

/* The engine as the loop starts it (every page 5 s long, as the stub pages; the video 30 s), the
 * stand-ins reset, then the script. */
static bool start(const char *script)
{
    const TalkDeck *deck = talk_deck();
    talk_engine_init(&engine, deck, 0);
    for (int i = 0; i < deck->count; i++) {
        TalkTiming t = engine.timing[i];
        if (deck->slide[i].kind == TALK_PAGE) t.end[0] = 5;
        if (deck->slide[i].kind == TALK_VIDEO) t.end[0] = 30;
        talk_engine_set_timing(&engine, i, &t);
    }
    memset(tool_opened, 0, sizeof tool_opened);
    memset(tool_closed, 0, sizeof tool_closed);
    memset(tool_open_now, 0, sizeof tool_open_now);
    link_calls = shots = state_calls = 0;
    link_said = false;
    shots_work = true;
    words_known = true;
    shot_asked[0] = words_heard[0] = 0;
    recorded_count = 0;
    recorded_pointer_on = false;
    recorded_pointer = (Vector2){ 0, 0 };
    clock_now = 1000;
    TalkScriptHost host = { &engine, NULL, host_tool_open, host_state, host_shot, host_link, host_words };
    return talk_script_init(script, &host);
}

typedef struct { RecordedEvent event[32]; int count; Vector2 pointer; } Frame;

/* One frame of the loop: the script first, the engine, then the frame's end. What it played. */
static Frame frame(double dt)
{
    recorded_count = 0;
    talk_script_begin(clock_now);
    talk_update(&engine, dt, dt, 1, true);
    talk_script_after();
    clock_now += dt;
    Frame f;
    memcpy(f.event, recorded, sizeof f.event);
    f.count = recorded_count;
    f.pointer = recorded_pointer;
    return f;
}

static bool events_are(const Frame *f, const RecordedEvent *want, int n)
{
    if (f->count != n) return false;
    for (int i = 0; i < n; i++)
        if (f->event[i].type != want[i].type || f->event[i].a != want[i].a || f->event[i].b != want[i].b) return false;
    return true;
}

#define EVENTS(...) (RecordedEvent[]){ __VA_ARGS__ }, (int)(sizeof((RecordedEvent[]){ __VA_ARGS__ }) / sizeof(RecordedEvent))

static bool at_point(Vector2 p, float x, float y)
{
    return fabsf(p.x - x) < 1e-3f && fabsf(p.y - y) < 1e-3f;
}

static int at(const char *id)
{
    return talk_deck_find(talk_deck(), id);
}

/* The centre of a GUI element, from talk_controls_rect itself. */
static Vector2 centre(const char *name)
{
    float r[4] = { 0, 0, 0, 0 };
    talk_controls_rect(talk_deck(), name, r);
    return (Vector2){ r[0] + r[2] / 2, r[1] + r[3] / 2 };
}

/* ---- the script is checked at start ---- */

static void refused(const char *script, const char *reason)
{
    bool ok = start(script);
    CHECK(!ok && talk_script_status() == 3 && talk_script_wants_quit() && !talk_script_running() && strstr(S.why, reason),
          "\"%s\" is refused at start for \"%s\" (%s, status %d: %s)", script, reason, ok ? "accepted" : "refused",
          talk_script_status(), S.why);
    Frame f = frame(1.0 / 60);
    CHECK(f.count == 0 && engine.slide == 0, "\"%s\": nothing is played after the refusal", script);
}

static void accepted(const char *script)
{
    bool ok = start(script);
    CHECK(ok && talk_script_status() == 0 && talk_script_running(), "\"%s\" is accepted (%s)", script, S.why);
}

static void test_refused(void)
{
    refused("kye SPACE", "'kye' is not a step");
    refused("next; kye SPACE; log", "step 2 of 3, \"kye SPACE\"");
    refused("next 2", "next takes nothing");
    refused("log now", "log takes nothing");
    refused("quit 0", "quit takes nothing");
    refused("slide", "slide takes one slide's id");
    refused("slide nothing_here", "slide nothing_here is not in the deck");
    refused("slide title sys_blocks", "slide takes one slide's id");
    refused("section 7", "section takes a section's number, 0 to 6");
    refused("section -1", "0 to 6");
    refused("section two", "0 to 6");
    refused("section 1.5", "0 to 6");
    refused("seek", "seek takes seconds");
    refused("seek -1", "seek takes seconds, 0 or more");
    refused("seek soon", "seek takes seconds");
    refused("wait", "wait takes seconds");
    refused("wait -0.5", "wait takes seconds, 0 or more");
    refused("wait 1 2", "wait takes seconds");
    refused("wait inf", "wait takes seconds");
    refused("frames 0", "frames takes a whole number, 1 or more");
    refused("frames 2.5", "frames takes a whole number");
    refused("frames", "frames takes a whole number");
    refused("until", "until takes one of: held ready");
    refused("until done", "until takes one of: held ready");
    refused("shot", "shot takes the PNG's path");
    refused("expect", "expect needs KEY=VALUE");
    refused("expect slide", "expect needs KEY=VALUE");
    refused("expect =title", "expect needs KEY=VALUE");
    refused("expect slide = title", "without blanks");
    refused("expect timer>=soon", ">= compares numbers");
    refused("expect timer<", "< compares numbers");
    refused("expect timer!3", "the comparison is");
    refused("key", "key takes one key");
    refused("key SPACE ENTER", "key takes one key");
    refused("key F5", "F5 is not a key");
    refused("key ALT+Q", "only SHIFT+ and CTRL+ go before a key");
    refused("key SHIFT+", "SHIFT+ is not a key");
    refused("key QQ", "QQ is not a key");
    refused("move", "a point is missing");
    refused("move 10", "a point is X Y");
    refused("move 10 20 30", "move takes one point");
    refused("click a b", "a point is X Y");
    refused("click @nothing", "@nothing is not an element of the GUI");
    refused("click @", "@ is not an element of the GUI");
    refused("click @tick:nothing", "@tick:nothing is not an element");
    refused("rclick @next 5", "rclick takes one point");
    refused("SHIFT+key A", "SHIFT+ and CTRL+ go before click, rclick, drag and wheel");
    refused("SHIFT+move 1 2", "SHIFT+ and CTRL+ go before click");
    refused("ALT+click 1 2", "'ALT+click' is not a step");
    refused("drag 1 2 3", "a point is X Y");
    refused("drag 1 2 3 4 -1", "drag takes two points");
    refused("drag 1 2 3 4 5 6", "drag takes two points");
    refused("drag @next", "a point is missing");
    refused("wheel", "wheel takes its notches");
    refused("wheel 0", "not 0");
    refused("wheel 1.5", "wheel takes its notches");
    refused("wheel 2 10", "a point is X Y");
    refused("wheel 2 @next 3", "wheel takes its notches and one point");
    refused("takeover", "takeover takes one of: off on");
    refused("takeover yes", "takeover takes one of: off on");
    refused("auto 1", "auto takes one of: off on");
    refused("timer go", "timer takes one of: stop start reset");
    refused("link on", "link takes one of: down up");
    refused("tool", "tool takes color, game, code, pcb or detail");
    refused("tool code", "tool takes color");
    refused("tool board open", "tool takes color");
    refused("tool code shut", "then open or close");
    refused("game", "game takes the words to hand on");
    refused("pcb", "pcb takes the words to hand on");
    refused("a_step_word_much_longer_than_thirty_two_letters x", "is not a step");
    refused("@missing_file_of_the_test.talk", "cannot read the script missing_file_of_the_test.talk");

    /* and their right forms */
    accepted("next; prev; restart; pause; resume; log; quit");
    accepted("slide title; slide finale; section 0; section 6; seek 0; seek 2.5; wait 0; wait 0.25; frames 1; frames 30");
    accepted("until held; until ready; until HELD");
    accepted("shot a.png; shot /no/such/folder/b.png; shot with space.png");
    accepted("expect slide=title; expect slide!=finale; expect timer<1; expect timer<=0; expect timer>-1; expect timer>=0; "
             "expect code.file=a=b; expect code.find=");
    accepted("key space; key Ctrl+q; key SHIFT+ctrl+TAB; key page_up; key PAGEDOWN; key a; key 7; key SHIFT; key CTRL");
    accepted("move 1 2; move -1000 -1000; click 10.5 20.25; click @next; rclick @code; click @tick:bot_tt; SHIFT+click @auto; "
             "CTRL+SHIFT+click 5 5");
    accepted("drag 1 2 3 4; drag 1 2 3 4 0; drag @back @next 2; drag @back 300 400; drag 300 400 @next 0.5; SHIFT+drag 1 2 3 4");
    accepted("wheel 3; wheel -2; wheel 1 @code; wheel -4 100 200; SHIFT+wheel 2; CTRL+wheel 1 @next");
    accepted("takeover on; takeover off; auto on; auto off; timer start; timer stop; timer reset; link up; link down");
    accepted("tool color open; tool game close; tool code open; tool pcb close; tool detail open; tool CODE Open");
    accepted("game new; game think 2; pcb board rfid; pcb tab bom");
}

/* ---- what each step reads ---- */

static void test_parsed(void)
{
    /* every key of the contract's list and the others, by raylib's own number */
    static const struct { const char *name; int key; } keys[] = {
        { "SPACE", KEY_SPACE }, { "LEFT", KEY_LEFT }, { "RIGHT", KEY_RIGHT }, { "UP", KEY_UP }, { "DOWN", KEY_DOWN },
        { "PAGEUP", KEY_PAGE_UP }, { "PAGEDOWN", KEY_PAGE_DOWN }, { "HOME", KEY_HOME }, { "END", KEY_END },
        { "TAB", KEY_TAB }, { "ESC", KEY_ESCAPE }, { "ENTER", KEY_ENTER }, { "BACKSPACE", KEY_BACKSPACE },
        { "DELETE", KEY_DELETE }, { "MINUS", KEY_MINUS }, { "EQUAL", KEY_EQUAL }, { "LEFT_BRACKET", KEY_LEFT_BRACKET },
        { "RIGHTBRACKET", KEY_RIGHT_BRACKET }, { "BACKSLASH", KEY_BACKSLASH }, { "SEMICOLON", KEY_SEMICOLON },
        { "APOSTROPHE", KEY_APOSTROPHE }, { "COMMA", KEY_COMMA }, { "PERIOD", KEY_PERIOD }, { "SLASH", KEY_SLASH },
        { "GRAVE", KEY_GRAVE }, { "SHIFT", KEY_LEFT_SHIFT }, { "CTRL", KEY_LEFT_CONTROL }, { "page_down", KEY_PAGE_DOWN },
    };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char script[64];
        snprintf(script, sizeof script, "key %s", keys[i].name);
        start(script);
        CHECK(S.count == 1 && S.step[0].kind == STEP_KEY && S.step[0].n == keys[i].key && S.step[0].mods == 0,
              "key %s is raylib's %d (got %d)", keys[i].name, keys[i].key, S.count ? S.step[0].n : -1);
    }
    int letters = 0, digits = 0;
    for (char c = 'A'; c <= 'Z'; c++) {
        char script[16];
        snprintf(script, sizeof script, "key %c", (c - 'A') % 2 ? c : c + 32);   /* both cases */
        start(script);
        letters += S.count == 1 && S.step[0].n == KEY_A + (c - 'A');
    }
    for (char c = '0'; c <= '9'; c++) {
        char script[16];
        snprintf(script, sizeof script, "key %c", c);
        start(script);
        digits += S.count == 1 && S.step[0].n == KEY_ZERO + (c - '0');
    }
    CHECK(letters == 26 && digits == 10, "A..Z and 0..9 are raylib's numbers, in either case (%d, %d)", letters, digits);

    start("key CTRL+Q; key shift+tab; key Ctrl+Shift+Z; key SHIFT+CTRL+SHIFT+1");
    CHECK(S.step[0].n == KEY_Q && S.step[0].mods == MOD_CTRL, "CTRL+Q: Q with Ctrl");
    CHECK(S.step[1].n == KEY_TAB && S.step[1].mods == MOD_SHIFT, "shift+tab: Tab with Shift");
    CHECK(S.step[2].n == KEY_Z && S.step[2].mods == (MOD_CTRL | MOD_SHIFT), "Ctrl+Shift+Z: both");
    CHECK(S.step[3].n == KEY_ONE && S.step[3].mods == (MOD_CTRL | MOD_SHIFT), "a modifier named twice is held once");

    /* @NAME: the centre of every element of the contract's list, and of every tick */
    static const char *const names[] = { "newgame", "game", "color", "code", "pcb", "detail", "second", "player", "slide",
                                         "pause", "back", "next", "strip", "counter", "auto" };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        char script[64];
        snprintf(script, sizeof script, "click @%s", names[i]);
        start(script);
        Vector2 c = centre(names[i]);
        CHECK(S.count == 1 && S.step[0].kind == STEP_CLICK && at_point(S.step[0].from, c.x, c.y) && c.x > 0 && c.y > 0,
              "click @%s lands at its centre %.1f,%.1f", names[i], c.x, c.y);
    }
    CHECK(at_point(centre("code"), 808 + 76, 25 + 23) && at_point(centre("next"), 1392 + 36, 1136 + 27),
          "SOURCE CODE's centre is 884,48 and NEXT's 1428,1163 (CONTRACT.md 5.4; the footer without the timer, 2026-12-06)");
    CHECK(!start("click @timer"), "click @timer is refused: the talk timer has no place on the CRT since 2026-12-06");
    const TalkDeck *deck = talk_deck();
    int ticks = 0;
    for (int i = 0; i < deck->count; i++) {
        char script[64], name[48];
        snprintf(script, sizeof script, "click @tick:%s", deck->slide[i].id);
        snprintf(name, sizeof name, "tick:%s", deck->slide[i].id);
        start(script);
        Vector2 c = centre(name);
        ticks += S.count == 1 && at_point(S.step[0].from, c.x, c.y) && c.y > 1156 && c.y < 1184 && c.x > 108 && c.x < 1380;
    }
    CHECK(ticks == deck->count, "every one of the %d ticks: its centre, inside the strip (%d)", deck->count, ticks);

    start("rclick 3 4; click 3 4; SHIFT+click @auto; drag @back @next 2; drag 1 2 3 4; wheel -3 @code; wheel 2; CTRL+wheel 1");
    CHECK(S.step[0].n == MOUSE_BUTTON_RIGHT && S.step[1].n == MOUSE_BUTTON_LEFT, "rclick: the right button, click: the left");
    CHECK(S.step[2].mods == MOD_SHIFT && at_point(S.step[2].from, centre("auto").x, centre("auto").y), "SHIFT+click @auto");
    CHECK(at_point(S.step[3].from, centre("back").x, centre("back").y) && at_point(S.step[3].to, centre("next").x, centre("next").y) &&
          S.step[3].seconds == 2, "drag @back @next 2: from BACK to NEXT in 2 s");
    CHECK(at_point(S.step[4].from, 1, 2) && at_point(S.step[4].to, 3, 4) && S.step[4].seconds == DRAG_SECONDS,
          "drag 1 2 3 4: %.1f s when no length is given", DRAG_SECONDS);
    CHECK(S.step[5].n == -3 && S.step[5].at && at_point(S.step[5].from, centre("code").x, centre("code").y),
          "wheel -3 @code: three notches down over SOURCE CODE");
    CHECK(S.step[6].n == 2 && !S.step[6].at && S.step[7].mods == MOD_CTRL, "wheel 2 where the pointer is; CTRL+wheel");

    start("slide bot_tt; section 5; seek 2.5; wait 0.25; frames 3; tool pcb open; tool detail close; timer reset; link up");
    CHECK(S.step[0].n == at("bot_tt") && S.step[1].n == 5 && S.step[2].seconds == 2.5 && S.step[3].seconds == 0.25 &&
          S.step[4].n == 3, "the numbers of slide, section, seek, wait, frames");
    CHECK(S.step[5].n == TALK_TOOL_PCB && S.step[5].open && S.step[6].n == TALK_TOOL_DETAIL && !S.step[6].open,
          "tool pcb open, tool detail close");
    CHECK(S.step[7].kind == STEP_TIMER && S.step[7].n == 2 && S.step[8].kind == STEP_LINK && S.step[8].n == 1, "timer reset; link up");

    start("expect slide=title; expect timer>=3; expect play!=held; expect code.file=a=b");
    CHECK(S.step[0].op == OP_EQ && S.step[0].key_chars == 5 && !strcmp(S.step[0].value, "title"), "slide=title");
    CHECK(S.step[1].op == OP_GE && S.step[1].key_chars == 5 && !strcmp(S.step[1].value, "3"), "timer>=3");
    CHECK(S.step[2].op == OP_NE && !strcmp(S.step[2].value, "held"), "play!=held");
    CHECK(S.step[3].op == OP_EQ && S.step[3].key_chars == 9 && !strcmp(S.step[3].value, "a=b"), "the first = splits key and value");

    /* comments, blank steps, ";" and new lines, CRLF */
    start("# a comment; not a step\n  next ;; ; # after a step\n\n\tprev  \r\nlog # the end; quit\n#! pair\n");
    CHECK(S.count == 3 && S.step[0].kind == STEP_NEXT && S.step[1].kind == STEP_PREV && S.step[2].kind == STEP_LOG &&
          !strcmp(S.step[1].text, "prev"), "comments run to the end of their line; blanks and empty steps go (%d steps)", S.count);
    start("key A # a comment; key B");
    CHECK(S.count == 1, "a ';' inside a comment does not start a step");
    start("shot  my picture.png ");
    CHECK(S.count == 1 && !strcmp(S.step[0].arg, "my picture.png"), "a shot's path is the rest of the step, trimmed");
}

/* ---- the frames of the input steps ---- */

static void test_input_frames(void)
{
    const double dt = 1.0 / 60;
    Frame f;

    start("key SPACE; log");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_SPACE, 0 })), "key SPACE: down in its first frame");
    CHECK(engine.slide == 0, "the runner only plays the key: the program's GUI reads it");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_UP, KEY_SPACE, 0 })) && S.next == 1, "... up in the next, and the script waits");
    f = frame(dt);
    CHECK(f.count == 0 && S.next == 2 && state_calls == 1, "the next step on the frame after the release");

    start("key CTRL+Q");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_CONTROL, 0 }, { EVENT_KEY_DOWN, KEY_Q, 0 })),
          "CTRL+Q: Ctrl and Q down in one frame");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_UP, KEY_Q, 0 }, { EVENT_KEY_UP, KEY_LEFT_CONTROL, 0 })), "... Q and Ctrl up");

    start("key ctrl+SHIFT+tab");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 }, { EVENT_KEY_DOWN, KEY_LEFT_CONTROL, 0 },
                                { EVENT_KEY_DOWN, KEY_TAB, 0 })), "Ctrl+Shift+Tab: both modifiers and Tab down");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_UP, KEY_TAB, 0 }, { EVENT_KEY_UP, KEY_LEFT_SHIFT, 0 },
                                { EVENT_KEY_UP, KEY_LEFT_CONTROL, 0 })), "... and up");

    start("key DOWN; key DOWN");
    int downs = 0, ups = 0, frames = 0;
    for (; talk_script_running() && frames < 10; frames++) {
        f = frame(dt);
        for (int i = 0; i < f.count; i++) {
            downs += f.event[i].type == EVENT_KEY_DOWN && f.event[i].a == KEY_DOWN;
            ups += f.event[i].type == EVENT_KEY_UP && f.event[i].a == KEY_DOWN;
        }
    }
    CHECK(downs == 2 && ups == 2 && frames == 5, "a key twice: down, up, down, up (two presses; %d frames)", frames);

    Vector2 next = centre("next");
    start("click @next; log");
    f = frame(dt);
    CHECK(f.count == 0 && at_point(f.pointer, next.x, next.y) && recorded_pointer_on, "click @next: the pointer moves there first");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })), "... then the left button goes down");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_UP, MOUSE_BUTTON_LEFT, 0 })) && S.next == 1, "... and up");
    f = frame(dt);
    CHECK(f.count == 0 && S.next == 2 && at_point(f.pointer, next.x, next.y), "the pointer stays where it clicked");

    start("rclick 640 480");
    f = frame(dt);
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_DOWN, MOUSE_BUTTON_RIGHT, 0 })), "rclick: the right button");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_UP, MOUSE_BUTTON_RIGHT, 0 })), "... down and up");

    Vector2 automatic = centre("auto");
    start("SHIFT+click @auto");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 })) && at_point(f.pointer, automatic.x, automatic.y),
          "SHIFT+click @auto: Shift down as the pointer arrives");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 }, { EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })),
          "... the press with Shift held (pressed again: the Pi's raylib may clear keys at each poll)");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_UP, MOUSE_BUTTON_LEFT, 0 }, { EVENT_KEY_UP, KEY_LEFT_SHIFT, 0 })),
          "... the release, and Shift up");

    start("move 12 34; log");
    f = frame(dt);
    CHECK(f.count == 0 && at_point(f.pointer, 12, 34), "move: the pointer only");
    f = frame(dt);
    CHECK(S.next == 2 && state_calls == 1, "move takes one frame");

    start("wheel 3; log");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_WHEEL, 0, 3 })), "wheel 3: three notches in one frame, where the pointer is");
    f = frame(dt);
    CHECK(S.next == 2, "... one frame");

    Vector2 code = centre("code");
    start("wheel -2 @code; log");
    f = frame(dt);
    CHECK(f.count == 0 && at_point(f.pointer, code.x, code.y), "wheel -2 @code: the pointer first");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_WHEEL, 0, -2 })), "... then the turn");
    f = frame(dt);
    CHECK(S.next == 2 && f.count == 0, "... two frames");

    start("SHIFT+wheel 4 100 200; log");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 })) && at_point(f.pointer, 100, 200), "SHIFT+wheel: Shift, the pointer");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 }, { EVENT_WHEEL, 0, 4 })), "... the turn with Shift held");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_UP, KEY_LEFT_SHIFT, 0 })), "... Shift up");
    f = frame(dt);
    CHECK(S.next == 2, "... three frames");

    start("CTRL+wheel -1");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_CONTROL, 0 }, { EVENT_WHEEL, 0, -1 })), "CTRL+wheel without a point: one frame turns");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_UP, KEY_LEFT_CONTROL, 0 })), "... the next lets Ctrl go");

    /* a drag follows the clock: 1 s at 4 frames a second */
    start("drag 100 100 300 500 1; log");
    f = frame(0.25);
    CHECK(f.count == 0 && at_point(f.pointer, 100, 100), "drag: the pointer at its start");
    f = frame(0.25);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })) && at_point(f.pointer, 100, 100), "... pressed there");
    static const float path[4][2] = { { 150, 200 }, { 200, 300 }, { 250, 400 }, { 300, 500 } };
    int on_path = 0;
    for (int i = 0; i < 4; i++) {
        f = frame(0.25);
        on_path += events_are(&f, EVENTS({ EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })) && at_point(f.pointer, path[i][0], path[i][1]);
    }
    CHECK(on_path == 4, "... moves a quarter of the way each 0.25 s, the button held down every frame (%d of 4)", on_path);
    f = frame(0.25);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_UP, MOUSE_BUTTON_LEFT, 0 })) && at_point(f.pointer, 300, 500), "... released at its end");
    f = frame(0.25);
    CHECK(S.next == 2 && state_calls == 1, "... then the next step");

    start("SHIFT+drag 10 10 20 30 0; log");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 })), "SHIFT+drag in no time: Shift down");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 }, { EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })),
          "... pressed with Shift held");
    f = frame(dt);
    CHECK(at_point(f.pointer, 20, 30) && events_are(&f, EVENTS({ EVENT_KEY_DOWN, KEY_LEFT_SHIFT, 0 },
          { EVENT_BUTTON_DOWN, MOUSE_BUTTON_LEFT, 0 })), "... at its end at once, Shift and the button still held");
    f = frame(dt);
    CHECK(events_are(&f, EVENTS({ EVENT_BUTTON_UP, MOUSE_BUTTON_LEFT, 0 }, { EVENT_KEY_UP, KEY_LEFT_SHIFT, 0 })), "... released, Shift up");

    int drag_frames = 0;
    start("drag 0 0 100 0; log");
    while (S.next < 2 && drag_frames < 200) {
        frame(dt);
        drag_frames++;
    }
    CHECK(drag_frames >= 34 && drag_frames <= 35, "a drag without a length takes 0.5 s: move, press, 30 frames of travel "
          "at 60 a second, release, then the next step (%d)", drag_frames);
}

/* ---- the same frames as raylib sees them, on this Mac and on the Pi ----
 * raylib's key and button state after each frame's events, and in the frame before. The end of a
 * frame is a poll: on this Mac (GLFW) the state stays as the events left it; on the Pi's
 * direct-to-display raylib every button is read again from the device (none pressed here:
 * rcore_drm.c:682-687) and, until a real keyboard has sent a key, every key is cleared
 * (SUPPORT_SSH_KEYBOARD_RPI, rcore_drm.c:664-667, 1238-1242). A step must mean the same on both. */
typedef struct { bool key[512], key_before[512], button[3], button_before[3]; } RaylibInput;

static void raylib_events(RaylibInput *in, const Frame *f)
{
    for (int i = 0; i < f->count; i++) {
        const RecordedEvent *e = &f->event[i];
        if ((e->type == EVENT_KEY_DOWN || e->type == EVENT_KEY_UP) && e->a >= 0 && e->a < 512) in->key[e->a] = e->type == EVENT_KEY_DOWN;
        if ((e->type == EVENT_BUTTON_DOWN || e->type == EVENT_BUTTON_UP) && e->a >= 0 && e->a < 3) in->button[e->a] = e->type == EVENT_BUTTON_DOWN;
    }
}

static void raylib_poll(RaylibInput *in, bool pi)
{
    memcpy(in->key_before, in->key, sizeof in->key);
    memcpy(in->button_before, in->button, sizeof in->button);
    if (pi) {
        memset(in->key, 0, sizeof in->key);
        memset(in->button, 0, sizeof in->button);
    }
}

/* What a step does as the program reads it: per frame, the left button's press, its hold, and Shift
 * and Ctrl held; the key's presses. */
typedef struct { int presses, release_frame, key_presses; int pressed_with_shift, pressed_with_ctrl, held_frames, key_with_ctrl; } Seen;

static Seen raylib_sees(const char *script, int key, bool pi, double dt)
{
    Seen seen = { 0 };
    RaylibInput in = { 0 };
    start(script);
    for (int n = 0; n < 200 && talk_script_running(); n++) {
        Frame f = frame(dt);
        raylib_events(&in, &f);
        bool pressed = in.button[0] && !in.button_before[0];
        seen.presses += pressed;
        seen.pressed_with_shift += pressed && in.key[KEY_LEFT_SHIFT];
        seen.pressed_with_ctrl += pressed && in.key[KEY_LEFT_CONTROL];
        seen.held_frames += in.button[0] && in.button_before[0];
        if (!in.button[0] && in.button_before[0] && !seen.release_frame) seen.release_frame = n;
        if (key && in.key[key] && !in.key_before[key]) {
            seen.key_presses++;
            seen.key_with_ctrl += in.key[KEY_LEFT_CONTROL];
        }
        raylib_poll(&in, pi);
    }
    return seen;
}

static void test_mac_and_pi(void)
{
    for (int pi = 0; pi < 2; pi++) {
        const char *where = pi ? "on the Pi's DRM raylib" : "on this Mac";
        Seen s = raylib_sees("SHIFT+click @auto", 0, pi, 1.0 / 60);
        CHECK(s.presses == 1 && s.pressed_with_shift == 1, "SHIFT+click %s: one press, with Shift down (%d, %d)", where,
              s.presses, s.pressed_with_shift);
        s = raylib_sees("CTRL+click 5 5", 0, pi, 1.0 / 60);
        CHECK(s.presses == 1 && s.pressed_with_ctrl == 1, "CTRL+click %s: one press, with Ctrl down", where);
        s = raylib_sees("click @next", 0, pi, 1.0 / 60);
        CHECK(s.presses == 1 && s.held_frames == 0 && s.release_frame == 2, "click %s: pressed one frame, released the next", where);
        s = raylib_sees("drag 0 0 100 0 0.25", 0, pi, 1.0 / 60);
        CHECK(s.presses == 1 && s.held_frames >= 15 && s.release_frame > 15, "drag %s: one press, held while it moves "
              "(%d frames), then released", where, s.held_frames);
        s = raylib_sees("SHIFT+drag 0 0 100 0 0.25", 0, pi, 1.0 / 60);
        CHECK(s.presses == 1 && s.pressed_with_shift == 1, "SHIFT+drag %s: pressed with Shift down", where);
        s = raylib_sees("key CTRL+Q", KEY_Q, pi, 1.0 / 60);
        CHECK(s.key_presses == 1 && s.key_with_ctrl == 1, "CTRL+Q %s: Q pressed once, with Ctrl down", where);
        s = raylib_sees("key DOWN; key DOWN", KEY_DOWN, pi, 1.0 / 60);
        CHECK(s.key_presses == 2, "key DOWN twice %s: two presses (%d)", where, s.key_presses);
    }
    /* and Shift through a Shift+wheel at a point: down in the frame that turns, on both */
    for (int pi = 0; pi < 2; pi++) {
        RaylibInput in = { 0 };
        int turns_with_shift = 0;
        start("SHIFT+wheel 3 @code");
        for (int n = 0; n < 10 && talk_script_running(); n++) {
            Frame f = frame(1.0 / 60);
            raylib_events(&in, &f);
            for (int i = 0; i < f.count; i++) turns_with_shift += f.event[i].type == EVENT_WHEEL && in.key[KEY_LEFT_SHIFT];
            raylib_poll(&in, pi);
        }
        CHECK(turns_with_shift == 1, "SHIFT+wheel at a point %s: the turn with Shift down", pi ? "on the Pi" : "on this Mac");
    }
}

/* ---- the pointer, the self-test ---- */

static void test_pointer_and_self_test(void)
{
    unsetenv("LAB_HIDDEN_WINDOW");
    start("log");
    CHECK(recorded_pointer_on && at_point(recorded_pointer, PARKED.x, PARKED.y), "a script parks the pointer at -1000,-1000");
    start(NULL);
    CHECK(!recorded_pointer_on && !talk_script_running() && talk_script_status() == 0, "no script, a window on show: the real pointer");
    start("");
    CHECK(!recorded_pointer_on && !S.on, "an empty LAB_TALK_SCRIPT is no script");
    setenv("LAB_HIDDEN_WINDOW", "1", 1);
    start(NULL);
    CHECK(recorded_pointer_on && at_point(recorded_pointer, PARKED.x, PARKED.y) && talk_script_status() == 0,
          "no script, a hidden window: the pointer is parked too");
    setenv("LAB_HIDDEN_WINDOW", "0", 1);
    start(NULL);
    CHECK(!recorded_pointer_on, "LAB_HIDDEN_WINDOW=0 is a window on show");
    unsetenv("LAB_HIDDEN_WINDOW");

    start("click 5 6; frames 3; log");
    for (int i = 0; i < 6; i++) frame(1.0 / 60);
    CHECK(at_point(recorded_pointer, 5, 6), "after a click the pointer stays put, as a mouse does");
    /* the last step run: the device's pointer works again (it once stayed parked for the whole run) */
    for (int i = 0; i < 4; i++) frame(1.0 / 60);
    CHECK(!talk_script_running() && !recorded_pointer_on, "after the last step the real pointer works again");
    setenv("LAB_HIDDEN_WINDOW", "1", 1);
    start("click 5 6; frames 3; log");
    for (int i = 0; i < 6; i++) frame(1.0 / 60);
    CHECK(talk_script_running() && recorded_pointer_on, "a hidden run: the script's pointer while it runs");
    for (int i = 0; i < 4; i++) frame(1.0 / 60);
    CHECK(!talk_script_running() && recorded_pointer_on && at_point(recorded_pointer, 5, 6),
          "a hidden run keeps the script's pointer after its last step");
    unsetenv("LAB_HIDDEN_WINDOW");

    /* the self-test: a script whose keys would reach nothing does not run */
    const TalkDeck *deck = talk_deck();
    talk_engine_init(&engine, deck, 0);
    recorded_keys_work = false;
    recorded_count = 0;
    TalkScriptHost host = { &engine, NULL, host_tool_open, host_state, host_shot, host_link, host_words };
    bool ok = talk_script_init("key SPACE; quit", &host);
    CHECK(!ok && talk_script_status() == 3 && talk_script_wants_quit() && strstr(S.why, "key 313"),
          "the self-test fails: the run stops at once and names key 313 (%s)", S.why);
    recorded_keys_work = true;
    ok = talk_script_init("key SPACE; quit", &host);
    CHECK(ok && talk_script_status() == 0, "the self-test passes: the script runs");
    ok = talk_script_init("log", &(TalkScriptHost){ .engine = NULL });
    CHECK(!ok && talk_script_status() == 3 && strstr(S.why, "no engine"), "a host without an engine: refused");
}

/* ---- the steps that act on the engine and the loop ---- */

static void test_engine_and_loop_steps(void)
{
    const double dt = 1.0 / 60;
    start("slide bot_tt; next; prev; section 3; restart; pause; resume; seek 2.5");
    frame(dt);
    CHECK(engine.slide == at("bot_tt"), "slide bot_tt");
    frame(dt);
    CHECK(engine.slide == at("bot_deepening"), "next");
    frame(dt);
    CHECK(engine.slide == at("bot_tt"), "prev");
    frame(dt);
    CHECK(engine.slide == at("input_live"), "section 3: its first slide");
    unsigned entry = engine.entry;
    frame(dt);
    CHECK(engine.entry == entry + 1 && engine.slide == at("input_live"), "restart: entered again");
    frame(dt);
    CHECK(engine.play == TALK_PAUSED && engine.user_paused, "pause");
    frame(dt);
    CHECK(engine.play == TALK_RUN && !engine.user_paused, "resume");
    frame(dt);
    CHECK(engine.play == TALK_PAUSED && fabs(engine.clock - 2.5) < 1e-9, "seek 2.5: that clock, paused (%.3f)", engine.clock);

    start("link up; slide rfid_board; takeover on; frames 1; takeover off; link down");
    frame(dt);
    CHECK(link_calls == 1 && link_said && engine.link_up, "link up: the loop's pretend link");
    frame(dt);
    frame(dt);
    CHECK(engine.second_slide && engine.taken_by == TALK_BY_PRESENTER, "takeover on: the companion on the second display");
    frame(dt);
    frame(dt);
    CHECK(!engine.second_slide, "takeover off: the player's game back");
    frame(dt);
    CHECK(link_calls == 2 && !link_said && !engine.link_up, "link down");

    start("auto on; auto off; timer start; frames 2; timer stop; timer reset");
    frame(dt);
    CHECK(engine.automatic, "auto on");
    frame(dt);
    CHECK(!engine.automatic, "auto off");
    frame(dt);
    CHECK(engine.timer_running, "timer start");
    frame(dt);
    frame(dt);
    CHECK(engine.timer_running && engine.elapsed > 0, "the timer counts (%.3f s)", engine.elapsed);
    frame(dt);
    CHECK(!engine.timer_running && engine.elapsed > 0, "timer stop keeps its time");
    frame(dt);
    CHECK(!engine.timer_running && engine.elapsed == 0, "timer reset");

    start("tool color open; tool game open; tool code open; tool pcb close; tool detail open; tool color close");
    for (int i = 0; i < 6; i++) frame(dt);
    CHECK(tool_opened[TALK_TOOL_COLOR] == 1 && tool_closed[TALK_TOOL_COLOR] == 1 && tool_opened[TALK_TOOL_GAME] == 1 &&
          tool_opened[TALK_TOOL_CODE] == 1 && tool_closed[TALK_TOOL_PCB] == 1 && tool_opened[TALK_TOOL_DETAIL] == 1,
          "tool NAME open|close: through the loop's own way, each tool by its number");

    start("game new; pcb board rfid; log");
    frame(dt);
    CHECK(!strcmp(words_heard, "game|new"), "game new: handed to the game (%s)", words_heard);
    frame(dt);
    CHECK(!strcmp(words_heard, "pcb|board rfid"), "pcb board rfid: handed to the PCB window (%s)", words_heard);
    start("game fly; log");
    words_known = false;
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "the game does not know \"fly\""), "words the game does not know: a miss (%s)", S.why);
    start("pcb dance");
    words_known = false;
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "the PCB window does not know"), "... and the PCB window's");

    /* a host that cannot pretend the link or open a tool says so */
    talk_engine_init(&engine, talk_deck(), 0);
    talk_script_init("link up", &(TalkScriptHost){ &engine, NULL, NULL, host_state, host_shot, NULL, host_words });
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "cannot pretend the link"), "link without the loop's pretend link: a miss");
    talk_script_init("tool code open", &(TalkScriptHost){ &engine, NULL, NULL, host_state, host_shot, NULL, host_words });
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "no code window"), "tool without a way to open it: a miss");
}

/* ---- waits ---- */

static void test_waits(void)
{
    const double dt = 0.125;   /* exact in binary: the frame counts below are exact */
    start("wait 1; log");
    int n = 0;
    while (!state_calls && n < 100) { frame(dt); n++; }
    CHECK(n == 9, "wait 1 at 8 frames a second: the next step on the 9th frame (%d)", n);

    start("frames 3; log");
    n = 0;
    while (!state_calls && n < 100) { frame(dt); n++; }
    CHECK(n == 4, "frames 3: three frames drawn, the next step on the 4th (%d)", n);

    start("frames 1; log");
    n = 0;
    while (!state_calls && n < 100) { frame(dt); n++; }
    CHECK(n == 2, "frames 1: the next step on the next frame (%d)", n);

    start("slide bot_tt; until held; log");
    n = 0;
    while (!state_calls && n < 1000) { frame(dt); n++; }
    CHECK(engine.play == TALK_HELD && n == 41, "until held on a 5 s page: held after 40 frames, the next step on the 41st (%d)", n);

    start("slide bot_tt; seek 2; until held; log");
    n = 0;
    while (!state_calls && n < 1000) { frame(dt); n++; }
    CHECK(engine.play == TALK_HELD && n == 27, "a seek to 2 s pauses the slide; until held runs it on: held 3 s later (%d)", n);

    start("until ready; log");
    n = 0;
    while (!state_calls && n < 100) { frame(dt); n++; }
    CHECK(n == 2, "until ready with nothing warming: met at once (%d)", n);

    /* sys_overview loops: it is never held, so until held is a miss after 60 s */
    start("slide sys_overview; until held; log");
    n = 0;
    while (talk_script_running() && n < 2000) { frame(dt); n++; }
    CHECK(talk_script_status() == 3 && talk_script_wants_quit() && state_calls == 0 && strstr(S.why, "until held not met within 60 s"),
          "until held on a looping slide: a miss after 60 s (%s)", S.why);
    CHECK(n == 483, "... the first frame past 60 s of the clock (%d frames of 0.125 s)", n);
}

/* ---- shot, expect, log, quit ---- */

static void test_after_frame(void)
{
    const double dt = 1.0 / 60;
    mkdir("build", 0755);
    setenv("LAB_TALK_CAPTURE", TEST_DIR "/shots", 1);
    start("shot a.png; shot /no/such/folder/b.png; shot with space.png");
    frame(dt);
    CHECK(shots == 1 && !strcmp(shot_asked, TEST_DIR "/shots/a.png"), "shot a.png: into $LAB_TALK_CAPTURE (%s)", shot_asked);
    struct stat st;
    CHECK(stat(TEST_DIR "/shots", &st) == 0 && S_ISDIR(st.st_mode), "... whose folder is made");
    frame(dt);
    CHECK(shots == 2 && !strcmp(shot_asked, "/no/such/folder/b.png"), "an absolute path as it is");
    frame(dt);
    CHECK(shots == 3 && !strcmp(shot_asked, TEST_DIR "/shots/with space.png") && talk_script_status() == 0, "a name with a blank");
    unsetenv("LAB_TALK_CAPTURE");
    start("shot c.png");
    frame(dt);
    CHECK(!strcmp(shot_asked, "build/captures/talk/c.png"), "no LAB_TALK_CAPTURE: build/captures/talk (%s)", shot_asked);
    start("shot d.png; log");
    shots_work = false;
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "was not saved") && talk_script_wants_quit(), "a shot not saved: a miss");

    start("expect slide=title; expect slide_n=1; expect play!=held; expect timer<1; expect slide_n<=1; expect slide_n>0; "
          "expect slide_n>=1; expect pcb.board=-; expect code.open=0; log; quit");
    int n = 0;
    while (talk_script_running() && !talk_script_wants_quit() && n < 30) { frame(dt); n++; }
    CHECK(talk_script_status() == 0 && talk_script_wants_quit() && n == 11 && state_calls == 10,
          "nine expects that hold, a log, quit (%d frames, %d state lines, %s)", n, state_calls, S.why);

    static const struct { const char *script, *why; } misses[] = {
        { "expect slide=sys_overview", "expect slide=sys_overview, the state line says slide=title" },
        { "expect slide!=title", "expect slide!=title, the state line says slide=title" },
        { "expect slide_n>1", "expect slide_n>1, the state line says slide_n=1" },
        { "expect slide_n<1", "the state line says slide_n=1" },
        { "expect slide_n>=2", "the state line says slide_n=1" },
        { "expect slide_n<=0", "the state line says slide_n=1" },
        { "expect slide>0", "expect slide>0, the state line says slide=title" },   /* not a number: never holds */
        { "expect nothing=1", "expect nothing=1: the state line has no nothing" },
        { "expect slide_=1", "the state line has no slide_" },
        { "expect slid=title", "the state line has no slid" },
    };
    for (size_t i = 0; i < sizeof misses / sizeof misses[0]; i++) {
        start(misses[i].script);
        frame(dt);
        CHECK(talk_script_status() == 3 && talk_script_wants_quit() && strstr(S.why, misses[i].why),
              "%s: a miss, status 3 (%s)", misses[i].script, S.why);
    }

    start("slide bot_tt; frames 2; expect slide=bot_tt; log; next; expect slide=bot_deepening");
    for (int i = 0; i < 8; i++) frame(dt);
    CHECK(talk_script_status() == 0 && !talk_script_running() && !talk_script_wants_quit(),
          "a script that ends without quit: done, status 0, the talk runs on");
    CHECK(S.done && S.next == S.count, "every step was run");

    start("log; log; log");
    frame(dt);
    frame(dt);
    frame(dt);
    CHECK(state_calls == 3, "log: the state line each time");

    talk_engine_init(&engine, talk_deck(), 0);
    talk_script_init("expect slide=title", &(TalkScriptHost){ &engine, NULL, host_tool_open, NULL, host_shot, host_link, host_words });
    frame(dt);
    CHECK(talk_script_status() == 3 && strstr(S.why, "no state line"), "expect without the loop's state line: a miss");
}

/* ---- one step a frame; a script from a file ---- */

static void test_order_and_files(void)
{
    const double dt = 1.0 / 60;
    start("next; next; next");
    frame(dt);
    CHECK(engine.slide == 1, "one step a frame (1)");
    frame(dt);
    CHECK(engine.slide == 2, "one step a frame (2)");
    frame(dt);
    CHECK(engine.slide == 3 && talk_script_running(), "one step a frame (3)");
    frame(dt);
    CHECK(!talk_script_running() && talk_script_status() == 0, "then done");

    mkdir("build", 0755);
    mkdir(TEST_DIR, 0755);
    FILE *f = fopen(TEST_DIR "/steps.talk", "w");
    if (f) {
        fputs("#! seconds 30\n# what this file tests: a script read from a file\nslide finale\n\nexpect slide=finale ; log\nquit # the end\n", f);
        fclose(f);
    }
    bool ok = start("@" TEST_DIR "/steps.talk");
    CHECK(ok && S.count == 4, "@FILE: the steps of the file (%d)", S.count);
    for (int i = 0; i < 4; i++) frame(dt);
    CHECK(engine.slide == at("finale") && talk_script_status() == 0 && talk_script_wants_quit() && state_calls == 2,
          "... run in order");
    start("  ;  # only a comment\n");
    CHECK(talk_script_running() && S.count == 0, "a script of no steps is accepted");
    frame(dt);
    CHECK(!talk_script_running() && talk_script_status() == 0, "... and done at once");

    /* a long script: one step for every ";" */
    static char long_script[40000];
    long_script[0] = 0;
    for (int i = 0; i < 2000; i++) strcat(long_script, i % 2 ? "next;" : "prev;");
    ok = start(long_script);
    CHECK(ok && S.count == 2000, "a script of 2000 steps (%d)", S.count);
}

/* ---- cost ---- */

static double cost_waiting_us, cost_expect_us;

static void test_cost(void)
{
    start("frames 1000000");
    clock_t c0 = clock();
    for (int i = 0; i < 100000; i++) {
        talk_script_begin(clock_now);
        talk_script_after();
        clock_now += 1.0 / 70;
    }
    double waiting_us = (double)(clock() - c0) / CLOCKS_PER_SEC * 1e6 / 100000;
    static char script[200000];
    script[0] = 0;
    for (int i = 0; i < 10000; i++) strcat(script, "expect slide=title;");
    start(script);
    c0 = clock();
    for (int i = 0; i < 10000; i++) {
        talk_script_begin(clock_now);
        talk_script_after();
        clock_now += 1.0 / 70;
    }
    double expect_us = (double)(clock() - c0) / CLOCKS_PER_SEC * 1e6 / 10000;
    cost_waiting_us = waiting_us;
    cost_expect_us = expect_us;
    CHECK(talk_script_status() == 0, "10000 expects hold");
    CHECK(waiting_us < 10 && expect_us < 100, "a frame of the runner costs nothing that shows: under 10 us and 100 us "
          "(ten times the target, LANES.md 1.1)");
}

int main(void)
{
    unsetenv("LAB_HIDDEN_WINDOW");
    unsetenv("LAB_TALK_DECK_ALL");
    unsetenv("LAB_TALK_CAPTURE");
    /* the runner prints a line for every step: to /dev/null while the checks run (they print to stderr) */
    fflush(stdout);
    int keep = dup(1), quiet = open("/dev/null", O_WRONLY);
    if (keep >= 0 && quiet >= 0) dup2(quiet, 1);
    test_refused();
    test_parsed();
    test_input_frames();
    test_mac_and_pi();
    test_pointer_and_self_test();
    test_engine_and_loop_steps();
    test_waits();
    test_after_frame();
    test_order_and_files();
    test_cost();
    fflush(stdout);
    if (keep >= 0 && quiet >= 0) {
        dup2(keep, 1);
        close(keep);
        close(quiet);
    }
    double load[1] = { -1 };
    if (getloadavg(load, 1) < 1) load[0] = -1;
    printf("talk_script: %.3f us a frame while a step waits, %.3f us a frame with an expect (load average %.2f)\n",
           cost_waiting_us, cost_expect_us, load[0]);
    printf("talk_script_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

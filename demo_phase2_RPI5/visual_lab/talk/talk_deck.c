/*
 * talk_deck.c - the deck of the talk, row by row, and the functions that read it. See
 * talk_deck.h.
 *
 * The talk has 23 slides in six sections and a title. Three more rows are built
 * and switched off: sys_blocks, rfid_reply and kit_sheet. The two RFID motion
 * slides play the long board read and the tag's load edge in their own loops.
 * DECK.md describes the sections and their budgets.
 *
 * Besides the rules talk_deck.h lists, talk_deck_check refuses what the slide engine and
 * the saved place could not use: an id other than small letters, digits and "_" (the
 * state file and the script name slides by id), an empty title, a kind, an end or a scene
 * that does not exist, a number that is not finite, a negative rate or second_time, a
 * second_time for a window the slide does not have, an overlay on a page or the video, a
 * source link that names both a line and a text (or neither, or no file), a section
 * without a name, or with a label longer than 6 characters, and a negative animation_speed.
 */
#include "talk_deck.h"
#include "talk_text.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W(SCENE, a, b) { TALK_##SCENE, a, b }

static const TalkSlide rows[] = {
 { .id="title", .section=0, .title="Chess System", .subtitle="", .planned=0, .kind=TALK_WINDOW,
   .window={W(SYSTEM,4.0,8.0)}, .end=TALK_END_LOOP, .overlay="title", .flags=TALK_CLEAN },
 { .id="sys_overview", .section=1, .title="Every board", .subtitle="the chessboard, and everything behind it",
   .planned=60, .kind=TALK_WINDOW, .window={W(SYSTEM,0.0,4.0), W(SYSTEM,4.0,8.0)}, .end=TALK_END_LOOP,
   .overlay="sys_overview", .source_file="visual_lab/tree3d/system_timeline.h", .source_line=15 },
 { .id="sys_blocks", .section=1, .title="What talks to what", .subtitle="one move, byte by byte",
   .planned=0, .kind=TALK_PAGE, .page_arg=0, .flags=TALK_OFF, .source_file="control_board_fw/source/cb_link.c", .source_line=114 },
 { .id="rfid_board", .section=2, .title="The RFID board", .subtitle="four antennas, one reader",
   .planned=20, .kind=TALK_WINDOW, .window={W(RFID,40.0,63.95)}, .end=TALK_END_LOOP, .overlay="rfid_board",
   .companion=TALK_COMPANION_TIMELINE,
   .source_file="chessboard_play/source/drivers/rfid_board.c", .source_line=227 },
 { .id="rfid_field", .section=2, .title="The field", .subtitle="power out, data back",
   .planned=15, .kind=TALK_WINDOW, .window={W(RFID,29.5,36.5)}, .end=TALK_END_LOOP, .overlay="rfid_field",
   .companion=TALK_COMPANION_TIMELINE,
   .source_file="chessboard_play/source/drivers/nfc_a.c", .source_line=21 },
 { .id="rfid_smith", .section=2, .title="Matching the antenna", .subtitle="", .planned=85, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_RFID_MATCH,
   .source_file="visual_lab/rf/rf_match.c", .source_text="RfmPoint rfm_solve(" },
 { .id="rfid_reply", .section=2, .title="The answer", .subtitle="an example read",
   .planned=12, .kind=TALK_WINDOW, .window={W(RFID,54.0,63.95)}, .overlay="rfid_reply",
   .companion=TALK_COMPANION_TIMELINE, .flags=TALK_OFF,
   .source_file="visual_lab/tree3d/rfid_model.c", .source_line=56 },
 { .id="input_live", .section=3, .title="The input board, live", .subtitle="press it, turn it",
   .planned=60, .kind=TALK_WINDOW, .window={W(SYSTEM,24.0,35.9)}, .second_time={29.0}, .end=TALK_END_PINGPONG,
   .overlay="input_live", .companion=TALK_COMPANION_TIMELINE, .flags=TALK_AUTO_TAKE|TALK_BORROW_INPUT,
   .source_file="control_board_fw/source/ctl_logic.c", .source_line=113 },
 { .id="ctrl_scan", .section=4, .title="Board Scan", .subtitle="four readers at once",
   .planned=18, .kind=TALK_WINDOW, .window={W(SCAN,5.0,17.5)}, .end=TALK_END_LOOP, .overlay="ctrl_scan",
   .companion=TALK_COMPANION_TIMELINE,
   .source_file="chessboard_play/source/tasks/task_chain.c", .source_line=217 },
 { .id="ctrl_board", .section=4, .title="Chessboard control board", .subtitle="four layers, one PSoC 62",
   .planned=22, .kind=TALK_WINDOW, .window={W(SYSTEM,8.0,19.9), W(SYSTEM,19.9,12.0)}, .end=TALK_END_PINGPONG,
   .overlay="ctrl_board",
   .companion=TALK_COMPANION_TIMELINE,
   .source_file="chessboard_play/source/app/game_state.c", .source_line=132 },
 { .id="power_board", .section=4, .title="Power board", .subtitle="5 V and 3.3 V out",
   .planned=20, .kind=TALK_WINDOW, .window={W(SYSTEM,38.0,51.99)}, .overlay="power_board",
   .companion=TALK_COMPANION_TIMELINE },
 { .id="vga_adapter", .section=5, .title="VGA adapter", .subtitle="18 pins in, three colours out",
   .planned=20, .kind=TALK_WINDOW, .window={W(SYSTEM,60.0,67.98), W(SYSTEM,103.0,110.0)},
   .second_time={103.0}, .end=TALK_END_LOOP, .overlay="vga_adapter", .companion=TALK_COMPANION_TIMELINE,
   .source_file="visual_lab/output_map.c", .source_line=193 },
 { .id="video", .section=5, .title="The CRTs at work", .subtitle="", .planned=30, .kind=TALK_VIDEO,
   .companion=TALK_COMPANION_VIDEO, .flags=TALK_FULL|TALK_CLEAN },
 { .id="engine_vectors", .section=5, .title="Engine: vector search", .subtitle="", .planned=20, .kind=TALK_PAGE,
   .source_file="chess.c", .source_line=732 },
 { .id="engine_speed", .section=5, .title="Engine: measured speed", .subtitle="", .planned=20, .kind=TALK_PAGE,
   .flags=TALK_REAL_TIME, .source_file="tools/engine_bench.c", .source_text="TALK-LINK: the walk" },
 { .id="bot_two_parts", .section=5, .title="What makes a bot?", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=8 },
 { .id="bot_alphabeta", .section=5, .title="Alpha-beta pruning", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=1096 },
 { .id="bot_ordering", .section=5, .title="Move ordering", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=890 },
 { .id="bot_tt", .section=5, .title="Transposition table", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=963 },
 { .id="bot_deepening", .section=5, .title="Iterative deepening", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=1582 },
 { .id="bot_quiescence", .section=5, .title="Quiescence", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=515 },
 { .id="bot_ladder", .section=5, .title="What each bought", .subtitle="", .planned=5, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=1726 },
 { .id="eval_tables", .section=5, .title="Piece-square tables", .subtitle="", .planned=10, .kind=TALK_PAGE,
   .companion=TALK_COMPANION_BOT_EVAL, .source_file="piece_tables.c", .source_line=19 },
 { .id="tree_real", .section=5, .title="The real search", .subtitle="", .planned=15, .kind=TALK_WINDOW,
   .window={W(TREE_REPLAY,0.0,10.0), W(TREE_REPLAY,-0.5,TALK_TO_END)}, .overlay="tree_real",
   .companion=TALK_COMPANION_BOT_SEARCH, .source_file="search.c", .source_line=1842 },
 { .id="finale", .section=6, .title="The whole project", .subtitle="", .planned=0, .kind=TALK_WINDOW,
   .window={W(SYSTEM,4.0,8.0)}, .end=TALK_END_LOOP, .overlay="finale",
   .companion=TALK_COMPANION_THANKS, .flags=TALK_CLEAN },
 { .id="kit_sheet", .section=6, .title="Kit test sheet", .subtitle="every piece of the drawing kit", .planned=0,
   .kind=TALK_PAGE, .flags=TALK_OFF },
};

#define ROW_COUNT ((int)(sizeof rows / sizeof rows[0]))

/* The user's five budgets (60 + 120 + 60 + 60 + 180 s); the opening and the conclusion have none. */
static const TalkSection sections[TALK_SECTIONS] = {
    { "", "", 0 },
    { "THE SYSTEM", "SYSTEM", 60 },
    { "RFID BOARDS", "RFID", 120 },
    { "INPUT BOARD", "INPUT", 60 },
    { "CONTROL + POWER", "BOARDS", 60 },
    { "CRTS + CHESS", "CHESS", 180 },
    { "", "", 0 },
};

/* The pace every slide but the video plays at (config/talk.conf's animation_speed): 1 is the pace the
 * scenes were made at. A value that is not a number from 0.25 to 4 is refused (the log says so) and 1 used. */
static double animation_speed(void)
{
    double speed = talk_setting("animation_speed", 1.0);
    if (isfinite(speed) && speed >= 0.25 && speed <= 4) return speed;
    printf("Talk: animation_speed %g in config/talk.conf is not a number from 0.25 to 4: 1 is used\n", speed);
    return 1.0;
}

/* The two decks, made on the first call. talk_seconds and animation_speed are read then: the loop
 * calls talk_text_load before it asks for the deck. */
static TalkSlide talk_rows[TALK_MAX_SLIDES];
static TalkDeck deck_talk, deck_every;
static bool made;

static void make_decks(void)
{
    if (made) return;
    made = true;
    const char *all = getenv("LAB_TALK_DECK_ALL");
    bool every = all && *all && strcmp(all, "0");
    int n = 0;
    for (int i = 0; i < ROW_COUNT && n < TALK_MAX_SLIDES; i++)
        if (every || !(rows[i].flags & TALK_OFF)) talk_rows[n++] = rows[i];
    double seconds = talk_setting("talk_seconds", 480), speed = animation_speed();
    deck_talk = (TalkDeck){ .slide = talk_rows, .count = n, .talk_seconds = seconds, .animation_speed = speed };
    deck_every = (TalkDeck){ .slide = rows, .count = ROW_COUNT, .talk_seconds = seconds, .animation_speed = speed };
    memcpy(deck_talk.section, sections, sizeof sections);
    memcpy(deck_every.section, sections, sizeof sections);
}

const TalkDeck *talk_deck(void)
{
    make_decks();
    return &deck_talk;
}

const TalkDeck *talk_deck_all(void)
{
    make_decks();
    return &deck_every;
}

int talk_deck_find(const TalkDeck *d, const char *id)
{
    if (!d || !d->slide || !id) return -1;
    for (int i = 0; i < d->count; i++)
        if (d->slide[i].id && !strcmp(d->slide[i].id, id)) return i;
    return -1;
}

int talk_deck_section_first(const TalkDeck *d, int section)
{
    if (!d || !d->slide) return -1;
    for (int i = 0; i < d->count; i++)
        if (d->slide[i].section == section) return i;
    return -1;
}

/* The window slide whose SYSTEM window holds this moment of the tour. A slide of the
 * talk's own sections (1 to 5) is preferred to the title and the finale, which show the
 * same overview. */
int talk_deck_slide_at_system(const TalkDeck *d, double system_seconds)
{
    if (!d || !d->slide) return -1;
    int found = -1;
    for (int i = 0; i < d->count; i++) {
        const TalkSlide *s = &d->slide[i];
        if (s->kind != TALK_WINDOW) continue;
        for (int w = 0; w < 2; w++) {
            const TalkWindow *win = &s->window[w];
            if (win->scene != TALK_SYSTEM) continue;
            double lo = fmin(win->begin, win->end), hi = fmax(win->begin, win->end);
            if (system_seconds < lo || system_seconds > hi) continue;
            if (s->section >= 1 && s->section <= 5) return i;
            if (found < 0) found = i;
        }
    }
    return found;
}

/* ---- the rules ---- */

static bool fail(char *why, size_t size, const char *format, ...)
{
    if (why && size) {
        va_list args;
        va_start(args, format);
        vsnprintf(why, size, format, args);
        va_end(args);
    }
    return false;
}

/* The phase a scene's window plays in: the tree's three segments are one phase. */
static int scene_phase(TalkScene scene)
{
    switch (scene) {
    case TALK_TREE_FLIGHT: case TALK_TREE_FINAL: case TALK_TREE_REPLAY: return 0;
    case TALK_RFID:   return 1;
    case TALK_SCAN:   return 2;
    case TALK_SYSTEM: return 3;
    default:          return -1;
    }
}

/* Small letters, digits and "_": an id travels as one word in the state file and the script. */
static bool plain_id(const char *id)
{
    for (const char *c = id; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return false;
    return true;
}

/* What the slide engine needs of a row's numbers: kinds, ends and scenes that exist, finite
 * seconds, a rate and second_times of 0 or more, and a second_time only where its window is. */
static bool numbers_ok(const TalkSlide *s, char *why, size_t size)
{
    int kind = (int)s->kind, end = (int)s->end;
    if (kind != TALK_WINDOW && kind != TALK_PAGE && kind != TALK_VIDEO) return fail(why, size, "%s: kind %d does not exist", s->id, kind);
    if (end != TALK_END_HOLD && end != TALK_END_LOOP && end != TALK_END_PINGPONG && end != TALK_END_CYCLE)
        return fail(why, size, "%s: end %d does not exist", s->id, end);
    if (!isfinite(s->rate) || s->rate < 0) return fail(why, size, "%s: rate %g (0 reads as 1; it cannot be negative)", s->id, s->rate);
    for (int w = 0; w < 2; w++) {
        const TalkWindow *win = &s->window[w];
        int scene = (int)win->scene;
        if (scene < TALK_NO_SCENE || scene > TALK_SYSTEM) return fail(why, size, "%s: scene %d does not exist", s->id, scene);
        if (!isfinite(win->begin) || !isfinite(win->end)) return fail(why, size, "%s: window %d is not a pair of numbers", s->id, w + 1);
        if (!isfinite(s->second_time[w]) || s->second_time[w] < 0) return fail(why, size, "%s: second_time %g", s->id, s->second_time[w]);
        if (s->second_time[w] > 0 && (kind != TALK_WINDOW || scene == TALK_NO_SCENE))
            return fail(why, size, "%s: a second_time for window %d, which the slide does not have", s->id, w + 1);
    }
    return true;
}

bool talk_deck_check(const TalkDeck *d, char *why, size_t size)
{
    if (why && size) why[0] = 0;
    if (!d || !d->slide || d->count < 1) return fail(why, size, "the deck is empty");
    if (d->count > TALK_MAX_SLIDES) return fail(why, size, "%d slides, more than %d", d->count, TALK_MAX_SLIDES);
    if (!isfinite(d->animation_speed) || d->animation_speed < 0)
        return fail(why, size, "animation_speed %g (0 reads as 1; it cannot be negative)", d->animation_speed);
    for (int k = 0; k < TALK_SECTIONS; k++) {
        const TalkSection *section = &d->section[k];
        if (!section->name || !section->label || strlen(section->label) > 6)
            return fail(why, size, "section %d: the name or the label is missing, or the label is longer than 6 characters", k);
        if (!isfinite(section->planned) || section->planned < 0) return fail(why, size, "section %d plans %g s", k, section->planned);
    }
    double sum[TALK_SECTIONS] = { 0 };
    for (int i = 0; i < d->count; i++) {
        const TalkSlide *s = &d->slide[i];
        if (!s->id || !s->id[0]) return fail(why, size, "slide %d has no id", i + 1);
        if (strlen(s->id) > 23) return fail(why, size, "%s: the id is longer than 23 characters", s->id);
        if (!plain_id(s->id)) return fail(why, size, "%s: an id holds only small letters, digits and _", s->id);
        for (int j = 0; j < i; j++)
            if (!strcmp(d->slide[j].id, s->id)) return fail(why, size, "%s: the id is used twice", s->id);
        if (!s->title || !s->title[0] || strlen(s->title) > 24) return fail(why, size, "%s: the title is missing or longer than 24 characters", s->id);
        if (s->section < 0 || s->section >= TALK_SECTIONS) return fail(why, size, "%s: section %d does not exist", s->id, s->section);
        if (i && s->section < d->slide[i - 1].section) return fail(why, size, "%s: section %d after section %d", s->id, s->section, d->slide[i - 1].section);
        if (!isfinite(s->planned) || s->planned < 0) return fail(why, size, "%s: planned seconds %g", s->id, s->planned);
        if (!numbers_ok(s, why, size)) return false;
        if (s->kind == TALK_WINDOW) {
            if (s->window[0].scene == TALK_NO_SCENE) return fail(why, size, "%s: a window slide without a window", s->id);
            if (s->window[1].scene != TALK_NO_SCENE && scene_phase(s->window[1].scene) != scene_phase(s->window[0].scene))
                return fail(why, size, "%s: its two windows are in different phases", s->id);
            if (s->flags & TALK_FULL) return fail(why, size, "%s: TALK_FULL on a window slide", s->id);
        } else {
            if (s->window[0].scene != TALK_NO_SCENE || s->window[1].scene != TALK_NO_SCENE)
                return fail(why, size, "%s: a %s slide with a window", s->id, s->kind == TALK_PAGE ? "page" : "video");
            if (s->overlay) return fail(why, size, "%s: an overlay on a %s slide (overlays go over a window's scene)", s->id,
                                        s->kind == TALK_PAGE ? "page" : "video");
        }
        if ((s->flags & TALK_AUTO_TAKE) && s->companion == TALK_COMPANION_NONE)
            return fail(why, size, "%s: TALK_AUTO_TAKE without a companion", s->id);
        if (!talk_companion_name(s->companion)) return fail(why, size, "%s: companion %d has no name", s->id, s->companion);
        if (s->source_file ? (s->source_line > 0) == (s->source_text != NULL) : (s->source_line != 0 || s->source_text))
            return fail(why, size, "%s: a source link names a file and then a line or a text, not both", s->id);
        if (!(s->flags & TALK_OFF)) sum[s->section] += s->planned;
    }
    for (int k = 0; k < TALK_SECTIONS; k++)
        if (fabs(sum[k] - d->section[k].planned) > 1e-6)
            return fail(why, size, "section %d (%s) plans %g s, its slides add up to %g s", k,
                        d->section[k].name && d->section[k].name[0] ? d->section[k].name : k ? "conclusion" : "opening",
                        d->section[k].planned, sum[k]);
    return true;
}

/*
 * talk_test.c - make check_talk: the talk's deck, its two text files and the slide engine,
 * without a window (visual_lab/talk/talk_deck.c, talk_text.c, talk_engine.c; no raylib).
 *
 * The deck: 26 rows, 23 in the talk (the team took sys_two_mcus and rfid_bode out on
 * 2026-12-06), the user's section budgets (60, 120, 60, 60, 180 s), animation_speed,
 * every rule of talk_deck_check on the real deck and a broken copy for each rule, find,
 * sections, the window slide that shows a moment of the system tour, the companions' names.
 * The texts: comments, quotes, a value that runs to the end of its line, settings as numbers,
 * the state folder only when LAB_TALK_STATE_DIR is set.
 *
 * The engine, every rule of spine.md 2.4 with CONTRACT.md 5.3 (lane slides): moving through
 * the deck (next, previous, Home, End, sections, Tab); the clocks of pages, the video and
 * windows (rates, the scene's own rate, the hold 1e-4 s inside a window's end and exactly on
 * a page's); chained windows, loops, cycles and ping-pongs with the cuts they count; a sweep's turns,
 * eased to rest, at the loop's own pace; backwards windows, stills, warming, pause, the
 * presenter's hand, seek; the cover of SOURCE CODE or PCB; the presenter's override of the
 * second display (the user's rule of 2026-12-06: only T or the 2ND switch turns it on or off; no
 * slide change, AUTO, link, timer or restore does), and second_returned in the loop's own frame order; the talk
 * timer; AUTO; save and restore; the second display's epoch and published rate; the pace
 * (animation_speed: every slide but the video plays faster, the rates carry it); and calls
 * the engine must survive (no deck, bad numbers). The rules are checked at a pace of 1 (start).
 */
#include "visual_lab/talk/talk_deck.h"
#include "visual_lab/talk/talk_engine.h"
#include "visual_lab/talk/talk_text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* A scratch folder of this run, under build/ (never in the project's files). */
static char scratch[256];

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

/* ---- the deck ---- */

static void test_deck(void)
{
    const TalkDeck *talk = talk_deck(), *all = talk_deck_all();
    char why[200];
    CHECK(all->count == 26, "every row: %d rows, 26 expected", all->count);
    CHECK(talk->count == 23, "the talk: %d slides, 23 expected", talk->count);
    CHECK(talk_deck_check(talk, why, sizeof why), "the talk passes its rules: %s", why);
    CHECK(talk_deck_check(all, why, sizeof why), "every row passes the rules: %s", why);
    CHECK(fabs(talk->talk_seconds - 480) < 1e-9, "talk_seconds from config/talk.conf: %g", talk->talk_seconds);
    CHECK(talk->animation_speed == 1.25 && all->animation_speed == 1.25, "animation_speed from config/talk.conf: %g",
          talk->animation_speed);
    CHECK(talk_deck_find(all, "sys_two_mcus") < 0 && talk_deck_find(all, "rfid_bode") < 0,
          "the team's two removed slides are in neither deck (their pages are still built)");

    static const double budget[TALK_SECTIONS] = { 0, 60, 120, 60, 60, 180, 0 };
    double sum[TALK_SECTIONS] = { 0 };
    for (int i = 0; i < talk->count; i++) sum[talk->slide[i].section] += talk->slide[i].planned;
    for (int k = 0; k < TALK_SECTIONS; k++) {
        CHECK(fabs(talk->section[k].planned - budget[k]) < 1e-9, "section %d plans %g s", k, talk->section[k].planned);
        CHECK(fabs(sum[k] - budget[k]) < 1e-9, "section %d's slides add up to %g s, %g planned", k, sum[k], budget[k]);
    }
    CHECK(sum[1] + sum[2] + sum[3] + sum[4] + sum[5] == 480, "the five budgets fill the 8 minutes");

    static const char *const order[23] = { "title", "sys_overview", "rfid_board", "rfid_field",
        "rfid_smith", "input_live", "ctrl_scan", "ctrl_board", "power_board", "vga_adapter", "video",
        "engine_vectors", "engine_speed", "bot_two_parts", "bot_alphabeta", "bot_ordering", "bot_tt", "bot_deepening",
        "bot_quiescence", "bot_ladder", "eval_tables", "tree_real", "finale" };
    for (int i = 0; i < 23 && i < talk->count; i++)
        CHECK(!strcmp(talk->slide[i].id, order[i]), "slide %d is %s, %s expected (DECK.md 1)", i + 1, talk->slide[i].id, order[i]);
    CHECK(talk_deck_find(talk, "sys_blocks") < 0 && talk_deck_find(all, "sys_blocks") == 2 && all->slide[2].planned == 0,
          "sys_blocks is built and off, its seconds given to sys_overview (the user's round 2)");
    CHECK(talk_deck_find(talk, "rfid_reply") < 0 && talk_deck_find(all, "rfid_reply") == 6, "rfid_reply is built and off");
    CHECK(talk_deck_find(talk, "kit_sheet") < 0 && talk_deck_find(all, "kit_sheet") == 25, "kit_sheet is built and off");
    CHECK(talk_deck_find(talk, "bot_tt") == 16 && talk_deck_find(talk, "nothing") == -1 && talk_deck_find(NULL, "bot_tt") == -1, "find");

    static const int first[TALK_SECTIONS] = { 0, 1, 2, 5, 6, 9, 22 };
    for (int k = 0; k < TALK_SECTIONS; k++)
        CHECK(talk_deck_section_first(talk, k) == first[k], "section %d starts at slide %d", k, talk_deck_section_first(talk, k));
    CHECK(talk_deck_section_first(talk, 9) == -1, "a section with no slide");

    /* the window slide that shows a moment of the system tour: a slide of the talk's own sections
     * before the title and the finale, which show the same overview */
    CHECK(talk_deck_slide_at_system(talk, 6.0) == 1, "SYS 6 is sys_overview's");
    CHECK(talk_deck_slide_at_system(talk, 15.0) == 7, "SYS 15 is ctrl_board's");
    CHECK(talk_deck_slide_at_system(talk, 29.0) == 5, "SYS 29 is input_live's");
    CHECK(talk_deck_slide_at_system(talk, 44.0) == 8, "SYS 44 is power_board's");
    CHECK(talk_deck_slide_at_system(talk, 105.0) == 9, "SYS 105 is vga_adapter's");
    CHECK(talk_deck_slide_at_system(talk, 90.0) == -1, "SYS 90 is on no slide");

    /* every row: a companion with a name, a source link that is a line or a text, never both */
    for (int i = 0; i < all->count; i++) {
        const TalkSlide *s = &all->slide[i];
        CHECK(talk_companion_name(s->companion) != NULL, "%s's companion has a name", s->id);
        CHECK(!s->source_file || (s->source_line > 0) != (s->source_text != NULL), "%s links a line or a text", s->id);
        CHECK(s->kind != TALK_PAGE || s->window[0].scene == TALK_NO_SCENE, "%s: a page without a window", s->id);
    }
    CHECK(!strcmp(talk_companion_name(TALK_COMPANION_TESTCARD), "testcard") && !strcmp(talk_companion_name(TALK_COMPANION_THANKS), "thanks") &&
          !strcmp(talk_companion_name(TALK_COMPANION_RFID_RINGDOWN), "rfid_ringdown") && talk_companion_name(3) == NULL &&
          talk_companion_name(-1) == NULL, "the companions' names");
    const TalkSlide *input = &talk->slide[5];
    CHECK((input->flags & TALK_AUTO_TAKE) && (input->flags & TALK_BORROW_INPUT) && input->end == TALK_END_PINGPONG &&
          input->second_time[0] == 29.0, "input_live takes the second display, borrows the board, sweeps back and forth");
    const TalkSlide *tree = &talk->slide[21];
    CHECK(tree->window[0].scene == TALK_TREE_REPLAY && tree->window[1].begin == -0.5 && tree->window[1].end == TALK_TO_END,
          "tree_real's second window counts back from the end of REPLAY");
    const TalkSlide *board = &talk->slide[talk_deck_find(talk, "rfid_board")], *field = &talk->slide[talk_deck_find(talk, "rfid_field")],
                    *ctrl = &talk->slide[talk_deck_find(talk, "ctrl_board")];
    CHECK(board->end == TALK_END_LOOP && board->window[0].end > 63 && field->end == TALK_END_LOOP && field->window[0].begin == 29.5 &&
          field->window[1].scene == TALK_NO_SCENE, "rfid_board plays the whole reply and loops; rfid_field is the load edge, looped");
    CHECK(ctrl->end == TALK_END_PINGPONG && ctrl->window[1].begin < 20 && ctrl->window[1].end >= 12,
          "ctrl_board sweeps over its one-layer views (SYSTEM 12 to 20), never the four-layer view of 20 s on");
}

/* One rule broken in a copy of the deck: talk_deck_check must refuse it and say why. */
static void broken(const char *rule, void (*change)(TalkSlide *rows, TalkDeck *d), const char *word)
{
    static TalkSlide rows[TALK_MAX_SLIDES];
    const TalkDeck *all = talk_deck_all();
    memcpy(rows, all->slide, sizeof(TalkSlide) * (size_t)all->count);
    TalkDeck d = *all;
    d.slide = rows;
    change(rows, &d);
    char why[200] = "";
    bool passed = talk_deck_check(&d, why, sizeof why);
    CHECK(!passed && strstr(why, word), "%s is refused (why: \"%s\", expected to name \"%s\")", rule, why, word);
}

/* Rows of every row's deck: 1 sys_overview, 2 sys_blocks (a page), 3 rfid_board, 4 rfid_field,
 * 5 rfid_smith (a page linked by text), 6 rfid_reply (off), 7 input_live, 11 vga_adapter, 12 video. */
static void twice(TalkSlide *r, TalkDeck *d) { (void)d; r[2].id = r[1].id; }
static void long_id(TalkSlide *r, TalkDeck *d) { (void)d; r[2].id = "an_id_of_twenty_four_chr"; }
static void long_title(TalkSlide *r, TalkDeck *d) { (void)d; r[2].title = "A title of twenty-five ch"; }
static void back_section(TalkSlide *r, TalkDeck *d) { (void)d; r[4].section = 1; }
static void bad_sum(TalkSlide *r, TalkDeck *d) { (void)d; r[5].planned = 86; }
static void off_sum(TalkSlide *r, TalkDeck *d) { (void)d; r[6].flags &= ~(unsigned)TALK_OFF; }
static void two_phases(TalkSlide *r, TalkDeck *d) { (void)d; r[4].window[1].scene = TALK_SYSTEM; }
static void full_window(TalkSlide *r, TalkDeck *d) { (void)d; r[3].flags |= TALK_FULL; }
static void take_alone(TalkSlide *r, TalkDeck *d) { (void)d; r[2].flags |= TALK_AUTO_TAKE; }
static void page_window(TalkSlide *r, TalkDeck *d) { (void)d; r[2].window[0] = (TalkWindow){ TALK_SYSTEM, 0, 4 }; }
static void no_name(TalkSlide *r, TalkDeck *d) { (void)d; r[5].companion = 99; }
static void budget(TalkSlide *r, TalkDeck *d) { (void)r; d->section[3].planned = 61; }
/* the sanity of every number and word the engine and the saved place use */
static void spaced_id(TalkSlide *r, TalkDeck *d) { (void)d; r[2].id = "Sys blocks"; }
static void empty_title(TalkSlide *r, TalkDeck *d) { (void)d; r[2].title = ""; }
static void no_title(TalkSlide *r, TalkDeck *d) { (void)d; r[2].title = NULL; }
static void bad_kind(TalkSlide *r, TalkDeck *d) { (void)d; r[2].kind = (TalkKind)7; }
static void bad_end(TalkSlide *r, TalkDeck *d) { (void)d; r[1].end = (TalkEnd)9; }
static void bad_scene(TalkSlide *r, TalkDeck *d) { (void)d; r[3].window[0].scene = (TalkScene)12; }
static void nan_window(TalkSlide *r, TalkDeck *d) { (void)d; r[3].window[0].end = NAN; }
static void negative_rate(TalkSlide *r, TalkDeck *d) { (void)d; r[3].rate = -1; }
static void nan_rate(TalkSlide *r, TalkDeck *d) { (void)d; r[3].rate = NAN; }
static void nan_planned(TalkSlide *r, TalkDeck *d) { (void)d; r[2].planned = NAN; }
static void negative_second(TalkSlide *r, TalkDeck *d) { (void)d; r[7].second_time[0] = -1; }
static void second_unused(TalkSlide *r, TalkDeck *d) { (void)d; r[7].second_time[1] = 3; }
static void second_on_page(TalkSlide *r, TalkDeck *d) { (void)d; r[5].second_time[0] = 2; }
static void page_overlay(TalkSlide *r, TalkDeck *d) { (void)d; r[5].overlay = "rfid_smith"; }
static void video_overlay(TalkSlide *r, TalkDeck *d) { (void)d; r[12].overlay = "vga_adapter"; }
static void line_and_text(TalkSlide *r, TalkDeck *d) { (void)d; r[5].source_line = 5; }
static void neither(TalkSlide *r, TalkDeck *d) { (void)d; r[2].source_line = 0; }
static void line_alone(TalkSlide *r, TalkDeck *d) { (void)d; r[0].source_line = 3; }
static void text_alone(TalkSlide *r, TalkDeck *d) { (void)d; r[0].source_text = "main("; }
static void long_label(TalkSlide *r, TalkDeck *d) { (void)r; d->section[2].label = "ANTENNA"; }
static void no_section_name(TalkSlide *r, TalkDeck *d) { (void)r; d->section[1].name = NULL; }
static void nan_budget(TalkSlide *r, TalkDeck *d) { (void)r; d->section[4].planned = NAN; }
static void too_many(TalkSlide *r, TalkDeck *d) { (void)r; d->count = TALK_MAX_SLIDES + 1; }

static void test_rules(void)
{
    broken("an id used twice", twice, "twice");
    broken("an id of 24 characters", long_id, "23 characters");
    broken("a title of 25 characters", long_title, "24 characters");
    broken("a section going back", back_section, "after section");
    broken("a section's slides not adding up", bad_sum, "add up");
    broken("an off row counted in its section", off_sum, "add up");
    broken("two windows in two phases", two_phases, "different phases");
    broken("TALK_FULL on a window", full_window, "TALK_FULL");
    broken("TALK_AUTO_TAKE without a companion", take_alone, "TALK_AUTO_TAKE");
    broken("a page slide with a window", page_window, "with a window");
    broken("a companion with no name", no_name, "no name");
    broken("a section's budget changed", budget, "plans");
    broken("an id with a capital and a space", spaced_id, "small letters");
    broken("an empty title", empty_title, "title");
    broken("no title", no_title, "title");
    broken("a kind that does not exist", bad_kind, "kind");
    broken("an end that does not exist", bad_end, "end 9");
    broken("a scene that does not exist", bad_scene, "scene");
    broken("a window that is not a number", nan_window, "pair of numbers");
    broken("a negative rate", negative_rate, "rate");
    broken("a rate that is not a number", nan_rate, "rate");
    broken("planned seconds that are not a number", nan_planned, "planned");
    broken("a negative second_time", negative_second, "second_time");
    broken("a second_time for a window the slide has not", second_unused, "does not have");
    broken("a second_time on a page", second_on_page, "does not have");
    broken("an overlay on a page", page_overlay, "overlay");
    broken("an overlay on the video", video_overlay, "overlay");
    broken("a source link with a line and a text", line_and_text, "source link");
    broken("a source file with neither a line nor a text", neither, "source link");
    broken("a source line without a file", line_alone, "source link");
    broken("a source text without a file", text_alone, "source link");
    broken("a section label of 7 characters", long_label, "label");
    broken("a section without a name", no_section_name, "name");
    broken("a section budget that is not a number", nan_budget, "plans");
    broken("more slides than the engine holds", too_many, "more than");
    char why[64] = "x";
    CHECK(!talk_deck_check(NULL, why, sizeof why) && strstr(why, "empty"), "no deck is refused");
    TalkDeck none = *talk_deck_all();
    none.count = 0;
    CHECK(!talk_deck_check(&none, why, sizeof why) && strstr(why, "empty"), "a deck of no rows is refused");
    CHECK(!talk_deck_check(&none, NULL, 0), "a check without room for the reason still answers");
    CHECK(talk_deck_find(&none, "title") == -1 && talk_deck_section_first(&none, 0) == -1 && talk_deck_slide_at_system(&none, 6) == -1,
          "an empty deck has no slide to find");
}

/* ---- the texts and the settings ---- */

static void test_text(void)
{
    char words[300], settings[300], state[300], path[400];
    snprintf(words, sizeof words, "%s/words.conf", scratch);
    snprintf(settings, sizeof settings, "%s/settings.conf", scratch);
    write_file(words,
        "# a comment\n"
        "\n"
        "title.name = CHESS SYSTEM\n"
        "   thanks.line   =   Questions?   \n"
        "quoted = \"  kept with its spaces  \"\n"
        "hash = THE #1 TEAM  # the rest of the line is the value\n"
        "empty =\n"
        "no equals sign here\n"
        "title.name = A LATER LINE WINS\n");
    write_file(settings,
        "video_end = 30          # a comment after the value\n"
        "                        #    a comment on a line of its own\n"
        "dissolve_seconds = 0.25\n"
        "session = talk_session  # where the stored search is\n"
        "bad = 12 s\n");
    talk_text_load(words, settings);
    CHECK(!strcmp(talk_text("title.name"), "A LATER LINE WINS"), "a later line wins: %s", talk_text("title.name"));
    CHECK(!strcmp(talk_text("thanks.line"), "Questions?"), "blanks around key and value dropped");
    CHECK(!strcmp(talk_text("quoted"), "  kept with its spaces  "), "a quoted value loses its quotes only");
    CHECK(!strcmp(talk_text("hash"), "THE #1 TEAM  # the rest of the line is the value"), "a word runs to the end of its line");
    CHECK(!strcmp(talk_text("empty"), "") && !strcmp(talk_text_or("empty", "default"), "default"), "an empty key reads as missing");
    CHECK(!strcmp(talk_text("missing"), "") && !strcmp(talk_text_or("missing", "the page's own"), "the page's own"), "a missing key");
    CHECK(talk_setting("video_end", 1) == 30, "a setting with a comment after it");
    CHECK(talk_setting("dissolve_seconds", 1) == 0.25, "a fraction");
    CHECK(talk_setting("bad", 7) == 7 && talk_setting("missing", 9) == 9, "not a number, missing: the default");
    CHECK(!strcmp(talk_setting_text("session", "x"), "talk_session"), "a word setting without its comment");

    /* the files shipped with the project hold every key a page reads */
    talk_text_load("config/talk_text.conf", "config/talk.conf");
    static const char *const keys[] = { "project_name", "team_line", "title.over", "title.name",
        "two_mcus.why1", "two_mcus.why2", "thanks.head", "thanks.members", "thanks.line", "rfid_smith.headline",
        "rfid_bode.headline", "rfid_bode.sub", "rfid_bode.reason", "rfid_match.crosscheck",
        "engine.caption_naive", "engine.caption_vector", "bot_ordering.line",
        "bot_tt.line", "bot_deepening.line", "bot_quiescence.line", "bot_ladder.line", "eval_tables.line" };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) CHECK(talk_text(keys[i])[0], "config/talk_text.conf has %s", keys[i]);
    CHECK(!strcmp(talk_text("thanks.members"), "Andrew Miner  /  Jacob Morris  /  Miles Sierra  /  Caedmon Swanson"),
          "the poster's four names, in its order (TEAM_DATA.md)");
    CHECK(strlen(talk_text("two_mcus.why1")) == 75 && strlen(talk_text("two_mcus.why2")) == 80, "WHY TWO? lines of 75 and 80 characters");
    static const char *const settings_keys[] = { "session", "video_start", "video_end", "talk_seconds", "takeover_seconds",
        "dissolve_seconds", "new_game_confirm", "board_click_jumps", "eval_tables.tint", "held_texture" };
    for (size_t i = 0; i < sizeof settings_keys / sizeof settings_keys[0]; i++)
        CHECK(talk_setting_text(settings_keys[i], NULL) != NULL, "config/talk.conf has %s", settings_keys[i]);
    CHECK(talk_setting("takeover_seconds", -1) == 0 && talk_setting("new_game_confirm", -1) == 0 && talk_setting("held_texture", -1) == 1,
          "the shipped defaults: a take-over stays, NEW GAME in one click, the held picture kept");

    /* the state folder: nothing without LAB_TALK_STATE_DIR; with it, made with mode 0700 */
    unsetenv("LAB_TALK_STATE_DIR");
    CHECK(!talk_state_path(path, sizeof path, "talk.state") && path[0] == 0, "no state folder unless one is named");
    snprintf(state, sizeof state, "%s/state", scratch);
    rmdir(state);
    setenv("LAB_TALK_STATE_DIR", state, 1);
    CHECK(talk_state_path(path, sizeof path, "talk.state"), "a state path");
    struct stat st;
    CHECK(stat(state, &st) == 0 && (st.st_mode & 0777) == 0700, "the state folder exists with mode 0700");
    char want[400];
    snprintf(want, sizeof want, "%s/talk.state", state);
    CHECK(!strcmp(path, want), "the path is the folder and the name: %s", path);
    unsetenv("LAB_TALK_STATE_DIR");
    rmdir(state);
}


/* ---- the engine ---- */

static TalkEngine E;          /* the engine under test (static: its timing table is large) */
static const TalkDeck *D;     /* the deck it plays */

/* The loop's start-up (talk_loop.inc): the engine on a deck, every page 8.5 s long, the video
 * 30 s, the windows as the rows write them. */
static void start(const TalkDeck *d, double takeover_seconds)
{
    D = d;
    talk_engine_init(&E, d, takeover_seconds);
    talk_engine_set_speed(&E, 1);       /* the rules at the pace the scenes were made at; test_pace checks the rest */
    for (int i = 0; i < d->count; i++) {
        TalkTiming t = E.timing[i];
        if (d->slide[i].kind == TALK_PAGE) t.end[0] = 8.5;
        if (d->slide[i].kind == TALK_VIDEO) t.end[0] = 30;
        talk_engine_set_timing(&E, i, &t);
    }
}

static int at(const char *id) { return talk_deck_find(D, id); }
static bool near(double a, double b) { return fabs(a - b) < 1e-9; }
static bool close_to(double a, double b) { return fabs(a - b) < 1e-6; }

/* Where a sweep (a ping-pong window) shows its scene for `along` scene seconds of its linear
 * triangle: (1 - cos) / 2 of the way across, so it slows to rest at both ends; never nearer its end
 * than 1e-4 s (the hold's gap). For a window that plays forwards; a backwards one moves the same
 * distance down from its begin. Written out here as the rule the engine must follow. */
static double swept(double begin, double length, double along)
{
    double eased = length * (1 - cos(3.14159265358979323846 * along / length)) / 2;
    return begin + fmin(eased, length - 1e-4);
}

/* n frames of the loop, the same step for the slide's clock and the wall */
static void run(int n, double dt)
{
    for (int i = 0; i < n; i++) talk_update(&E, dt, dt, 1, true);
}

static void set_length(int slide, double length)
{
    TalkTiming t = E.timing[slide];
    t.end[0] = length;
    talk_engine_set_timing(&E, slide, &t);
}

/* Rows the talk does not have, for the cases it does not show: a faster rate, a backwards window,
 * a still, a sweep with no fixed second time, a chain that ends in a sweep, a backwards loop, a
 * page of no length, a loop whose last window is a still, a sweep of a backwards window, a chain
 * with a cut that holds (rfid_field until the user's round 2), a cycle whose windows meet and a cycle
 * of two stills. */
static const TalkSlide odd_rows[] = {
    { .id="fast", .section=1, .title="Twice the speed", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SYSTEM, 10, 20 }}, .rate=2, .companion=TALK_COMPANION_TIMELINE },
    { .id="back", .section=1, .title="Backwards", .subtitle="", .kind=TALK_WINDOW, .window={{ TALK_SYSTEM, 30, 20 }} },
    { .id="still", .section=1, .title="A still", .subtitle="", .kind=TALK_WINDOW, .window={{ TALK_SYSTEM, 7, 7 }},
      .companion=TALK_COMPANION_TIMELINE },
    { .id="sweep", .section=1, .title="Back and forth", .subtitle="", .kind=TALK_WINDOW, .window={{ TALK_SCAN, 2, 6 }},
      .end=TALK_END_PINGPONG, .companion=TALK_COMPANION_TIMELINE },
    { .id="chain_sweep", .section=1, .title="A chain, then a sweep", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_RFID, 0, 2 }, { TALK_RFID, 10, 14 }}, .end=TALK_END_PINGPONG },
    { .id="back_loop", .section=1, .title="Backwards, looped", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SCAN, 9, 5 }}, .end=TALK_END_LOOP },
    { .id="empty_page", .section=1, .title="A page of no length", .subtitle="", .kind=TALK_PAGE },
    { .id="still_loop", .section=1, .title="A still that loops", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SYSTEM, 3, 5 }, { TALK_SYSTEM, 9, 9 }}, .end=TALK_END_LOOP },
    { .id="back_sweep", .section=1, .title="Backwards, swept", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SCAN, 6, 2 }}, .end=TALK_END_PINGPONG },
    { .id="chain_hold", .section=1, .title="A chain, then held", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_RFID, 0, 8 }, { TALK_RFID, 29.5, 36.5 }} },
    { .id="cycle_meets", .section=1, .title="A cycle that meets", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SCAN, 2, 4 }, { TALK_SCAN, 4, 5 }}, .end=TALK_END_CYCLE },
    { .id="cycle_stills", .section=1, .title="A cycle of stills", .subtitle="", .kind=TALK_WINDOW,
      .window={{ TALK_SCAN, 3, 3 }, { TALK_SCAN, 6, 6 }}, .end=TALK_END_CYCLE },
};
static TalkDeck odd;

static void make_odd_deck(void)
{
    odd = *talk_deck_all();
    odd.slide = odd_rows;
    odd.count = (int)(sizeof odd_rows / sizeof odd_rows[0]);
}

static void test_init(void)
{
    start(talk_deck(), 0);
    CHECK(E.slide == 0 && E.entry == 1 && E.play == TALK_RUN && E.clock == 0 && E.wall == 0 && E.second_epoch == 1,
          "init: the title, entered once, running from 0");
    CHECK(!E.second_slide && E.taken_by == TALK_BY_NOBODY && !E.link_up && !E.timer_running && E.elapsed == 0 && !E.automatic,
          "init: the player's game, no link yet, the timer stopped at 0:00, AUTO off");
    CHECK(near(E.position, 4.0) && E.part == 0 && E.direction == 1, "init: the title's window at its begin (SYSTEM 4.0)");
    const TalkTiming *vga = &E.timing[at("vga_adapter")];
    CHECK(vga->parts == 2 && vga->begin[0] == 60.0 && vga->end[0] == 67.98 && vga->begin[1] == 103.0 && vga->end[1] == 110.0,
          "init: a window's timing comes from its row, both windows");
    CHECK(E.timing[at("power_board")].parts == 1 && E.timing[at("bot_tt")].usable, "init: one window; every slide usable");
    TalkEngine z;
    talk_engine_init(&z, talk_deck(), NAN);
    CHECK(z.takeover_seconds == 0, "a take-over limit that is not a number reads as none");
    talk_engine_init(&z, talk_deck(), -4);
    CHECK(z.takeover_seconds == 0, "a negative take-over limit reads as none");
    talk_engine_init(&z, talk_deck(), 5);
    CHECK(z.takeover_seconds == 5, "takeover_seconds = 5 is kept");
}

static void test_navigation(void)
{
    start(talk_deck(), 0);
    CHECK(!talk_prev(&E) && E.slide == 0 && E.entry == 1, "previous at the first slide: clamped, nothing entered");
    CHECK(talk_next(&E) && E.slide == 1 && E.entry == 2, "next");
    CHECK(talk_prev(&E) && E.slide == 0 && E.entry == 3, "previous");
    int last = D->count - 1;
    CHECK(talk_goto(&E, last) && E.slide == last && E.slide == at("finale"), "End: the last slide, the finale");
    CHECK(!talk_next(&E) && E.slide == last, "next at the last slide: clamped");
    CHECK(talk_goto(&E, 0) && E.slide == 0, "Home: the first slide");
    unsigned entry = E.entry;
    CHECK(!talk_goto(&E, D->count) && !talk_goto(&E, -1) && E.slide == 0 && E.entry == entry, "no slide outside the deck");
    run(10, 0.1);
    CHECK(talk_goto(&E, 0) && E.slide == 0 && E.entry == entry + 1 && E.clock == 0 && E.wall == 0, "a goto to the slide on screen restarts it");
    run(10, 0.1);
    talk_restart(&E);
    CHECK(E.slide == 0 && E.entry == entry + 2 && E.clock == 0 && E.wall == 0 && E.play == TALK_RUN, "R restarts the slide");

    static const int first[TALK_SECTIONS] = { 0, 1, 2, 5, 6, 9, 22 };
    for (int s = 0; s < TALK_SECTIONS; s++) {
        talk_goto(&E, s == 6 ? 0 : last);
        CHECK(talk_section(&E, s) && E.slide == first[s], "key %d: section %d's first slide (%d)", s, s, E.slide);
    }
    CHECK(!talk_section(&E, 7) && !talk_section(&E, -1), "no section 7 or -1");

    talk_goto(&E, at("rfid_smith"));                        /* the last slide of section 2 */
    CHECK(talk_section_step(&E, 1) && E.slide == at("input_live"), "Tab: section 3");
    CHECK(talk_section_step(&E, 1) && E.slide == at("ctrl_scan"), "Tab: section 4");
    CHECK(talk_section_step(&E, -1) && E.slide == at("input_live"), "Shift+Tab: section 3");
    talk_goto(&E, at("bot_tt"));
    CHECK(talk_section_step(&E, -1) && E.slide == at("ctrl_scan"), "Shift+Tab inside section 5: section 4's first slide");
    talk_goto(&E, at("bot_tt"));
    CHECK(talk_section_step(&E, 1) && E.slide == at("finale"), "Tab inside section 5: the conclusion");
    CHECK(!talk_section_step(&E, 1) && E.slide == at("finale"), "Tab in the last section: nothing");
    talk_goto(&E, 0);
    CHECK(!talk_section_step(&E, -1) && E.slide == 0, "Shift+Tab in the opening: nothing");
    CHECK(talk_section_step(&E, 2) && E.slide == at("rfid_board"), "two sections on");
    CHECK(talk_section_step(&E, 9) && E.slide == at("finale"), "more sections than there are: as far as the deck goes");
    CHECK(talk_section_step(&E, -3) && E.slide == at("input_live"), "three sections back");
    CHECK(!talk_section_step(&E, 0) && E.slide == at("input_live"), "a step of 0 does nothing");

    talk_goto(&E, 0);
    int visited = 1;
    while (talk_next(&E)) visited++;
    CHECK(visited == 23 && E.slide == 22, "Space walks the 23 slides of the talk (%d)", visited);
    while (talk_prev(&E)) visited--;
    CHECK(visited == 1 && E.slide == 0, "and Left walks back to the title");
}

static void test_page_clock(void)
{
    start(talk_deck(), 0);
    int page = at("bot_tt"), video = at("video");
    talk_goto(&E, page);
    run(20, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 5.0) && near(E.position, 5.0) && near(E.played, 5.0) && near(E.wall, 5.0),
          "a page's clock runs (%g)", E.clock);
    CHECK(E.part == 0 && E.direction == 1 && E.cuts == 0, "a page is one part, forwards, without cuts");
    run(13, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 8.25), "8.25 s of 8.5: running");
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 8.5) && near(E.position, 8.5),
          "a page holds on exactly its length: draw(length) is its last picture (%g)", E.clock);
    run(8, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 8.5) && near(E.wall, 10.5), "held: the clock stands, the wall runs on");
    talk_restart(&E);
    run(1, 100);
    CHECK(E.play == TALK_HELD && near(E.clock, 8.5), "one long frame cannot carry a page past its end");
    talk_goto(&E, video);
    run(119, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 29.75), "the video runs");
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 30 - 1e-4) && near(E.position, 30 - 1e-4),
          "the video holds 1e-4 s before its end, so it never restarts (%.6f)", E.clock);
}

/* A page's steps (TalkPage.steps, the user's "space breaks" of 2026-12-07): it holds at each step's end,
 * Space plays the next step from there, Left goes back to the end of the step before, a jump is a cut; seek lands
 * in the right step; AUTO plays the steps on and leaves only after the last; ends that do not rise inside
 * the length are dropped, and a window has none. */
static void set_steps(int slide, double length, int n, const double *ends)
{
    TalkTiming t = E.timing[slide];
    t.end[0] = length;
    t.steps = n + 1;
    for (int i = 0; i < n; i++) t.step_end[i] = ends[i];
    talk_engine_set_timing(&E, slide, &t);
}

static void test_steps(void)
{
    start(talk_deck(), 0);
    int page = at("bot_tt"), next = page + 1;
    static const double ends[2] = { 2, 5 };
    set_steps(page, 8.5, 2, ends);
    talk_goto(&E, page);
    CHECK(talk_step_count(&E) == 3 && E.step == 0 && near(E.timing[page].step_end[2], 8.5), "three steps, the last ending on the length");
    run(7, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 1.75) && E.step == 0, "step 1 plays (%g)", E.clock);
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 2.0), "step 1 holds on its end (%g)", E.clock);
    run(8, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 2.0), "and waits there");
    unsigned cuts = E.cuts, entry = E.entry, epoch = E.second_epoch;
    CHECK(talk_next(&E) && E.slide == page && E.step == 1 && E.play == TALK_RUN && near(E.clock, 2.0),
          "Space: step 2 plays on from where step 1 ended");
    CHECK(E.cuts == cuts && E.entry == entry && E.second_epoch == epoch + 1, "no jump, no cut, no entry; the companion's clock moves again");
    run(4, 0.25);
    CHECK(E.step == 1 && E.play == TALK_RUN && near(E.clock, 3.0), "step 2 runs");
    CHECK(talk_next(&E) && E.step == 2 && near(E.clock, 5.0) && E.cuts == cuts + 1, "Space before step 2 played out: step 3, a cut");
    run(100, 0.25);
    CHECK(E.step == 2 && E.play == TALK_HELD && near(E.clock, 8.5), "the last step holds on the length");
    CHECK(talk_prev(&E) && E.slide == page && E.step == 1 && near(E.clock, 5.0) && E.play == TALK_HELD && E.cuts == cuts + 2,
          "Left: back to the end of step 2, held there, as before the last Space (a cut)");
    CHECK(talk_prev(&E) && E.step == 0 && near(E.clock, 2.0) && E.play == TALK_HELD && E.cuts == cuts + 3, "Left again: the end of step 1");
    talk_pause(&E, true);
    CHECK(talk_next(&E) && E.step == 1 && E.play == TALK_RUN && near(E.clock, 2.0) && !E.user_paused && E.cuts == cuts + 3,
          "Space: step 2 plays from there, no jump");
    run(4, 0.25);
    talk_pause(&E, true);
    CHECK(E.play == TALK_PAUSED && talk_next(&E) && E.step == 2 && E.play == TALK_RUN && !E.user_paused && near(E.clock, 5.0),
          "a paused step: Space plays the next one");
    CHECK(talk_next(&E) && E.slide == next && E.step == 0, "Space on the last step: the next slide");
    CHECK(talk_prev(&E) && E.slide == page && E.step == 0 && near(E.clock, 0), "Left: the slide before, on its first step");
    CHECK(talk_prev(&E) && E.slide == page - 1, "Left on the first step: the slide before");

    /* seek: the step that holds the time */
    talk_goto(&E, page);
    talk_seek(&E, 3.5);
    CHECK(E.step == 1 && near(E.clock, 3.5) && E.play == TALK_PAUSED, "seek 3.5: step 2, paused there");
    talk_seek(&E, 5.0);
    CHECK(E.step == 1 && near(E.clock, 5.0), "seek on a step's end: that step");
    talk_seek(&E, 1e6);
    CHECK(E.step == 2 && near(E.clock, 8.5), "seek past the end: the last step's end");
    talk_restart(&E);
    CHECK(E.step == 0 && near(E.clock, 0), "R: the first step");

    /* AUTO: the steps one after the other; the slide waits for its last step */
    static const double long_ends[2] = { 4, 9 };
    set_steps(page, 14, 2, long_ends);
    talk_goto(&E, page);
    talk_set_auto(&E, true);
    run(20, 0.25);
    CHECK(E.step == 1 && E.play == TALK_RUN && near(E.clock, 5.0), "AUTO: step 2 follows step 1 at once (%g)", E.clock);
    run(24, 0.25);
    CHECK(E.slide == page && E.step == 2 && near(E.clock, 11.0), "10 s planned, 14 s of steps: AUTO waits for the last step");
    run(12, 0.25);
    CHECK(E.slide == page && E.play == TALK_HELD, "the last step played out");
    run(1, 0.25);
    CHECK(E.slide == next, "then the next slide");
    talk_goto(&E, page);
    talk_pause(&E, true);
    run(41, 0.25);
    CHECK(E.slide == next, "a paused stepped slide does not stop AUTO");
    talk_set_auto(&E, false);

    /* ends that cannot be steps; a window has none */
    static const double bad[5] = { 5, 2, 9, NAN, 20 };
    set_steps(page, 8.5, 5, bad);
    CHECK(E.timing[page].steps == 2 && near(E.timing[page].step_end[0], 5) && near(E.timing[page].step_end[1], 8.5),
          "ends out of order, past the length or not numbers are dropped (%d steps)", E.timing[page].steps);
    int window = at("tree_real");
    TalkTiming w = E.timing[window];
    w.steps = 3;
    w.step_end[0] = 1;
    w.step_end[1] = 2;
    talk_engine_set_timing(&E, window, &w);
    talk_goto(&E, window);
    CHECK(E.timing[window].steps == 1 && talk_step_count(&E) == 1, "a window has no steps");
    TalkEngine none;
    memset(&none, 0, sizeof none);
    CHECK(talk_step_count(&none) == 1 && talk_step_count(NULL) == 1, "no deck: one step");
}

static void test_window_clock(void)
{
    start(talk_deck(), 0);
    int s = at("power_board");                              /* SYSTEM 38.0 to 51.99, HOLD, rate 0 */
    talk_goto(&E, s);
    CHECK(near(E.position, 38.0) && E.part == 0 && E.direction == 1, "a window starts at its begin");
    run(28, 0.25);
    CHECK(E.play == TALK_RUN && near(E.position, 45.0) && near(E.played, 7.0) && near(E.clock, 7.0),
          "rate 0 reads as 1: a scene second a second (%g)", E.position);
    run(27, 0.25);
    CHECK(E.play == TALK_RUN && near(E.position, 51.75), "13.75 s in: %g", E.position);
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.position, 51.99 - 1e-4), "held on end - 1e-4: %.5f", E.position);
    CHECK(near(E.clock, 13.99) && near(E.played, 13.99), "the clock stops when the end is reached, not at the frame's end (%.6f)", E.clock);
    unsigned cuts = E.cuts;
    run(40, 0.25);
    CHECK(E.play == TALK_HELD && near(E.position, 51.99 - 1e-4) && E.cuts == cuts && near(E.clock, 13.99), "a held window stays held");

    /* the scene's own rate: the input board's stage plays at 0.4 (main.c:290), so 12 scene seconds last 30 s */
    talk_goto(&E, at("input_live"));
    for (int i = 0; i < 10; i++) talk_update(&E, 0.5, 0.5, 0.4, true);
    CHECK(close_to(E.played, 2.0) && near(E.clock, 5.0) && close_to(E.position, swept(24.0, 11.9, 2.0)),
          "scene_rate 0.4: 5 s of clock play 2 scene seconds of the sweep (shown eased at %g)", E.position);
    talk_goto(&E, s);
    talk_update(&E, 1, 1, NAN, true);
    talk_update(&E, 1, 1, -2, true);
    talk_update(&E, 1, 1, 0, true);
    CHECK(near(E.position, 41.0), "a scene rate that is not a positive number reads as 1 (%g)", E.position);
    talk_update(&E, NAN, NAN, 1, true);
    talk_update(&E, -1, -1, 1, true);
    talk_update(&E, INFINITY, INFINITY, 1, true);
    CHECK(near(E.position, 41.0) && near(E.wall, 3.0) && near(E.clock, 3.0), "a step that is not a positive number moves nothing");

    /* a row's own rate */
    make_odd_deck();
    start(&odd, 0);
    CHECK(E.slide == 0 && near(E.position, 10.0), "rate 2: starts at SYSTEM 10");
    run(10, 0.25);
    CHECK(near(E.position, 15.0) && near(E.clock, 2.5) && near(E.played, 5.0), "rate 2: 2.5 s of clock play 5 scene seconds");
    run(9, 0.25);
    CHECK(E.play == TALK_RUN && near(E.position, 19.5), "rate 2: running at 19.5");
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.position, 20 - 1e-4) && near(E.clock, 5.0), "rate 2: a 10 s window holds after 5 s of clock");
}

static void test_backwards_and_stills(void)
{
    make_odd_deck();
    start(&odd, 0);
    set_length(at("empty_page"), 0);
    talk_goto(&E, at("back"));                              /* SYSTEM 30 to 20 */
    CHECK(near(E.position, 30.0) && E.direction == -1, "a backwards window starts at its begin, its time running down");
    run(8, 0.5);
    CHECK(near(E.position, 26.0) && E.direction == -1 && E.play == TALK_RUN, "backwards: 4 s later at 26");
    CHECK(talk_playback_rate(&E, 1) == 0, "backwards: the published rate is 0 (the second display only runs forwards)");
    run(12, 0.5);
    CHECK(E.play == TALK_HELD && near(E.position, 20 + 1e-4), "backwards: held 1e-4 inside its end (%.5f)", E.position);

    talk_goto(&E, at("still"));                             /* SYSTEM 7 to 7 */
    CHECK(E.play == TALK_HELD && near(E.position, 7.0) && E.clock == 0, "end == begin is held at once, on its time");
    run(4, 0.25);
    CHECK(E.play == TALK_HELD && E.clock == 0 && near(E.position, 7.0) && talk_playback_rate(&E, 1) == 0, "a still stays still");
    talk_goto(&E, at("empty_page"));
    CHECK(E.play == TALK_HELD && E.clock == 0, "a page of no length is held at once");

    talk_goto(&E, at("still_loop"));                        /* SYSTEM 3 to 5, then the still 9: LOOP cannot loop a still */
    unsigned cuts = E.cuts;
    run(4, 0.25);
    CHECK(E.play == TALK_RUN && near(E.position, 4.0), "the first window plays");
    run(4, 0.25);
    CHECK(E.play == TALK_HELD && near(E.position, 9.0) && E.part == 1 && E.cuts == cuts + 1,
          "a still last window can only hold: the chain's cut, then held on it (%g)", E.position);

    talk_goto(&E, at("back_loop"));                         /* SCAN 9 to 5, looped */
    cuts = E.cuts;
    run(7, 0.5);
    CHECK(near(E.position, 5.5) && E.direction == -1, "a backwards loop runs down");
    run(1, 0.5);
    CHECK(near(E.position, 9.0) && E.cuts == cuts + 1 && E.play == TALK_RUN, "and wraps to its begin with a cut");
}

static void test_chains_loops(void)
{
    make_odd_deck();
    start(&odd, 0);
    /* RFID 0 to 8, then 29.5 to 36.5, held: the jump between them is a cut */
    talk_goto(&E, at("chain_hold"));
    unsigned cuts = E.cuts;
    run(15, 0.5);
    CHECK(E.part == 0 && near(E.position, 7.5) && E.cuts == cuts, "a chain's first window");
    run(1, 0.5);
    CHECK(E.part == 1 && near(E.position, 29.5) && E.cuts == cuts + 1, "a chained cut counts a cut: 8 > 29.5 (%g)", E.position);
    run(13, 0.5);
    CHECK(E.play == TALK_RUN && near(E.position, 36.0), "the second window plays");
    run(1, 0.5);
    CHECK(E.play == TALK_HELD && near(E.position, 36.5 - 1e-4) && E.cuts == cuts + 1 && near(E.clock, 15.0),
          "the chain holds at the end of its last window");

    start(talk_deck(), 0);
    /* sys_overview: SYSTEM 0 to 4, then 4 to 8 looped: a chain that meets is one motion */
    talk_goto(&E, at("sys_overview"));
    cuts = E.cuts;
    run(8, 0.5);
    CHECK(E.part == 1 && near(E.position, 4.0) && E.cuts == cuts, "a chain whose windows meet has no cut");
    run(7, 0.5);
    CHECK(E.part == 1 && near(E.position, 7.5) && E.cuts == cuts, "the last window plays");
    run(1, 0.5);
    CHECK(E.part == 1 && near(E.position, 4.0) && E.cuts == cuts + 1 && E.play == TALK_RUN,
          "LOOP: back to the start of the last window, a cut (%g)", E.position);
    run(8, 0.5);
    CHECK(E.cuts == cuts + 2 && near(E.position, 4.0) && near(E.clock, 12.0), "every wrap counts a cut; the clock runs on");

    /* the title: SYSTEM 4 to 8, one window looped */
    talk_goto(&E, 0);
    cuts = E.cuts;
    run(15, 0.25);
    CHECK(near(E.position, 7.75) && E.cuts == cuts, "the title's loop, before its end");
    run(1, 0.25);
    CHECK(near(E.position, 4.0) && E.cuts == cuts + 1, "wrapped once");
    run(2, 0.25);
    run(1, 10.0);
    CHECK(near(E.position, 6.5) && E.cuts == cuts + 3, "a 10 s frame wraps twice and lands where the loop would be (%g)", E.position);
    bool inside = true;
    for (int i = 0; i < 2000; i++) {
        talk_update(&E, 0.013 + 0.011 * (i % 7), 0.02, 1, true);
        if (E.position < 4.0 || E.position > 8.0 - 1e-4 + 1e-12 || E.play != TALK_RUN) inside = false;
    }
    CHECK(inside, "a loop stays inside its window and never holds");

    /* vga_adapter: SYSTEM 60 to 67.98, then 103 to 110 looped */
    talk_goto(&E, at("vga_adapter"));
    cuts = E.cuts;
    run(15, 0.5);
    CHECK(E.part == 0 && near(E.position, 67.5), "the adapter seats");
    run(1, 0.5);
    CHECK(E.part == 1 && close_to(E.position, 103.02) && E.cuts == cuts + 1, "the chained cut to the RGB pass (%g)", E.position);
    run(13, 0.5);
    CHECK(E.part == 1 && close_to(E.position, 109.52), "the RGB pass plays");
    run(1, 0.5);
    CHECK(E.part == 1 && close_to(E.position, 103.02) && E.cuts == cuts + 2, "and loops alone: the seating is not shown again");

    talk_goto(&E, at("rfid_board"));
    cuts = E.cuts;
    run(48, 0.5);
    CHECK(E.part == 0 && close_to(E.position, 40.05) && E.cuts == cuts + 1 && E.play == TALK_RUN,
          "the long board read loops on its own (%g)", E.position);
    talk_goto(&E, at("rfid_field"));
    cuts = E.cuts;
    run(14, 0.5);
    CHECK(E.part == 0 && close_to(E.position, 29.5) && E.cuts == cuts + 1 && E.play == TALK_RUN,
          "the RFID load edge loops on its own (%g)", E.position);

    /* a cycle whose windows meet: SCAN 2 to 4, 4 to 5; the joint is one motion, the wrap a cut */
    make_odd_deck();
    start(&odd, 0);
    talk_goto(&E, at("cycle_meets"));
    cuts = E.cuts;
    run(5, 0.5);
    CHECK(E.part == 1 && near(E.position, 4.5) && E.cuts == cuts, "a cycle's windows that meet: no cut between them");
    run(1, 0.5);
    CHECK(E.part == 0 && near(E.position, 2.0) && E.cuts == cuts + 1, "the wrap back to the first window is a cut (%g)", E.position);
    /* a cycle of two stills has nothing to play: it holds, on the last as a chain of stills does */
    talk_goto(&E, at("cycle_stills"));
    run(2, 0.5);
    CHECK(E.play == TALK_HELD && E.part == 1 && near(E.position, 6.0), "a cycle of stills holds (%g)", E.position);
}

static void test_pingpong(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("input_live"));                        /* SYSTEM 24.0 to 35.9, ping-pong */
    unsigned cuts = E.cuts;
    run(23, 0.5);
    CHECK(close_to(E.played, 11.5) && close_to(E.position, swept(24.0, 11.9, 11.5)) && E.direction == 1,
          "out: 11.5 s along, the scene eased to %g", E.position);
    run(1, 0.5);
    CHECK(close_to(E.played, 11.8) && close_to(E.position, swept(24.0, 11.9, 11.8)) && E.direction == -1 && E.cuts == cuts &&
          E.play == TALK_RUN, "PINGPONG flips direction at the end, no cut (%g)", E.position);
    run(23, 0.5);
    CHECK(close_to(E.played, 0.3) && close_to(E.position, swept(24.0, 11.9, 0.3)) && E.direction == -1, "back to 0.3 s along (%g)",
          E.position);
    run(1, 0.5);
    CHECK(close_to(E.played, 0.2) && close_to(E.position, swept(24.0, 11.9, 0.2)) && E.direction == 1 && E.cuts == cuts,
          "and flips again at the begin, no cut (%g)", E.position);
    bool inside = true, both = false;
    int turns = 0, way = E.direction;
    for (int i = 0; i < 10000; i++) {
        talk_update(&E, 0.017, 0.017, 0.4, true);
        if (E.position < 24.0 || E.position > 35.9 - 1e-4 + 1e-9 || E.play != TALK_RUN) inside = false;
        if (E.direction != way) { turns++; way = E.direction; }
        if (talk_playback_rate(&E, 0.4) != 0) both = true;
    }
    CHECK(inside && turns >= 4 && E.cuts == cuts, "170 s of sweeping at the stage's rate: inside the window, %d turns, never a cut", turns);
    CHECK(!both, "input_live publishes rate 0 throughout: the second display sits on its fixed time (second_time 29)");

    make_odd_deck();
    start(&odd, 0);
    talk_goto(&E, at("sweep"));                             /* SCAN 2 to 6, ping-pong, no second_time */
    run(4, 0.5);
    CHECK(E.direction == 1 && close_to(E.position, 4.0) && talk_playback_rate(&E, 1) == 1,
          "a sweep publishes its mean rate on the way out, steady (its middle: %g)", E.position);
    run(5, 0.5);
    CHECK(E.direction == -1 && close_to(E.played, 3.5) && close_to(E.position, swept(2, 4, 3.5)) && talk_playback_rate(&E, 1) == 0,
          "and 0 on the way back (%g)", E.position);
    talk_goto(&E, at("chain_sweep"));                       /* RFID 0 to 2, then 10 to 14 swept */
    unsigned c = E.cuts;
    run(4, 0.5);
    CHECK(E.part == 1 && near(E.position, 10.0) && E.cuts == c + 1, "a chain into a sweep: the cut");
    bool stays = true;
    for (int i = 0; i < 200; i++) {
        run(1, 0.25);
        if (E.part != 1 || E.position < 10.0 || E.position > 14.0) stays = false;
    }
    CHECK(stays && E.cuts == c + 1, "the sweep stays on the last window and never cuts again");
}

/* A sweep's turns: input_live at the loop's own pace, 70 frames a second and the stage's rate 0.4.
 * played and the clocks run straight and turn when the triangle did; the scene's time follows the
 * eased triangle, so at every turn the camera comes to rest instead of bouncing back at full speed.
 * Then a sweep of a backwards window, eased the same way. */
static void test_sweep_turns(void)
{
    const double begin = 24.0, length = 11.9, rate = 0.4, dt = 1.0 / 70, step = rate * dt;
    start(talk_deck(), 0);
    talk_goto(&E, at("input_live"));
    CHECK(E.position == begin && E.direction == 1, "the sweep starts on its begin");
    talk_seek(&E, length / 2);
    CHECK(close_to(E.position, begin + length / 2), "half way out it is half way across, as the triangle was (%g)", E.position);
    talk_seek(&E, length / 4);
    CHECK(close_to(E.position, swept(begin, length, length / 4)) && E.position < begin + length / 4 - 1,
          "a quarter out it is behind the triangle: it set off from rest (%g, the triangle's %g)", E.position, begin + length / 4);
    talk_seek(&E, length);
    CHECK(near(E.position, begin + length - 1e-4), "at the far turn: 1e-4 s inside its end, as a held window (%.6f)", E.position);
    talk_seek(&E, 2 * length);
    CHECK(close_to(E.position, begin), "out and back: on its begin again (%g)", E.position);

    talk_goto(&E, at("input_live"));                        /* the slide again, from its start */
    unsigned cuts = E.cuts;
    int turns = 0, way = E.direction;
    bool straight = true, follows = true, runs = true, on_time = true;
    double was_position = E.position, was_played = E.played, was_clock = E.clock, was_moved = 0;
    double jolt = 0, at_turn = 0, fastest = 0;
    for (int i = 0; i < 12000; i++) {                       /* 171 s: five turns */
        talk_update(&E, dt, dt, rate, true);
        double moved = E.position - was_position;
        if (!close_to(E.clock - was_clock, dt)) straight = false;
        if (E.direction == way && fabs(fabs(E.played - was_played) - step) > 1e-9) straight = false;
        if (!close_to(E.position, swept(begin, length, E.played))) follows = false;
        if (E.play != TALK_RUN || E.cuts != cuts) runs = false;
        if (i > 0) jolt = fmax(jolt, fabs(moved - was_moved));
        fastest = fmax(fastest, fabs(moved));
        if (E.direction != way) {
            turns++;
            way = E.direction;
            at_turn = fmax(at_turn, fmax(fabs(moved), fabs(was_moved)));
            double turned = turns * length / rate;          /* when the triangle reached that end */
            if (E.clock < turned - 1e-9 || E.clock > turned + dt + 1e-9) on_time = false;
        }
        was_moved = moved;
        was_position = E.position;
        was_played = E.played;
        was_clock = E.clock;
    }
    CHECK(runs && turns == 5 && on_time, "171 s at 70 frames a second: %d turns, each the frame the triangle turned (every %.2f s), "
          "never held, never a cut", turns, length / rate);
    CHECK(straight, "played and the clock run straight: %.6f scene s and %.6f s a frame, reflected at a turn", step, dt);
    CHECK(follows, "the scene's time is the eased triangle at every frame");
    CHECK(at_turn < 0.01 * step, "at each turn the camera is at rest: it moves %.1e s a frame there, %.1e on average", at_turn, step);
    CHECK(jolt < 0.02 * step, "no bounce: its speed changes by at most %.1e s a frame from one frame to the next (a bare turn: %.1e)",
          jolt, 2 * step);
    CHECK(fabs(fastest / step - 3.14159265358979323846 / 2) < 0.01, "through the middle it moves pi/2 times its mean speed (%.4f)",
          fastest / step);

    make_odd_deck();
    start(&odd, 0);
    talk_goto(&E, at("back_sweep"));                        /* SCAN 6 down to 2, swept */
    run(2, 0.5);
    CHECK(close_to(E.position, 6 - swept(0, 4, 1.0)) && E.direction == -1, "a backwards sweep eases its time down from its begin (%g)",
          E.position);
    run(6, 0.5);
    CHECK(near(E.position, 2 + 1e-4), "its far turn: 1e-4 s inside its end (%.6f)", E.position);
    run(1, 0.5);
    CHECK(close_to(E.position, 6 - swept(0, 4, 3.5)) && E.direction == 1, "and back up, eased the same way (%g)", E.position);
}

static void test_warming(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("rfid_board"));                        /* RFID 40.0 to 63.95 */
    for (int i = 0; i < 10; i++) talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.play == TALK_WARMING && E.clock == 0 && E.played == 0 && near(E.position, 40.0) && near(E.wall, 2.5),
          "warming keeps the clock at 0 and the window on its first frame; the wall runs");
    CHECK(talk_playback_rate(&E, 1) == 0, "warming: rate 0");
    run(4, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 1.0) && near(E.position, 41.0), "warm: plays from its start");
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.play == TALK_WARMING && E.clock == 0 && near(E.position, 40.0), "data that goes away: back to the first frame");
    talk_pause(&E, true);
    CHECK(E.play == TALK_WARMING && E.user_paused, "a pause while warming waits for the data");
    run(2, 0.25);
    CHECK(E.play == TALK_PAUSED && E.clock == 0, "warm and paused: paused on the first frame");
    talk_pause(&E, false);
    talk_seek(&E, 3);
    talk_update(&E, 0.25, 0.25, 1, false);
    run(1, 0.25);
    CHECK(E.play == TALK_PAUSED && E.clock == 0, "a seek made before the data is warm starts over (the script waits: until ready)");
    make_odd_deck();
    start(&odd, 0);
    talk_goto(&E, at("still"));
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.play == TALK_WARMING, "a still warms too");
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.position, 7.0), "and is held at once when warm");
}

static void test_pause_and_hand(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("ctrl_board"));
    run(4, 0.25);
    talk_pause(&E, true);
    CHECK(E.play == TALK_PAUSED && E.user_paused && !E.manual, "P: paused");
    run(4, 0.25);
    CHECK(near(E.clock, 1.0) && near(E.position, 9.0) && near(E.wall, 2.0), "paused: the clock stands, the wall runs");
    CHECK(talk_playback_rate(&E, 1) == 0, "paused: rate 0");
    unsigned epoch = E.second_epoch;
    talk_pause(&E, true);
    CHECK(E.second_epoch == epoch && E.play == TALK_PAUSED, "a second pause changes nothing");
    talk_pause(&E, false);
    run(4, 0.25);
    CHECK(E.play == TALK_RUN && !E.user_paused && near(E.clock, 2.0), "P again: resumed");
    talk_hold_for_hand(&E);
    CHECK(E.play == TALK_PAUSED && E.user_paused && E.manual, "the presenter's hand on the camera: as a pause, marked manual");
    talk_pause(&E, false);
    CHECK(E.play == TALK_RUN && E.manual, "resumed: manual stays, so the loop eases the camera home");
    talk_restart(&E);
    CHECK(!E.manual && !E.user_paused, "a restart clears the hand and the pause");
    talk_hold_for_hand(&E);
    talk_next(&E);
    CHECK(!E.manual && !E.user_paused && E.play == TALK_RUN, "the next slide starts clean");

    talk_goto(&E, at("bot_tt"));
    run(40, 0.25);
    talk_pause(&E, true);
    CHECK(E.play == TALK_HELD && E.user_paused, "a pause on a held slide leaves it held (the button says REPLAY)");
    talk_pause(&E, false);
    CHECK(E.play == TALK_HELD && !E.user_paused, "and so does the resume");
    talk_hold_for_hand(&E);
    CHECK(E.play == TALK_HELD && E.manual, "the hand on a held slide: held, manual");
}

static void test_seek(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("power_board"));
    unsigned epoch = E.second_epoch, cuts = E.cuts;
    talk_seek(&E, 5);
    CHECK(near(E.position, 43.0) && near(E.clock, 5.0) && E.play == TALK_PAUSED && E.user_paused, "seek: this clock, paused");
    CHECK(E.second_epoch == epoch + 1 && E.cuts == cuts, "seek: a new epoch, no cut");
    talk_seek(&E, 100);
    CHECK(near(E.position, 51.99 - 1e-4) && near(E.clock, 13.99) && E.play == TALK_PAUSED, "seek past a held end: its last frame, paused");
    talk_pause(&E, false);
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 13.99), "resumed at the end: held");
    talk_seek(&E, -3);
    CHECK(near(E.position, 38.0) && E.clock == 0, "a negative seek: the start");
    talk_seek(&E, NAN);
    CHECK(near(E.position, 38.0) && E.clock == 0, "a seek that is not a number: the start");

    talk_goto(&E, 0);
    cuts = E.cuts;
    talk_seek(&E, 10);
    CHECK(near(E.position, 6.0) && near(E.clock, 10.0) && E.cuts == cuts, "seek on a loop: where the loop is after 10 s, without cuts");
    talk_goto(&E, at("vga_adapter"));
    talk_seek(&E, 20);
    CHECK(E.part == 1 && close_to(E.position, 108.02), "seek across a chain and a loop (%g)", E.position);
    talk_goto(&E, at("input_live"));
    talk_seek(&E, 15);
    CHECK(close_to(E.played, 8.8) && close_to(E.position, swept(24.0, 11.9, 8.8)) && E.direction == -1,
          "seek on a ping-pong: on its way back, eased (the scene's own rate taken as 1; %g)", E.position);

    talk_goto(&E, at("bot_tt"));
    talk_seek(&E, 3);
    CHECK(near(E.clock, 3.0) && near(E.position, 3.0) && E.play == TALK_PAUSED, "seek on a page");
    talk_pause(&E, false);
    run(4, 0.25);
    CHECK(E.play == TALK_RUN && near(E.clock, 4.0), "and it plays on from there");
    talk_seek(&E, 100);
    CHECK(near(E.clock, 8.5), "seek past a page's end: its length");
    talk_goto(&E, at("video"));
    talk_seek(&E, 100);
    CHECK(near(E.clock, 30 - 1e-4), "seek past the video's end: 1e-4 s before it");
}

static void test_cover(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("ctrl_board"));
    run(4, 0.25);
    unsigned epoch = E.second_epoch;
    CHECK(talk_playback_rate(&E, 1) == 1, "running: rate 1");
    talk_cover(&E, true);
    CHECK(E.covered && E.play == TALK_RUN && E.second_epoch == epoch + 1, "SOURCE CODE opens: covered, play keeps its value, a new epoch");
    run(8, 0.25);
    CHECK(near(E.clock, 1.0) && near(E.played, 1.0) && near(E.position, 9.0) && near(E.wall, 3.0) && E.play == TALK_RUN,
          "covered: the clock and played stand still, the wall runs");
    CHECK(talk_playback_rate(&E, 1) == 0, "covered: the published rate is 0");
    talk_cover(&E, true);
    CHECK(E.second_epoch == epoch + 1, "covered again: nothing changes");
    talk_cover(&E, false);
    CHECK(!E.covered && E.second_epoch == epoch + 2 && talk_playback_rate(&E, 1) == 1, "closed: a new epoch, rate 1 again");
    run(4, 0.25);
    CHECK(near(E.clock, 2.0) && near(E.position, 10.0), "a slide that was running goes on from where it stood");

    talk_cover(&E, true);
    CHECK(talk_next(&E) && E.slide == at("power_board") && E.clock == 0, "Space while covered: the next slide, from 0");
    double first = D->slide[E.slide].window[0].begin;   /* power_board's first frame (the deck's row) */
    run(8, 0.25);
    CHECK(E.clock == 0 && near(E.position, first), "a slide entered while covered waits on its first frame");
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.play == TALK_RUN && E.clock == 0, "covered and not warm: play keeps its value");
    talk_cover(&E, false);
    run(2, 0.25);
    CHECK(near(E.clock, 0.5) && near(E.position, first + 0.5), "and starts at 0 when the window closes");

    talk_goto(&E, at("bot_tt"));
    run(40, 0.25);
    talk_cover(&E, true);
    run(4, 0.25);
    CHECK(E.play == TALK_HELD, "a held slide stays held under the window");
    talk_cover(&E, false);
    talk_restart(&E);
    talk_pause(&E, true);
    talk_cover(&E, true);
    run(4, 0.25);
    talk_cover(&E, false);
    CHECK(E.play == TALK_PAUSED && E.clock == 0, "a paused slide stays paused under the window");

    talk_timer_run(&E, true);
    double elapsed = E.elapsed;
    talk_cover(&E, true);
    run(4, 0.25);
    CHECK(near(E.elapsed, elapsed + 1.0), "the talk timer runs on while covered");
    talk_cover(&E, false);
}

/* ---- the override (the user's rule, 2026-12-06: "the toggle is always a manual thing") ---- */

static void test_takeover_table(void)
{
    start(talk_deck(), 0);
    CHECK(talk_takeover_available(&E) && !E.second_slide && E.taken_by == TALK_BY_NOBODY,
          "the title: T can act (the link still down); the override starts off");
    talk_goto(&E, at("input_live"));
    CHECK(!E.second_slide, "input_live does not take the second display by itself");
    talk_set_link(&E, true);
    CHECK(!E.second_slide && talk_takeover_available(&E), "nor when the link comes up");

    /* T on input_live: on, by the presenter, taken_for from 0 */
    run(4, 0.25);
    talk_takeover_toggle(&E);
    CHECK(E.second_slide && E.taken_by == TALK_BY_PRESENTER && E.taken_for == 0 && !E.second_returned, "T: the override is on");
    run(4, 0.25);
    CHECK(near(E.taken_for, 1.0), "taken_for counts the seconds it has been on");

    /* slide changes to every kind of view, and to none: still on, whichever way the deck moves */
    talk_goto(&E, at("rfid_board"));
    CHECK(E.second_slide && E.taken_by == TALK_BY_PRESENTER, "input_live > rfid_board (the timeline): still on");
    talk_next(&E);
    CHECK(E.slide == at("rfid_field") && E.second_slide, "rfid_board > rfid_field: still on");
    talk_next(&E);
    CHECK(E.slide == at("rfid_smith") && E.second_slide, "rfid_field > rfid_smith (a page companion): still on");
    talk_goto(&E, at("sys_blocks"));
    CHECK(E.second_slide, "rfid_smith > sys_blocks (no view: the presentation card): still on");
    talk_goto(&E, at("video"));
    CHECK(E.second_slide, "sys_blocks > video: still on");
    talk_next(&E);
    CHECK(E.slide == at("engine_vectors") && E.second_slide, "video > engine_vectors (no view): still on");
    talk_prev(&E);
    talk_section_step(&E, -1);
    talk_section(&E, 0);
    CHECK(E.slide == 0 && E.second_slide, "back, a section back, the title: still on");
    talk_goto(&E, D->count - 1);
    CHECK(E.slide == at("finale") && E.second_slide, "End: still on");

    /* nothing else turns it off: R, a goto to the slide on screen, time, the link, AUTO */
    talk_restart(&E);
    talk_goto(&E, E.slide);
    CHECK(E.second_slide, "R and a goto to the slide on screen: still on");
    run(400, 0.25);
    CHECK(E.second_slide && near(E.taken_for, 101.0), "100 s later: still on (no timer)");
    talk_set_link(&E, false);
    CHECK(E.second_slide && talk_takeover_available(&E), "the link drops: still on, T still acts");
    talk_set_link(&E, true);
    CHECK(E.second_slide && E.taken_by == TALK_BY_PRESENTER, "the link comes back: still on");
    talk_set_auto(&E, true);
    run(200, 0.25);
    CHECK(E.automatic && E.slide != at("finale") && E.second_slide, "AUTO on, playing the deck by itself: still on");
    talk_set_auto(&E, false);
    CHECK(E.second_slide, "AUTO off: still on");

    /* T again: off, the visitor's game; and it stays off the same way */
    talk_takeover_toggle(&E);
    CHECK(!E.second_slide && E.taken_by == TALK_BY_NOBODY && E.second_returned && E.taken_for == 0, "T again: off, the game comes back");
    talk_goto(&E, at("input_live"));
    talk_next(&E);
    talk_goto(&E, at("rfid_smith"));
    CHECK(!E.second_slide, "slide changes, input_live among them: still off");
    talk_set_auto(&E, true);
    run(200, 0.25);
    talk_set_auto(&E, false);
    talk_set_link(&E, false);
    talk_set_link(&E, true);
    CHECK(!E.second_slide, "AUTO, time and the link: still off");

    /* T acts everywhere: in AUTO, with the link down, on a slide without a view */
    talk_set_auto(&E, true);
    talk_takeover_toggle(&E);
    CHECK(E.second_slide, "T in AUTO: on");
    talk_takeover_toggle(&E);
    talk_set_auto(&E, false);
    talk_set_link(&E, false);
    talk_takeover_toggle(&E);
    CHECK(E.second_slide, "T with the link down: on");
    talk_takeover_toggle(&E);
    talk_set_link(&E, true);
    talk_goto(&E, at("sys_blocks"));
    talk_takeover_toggle(&E);
    CHECK(E.second_slide, "T on a slide without a view of its own: on (the presentation card)");

    /* set: the script's takeover on|off */
    talk_takeover_set(&E, false);
    CHECK(!E.second_slide, "set off: the game");
    talk_takeover_set(&E, false);
    CHECK(!E.second_slide, "set off again: still the game");
    talk_takeover_set(&E, true);
    CHECK(E.second_slide && E.taken_by == TALK_BY_PRESENTER, "set on: on");
    unsigned epoch = E.second_epoch;
    talk_takeover_set(&E, true);
    CHECK(E.second_slide && E.second_epoch == epoch, "set on again: nothing changes");
}

/* takeover_seconds (config/talk.conf) is not read any more: whatever it says, only T turns the override off. */
static void test_takeover_limit(void)
{
    start(talk_deck(), 5);                                 /* takeover_seconds = 5 */
    talk_set_link(&E, true);
    talk_goto(&E, at("bot_tt"));
    talk_takeover_toggle(&E);
    run(40, 0.25);
    CHECK(E.second_slide && near(E.taken_for, 10.0), "takeover_seconds = 5: still on after 10 s");
    talk_next(&E);
    run(400, 0.25);
    CHECK(E.second_slide, "and after a slide change and 100 s more");
    talk_takeover_toggle(&E);
    CHECK(!E.second_slide, "T turns it off");
}

static void test_link(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("bot_tt"));
    unsigned epoch = E.second_epoch;
    talk_set_link(&E, true);
    CHECK(E.link_up && !E.second_slide && E.second_epoch == epoch, "link up: noted, nothing taken, the same epoch");
    talk_takeover_toggle(&E);
    epoch = E.second_epoch;
    talk_set_link(&E, false);
    CHECK(!E.link_up && E.second_slide && !E.second_returned && E.second_epoch == epoch, "link down: the override stays on");
    talk_set_link(&E, true);
    CHECK(E.link_up && E.second_slide && E.second_epoch == epoch, "link up again: still on, the same epoch");
}

/* One frame of the loop in its own order (talk_loop.inc, CONTRACT.md 8.2): 5 the link, 6 the game
 * reads second_returned, 7 the frame's command, 8 the cover and talk_update. Returns what step 6 saw. */
static bool frame(bool link_up, void (*command)(void))
{
    talk_set_link(&E, link_up);
    bool seen = E.second_returned;
    if (command) command();
    talk_cover(&E, false);
    talk_update(&E, 0.25, 0.25, 1, true);
    return seen;
}

static void press_t(void) { talk_takeover_toggle(&E); }
static void press_space(void) { talk_next(&E); }

static void test_returned(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("bot_tt"));
    CHECK(!frame(true, press_t) && E.second_slide, "frame 1: T turns the override on; nothing returned");
    CHECK(!frame(true, NULL) && !frame(true, NULL), "frames 2, 3: on");
    CHECK(!frame(true, press_t) && !E.second_slide, "frame 4: T turns it off (after the game's step)");
    CHECK(frame(true, NULL), "frame 5: the game sees the return");
    CHECK(!frame(true, NULL) && !frame(true, NULL), "frames 6, 7: once only");

    talk_goto(&E, at("rfid_board"));
    frame(true, press_t);
    CHECK(!frame(true, press_space) && E.slide == at("rfid_field") && E.second_slide, "Space into the field: still on, no return");
    CHECK(!frame(true, press_space) && E.slide == at("rfid_smith") && E.second_slide, "Space into a page companion: still on, no return");
    CHECK(!frame(false, NULL) && !frame(false, NULL) && E.second_slide, "the link drops: still on, no return");
    CHECK(!frame(true, press_t) && frame(true, NULL) && !frame(true, NULL), "T off: the next frame sees it once");
}

/* ---- the talk timer ---- */

static void test_timer(void)
{
    start(talk_deck(), 0);
    run(8, 0.25);
    CHECK(!E.timer_running && E.elapsed == 0, "on the title the timer waits");
    talk_next(&E);
    CHECK(E.timer_running, "the first Space off the title starts it");
    run(40, 0.25);
    CHECK(near(E.elapsed, 10.0) && near(E.section_elapsed[1], 10.0), "10 s in the system section");
    talk_goto(&E, at("rfid_board"));
    run(8, 0.25);
    CHECK(near(E.elapsed, 12.0) && near(E.section_elapsed[2], 2.0) && near(E.section_elapsed[1], 10.0), "each section counts its own");
    talk_pause(&E, true);
    run(4, 0.25);
    CHECK(near(E.elapsed, 13.0), "the timer counts true seconds while the slide is paused");
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(near(E.elapsed, 13.25), "and while it warms");
    talk_goto(&E, 0);
    CHECK(E.timer_running && near(E.elapsed, 13.25), "Home does not reset it");
    run(3, 0.25);
    CHECK(near(E.section_elapsed[0], 0.75), "the title's time counts as the opening's");
    talk_next(&E);
    CHECK(E.timer_running && near(E.elapsed, 14.0), "off the title again: it runs on, nothing restarts");
    talk_timer_run(&E, false);
    run(8, 0.25);
    CHECK(!E.timer_running && near(E.elapsed, 14.0), "a click stops it");
    talk_goto(&E, 0);
    talk_next(&E);
    CHECK(!E.timer_running, "stopped after a start: leaving the title does not start it again");
    talk_timer_run(&E, true);
    run(4, 0.25);
    CHECK(E.timer_running && near(E.elapsed, 15.0), "a click starts it again");
    talk_timer_reset(&E);
    bool zero = true;
    for (int s = 0; s < TALK_SECTIONS; s++) if (E.section_elapsed[s] != 0) zero = false;
    CHECK(!E.timer_running && E.elapsed == 0 && zero, "Shift+click: 0:00, every section 0, stopped");
    talk_next(&E);
    CHECK(!E.timer_running, "a slide change inside a section does not start it");
    talk_goto(&E, 0);
    talk_next(&E);
    CHECK(E.timer_running, "re-armed: the next Space off the title starts it");
    talk_timer_reset(&E);
    talk_goto(&E, 0);
    talk_goto(&E, D->count - 1);
    CHECK(E.timer_running, "End from the title starts it too (any later section)");
    talk_timer_reset(&E);
    talk_goto(&E, 0);
    talk_set_auto(&E, true);
    run(20, 0.25);
    CHECK(E.slide == 1 && !E.timer_running, "AUTO leaves the title without starting the timer");
}

/* ---- AUTO ---- */

static void test_auto(void)
{
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    talk_goto(&E, at("bot_tt"));
    talk_takeover_toggle(&E);
    talk_timer_run(&E, true);
    talk_pause(&E, true);
    unsigned epoch = E.second_epoch;
    talk_set_auto(&E, true);
    CHECK(E.automatic && E.dwell == 0, "AUTO on");
    CHECK(E.second_slide && E.taken_by == TALK_BY_PRESENTER && talk_takeover_available(&E), "AUTO: the override stays on, T still acts");
    CHECK(!E.timer_running && near(E.elapsed, 0), "AUTO stops the talk timer");
    CHECK(E.play == TALK_RUN && !E.user_paused && E.second_epoch == epoch + 1, "AUTO plays a paused slide on");
    talk_takeover_toggle(&E);
    CHECK(!E.second_slide, "T in AUTO: off");
    epoch = E.second_epoch - 1;
    talk_set_auto(&E, true);
    CHECK(E.second_epoch == epoch + 1, "AUTO on again changes nothing");
    run(39, 0.25);
    CHECK(E.slide == at("bot_tt") && near(E.dwell, 9.75), "bot_tt plans 10 s: still up after 9.75");
    unsigned entry = E.entry;
    run(1, 0.25);
    CHECK(E.slide == at("bot_deepening") && E.entry == entry + 1 && E.dwell == 0 && E.clock == 0, "at 10 s: the next slide, from 0");
    talk_pause(&E, true);
    run(40, 0.25);
    CHECK(E.slide == at("bot_quiescence"), "a pause does not stop AUTO (it is for an unattended table)");
    talk_goto(&E, at("bot_ladder"));                        /* plans 5 */
    run(19, 0.25);
    CHECK(E.slide == at("bot_ladder"), "5 s planned: up for 5 s");
    run(1, 0.25);
    CHECK(E.slide == at("eval_tables"), "then on");
    talk_goto(&E, 0);                                       /* the title plans 0: at least 5 s */
    run(19, 0.25);
    CHECK(E.slide == 0, "a slide that plans 0 s still stays 5 s");
    run(1, 0.25);
    CHECK(E.slide == 1, "then on");
    talk_goto(&E, D->count - 1);
    run(20, 0.25);
    CHECK(E.slide == 0, "after the last slide, the first");
    talk_goto(&E, D->count - 1);
    CHECK(talk_next(&E) && E.slide == 0, "Space at the last slide in AUTO: the first");
    CHECK(talk_prev(&E) && E.slide == D->count - 1, "Left at the first slide in AUTO: the last");
    talk_goto(&E, at("sys_overview"));
    talk_cover(&E, true);
    run(200, 0.25);
    CHECK(E.slide == at("sys_overview") && E.dwell == 0, "covered: AUTO waits");
    talk_cover(&E, false);
    talk_goto(&E, at("input_live"));
    CHECK(!E.second_slide, "AUTO: input_live does not take the display");
    talk_set_link(&E, false);
    talk_set_link(&E, true);
    CHECK(!E.second_slide, "nor when the link comes back");
    talk_set_auto(&E, false);
    CHECK(!E.automatic && !E.second_slide, "AUTO off on input_live: still the game (only T takes it)");
    entry = E.entry;
    run(400, 0.25);
    CHECK(E.entry == entry && E.slide == at("input_live"), "AUTO off: nothing moves on by itself");

    /* the deck of every row: AUTO skips the rows that are not in the talk */
    start(talk_deck_all(), 0);
    talk_goto(&E, at("rfid_smith"));
    talk_set_auto(&E, true);
    run(340, 0.25);
    CHECK(E.slide == at("input_live"), "AUTO skips rfid_reply, which is off");
    talk_goto(&E, at("finale"));
    run(20, 0.25);
    CHECK(E.slide == 0, "and kit_sheet: from the finale to the title");
}

/* ---- save and restore ---- */

static void test_save_restore(void)
{
    char text[512], small[40];
    const double now = 1765000000.0;
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    talk_goto(&E, at("bot_tt"));
    talk_takeover_toggle(&E);
    E.timer_running = true;
    E.elapsed = 123.456;
    for (int s = 0; s < TALK_SECTIONS; s++) E.section_elapsed[s] = s;
    E.section_elapsed[5] = 113.456;
    int n = talk_save(&E, now, text, sizeof text);
    CHECK(n == (int)strlen(text) && n > 0, "save writes the text and says how long it is");
    CHECK(!strcmp(text, "talk-state 1\nslide bot_tt\nelapsed 123.456\nrunning 1\nsaved 1765000000.000\n"
                        "sections 0.000 1.000 2.000 3.000 4.000 113.456 6.000\nauto 0\n"), "the saved text, line by line:\n%s", text);
    CHECK(talk_save(&E, now, small, sizeof small) == 0 && small[0] == 0, "a buffer too small: nothing, and 0");
    CHECK(talk_save(&E, now, NULL, 0) == 0, "no buffer: 0");

    start(talk_deck(), 0);
    talk_set_link(&E, true);
    unsigned entry = E.entry, epoch = E.second_epoch;
    CHECK(talk_restore(&E, text, now, 1800), "restore");
    CHECK(E.slide == at("bot_tt") && E.entry == entry + 1 && E.clock == 0 && E.play == TALK_RUN, "back on bot_tt, from its start");
    CHECK(E.timer_running && near(E.elapsed, 123.456) && near(E.section_elapsed[5], 113.456) && near(E.section_elapsed[4], 4.0) &&
          !E.automatic, "the timer and the sections as saved");
    CHECK(!E.second_slide && E.second_epoch == epoch + 1, "the override is not saved: a restarted program has it off");

    start(talk_deck(), 0);
    CHECK(talk_restore(&E, text, now + 100, 1800) && near(E.elapsed, 223.456) && near(E.section_elapsed[5], 213.456),
          "a restore across a 100 s gap: the timer kept counting, in the section that was up");
    run(4, 0.25);
    CHECK(near(E.elapsed, 224.456), "and runs on");
    start(talk_deck(), 0);
    CHECK(talk_restore(&E, text, now + 1800, 1800) && near(E.elapsed, 1923.456), "1800 s later: still restored");
    start(talk_deck(), 0);
    entry = E.entry;
    CHECK(!talk_restore(&E, text, now + 1800.5, 1800) && E.slide == 0 && E.entry == entry && E.elapsed == 0,
          "older than 1800 s: ignored, nothing changed");
    CHECK(talk_restore(&E, text, now - 60, 1800) && near(E.elapsed, 123.456), "a clock set back a minute: restored, no time taken away");
    start(talk_deck(), 0);
    CHECK(!talk_restore(&E, text, now - 1801, 1800), "a stamp more than 1800 s ahead: ignored");
    CHECK(!talk_restore(&E, text, NAN, 1800) && !talk_restore(&E, text, now, NAN), "a time that is not a number: ignored");

    char stopped[512];
    E.elapsed = 50;
    E.timer_running = false;
    talk_goto(&E, at("rfid_smith"));
    talk_set_auto(&E, true);
    talk_save(&E, now, stopped, sizeof stopped);
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    CHECK(talk_restore(&E, stopped, now + 300, 1800) && near(E.elapsed, 50) && !E.timer_running, "a stopped timer gains nothing");
    CHECK(E.automatic && E.slide == at("rfid_smith") && !E.second_slide && talk_takeover_available(&E),
          "AUTO is restored; the override off, T still acts");
    talk_goto(&E, at("bot_tt"));
    talk_save(&E, now, stopped, sizeof stopped);
    entry = E.entry;
    CHECK(talk_restore(&E, stopped, now, 1800) && E.slide == at("bot_tt") && E.entry == entry + 1, "a restore onto the slide on screen restarts it");

    start(talk_deck(), 0);
    talk_set_link(&E, true);
    char input[512];
    talk_goto(&E, at("input_live"));
    talk_takeover_toggle(&E);
    talk_save(&E, now, input, sizeof input);
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    CHECK(talk_restore(&E, input, now, 1800) && !E.second_slide && E.taken_by == TALK_BY_NOBODY,
          "a restore onto input_live: the visitor's game (input_live takes nothing by itself)");
    talk_takeover_toggle(&E);
    CHECK(talk_restore(&E, input, now, 1800) && E.second_slide && E.taken_by == TALK_BY_PRESENTER,
          "a restore while the override is on: it stays on (a restore never changes it)");
    talk_takeover_toggle(&E);
    char input_auto[512];
    talk_set_auto(&E, true);
    talk_save(&E, now, input_auto, sizeof input_auto);
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    CHECK(talk_restore(&E, input_auto, now, 1800) && E.automatic && !E.second_slide,
          "a restore onto input_live in AUTO: AUTO is restored first, so the slide does not take the display");
    talk_set_auto(&E, false);
    talk_goto(&E, 0);
    talk_set_auto(&E, true);
    talk_goto(&E, at("input_live"));
    CHECK(talk_restore(&E, input, now, 1800) && !E.automatic && !E.second_slide,
          "a restore without AUTO onto input_live, in AUTO now: AUTO off, still the game");

    /* texts that are not a whole state file */
    static const char *const bad[] = {
        "",
        "talk-state 2\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "slide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide no_such_slide\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide rfid_reply\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed abc\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed -1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 2\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved soon\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 -2 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto yes\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot tt\nelapsed 1\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
        "talk-state 1\nslide bot_tt\nelapsed 1e999\nrunning 1\nsaved 1765000000\nsections 0 0 0 0 0 0 0\nauto 0\n",
    };
    start(talk_deck(), 0);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        entry = E.entry;
        CHECK(!talk_restore(&E, bad[i], now, 1800) && E.slide == 0 && E.entry == entry && E.elapsed == 0,
              "not a whole state file (%zu): refused, nothing changed", i);
    }
    CHECK(!talk_restore(&E, NULL, now, 1800), "no text: refused");
    char longline[400];
    memset(longline, 'x', sizeof longline - 1);
    longline[sizeof longline - 1] = 0;
    char with_long[700];
    snprintf(with_long, sizeof with_long, "talk-state 1\nslide bot_tt\nelapsed 1\nrunning 1\nsaved 1765000000\n"
             "sections 0 0 0 0 0 0 0\nauto 0\nnote %s\n", longline);
    CHECK(!talk_restore(&E, with_long, now, 1800), "a line longer than any of ours: refused");
    CHECK(talk_restore(&E, "\r\n  talk-state 1\r\nslide bot_tt\r\nelapsed 7\r\nrunning 0\r\nsaved 1765000000\r\n"
                           "sections 0 0 0 0 0 7 0\r\nauto 0\r\nlater_key what a later version wrote\r\n", now, 1800) &&
          E.slide == at("bot_tt") && near(E.elapsed, 7), "CRLF lines, blanks and a key of a later version are fine");
}

/* ---- the second display's epoch and rate ---- */

static void test_epoch(void)
{
    start(talk_deck(), 0);
    talk_set_link(&E, true);
    unsigned e0 = E.second_epoch;
    run(4, 0.25);
    CHECK(E.second_epoch == e0, "frames that change nothing: the same epoch");
    talk_next(&E);
    CHECK(E.second_epoch == e0 + 1, "a slide change: +1");
    talk_restart(&E);
    CHECK(E.second_epoch == e0 + 2, "a restart: +1");
    talk_seek(&E, 1);
    CHECK(E.second_epoch == e0 + 3, "a seek: +1");
    talk_pause(&E, false);
    CHECK(E.second_epoch == e0 + 4, "the resume after the seek: +1 (the companion's clock moves again)");
    talk_pause(&E, true);
    CHECK(E.second_epoch == e0 + 5, "a pause: +1");
    talk_pause(&E, false);
    unsigned e1 = E.second_epoch;
    talk_timer_run(&E, true);
    talk_timer_reset(&E);
    CHECK(E.second_epoch == e1, "the timer is not the second display's business");
    unsigned cuts = E.cuts;
    run(40, 0.25);                                          /* sys_overview: its chain, then wraps */
    CHECK(E.cuts > cuts && E.second_epoch == e1, "a loop wrap is a cut, not a new epoch: the slide's clock goes on");
    talk_goto(&E, at("bot_tt"));
    e1 = E.second_epoch;
    run(40, 0.25);
    CHECK(E.play == TALK_HELD && E.second_epoch == e1 + 1, "reaching the hold: +1 (the companion's clock stops)");
    talk_takeover_toggle(&E);
    CHECK(E.second_epoch == e1 + 2, "a take-over: +1");
    talk_takeover_toggle(&E);
    CHECK(E.second_epoch == e1 + 3, "and back: +1");
    talk_restart(&E);
    e1 = E.second_epoch;
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.second_epoch == e1 + 1, "warming starts: +1");
    talk_update(&E, 0.25, 0.25, 1, false);
    CHECK(E.second_epoch == e1 + 1, "warming goes on: the same");
    run(1, 0.25);
    CHECK(E.second_epoch == e1 + 2, "warm: +1");
    talk_set_link(&E, false);
    CHECK(E.second_epoch == e1 + 2, "the link drops with nothing taken: the same");
    TalkTiming t = E.timing[at("bot_ordering")];
    t.end[0] = 9;
    talk_engine_set_timing(&E, at("bot_ordering"), &t);
    CHECK(E.second_epoch == e1 + 2, "another slide's timing: the same");
    talk_goto(&E, at("rfid_board"));
    talk_set_auto(&E, true);
    e1 = E.second_epoch;
    run(80, 0.25);
    CHECK(E.slide == at("rfid_field") && E.second_epoch == e1 + 1, "AUTO changes from the board to the field");
    run(60, 0.25);
    CHECK(E.slide == at("rfid_smith") && E.second_epoch == e1 + 2, "AUTO changes from the field to the antenna");
}

static void test_playback_rate(void)
{
    start(talk_deck(), 0);
    talk_goto(&E, at("ctrl_board"));
    CHECK(talk_playback_rate(&E, 1) == 1 && talk_playback_rate(&E, 0.4) == 0.4, "a window playing forwards: rate x the scene's rate");
    CHECK(talk_playback_rate(&E, NAN) == 1 && talk_playback_rate(&E, 0) == 1, "a scene rate that is not a positive number reads as 1");
    talk_goto(&E, at("vga_adapter"));
    CHECK(E.part == 0 && talk_playback_rate(&E, 1) == 0, "vga_adapter's first window: 0, the second display sits on SYS 103 (ruling 15)");
    run(17, 0.5);
    CHECK(E.part == 1 && talk_playback_rate(&E, 1) == 1, "its second window: its own time, rate 1");
    talk_goto(&E, at("bot_tt"));
    CHECK(talk_playback_rate(&E, 1) == 0, "a page: 0 (its snapshot time is not a scene's)");
    talk_goto(&E, at("video"));
    CHECK(talk_playback_rate(&E, 1) == 0, "the video: 0");
    make_odd_deck();
    start(&odd, 0);
    CHECK(talk_playback_rate(&E, 1) == 2 && talk_playback_rate(&E, 0.5) == 1, "rate 2: twice the scene's rate");
    run(40, 0.25);
    CHECK(E.play == TALK_HELD && talk_playback_rate(&E, 1) == 0, "held: 0");
}

/* ---- the pace (animation_speed, the team's feedback of 2026-12-06) ---- */

static void test_pace(void)
{
    start(talk_deck(), 0);
    talk_engine_init(&E, talk_deck(), 0);           /* the program's engine: the deck's pace */
    CHECK(E.speed == 1.25, "the engine takes the deck's animation_speed (%g)", E.speed);
    for (int i = 0; i < D->count; i++) {
        TalkTiming t = E.timing[i];
        if (D->slide[i].kind == TALK_PAGE) t.end[0] = 8.5;
        if (D->slide[i].kind == TALK_VIDEO) t.end[0] = 30;
        talk_engine_set_timing(&E, i, &t);
    }
    talk_goto(&E, at("bot_tt"));                    /* a page of 8.5 s */
    double idle = E.idle;
    run(16, 0.25);
    CHECK(near(E.idle - idle, 5.0), "its idle motion keeps the pace: 4 true seconds, 5 s (%g)", E.idle - idle);
    CHECK(near(E.clock, 5.0) && near(E.position, 5.0) && E.play == TALK_RUN, "a page: 4 true seconds play 5 s of it (%g)", E.clock);
    CHECK(talk_speed(&E) == 1.25 && talk_slide_rate(&E, 1) == 1.25, "a page's pace and rate: 1.25");
    run(11, 0.25);
    CHECK(near(E.clock, 8.4375) && E.play == TALK_RUN, "6.75 true seconds: 8.4375 s, still running");
    run(1, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 8.5), "6.8 true seconds: held on its length");
    talk_goto(&E, at("ctrl_board"));                /* SYSTEM 8.0 to 21.99 */
    run(8, 0.25);
    CHECK(near(E.clock, 2.5) && close_to(E.played, 2.5) && close_to(E.position, 10.5), "a window: 2 true seconds play 2.5 scene seconds (%g)",
          E.position);
    CHECK(close_to(talk_playback_rate(&E, 1), 1.25) && close_to(talk_playback_rate(&E, 0.4), 0.5),
          "the published rate carries the pace: 1.25, and 0.5 at a scene rate of 0.4");
    talk_pause(&E, true);
    CHECK(talk_playback_rate(&E, 1) == 0 && close_to(talk_slide_rate(&E, 0.4), 0.5), "paused: nothing published, the slide's rate stays 0.5");
    talk_goto(&E, at("video"));
    idle = E.idle;
    run(8, 0.25);
    CHECK(near(E.clock, 2.0) && talk_speed(&E) == 1 && talk_slide_rate(&E, 1) == 1, "the video keeps real time (%g)", E.clock);
    CHECK(near(E.idle - idle, 2.0), "and so does the idle clock there: no jump at the change (%g)", E.idle - idle);
    talk_cover(&E, true);
    talk_goto(&E, at("bot_tt"));
    idle = E.idle;
    run(4, 0.25);
    CHECK(near(E.idle - idle, 1.25) && near(E.clock, 0), "covered: the clock holds, idle motion goes on at the pace");
    talk_cover(&E, false);
    talk_goto(&E, at("engine_speed"));
    run(8, 0.25);
    CHECK((D->slide[E.slide].flags & TALK_REAL_TIME) && near(E.clock, 2.0) && talk_speed(&E) == 1 && talk_slide_rate(&E, 1) == 1,
          "engine_speed's race at true speed keeps real time (%g)", E.clock);
    int real = 0;
    for (int i = 0; i < D->count; i++) real += (D->slide[i].flags & TALK_REAL_TIME) != 0;
    CHECK(real == 1, "one row keeps real time by its flag (%d)", real);
    talk_goto(&E, at("bot_tt"));
    talk_seek(&E, 5);
    CHECK(near(E.clock, 5.0) && near(E.position, 5.0) && E.play == TALK_PAUSED, "a seek names the slide's own clock, whatever the pace");
    talk_engine_set_speed(&E, -2);
    CHECK(E.speed == 1, "a pace that is not a positive number reads as 1");
    talk_engine_set_speed(&E, NAN);
    CHECK(E.speed == 1 && talk_speed(NULL) == 1 && talk_slide_rate(NULL, 1) == 0, "NaN too; no engine: pace 1, rate 0");
    TalkDeck plain = *talk_deck();
    plain.animation_speed = 0;
    talk_engine_init(&E, &plain, 0);
    char why[200];
    CHECK(E.speed == 1 && talk_deck_check(&plain, why, sizeof why), "a deck without a pace plays at 1 and is valid: %s", why);
    plain.animation_speed = -1;
    CHECK(!talk_deck_check(&plain, why, sizeof why) && strstr(why, "animation_speed"), "a negative pace is refused: %s", why);
    plain.animation_speed = NAN;
    CHECK(!talk_deck_check(&plain, why, sizeof why), "and one that is not a number");
}

/* ---- calls the engine must survive ---- */

static void test_robust(void)
{
    TalkEngine z;
    talk_engine_init(&z, NULL, 0);
    CHECK(!talk_next(&z) && !talk_prev(&z) && !talk_goto(&z, 0) && !talk_section(&z, 1) && !talk_section_step(&z, 1),
          "no deck: nothing to move to");
    talk_update(&z, 1, 1, 1, true);
    talk_restart(&z);
    talk_pause(&z, true);
    talk_hold_for_hand(&z);
    talk_seek(&z, 3);
    talk_cover(&z, true);
    talk_takeover_toggle(&z);
    talk_takeover_set(&z, true);
    talk_set_auto(&z, true);
    talk_set_link(&z, true);
    CHECK(z.clock == 0 && z.entry == 0 && !z.second_slide && !z.automatic && z.link_up, "no deck: every call is safe (the link is kept)");
    CHECK(talk_playback_rate(&z, 1) == 0 && !talk_takeover_available(&z), "no deck: rate 0, nothing to take over");
    char out[300] = "x";
    CHECK(talk_save(&z, 0, out, sizeof out) == 0 && out[0] == 0, "no deck: nothing saved");
    CHECK(!talk_restore(&z, "talk-state 1\nslide title\nelapsed 0\nrunning 0\nsaved 0\nsections 0 0 0 0 0 0 0\nauto 0\n", 0, 1800),
          "no deck: nothing restored");
    TalkDeck none = *talk_deck();
    none.count = 0;
    talk_engine_init(&z, &none, 0);
    talk_update(&z, 1, 1, 1, true);
    CHECK(!talk_next(&z) && z.entry == 0, "an empty deck: the same");
    talk_engine_init(NULL, talk_deck(), 0);
    talk_timer_run(NULL, true);
    talk_timer_reset(NULL);
    talk_set_link(NULL, true);
    CHECK(true, "a NULL engine is refused quietly");

    /* the timing the loop gives is made sane, and the slide on screen keeps its place in it */
    start(talk_deck(), 0);
    int page = at("bot_tt");
    talk_goto(&E, page);
    run(40, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 8.5), "held at 8.5");
    set_length(page, 12);
    CHECK(E.play == TALK_RUN && near(E.clock, 8.5), "a longer page: it plays on from 8.5");
    run(14, 0.25);
    CHECK(E.play == TALK_HELD && near(E.clock, 12.0), "and holds at its new end");
    set_length(page, 6);
    CHECK(E.play == TALK_HELD && near(E.clock, 6.0) && near(E.position, 6.0), "a shorter page: held at its new end");
    talk_pause(&E, true);
    set_length(page, 9);
    CHECK(E.play == TALK_PAUSED && near(E.clock, 6.0), "a paused held page that grows: paused at 6");
    TalkTiming t = E.timing[at("power_board")];
    t.parts = 7;
    t.begin[0] = NAN;
    t.end[1] = INFINITY;
    talk_engine_set_timing(&E, at("power_board"), &t);
    const TalkTiming *s = &E.timing[at("power_board")];
    CHECK(s->parts == 1 && s->begin[0] == 0 && s->end[1] == 0, "a timing's parts and numbers are made sane");
    talk_engine_set_timing(&E, -1, &t);
    talk_engine_set_timing(&E, D->count, &t);
    talk_engine_set_timing(&E, 0, NULL);
    CHECK(E.timing[0].parts == 1, "a timing for no slide is ignored");
    talk_goto(&E, at("power_board"));
    run(4, 0.25);
    CHECK(near(E.position, 1.0), "the sane timing plays from 0 (%g)", E.position);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    snprintf(scratch, sizeof scratch, "build/talk_test_%d", (int)getpid());
    mkdir("build", 0755);
    mkdir(scratch, 0700);
    unsetenv("LAB_TALK_DECK_ALL");
    talk_text_load("config/talk_text.conf", "config/talk.conf");
    printf("deck\n");
    test_deck();
    printf("rules\n");
    test_rules();
    printf("texts\n");
    test_text();
    int before = checks;
    printf("engine: init, moving, clocks\n");
    test_init();
    test_navigation();
    test_page_clock();
    test_steps();
    test_window_clock();
    test_backwards_and_stills();
    test_chains_loops();
    test_pingpong();
    test_sweep_turns();
    test_warming();
    test_pause_and_hand();
    test_seek();
    test_cover();
    printf("engine: the override of the second display\n");
    test_takeover_table();
    test_takeover_limit();
    test_link();
    test_returned();
    printf("engine: timer, AUTO, save and restore, epoch\n");
    test_timer();
    test_auto();
    test_save_restore();
    test_epoch();
    test_playback_rate();
    test_pace();
    test_robust();
    printf("engine: %d checks\n", checks - before);
    char path[400];
    snprintf(path, sizeof path, "%s/words.conf", scratch);
    remove(path);
    snprintf(path, sizeof path, "%s/settings.conf", scratch);
    remove(path);
    rmdir(scratch);
    printf("talk_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

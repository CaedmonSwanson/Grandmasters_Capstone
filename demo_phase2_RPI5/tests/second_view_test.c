/*
 * second_view_test.c - make check_second_view: the second display's view selector
 * (visual_lab/tree3d/second_view.c) against second.md 2.3's table, without a window.
 *
 * Every combination of the nine yes/no inputs (a colour test, the interlude, the PCB
 * explorer, a STATE received, a stale link, play mode, a known companion, the native-player
 * knob, companion 0: the presentation card) with each of the four views the Pi 5 can name:
 * 512 x 4 = 2,048 cases. For each one
 * every field of the choice is compared with the table, written out below row by row, and
 * the rules the user asked for are checked on their own: talk mode never lets this
 * display's keyboard or mouse act and never shows the explorer, the player's game takes no
 * input here, a lost link brings the visitor's game back with the notice, and the old
 * loops (view AUTO) never look at the talk's inputs. Views this build does not know (a
 * newer Pi 5) fall back to the game. Every row of the table must be reached.
 */
#include "visual_lab/tree3d/second_view.h"
#include "visual_lab/tree3d/presentation.h"

#include <stdint.h>
#include <stdio.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *const show_name[] = { "link", "test", "interlude", "explorer", "player", "timeline", "page", "card" };

/* second.md 2.3, one row a line, first match wins. row: which line matched (1 to 9). */
typedef struct { int row; SecondShow show; bool local_input, offline, scaled_play; } Expected;

static Expected table(const SecondInputs *in)
{
    bool talk = in->have && in->second_view != LAB_SECOND_AUTO;
    if (in->test)              return (Expected){ 1, SECOND_SHOW_TEST, !talk, false, false };
    if (talk && in->stale)     return (Expected){ 2, SECOND_SHOW_PLAYER, false, true, false };
    if (talk && in->interlude) return (Expected){ 3, SECOND_SHOW_INTERLUDE, false, false, false };
    if (talk) {
        if (in->second_view == LAB_SECOND_TIMELINE) return (Expected){ 4, SECOND_SHOW_TIMELINE, false, false, false };
        if (in->second_view == LAB_SECOND_PAGE && in->presenting) return (Expected){ 4, SECOND_SHOW_CARD, false, false, false };
        if (in->second_view == LAB_SECOND_PAGE && in->companion_known) return (Expected){ 4, SECOND_SHOW_PAGE, false, false, false };
        return (Expected){ 4, SECOND_SHOW_PLAYER, false, false, false };
    }
    if (in->interlude)         return (Expected){ 5, SECOND_SHOW_INTERLUDE, true, false, false };
    if (in->explorer)          return (Expected){ 6, SECOND_SHOW_EXPLORER, true, in->have && in->stale, false };
    if (!in->have)             return (Expected){ 7, SECOND_SHOW_LINK, true, false, false };
    if (in->play_mode)         return (Expected){ 8, SECOND_SHOW_PLAYER, false, in->stale, !in->player_native };
    return (Expected){ 9, SECOND_SHOW_TIMELINE, true, in->stale, false };
}

static SecondInputs inputs(int bits, int32_t view)
{
    return (SecondInputs){ .test = bits & 1, .interlude = bits & 2, .explorer = bits & 4, .have = bits & 8,
                           .stale = bits & 16, .play_mode = (bits >> 5) & 1, .companion_known = bits & 64,
                           .player_native = bits & 128, .presenting = bits & 256, .second_view = view };
}

static void describe(char *out, size_t size, const SecondInputs *in)
{
    snprintf(out, size, "test=%d interlude=%d explorer=%d have=%d stale=%d play=%d known=%d native=%d card=%d view=%d",
             in->test, in->interlude, in->explorer, in->have, in->stale, (int)in->play_mode, in->companion_known,
             in->player_native, in->presenting, (int)in->second_view);
}

/* One case: every field against the table, then the rules that must hold whatever the table says. */
static void check_case(const SecondInputs *in, int reached[10])
{
    char what[200];
    describe(what, sizeof what, in);
    SecondChoice c = second_view_choose(in);
    Expected e = table(in);
    bool talk = in->have && in->second_view != LAB_SECOND_AUTO;
    reached[e.row]++;

    CHECK(c.show == e.show, "%s: shows %s, the table says %s (row %d)", what, show_name[c.show], show_name[e.show], e.row);
    CHECK(c.talk == talk, "%s: talk is %d", what, c.talk);
    CHECK(c.local_input == e.local_input, "%s: local input %d, the table says %d (row %d)", what, c.local_input, e.local_input, e.row);
    CHECK(c.offline == e.offline, "%s: offline %d, the table says %d (row %d)", what, c.offline, e.offline, e.row);
    CHECK(c.scaled_play == e.scaled_play, "%s: scaled play %d, the table says %d (row %d)", what, c.scaled_play, e.scaled_play, e.row);

    /* The rules on their own. */
    CHECK(!(c.talk && c.local_input), "%s: talk mode lets this display's keyboard or mouse act", what);
    CHECK(!(c.talk && c.show == SECOND_SHOW_EXPLORER), "%s: talk mode shows the local PCB explorer", what);
    CHECK(!(c.talk && c.show == SECOND_SHOW_LINK), "%s: talk mode shows the link screen", what);
    CHECK(!(c.show == SECOND_SHOW_PLAYER && c.local_input), "%s: the player's game takes input here", what);
    CHECK(!c.offline || in->stale, "%s: offline without a stale link", what);
    CHECK(!c.scaled_play || (!c.talk && c.show == SECOND_SHOW_PLAYER && !in->player_native), "%s: the scaled game outside --play", what);
    CHECK(c.show != SECOND_SHOW_PAGE || (c.talk && in->second_view == LAB_SECOND_PAGE && in->companion_known && !in->presenting),
          "%s: a page companion that was not asked for or is not built", what);
    CHECK(c.show != SECOND_SHOW_CARD || (c.talk && in->second_view == LAB_SECOND_PAGE && in->presenting),
          "%s: the presentation card that was not asked for", what);
    if (in->test) CHECK(c.show == SECOND_SHOW_TEST, "%s: a colour test does not win", what);
    if (c.talk && !in->test && in->stale)
        CHECK(c.show == SECOND_SHOW_PLAYER && c.offline, "%s: a lost link does not bring the game back with the notice", what);
}

/* An input the choice must not depend on: flipping it changes nothing. */
static void check_ignored(int bits, int32_t view, int bit, const char *name)
{
    SecondInputs a = inputs(bits, view), b = inputs(bits ^ bit, view);
    SecondChoice ca = second_view_choose(&a), cb = second_view_choose(&b);
    char what[200];
    describe(what, sizeof what, &a);
    CHECK(ca.show == cb.show && ca.talk == cb.talk && ca.local_input == cb.local_input && ca.offline == cb.offline &&
          ca.scaled_play == cb.scaled_play, "%s: the choice depends on %s", what, name);
}

int main(void)
{
    int reached[10] = { 0 }, cases = 0;
    for (int bits = 0; bits < 512; bits++)
        for (int32_t view = LAB_SECOND_AUTO; view <= LAB_SECOND_PAGE; view++) {
            SecondInputs in = inputs(bits, view);
            check_case(&in, reached);
            cases++;
            bool talk = in.have && view != LAB_SECOND_AUTO;
            if (talk) {
                check_ignored(bits, view, 4, "the explorer (talk mode)");
                check_ignored(bits, view, 32, "play mode (talk mode)");
                check_ignored(bits, view, 128, "the native-player knob (talk mode)");
            }
            /* Only a PAGE view asks for a companion; the old loops (AUTO) never do. */
            if (view != LAB_SECOND_PAGE) {
                check_ignored(bits, view, 64, "the companion");
                check_ignored(bits, view, 256, "companion 0 (the card)");
            }
        }
    CHECK(cases == 2048, "%d combinations, not 2,048", cases);
    for (int row = 1; row <= 9; row++) CHECK(reached[row] > 0, "row %d of the table is never reached", row);

    /* Views a newer Pi 5 might send: talk mode, and the game (never a blank screen). */
    const int32_t unknown[] = { -1, 4, 7, 255, INT32_MIN, INT32_MAX };
    for (size_t i = 0; i < sizeof unknown / sizeof unknown[0]; i++)
        for (int bits = 0; bits < 512; bits++) {
            SecondInputs in = inputs(bits, unknown[i]);
            if (!in.have || in.test || in.stale || in.interlude) continue;
            SecondChoice c = second_view_choose(&in);
            CHECK(c.talk && c.show == SECOND_SHOW_PLAYER && !c.local_input && !c.offline,
                  "view %d: talk mode with the game, got %s", (int)unknown[i], show_name[c.show]);
        }

    /* Today's pictures, case by case (second.md 2.3, rows 5 to 9). */
    SecondChoice show = second_view_choose(&(SecondInputs){ .have = true });
    CHECK(show.show == SECOND_SHOW_TIMELINE && show.local_input && !show.offline && !show.talk, "--show: the old companions with keys");
    SecondChoice lost = second_view_choose(&(SecondInputs){ .have = true, .stale = true });
    CHECK(lost.show == SECOND_SHOW_TIMELINE && lost.offline, "--show, link lost: the old companions under the LINK LOST banner");
    SecondChoice play = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1 });
    CHECK(play.show == SECOND_SHOW_PLAYER && play.scaled_play && !play.local_input, "--play, knob off: the scaled game, no keys");
    SecondChoice native = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1, .player_native = true });
    CHECK(native.show == SECOND_SHOW_PLAYER && !native.scaled_play, "--play, knob on: the native game");
    SecondChoice waiting = second_view_choose(&(SecondInputs){ 0 });
    CHECK(waiting.show == SECOND_SHOW_LINK && waiting.local_input, "nothing yet: the link screen, its pointer as before");

    /* The talk, case by case (rows 1 to 4). */
    SecondChoice player = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1, .second_view = LAB_SECOND_PLAYER });
    CHECK(player.show == SECOND_SHOW_PLAYER && player.talk && !player.scaled_play && !player.local_input, "talk: the native game");
    SecondChoice page = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1, .second_view = LAB_SECOND_PAGE,
                                                            .companion_known = true });
    CHECK(page.show == SECOND_SHOW_PAGE, "talk: a page companion this build has");
    SecondChoice missing = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1, .second_view = LAB_SECOND_PAGE });
    CHECK(missing.show == SECOND_SHOW_PLAYER, "talk: a page companion this build lacks falls back to the game");
    SecondChoice taken = second_view_choose(&(SecondInputs){ .have = true, .stale = true, .second_view = LAB_SECOND_PAGE,
                                                             .companion_known = true });
    CHECK(taken.show == SECOND_SHOW_PLAYER && taken.offline, "talk, link lost during a take-over: the game with the notice");
    SecondChoice card = second_view_choose(&(SecondInputs){ .have = true, .play_mode = 1, .second_view = LAB_SECOND_PAGE,
                                                            .presenting = true });
    CHECK(card.show == SECOND_SHOW_CARD && card.talk && !card.local_input, "talk, override on a slide without a view: the card");
    SecondChoice card_lost = second_view_choose(&(SecondInputs){ .have = true, .stale = true, .second_view = LAB_SECOND_PAGE,
                                                                 .presenting = true });
    CHECK(card_lost.show == SECOND_SHOW_PLAYER && card_lost.offline, "talk, link lost under the card: the game with the notice");
    SecondChoice card_video = second_view_choose(&(SecondInputs){ .interlude = true, .have = true, .second_view = LAB_SECOND_PAGE,
                                                                  .presenting = true });
    CHECK(card_video.show == SECOND_SHOW_INTERLUDE, "talk, the video slide: the video over the card");
    SecondChoice test = second_view_choose(&(SecondInputs){ .test = true, .have = true, .second_view = LAB_SECOND_PLAYER });
    CHECK(test.show == SECOND_SHOW_TEST && !test.local_input, "talk: a colour test, and Esc here does not end it");
    SecondChoice video = second_view_choose(&(SecondInputs){ .interlude = true, .have = true, .second_view = LAB_SECOND_PLAYER });
    CHECK(video.show == SECOND_SHOW_INTERLUDE && !video.local_input, "talk: the video when the Pi 5 sends it");

    printf("second view: %d combinations, rows reached 1-9: %d %d %d %d %d %d %d %d %d\n", cases,
           reached[1], reached[2], reached[3], reached[4], reached[5], reached[6], reached[7], reached[8], reached[9]);
    printf("%s: %d checks, %d failures\n", failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}

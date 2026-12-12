/*
 * comp_thanks.c - the second display's companion "thanks" (TALK_COMPANION_THANKS), shown when the
 * presenter takes the second CRT over on the finale: the thank-you card, large, on 1024 x 768.
 *
 * Under the house header (which also says so while a visitor's game waits) it centres the card's
 * lines as the main CRT's finale has them: THANK YOU in the kit's large face, the team line, the four
 * names when thanks.members is set, and Questions?, all from config/talk_text.conf with the same
 * defaults as the finale. The picture is complete at t = 0 and does not move (a companion's rule:
 * the held frame is the same picture); a line too wide for the 984 px between the margins is fitted
 * down, never under 18 px. Opaque colours only, drawn in one kit block (CONTRACT.md 5.7, 5.12).
 * deck_hw.md 2.11 is the design.
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../talk_text.h"

#define MARGIN 20             /* the house header's columns: 20 to 1004 */
#define MIN_PX 18             /* nothing on the second CRT is smaller */

/* One line centred on the canvas, fitted into the width between the margins. */
static void centred(Font f, const char *s, float y, float px, Color c, float width)
{
    if (!s || !*s) return;
    float room = width - 2 * MARGIN;
    float w = kit_measure(f, s, px).x;
    if (w <= room) kit_text(f, s, (width - w) / 2, y, px, c);
    else kit_text_fit(f, s, MARGIN, y, px, MIN_PX, room, c);
}

static void draw(const CompanionContext *c)
{
    const TalkKit *k = kit();
    float width = (float)(c->width > 0 ? c->width : 1024);
    ClearBackground(k->bg);
    kit_begin(0, 0);
    companion_header(c, "ECE453 / THE WHOLE PROJECT", talk_text_or("title.name", "CHESS SYSTEM"));
    const char *members = talk_text("thanks.members");
    float y = members[0] ? 267 : 291;     /* the card's lines centred in the room under the header (y 88 to 768) */
    centred(k->body, talk_text_or("thanks.head", "THANK YOU"), y, 110, k->ink, width);
    centred(k->mono, talk_text_or("team_line", "THE GRANDMASTERS  /  ECE 453  /  TEAM 05"), y + 150, 30, k->mint, width);
    if (members[0]) {
        centred(k->body, members, y + 204, 26, k->ink, width);
        y += 48;
    }
    centred(k->body, talk_text_or("thanks.line", "Questions?"), y + 230, 40, k->gold, width);
    kit_end();
}

const Companion companion_thanks = { .id = TALK_COMPANION_THANKS, .name = "thanks", .draw = draw };

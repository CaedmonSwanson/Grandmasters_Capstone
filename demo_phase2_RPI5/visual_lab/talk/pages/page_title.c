/*
 * page_title.c - the overlay of the window slide title, "Chess System": the name card over the
 * looping 3D overview of every board (SYSTEM 4 to 8, the adapter seated and every link lit).
 *
 * The card is the talk's first picture, before the talk timer runs: an over-line with the course,
 * the team and the term, the project's name typed on in the kit's large face, and at the bottom a
 * quiet SPACE / BEGIN that breathes (the tagline under the name was cut in the user's round 2,
 * 2026-12-07). Its words are the user's, from config/talk_text.conf (title.over, title.name; the
 * defaults below are the same text, OPEN.md A5). The header fades by itself on this slide
 * (TALK_CLEAN). deck_hw.md 2.11 is the design.
 */
#include "../hw_captions.h"
#include "../live_board.h"
#include "../talk_kit.h"
#include "../talk_text.h"

#include <math.h>

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    float t = (float)ctx->t;
    const char *over = talk_text_or("title.over", "ECE 453  /  THE GRANDMASTERS  /  FALL 2026");
    const char *name = talk_text_or("title.name", "CHESS SYSTEM");

    float a = hw_in(0.2f);
    if (a > 0) kit_text_fit(k->mono, over, 66, 150 + (1 - a) * HW_RISE, 28, KIT_NOTE, 1000, kit_alpha(k->mint, a));
    float typed = kit_seg(t, 0.3, 0.8);
    if (typed > 0) kit_typed(k->body, name, 60, 190, 124, k->ink, typed);
    a = hw_in(2.5f);
    if (a > 0) {
        float breathe = 0.8f + 0.2f * sinf(2 * PI * (t - 2.5f) / 3.0f);   /* 60 to 100 % over 3 s */
        kit_text(k->mono, "SPACE  /  BEGIN", 66, 1056, 24, kit_alpha(k->muted, a * breathe));
    }
    hw_end();
}

/* publish: the overview's chessboard is the live one (live_board.h) */
const TalkPage page_title = { .id = "title", .overlay = overlay, .publish = live_board_publish,
                              .needs = "config/talk_text.conf (title.*)" };

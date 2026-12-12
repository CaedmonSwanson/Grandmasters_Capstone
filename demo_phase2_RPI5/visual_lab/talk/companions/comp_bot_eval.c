/*
 * comp_bot_eval.c - the second display's companion "bot_eval" (TALK_COMPANION_BOT_EVAL), shown when the
 * presenter takes the second CRT over on eval_tables: the evaluation of the stored search's best line's
 * last position, term by term, in ten seconds (bot.md 2.15).
 *
 * The main CRT shows the raw piece-square tables; this shows them applied to a real position. The
 * position is the last board of the best line the bot page published (pv_board[pv_length]), and the
 * picture is the existing evaluation animation (eval_view.c, the inspector's view of a final position:
 * piece_table_eval's terms with the engine's own tables), timed by the slide's clock, so it starts with
 * the slide and holds its finished frame. Since the user's round 4 (2026-12-09: "the 2nd crt is not
 * clear, the resolution on that display is too low, you need to simplify what is shown and increase
 * the size of the text") it is drawn in the view's big layout (lab_eval_draw_large): nothing under
 * 24 px, the numbers on the squares left out, the column's ledger giving way to the taper and the
 * score at the taper's stage; before, the view's wide layout came out at 0.64 of its size here, its
 * smallest text 9 px. The house header stays on top (it says when a visitor's game
 * is paused). Without a best line in the snapshot (a zeroed snapshot, the preview tool) it says so. The
 * start-up's off-screen draw runs the view once on the start position, so the view's digit face and
 * piece sprites (made on its first draw) are ready before the slide.
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../../tree3d/eval_view.h"

#include <math.h>
#include <stdio.h>

static void draw(const CompanionContext *c)
{
    const LabSnapshot *s = c->state;
    const TalkKit *k = kit();
    ClearBackground(k->bg);
    int length = s && s->pv_length > 0 ? (s->pv_length > 10 ? 10 : s->pv_length) : 0;
    LabEvalBreakdown b = { 0 };
    if (length > 0) lab_eval_compute(s->pv_board[length], &b);
    if (c->warm && !b.valid) {  /* the start-up draw, off screen: the view makes its digit face and pieces now, not on the slide */
        static const char start[65] = "RNBQKBNRPPPPPPPP" "                " "                " "pppppppprnbqkbnr";
        lab_eval_compute(start, &b);
        if (b.valid) lab_eval_draw_large(start, &b, LAB_EVAL_SECONDS, (Rectangle){ 0, 88, (float)c->width, (float)c->height - 88 }, c->body, c->mono, NULL);
        b.valid = false;
    }
    if (b.valid) {
        char title[96];
        snprintf(title, sizeof title, "The best line's last position, depth %d: %.19s ... %.19s", s->iteration, s->pv_san[0], s->pv_san[length - 1]);
        lab_eval_draw_large(s->pv_board[length], &b, (float)fmin(fmax(c->t, 0), LAB_EVAL_SECONDS),
                            (Rectangle){ 0, 88, (float)c->width, (float)c->height - 88 }, c->body, c->mono, title);
    }
    kit_begin(0, 0);
    companion_header(c, "ECE453 / THE EVALUATION OF ONE POSITION", "piece_tables.c: the tables applied to the best line's last position");
    if (!b.valid) kit_text(k->mono, "NO BEST LINE IN THIS SNAPSHOT", 20, 120, 26, k->muted);
    kit_end();
}

const Companion companion_bot_eval = { .id = TALK_COMPANION_BOT_EVAL, .name = "bot_eval", .draw = draw };

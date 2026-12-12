/*
 * comp_bot_search.c - the second display's companion "bot_search" (TALK_COMPANION_BOT_SEARCH), shown
 * when the presenter takes the second CRT over on the bot slides (bot_two_parts to bot_ladder, and
 * tree_real): the real position of the stored search, its best line played on the board, and the
 * search's size (bot.md 2.15).
 *
 * Everything comes from the snapshot's SEARCH part, which every STATE carries: the boards along the
 * best line (pv_board), its moves (pv_san), the score, the depth and the search's counters, and the
 * two players' names (the bot by its raw C function name, as search.c names it). The bot pages
 * publish the stored search's last pass into it (bot_page_publish); on tree_real the snapshot follows
 * the replay, so the board and the numbers follow the pass on the main CRT. On a page slide the board
 * steps through the line, one move every 1.2 s, resting three steps on the end; the move just played
 * has its squares tinted gold and its chip lit. While a node of the tree is selected on the main CRT
 * the inspector's view is drawn instead, as the old board view does. A zeroed snapshot (the preview
 * tool) shows the labels with empty values. Everything draws through the kit in one block, opaque,
 * 22 px and up, so it runs on the Pi 3B+'s OpenGL 2.1 path (CONTRACT.md 5.7).
 */
#include "../companion.h"
#include "../talk_kit.h"
#include "../../tree3d/secondary_inspect.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define STEP_SECONDS 1.2      /* one move of the line on a page slide */
#define REST_STEPS 3          /* steps the board rests on the line's end */
#define VALUE_X 616
#define MIN_PX 22

static const Rectangle board_rect = { 24, 104, 560, 560 };   /* 70 px squares */

/* A label and its value 26 px under it; the value fitted into the column. */
static void fact(const char *label, const char *value, float y, float px, Color c)
{
    const TalkKit *k = kit();
    kit_text(k->mono, label, VALUE_X, y, MIN_PX, k->muted);
    kit_text_fit(k->mono, value && *value ? value : "-", VALUE_X, y + 26, px, MIN_PX, 1004 - VALUE_X, c);
}

/* The squares that differ between two boards: the move between them (castling and en passant too). */
static unsigned long long changed(const char a[64], const char b[64])
{
    unsigned long long squares = 0;
    for (int i = 0; i < 64; i++)
        if (a[i] != b[i]) squares |= 1ull << i;
    return squares;
}

static bool has_board(const char cells[64])
{
    for (int i = 0; i < 64; i++)
        if (cells[i] && cells[i] != ' ') return true;
    return false;
}

static void draw(const CompanionContext *c)
{
    const LabSnapshot *s = c->state;
    const TalkKit *k = kit();
    if (s && s->inspect.active) {           /* a node clicked on the main CRT is still explained */
        secondary_inspect_draw(s, c->width, c->height);
        return;
    }
    ClearBackground(k->bg);
    kit_begin(0, 0);
    char subtitle[160] = "";
    if (s && s->bot_white[0] && s->bot_black[0]) snprintf(subtitle, sizeof subtitle, "%.63s (White) v %.63s", s->bot_white, s->bot_black);
    companion_header(c, "ECE453 / THE SEARCH BEHIND ONE MOVE", subtitle);

    int length = s && s->pv_length > 0 ? (s->pv_length > 10 ? 10 : s->pv_length) : 0;
    bool replay = s && !strcmp(s->second.slide_id, "tree_real");
    int at = 0;                             /* the board shows pv_board[at]: the line after `at` moves */
    if (replay) at = s->current_ply;
    else if (length > 0) at = (int)fmod(floor(fmax(0, c->idle) / STEP_SECONDS), length + REST_STEPS);
    if (at > length) at = length;
    if (at < 0) at = 0;

    const char *cells = s ? (replay ? s->board : s->pv_board[at]) : NULL;
    KitBoard board = { .rect = board_rect, .cells = cells && has_board(cells) ? cells : NULL };
    kit_board(&board);
    if (s && at > 0 && board.cells) kit_board_tint(&board, changed(s->pv_board[at - 1], s->pv_board[at]), k->gold, 0.35f);

    char value[64];
    fact("BEST MOVE", length > 0 ? s->pv_san[0] : "", 104, 72, k->gold);
    if (s && length > 0) {
        if (s->score_cp >= 31000 || s->score_cp <= -31000) snprintf(value, sizeof value, "MATE");
        else snprintf(value, sizeof value, "%+.2f", s->score_cp / 100.0);
    } else value[0] = 0;
    fact("SCORE", value, 216, 44, k->ink);
    if (s && s->iteration > 0) snprintf(value, sizeof value, "%d", s->iteration); else value[0] = 0;
    fact("DEPTH", value, 300, 44, k->ink);
    const LabSearchStats *st = s ? &s->stats : NULL;
    fact("POSITIONS SEARCHED", st && st->nodes_visited ? kit_count((double)st->nodes_visited) : "", 384, 44, k->ink);
    double generated = st ? (double)st->nodes_visited + (double)st->tt_hits + (double)st->nodes_pruned : 0;
    if (generated > 0) snprintf(value, sizeof value, "%.0f %%", 100.0 * (double)st->nodes_pruned / generated); else value[0] = 0;
    fact("NEVER SEARCHED", value, 468, 44, k->ink);
    if (st && (st->tt_hits || st->tt_hints)) snprintf(value, sizeof value, "%s + %s", kit_count((double)st->tt_hits), kit_count((double)st->tt_hints));
    else value[0] = 0;
    fact("TABLE SCORES + MOVE HINTS", value, 552, 44, k->ink);

    float pitch = length > 0 ? fminf(108, 976.0f / length) : 108;
    for (int i = 0; i < length; i++)
        kit_chip((Rectangle){ 24 + pitch * i, 684, pitch - 8, 56 }, s->pv_san[i], i == at - 1 ? k->gold : k->mint, i == at - 1);
    kit_end();
}

const Companion companion_bot_search = { .id = TALK_COMPANION_BOT_SEARCH, .name = "bot_search", .draw = draw };

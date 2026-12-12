/*
 * bot_draw.h - what the bot pages share (bot.md 2.5): the frame every bot page draws in, the
 * large digits, scores written as the tree inspector writes them, move chips, boards with the
 * show's own pieces, and the publish that puts the stored search's last pass on the second display.
 *
 * Every bot page is a pure function of its slide clock and of bot_cuts() (TK/bot_cuts.h): the
 * cuts of one real search of the bot, taken once at start-up. The frame is the same on all nine
 * pages: a kicker and the code tag at the top, the picture from y 60 to 884, and under a rule the
 * page's sentence from config/talk_text.conf and the line that says where the picture's data comes
 * from, when the page has them. Colours are the 3D tree's own (tree_geometry.inc), so a cut-off move is the same red
 * on a page as in the tree. This file includes no chess.h (TK/bot_cuts.h has none either).
 */
#ifndef TALK_BOT_DRAW_H
#define TALK_BOT_DRAW_H

#include "raylib.h"
#include "../talk_page.h"
#include "../bot_cuts.h"

/* The tree's colours (T3/tree_geometry.inc, tree_branch_color); gold, mint, ink and muted are the kit's. */
#define BOT_CUT   ((Color){ 255, 40, 40, 255 })    /* never searched */
#define BOT_GOOD  ((Color){ 46, 222, 116, 255 })   /* better for White */
#define BOT_BAD   ((Color){ 255, 133, 30, 255 })   /* better for Black */
#define BOT_QUIET ((Color){ 64, 196, 232, 255 })   /* quiescence */
#define BOT_TABLE ((Color){ 83, 157, 255, 255 })   /* the transposition table */

/* The frame's places, in the page's local 1600 x 1030. */
#define BOT_PICTURE_TOP 60
#define BOT_PICTURE_BOTTOM 884

bool  bot_draw_load(void);      /* the digits face (the code font at 112 px) and the pieces' atlas */
void  bot_draw_unload(void);
/* Kicker, code tag, the rule, the sentence (talk_text_or(line_key, line_default), fitted 40 to 32 px)
 * and the source line. A NULL key and default leave the sentence out, a NULL source the source line;
 * with neither, the rule goes too and the page may draw down to the bottom. */
void  bot_frame(const TalkPageContext *ctx, const char *kicker, const char *tag, const char *line_key,
                const char *line_default, const char *source);
void  bot_digits(const char *s, float x, float y, float px, Color c);   /* large numbers: 0-9 + - . , % x */
float bot_digits_width(const char *s, float px);
const char *bot_score(int cp, BotBound b);  /* "+0.56", "AT MOST -0.83", "AT LEAST +0.69", "MATE" (rotating buffers) */
Color bot_score_colour(int cp);             /* tree_branch_color's mix: yellow-green at 0, green for White, orange for Black */
void  bot_chip(Rectangle r, const char *san, Color accent, float k);    /* a move: panel, 1 px accent frame; k 0..1 pops it */
void  bot_dot(Vector2 centre, float radius, Color c);                  /* a node of a drawn tree: a disc of few triangles */
void  bot_board(Rectangle r, const char cells[64], float alpha);        /* squares and pieces, a1 at the bottom left */
Rectangle bot_square(Rectangle board, int square);                      /* a1 = 0 */
void  bot_piece(Rectangle square, char cell, float alpha);              /* one piece ("PNBRQK", black in lower case) */
void  bot_board_move(Rectangle r, const BotMove *m, Color c, float k);  /* from and to tinted, an arrow drawn to share k */
void  bot_piece_slide(Rectangle r, const BotMove *m, char cell, float k);   /* the piece cell travels from m->from to m->to */
const char *bot_takes(const BotMove *m);    /* "PAWN TAKES BISHOP"; "" for a quiet move */
const char *bot_source_line(const BotCuts *c, int depth);   /* "FROM THE STORED SEARCH: <label>, DEPTH 3 PASS / RECORDED ON <machine>" */
/* The second display's companion reads the stored search's last pass (bot.md 2.15). */
void  bot_page_publish(const TalkPageContext *ctx, LabSnapshot *state);
/* bot_cuts(), built once from the context's trace when the program's start-up has not built it yet
 * (bot_cuts_build is idempotent). NULL: no cuts (the page shows kit_missing). */
const BotCuts *bot_cuts_for(const TalkPageContext *ctx);

#endif

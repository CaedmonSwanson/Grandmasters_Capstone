/* secondary_player.h - the visitor's game on the second CRT (talk mode's default picture).
 *
 * A visitor plays the bot on the real chessboard while the talk runs on the main CRT. This view
 * shows that game in its own 1024 x 768 layout: what to do now in large letters, the board with
 * the square LEDs mirrored on it, an evaluation bar, the bot and the player with their clocks and
 * captured pieces, the moves, the bot's newest search in numbers and the two boards' lamps.
 * Everything drawn comes from the PlayView of the newest STATE (presentation.h); the Pi 3B+ has
 * no chess rules and decides nothing about the game. A field that is zero ("not known") is left
 * out or shown as "--", never made up. The layout and its words are second.md 2.4 with the
 * review's changes (LANES.md, lane player) and the segment A review's (the layout 8 px higher,
 * the clock before a game, no step or GO hint that cannot work, no alarm frame on a move that
 * waits for GO, a mark for a tag the board cannot name, bolder piece outlines); the program
 * shows it from lane second-main on.
 */
#ifndef LAB_SECONDARY_PLAYER_H
#define LAB_SECONDARY_PLAYER_H
#include "raylib.h"
#include "presentation.h"
#include <stdbool.h>

/* Once, after the window exists (it paints the piece atlas); false: no atlas, the view stays blank. */
bool secondary_player_init(Font body, Font mono);
void secondary_player_close(void);

typedef struct {
    bool talk;               /* talk mode (second.view is not AUTO): GO starts games, so the three steps are shown */
    bool offline;            /* the link is down or stale: the last game under MAIN COMPUTER NOT ANSWERING */
    double offline_seconds;  /* how long no state has come (LinkFrame.state_age) */
    const char *link_text;   /* LinkInfo.text, shown under the notice; may be NULL */
} SecondaryPlayerLink;

/* The whole 1024 x 768 picture, opaque, into the bound target; the canvas alpha stays 255. now: this
 * display's clock in seconds (GetTime); every motion is a function of it, so a test draws any moment. */
void secondary_player_draw(const PlayView *v, double now, const SecondaryPlayerLink *link);
/* The view is on screen again after something else was (a take-over, the video, a colour test): GAME
 * RESUMED for three seconds, in a game only. clock_was_held: the talk stopped the player's clock
 * meanwhile (PlayView.held was set), and the card says so. */
void secondary_player_resumed(const PlayView *v, double now, bool clock_was_held);
/* Forget what was on screen: the next draw is a fresh picture with no motion carried over (after the
 * start-up warm-up draws, which must not start a slide or a fade in the first real frame). */
void secondary_player_reset(void);
/* secondary.player_skip_idle (second.md 2.6; secondary_main.c skips the canvas pass while this is
 * false): would a draw now change the picture drawn last? The same game as far as the picture shows
 * it (the clock to the second, the bot's countdown to the tenth), the same link, no motion running;
 * the slow pulses (the lit step, the depth being searched) then step at 10 Hz. */
bool secondary_player_dirty(const PlayView *v, double now, const SecondaryPlayerLink *link);

/* What the last draw cost, for the tests and the Pi 3B+'s budget (second.md 2.6). */
typedef struct {
    int quads, glyphs, text_calls, runs;  /* runs: texture changes in drawing order (one draw call each) */
    float smallest_text;                  /* px of the smallest text drawn (18 at least on the second CRT) */
} SecondaryPlayerCost;
SecondaryPlayerCost secondary_player_cost(void);

/* ---- the view's arithmetic, without drawing (the test checks it without a window) ---------------- */
/* The move list "1. e4 e5 2. Nf3" (or "1... e5", or a tail "57. Kf2 Ke7") as rows: the last `max`
 * rows into rows[], oldest first; returns how many were written. *total: rows in the whole list;
 * *number: the last row's move number (0: no moves). */
typedef struct { int number; char white[12], black[12]; } SecondaryPlayerMoveRow;
int secondary_player_move_rows(const char *moves, SecondaryPlayerMoveRow *rows, int max, int *total, int *number);
/* The bar's number and its source label: "+0.41" / "SEARCH d8", "+M3", "-0.20" / "STATIC", after a
 * game "1-0" / "RESULT"; "--" / "NO EVAL" when nothing is known. */
void secondary_player_eval_text(const PlayView *v, char number[16], char source[16]);
/* White's share of the bar, 0..1: 0.5 + 0.5 tanh(centipawns / 400), so ordinary scores move it (a pawn
 * is 0.62, two 0.73, five 0.92) and a mate fills it; the bar marks 1, 2 and 5 pawns. After a game the
 * result itself. Negative: nothing to show. _of: the same curve for a score in centipawns. */
float secondary_player_eval_share(const PlayView *v);
float secondary_player_eval_share_of(int centipawns);
/* The three steps beside the status (talk mode) and the one lit for the visitor now (0..2; -1: none,
 * also while GO cannot work: the presenter has the input board, or a board does not answer). */
int secondary_player_steps(const PlayView *v, const char *label[3]);
/* The bottom row's hint: how GO is found before a game, how a new game starts during one (talk), that
 * GO comes back while the presenter has the input board; "" while the main computer is not answering
 * or a board is off (GO may not work then). link may be NULL (the old loops). */
const char *secondary_player_hint(const PlayView *v, const SecondaryPlayerLink *link);
/* The player's clock as their plate shows it ("28:42"; "" without a clock): the time left as sent in a
 * game and after it, and before a game (IDLE, SETUP) the time the next game starts with, from the
 * options (the game sends 0 before its first game and the last game's leftover after one). */
void secondary_player_clock_text(const PlayView *v, char out[16]);
/* The search panel's heading: SEARCHING NOW while the bot thinks, LAST SEARCH with its numbers, NO
 * SEARCH YET before a game and before the first move, else SEARCH (moves were played but no numbers
 * came: an old loop, or a game whose numbers were cleared at UNDO). */
const char *secondary_player_search_title(const PlayView *v);
/* While the bot thinks its search tree takes the board's place (PlayView.tree): a row a root move.
 * The rows with a name (the first 30, or 29 and a last row "+N MORE" for the rest); *summary: the moves
 * on that last row (0: none). */
int secondary_player_tree_rows(const PlayTree *tree, int *summary);
/* A row's score as the tree shows it: "+0.35", a bound "<=+0.10" or ">=+0.10" (a refuted move: at most
 * or at least this for White), a mate "+M3"; "" before the move has a result. */
void secondary_player_tree_score(const PlayTreeMove *move, char out[16]);
/* White's lead in material by the usual count (pawn 1, knight and bishop 3, rook 5, queen 9) on the diagram's
 * board: + White ahead, - Black ahead. In a game the plate of the side ahead shows it after its captures. */
int secondary_player_material(const PlayView *v);
/* Before a game, what the chessboard reads: "32 PIECES", "32 PIECES, 1 UNKNOWN" (a tag the board
 * cannot name, CHESSBOARD_UNKNOWN), "--" when it reads nothing. Returns the unknown tags' count. */
int secondary_player_board_reads(const PlayView *v, char out[32]);
#endif

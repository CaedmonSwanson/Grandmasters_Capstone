/* secondary_player_test.c - the second display's player view, checked and captured (lane player).
 *
 * First the view's arithmetic without a window: the move list's rows, the evaluation's number,
 * label and bar share, the lit step, the bottom row's hint, the player's clock, the search panel's
 * heading, what the board reads. Then, in a hidden window, every scene below is drawn as the CRT
 * gets it and checked (second.md section 4 test 3, with the review's rule that no text is under
 * 18 px): each scene its own picture; the same picture twice; the same pixels through fast_lines.h
 * as through raylib's own calls; every square's colour (its tile, its LED mixed in at 0.55, the king
 * in check, an unread square); alarm frames only on squares to put right; a1 at the right corner for
 * White and for Black; nothing drawn for a value that is not known; the clock before a game; no step
 * lit and no GO hint while GO cannot work; the unknown tag's gold mark; the bottom and left margins;
 * the offline band's colour and a picture that stands still; alpha 255 everywhere; GAME RESUMED gone
 * after three seconds; the redraw rule of secondary.player_skip_idle; at most 900 quads, 6 texture
 * runs and 80 text calls a frame (the bot's search tree, lane game-view: 3,000 quads and 170 text calls,
 * and its draw's CPU time against the board's). Last, the piece atlas's 2 px outline is pieces.c's piece grown by
 * one pixel, and the search board view (secondary_board.c) gives the same pixels through the shared
 * piece atlas as through pieces.c.
 *
 *   build/secondary_player_check [--captures DIR]   DIR gets player_<scene>.png (colour times alpha,
 *                                                   as the CRT shows it); absolute or from here
 * Built by both projects: the Pi 5's (OpenGL 3.3 on this Mac) and the Pi 3B+'s (OpenGL 2.1, its
 * check_render). TEST ONLY data: the games, numbers and words below are filled by hand (the
 * positions were replayed through the engine's rules, so they are legal); they are not measurements.
 */
#define _POSIX_C_SOURCE 200809L
#include "../secondary_player.h"
#include "../secondary_board.h"
#include "../piece_atlas.h"
#include "../../quality.h"
#include "rlgl.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The layout the view promises (secondary_player.c): the band 100 px, the board 608 px from y 108, the
 * plates and the search panel down the right, the steps' badges, the bottom row ending by y 755. */
enum { WIDTH = 1024, HEIGHT = 768, SQ = 76, BOARD_X = 72, BOARD_Y = 108, BOARD = 8 * SQ, BAND_H = 100,
       BOT_Y = 108, SEARCH_Y = 388, YOU_Y = 626, PLATE_H = 112, STEPS_X = 716, STEPS_Y = 12, STEP_PITCH = 28,
       HINT_X = 140, FOOT_Y = 739, MARGIN_BOTTOM = 755, MARGIN_LEFT = 19, PANEL_X = 696, MOVES_Y = 228 };

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* The palette the view promises (second.md 2.4), to check pixels against. */
static const Color ink = { 203, 235, 219, 255 }, gold = { 255, 209, 115, 255 }, mint = { 108, 247, 172, 255 }, alarm = { 255, 92, 76, 255 };
static const Color bg = { 4, 13, 11, 255 }, band = { 5, 18, 13, 255 };
static const Color light_square = { 52, 78, 64, 255 }, dark_square = { 25, 42, 34, 255 };
static const Color led_red = { 235, 60, 45, 255 }, led_green = { 60, 225, 110, 255 }, led_both = { 245, 180, 40, 255 };

static Color mix(Color under, Color over, float amount)
{
    return (Color){ (unsigned char)(under.r + (over.r - under.r) * amount + 0.5f), (unsigned char)(under.g + (over.g - under.g) * amount + 0.5f),
                    (unsigned char)(under.b + (over.b - under.b) * amount + 0.5f), 255 };
}
static bool same_colour(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

/* ---- hand-filled games (TEST ONLY) ---------------------------------------------------------- */

static void board_from(const char *placement, uint8_t board[64])
{
    memset(board, 0, 64);
    int rank = 7, file = 0;
    for (const char *p = placement; *p && *p != ' '; p++) {
        if (*p == '/') { rank--; file = 0; }
        else if (*p >= '1' && *p <= '8') file += *p - '0';
        else {
            const char *types = "pnbrqk", *found = strchr(types, *p | 32);
            if (found && rank >= 0 && file < 8) board[rank * 8 + file] = (uint8_t)((found - types + 1) | ((*p & 32) ? 8 : 0));
            file++;
        }
    }
}
static int sq(const char *name) { return (name[0] - 'a') + (name[1] - '1') * 8; }
static uint64_t bits(const char *squares)
{
    uint64_t mask = 0;
    for (const char *p = squares; p[0] && p[1]; p += p[2] ? 3 : 2) mask |= 1ull << sq(p);
    return mask;
}
static void taken(PlayView *v, int side, const char *pieces)   /* "pn" = a pawn and a knight of the other side */
{
    for (int i = 0; pieces[i] && i < PLAY_TAKEN_MAX - 1; i++)
        v->taken[side][i] = (uint8_t)((strchr("pnbrq", pieces[i]) - "pnbrq" + 1) | (side == PLAY_WHITE ? 8 : 0));
}

static void base(PlayView *v, int phase, int colour, const char *placement, const char *title, const char *detail)
{
    memset(v, 0, sizeof *v);
    v->phase = phase;
    v->options = (PlayOptions){ colour, 30, 10, 0, 0 };
    board_from(placement, v->board);
    v->sensed = ~0ull;
    v->last_from = v->last_to = -1;
    snprintf(v->title, sizeof v->title, "%s", title);
    snprintf(v->detail, sizeof v->detail, "%s", detail);
    v->timed = 1;
    /* as the game sends it: before its first game 0 (play_game.c sets the clock at START), in a game
     * the time left */
    v->clock = phase == PLAY_IDLE || phase == PLAY_SETUP ? 0 : 1800;
    v->input_board = v->chessboard_online = 1;
    v->squares_sensed = 64;
    v->game_id = 1;
    v->side_to_move = PLAY_WHITE;
    snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_killer_TT_ID_PV_SEE");   /* the bots' only names */
    v->bot_depth_cap = 10;
}
/* The bot's newest finished search: its score for the position, depth, counters, time and line. */
static void searched(PlayView *v, int cp, int depth, uint64_t nodes, uint64_t tt_hits, double used, const char *line)
{
    v->eval_source = PLAY_EVAL_SEARCH;
    v->eval_cp = cp;
    v->eval_depth = depth;
    v->bot_depth = depth;
    v->bot_nodes = nodes;
    v->bot_tt_hits = tt_hits;
    v->bot_used = used;
    v->bot_nps = used > 0 ? nodes / used : 0;
    snprintf(v->bot_line, sizeof v->bot_line, "%s", line);
}

static const char *const start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR";
static const char *const after_nc6 = "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R";       /* 1. e4 e5 2. Nf3 Nc6 */
static const char *const after_bb5 = "r1bqkbnr/pppp1ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R";      /* ... 3. Bb5 */
static const char *const after_a6 = "r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R";      /* ... 3... a6 */
static const char *const giuoco_26 = "r1b2rk1/pp2nppp/1qp5/3n4/P1BP4/5N2/1P1N1PPP/R2QR1K1";      /* ... 13. a4 Qb6 */
static const char *const giuoco_27 = "r1b2rk1/pp2nppp/1Qp5/3n4/P1BP4/5N2/1P1N1PPP/R3R1K1";       /* ... 14. Qxb6 */
static const char *const giuoco_moves = "1. e4 e5 2. Nf3 Nc6 3. Bc4 Bc5 4. c3 Nf6 5. d4 exd4 6. cxd4 Bb4+ 7. Bd2 Bxd2+ "
                                        "8. Nbxd2 d5 9. exd5 Nxd5 10. Qb3 Nce7 11. O-O O-O 12. Rfe1 c6 13. a4 Qb6";

static void your_move(PlayView *v)
{
    base(v, PLAY_YOUR_TURN, PLAY_WHITE, after_nc6, "YOUR MOVE", "Lift a piece and put it down on its new square. Then press GO.");
    v->last_from = sq("b8"); v->last_to = sq("c6"); v->move_count = 4; v->clock = 1721.4;
    snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6");
    searched(v, 35, 8, 1204331, 88412, 9.84, "Nc6 Bb5 a6 Ba4 Nf6 O-O Be7 Re1");
}
static void bot_thinking(PlayView *v)
{
    base(v, PLAY_BOT_THINKING, PLAY_WHITE, after_bb5, "BOT THINKING", "The bot is choosing its move.");
    v->last_from = sq("f1"); v->last_to = sq("b5"); v->move_count = 5; v->clock = 1698.2; v->side_to_move = PLAY_BLACK;
    snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Bb5");
    searched(v, 41, 7, 402118, 31007, 9.84, "a6 Ba4 Nf6 O-O Be7 Re1 b5");
    v->bot_left = 7.2; v->bot_working = 8; v->bot_nps = 402118 / 2.8;  /* the running search: 2.8 s in */
}
static void bot_move(PlayView *v)
{
    base(v, PLAY_BOT_MOVE, PLAY_WHITE, after_a6, "MAKE THE BOT'S MOVE", "The bot plays a7-a6. Move its piece for it: follow the red lights.");
    v->last_from = sq("a7"); v->last_to = sq("a6"); v->move_count = 6; v->clock = 1698.2; v->red = bits("a7 a6");
    snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6");
    searched(v, 38, 9, 3912044, 402193, 10.01, "a6 Ba4 Nf6 O-O Be7 Re1 b5 Bb3 d6");
}

/* The bot's search tree while it thinks, as the worker recorded it (tree.bin, lane game-view): two
 * moments of one real search of the bot_thinking scene's position (1. e4 e5 2. Nf3 Nc6 3. Bb5, the bot
 * Black, 10 s, this Mac), written by tools of the lane into these lines. The first line: depth completed
 * count more searching positions completed_positions; then a row a move: san score state bound flags
 * depth replies searched cut best_reply positions. */
static const char *const tree_sweep[] = {   /* depth 8 sweeping: rows 0-6 done, 7 searched now, the rest depth 7's */
    "8 7 30 0 7 1555063 807809",
    "Nf6 10 2 0 1 8 32 32 0 0 865630", "a6 10 2 2 0 8 32 1 31 0 93602", "Bd6 10 2 2 0 8 32 1 31 0 106568",
    "Bb4 10 2 2 0 8 29 1 28 0 89999", "d5 10 2 2 0 8 33 2 31 1 103701", "f6 10 2 2 0 8 32 1 31 0 44821",
    "h6 10 2 2 0 8 32 1 31 0 78753", "g6 0 1 0 0 8 32 3 0 0 171989", "Nd4 -7 2 2 4 7 31 1 30 0 8690",
    "f5 -8 2 2 4 7 33 1 32 0 9225", "d6 -6 2 2 4 7 32 1 31 0 8478", "Nce7 26 2 2 4 7 33 1 32 0 5833",
    "Qg5 461 2 2 4 7 32 1 31 0 2910", "Rb8 -7 2 2 4 7 32 1 31 0 6767", "Na5 -5 2 2 4 7 33 1 32 0 19818",
    "Nb4 -8 2 2 4 7 32 1 31 0 18050", "Nb8 -7 2 2 4 7 33 1 32 0 15117", "a5 -8 2 2 4 7 32 1 31 0 11961",
    "b6 26 2 2 4 7 32 1 31 0 11592", "g5 -2 2 2 4 7 32 1 31 0 6806", "h5 -2 2 2 4 7 32 1 31 0 8390",
    "Qe7 -8 2 2 4 7 32 1 31 0 18718", "Qf6 -8 2 2 4 7 32 1 31 0 28709", "Qh4 38 2 2 4 7 31 1 30 0 3762",
    "Ke7 22 2 2 4 7 32 1 31 0 3763", "Be7 -8 2 2 4 7 32 3 29 2 18223", "Bc5 -8 2 2 4 7 32 3 29 2 38642",
    "Ba3 22 2 2 4 7 31 1 30 0 3331", "Nge7 -8 2 2 4 7 32 1 31 0 7235", "Nh6 -8 2 2 4 7 32 1 31 0 3816",
    NULL };
static const char *const tree_pv[] = {      /* depth 9: the best move searched for seconds, 10 of its 32 replies done */
    "9 8 30 0 0 3048106 3081365",
    "Nf6 0 1 0 0 9 32 10 0 0 3048106", "a6 10 2 2 4 8 32 1 31 0 93602", "Bd6 10 2 2 4 8 32 1 31 0 106568",
    "f6 10 2 2 4 8 32 1 31 0 44821", "Bb4 10 2 2 4 8 29 1 28 0 89999", "h6 10 2 2 4 8 32 1 31 0 78753",
    "d5 10 2 2 4 8 33 2 31 1 103701", "f5 10 2 2 4 8 33 1 32 0 56898", "Qh4 30 2 2 4 8 31 1 30 0 11608",
    "g6 10 2 2 4 8 32 3 29 2 204043", "Nd4 10 2 2 4 8 31 1 30 0 46821", "d6 10 2 2 4 8 32 1 31 0 39290",
    "Nce7 10 2 2 4 8 33 1 32 0 40922", "Qg5 153 2 2 4 8 32 1 31 0 18620", "Rb8 10 2 2 4 8 32 1 31 0 64991",
    "Na5 10 2 2 4 8 33 1 32 0 170433", "Nb4 10 2 2 4 8 32 1 31 0 137272", "Nb8 10 2 2 4 8 33 1 32 0 141380",
    "a5 10 2 2 4 8 32 1 31 0 70185", "b6 10 2 2 4 8 32 1 31 0 66311", "g5 10 2 2 4 8 32 1 31 0 22370",
    "h5 10 2 2 4 8 32 1 31 0 48214", "Qe7 10 2 2 4 8 32 1 31 0 69733", "Qf6 10 2 2 4 8 32 1 31 0 93166",
    "Ke7 10 2 2 4 8 32 1 31 0 14473", "Be7 10 2 2 4 8 32 3 29 2 101466", "Bc5 10 2 2 4 8 32 3 29 2 172287",
    "Ba3 10 2 2 4 8 31 1 30 0 11549", "Nge7 10 2 2 4 8 32 1 31 0 53125", "Nh6 10 2 2 4 8 32 1 31 0 34006",
    NULL };
static const char *const tree_many[] = {    /* 44 moves (an open middlegame, Black to move, 5 s): 29 named, 15 on the last row */
    "8 7 44 0 40 6664564 1846195",
    "dxe4 -27 2 0 1 8 46 46 0 0 580633", "exd4 -27 2 2 0 8 47 1 46 0 267807", "Nxd4 -27 2 2 0 8 45 1 44 0 184894",
    "Nxe4 -27 2 2 0 8 44 1 43 0 117805", "O-O-O -27 2 2 0 8 44 1 43 0 245683", "O-O -27 2 2 0 8 44 1 43 0 270531",
    "Qb4 -27 2 2 0 8 37 1 36 0 461231", "Qe7 -27 2 2 0 8 44 1 43 0 188752", "Nb4 -27 2 2 0 8 43 1 42 0 379193",
    "b5 -27 2 2 0 8 43 1 42 0 158512", "Ke7 -26 2 2 0 8 44 1 43 0 67867", "Rb8 -27 2 2 0 8 44 1 43 0 183990",
    "Rd8 -27 2 2 0 8 44 1 43 0 381673", "Na5 -27 2 2 0 8 44 1 43 0 113553", "Nb8 -26 2 2 0 8 44 1 43 0 87050",
    "Nd8 -27 2 2 0 8 44 1 43 0 77049", "Ne7 -26 2 2 0 8 44 1 43 0 113407", "Qd7 -27 2 2 0 8 44 1 43 0 90776",
    "Qd8 -27 2 2 0 8 44 1 43 0 78909", "Qc5 45 2 2 0 8 45 1 44 0 75559", "Qa3 -25 2 2 0 8 43 1 42 0 61363",
    "Qf8 -27 2 2 0 8 44 1 43 0 93546", "Bd7 -27 2 2 0 8 44 1 43 0 98483", "Bc8 -26 2 2 0 8 44 1 43 0 73559",
    "Bf5 -26 2 2 0 8 45 1 44 0 92041", "Bg4 -27 2 2 0 8 43 1 42 0 116337", "Bh3 -27 2 2 0 8 43 1 42 0 105798",
    "Nd7 -27 2 2 0 8 44 1 43 0 144032", "Ng4 -27 2 2 0 8 43 1 42 0 261845", "Ng8 -27 2 2 0 8 44 1 43 0 59772",
    "Nh5 -27 2 2 0 8 44 1 43 0 81999", "a6 -27 2 2 0 8 44 1 43 0 198423", "a5 -27 2 2 0 8 44 1 43 0 230097",
    "b6 -27 2 2 0 8 44 1 43 0 154720", "g6 -27 2 2 0 8 44 1 43 0 85596", "g5 -27 2 2 0 8 43 1 42 0 88891",
    "h6 -27 2 2 0 8 44 1 43 0 179702", "h5 -27 2 2 0 8 44 1 43 0 188276", "Rc8 -27 2 2 0 8 44 1 43 0 130335",
    "Kd8 -27 2 2 0 8 44 1 43 0 62352", "Kf8 0 1 0 0 8 44 1 0 -1 32523", "Kd7 0 2 2 4 7 44 1 43 0 16875",
    "Rg8 -18 2 2 4 7 44 1 43 0 13955", "Rf8 -41 2 2 4 7 44 1 43 0 35615",
    NULL };
static void tree_from(PlayView *v, const char *const *lines)
{
    PlayTree *t = &v->tree;
    memset(t, 0, sizeof *t);
    int count, more, searching;
    unsigned positions, completed_positions;
    sscanf(lines[0], "%d %d %d %d %d %u %u", &t->depth, &t->completed, &count, &more, &searching, &positions, &completed_positions);
    t->more = (uint8_t)more; t->searching = (int8_t)searching; t->positions = positions; t->completed_positions = completed_positions;
    for (int i = 1; lines[i] && t->count < PLAY_TREE_MOVES; i++) {
        PlayTreeMove *m = &t->move[t->count++];
        int score, state, bound, flags, depth, replies, searched, cut, best;
        unsigned below;
        sscanf(lines[i], "%7s %d %d %d %d %d %d %d %d %d %u", m->san, &score, &state, &bound, &flags, &depth, &replies, &searched, &cut, &best, &below);
        m->score = (int16_t)score; m->state = (uint8_t)state; m->bound = (uint8_t)bound; m->flags = (uint8_t)flags; m->depth = (uint8_t)depth;
        m->replies = (uint8_t)replies; m->searched = (uint8_t)searched; m->cut = (uint8_t)cut; m->best_reply = (int8_t)best; m->positions = below;
    }
}

typedef enum { LINK_TALK, LINK_OFFLINE, LINK_OLD } LinkKind;
typedef struct { const char *name; LinkKind link; } Scene;
static const Scene scenes[] = {
    /* the 14 of second.md section 4 test 3 */
    { "setup_ready", LINK_TALK }, { "setup_problem", LINK_TALK }, { "your_move", LINK_TALK }, { "press_go", LINK_TALK },
    { "illegal", LINK_TALK }, { "bot_thinking", LINK_TALK }, { "bot_move", LINK_TALK }, { "bot_move_slide", LINK_TALK },
    { "black_midgame", LINK_TALK }, { "over_win", LINK_TALK }, { "offline", LINK_OFFLINE }, { "resumed", LINK_TALK },
    { "unknown_fields", LINK_OLD }, { "long_text", LINK_TALK },
    /* the other states the game sends */
    { "idle", LINK_TALK }, { "put_back", LINK_TALK }, { "bot_stuck", LINK_TALK }, { "restore", LINK_TALK },
    { "input_borrowed", LINK_TALK }, { "over_lost", LINK_TALK }, { "over_draw", LINK_TALK }, { "over_time", LINK_TALK },
    { "no_clock", LINK_TALK }, { "boards_off", LINK_TALK },
    /* the segment A review's cases: set-up after a game; tags the board cannot name (R17) */
    { "setup_next", LINK_TALK }, { "setup_foreign", LINK_TALK }, { "setup_reading", LINK_TALK },
    /* lane game-view: the bot's search tree in the board's place while it thinks */
    { "tree_sweep", LINK_TALK }, { "tree_pv", LINK_TALK }, { "tree_many", LINK_TALK }, { "tree_grow", LINK_TALK },
    { "tree_resumed", LINK_TALK }, { "tree_offline", LINK_OFFLINE },
    /* lane game-settings: the visitor sets the game up with the dial and the left-hand button */
    { "setup_dial_bot", LINK_TALK }, { "setup_dial_clock", LINK_TALK },
    /* lane bots-depth: a fixed-depth bot has no time limit (its time greyed); its estimate past the table a floor */
    { "setup_fixed", LINK_TALK }, { "fixed_thinking", LINK_TALK }, { "fixed_bot_move", LINK_TALK },
    /* ...and an iterative-deepening bot at its 16-ply limit: the time stops it (the ladder past 12 depths in words) */
    { "id_thinking_16", LINK_TALK },
};
enum { SCENES = sizeof scenes / sizeof scenes[0] };

static void build(int which, PlayView *v)
{
    switch (which) {
    case 0:    /* before a game: the start position stands, GO starts */
        base(v, PLAY_SETUP, PLAY_WHITE, start, "PRESS GO", "The pieces are set. Press GO (the right-hand button) to start. You play White.");
        v->can_start = 1; v->game_id = 0; v->eval_source = PLAY_EVAL_STATIC; v->eval_cp = 0;
        break;
    case 1:    /* before a game: pieces still missing, two squares without a working reader */
        base(v, PLAY_SETUP, PLAY_WHITE, "rnb2bnr/pppppppp/8/8/8/8/PPPP1PPP/RNBQKBNR", "SET UP THE PIECES",
             "The black king is missing. Set up the start position, or a position to play from.");
        v->game_id = 0; v->wrong = bits("d8 e8 e2"); v->sensed &= ~bits("a8 h4"); v->squares_sensed = 62;
        break;
    case 2: your_move(v); break;
    case 3:    /* a legal move stands on the board: its path in green, the lamp beside GO lit, and (as the
                * game sends them, play_game.c) the squares that differ from the diagram */
        your_move(v);
        v->green = bits("f1 e2 d3 c4 b5"); v->lamps = 2; v->wrong = bits("f1 b5");
        snprintf(v->title, sizeof v->title, "PRESS GO");
        snprintf(v->detail, sizeof v->detail, "Press GO to play Bf1-b5. Or put the piece back and move another.");
        break;
    case 4:    /* an illegal move: the two squares flash red and are framed */
        your_move(v);
        v->red = v->wrong = bits("f1 f4"); v->alert = 1;
        snprintf(v->title, sizeof v->title, "ILLEGAL MOVE");
        snprintf(v->detail, sizeof v->detail, "Bf1-f4 is not a legal move. Put the piece back.");
        break;
    case 5: bot_thinking(v); break;
    case 6: case 7: bot_move(v); break;    /* 7: the same move 0.12 s after it arrived (main draws the run-up) */
    case 8:    /* the visitor plays Black: the board from Black's side, captures on both sides, in check */
        base(v, PLAY_YOUR_TURN, PLAY_BLACK, "r1bq1b1r/ppp2kpp/2n5/3np3/2B5/5Q2/PPPP1PPP/RNB1K2R", "YOUR MOVE",
             "Lift a piece and put it down on its new square. Then press GO.");
        v->last_from = sq("d1"); v->last_to = sq("f3"); v->move_count = 13; v->clock = 1322.0;
        v->side_to_move = PLAY_BLACK; v->in_check = 1;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Bc4 Nf6 4. Ng5 d5 5. exd5 Nxd5 6. Nxf7 Kxf7 7. Qf3+");
        taken(v, PLAY_WHITE, "pp"); taken(v, PLAY_BLACK, "pn");
        searched(v, 185, 9, 2890114, 412007, 9.97, "Qf3+ Ke6 Nc3 Ncb4 a3 Nxc2+ Kd1 Nxa1 Nxd5");
        break;
    case 9:    /* the visitor won: the bot was set to its weakest and quickest, and it showed */
        base(v, PLAY_OVER, PLAY_WHITE, "r1bqkb1r/pppp1Qpp/2n2n2/4p3/2B1P3/8/PPPP1PPP/RNB1K1NR", "YOU WIN", "Checkmate. Press GO for a new game.");
        v->last_from = sq("h5"); v->last_to = sq("f7"); v->move_count = 7; v->clock = 1750; v->result = PLAY_RESULT_PLAYER;
        v->in_check = 1; v->side_to_move = PLAY_BLACK; v->options.bot_seconds = 1; v->options.bot = 2;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Bc4 Nc6 3. Qh5 Nf6 4. Qxf7#");
        taken(v, PLAY_WHITE, "p");
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_q_TT_ID_PV");
        searched(v, -20, 1, 1873, 0, 0.01, "Nf6");
        v->eval_source = PLAY_EVAL_STATIC; v->eval_cp = 512; v->eval_depth = 0;
        break;
    case 10:   /* the main computer stopped answering 12 s ago: the last game stays, nothing moves */
        your_move(v);
        v->green = bits("f1 e2");
        break;
    case 11: your_move(v); break;    /* back after a take-over (main marks it resumed) */
    case 12:   /* an old loop (--play) with none of the talk's fields */
        memset(v, 0, sizeof *v);
        v->phase = PLAY_YOUR_TURN; v->options = (PlayOptions){ PLAY_WHITE, 30, 10, 0, 0 };
        board_from(after_nc6, v->board); v->sensed = ~0ull; v->last_from = sq("b8"); v->last_to = sq("c6");
        snprintf(v->title, sizeof v->title, "YOUR MOVE"); snprintf(v->detail, sizeof v->detail, "Lift a piece and put it down, then press GO.");
        v->timed = 1; v->clock = 1721.4; v->input_board = v->chessboard_online = 1; v->squares_sensed = 64;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6");
        break;
    case 13: { /* every text field full to its last byte, 15 captures a side, a deep limit */
        base(v, PLAY_BOT_THINKING, PLAY_WHITE, "8/8/4k3/8/8/4K3/8/8",
             "SET UP THE START POSITION OR A POSITION TO PLAY FROM",
             "Not the start position: a2 b2 c2 d2 e2 f2 g2 h2 a7 b7 c7 d7 e7 f7 g7 h7 differ (marked). START plays it as it "
             "stands. These words fill the field to its very last character, and on.");
        snprintf(v->bot_name, sizeof v->bot_name, "MVV-LVA+SEE, THE LONGEST NAME");
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_TT_ID_PV_SEE_and_a_much_longer_name_to_fill_the_whole_field");
        v->options = (PlayOptions){ PLAY_WHITE, 60, 99, 1, 0 }; v->clock = 3599.9; v->bot_left = 98.7;
        v->move_count = 512; v->side_to_move = PLAY_BLACK; v->last_from = sq("d2"); v->last_to = sq("e3");
        size_t n = 0;
        for (int move = 61; n + 16 < sizeof v->moves; move++)
            n += (size_t)snprintf(v->moves + n, sizeof v->moves - n, "%d. Kd2 Ke7 ", move);
        v->moves[n ? n - 1 : 0] = 0;
        taken(v, PLAY_WHITE, "qrrbbnnpppppppp"); taken(v, PLAY_BLACK, "qrrbbnnpppppppp");
        searched(v, -31999, 11, 98765432109ull, 9876543210ull, 98.7, "");
        snprintf(v->bot_line, sizeof v->bot_line, "Ke7 Kd2 Kd6 Kc3 Kc5 Kb3 Kb5 Ka3 Kc4 Ka4 Kc3 Ka3 Kd3 Kb3 Ke3 Kc3 Kf3 Kd3 Kg3 Ke3 Kh3 Kf3 Kg5");
        v->bot_depth_cap = 12; v->bot_working = 12; v->bot_nps = 98765432109.0 / 0.3;
        break;
    }
    case 14:   /* the talk has just started: no game yet */
        base(v, PLAY_IDLE, PLAY_WHITE, start, "PLAY THE BOT", "Set up the pieces on the board, then press GO.");
        v->game_id = 0;
        break;
    case 15:   /* after an undo: the bishop and the pawn go back, the paths light the way */
        base(v, PLAY_PUT_BACK, PLAY_WHITE, after_nc6, "TAKE THE MOVE BACK", "Put the pieces back as the lights show. Your clock waits.");
        v->last_from = sq("b8"); v->last_to = sq("c6"); v->move_count = 4; v->clock = 1690.6;
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6");
        v->red = bits("a6 a7"); v->green = bits("b5 c4"); v->wrong = bits("a6 a7 b5 f1");
        v->eval_source = PLAY_EVAL_STATIC; v->eval_cp = 12;
        break;
    case 16:   /* the search failed: GO tries again */
        bot_thinking(v);
        v->alert = 1; v->bot_working = 0; v->bot_left = 0;
        snprintf(v->title, sizeof v->title, "THE BOT IS STUCK");
        snprintf(v->detail, sizeof v->detail, "The search failed. Press GO to try again.");
        break;
    case 17:   /* several pieces out of place */
        your_move(v);
        v->alert = 1; v->wrong = v->red = bits("e4 f3 c6");
        snprintf(v->title, sizeof v->title, "RESTORE THE BOARD");
        snprintf(v->detail, sizeof v->detail, "Several pieces are out of place. Set them as the screen shows.");
        break;
    case 18:   /* the live input board slide has borrowed the board: the clock waits */
        your_move(v);
        v->held = PLAY_HELD_INPUT_SLIDE;
        snprintf(v->title, sizeof v->title, "ONE MOMENT");
        snprintf(v->detail, sizeof v->detail, "The presenter is using the input board. GO works again after this slide.");
        break;
    case 19:   /* the bot won: the visitor's king is mated */
        base(v, PLAY_OVER, PLAY_WHITE, "rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR", "THE BOT WINS", "Checkmate. Press GO for a new game.");
        v->last_from = sq("d8"); v->last_to = sq("h4"); v->move_count = 4; v->clock = 1774.1; v->result = PLAY_RESULT_BOT;
        v->in_check = 1; v->side_to_move = PLAY_WHITE;
        snprintf(v->moves, sizeof v->moves, "1. f3 e5 2. g4 Qh4#");
        searched(v, 31999, 10, 48211, 1904, 0.02, "Qh4#");
        break;
    case 20:   /* a draw by repetition */
        base(v, PLAY_OVER, PLAY_WHITE, start, "DRAW", "Threefold repetition. Press GO for a new game.");
        v->last_from = sq("f6"); v->last_to = sq("g8"); v->move_count = 8; v->clock = 1765.0; v->result = PLAY_RESULT_DRAW;
        snprintf(v->moves, sizeof v->moves, "1. Nf3 Nf6 2. Ng1 Ng8 3. Nf3 Nf6 4. Ng1 Ng8");
        searched(v, 0, 10, 310455, 120117, 1.47, "Ng8 Nf3 Nf6 Ng1");
        break;
    case 21:   /* the visitor's clock ran out */
        base(v, PLAY_OVER, PLAY_WHITE, giuoco_26, "TIME IS UP", "The bot wins on time. Press GO for a new game.");
        v->last_from = sq("d8"); v->last_to = sq("b6"); v->move_count = 26; v->clock = 0; v->result = PLAY_RESULT_BOT;
        v->options.clock_minutes = 5;
        snprintf(v->moves, sizeof v->moves, "%s", giuoco_moves);
        taken(v, PLAY_WHITE, "pbp"); taken(v, PLAY_BLACK, "pbp");
        searched(v, -18, 9, 4410276, 690331, 9.99, "Qb6 Qxb6 axb6 Nb3 Be6 Nc5 Bg4");
        break;
    case 22:   /* no clock for the visitor; the bot searches its recapture */
        base(v, PLAY_BOT_THINKING, PLAY_WHITE, giuoco_27, "BOT THINKING", "The bot is choosing its move.");
        v->options.clock_minutes = 0; v->timed = 0; v->clock = 0;
        v->last_from = sq("b3"); v->last_to = sq("b6"); v->move_count = 27; v->side_to_move = PLAY_BLACK;
        snprintf(v->moves, sizeof v->moves, "%s 14. Qxb6", giuoco_moves);
        taken(v, PLAY_WHITE, "pbpq"); taken(v, PLAY_BLACK, "pbp");
        searched(v, -880, 6, 210877, 40112, 9.99, "axb6 Nb3 Be6 Nc5 Bg4 Nxb7");
        v->bot_working = 7; v->bot_left = 4.6; v->bot_nps = 210877 / 5.4;
        break;
    case 23:   /* no board answers: neither the input board nor, through it, the chessboard */
        base(v, PLAY_SETUP, PLAY_WHITE, start, "BOARD OFFLINE", "The input board is not connected.");
        v->game_id = 0; v->input_board = v->chessboard_online = 0; v->sensed = 0; v->squares_sensed = 0;
        break;
    case 24:   /* set-up after a game the bot won on time: the game still sends that game's leftover
                * clock (0:00) and its moves; the next game starts with 30 minutes and no search */
        base(v, PLAY_SETUP, PLAY_WHITE, start, "PRESS GO", "The pieces are set. Press GO to start. You play White.");
        v->can_start = 1; v->game_id = 2; v->clock = 0; v->eval_source = PLAY_EVAL_STATIC; v->eval_cp = 0;
        snprintf(v->moves, sizeof v->moves, "%s", giuoco_moves);
        break;
    case 25:   /* a tag that is not in the piece table stands on e4 (R17): it reads 7, marked to take off */
        base(v, PLAY_SETUP, PLAY_WHITE, start, "SET UP THE BOARD",
             "e4: a tag that is not in the piece table. Take that piece off the board.");
        v->game_id = 0; v->board[sq("e4")] = 7; v->wrong = bits("e4");
        break;
    case 27:   /* the bot thinks: depth 8 sweeps over depth 7's results, row 8 searched now */
        bot_thinking(v);
        tree_from(v, tree_sweep);
        v->bot_working = 8; v->bot_left = 8.3; v->bot_nodes = 1555063;
        break;
    case 28:   /* depth 9: the best move's replies being searched, the other rows depth 8's */
        bot_thinking(v);
        tree_from(v, tree_pv);
        searched(v, 10, 8, 2105904, 120884, 0, "Nf6 O-O Nxe4 Re1 Nd6 Nxe5 Be7 Bf1");
        v->bot_working = 9; v->bot_left = 5.1; v->bot_nodes = 3048106; v->bot_used = 0; v->bot_nps = 3048106 / 4.9;
        break;
    case 29:   /* 44 moves: 29 rows with a name, the move searched now among the 15 on the last row */
        base(v, PLAY_BOT_THINKING, PLAY_WHITE, "r3k2r/ppp2ppp/2nqbn2/3pp3/3PP3/2NQBN2/PPP2PPP/R3K2R", "BOT THINKING", "The bot is choosing its move.");
        v->side_to_move = PLAY_BLACK; v->move_count = 19; v->last_from = sq("c1"); v->last_to = sq("e3");
        snprintf(v->moves, sizeof v->moves, "1. e4 e5 2. Nf3 Nc6 3. Nc3 Nf6 4. d4 d5 5. Bd3 Bd6 6. Qe2 Qe7 7. Qe3 Qe6 8. Qd2 Bd7 9. Qd1 Be6 10. Be3");
        tree_from(v, tree_many);
        searched(v, -27, 7, 6664564, 301122, 0, "dxe4 Nxe4 Nxe4 Bxe4 exd4 Bxd4 Nxd4");
        v->bot_working = 8; v->bot_left = 1.5; v->bot_used = 0; v->bot_nps = 6664564 / 3.5;
        break;
    case 30:   /* the bot began to think 0.2 s ago: the tree grows out of its root (render_scene draws the frames before) */
    case 31:   /* GAME RESUMED over the tree, a second after a take-over ended */
        bot_thinking(v);
        tree_from(v, tree_sweep);
        v->bot_working = 8; v->bot_left = 8.3; v->bot_nodes = 1555063;
        break;
    case 32:   /* the link is down while the bot thinks: the last game under the notice, the board (a tree would be stale) */
        bot_thinking(v);
        tree_from(v, tree_pv);
        break;
    case 33:   /* set-up, the dial turns the bot: the longest name of the three, the lamps of LEFT, GO and the dial lit */
        build(0, v);
        v->setup_row = PLAY_ROW_BOT; v->options.bot = 1; v->lamps = 7;
        v->options.depth = 10; v->bot_elo = 2425;      /* lane bots-dial: its depth limit and estimate */
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_TT_ID_PV_SEE");
        break;
    case 34:   /* set-up, the dial turns the clock: 15 minutes, Black */
        build(0, v);
        v->setup_row = PLAY_ROW_CLOCK; v->options.clock_minutes = 15; v->options.color = PLAY_BLACK; v->lamps = 7;
        v->options.depth = 10; v->bot_elo = 2500;
        snprintf(v->detail, sizeof v->detail, "The pieces are set. Press GO (the right-hand button) to start. You play Black.");
        break;
    case 35:   /* set-up, the dial on the depth of a fixed-depth bot set to 12: its time greyed, NO TIME LIMIT; EST. a floor */
        build(0, v);
        v->setup_row = PLAY_ROW_DEPTH; v->options.bot = 4; v->lamps = 7; v->options.bot_seconds = 3;
        v->options.depth = 12; v->bot_elo = 2500; v->bot_flags = PLAY_BOT_UNTIMED | PLAY_BOT_ELO_FLOOR;
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_q");
        break;
    case 36:   /* it thinks: 47.3 s so far, counting up, no countdown and no time bar */
        bot_thinking(v);
        v->options.bot = 4; v->options.bot_seconds = 3; v->options.depth = 8; v->bot_elo = 2450; v->bot_flags = PLAY_BOT_UNTIMED;
        v->bot_left = 0; v->bot_elapsed = 47.3; v->bot_depth_cap = 8; v->bot_working = 8; v->bot_nps = 402118 / 47.3; v->bot_total = 61.0;
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_q");
        snprintf(v->detail, sizeof v->detail, "The bot searches to depth 8. It has no time limit.");
        break;
    case 37:   /* its move after 52.6 s: the time it took, and no "OF" */
        bot_move(v);
        v->options.bot = 4; v->options.bot_seconds = 3; v->options.depth = 8; v->bot_elo = 2450; v->bot_flags = PLAY_BOT_UNTIMED;
        v->bot_used = 52.6; v->bot_total = 66.3; v->bot_depth_cap = 8; v->bot_depth = 8;
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_MVV_LVA_q");
        break;
    case 38:   /* the default bot at 16 plies, 10 s: a countdown as before, its estimate at the depth it reaches (7) */
        bot_thinking(v);
        v->options.depth = 16; v->bot_elo = 2225; v->bot_depth_cap = 16; v->bot_elapsed = 2.8;
        snprintf(v->bot_function, sizeof v->bot_function, "pc_tb_killer_TT_ID_PV_SEE");
        break;
    case 26: { /* NEW GAME reads the tags again: 12 named so far, 20 still unknown (7), no marks yet */
        base(v, PLAY_SETUP, PLAY_WHITE, start, "NEW GAME", "Reading the pieces' tags ...");
        v->game_id = 0;
        for (int s = 0, named = 0; s < 64; s++) if (v->board[s] && named++ >= 12) v->board[s] = 7;
        break;
    }
    }
}

static SecondaryPlayerLink link_for(LinkKind kind)
{
    if (kind == LINK_OFFLINE)
        return (SecondaryPlayerLink){ .talk = true, .offline = true, .offline_seconds = 12,
                                      .link_text = "WAITING FOR MASTER 10.45.3.5:45353 / no data from master for 3 s" };
    return (SecondaryPlayerLink){ .talk = kind == LINK_TALK };
}

/* ---- drawing and reading back ------------------------------------------------------------ */

static RenderTexture2D target;

static Color *draw_view(const PlayView *v, double now, const SecondaryPlayerLink *link)
{
    BeginTextureMode(target);
    secondary_player_draw(v, now, link);
    EndTextureMode();
    Image image = LoadImageFromTexture(target.texture);
    Color *pixels = LoadImageColors(image);
    UnloadImage(image);
    return pixels;
}
/* A render texture reads back bottom row first. */
static Color at(const Color *pixels, int x, int y) { return pixels[(size_t)(HEIGHT - 1 - y) * WIDTH + x]; }
static size_t different(const Color *a, const Color *b)
{
    size_t n = 0;
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; i++) n += memcmp(a + i, b + i, sizeof(Color)) != 0;
    return n;
}
static uint64_t picture_hash(const Color *p)
{
    uint64_t h = 1469598103934665603ull;
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT * sizeof(Color); i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
static int count_in(const Color *p, int x0, int y0, int x1, int y1, Color c)
{
    int n = 0;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) n += same_colour(at(p, x, y), c);
    return n;
}
/* What the CRT shows: the canvas over black, colour times its own alpha (display.c). */
static bool save(const Color *pixels, const char *dir, const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/player_%s.png", dir, name);
    Image im = GenImageColor(WIDTH, HEIGHT, BLACK);
    Color *out = (Color *)im.data;
    for (int y = 0; y < HEIGHT; y++)
        for (int x = 0; x < WIDTH; x++) {
            Color c = at(pixels, x, y);
            out[(size_t)y * WIDTH + x] = (Color){ (unsigned char)(c.r * c.a / 255), (unsigned char)(c.g * c.a / 255), (unsigned char)(c.b * c.a / 255), 255 };
        }
    ImageFormat(&im, PIXELFORMAT_UNCOMPRESSED_R8G8B8);
    bool ok = ExportImage(im, path);
    UnloadImage(im);
    return ok;
}

static Font load_font(const char *path)
{
    if (!FileExists(path)) return (Font){ 0 };
    Font f = LoadFontEx(path, 48, NULL, 0);
    if (f.glyphCount > 0) SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
    return f;
}

/* ---- the checks without a window ------------------------------------------------------------ */

static void arithmetic(void)
{
    SecondaryPlayerMoveRow row[5];
    int total = -1, number = -1, n = secondary_player_move_rows("1. e4 e5 2. Nf3 Nc6", row, 5, &total, &number);
    CHECK(n == 2 && total == 2 && number == 2, "two rows from 1. e4 e5 2. Nf3 Nc6 (%d %d %d)", n, total, number);
    CHECK(row[0].number == 1 && !strcmp(row[0].white, "e4") && !strcmp(row[0].black, "e5"), "row 1 reads e4 e5");
    CHECK(row[1].number == 2 && !strcmp(row[1].white, "Nf3") && !strcmp(row[1].black, "Nc6"), "row 2 reads Nf3 Nc6");
    n = secondary_player_move_rows("1... e5 2. Nf3", row, 5, &total, &number);
    CHECK(n == 2 && !strcmp(row[0].white, "...") && !strcmp(row[0].black, "e5") && !strcmp(row[1].white, "Nf3") && !row[1].black[0],
          "a game from a position with Black to move starts with 1...");
    n = secondary_player_move_rows("57. Kf2 Ke7 58. Kg3", row, 5, &total, &number);
    CHECK(n == 2 && number == 58 && row[0].number == 57 && !strcmp(row[1].white, "Kg3"), "the tail of a long game keeps its numbers");
    n = secondary_player_move_rows("", row, 5, &total, &number);
    CHECK(n == 0 && total == 0 && number == 0, "no moves, no rows");
    n = secondary_player_move_rows(NULL, row, 5, &total, &number);
    CHECK(n == 0 && total == 0, "a missing list is no rows");
    static char many[1600];
    size_t used = 0;
    for (int m = 1; m <= 120; m++) used += (size_t)snprintf(many + used, sizeof many - used, "%s%d. Nf3 Nf6", m > 1 ? " " : "", m);
    n = secondary_player_move_rows(many, row, 5, &total, &number);
    CHECK(n == 5 && total == 120 && number == 120 && row[0].number == 116 && row[4].number == 120, "120 moves: the last five rows (%d %d %d)", n, total, number);
    n = secondary_player_move_rows("1. Qxe8=Q+abcdefghijklmnop e5", row, 5, &total, &number);
    CHECK(n == 1 && strlen(row[0].white) < sizeof row[0].white && !strcmp(row[0].black, "e5"), "an overlong move is cut, the next one kept");
    n = secondary_player_move_rows("e4 e5 1. d4", row, 5, &total, &number);
    CHECK(n == 1 && !strcmp(row[0].white, "d4"), "moves before the first number are skipped");

    PlayView v = { 0 };
    char number_text[16], source[16];
    v.eval_source = PLAY_EVAL_SEARCH; v.eval_cp = 35; v.eval_depth = 8;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "+0.35") && !strcmp(source, "SEARCH d8"), "search +35 at depth 8 reads +0.35 / SEARCH d8 (%s / %s)", number_text, source);
    CHECK(fabsf(secondary_player_eval_share(&v) - (0.5f + 0.5f * tanhf(35 / 400.0f))) < 1e-6f, "+35 fills 0.5436 of the bar for White");
    /* material on the diagram: the start position is level; a knight less for Black is +3; a promoted queen counts */
    static PlayView m;
    base(&m, PLAY_YOUR_TURN, PLAY_WHITE, start, "", "");
    CHECK(secondary_player_material(&m) == 0, "the start position: level material (%d)", secondary_player_material(&m));
    m.board[sq("b8")] = 0;
    CHECK(secondary_player_material(&m) == 3, "a black knight off the board: White +3 (%d)", secondary_player_material(&m));
    m.board[sq("a2")] = 0; m.board[sq("a8")] = 5;          /* White's a-pawn promoted to a queen on a8 (a rook taken there) */
    CHECK(secondary_player_material(&m) == 3 - 1 + 5 + 9, "a pawn promoted to a queen counts as a queen (%d)", secondary_player_material(&m));
    /* the scale moves for an ordinary game's scores (lane game-view; the linear +-10 pawns moved 0.0175 for +35) */
    CHECK(secondary_player_eval_share(&v) - 0.5f > 0.04f, "+0.35 moves the bar by more than 4 %% of its height (%.4f)", secondary_player_eval_share(&v) - 0.5f);
    CHECK(fabsf(secondary_player_eval_share_of(100) - 0.6225f) < 1e-3f && fabsf(secondary_player_eval_share_of(-500) - 0.0759f) < 1e-3f,
          "a pawn for White is 0.62 of the bar, five for Black 0.08 (%.4f, %.4f)", secondary_player_eval_share_of(100), secondary_player_eval_share_of(-500));
    for (int cp = -3000; cp < 3000; cp += 10)
        CHECK(secondary_player_eval_share_of(cp + 10) > secondary_player_eval_share_of(cp) || secondary_player_eval_share_of(cp) > 0.9999f ||
              secondary_player_eval_share_of(cp) < 0.0001f, "the bar's scale rises with the score (%d)", cp);
    v.eval_source = PLAY_EVAL_STATIC; v.eval_cp = -20;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "-0.20") && !strcmp(source, "STATIC"), "static -20 reads -0.20 / STATIC");
    v.eval_cp = 0;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "+0.00") && secondary_player_eval_share(&v) == 0.5f, "an even position reads +0.00, half the bar");
    v.eval_source = PLAY_EVAL_SEARCH; v.eval_depth = 0; v.eval_cp = 31995;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "+M3") && !strcmp(source, "SEARCH"), "a mate in three for White reads +M3 (%s)", number_text);
    CHECK(secondary_player_eval_share(&v) == 1.0f, "a mate for White fills the bar");
    v.eval_cp = -31999;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "-M1") && secondary_player_eval_share(&v) == 0.0f, "a mate in one for Black reads -M1, an empty bar");
    v.eval_cp = 2500;
    CHECK(secondary_player_eval_share(&v) > 0.999f && secondary_player_eval_share(&v) <= 1.0f, "+25 pawns all but fills the bar");
    v.eval_cp = INT32_MIN;                                  /* past the decoder's clamp: still a mate, no overflow */
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strncmp(number_text, "-M", 2) && secondary_player_eval_share(&v) == 0.0f, "an impossible score still reads as a mate for Black");
    v.eval_source = PLAY_EVAL_NONE;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "--") && !strcmp(source, "NO EVAL") && secondary_player_eval_share(&v) < 0, "no evaluation: -- / NO EVAL, no bar");
    v.eval_source = 7;
    CHECK(secondary_player_eval_share(&v) < 0, "an unknown source is no evaluation");
    v.phase = PLAY_OVER; v.result = PLAY_RESULT_PLAYER; v.options.color = PLAY_WHITE;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "1-0") && !strcmp(source, "RESULT") && secondary_player_eval_share(&v) == 1.0f, "the visitor won as White: 1-0, full bar");
    v.options.color = PLAY_BLACK;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "0-1") && secondary_player_eval_share(&v) == 0.0f, "the visitor won as Black: 0-1");
    v.result = PLAY_RESULT_BOT;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "1-0"), "the bot won against Black: 1-0");
    v.result = PLAY_RESULT_DRAW;
    secondary_player_eval_text(&v, number_text, source);
    CHECK(!strcmp(number_text, "1/2") && secondary_player_eval_share(&v) == 0.5f, "a draw: 1/2, half the bar");
    v.result = PLAY_RESULT_NONE; v.eval_source = PLAY_EVAL_NONE;
    CHECK(secondary_player_eval_share(&v) < 0, "a game over without a result shows no bar");

    const char *label[3];
    PlayView s = { 0 };
    s.input_board = s.chessboard_online = 1;                /* both boards answer */
    s.phase = PLAY_IDLE;
    CHECK(secondary_player_steps(&s, label) == 0 && !strcmp(label[0], "SET UP THE PIECES") && !strcmp(label[2], "PLAY THE BOT"), "before a game: set up, step 1");
    s.phase = PLAY_SETUP; s.can_start = 1;
    CHECK(secondary_player_steps(&s, label) == 1 && !strcmp(label[1], "PRESS GO TO START"), "set up and ready: step 2");
    s.can_start = 0;
    CHECK(secondary_player_steps(&s, label) == 0, "set-up not ready: step 1");
    s.phase = PLAY_YOUR_TURN;
    CHECK(secondary_player_steps(&s, label) == 0 && !strcmp(label[0], "MOVE A PIECE"), "your turn: move a piece");
    s.lamps = 2;
    CHECK(secondary_player_steps(&s, label) == 1 && !strcmp(label[1], "PRESS GO"), "the lamp beside GO: press GO");
    s.phase = PLAY_BOT_THINKING;
    CHECK(secondary_player_steps(&s, label) == -1, "the bot thinks: no step is the visitor's");
    s.phase = PLAY_BOT_MOVE;
    CHECK(secondary_player_steps(&s, label) == 2 && !strcmp(label[2], "MAKE THE BOT'S MOVE"), "the bot moved: make its move");
    s.phase = PLAY_PUT_BACK;
    CHECK(secondary_player_steps(&s, label) == -1, "putting the board back: no step");
    s.phase = PLAY_OVER;
    CHECK(secondary_player_steps(&s, label) == 0 && !strcmp(label[0], "PRESS GO") && !strcmp(label[2], "PRESS GO TO START"), "after a game: press GO first");

    /* GO cannot work: no step is the visitor's (the segment A review) */
    s.input_board = s.chessboard_online = 1;
    s.phase = PLAY_YOUR_TURN; s.lamps = 0; s.held = PLAY_HELD_INPUT_SLIDE;
    CHECK(secondary_player_steps(&s, label) == -1 && !strcmp(label[0], "MOVE A PIECE"), "the presenter has the input board: no step lit");
    s.lamps = 2;
    CHECK(secondary_player_steps(&s, label) == -1, "the presenter has the input board: not even PRESS GO");
    s.held = PLAY_HELD_TAKEOVER;                            /* a take-over stops the clock only: GO goes on */
    CHECK(secondary_player_steps(&s, label) == 1, "a take-over's hold: GO still plays the move (game.md 2.7)");
    s.held = PLAY_HELD_NO; s.phase = PLAY_SETUP; s.can_start = 1; s.input_board = 0; s.chessboard_online = 0;
    CHECK(secondary_player_steps(&s, label) == -1, "set-up with no board answering: no step lit");
    s.input_board = 1;
    CHECK(secondary_player_steps(&s, label) == -1, "set-up without the chessboard: no step lit");
    s.phase = PLAY_YOUR_TURN; s.lamps = 0;
    CHECK(secondary_player_steps(&s, label) == -1, "a game without the chessboard: no step lit");
    s.chessboard_online = 1;
    CHECK(secondary_player_steps(&s, label) == 0, "both boards back: move a piece");

    SecondaryPlayerLink talk = { .talk = true }, old = { 0 }, offline = { .talk = true, .offline = true };
    s.phase = PLAY_YOUR_TURN;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), "New game: set up the start position, press GO twice."), "in a game: how a new one starts");
    CHECK(!strcmp(secondary_player_hint(&s, &old), "GO is the right-hand button on the input board."), "without the visitor's flow GO only plays moves");
    CHECK(!strcmp(secondary_player_hint(&s, NULL), "GO is the right-hand button on the input board."), "no link: the old loops' hint");
    CHECK(!strcmp(secondary_player_hint(&s, &offline), ""), "main computer not answering: no hint about GO");
    s.held = PLAY_HELD_INPUT_SLIDE;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), "GO comes back after this slide."), "the presenter has the input board: GO comes back");
    s.held = PLAY_HELD_TAKEOVER;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), "New game: set up the start position, press GO twice."), "a take-over's hold: GO works, the hint stays");
    s.held = PLAY_HELD_NO;
    s.phase = PLAY_SETUP;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), "GO is the right-hand button on the input board."), "before a game: where GO is");
    s.input_board = 0; s.chessboard_online = 0;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), ""), "the input board is off: no hint about its GO button");
    s.input_board = 1;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), ""), "the chessboard is off: GO cannot start a game, no hint");
    s.chessboard_online = 1;
    s.phase = PLAY_OVER;
    CHECK(!strcmp(secondary_player_hint(&s, &talk), "GO is the right-hand button on the input board."), "after a game: where GO is");

    /* the player's clock: before a game the clock the next game starts with (the segment A review) */
    char shown[16];
    PlayView c = { 0 };
    c.timed = 1; c.options.clock_minutes = 30; c.phase = PLAY_SETUP; c.clock = 0;
    secondary_player_clock_text(&c, shown);
    CHECK(!strcmp(shown, "30:00"), "set-up before the first game (clock 0 sent) reads 30:00, not %s", shown);
    c.phase = PLAY_IDLE;
    secondary_player_clock_text(&c, shown);
    CHECK(!strcmp(shown, "30:00"), "before any game reads 30:00 (%s)", shown);
    c.phase = PLAY_SETUP; c.clock = 412.3; c.options.clock_minutes = 5;
    secondary_player_clock_text(&c, shown);
    CHECK(!strcmp(shown, "5:00"), "set-up after a game reads the next game's 5:00, not the leftover (%s)", shown);
    c.phase = PLAY_YOUR_TURN; c.clock = 1721.4;
    secondary_player_clock_text(&c, shown);
    CHECK(!strcmp(shown, "28:42"), "in a game the time left, rounded up: 28:42 (%s)", shown);
    c.phase = PLAY_OVER; c.clock = 0;
    secondary_player_clock_text(&c, shown);
    CHECK(!strcmp(shown, "0:00"), "after a game lost on time: 0:00 (%s)", shown);
    c.timed = 0; c.options.clock_minutes = 0; c.phase = PLAY_SETUP;
    secondary_player_clock_text(&c, shown);
    CHECK(!shown[0], "no clock: no clock text (%s)", shown);

    /* the search panel's heading: NO SEARCH YET only before the first move (the segment A review) */
    PlayView q = { 0 };
    q.phase = PLAY_SETUP;
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / NO SEARCH YET"), "before a game: no search yet");
    snprintf(q.moves, sizeof q.moves, "1. e4 e5");          /* set-up after a game: the last game's moves stay */
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / NO SEARCH YET"), "set-up after a game: the next game has no search yet");
    q.phase = PLAY_YOUR_TURN; q.moves[0] = 0;
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / NO SEARCH YET"), "a game before its first move: no search yet");
    q.phase = PLAY_BOT_MOVE; snprintf(q.moves, sizeof q.moves, "1. e4 e5");
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / SEARCH"), "the bot has moved, no numbers came (--play): SEARCH, not NO SEARCH YET");
    q.phase = PLAY_BOT_THINKING;
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / SEARCHING NOW"), "the bot thinks: searching now");
    q.alert = 1;
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / SEARCH"), "a failed search after moves: SEARCH");
    q.alert = 0; q.phase = PLAY_YOUR_TURN; q.bot_depth = 8;
    CHECK(!strcmp(secondary_player_search_title(&q), "BOT / LAST SEARCH"), "with its numbers: last search");

    /* what the board reads before a game; a tag the board cannot name is counted apart (R17) */
    char reads[32];
    PlayView b = { 0 };
    b.phase = PLAY_SETUP; b.chessboard_online = 1;
    board_from(start, b.board);
    CHECK(secondary_player_board_reads(&b, reads) == 0 && !strcmp(reads, "32 PIECES"), "the start position reads 32 PIECES (%s)", reads);
    b.board[sq("e4")] = 7;
    CHECK(secondary_player_board_reads(&b, reads) == 1 && !strcmp(reads, "32 PIECES, 1 UNKNOWN"), "a foreign tag on e4: 32 PIECES, 1 UNKNOWN (%s)", reads);
    for (int s2 = 0; s2 < 64; s2++) if (b.board[s2]) b.board[s2] = 7;
    CHECK(secondary_player_board_reads(&b, reads) == 33 && !strcmp(reads, "33 UNKNOWN"), "every tag being read: 33 UNKNOWN (%s)", reads);
    memset(b.board, 0, sizeof b.board); b.board[sq("e1")] = 6;
    CHECK(secondary_player_board_reads(&b, reads) == 0 && !strcmp(reads, "1 PIECE"), "one piece: 1 PIECE (%s)", reads);
    b.chessboard_online = 0;
    CHECK(secondary_player_board_reads(&b, reads) == 0 && !strcmp(reads, "--"), "no chessboard: -- (%s)", reads);
    b.chessboard_online = 1; b.phase = PLAY_IDLE;
    CHECK(secondary_player_board_reads(&b, reads) == 0 && !strcmp(reads, "--"), "before set-up: -- (%s)", reads);
}

/* ---- the pictures ----------------------------------------------------------------------------- */

/* Squares to put right get a 5 px alarm frame: set-up's marks, an alert (a wrong move, pieces out of
 * place), the board being put back. A move being made, or one that waits for GO, gets none, though
 * the game sends its squares as `wrong` too (the segment A review). */
static bool framed(const PlayView *v) { return v->alert || (v->phase != PLAY_YOUR_TURN && v->phase != PLAY_BOT_MOVE); }

/* Every square at (x+1, y+1), inside any frame and beside any piece: its tile, with its LED, the
 * king in check and an unread reader mixed in as second.md 2.4 says. Framed squares are skipped. */
static void check_squares(const char *name, const PlayView *v, const Color *p, bool offline)
{
    bool black = v->options.color == PLAY_BLACK;
    int checked = -1, wrong = 0;
    if (v->in_check && v->phase >= PLAY_YOUR_TURN && v->phase <= PLAY_OVER)
        for (int s = 0; s < 64; s++) if (v->board[s] == (6 | (v->side_to_move == PLAY_BLACK ? 8 : 0))) checked = s;
    for (int s = 0; s < 64; s++) {
        if (!offline && framed(v) && (v->wrong >> s & 1)) continue;
        int file = s & 7, rank = s >> 3;
        int x = BOARD_X + (black ? 7 - file : file) * SQ, y = BOARD_Y + (black ? rank : 7 - rank) * SQ;
        Color tile = (rank + file) % 2 ? light_square : dark_square;
        bool red = !offline && (v->red >> s & 1), green = !offline && (v->green >> s & 1);
        if (red || green) tile = mix(tile, red && green ? led_both : red ? led_red : led_green, 0.55f);
        if (s == checked) tile = mix(tile, alarm, 0.45f);
        if (v->chessboard_online && !(v->sensed >> s & 1)) tile = mix(tile, BLACK, 0.35f);
        Color got = at(p, x + 1, y + 1);
        if (!same_colour(got, tile)) wrong++;
        if (!same_colour(got, tile) && wrong <= 3)
            fprintf(stderr, "  %s: square %c%c is %d,%d,%d, expected %d,%d,%d\n", name, 'a' + file, '1' + rank, got.r, got.g, got.b, tile.r, tile.g, tile.b);
    }
    CHECK(wrong == 0, "%s: %d squares not their tile, LED, check or reader colour", name, wrong);
}

static int square_x(const PlayView *v, int s) { return BOARD_X + (v->options.color == PLAY_BLACK ? 7 - (s & 7) : s & 7) * SQ; }
static int square_y(const PlayView *v, int s) { return BOARD_Y + (v->options.color == PLAY_BLACK ? s >> 3 : 7 - (s >> 3)) * SQ; }
static bool non_background(Color c) { return !same_colour(c, bg); }

/* The segment A review's points, on one scene's picture. */
static void review_checks(const char *name, const PlayView *v, const Color *p, const SecondaryPlayerLink *link, double now)
{
    /* margins: nothing in the bottom 12 rows, nothing left of x 19 below the band (the house margin is
     * 20; the eval bar's gold split mark reaches x 19) */
    int low = 0, left = 0;
    for (int y = MARGIN_BOTTOM + 1; y < HEIGHT; y++) for (int x = 0; x < WIDTH; x++) low += non_background(at(p, x, y));
    for (int y = BAND_H; y < HEIGHT; y++) for (int x = 0; x < MARGIN_LEFT; x++) left += non_background(at(p, x, y));
    CHECK(low == 0, "%s: %d pixels drawn below y %d (the bottom row must end there)", name, low, MARGIN_BOTTOM);
    CHECK(left == 0, "%s: %d pixels drawn left of x %d below the band", name, left, MARGIN_LEFT);

    /* alarm frames: 1,420 alarm pixels (76 x 76 less 66 x 66) on each square to put right, none else */
    int frames = 0, expected = 0;
    for (int s = 0; s < 64; s++) if (!link->offline && framed(v) && (v->wrong >> s & 1)) expected += 76 * 76 - 66 * 66;
    frames = count_in(p, BOARD_X, BOARD_Y, BOARD_X + BOARD - 1, BOARD_Y + BOARD - 1, alarm);
    CHECK(frames == expected, "%s: %d alarm pixels on the board, expected %d (frames only on squares to put right)", name, frames, expected);

    /* a tag the board cannot name: the same gold mark on each such square, about a pawn's size; no gold
     * on any other square (the GAME RESUMED card aside) */
    int marks = -1, stray = 0;
    for (int s = 0; s < 64; s++) {
        int x = square_x(v, s), y = square_y(v, s), n = count_in(p, x, y, x + SQ - 1, y + SQ - 1, gold);
        if ((v->board[s] & 7) == 7) {
            CHECK(marks < 0 || n == marks, "%s: the unknown mark on square %d has %d gold pixels, another %d", name, s, n, marks);
            CHECK(n >= 500, "%s: the unknown mark on square %d is only %d gold pixels", name, s, n);
            marks = n;
        } else stray += n;
    }
    bool tree = v->phase == PLAY_BOT_THINKING && v->tree.depth > 0;   /* the tree in the board's place: no squares */
    if (strcmp(name, "resumed") && !tree) CHECK(stray == 0, "%s: %d gold pixels on squares without an unknown tag", name, stray);

    /* before a game the plate shows the next game's clock: the sent clock changes nothing */
    if ((v->phase == PLAY_IDLE || v->phase == PLAY_SETUP) && v->timed) {
        static PlayView other;
        other = *v;
        other.clock = 1234.5;
        Color *q = draw_view(&other, now, link);
        CHECK(!different(p, q), "%s: before a game the picture follows the sent clock (%zu pixels)", name, different(p, q));
        UnloadImageColors(q);
        char shown[16], want[16];
        secondary_player_clock_text(v, shown);
        snprintf(want, sizeof want, "%d:00", v->options.clock_minutes);
        CHECK(!strcmp(shown, want), "%s: the plate reads %s before a game, not %s", name, shown, want);
    }

    /* the steps' badges: the lit one is filled; none while GO cannot work */
    const char *label[3];
    int lit = link->talk && !link->offline ? secondary_player_steps(v, label) : -1;
    for (int i = 0; i < 3 && link->talk && !link->offline; i++) {
        bool filled = !same_colour(at(p, STEPS_X + 1, STEPS_Y + i * STEP_PITCH + 1), band);
        CHECK(filled == (i == lit), "%s: step %d is %s, the view says %d is lit", name, i + 1, filled ? "filled" : "empty", lit + 1);
    }
    bool no_go = v->held == PLAY_HELD_INPUT_SLIDE || !v->input_board || !v->chessboard_online;
    if (no_go) CHECK(lit == -1, "%s: a step is lit while GO cannot work", name);

    /* the search panel's heading after the bot's move in an old loop; what the board reads (R17) */
    char reads[32];
    if (!strcmp(name, "unknown_fields"))
        CHECK(!strcmp(secondary_player_search_title(v), "BOT / SEARCH"), "%s: after the bot's 2...Nc6 the heading is %s, not BOT / SEARCH",
              name, secondary_player_search_title(v));
    if (!strcmp(name, "setup_next"))
        CHECK(!strcmp(secondary_player_search_title(v), "BOT / NO SEARCH YET"), "%s: the next game's heading is %s", name, secondary_player_search_title(v));
    if (!strcmp(name, "setup_foreign"))
        CHECK(secondary_player_board_reads(v, reads) == 1 && !strcmp(reads, "32 PIECES, 1 UNKNOWN"), "%s: the board reads %s", name, reads);
    if (!strcmp(name, "setup_reading"))
        CHECK(secondary_player_board_reads(v, reads) == 20 && !strcmp(reads, "12 PIECES, 20 UNKNOWN"), "%s: the board reads %s", name, reads);

    /* lane game-settings: the setting the dial turns has a mint bar at its left (the plate for the bot), and
     * none is lit when the dial does nothing; the hint names the dial and LEFT */
    /* (lane bots-dial: five rows, the bot's depth limit first under the plate, 23 px apart) */
    static const int bar_y[6] = { 0, BOT_Y + 2, MOVES_Y + 57, MOVES_Y + 80, MOVES_Y + 103, MOVES_Y + 34 };
    for (int row = PLAY_ROW_BOT; row <= PLAY_ROW_DEPTH && v->phase == PLAY_SETUP && !link->offline; row++) {
        bool bar = same_colour(at(p, PANEL_X + 2, bar_y[row]), mint);
        CHECK(bar == (v->setup_row == row), "%s: setting %d %s a bar, the view lights %d", name, row, bar ? "has" : "has no", v->setup_row);
    }
    if (v->phase == PLAY_SETUP && v->setup_row && !link->offline)
        CHECK(!strcmp(secondary_player_hint(v, link), "Turn the dial to change; push it for the next setting. LEFT: back."),
              "%s: the set-up hint: %s", name, secondary_player_hint(v, link));

    /* the bottom row's hint: none while offline or with a board off */
    int hint = 0;
    for (int y = FOOT_Y; y <= MARGIN_BOTTOM; y++) for (int x = HINT_X; x < 600; x++) hint += non_background(at(p, x, y));
    const char *words = secondary_player_hint(v, link);
    CHECK((hint > 0) == (words[0] != 0), "%s: %d hint pixels for the hint \"%s\"", name, hint, words);
    if (link->offline || !v->input_board || !v->chessboard_online) CHECK(!words[0], "%s: a GO hint that cannot work: %s", name, words);
    if (v->held == PLAY_HELD_INPUT_SLIDE) CHECK(!strcmp(words, "GO comes back after this slide."), "%s: while held: %s", name, words);
}

/* Scene i as the CRT gets it: from a fresh view (reset), with the frames that lead to its moment. */
static Color *render_scene(int i, PlayView *v, SecondaryPlayerLink *link, double *now)
{
    static PlayView before;
    *link = link_for(scenes[i].link);
    *now = 20.0 + 10.0 * i;
    build(i, v);
    secondary_player_reset();
    if (!strcmp(scenes[i].name, "bot_move_slide")) {    /* the bot's move arrived 0.12 s ago */
        bot_thinking(&before);
        UnloadImageColors(draw_view(&before, *now - 0.14, link));
        UnloadImageColors(draw_view(v, *now - 0.12, link));
    }
    if (!strcmp(scenes[i].name, "resumed") || !strcmp(scenes[i].name, "tree_resumed")) secondary_player_resumed(v, *now - 1.0, true);
    if (!strcmp(scenes[i].name, "tree_grow")) {          /* the player's move, GO: the bot thinks from 0.2 s ago */
        your_move(&before);
        UnloadImageColors(draw_view(&before, *now - 0.25, link));
        UnloadImageColors(draw_view(v, *now - 0.2, link));
    }
    return draw_view(v, *now, link);
}

static void scene_pictures(const char *captures)
{
    static PlayView v;
    SecondaryPlayerLink link;
    double now;
    uint64_t hashes[SCENES];
    printf("%-16s %6s %7s %6s %5s %8s\n", "scene", "quads", "glyphs", "texts", "runs", "smallest");
    for (int i = 0; i < SCENES; i++) {
        const char *name = scenes[i].name;
        Color *p = render_scene(i, &v, &link, &now);
        SecondaryPlayerCost cost = secondary_player_cost();
        printf("%-16s %6d %7d %6d %5d %8.0f\n", name, cost.quads, cost.glyphs, cost.text_calls, cost.runs, cost.smallest_text);
        /* the search tree has a row a root move (30 here), each with its name, score and share: a budget of its
         * own, measured on the Pi 3B+'s OpenGL 2.1 (optlog/talk_game-view.txt) */
        bool tree = v.tree.depth > 0 && v.phase == PLAY_BOT_THINKING;
        int most_quads = tree ? 3000 : 900, most_texts = tree ? 170 : 80;
        CHECK(cost.quads <= most_quads && cost.runs <= 6 && cost.text_calls <= most_texts, "%s: cost %d quads, %d runs, %d text calls (at most %d, 6, %d)",
              name, cost.quads, cost.runs, cost.text_calls, most_quads, most_texts);
        CHECK(cost.smallest_text >= 18, "%s: a text at %.1f px (nothing under 18)", name, cost.smallest_text);
        Color *again = draw_view(&v, now, &link);
        CHECK(!different(p, again), "%s: not the same picture twice (%zu pixels)", name, different(p, again));
        UnloadImageColors(again);
        /* alpha 255 everywhere: what is drawn is what the CRT shows */
        size_t thin = 0;
        for (size_t k = 0; k < (size_t)WIDTH * HEIGHT; k++) thin += p[k].a != 255;
        CHECK(thin == 0, "%s: %zu pixels with alpha under 255", name, thin);
        if (strcmp(name, "bot_move_slide") && strcmp(name, "resumed") && !(tree && !link.offline)) check_squares(name, &v, p, link.offline);
        /* nothing invented */
        if (v.eval_source == PLAY_EVAL_NONE && !(v.phase == PLAY_OVER && v.result)) {
            int marks = 0;
            for (int y = BOARD_Y; y < BOARD_Y + BOARD; y++) for (int x = 19; x <= 53; x++) marks += same_colour(at(p, x, y), ink) || same_colour(at(p, x, y), gold);
            CHECK(marks == 0, "%s: %d ink or gold pixels on an evaluation bar with nothing known", name, marks);
        }
        if (v.bot_depth == 0 && v.bot_depth_cap > 0)        /* the ladder's row: y 429 .. 443 */
            CHECK(count_in(p, 740, SEARCH_Y + 40, 980, SEARCH_Y + 56, mint) == 0, "%s: a depth lit in the ladder before any finished depth", name);
        if (link.offline) {
            Color corner = at(p, 5, 5);
            CHECK(corner.r == 37 && corner.g == 23 && corner.b == 9, "%s: the band is %d,%d,%d, not the offline 37,23,9", name, corner.r, corner.g, corner.b);
            CHECK(count_in(p, 696, BOT_Y, 1007, BOT_Y + PLATE_H - 1, mint) + count_in(p, 696, YOU_Y, 1007, YOU_Y + PLATE_H - 1, mint) == 0,
                  "%s: a plate lit while offline", name);
            Color *later = draw_view(&v, now + 0.37, &link);
            CHECK(!different(p, later), "%s: something moved while offline", name);
            UnloadImageColors(later);
        }
        review_checks(name, &v, p, &link, now);
        hashes[i] = picture_hash(p);
        for (int k = 0; k < i; k++) CHECK(hashes[k] != hashes[i], "%s looks exactly like %s", name, scenes[k].name);
        if (captures) CHECK(save(p, captures, name), "%s: capture not saved in %s", name, captures);
        UnloadImageColors(p);
    }
    /* every scene again through raylib's own calls (secondary.fast_lines at its original 0) */
    lab_quality_toggle_original();
    CHECK(lab_quality("secondary.fast_lines", 0) <= .5f, "the original preset turns fast_lines off");
    int same = 0;
    for (int i = 0; i < SCENES; i++) {
        Color *p = render_scene(i, &v, &link, &now);
        bool equal = picture_hash(p) == hashes[i];
        CHECK(equal, "%s: fast_lines and raylib's own calls give different pixels", scenes[i].name);
        same += equal;
        UnloadImageColors(p);
    }
    lab_quality_toggle_original();
    printf("fast_lines against raylib's own calls: %d of %d scenes the same pixels\n", same, SCENES);
}

/* The CPU time of a draw, the tree's scenes against the board's (lane game-view): the median of 40 draws of
 * each, by this thread's own clock, with the batch handed to the driver. Printed for the record
 * (optlog/talk_game-view.txt); the Pi 3B+ drew the board's view in 1.7 ms of CPU a frame (STATUS.md, D1),
 * so the ratio says what the tree costs there. The bound here is loose: a loaded Mac's timing varies. */
static double thread_seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}
static int by_value(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static double draw_cpu_ms(int scene)
{
    static PlayView v;
    double ms[40];
    SecondaryPlayerLink link = link_for(scenes[scene].link);
    build(scene, &v);
    secondary_player_reset();
    for (int i = 0; i < 40; i++) {
        BeginTextureMode(target);
        double began = thread_seconds();
        secondary_player_draw(&v, 100.0 + i * 0.0167, &link);
        rlDrawRenderBatchActive();
        ms[i] = (thread_seconds() - began) * 1000;
        EndTextureMode();
    }
    qsort(ms, 40, sizeof ms[0], by_value);
    return ms[20];
}
static void frame_costs(void)
{
    static const char *const names[] = { "your_move", "bot_thinking", "tree_sweep", "tree_pv" };
    double cost[4];
    for (int k = 0; k < 4; k++) {
        int scene = -1;
        for (int i = 0; i < SCENES; i++) if (!strcmp(scenes[i].name, names[k])) scene = i;
        cost[k] = scene >= 0 ? draw_cpu_ms(scene) : 0;
    }
    printf("Draw CPU (median of 40, this Mac, rlgl %d): your_move %.3f ms, bot_thinking %.3f, tree_sweep %.3f, tree_pv %.3f; "
           "the tree / the board %.2f\n", rlGetVersion(), cost[0], cost[1], cost[2], cost[3], cost[1] > 0 ? fmax(cost[2], cost[3]) / cost[1] : 0);
    CHECK(cost[1] > 0 && fmax(cost[2], cost[3]) < 4 * cost[1], "the tree's draw costs %.3f ms, more than 4 times the board's %.3f",
          fmax(cost[2], cost[3]), cost[1]);
}

/* a1 lights at the bottom left for White and at the top right for Black (second.md test 3). */
static void orientation(void)
{
    static PlayView v;
    SecondaryPlayerLink talk = { .talk = true };
    base(&v, PLAY_YOUR_TURN, PLAY_WHITE, start, "YOUR MOVE", "");
    v.red = 1;
    Color expected = mix(dark_square, led_red, 0.55f);
    Color *p = draw_view(&v, 1000, &talk);
    CHECK(same_colour(at(p, 73, 641), expected) && !same_colour(at(p, 605, 109), expected), "White: a1 lights the square at 72,640");
    UnloadImageColors(p);
    v.options.color = PLAY_BLACK;
    p = draw_view(&v, 1010, &talk);
    CHECK(same_colour(at(p, 605, 109), expected) && !same_colour(at(p, 73, 641), expected), "Black: a1 lights the square at 604,108");
    UnloadImageColors(p);
}

/* Motion: GAME RESUMED leaves after three seconds; a move slides; the redraw rule of skip_idle. */
static void motion(void)
{
    static PlayView v, next;
    SecondaryPlayerLink talk = { .talk = true }, old = { 0 };
    your_move(&v);
    Color *plain = draw_view(&v, 2000.0, &talk);
    secondary_player_resumed(&v, 2010.0, true);
    Color *card = draw_view(&v, 2011.0, &talk);
    Color *gone = draw_view(&v, 2013.0, &talk);
    CHECK(different(plain, card) > 1000 && !different(plain, gone), "GAME RESUMED shows, then is gone after 3 s");
    UnloadImageColors(plain); UnloadImageColors(card); UnloadImageColors(gone);
    PlayView idle = v;
    idle.phase = PLAY_SETUP;
    secondary_player_resumed(&idle, 2020.0, true);           /* nothing was interrupted before a game */
    Color *a = draw_view(&idle, 2021.0, &talk), *b = draw_view(&idle, 2031.0, &talk);
    CHECK(!different(a, b), "no GAME RESUMED before a game");
    UnloadImageColors(a); UnloadImageColors(b);

    /* a move after a reset starts no slide */
    bot_thinking(&v); bot_move(&next);
    Color *ref = draw_view(&next, 3000.02, &talk);
    Color *x = draw_view(&v, 3100.0, &talk);
    UnloadImageColors(x);
    secondary_player_reset();
    Color *after_reset = draw_view(&next, 3100.02, &talk);
    CHECK(!different(ref, after_reset), "after a reset the next frame is fresh: no slide, no fade");
    UnloadImageColors(after_reset);
    x = draw_view(&v, 3200.0, &talk);
    UnloadImageColors(x);
    Color *sliding = draw_view(&next, 3200.02, &talk);
    CHECK(different(ref, sliding) > 0, "the bot's move starts a slide and a new title");
    UnloadImageColors(sliding);
    for (int k = 1; k < 5; k++) { x = draw_view(&next, 3200.02 + 0.2 * k, &talk); UnloadImageColors(x); }   /* frames 0.2 s apart */
    Color *landed = draw_view(&next, 3201.02, &talk);
    CHECK(!different(ref, landed), "a second later the piece has landed and the title stands");
    UnloadImageColors(landed); UnloadImageColors(ref);

    /* secondary.player_skip_idle: redraw only when the picture would change */
    build(12, &v);                                          /* an old loop's view: no pulses */
    x = draw_view(&v, 4000.0, &old);
    UnloadImageColors(x);
    CHECK(!secondary_player_dirty(&v, 4000.5, &old), "a still view is not redrawn");
    next = v; next.clock = 1721.05;                         /* 1721.4 s and 1721.05 s both read 28:42 */
    CHECK(!secondary_player_dirty(&next, 4000.5, &old), "a clock change under a second is not redrawn");
    next.clock = 1720.9;                                    /* 28:41 */
    CHECK(secondary_player_dirty(&next, 4000.5, &old), "a new second of the clock is redrawn");
    next = v; next.red = 1;
    CHECK(secondary_player_dirty(&next, 4000.5, &old), "a new LED is redrawn");
    CHECK(secondary_player_dirty(&v, 4000.5, &talk), "a change of the link is redrawn");
    next = v; snprintf(next.title, sizeof next.title, "PRESS GO");
    x = draw_view(&next, 4000.25, &old);                    /* the next frame: the new title starts rising */
    UnloadImageColors(x);
    CHECK(secondary_player_dirty(&next, 4000.35, &old) && !secondary_player_dirty(&next, 4000.55, &old), "a new title is redrawn while it rises");
    your_move(&v);
    x = draw_view(&v, 4100.0, &talk);
    UnloadImageColors(x);
    CHECK(!secondary_player_dirty(&v, 4100.05, &talk) && secondary_player_dirty(&v, 4100.15, &talk), "the breathing step is redrawn at 10 Hz");
    CHECK(secondary_player_dirty(NULL, 4100.1, &talk), "no view yet: draw");
}

/* secondary_board.c on the shared atlas: the same pixels as pieces.c drawing every square. */
static void board_view(void)
{
    static LabSnapshot s;
    memset(&s, 0, sizeof s);
    s.version = LAB_SNAPSHOT_VERSION; s.phase = LAB_PHASE_TREE; s.playback_rate = 1;
    const char *cells = "RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
    memcpy(s.root_board, cells, 64); memcpy(s.board, cells, 64); memcpy(s.final_board, cells, 64);
    for (int i = 0; i < 11; i++) memcpy(s.pv_board[i], cells, 64);
    s.board[12] = ' '; s.board[28] = 'P';
    s.stats = (LabSearchStats){ .available = 1, .completed_depth = 6, .nodes_visited = 1234567 };
    Color *pictures[2];
    for (int k = 0; k < 2; k++) {
        if (k) lab_quality_toggle_original();               /* the second time: pieces.c for every square */
        CHECK((lab_quality("secondary.piece_sprites", 0) > .5f) == (k == 0), "the board view's atlas knob is %s", k ? "off" : "on");
        BeginTextureMode(target);
        secondary_board_draw(&s, WIDTH, HEIGHT);
        EndTextureMode();
        Image image = LoadImageFromTexture(target.texture);
        pictures[k] = LoadImageColors(image);
        UnloadImage(image);
    }
    lab_quality_toggle_original();
    CHECK(!different(pictures[0], pictures[1]), "the board view: the atlas and pieces.c differ in %zu pixels", different(pictures[0], pictures[1]));
    UnloadImageColors(pictures[0]);
    UnloadImageColors(pictures[1]);
}

/* No alarm frame while a move is being made or waits for GO, though the game sends its squares as
 * `wrong`; frames for a wrong move (the segment A review). Pictures not kept. */
static void frame_rule(void)
{
    static PlayView v;
    SecondaryPlayerLink talk = { .talk = true };
    const int frame = 76 * 76 - 66 * 66;
    struct { const char *what; int phase; const char *wrong; int alert, frames; } cases[] = {
        { "a bishop lifted from f1, on its way", PLAY_YOUR_TURN, "f1", 0, 0 },
        { "Bf1-b5 on the board, waiting for GO", PLAY_YOUR_TURN, "f1 b5", 0, 0 },
        { "the bot's pawn lifted from a7, on its way to a6", PLAY_BOT_MOVE, "a7", 0, 0 },
        { "the bot's pawn put on a5, not a6", PLAY_BOT_MOVE, "a7 a5", 1, 2 },
        { "Bf1-f4, an illegal move", PLAY_YOUR_TURN, "f1 f4", 1, 2 },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        your_move(&v);
        v.phase = cases[i].phase; v.wrong = bits(cases[i].wrong); v.alert = (uint8_t)cases[i].alert;
        secondary_player_reset();
        Color *p = draw_view(&v, 5000.0 + i, &talk);
        int n = count_in(p, BOARD_X, BOARD_Y, BOARD_X + BOARD - 1, BOARD_Y + BOARD - 1, alarm);
        CHECK(n == cases[i].frames * frame, "%s: %d alarm pixels on the board, expected %d frames", cases[i].what, n, cases[i].frames);
        UnloadImageColors(p);
    }
}

/* The atlas's 2 px outline is pieces.c's piece grown by one pixel in its outline's colour: every
 * texel of the 1 px atlas keeps its colour, the texels beside it (and only those) become opaque, each
 * in the colour of a texel it touches, which is the outline's. A cell too small for the wider outline
 * is refused, and no outlines means pieces.c's own. */
static void atlas_outline(void)
{
    static const int cells[2] = { 76, 32 }, scales[2] = { 5, 2 }, thin[2] = { 1, 1 }, bold[2] = { 2, 2 };
    PieceAtlas a, b, c;
    bool built = piece_atlas_build(&a, cells, scales, thin, 2) && piece_atlas_build(&b, cells, scales, bold, 2);
    CHECK(built, "the 1 px and 2 px test atlases were not built");
    if (!built) return;
    CHECK(a.row[0].outline == 1 && a.row[1].outline == 1 && b.row[0].outline == 2 && b.row[1].outline == 2,
          "outline widths %d %d and %d %d", a.row[0].outline, a.row[1].outline, b.row[0].outline, b.row[1].outline);
    Image ia = LoadImageFromTexture(a.target.texture), ib = LoadImageFromTexture(b.target.texture);
    Color *ca = LoadImageColors(ia), *cb = LoadImageColors(ib);
    int w = ia.width, h = ia.height, changed = 0, grown = 0, stray = 0, odd_colour = 0, missing = 0;
    CHECK(w == 13 * 76 && h == 76 + 32 && ib.width == w && ib.height == h, "the atlas is %d x %d, expected 988 x 108", w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            Color A = ca[y * w + x], B = cb[y * w + x];
            bool touches = false, matches = false;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= w || ny >= h || !ca[ny * w + nx].a) continue;
                    touches = true;
                    matches |= !memcmp(&ca[ny * w + nx], &B, sizeof B);
                }
            if (A.a) changed += memcmp(&A, &B, sizeof A) != 0;            /* the 1 px piece, unchanged */
            else if (B.a) { if (!touches) stray++; else if (!matches) odd_colour++; else grown++; }
            else missing += touches;                                       /* beside the piece, still empty */
        }
    CHECK(changed == 0 && stray == 0 && odd_colour == 0 && missing == 0 && grown > 0,
          "the 2 px outline: %d texels changed, %d new ones not beside a piece, %d in another colour, %d left empty, %d grown",
          changed, stray, odd_colour, missing, grown);
    printf("Piece atlas: the 2 px outline adds %d texels to the 1 px atlas (988 x 108), nothing else changes\n", grown);
    int unknown = 0;                                                        /* the unknown tag's cell holds gold */
    for (int y = 0; y < 76; y++) for (int x = 12 * 76; x < 13 * 76; x++) unknown += same_colour(cb[(h - 1 - y) * w + x], gold);
    CHECK(unknown >= 500, "the unknown tag's mark has %d gold texels", unknown);
    Rectangle mark = piece_atlas_source(&b, 0, 7), black_mark = piece_atlas_source(&b, 0, 15);
    CHECK(mark.x == 12 * 76 && black_mark.x == 12 * 76 && mark.width == 76, "the unknown tag's cell is the thirteenth");
    UnloadImageColors(ca); UnloadImageColors(cb); UnloadImage(ia); UnloadImage(ib);
    piece_atlas_free(&a); piece_atlas_free(&b);
    static const int small[1] = { 30 }, two[1] = { 2 }, wide[1] = { 2 }, board_cell[1] = { 64 }, three[1] = { 3 };
    CHECK(!piece_atlas_build(&c, small, two, wide, 1), "a 30 px cell cannot hold a 2 px outline at scale 2 (28 + 4 px)");
    CHECK(piece_atlas_build(&c, board_cell, three, NULL, 1) && c.row[0].outline == 1, "no outlines: pieces.c's own (1 px at scale 3)");
    piece_atlas_free(&c);
}

int main(int argc, char **argv)
{
    const char *captures = NULL;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--captures") && i + 1 < argc) captures = argv[++i];
    arithmetic();
    printf("The view's arithmetic: %d checks, %d failed\n", checks, failures);

    /* the Pi 3B+'s drawing path (its config/quality.conf); the knob toggle compares the original */
    setenv("LAB_QUALITY", "secondary.fast_lines=1,secondary.piece_sprites=1", 0);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED);
    InitWindow(32, 32, "Player view check (hidden)");
    if (!IsWindowReady()) { fputs("FAIL: no hidden OpenGL context\n", stderr); return 1; }
    target = LoadRenderTexture(WIDTH, HEIGHT);
    if (!IsRenderTextureValid(target)) { fputs("FAIL: no render target\n", stderr); CloseWindow(); return 1; }
    /* the Pi's fonts (secondary_main.c takes Arial first on a Mac; the CRT shows Liberation Sans) */
    Font body = load_font("visual_lab/assets/fonts/LiberationSans-Regular.ttf"), mono = load_font("visual_lab/assets/fonts/JetBrainsMono-Regular.ttf");
    if (!body.glyphCount || !mono.glyphCount) { fputs("FAIL: visual_lab/assets/fonts not found (run from the project folder)\n", stderr); CloseWindow(); return 1; }
    printf("OpenGL: rlgl version %d (2 = 2.1, the Pi 3B+'s; 3 = 3.3)\n", rlGetVersion());
    CHECK(secondary_player_init(body, mono), "the player view's piece atlas (988 x 108) was not built");
    CHECK(secondary_board_init(body, mono), "the board view did not start");
    if (captures) printf("Captures: %s/player_<scene>.png\n", captures);
    scene_pictures(captures);
    frame_costs();
    orientation();
    motion();
    frame_rule();
    board_view();
    atlas_outline();
    secondary_board_close();
    secondary_player_close();
    UnloadFont(body);
    UnloadFont(mono);
    UnloadRenderTexture(target);
    CloseWindow();
    if (failures) { fprintf(stderr, "Player view: %d of %d checks FAILED\n", failures, checks); return 1; }
    printf("Player view: %d checks PASS (%d scenes; hidden GPU window)\n", checks, SCENES);
    return 0;
}

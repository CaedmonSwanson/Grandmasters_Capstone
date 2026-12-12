/* play_promotion_test.c - make check_play_promotion: the visitor's game across a pawn promotion and en passant, with the fake chessboard of tests/play_board.inc (no window, no worker). Found by the soak test of 2026-12-06: a promotion leaves the pawn's tag on the board, and the game must compare that square as a pawn; the bot's en passant lights the pawn it takes. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#endif
#include "visual_lab/play/play_game.h"
#include "visual_lab/play/play_rules.h"
#include "visual_lab/play/play_position.h"
#include "visual_lab/play/chessboard.h"
#include "visual_lab/play/piece_tags.h"
#include "visual_lab/board_io/board_link.h"
#include "visual_lab/play/play_bots.h"
#include "piece_tables.h"
#include <ctype.h>
#include <math.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } else { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int sq(const char *name) { return (name[0] - 'a') + (name[1] - '1') * 8; }
static uint8_t start[64];
#include "play_board.inc"

static void board_from(const char *pieces, uint8_t board[64])
{
    static const char letters[] = "PNBRQK";
    memset(board, 0, 64);
    for (const char *p = pieces; *p; p += p[3] ? 4 : 3)
        board[sq(p + 1)] = (uint8_t)((strchr(letters, toupper((unsigned char)*p)) - letters + 1) | (islower((unsigned char)*p) ? 8 : 0));
}
static unsigned wanted_id(void) { unsigned id = 0; char m[4096]; int ms; return play_search_wanted(&id, m, sizeof m, &ms) ? id : 0; }
static const PlayView *talk_begin(const uint8_t position[64], PlayOptions options)
{
    begin(position);
    play_set_visitor(true);
    play_set_options(options);
    come_online();
    settle(1);
    play_setup_quiet();
    settle(1.1);
    return play_view();
}

int main(void)
{
    zobrist_init();
    static chess_state_t s;
    chess_init(&s);
    memcpy(start, s.board, 64);
    if (!open_port()) { printf("no pty\n"); return 1; }
    load_tags();
    init_piece_tables();
    uint8_t b[64];

    /* A: the player promotes; the bot replies; the board shows the reply */
    board_from("Ke1 Pa7 kh4 ph7", b);
    const PlayView *v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    printf("A set-up: %s / %s (go_does %d)\n", v->title, v->detail, play_local()->go_does);
    press_go();
    settle(0.1);
    printf("A after GO: phase %d %s / %s\n", v->phase, v->title, v->detail);
    move_on_board("a7", "a8");
    settle(0.1);
    printf("A pawn on a8: phase %d %s / %s\n", v->phase, v->title, v->detail);
    press_go();
    settle(0.1);
    printf("A after GO: phase %d (%s), moves \"%s\"\n", v->phase, v->title, v->moves);
    play_search_done(wanted_id(), "h7h6");
    settle(0.1);
    move_on_board("h7", "h6");
    settle(1.0);
    CHECK(v->phase == PLAY_YOUR_TURN, "A: after the player's promotion the bot's move made on the board is taken (phase %d: %s / %s)", v->phase, v->title, v->detail);

    /* B: the bot promotes; then the player moves */
    board_from("Kh5 Pa2 kh8 pb2", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    printf("B set-up: %s / %s\n", v->title, v->detail);
    press_go();
    settle(0.1);
    move_on_board("a2", "a3");
    press_go();
    settle(0.1);
    printf("B after GO: phase %d (%s), moves \"%s\"\n", v->phase, v->title, v->moves);
    play_search_done(wanted_id(), "b2b1q");
    settle(0.1);
    printf("B bot's promotion asked: phase %d %s / %s\n", v->phase, v->title, v->detail);
    move_on_board("b2", "b1");
    settle(0.5);
    printf("B bot's promotion made: phase %d %s / %s\n", v->phase, v->title, v->detail);
    move_on_board("h5", "g5");
    settle(0.5);
    CHECK(v->phase == PLAY_YOUR_TURN && play_local()->go_does == PLAY_GO_MOVE, "B: after the bot's promotion the player's Kh5-g5 is a move to confirm (%s / %s, go_does %d)", v->title, v->detail, play_local()->go_does);

    /* C: the promoted queen (the pawn on a8) moves later: a8-a4, then the bot's reply */
    board_from("Ke1 Pa7 kh4 ph7 pg7", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    move_on_board("a7", "a8"); press_go(); settle(0.1);
    play_search_done(wanted_id(), "h7h6"); settle(0.1); move_on_board("h7", "h6"); settle(0.5);
    move_on_board("a8", "a5"); settle(0.3);
    CHECK(play_local()->go_does == PLAY_GO_MOVE, "C: the promoted queen (its pawn) a8-a5 is a move to confirm (%s / %s)", v->title, v->detail);
    press_go(); settle(0.1);
    play_search_done(wanted_id(), "g7g6"); settle(0.1); move_on_board("g7", "g6"); settle(0.5);
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->title, "YOUR MOVE"), "C: and the game goes on (%s / %s)", v->title, v->detail);

    /* D: the bot under-promotes (b2-b1=N) */
    board_from("Kh5 Pa2 kh8 pb2", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    move_on_board("a2", "a3"); press_go(); settle(0.1);
    play_search_done(wanted_id(), "b2b1n"); settle(0.1);
    move_on_board("b2", "b1"); settle(0.5);
    CHECK(v->phase == PLAY_YOUR_TURN, "D: the bot's b2-b1=N made with its pawn is taken (phase %d: %s / %s)", v->phase, v->title, v->detail);

    /* E: the player promotes with a real queen (theirs was taken): the queen's tag on a8 */
    board_from("Ke1 Pa7 kh4 ph7 pg7", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    lift("a7"); place("a8", free_tag(QUEEN, sq("d1"))); step(0.02); settle(0.1);
    CHECK(play_local()->go_does == PLAY_GO_MOVE, "E: a7-a8=Q with the queen's tag is a move to confirm (%s / %s)", v->title, v->detail);
    press_go(); settle(0.1);
    play_search_done(wanted_id(), "h7h6"); settle(0.1); move_on_board("h7", "h6"); settle(0.5);
    move_on_board("a8", "a5"); settle(0.3);
    CHECK(play_local()->go_does == PLAY_GO_MOVE, "E: then the queen a8-a5 (%s / %s)", v->title, v->detail);

    /* F: the bot under-promotes and the visitor puts a real knight down */
    board_from("Kh5 Pa2 kh8 pb2", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    move_on_board("a2", "a3"); press_go(); settle(0.1);
    play_search_done(wanted_id(), "b2b1n"); settle(0.1);
    lift("b2"); place("b1", free_tag(KNIGHT | 8, sq("b8"))); step(0.02); settle(0.5);
    CHECK(v->phase == PLAY_YOUR_TURN, "F: the bot's b2-b1=N made with a real knight is taken (phase %d: %s / %s)", v->phase, v->title, v->detail);
    move_on_board("h5", "g5"); settle(0.3);
    CHECK(play_local()->go_does == PLAY_GO_MOVE, "F: then Kh5-g5 (%s / %s)", v->title, v->detail);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

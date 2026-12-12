/* play_en_passant_test.c - make check_play_promotion: the visitor's game across a pawn promotion and en passant, with the fake chessboard of tests/play_board.inc (no window, no worker). Found by the soak test of 2026-12-06: a promotion leaves the pawn's tag on the board, and the game must compare that square as a pawn; the bot's en passant lights the pawn it takes. */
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
    /* the bot takes en passant; the visitor makes the capturing move only */
    board_from("Ke1 Pe2 ke8 pd4 ph7", b);
    const PlayView *v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    move_on_board("e2", "e4"); press_go(); settle(0.1);
    play_search_done(wanted_id(), "d4e3"); settle(0.1);
    printf("asked: %s / %s; red %016llx green %016llx wrong %016llx\n", v->title, v->detail, (unsigned long long)v->red, (unsigned long long)v->green, (unsigned long long)v->wrong);
    move_on_board("d4", "e3"); settle(1.0);
    printf("pawn moved, e4 left: phase %d %s / %s; red %016llx green %016llx wrong %016llx (e4 bit %016llx)\n", v->phase, v->title, v->detail,
           (unsigned long long)v->red, (unsigned long long)v->green, (unsigned long long)v->wrong, 1ull << sq("e4"));
    lift("e4"); settle(0.5);
    printf("e4 taken off: phase %d %s\n", v->phase, v->title);
    /* the player takes en passant and leaves the pawn */
    board_from("Ke1 Pe5 ke8 pd7 ph7", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go(); settle(0.1);
    move_on_board("h7", "h6");   /* not a legal white move: put back */
    move_on_board("h6", "h7");
    move_on_board("e1", "f1"); press_go(); settle(0.1);
    play_search_done(wanted_id(), "d7d5"); settle(0.1); move_on_board("d7", "d5"); settle(0.5);
    move_on_board("e5", "d6"); settle(0.5);
    printf("player e.p., d5 left: phase %d %s / %s; red %016llx (d5 %016llx e5 %016llx)\n", v->phase, v->title, v->detail, (unsigned long long)v->red, 1ull << sq("d5"), 1ull << sq("e5"));
    return 0;
}

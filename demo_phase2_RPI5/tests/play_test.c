/* The person-vs-bot game (visual_lab/play): the board check, the LED paths and their
 * timing, the piece table, naming the pieces by it, and whole games driven the way
 * the hardware drives them. The game's commands go out through board_link to a
 * pseudo-terminal standing in for the input board's port, and a small model of the
 * chessboard answers them with @CB lines fed to board_link (no window, no engine
 * search). The last five functions check what the talk adds (game.md 4.1): the
 * visitor's GO and words with the fixed piece table (R17), the player view's numbers
 * and the evaluation rule, the clock's holds, and the input board lent to the live
 * input board slide. Run from the project folder: make check_play. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/play/play_game.h"
#include "../visual_lab/play/play_rules.h"
#include "../visual_lab/play/play_position.h"
#include "../visual_lab/play/chessboard.h"
#include "../visual_lab/play/piece_tags.h"
#include "../visual_lab/board_io/board_link.h"
#include "../visual_lab/board_io/speaker.h"
#include "../visual_lab/play/play_bots.h"
#include "../visual_lab/play/play_store.h"
#include "../bot_fight/rules.h"
#include "../piece_tables.h"
#include <ctype.h>
#include <math.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static int sq(const char *name) { return (name[0] - 'a') + (name[1] - '1') * 8; }
static uint64_t bit(const char *name) { return 1ull << sq(name); }
static chess_move_t mv(const char *from, const char *to, int type) { return (chess_move_t){ (uint8_t)sq(from), (uint8_t)sq(to), (uint8_t)type }; }
static chess_move_t uci(const char *text) { return mv(text, text + 2, 0); }

static uint8_t start[64];
static const uint64_t ALL = ~0ull;

static void paths(void)
{
    uint8_t p[10];
    int n = play_path(sq("g1"), sq("f3"), true, p);
    CHECK(n == 4 && p[0] == sq("g1") && p[1] == sq("g2") && p[2] == sq("g3") && p[3] == sq("f3"), "knight g1-f3 goes g2 g3 f3");
    n = play_path(sq("b8"), sq("d7"), true, p);
    CHECK(n == 4 && p[1] == sq("c8") && p[2] == sq("d8") && p[3] == sq("d7"), "knight b8-d7 goes c8 d8 d7");
    n = play_path(sq("c1"), sq("f4"), false, p);
    CHECK(n == 4 && p[1] == sq("d2") && p[2] == sq("e3") && p[3] == sq("f4"), "bishop c1-f4 diagonal");
    n = play_path(sq("e2"), sq("e4"), false, p);
    CHECK(n == 3 && p[1] == sq("e3"), "pawn e2-e4 passes e3");
}

/* The first `lit` squares of a path */
static uint64_t first_squares(const PlayAnimation *a, int path, int lit)
{
    uint64_t mask = 0;
    for (int k = 0; k < lit; k++) mask |= 1ull << a->path[path].square[k];
    return mask;
}

/* A move's animation, as the game makes it: red for the bot's, green for the player's */
static PlayAnimation move_animation(const uint8_t before[64], chess_move_t m, bool red, bool backwards)
{
    PlayAnimation a = { 0 };
    play_add_move(&a, before, m, red, backwards);
    return a;
}

static void animation(void)
{
    /* The 50/50 split: a path lights up in sequence over 0.5 s (the last square exactly at
     * 0.5 s), stays fully lit for 0.5 s, then the cycle starts again: 1 s a path. */
    static const double t[6] = { 0, 0.24, 0.49, 0.51, 0.99, 1.01 };
    static const int lit2[6] = { 1, 1, 1, 2, 2, 1 }, lit5[6] = { 1, 2, 4, 5, 5, 1 };
    uint8_t empty[64] = { 0 };
    PlayAnimation two = move_animation(empty, mv("e1", "e2", 0), false, false);
    PlayAnimation five = move_animation(empty, mv("a1", "a5", 0), true, false);
    CHECK(two.count == 1 && two.path[0].length == 2 && five.path[0].length == 5, "a 2-square and a 5-square path");
    uint64_t r, g;
    for (int i = 0; i < 6; i++) {
        play_animation_leds(&two, t[i], &r, &g);
        CHECK(g == first_squares(&two, 0, lit2[i]) && !r, "2 squares, t %.2f s: %d lit (green %llx)", t[i], lit2[i], (unsigned long long)g);
        play_animation_leds(&five, t[i], &r, &g);
        CHECK(r == first_squares(&five, 0, lit5[i]) && !g, "5 squares, t %.2f s: %d lit (red %llx)", t[i], lit5[i], (unsigned long long)r);
    }
    play_animation_leds(&five, 0.25, &r, &g);
    CHECK(r == first_squares(&five, 0, 3), "5 squares: one every 0.125 s, the third at 0.25 s");
    play_animation_leds(&five, 0.5, &r, &g);
    CHECK(r == first_squares(&five, 0, 5), "the last square exactly at 0.5 s");

    /* castling: the king's path for a second, then the rook's from a dark board: a 2 s cycle */
    uint8_t before[64] = { 0 };
    before[sq("e8")] = KING | 8; before[sq("h8")] = ROOK | 8;
    PlayAnimation c = move_animation(before, mv("e8", "g8", 16), true, false);
    CHECK(c.count == 2 && c.path[0].square[0] == sq("e8") && c.path[1].square[0] == sq("h8"), "castling: the king's path, then the rook's");
    play_animation_leds(&c, 0.0, &r, &g);   CHECK(r == bit("e8") && !g, "castling, 0 s: e8");
    play_animation_leds(&c, 0.51, &r, &g);  CHECK(r == (bit("e8") | bit("f8") | bit("g8")), "0.51 s: the king's path");
    play_animation_leds(&c, 0.99, &r, &g);  CHECK(r == (bit("e8") | bit("f8") | bit("g8")), "0.99 s: still");
    play_animation_leds(&c, 1.01, &r, &g);  CHECK(r == bit("h8"), "1.01 s: the rook's path begins alone");
    play_animation_leds(&c, 1.51, &r, &g);  CHECK(r == (bit("h8") | bit("g8") | bit("f8")), "1.51 s: the rook's path");
    play_animation_leds(&c, 1.99, &r, &g);  CHECK(r == (bit("h8") | bit("g8") | bit("f8")), "1.99 s: still");
    play_animation_leds(&c, 2.01, &r, &g);  CHECK(r == bit("e8"), "2.01 s: the cycle starts again (2 s)");

    /* the player's castling in green; UNDO takes it back: the rook's path first, each backwards */
    before[sq("e1")] = KING; before[sq("a1")] = ROOK;
    PlayAnimation mine = move_animation(before, mv("e1", "c1", 17), false, false);
    play_animation_leds(&mine, 1.6, &r, &g);
    CHECK(g == (bit("a1") | bit("b1") | bit("c1") | bit("d1")) && !r, "the player's castling is green (%llx)", (unsigned long long)g);
    PlayAnimation back = move_animation(before, mv("e1", "c1", 17), false, true);
    play_animation_leds(&back, 0.0, &r, &g);
    CHECK(back.count == 2 && g == bit("d1"), "backwards: from the rook's new square (%llx)", (unsigned long long)g);
    play_animation_leds(&back, 1.0, &r, &g);
    CHECK(g == bit("c1"), "then the king's, from its new square (%llx)", (unsigned long long)g);
}

static void intro(void)
{
    uint64_t r, g;
    int lit = 0;
    for (double t = 0.05; t < PLAY_INTRO_SECONDS; t += 0.05) { play_intro_leds(t, &r, &g); lit += (r | g) != 0; }
    CHECK(lit > 80, "the light show lights something in most frames (%d of 99)", lit);
    play_intro_leds(PLAY_INTRO_SECONDS, &r, &g);
    CHECK(!r && !g, "and is dark after %.0f s", PLAY_INTRO_SECONDS);
    play_intro_leds(4.65, &r, &g);
    CHECK(!r && g == ~0ull, "its flash is green only (never all 128 LEDs)");
}

static void board_check(void)
{
    uint8_t read[64];
    chess_move_list_t legal;
    static chess_state_t s;
    chess_init(&s);
    generate_legal_moves(&s, &legal);

    memcpy(read, start, 64);
    PlayCheck c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_SAME && !c.wrong, "the start position reads the same");

    read[sq("e2")] = EMPTY;
    c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_LIFTED && c.lifted == bit("e2"), "a lifted pawn");

    read[sq("e4")] = PAWN;
    c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_MOVE && legal.moves[c.move].to == sq("e4"), "e2-e4 is a move");

    read[sq("e4")] = EMPTY; read[sq("e5")] = PAWN;
    c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_WRONG && c.wrong == (bit("e2") | bit("e5")), "e2-e5 is wrong (2 squares)");

    memcpy(read, start, 64);
    for (int s2 = 8; s2 < 13; s2++) { read[s2 + 16] = read[s2]; read[s2] = EMPTY; }
    c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_RESTORE, "five pawns moved: restore the board");

    memcpy(read, start, 64);
    for (int s2 = 0; s2 < 64; s2++) if (read[s2]) read[s2] = CHESSBOARD_UNKNOWN;
    c = play_check_board(read, ALL, start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_SAME, "unknown tags agree with any piece");

    memcpy(read, start, 64);
    read[sq("e2")] = EMPTY;
    c = play_check_board(read, ALL & ~bit("e2"), start, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_SAME, "a square without a reader always agrees");

    /* castling half made: the king is on g1, the rook still on h1 */
    static const char *opening[] = { "e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "g8f6" };
    for (int i = 0; i < 6; i++) make_move(&s, uci(opening[i]));
    generate_legal_moves(&s, &legal);
    memcpy(read, s.board, 64);
    read[sq("e1")] = EMPTY; read[sq("g1")] = KING;
    c = play_check_board(read, ALL, s.board, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_LIFTED, "the king moved for castling: half made, not wrong (%d)", c.verdict);
    read[sq("h1")] = EMPTY; read[sq("f1")] = ROOK;
    c = play_check_board(read, ALL, s.board, legal.moves, legal.count);
    CHECK(c.verdict == CHECK_MOVE && legal.moves[c.move].type == 16, "then the rook: castling king side");

    /* a promotion: the pawn itself left on the last rank counts as a queen */
    uint8_t before[64] = { 0 };
    before[sq("e1")] = KING; before[sq("e8")] = KING | 8; before[sq("a7")] = PAWN;
    memcpy(read, before, 64);
    read[sq("a7")] = EMPTY; read[sq("a8")] = PAWN;
    CHECK(play_board_shows(read, ALL, before, mv("a7", "a8", 4)), "a pawn on a8 counts as a queen");
    CHECK(!play_board_shows(read, ALL, before, mv("a7", "a8", 1)), "but not as a knight");
}

/* ---- starting from a set-up position (play_position.c) ------------------------------ */

/* "Ke1 Rh1 Pa2 ke8 ph7": capitals are White */
static void board_from(const char *pieces, uint8_t board[64])
{
    static const char letters[] = "PNBRQK";
    memset(board, 0, 64);
    for (const char *p = pieces; *p; p += p[3] ? 4 : 3)
        board[sq(p + 1)] = (uint8_t)((strchr(letters, toupper((unsigned char)*p)) - letters + 1) | (islower((unsigned char)*p) ? 8 : 0));
}

static void positions(void)
{
    static chess_state_t s;
    char fen[100];
    chess_move_list_t legal;
    chess_init(&s);
    play_position_fen(&s, fen, sizeof fen);
    CHECK(!strcmp(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), "the start position's FEN: %s", fen);
    CHECK(play_position_from_fen(fen, &s) && !memcmp(s.board, start, 64) && s.turn == WHITE && s.castling_rights == 15, "and back");
    generate_legal_moves(&s, &legal);
    CHECK(legal.count == 20, "20 moves from it (%d)", legal.count);

    uint8_t b[64];
    board_from("Ke1 Rh1 Pa2 ke8 ph7", b);
    play_position_state(b, WHITE, &s);
    play_position_fen(&s, fen, sizeof fen);
    CHECK(!strcmp(fen, "4k3/7p/8/8/8/8/P7/4K2R w K - 0 1"), "a king and rook at home may castle: %s", fen);
    CHECK(!play_position_problem(b, WHITE) && !play_position_problem(b, BLACK), "playable with either side to move");
    generate_legal_moves(&s, &legal);
    bool castles = false;
    for (int i = 0; i < legal.count; i++) castles |= legal.moves[i].type == 16;
    CHECK(castles, "castling is among the moves");

    const char *why;
    board_from("Ke1 Re2 ke8", b);
    why = play_position_problem(b, WHITE);
    CHECK(why && strstr(why, "Black's king is in check"), "Black in check with White to move: %s", why ? why : "-");
    CHECK(!play_position_problem(b, BLACK), "with Black to move it is fine");
    board_from("Ke1 Kd1 ke8", b);
    why = play_position_problem(b, WHITE);
    CHECK(why && strstr(why, "two white kings"), "two white kings: %s", why ? why : "-");
    board_from("Ke1 Pa8 ke8", b);
    why = play_position_problem(b, WHITE);
    CHECK(why && strstr(why, "pawn"), "a pawn on the last rank: %s", why ? why : "-");
    board_from("Ke1", b);
    why = play_position_problem(b, WHITE);
    CHECK(why && strstr(why, "black king is missing"), "no black king: %s", why ? why : "-");
    board_from("Kf6 Qg7 kh8", b);
    why = play_position_problem(b, BLACK);
    CHECK(why && strstr(why, "checkmate"), "mate already: %s", why ? why : "-");
    board_from("Ke1 Qc7 ka8", b);
    why = play_position_problem(b, BLACK);
    CHECK(why && strstr(why, "stalemate"), "stalemate already: %s", why ? why : "-");
    CHECK(!play_position_from_fen("8/8/8 w - - 0 1", &s), "a short FEN is refused");
}

#include "play_board.inc"

/* ---- the piece table (piece_tags.c) ------------------------------------------------ */

static void piece_table(void)
{
    CHECK(tags.count == 32, "visual_lab/play/piece_tags.tsv lists 32 tags (%d)", tags.count);
    CHECK(piece_tags_load() == 32 && !piece_tags_problem(), "piece_tags.c reads all of them (%d)", piece_tags_count());
    bool right = true;
    int starts = 0;
    for (int s = 0; s < 64; s++) {
        int t = tags.start[s];
        if (t < 0) { right &= start[s] == EMPTY; continue; }
        starts++;
        right &= tags.is[t] == start[s] && piece_tags_find(tags.uid[t], 7) == start[s];
    }
    CHECK(right && starts == 32, "each tag is the piece that starts on its square (%d squares)", starts);
    uint8_t stranger[7] = { 0x04, 0xEE, 1, 2, 3, 4, 5 };
    CHECK(!piece_tags_find(stranger, 7) && !piece_tags_find(tags.uid[0], 4), "an unknown UID, or one cut short: not in the table");

    /* a broken table names nothing at all */
    static const char *const broken[] = {
        "# a comment\n044350BC460289\t4\twhite rook\ta1\n0423ACB6460289\t7\twhite what\tb1\n",   /* no piece 7 */
        "044350BC46028\t4\twhite rook\ta1\n",                                                    /* half a byte */
        "044350BC460289\t4\twhite rook\ta1\n044350BC460289\t2\twhite knight\tb1\n",             /* listed twice */
        "044350BC460289 4 white rook a1\n",                                                      /* no tabs */
        "# nothing but a comment\n",
    };
    for (size_t i = 0; i < sizeof broken / sizeof *broken; i++) {
        FILE *f = fopen("build/play_test_tags.tsv", "w");
        if (f) { fputs(broken[i], f); fclose(f); }
        setenv("LAB_PIECE_TAGS", "build/play_test_tags.tsv", 1);
        const char *why = piece_tags_load() ? NULL : piece_tags_problem();
        CHECK(why && !piece_tags_find(tags.uid[0], 7), "broken table %zu: nothing named (%s)", i, why ? why : "read!");
    }
    remove("build/play_test_tags.tsv");
    setenv("LAB_PIECE_TAGS", "build/no_such_table.tsv", 1);
    const char *why = piece_tags_load() ? NULL : piece_tags_problem();
    CHECK(why && strstr(why, "cannot be opened"), "a missing table: nothing named (%s)", why ? why : "read!");
    unsetenv("LAB_PIECE_TAGS");
    CHECK(piece_tags_load() == 32, "the real table again");
}

/* ---- naming the pieces (chessboard.c) ---------------------------------------------- */

static void identified_when_online(void)
{
    begin(start);
    cb.hold = true;
    come_online();
    settle(0.5);
    CHECK(cb.held_count == 3 && cb.held[0] == sq("a1") && cb.held[1] == sq("b1") && cb.held[2] == sq("c1"),
          "online: GET_SQUARE for the squares with a tag, three at a time (%d waiting)", cb.held_count);
    CHECK(chessboard()->reading && !cb.calibrations, "reading the tags, nothing bound yet");
    const PlayView *v = play_view();
    play_new_game();
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && !v->can_start && !strcmp(v->detail, "Reading the pieces' tags ..."), "NEW GAME: %s", v->detail);
    release();
    settle(1);
    bool once = true;
    for (int s = 0; s < 64; s++) once &= cb.asks[s] == (start[s] ? 1 : 0);
    CHECK(once && asks() == 32, "every tag asked once, no empty square (%d)", asks());
    bool table = cb.calibrations == 1 && cb.calibrate[0] == CLEAR;
    for (int s = 0; s < 64; s++) table &= cb.calibrate[1 + s] == (start[s] ? tags.is[cb.on[s]] : CHESSBOARD_UNKNOWN);
    CHECK(table, "one CALIBRATE: CLEAR, every tag the table's piece, 7 elsewhere (%d, flags %02X)", cb.calibrations, cb.calibrate[0]);
    CHECK(!memcmp(chessboard()->piece, start, 64) && !chessboard()->reading && !mistaken(), "the board reads the start position");
    CHECK(v->can_start && !strcmp(v->title, "READY") && !v->wrong, "the exact start position: READY (%s)", v->title);
    int before = asks();
    settle(5);
    CHECK(asks() == before && cb.calibrations == 1, "nothing changes, nothing more is asked (%d)", asks() - before);
}

static void identified_later(void)
{
    uint8_t b[64];
    memcpy(b, start, 64);
    b[sq("d1")] = EMPTY;                                  /* the white queen is not on the board yet */
    begin_online(b);
    CHECK(cb.calibrations == 1 && cb.calibrate[1 + sq("d1")] == CHESSBOARD_UNKNOWN, "31 tags bound, d1 left alone");
    const PlayView *v = play_view();
    play_new_game();
    step(0.02);
    CHECK(v->can_start && !strcmp(v->detail, "Not the start position: d1 is empty (start: queen). START plays it as it stands."),
          "the queen missing: %s", v->detail);
    cb.hold = true;
    place("d1", tags.start[sq("d1")]);                    /* its tag is not bound: d1 reads 7 */
    settle(0.2);
    CHECK(cb.held_count == 1 && cb.held[0] == sq("d1"), "the unknown square is asked (%d waiting)", cb.held_count);
    CHECK(!v->can_start && !strcmp(v->detail, "Reading the pieces' tags ..."), "START waits for it: %s", v->detail);
    release();
    settle(0.5);
    bool alone = cb.calibrations == 2 && cb.calibrate[0] == 0;
    for (int s = 0; s < 64; s++) alone &= cb.calibrate[1 + s] == (s == sq("d1") ? QUEEN : CHESSBOARD_UNKNOWN);
    CHECK(alone, "a CALIBRATE for d1 alone: flags 0, d1 the queen, every other square 7");
    CHECK(chessboard()->piece[sq("d1")] == QUEEN && v->can_start && !strcmp(v->title, "READY") && !mistaken(), "READY (%s)", v->title);
}

static void stale_answer(void)
{
    uint8_t b[64];
    memcpy(b, start, 64);
    b[sq("e1")] = b[sq("d8")] = EMPTY;                    /* the white king and the black queen are off the board */
    begin_online(b);
    int king = tags.start[sq("e1")], queen = tags.start[sq("d8")];
    cb.hold = true;
    place("e1", king);
    settle(0.2);
    CHECK(cb.held_count == 1 && cb.held[0] == sq("e1"), "the king put on e1: asked");
    /* the answer (the king's UID) comes, and right after it the news that e1 changed: the
     * king was taken off and the black queen put there. The answer is stale. */
    release();
    lift("e1");
    place("e1", queen);
    settle(0.5);
    CHECK(cb.asks[sq("e1")] == 2, "e1 is asked again (%d)", cb.asks[sq("e1")]);
    CHECK(cb.calibrations == 2 && cb.calibrate[1 + sq("e1")] == (QUEEN | 8) && !cb.bound[king] && cb.bound[queen] == (QUEEN | 8),
          "bound from the fresh answer only: e1 the black queen, the king's tag never (%02X)", cb.calibrate[1 + sq("e1")]);
    CHECK(chessboard()->piece[sq("e1")] == (QUEEN | 8) && !mistaken(), "e1 reads the black queen");
}

static void moved_while_binding(void)
{
    begin(start);
    cb.swap_first[0] = sq("e1");                          /* the king and the queen swapped just before */
    cb.swap_first[1] = sq("d1");                          /* the CALIBRATE is carried out: it binds them wrong */
    come_online();
    settle(1.5);
    CHECK(cb.calibrations == 2 && cb.calibrate[0] == CLEAR, "a piece moved during the binding: every tag read again (%d)", cb.calibrations);
    CHECK(!mistaken() && chessboard()->piece[sq("e1")] == QUEEN && chessboard()->piece[sq("d1")] == KING,
          "nothing mistaken in the end: e1 the queen, d1 the king");
}

static void foreign_tags(void)
{
    begin_online(start);
    const PlayView *v = play_view();
    play_new_game();
    step(0.02);
    place("e4", foreign_tag());
    settle(0.5);
    CHECK(cb.asks[sq("e4")] == 1 && cb.calibrations == 1 && chessboard()->foreign == bit("e4"), "a tag not in the table on e4: asked once, nothing bound");
    CHECK(!v->can_start && !strcmp(v->detail, "e4: a tag that is not in the piece table. Take that piece off the board.") && v->wrong == bit("e4"),
          "the CRT: %s", v->detail);
    settle(6);
    CHECK(cb.asks[sq("e4")] == 1, "not asked again and again (%d)", cb.asks[sq("e4")]);
    place("f5", foreign_tag());
    settle(0.5);
    CHECK(!v->can_start && strstr(v->detail, "e4 f5: tags that are not in the piece table") && v->wrong == (bit("e4") | bit("f5")), "two: %s", v->detail);
    lift("e4");
    lift("f5");
    settle(0.2);
    CHECK(v->can_start && !strcmp(v->title, "READY") && !chessboard()->foreign, "taken off: READY again (%s)", v->title);
}

/* The user's case: the king and the queen swapped on e1 and d1, on a chessboard that
 * had not seen the pieces before. They are read as they really are. */
static void king_and_queen_swapped(void)
{
    begin(start);
    int king = cb.on[sq("e1")];
    put(sq("e1"), cb.on[sq("d1")]);
    put(sq("d1"), king);
    come_online();
    settle(1);
    CHECK(chessboard()->piece[sq("e1")] == QUEEN && chessboard()->piece[sq("d1")] == KING && !mistaken(), "e1 reads the queen, d1 the king");
    const PlayView *v = play_view();
    play_new_game();
    play_set_options((PlayOptions){ WHITE, 0, 5, 0, 0 });
    step(0.02);
    CHECK(v->can_start && !strcmp(v->title, "YOUR POSITION"), "START offers it as a position of its own (%s)", v->title);
    CHECK(!strcmp(v->detail, "Not the start position: d1 holds the king (start: queen), e1 the queen (start: king). START plays it as it stands."),
          "the CRT names both squares: %s", v->detail);
    CHECK(v->wrong == (bit("d1") | bit("e1")), "and marks them");
    int d2 = lift("d2"), e2 = lift("e2");
    settle(0.1);
    CHECK(v->can_start && !strcmp(v->detail, "Not the start position: d1 e1 d2 e2 differ (marked). START plays it as it stands."),
          "four squares do not fit in words: the squares only: %s", v->detail);
    place("d2", d2);
    place("e2", e2);
    settle(0.1);
    play_start(now);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && v->board[sq("e1")] == QUEEN && v->board[sq("d1")] == KING, "the game begins with them as they stand");
    move_on_board("e2", "e4");
    press_go();
    unsigned id; char moves[4096]; int ms;
    CHECK(play_search_wanted(&id, moves, sizeof moves, &ms) && !strcmp(moves, "fen rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBKQBNR w kq - 0 1 moves e2e4"),
          "the bot sees the same: %s", moves);
}

static void read_tags_again(void)
{
    begin_online(start);
    const PlayView *v = play_view();
    play_new_game();
    step(0.02);
    play_read_tags();
    step(0.02);
    CHECK(!v->can_start && !strcmp(v->detail, "Reading the pieces' tags ..."), "READ TAGS: %s", v->detail);
    settle(1);
    bool twice = true;
    for (int s = 0; s < 64; s++) twice &= cb.asks[s] == (start[s] ? 2 : 0);
    CHECK(twice && cb.calibrations == 2 && cb.calibrate[0] == CLEAR, "every tag asked and bound again (%d asks)", asks());
    CHECK(v->can_start && !strcmp(v->title, "READY") && !mistaken(), "READY (%s)", v->title);
}

static void chessboard_restarts(void)
{
    begin_online(start);
    const PlayView *v = play_view();
    play_new_game();
    play_set_options((PlayOptions){ WHITE, 0, 5, 0, 0 });
    step(0.02);
    play_start(now);
    step(0.02);
    move_on_board("e2", "e4");
    press_go();
    unsigned id; char moves[4096]; int ms;
    play_search_wanted(&id, moves, sizeof moves, &ms);
    play_search_done(id, "e7e5");
    move_on_board("e7", "e5");
    CHECK(v->phase == PLAY_YOUR_TURN, "a game under way");
    memset(cb.bound, 0, sizeof cb.bound);                 /* the chessboard restarts: no tag bound */
    line("@CB 80 82000000FFFF00000000FFFFFFFFFFFF");
    step(0.02);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && !v->alert, "unknown tags do not upset the game (%s)", v->title);
    settle(1);
    CHECK(cb.calibrations == 2 && cb.calibrate[0] == CLEAR && !chessboard()->reading && !mistaken(), "every tag read and bound again (%d)", cb.calibrations);
    CHECK(chessboard()->piece[sq("e4")] == PAWN && chessboard()->piece[sq("e5")] == (PAWN | 8) && v->phase == PLAY_YOUR_TURN && !v->alert,
          "the game goes on");
}

static void without_table(void)
{
    setenv("LAB_PIECE_TAGS", "build/no_such_table.tsv", 1);
    begin_online(start);
    const PlayView *v = play_view();
    play_new_game();
    step(0.02);
    CHECK(!v->can_start && !strcmp(v->title, "NO PIECE TABLE"), "no piece table: %s: %s", v->title, v->detail);
    bool none = cb.calibrations == 1 && cb.calibrate[0] == CLEAR;
    for (int s = 0; s < 64; s++) none &= cb.calibrate[1 + s] == CHESSBOARD_UNKNOWN;
    uint64_t occupied = 0;
    for (int s = 0; s < 64; s++) if (start[s]) occupied |= 1ull << s;
    CHECK(none && chessboard()->foreign == occupied, "every binding cleared, every tag unknown: never taught from the position");
    unsetenv("LAB_PIECE_TAGS");
}

/* ---- whole games -------------------------------------------------------------------- */

static void game_as_white(void)
{
    begin_online(start);
    const PlayView *v = play_view();
    CHECK(v->phase == PLAY_IDLE && v->chessboard_online, "idle, the chessboard online");

    play_new_game();
    play_set_options((PlayOptions){ WHITE, 30, 10, 0, 0 });
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && v->can_start, "setup: the start position is ready");
    play_start(now);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->seg, "30.00"), "your turn, the digits show 30.00 (%s)", v->seg);

    step(61);
    CHECK(!strcmp(v->seg, "28.59"), "a minute later 28.59 (%s)", v->seg);

    int pawn = lift("e2");
    step(0.02);
    CHECK(v->red == bit("e2") && v->lamps == 0, "a lifted piece: its square red, no GO lamp");
    place("e5", pawn);
    step(0.02);
    CHECK(v->alert && !strcmp(v->title, "ILLEGAL MOVE") && v->lamps == 0, "e2-e5: illegal, flashing (%s)", v->title);
    CHECK(strstr(v->detail, "e2-e5") != NULL, "the CRT names it: %s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_YOUR_TURN, "GO does nothing for an illegal move");

    lift("e5");
    place("e4", pawn);
    step(0.02);
    CHECK(v->lamps == 0x02 && v->green == bit("e2") && !v->red, "e2-e4: green path starts at e2, GO lamp on (%llx)", (unsigned long long)v->green);
    step(0.26);
    CHECK(v->green == (bit("e2") | bit("e3")), "a quarter second later e3 too");
    step(0.25);
    CHECK(v->green == (bit("e2") | bit("e3") | bit("e4")), "at half a second the whole path");
    lift("e4");
    step(0.02);
    place("e4", pawn);
    step(0.02);
    CHECK(v->green == bit("e2"), "lifted and put down again: the path starts again at e2 (%llx)", (unsigned long long)v->green);
    press_go();
    CHECK(v->phase == PLAY_BOT_THINKING && !v->red && !v->green, "GO: the bot thinks, LEDs off");
    CHECK(!strcmp(v->seg, "10.00"), "the digits count from 10.00 (%s)", v->seg);
    step(2.5);
    CHECK(!strcmp(v->seg, " 7.49") || !strcmp(v->seg, " 7.50"), "2.5 s later about 7.50 (%s)", v->seg);

    unsigned id; char moves[4096]; int ms;
    CHECK(play_search_wanted(&id, moves, sizeof moves, &ms) && !strcmp(moves, "e2e4") && ms == 10000, "the search: e2e4, 10 s");
    play_search_done(id, "g8f6");
    step(0.02);
    CHECK(v->phase == PLAY_BOT_MOVE && v->red == bit("g8"), "the bot's knight: red path from g8 (%llx)", (unsigned long long)v->red);
    CHECK(!play_search_wanted(&id, moves, sizeof moves, &ms), "no search wanted any more");
    double clock_before = v->clock;
    step(5);
    CHECK(v->clock == clock_before, "the player's clock waits while the bot's move is made");
    CHECK(v->red & bit("g8"), "the red path is still shown");

    move_on_board("g8", "f6");
    CHECK(v->phase == PLAY_YOUR_TURN && !v->red, "the bot's move made: your turn again");

    /* UNDO: the bot's knight goes back (red), then your pawn (green) */
    play_undo(now);
    step(0.02);
    CHECK(v->phase == PLAY_PUT_BACK && v->red == bit("f6"), "undo: red from f6 first (%llx)", (unsigned long long)v->red);
    move_on_board("f6", "g8");
    CHECK(v->phase == PLAY_PUT_BACK, "still one move to put back");
    move_on_board("e4", "e2");
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->moves, ""), "both back: your turn at the start (%s)", v->moves);

    /* several pieces knocked over */
    int a = lift("a2"), b = lift("b2");
    lift("c2");
    place("a3", a);
    place("b4", b);
    step(0.02);
    CHECK(!strcmp(v->title, "RESTORE THE BOARD") && v->alert, "restore the board (%s)", v->title);
    CHECK(!mistaken(), "no piece mistaken all game");
}

static void game_as_black_and_time(void)
{
    begin_online(start);
    const PlayView *v = play_view();
    play_new_game();
    play_set_options((PlayOptions){ BLACK, 1, 3, 0, 0 });
    step(0.02);
    unsigned games = speaker_requests(SPEAKER_NEW_GAME), time_up = speaker_requests(SPEAKER_TIME_UP);
    play_start(now);
    step(0.02);
    CHECK(speaker_requests(SPEAKER_NEW_GAME) == games + 1, "a new game: its beep");
    CHECK(v->phase == PLAY_BOT_THINKING, "as Black the bot moves first");
    CHECK(!v->can_undo, "nothing of yours to undo yet");
    unsigned id; char moves[4096]; int ms;
    CHECK(play_search_wanted(&id, moves, sizeof moves, &ms) && moves[0] == 0 && ms == 3000, "search from the start, 3 s");
    play_search_done(id, "e1g1");
    CHECK(v->phase == PLAY_BOT_THINKING, "an illegal engine move is refused");
    play_search_done(id, "d2d4");
    move_on_board("d2", "d4");
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->seg, " 1.00"), "your 1-minute clock (%s)", v->seg);
    step(61);
    CHECK(v->phase == PLAY_OVER && !strcmp(v->title, "TIME IS UP"), "out of time (%s)", v->title);
    step(1);
    CHECK(speaker_requests(SPEAKER_TIME_UP) == time_up + 1 && speaker_requests(SPEAKER_NEW_GAME) == games + 1, "time up: its tune, once");
}

static void game_from_position(void)
{
    uint8_t b[64];
    board_from("Ke1 Rh1 Pa2 ke8 ph7", b);
    begin_online(b);
    const PlayView *v = play_view();
    play_new_game();
    play_set_options((PlayOptions){ WHITE, 0, 5, 0, 0 });
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && v->can_start && !strcmp(v->title, "YOUR POSITION"), "another position: START plays it (%s)", v->title);
    CHECK(!strncmp(v->detail, "START plays the position on the board", 37), "far from the start: %s", v->detail);
    CHECK(!memcmp(v->board, b, 64), "the diagram shows what the board reads");
    play_start(now);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN, "you move first");
    move_on_board("a2", "a3");
    press_go();
    unsigned id; char moves[4096]; int ms;
    CHECK(play_search_wanted(&id, moves, sizeof moves, &ms) && !strcmp(moves, "fen 4k3/7p/8/8/8/8/P7/4K2R w K - 0 1 moves a2a3"),
          "the search begins at the position: %s", moves);
    play_search_done(id, "h7h6");
    move_on_board("h7", "h6");
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->moves, "1. a3 h6"), "your turn again (%s)", v->moves);
    play_undo(now);
    move_on_board("h6", "h7");
    move_on_board("a3", "a2");
    CHECK(v->phase == PLAY_YOUR_TURN && !v->moves[0] && !memcmp(v->board, b, 64), "UNDO goes back to the position, not the start");

    /* one that cannot be played, and one with a tag that is not in the table */
    play_new_game();
    board_from("Ke1 Re2 ke8", b);
    arrange(b);
    settle(0.5);
    CHECK(!v->can_start && !strcmp(v->title, "SET UP THE BOARD") && strstr(v->detail, "in check"), "Black in check, White to move: %s", v->detail);
    lift("e2");
    place("e2", foreign_tag());
    settle(0.5);
    CHECK(!v->can_start && strstr(v->detail, "e2: a tag that is not in the piece table") && v->wrong == bit("e2"), "a foreign tag: %s", v->detail);

    /* as Black: Black moves first, and the moves count from "1..." */
    board_from("Ke1 ke8 ph7", b);
    arrange(b);
    settle(0.5);
    play_set_options((PlayOptions){ BLACK, 0, 5, 0, 0 });
    step(0.02);
    play_start(now);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN, "as Black from a position: you move first");
    move_on_board("h7", "h6");
    press_go();
    CHECK(play_search_wanted(&id, moves, sizeof moves, &ms) && !strcmp(moves, "fen 4k3/7p/8/8/8/8/8/4K3 b - - 0 1 moves h7h6"),
          "Black to move in the FEN: %s", moves);
    play_search_done(id, "e1d2");
    move_on_board("e1", "d2");
    CHECK(!strcmp(v->moves, "1... h6 2. Kd2"), "numbered from 1... (%s)", v->moves);
    CHECK(!mistaken(), "no piece mistaken");
}

/* ---- the talk: the visitor's game (game.md 2.4-2.8, 4.1) ------------------------- */

static unsigned wanted_id(void) { unsigned id = 0; char m[4096]; int ms; return play_search_wanted(&id, m, sizeof m, &ms) ? id : 0; }
static void player_move(const char *from, const char *to) { move_on_board(from, to); press_go(); }
static void bot_reply(const char *uci_text)
{
    char from[3] = { uci_text[0], uci_text[1], 0 }, to[3] = { uci_text[2], uci_text[3], 0 };
    play_search_done(wanted_id(), uci_text);
    step(0.02);
    move_on_board(from, to);
}
/* A fresh program as the talk starts it: the board online with `position`, the visitor's
 * flow on, set-up entered quietly; then a second passes, so GO is live. */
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

static void visitor_flow(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    play_setup_quiet();                                    /* set-up begins (again): GO waits a second */
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && v->can_start && play_local()->go_does == PLAY_GO_NOTHING && !v->lamps,
          "set-up on the start position: GO waits a second, its lamp off (%d)", play_local()->go_does);
    CHECK(!strcmp(v->title, "PRESS GO") && !strcmp(v->detail, "The pieces are set. Press GO (the right-hand button) to start. You play White."),
          "a visitor's words, GO named: %s / %s", v->title, v->detail);
    press_go();
    CHECK(v->phase == PLAY_SETUP, "a GO in the first second does nothing");
    step(1.0);
    CHECK(play_local()->go_does == PLAY_GO_START && v->lamps == 0x02, "then GO starts, and its lamp is lit");
    int id_before = v->game_id;
    unsigned beeps = speaker_requests(SPEAKER_NEW_GAME);
    press_go();
    CHECK(v->phase == PLAY_YOUR_TURN && v->game_id == id_before + 1 && !strcmp(v->title, "YOUR MOVE"), "GO started a game (%s, id %d)", v->title, v->game_id);
    CHECK(speaker_requests(SPEAKER_NEW_GAME) == beeps + 1, "the visitor's GO: the new game's tune, once (%u)", speaker_requests(SPEAKER_NEW_GAME) - beeps);
    CHECK(!strcmp(v->detail, "Lift a piece and put it down on its new square. Then press GO."), "your move: %s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_YOUR_TURN, "GO without a move does nothing");
    move_on_board("e2", "e4");
    CHECK(!strcmp(v->title, "PRESS GO") && !strcmp(v->detail, "Press GO to play e2-e4. Or put the piece back and move another.") && v->lamps == 0x02,
          "a legal move waits for GO: %s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_BOT_THINKING && !v->lamps, "GO played it: the bot thinks, the lamp is off");
    unsigned first = wanted_id();
    play_search_failed(first, "The bot did not answer in time.");
    step(0.02);
    CHECK(!strcmp(v->title, "THE BOT IS STUCK") && !strcmp(v->detail, "The bot did not answer in time. Press GO to try again.") &&
          play_local()->go_does == PLAY_GO_RETRY && v->lamps == 0x02, "a failed search: GO tries again (%s)", v->detail);
    press_go();
    CHECK(wanted_id() == first + 1 && !v->alert, "GO: a new search (%u after %u)", wanted_id(), first);
    bot_reply("e7e5");
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->moves, "1. e4 e5"), "the game goes on (%s)", v->moves);

    /* the visitor walks away; the next one sets the pieces up again */
    arrange(start);
    step(0.02);
    CHECK(play_local()->go_does == PLAY_GO_SETUP && !strcmp(v->title, "NEW GAME?") && v->lamps == 0x02,
          "the start position during a game: GO would end it (%s)", v->title);
    CHECK(play_in_progress(), "the game is still in progress");
    press_go();
    CHECK(v->phase == PLAY_SETUP && !play_in_progress(), "GO: back to set-up");
    step(1.1);
    press_go();
    CHECK(v->phase == PLAY_YOUR_TURN && !v->moves[0] && v->game_id == id_before + 2, "GO again: a new game (id %d)", v->game_id);
    step(301);
    CHECK(v->phase == PLAY_OVER && !strcmp(v->title, "TIME IS UP") && !strcmp(v->detail, "The bot wins on time. Press GO for a new game.") &&
          v->result == PLAY_RESULT_BOT && play_local()->go_does == PLAY_GO_SETUP, "time is up: GO goes to set-up (%s)", v->detail);
    press_go();
    CHECK(v->phase == PLAY_SETUP, "GO after the game: set-up");

    /* the bot's first move is made from the start position: GO must not end that game */
    v = talk_begin(start, (PlayOptions){ BLACK, 0, 3, 0, 0 });
    press_go();
    CHECK(v->phase == PLAY_BOT_THINKING, "as Black: GO starts, the bot moves first");
    play_search_done(wanted_id(), "d2d4");
    step(0.02);
    CHECK(v->phase == PLAY_BOT_MOVE && play_local()->go_does == PLAY_GO_NOTHING && !strcmp(v->title, "MAKE THE BOT'S MOVE"),
          "its move waits on the start position: GO does nothing (%s)", v->title);
    CHECK(!strcmp(v->detail, "The bot plays d2-d4. Move its piece for it: follow the red lights."), "%s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_BOT_MOVE, "and did nothing");

    /* R17: a swapped king and queen is no new game; the visitor reads why */
    v = talk_begin(start, (PlayOptions){ WHITE, 0, 3, 0, 0 });
    int king = cb.on[sq("e1")];
    put(sq("e1"), cb.on[sq("d1")]);
    put(sq("d1"), king);
    settle(1.1);
    CHECK(chessboard()->piece[sq("e1")] == QUEEN && chessboard()->piece[sq("d1")] == KING && !mistaken(), "e1 reads the queen, d1 the king");
    CHECK(!strcmp(v->title, "SET UP THE PIECES") && play_local()->go_does == PLAY_GO_NOTHING && !v->lamps && v->wrong == (bit("d1") | bit("e1")) &&
          !v->can_start && v->eval_source == PLAY_EVAL_NONE, "swapped: GO starts nothing, nothing offers to start it (%s)", v->title);
    CHECK(!strcmp(v->detail, "Not the start position: d1 holds the king (start: queen), e1 the queen (start: king). "
                             "Set up the start position, then press GO."), "and says why: %s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_SETUP, "GO left it in set-up");
    play_start(now);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && v->board[sq("d1")] == KING, "the presenter's START still plays it as it stands (R17: a custom position)");
    player_move("e2", "e4");
    CHECK(v->last_from == sq("e2") && v->last_to == sq("e4"), "e2-e4 is the last move");
    play_new_game();
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && v->last_from < 0 && v->last_to < 0, "a visitor's set-up shows no last move of an earlier game");
    move_on_board("e4", "e2");
    king = cb.on[sq("d1")];
    put(sq("d1"), cb.on[sq("e1")]);
    put(sq("e1"), king);
    settle(1.1);
    CHECK(!strcmp(v->title, "PRESS GO") && play_local()->go_does == PLAY_GO_START, "put right: GO starts (%s)", v->title);
    /* a tag that is not in the table is refused, in a visitor's words */
    place("e4", foreign_tag());
    settle(0.5);
    CHECK(!v->can_start && !strcmp(v->title, "SET UP THE PIECES") && v->wrong == bit("e4") && play_local()->go_does == PLAY_GO_NOTHING,
          "a foreign tag on e4: no game (%s)", v->title);
    CHECK(!strcmp(v->detail, "e4: a tag that is not in the piece table. Take that piece off the board."), "%s", v->detail);
    lift("e4");
    settle(0.5);
    CHECK(play_local()->go_does == PLAY_GO_START, "taken off: GO starts again");

    /* a position far from the start: GO plays it as it stands (OPEN.md 47) */
    uint8_t b[64];
    board_from("Ke1 Rh1 Pa2 ke8 ph7", b);
    arrange(b);
    settle(0.5);
    CHECK(!strcmp(v->title, "PRESS GO") && !strcmp(v->detail, "GO starts from this position with you (White) to move. "
          "For a new game, set up the start position.") && play_local()->go_does == PLAY_GO_START, "a position of its own: %s", v->detail);
    press_go();
    CHECK(v->phase == PLAY_YOUR_TURN && !memcmp(v->board, b, 64), "GO started it");

    /* without the visitor's flow GO only confirms a move, and every word is today's */
    begin_online(start);
    play_new_game();
    step(2);
    press_go();
    CHECK(play_view()->phase == PLAY_SETUP && !play_view()->lamps &&
          !strcmp(play_view()->title, "READY") && !strcmp(play_view()->detail, "Choose the options, then press START."),
          "the old play mode: GO does not start; READY as before");
    CHECK(!play_view()->bot_name[0] && !play_view()->eval_source && !play_view()->game_id && !play_view()->move_count,
          "and the player view's numbers stay zero, as --play has always sent them");
}

static void eval_and_numbers(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 0, 3, 0, 0 });
    CHECK(v->eval_source == PLAY_EVAL_STATIC && v->eval_cp == 0 && v->move_count == 0 && v->side_to_move == PLAY_WHITE,
          "set-up on the start position: static, level (%d, %d)", v->eval_source, v->eval_cp);
    CHECK(!v->bot_name[0] && !strcmp(v->bot_function, "pc_tb_killer_TT_ID_PV_SEE") && !v->bot_depth && !v->bot_line[0],
          "the bot: its C function only (no short name '%s'): %s, no search yet", v->bot_name, v->bot_function);
    press_go();
    player_move("e2", "e4");
    static chess_state_t s;
    play_position_from_fen("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1", &s);
    CHECK(v->eval_source == PLAY_EVAL_STATIC && v->eval_cp == piece_table_eval(&s) && v->eval_cp != 0,
          "after e4, no search yet: the static evaluation of the same position (%d)", v->eval_cp);
    CHECK(v->side_to_move == PLAY_BLACK && v->move_count == 1 && !v->in_check, "Black to move, one ply");
    unsigned id = wanted_id();
    PlayBotReport r = { .depth = 5, .working_depth = 6, .max_depth = 10, .score_cp = -31, .pv_length = 3, .nodes = 18249,
                        .seconds = 0.044, .tt_hits = 342 };
    snprintf(r.pv_san[0], 20, "e5"); snprintf(r.pv_san[1], 20, "Nf3"); snprintf(r.pv_san[2], 20, "Nc6");
    play_search_progress(id + 7, &r);
    step(0.02);
    CHECK(v->eval_source == PLAY_EVAL_STATIC && v->bot_depth == 0, "a report for another search is ignored");
    play_search_progress(id, &r);
    step(0.02);
    CHECK(v->eval_source == PLAY_EVAL_SEARCH && v->eval_cp == -31 && v->eval_depth == 5, "the search's score, depth 5 (%d d%d)", v->eval_cp, v->eval_depth);
    CHECK(v->bot_depth == 5 && v->bot_working == 6 && v->bot_depth_cap == 10 && v->bot_nodes == 18249 && v->bot_tt_hits == 342 && v->bot_nps == 0,
          "its numbers; no speed under 0.05 s (%.0f)", v->bot_nps);
    CHECK(!strcmp(v->bot_line, "e5 Nf3 Nc6"), "its line: %s", v->bot_line);
    r.nodes = 500000; r.seconds = 0.5;
    /* the search tree travels in the view only while the bot thinks (lane game-view) */
    CHECK(v->tree.depth == 0 && v->tree.count == 0, "no tree before the search sends one");
    r.tree.depth = 6; r.tree.completed = 5; r.tree.count = 2; r.tree.searching = 1; r.tree.positions = 40000;
    snprintf(r.tree.move[0].san, sizeof r.tree.move[0].san, "e5"); r.tree.move[0].state = PLAY_TREE_DONE; r.tree.move[0].flags = PLAY_TREE_BEST;
    r.tree.move[0].replies = 31; r.tree.move[0].searched = 31; r.tree.move[0].positions = 30000;
    snprintf(r.tree.move[1].san, sizeof r.tree.move[1].san, "c5"); r.tree.move[1].state = PLAY_TREE_SEARCHING;
    r.tree.move[1].replies = 31; r.tree.move[1].searched = 2; r.tree.move[1].best_reply = -1; r.tree.move[1].positions = 10000;
    play_search_progress(id, &r);
    step(1.0);
    CHECK(v->bot_nodes == 500000 && fabs(v->bot_nps - 1e6) < 1, "the running count and its speed (%.0f /s)", v->bot_nps);
    CHECK(v->tree.depth == 6 && v->tree.count == 2 && v->tree.searching == 1 && !strcmp(v->tree.move[0].san, "e5") &&
          v->tree.move[1].state == PLAY_TREE_SEARCHING, "while it thinks the view carries its search tree (depth %d, %d moves)", v->tree.depth, v->tree.count);
    CHECK(v->bot_total == 0, "no time in the game before its first move (%.2f)", v->bot_total);
    bot_reply("e7e5");
    CHECK(v->tree.depth == 0 && v->tree.count == 0, "its move made: no tree travels");
    CHECK(v->bot_total > 1.0 && v->bot_total == v->bot_used, "its time in the game: its first move's %.2f s", v->bot_total);
    CHECK(v->phase == PLAY_YOUR_TURN && v->eval_source == PLAY_EVAL_SEARCH && v->eval_cp == -31, "the score stands until your next move");
    CHECK(v->bot_working == 0 && v->bot_depth == 5 && v->bot_used > 1.0 && v->bot_used < 1.2 && play_local()->last_by_bot,
          "the last search's numbers stay (used %.2f s)", v->bot_used);
    player_move("d1", "h5");
    CHECK(v->eval_source == PLAY_EVAL_STATIC && v->bot_depth == 0, "your move: static again until the new search reports");
    r.depth = 7; r.score_cp = 31997; r.pv_length = 1;
    play_search_progress(wanted_id(), &r);
    step(0.02);
    CHECK(v->eval_cp == 31997 && v->eval_source == PLAY_EVAL_SEARCH, "a mate score passes unchanged (%d)", v->eval_cp);
    bot_reply("b8c6");
    player_move("f1", "c4");
    bot_reply("g8f6");
    play_undo(now);
    step(0.02);
    CHECK(v->bot_depth == 0 && !v->bot_line[0] && v->bot_used == 0, "UNDO clears the bot's numbers");
    CHECK(v->bot_total > 1.0, "UNDO keeps its time in the game (it did think it): %.2f s", v->bot_total);
    move_on_board("f6", "g8");
    move_on_board("c4", "f1");
    CHECK(v->phase == PLAY_YOUR_TURN && v->eval_source == PLAY_EVAL_STATIC, "after UNDO the old score no longer counts");
    player_move("f1", "c4");
    bot_reply("g8f6");
    unsigned wins = speaker_requests(SPEAKER_WIN), losses = speaker_requests(SPEAKER_LOSS);
    player_move("h5", "f7");
    CHECK(speaker_requests(SPEAKER_WIN) == wins + 1 && speaker_requests(SPEAKER_LOSS) == losses, "mate by the visitor: the win's tune");
    CHECK(v->phase == PLAY_OVER && !strcmp(v->title, "YOU WIN") && v->result == PLAY_RESULT_PLAYER && v->in_check && v->side_to_move == PLAY_BLACK,
          "Qxf7 mate: you win, Black in check (%s)", v->title);
    CHECK(v->taken[PLAY_WHITE][0] == (PAWN | 8) && !v->taken[PLAY_WHITE][1] && !v->taken[PLAY_BLACK][0] && v->move_count == 7,
          "White took a pawn; 7 plies (%d)", v->move_count);

    /* a bot of the list, and one out of range */
    play_set_options((PlayOptions){ WHITE, 0, 3, 2, 0 });
    CHECK(!strcmp(play_bot_function(), "pc_tb_MVV_LVA_q_TT_ID_PV"), "bot 2: %s", play_bot_function());
    CHECK(play_bot_depth() == PLAY_DEPTH_MAX, "an iterative-deepening bot's default depth limit: %d", play_bot_depth());
    play_set_options((PlayOptions){ WHITE, 0, 3, 9, 0 });
    CHECK(!strcmp(play_bot_function(), "pc_tb_killer_TT_ID_PV_SEE") && play_bot_index("bot_v1") == 7 && PLAY_BOT_COUNT == 8,
          "out of range: the default; all eight bots are offered, bot_v1 last");
    /* lane bots-depth: a fixed-depth bot has no time limit, so nothing caps its depth: depth 9 at 3 s is 9 */
    play_set_options((PlayOptions){ WHITE, 0, 3, 7, 9 });
    CHECK(!strcmp(play_bot_function(), "bot_v1") && play_bot_depth() == 9, "bot_v1 at 3 s: depth 9 asked, 9 given, no cap (%d)", play_bot_depth());
    play_set_options((PlayOptions){ WHITE, 0, 3, 7, 40 });
    CHECK(play_bot_depth() == PLAY_DEPTH_MAX, "...up to 16 for every bot (%d)", play_bot_depth());
    play_set_options((PlayOptions){ WHITE, 0, 3, 7, 2 });
    CHECK(play_bot_depth() == 2 && play_bot_elo(7, 2, 3) < play_bot_elo(7, 5, 3) && play_bot_elo(0, 10, 99) > play_bot_elo(7, 5, 99),
          "a shallower limit is kept, and estimated weaker (%d < %d)", play_bot_elo(7, 2, 3), play_bot_elo(7, 5, 3));
    CHECK(play_bot_elo(0, 16, 1) >= play_bot_elo(0, 16, 99) - 100 && play_bot_elo(0, 16, 1) <= play_bot_elo(0, 16, 99),
          "the time moves the estimate a little only (%d at 1 s, %d at 99 s)", play_bot_elo(0, 16, 1), play_bot_elo(0, 16, 99));

    /* the move list keeps its newest end, cut at a move number */
    static char all[8192], tail[1600];
    size_t n = 0;
    for (int move = 1; move <= 150; move++) n += (size_t)snprintf(all + n, sizeof all - n, "%s%d. Nf3 Nf6", move > 1 ? " " : "", move);
    play_moves_tail(all, tail, sizeof tail);
    size_t got = strlen(tail);
    CHECK(got > 1500 && got < sizeof tail && !strcmp(tail + got - 12, "150. Nf3 Nf6") && isdigit((unsigned char)tail[0]) && strlen(all) > sizeof tail,
          "300 plies: the newest end, from a move number (%.12s ... %zu bytes)", tail, got);
    play_moves_tail("1. e4 e5", tail, sizeof tail);
    CHECK(!strcmp(tail, "1. e4 e5"), "a short list whole");
}

static void clock_holds(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 5, 3, 0, 0 });
    press_go();
    step(10);
    CHECK(fabs(v->clock - 290) < 0.1 && v->held == PLAY_HELD_NO && play_local()->resumed_for < 0, "the clock runs (%.1f)", v->clock);
    play_pause(now);
    step(30);
    CHECK(fabs(v->clock - 290) < 0.1 && v->held == PLAY_HELD_TAKEOVER, "the second CRT is taken: it waits (%.1f)", v->clock);
    play_borrow_input_board(true, now);
    play_resume(now);
    step(5);
    CHECK(fabs(v->clock - 290) < 0.1 && v->held == PLAY_HELD_INPUT_SLIDE && play_local()->resumed_for < 0, "still held by the input board");
    CHECK(!strcmp(v->title, "ONE MOMENT") && !strcmp(v->detail, "The presenter is using the input board. GO works again after this slide."),
          "the view says why: %s / %s", v->title, v->detail);
    play_borrow_input_board(false, now);
    step(1);
    CHECK(fabs(v->clock - 289) < 0.1 && v->held == PLAY_HELD_NO && fabs(play_local()->resumed_for - 1) < 0.05,
          "it runs again; the mark is 1 s old (%.2f)", play_local()->resumed_for);
    step(PLAY_RESUMED_SECONDS);
    CHECK(play_local()->resumed_for < 0, "the mark ends after %.0f s", PLAY_RESUMED_SECONDS);
    /* held across the bot's move: your clock starts only when the hold ends */
    player_move("e2", "e4");
    play_pause(now);
    bot_reply("e7e5");
    double left = v->clock;
    step(20);
    CHECK(v->phase == PLAY_YOUR_TURN && v->clock == left, "your turn came while held: the clock waits");
    play_resume(now);
    step(2);
    CHECK(fabs(v->clock - (left - 2)) < 0.1, "and runs from the resume (%.1f of %.1f)", v->clock, left);
    /* no game: no hold shown, no mark */
    play_new_game();
    play_pause(now);
    step(0.1);
    CHECK(v->held == PLAY_HELD_NO, "set-up under a take-over: no game is held");
    play_resume(now);
    step(0.1);
    CHECK(play_local()->resumed_for < 0, "no GAME RESUMED mark in set-up");
}

static void lent_board(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 30, 3, 0, 0 });
    line("@HELLO ece453-ctl 2 F1 42");                     /* the dial's number: 42 */
    step(0.02);
    press_go();
    step(0.1);
    CHECK(v->phase == PLAY_YOUR_TURN && !strcmp(v->seg, "30.00"), "the game owns the digits (%s)", v->seg);

    sent.text[0] = 0;
    sent.on = true;
    play_borrow_input_board(true, now);
    step(0.02);
    CHECK(count_sent("V 42\n") == 1 && count_sent("LAMP 0\n") == 1 && !count_sent("SEG"), "lent: V <the dial's number> and the lamps, no SEG (%s)", sent.text);
    sent.text[0] = 0;
    line("@BTN 900 S400 1");
    step(0.02);
    CHECK(count_sent("LAMP 1\n") == 1, "SW400 held: its lamp (%s)", sent.text);
    line("@BTN 950 S900 1");
    step(0.02);
    CHECK(count_sent("LAMP 3\n") == 1 && v->phase == PLAY_YOUR_TURN, "SW900 too: both lamps, and no GO for the game");
    line("@BTN 960 S400 0");
    line("@BTN 970 S900 0");
    line("@BTN 980 DIAL 1");
    step(0.02);
    CHECK(count_sent("LAMP 4\n") == 1, "the dial's push: D510 (%s)", sent.text);
    line("@BTN 990 DIAL 0");
    line("@DET 1000 +1 43");
    move_on_board("e2", "e4");                             /* a move made meanwhile waits for GO */
    press_go();
    step(3);
    CHECK(!count_sent("V ") && !count_sent("SEG") && v->phase == PLAY_YOUR_TURN && !v->lamps && play_local()->go_does == PLAY_GO_NOTHING,
          "the dial counts by itself: no more V, no SEG; GO ignored, its lamp off");
    CHECK(fabs(v->clock - 1800) < 0.2, "your clock waited (%.1f)", v->clock);

    sent.text[0] = 0;
    play_borrow_input_board(false, now);
    step(0.02);
    CHECK(count_sent("SEG 30.00\n") == 1 && count_sent("LAMP 2\n") == 1, "given back: the game's digits and its GO lamp at once (%s)", sent.text);
    sent.on = false;
    press_go();
    CHECK(v->phase == PLAY_BOT_THINKING, "one GO plays the move that waited (the lent presses are gone)");
}

/* ---- the visitor's set-up with the input board alone (lane game-settings) --------- */

/* The input board answers (its heartbeat; the game's own frames here do not poll the link). */
static void heartbeat(void) { line("@HB 1000 42 0 0 3 10 0"); board_link_poll(now); }
static void turn(int steps)
{
    static int t = 5000;
    for (int i = 0; i < abs(steps); i++) {
        char text[64];
        snprintf(text, sizeof text, "@DET %d %s 50", t++, steps > 0 ? "+1" : "-1");
        line(text);
    }
    heartbeat();
    step(0.02);
}
static void press_left(void) { line("@BTN 125 S400 1"); line("@BTN 126 S400 0"); heartbeat(); step(0.02); }
/* The dial's push: the talk's frame loop hands it to the set-up while the PCB window is closed. */
static void push(void) { play_setup_push(); heartbeat(); step(0.02); }

static void setup_with_the_board(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 30, 10, 0, 0 });
    heartbeat();
    step(0.02);
    CHECK(v->setup_row == PLAY_ROW_BOT && v->lamps == 0x07 && !strcmp(v->seg, "   1"),
          "set-up: the dial turns the bot, the lamps of LEFT, GO and the dial are lit, the digits show its place (%d, %X, '%s')",
          v->setup_row, v->lamps, v->seg);
    turn(1);
    CHECK(v->options.bot == 1 && !strcmp(v->bot_function, "pc_tb_MVV_LVA_TT_ID_PV_SEE") && !strcmp(v->seg, "   2") && !v->bot_name[0],
          "a detent: the next bot, named by its C function only (%s, '%s')", v->bot_function, v->seg);
    turn(7);
    CHECK(v->options.bot == 0, "the eight bots go round (%d)", v->options.bot);
    turn(-1);
    CHECK(v->options.bot == 7 && !strcmp(v->bot_function, "bot_v1") && v->options.depth == 5 && v->bot_elo > 0 && (v->bot_flags & PLAY_BOT_UNTIMED),
          "...both ways: bot_v1, at its default depth (5: about 0.6 s a move on the Pi 5), with its estimate, no time limit "
          "(%d, depth %d, EST. %d)", v->options.bot, v->options.depth, v->bot_elo);
    turn(3);
    CHECK(v->options.bot == 2 && v->options.depth == PLAY_DEPTH_MAX && !(v->bot_flags & PLAY_BOT_UNTIMED) && v->options.bot_seconds == 10,
          "another bot takes its own depth: an iterative-deepening one 16, timed; its time as it was (%d, %d s)", v->options.depth,
          v->options.bot_seconds);
    push();
    CHECK(v->setup_row == PLAY_ROW_DEPTH && !strcmp(v->seg, "  16"), "PUSH: the depth, on the digits ('%s')", v->seg);
    int elo = v->bot_elo;
    CHECK(elo == play_bot_elo(2, play_bot_reach(2, 10), 10) && play_bot_reach(2, 10) < 10 && !(v->bot_flags & PLAY_BOT_ELO_FLOOR),
          "at 16 the estimate is the depth it reaches in 10 s on the Pi 5 (%d), not 16's (EST. %d)", play_bot_reach(2, 10), elo);
    turn(-3);
    CHECK(v->options.depth == 13 && !strcmp(v->seg, "  13") && v->bot_elo == elo, "three detents back: depth 13, the same estimate "
          "(the time stops it sooner) ('%s', %d)", v->seg, v->bot_elo);
    turn(-9);
    CHECK(v->options.depth == 4 && v->bot_elo < elo && v->bot_elo == play_bot_elo(2, 4, 99), "nine more: depth 4, a lower estimate, "
          "depth 4's (%d < %d)", v->bot_elo, elo);
    turn(20);
    CHECK(v->options.depth == PLAY_DEPTH_MAX && v->bot_elo == elo, "...and up, no further than 16 (%d)", v->options.depth);
    push();
    CHECK(v->setup_row == PLAY_ROW_COLOR && !v->seg[0], "PUSH: the colour, no digits ('%s')", v->seg);
    turn(1);
    CHECK(v->options.color == PLAY_BLACK && strstr(v->detail, "You play Black."), "a detent: Black (%s)", v->detail);
    push();
    CHECK(v->setup_row == PLAY_ROW_CLOCK && !strcmp(v->seg, "  30"), "PUSH: the clock, its minutes on the digits ('%s')", v->seg);
    turn(-1);
    CHECK(v->options.clock_minutes == 15 && !strcmp(v->seg, "  15"), "back a detent: 15 minutes ('%s')", v->seg);
    turn(4);
    CHECK(v->options.clock_minutes == 0 && !strcmp(v->seg, "  --"), "past 60: no clock, and no further (%d, '%s')", v->options.clock_minutes, v->seg);
    push();
    turn(-9);
    CHECK(v->setup_row == PLAY_ROW_THINK && v->options.bot_seconds == 1 && !strcmp(v->seg, "   1"), "the bot's time stops at 1 s ('%s')", v->seg);
    turn(3);
    CHECK(v->options.bot_seconds == 10, "...and turns up again (%d)", v->options.bot_seconds);
    push();
    CHECK(v->setup_row == PLAY_ROW_BOT, "PUSH after the last setting: the bot again");
    press_left();
    CHECK(v->setup_row == PLAY_ROW_THINK, "LEFT: the setting before (from the bot: the bot's time)");
    press_left();
    press_left();
    CHECK(v->setup_row == PLAY_ROW_COLOR, "LEFT twice more: the colour");
    push();
    push();
    push();
    CHECK(v->setup_row == PLAY_ROW_BOT, "three pushes: the bot again");

    PlayOptions before = v->options;
    play_borrow_input_board(true, now);
    heartbeat();
    step(0.02);
    turn(1);
    press_left();
    push();
    CHECK(v->setup_row == PLAY_ROW_NONE && !memcmp(&before, &v->options, sizeof before) && !strcmp(v->title, "ONE MOMENT"),
          "the live input board slide has the board: the dial, its push and LEFT do nothing");
    play_borrow_input_board(false, now);
    play_lend_dial(true);
    heartbeat();
    step(0.02);
    turn(1);
    CHECK(v->setup_row == PLAY_ROW_NONE && !memcmp(&before, &v->options, sizeof before) && v->lamps == 0x02,
          "the PCB window has the dial: the set-up leaves it alone, only GO's lamp (%X)", v->lamps);
    play_lend_dial(false);
    heartbeat();
    step(0.02);
    CHECK(v->setup_row == PLAY_ROW_BOT && v->lamps == 0x07, "given back: the dial sets the game up again");

    press_go();
    CHECK(v->phase == PLAY_BOT_THINKING && v->options.color == PLAY_BLACK && !v->timed && v->options.bot_seconds == 10 &&
          play_search_wanted(&(unsigned){ 0 }, (char[4096]){ 0 }, 4096, &(int){ 0 }),
          "GO starts the game as set: Black, no clock, the bot thinks first");
    turn(1);
    press_left();
    push();
    CHECK(v->setup_row == PLAY_ROW_NONE && !memcmp(&before, &v->options, sizeof before) && !(v->lamps & 0x05),
          "in a game the dial, its push and LEFT do nothing, their lamps are off");
    CHECK(play_turn_setting((PlayOptions){ WHITE, 7, 2, 0, 0 }, PLAY_ROW_CLOCK, 1).clock_minutes == 60 &&
          play_turn_setting((PlayOptions){ WHITE, 7, 2, 0, 0 }, PLAY_ROW_THINK, -1).bot_seconds == 5,
          "a value not in its list turns from the default's place");
}

/* ---- the fixed-depth bots: no time limit (lane bots-depth; the user, 2026-12-09) ------- */

/* "For those without the time limit capabilities, grey out the time limit so it's clear there is none,
 * they just search to whatever depth you set, if it takes forever, that's the user's mistake to fix." */
static void fixed_depth_bots(void)
{
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 30, 20, 0, 0 });
    heartbeat();
    step(0.02);
    CHECK(v->options.depth == PLAY_DEPTH_MAX && v->options.bot_seconds == 20 && !v->bot_flags && v->setup_row == PLAY_ROW_BOT,
          "the default bot: depth 16, its 20 s, timed (%d, %d s, flags %d)", v->options.depth, v->options.bot_seconds, v->bot_flags);
    turn(4);                                          /* bot 4: pc_tb_MVV_LVA_q */
    CHECK(v->options.bot == 4 && v->options.depth == 6 && v->options.depth == play_bot_depth_default(4) && v->bot_flags == PLAY_BOT_UNTIMED &&
          v->options.bot_seconds == 20 && v->bot_elo == play_bot_elo(4, 6, 1),
          "a fixed-depth bot: its default depth (6: about 7.6 s a move on the Pi 5), no time limit, the time kept unused; its estimate "
          "is its depth's whatever the time (%d, flags %d, %d s, EST. %d)", v->options.depth, v->bot_flags, v->options.bot_seconds, v->bot_elo);
    /* the depth: anything from 1 to 16, whatever its time (before: at most 6 at 20 s) */
    push();
    CHECK(v->setup_row == PLAY_ROW_DEPTH && !strcmp(v->seg, "   6"), "PUSH: its depth ('%s')", v->seg);
    turn(3);
    CHECK(v->options.depth == 9 && play_bot_depth() == 9 && !(v->bot_flags & PLAY_BOT_ELO_FLOOR) && v->bot_elo == play_bot_elo(4, 9, 20),
          "three detents up: depth 9, past where the old cap stopped (%d, EST. %d)", v->options.depth, v->bot_elo);
    turn(20);
    CHECK(v->options.depth == PLAY_DEPTH_MAX && play_bot_depth() == PLAY_DEPTH_MAX && v->bot_flags == (PLAY_BOT_UNTIMED | PLAY_BOT_ELO_FLOOR) &&
          v->bot_elo == play_bot_elo(4, 10, 20), "...to 16: the estimate is depth 10's, the table's deepest, as a floor (EST. %d+)", v->bot_elo);
    turn(-10);
    CHECK(v->options.depth == 6 && v->bot_flags == PLAY_BOT_UNTIMED, "...and back to 6 (%d)", v->options.depth);
    /* the push and LEFT pass over its greyed time, both ways */
    push();
    CHECK(v->setup_row == PLAY_ROW_COLOR, "PUSH: the colour");
    push();
    CHECK(v->setup_row == PLAY_ROW_CLOCK, "PUSH: the clock");
    push();
    CHECK(v->setup_row == PLAY_ROW_BOT && !strcmp(v->seg, "   5"), "PUSH from the clock: the bot again, its time passed over (row %d)", v->setup_row);
    press_left();
    CHECK(v->setup_row == PLAY_ROW_CLOCK, "LEFT from the bot: the clock, its time passed over (row %d)", v->setup_row);
    /* nothing changes its time: the dial's turn, the GAME window's (play_turn_setting), the script line's */
    PlayOptions o = v->options;
    PlayOptions turned = play_turn_setting(o, PLAY_ROW_THINK, 2);
    CHECK(play_turn_setting(o, PLAY_ROW_THINK, 3).bot_seconds == 20 && play_turn_setting(o, PLAY_ROW_THINK, -5).bot_seconds == 20 &&
          !memcmp(&o, &turned, sizeof o), "turning its time changes nothing");
    /* the GAME window changes the bot while the dial is on the time: the dial is on a greyed row, and does nothing */
    o.bot = 0;
    o.depth = 0;
    play_set_options(o);                              /* an iterative-deepening bot again: its time is back, 20 s */
    step(0.02);
    CHECK(v->options.depth == PLAY_DEPTH_MAX && v->options.bot_seconds == 20 && !v->bot_flags && v->setup_row == PLAY_ROW_CLOCK,
          "back to the default bot: 16, its 20 s, timed; the dial still on the clock");
    push();
    CHECK(v->setup_row == PLAY_ROW_THINK && !strcmp(v->seg, "  20"), "a timed bot's time is a setting the push reaches ('%s')", v->seg);
    o = v->options;
    o.bot = 7;
    o.depth = 0;
    play_set_options(o);                              /* the GAME window's arrow: bot_v1 */
    step(0.02);
    turn(2);
    CHECK(v->setup_row == PLAY_ROW_THINK && v->options.bot_seconds == 20 && v->options.bot == 7 && v->options.depth == 5 && !strcmp(v->seg, "  --"),
          "bot_v1 chosen elsewhere with the dial on the time: '--' on the digits, turning changes nothing (%d s, '%s')",
          v->options.bot_seconds, v->seg);
    push();
    CHECK(v->setup_row == PLAY_ROW_BOT, "the push goes on to the bot");

    /* a game: the bot thinks with no time limit, however long that takes; NEW GAME stops it */
    push();
    turn(3);                                          /* bot_v1 at depth 8: hours on the Pi 5 */
    CHECK(v->options.depth == 8, "bot_v1 at depth 8 (%d)", v->options.depth);
    settle(1.1);
    press_go();
    player_move("e2", "e4");
    char moves[4096];
    unsigned id = 0;
    int think_ms = 0;
    CHECK(v->phase == PLAY_BOT_THINKING && play_search_wanted(&id, moves, sizeof moves, &think_ms) && play_bot_depth() == 8 &&
          !strcmp(play_bot_function(), "bot_v1"), "your move: the bot searches, bot_v1 to depth 8");
    CHECK(strstr(v->detail, "depth 8") && strstr(v->detail, "no time limit") && v->bot_left == 0 && (v->bot_flags & PLAY_BOT_UNTIMED),
          "its words say so: '%s'", v->detail);
    settle(45);                                       /* more than twice its old time, past the old watchdog's 20 + 5 s */
    unsigned id2 = 0;
    char shown[8];
    snprintf(shown, sizeof shown, "%2d.%02d", (int)v->bot_elapsed, (int)((v->bot_elapsed - (int)v->bot_elapsed) * 100));
    CHECK(v->phase == PLAY_BOT_THINKING && !v->alert && play_search_wanted(&id2, moves, sizeof moves, &think_ms) && id2 == id &&
          v->bot_elapsed > 44.9 && v->bot_elapsed < 46.5 && v->bot_left == 0 && !strcmp(v->seg, shown) && (!strncmp(v->seg, "44.9", 4) || !strncmp(v->seg, "45.0", 4)),
          "45 s on: still thinking, the same search asked for, the seconds it has thought counting up (%.2f s, '%s')", v->bot_elapsed, v->seg);
    settle(60.5);
    snprintf(shown, sizeof shown, "%4d", (int)v->bot_elapsed);
    CHECK(!strcmp(v->seg, shown) && !strcmp(v->seg, " 105"), "past 100 s the digits keep whole seconds ('%s')", v->seg);
    play_search_done(id, "e7e5");
    step(0.02);
    CHECK(v->phase == PLAY_BOT_MOVE && v->bot_used > 105, "its move when the search ends, however long (%.1f s)", v->bot_used);
    move_on_board("e7", "e5");
    player_move("g1", "f3");
    CHECK(v->phase == PLAY_BOT_THINKING && play_search_wanted(&id, moves, sizeof moves, &think_ms), "it thinks again");
    play_new_game();
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && !play_search_wanted(&id2, moves, sizeof moves, &think_ms), "NEW GAME: the search is no longer asked for "
          "(the frame loop stops the worker: bot_search_test)");
}

/* ---- the game on disk, and BACK TO GAME (lane game-settings; game.md 2.6, 2.9) ------ */

/* The position after these moves from the start (UCI, spaces between). */
static const uint8_t *after(const char *moves)
{
    static FightBoard game;
    fight_board_init(&game);
    fight_opening_play(&game, moves);
    return game.state.board;
}

static void game_on_disk(void)
{
    const char *path = "build/play_test_game.state";
    remove(path);
    const PlayView *v = talk_begin(start, (PlayOptions){ WHITE, 5, 3, 2, 0 });
    press_go();
    player_move("e2", "e4");
    bot_reply("e7e5");
    player_move("g1", "f3");
    play_search_done(wanted_id(), "b8c6");                 /* the bot's move, not made on the board yet */
    step(0.02);
    static PlayRecord r, back;
    play_export(&r);
    CHECK(r.has_game && !strcmp(r.phase, "bot_move") && !strcmp(r.start, "startpos") && !strcmp(r.moves, "e2e4 e7e5 g1f3 b8c6") &&
          r.on_board == 3 && !strcmp(r.bot, "pc_tb_MVV_LVA_q_TT_ID_PV") && r.options.clock_minutes == 5 && r.clock_left > 0,
          "the record: the moves, 3 on the board, the bot by its name (%s, %s, %d)", r.phase, r.moves, r.on_board);
    CHECK(play_store_write(path, &r) && play_store_read(path, &back) && !strcmp(back.moves, r.moves) && back.on_board == 3 &&
          back.options.bot_seconds == 3 && !strcmp(back.bot, r.bot) && fabs(back.clock_left - r.clock_left) < 0.06,
          "written and read back (%.2f s left)", back.clock_left);

    /* a restart: a fresh program, the board as the visitor left it (the bot's move not made) */
    v = talk_begin(after("e2e4 e7e5 g1f3"), (PlayOptions){ WHITE, 30, 10, 0, 0 });
    CHECK(play_import(&back, now), "the game comes back");
    step(0.02);
    CHECK(v->phase == PLAY_BOT_MOVE && v->move_count == 4 && v->options.clock_minutes == 5 && v->options.bot == 2 && v->red,
          "the bot's move waits for the board, in red, with the game's options (%d, %d)", v->phase, v->move_count);
    move_on_board("b8", "c6");
    double left = v->clock;
    CHECK(v->phase == PLAY_YOUR_TURN && fabs(left - back.clock_left) < 0.1, "made: your move, your clock as it was (%.2f)", left);

    /* a restart with the player to move and the pieces back on their start squares */
    play_export(&r);
    v = talk_begin(start, (PlayOptions){ WHITE, 30, 10, 0, 0 });
    CHECK(play_import(&r, now), "the game comes back again");
    step(0.02);
    CHECK(v->phase == PLAY_PUT_BACK && play_local()->restored && !strcmp(v->title, "GAME RESTORED") && v->wrong,
          "the board differs: GAME RESTORED, the squares marked (%s)", v->title);
    settle(2);
    CHECK(v->phase == PLAY_PUT_BACK && fabs(v->clock - left) < 0.1, "the clock waits for the board (%.2f)", v->clock);
    arrange(after("e2e4 e7e5 g1f3 b8c6"));
    step(0.02);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && !play_local()->restored, "the board shows the game: your move");

    /* BACK TO GAME: NEW GAME keeps the game it ends */
    play_new_game();
    step(0.02);
    CHECK(v->phase == PLAY_SETUP && play_local()->can_resume, "NEW GAME: set-up, BACK TO GAME offered");
    play_back_to_game(now);
    step(0.02);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && v->move_count == 4 && !play_local()->can_resume, "BACK TO GAME: the game again (%d moves)", v->move_count);

    /* a game from a set-up position comes back from its FEN */
    static PlayRecord custom;
    memset(&custom, 0, sizeof custom);
    custom.options = (PlayOptions){ WHITE, 0, 5, 0, 0 };
    snprintf(custom.bot, sizeof custom.bot, "pc_tb_killer_TT_ID_PV_SEE");
    custom.has_game = true;
    snprintf(custom.phase, sizeof custom.phase, "your_turn");
    snprintf(custom.start, sizeof custom.start, "fen 4k3/7p/8/8/8/8/8/4K3 w - - 0 1");
    snprintf(custom.moves, sizeof custom.moves, "e1d2 h7h6");
    custom.on_board = 2;
    uint8_t b[64];
    board_from("Kd2 ke8 ph6", b);
    v = talk_begin(b, (PlayOptions){ WHITE, 30, 10, 0, 0 });
    CHECK(play_import(&custom, now), "a game from a set-up position comes back");
    step(0.02);
    step(0.02);
    CHECK(v->phase == PLAY_YOUR_TURN && v->move_count == 2 && !v->timed, "the board shows it: your move, no clock (%d)", v->phase);
    play_export(&back);
    CHECK(!strcmp(back.start, "fen 4k3/7p/8/8/8/8/8/4K3 w - - 0 1") && !strcmp(back.moves, "e1d2 h7h6"), "...and is written the same (%s)", back.start);

    /* a record that is not a legal game: nothing changes but the options */
    snprintf(r.moves, sizeof r.moves, "e2e4 e7e5 g1g5");
    v = talk_begin(start, (PlayOptions){ WHITE, 30, 10, 0, 0 });
    bool refused = !play_import(&r, now);
    step(0.02);
    CHECK(refused && v->phase == PLAY_SETUP && v->options.clock_minutes == 5, "an illegal move: set-up, the options taken");
    FILE *f = fopen(path, "w");
    if (f) { fputs("version = 2\nphase = setup\n", f); fclose(f); }
    CHECK(!play_store_read(path, &back), "a file of another version is not read");
    /* lane bots-depth: a file from before 16 plies (no depth_max) */
    f = fopen(path, "w");
    if (f) { fputs("version = 1\nphase = setup\ncolor = white\nclock_minutes = 30\nbot_seconds = 10\nbot = pc_tb_killer_TT_ID_PV_SEE\ndepth = 10\n", f); fclose(f); }
    CHECK(play_store_read(path, &back) && back.options.depth == 0, "a file from before 16 plies: its depth 10 (then the deepest) is the default now (%d)",
          back.options.depth);
    f = fopen(path, "w");
    if (f) { fputs("version = 1\nphase = setup\ncolor = white\nclock_minutes = 30\nbot_seconds = 10\nbot = bot_v1\ndepth = 4\n", f); fclose(f); }
    CHECK(play_store_read(path, &back) && back.options.depth == 4, "...a shallower depth stays (%d)", back.options.depth);
    r.options.depth = 10;
    CHECK(play_store_write(path, &r) && play_store_read(path, &back) && back.options.depth == 10, "a file written now keeps its 10 (%d)",
          back.options.depth);
    remove(path);
}

int main(void)
{
    zobrist_init();
    static chess_state_t s;
    chess_init(&s);
    memcpy(start, s.board, 64);
    paths();
    animation();
    intro();
    board_check();
    positions();
    if (!open_port()) { printf("play_test: no pseudo-terminal\n"); return 1; }
    load_tags();
    piece_table();
    identified_when_online();
    identified_later();
    stale_answer();
    moved_while_binding();
    foreign_tags();
    king_and_queen_swapped();
    read_tags_again();
    chessboard_restarts();
    without_table();
    game_as_white();
    game_as_black_and_time();
    game_from_position();
    init_piece_tables();
    visitor_flow();
    eval_and_numbers();
    clock_holds();
    lent_board();
    setup_with_the_board();
    fixed_depth_bots();
    game_on_disk();
    printf("play_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

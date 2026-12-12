/*
 * scan_live_test.c - lane scan-live's checks, no window (make check_scan_live, in make check).
 *
 * The live board (visual_lab/talk/live_board.c): the chessboard's squares become the snapshot's cells
 * (offline: the start position; a tag not in the table: empty), and its publish hook puts them into a
 * snapshot with no move. The chessboard here is a stand-in this file defines (chessboard()).
 * The paced scan (visual_lab/tree3d/acquisition_model.c), with scan.board_ms_per_s = 30.6 as in both
 * projects' config/quality.conf: a sweep of the start position is 191.4 ms, 5.0 s on the CRT at the
 * talk's animation_speed 1.25; the snapshot the second display draws from (acq_snapshot) follows the
 * same reads as the main CRT's scene (acq_chain_read, acq_first_read_end_ms) at every moment; with
 * the knob at its original 0 the snapshot is the old 15 s model's.
 */
#include "visual_lab/talk/live_board.h"
#include "visual_lab/play/chessboard.h"
#include "visual_lab/tree3d/acquisition_model.h"
#include "visual_lab/quality.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                                   printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char start[65] = "RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";

/* The chessboard the live board reads: this file's stand-in. */
static Chessboard stand_in;
const Chessboard *chessboard(void) { return &stand_in; }

/* The start position as the chessboard reports it (chess.h codes, + 8 for black). */
static void stand_in_start(void)
{
    static const uint8_t back[8] = { 4, 2, 3, 5, 6, 3, 2, 4 };
    memset(&stand_in, 0, sizeof stand_in);
    for (int file = 0; file < 8; file++) {
        stand_in.piece[file] = back[file];
        stand_in.piece[8 + file] = 1;
        stand_in.piece[48 + file] = 1 | 8;
        stand_in.piece[56 + file] = back[file] | 8;
    }
}

static void test_cells(void)
{
    char cells[64];
    stand_in_start();
    live_board_cells(stand_in.piece, false, cells);
    CHECK(!memcmp(cells, start, 64), "offline: not the start position");
    live_board_cells(stand_in.piece, true, cells);
    CHECK(!memcmp(cells, start, 64), "online in the start position: %.64s", cells);
    stand_in.piece[12] = 0; stand_in.piece[28] = 1;          /* e2-e4 */
    stand_in.piece[51] = 0; stand_in.piece[35] = 1 | 8;      /* d7-d5 */
    stand_in.piece[1] = 0;                                   /* the b1 knight lifted */
    stand_in.piece[18] = 7;                                  /* c3: a tag not in the table */
    live_board_cells(stand_in.piece, true, cells);
    CHECK(cells[12] == ' ' && cells[28] == 'P' && cells[51] == ' ' && cells[35] == 'p', "the moved pawns: e2 '%c' e4 '%c' d7 '%c' d5 '%c'",
          cells[12], cells[28], cells[51], cells[35]);
    CHECK(cells[1] == ' ' && cells[18] == ' ', "b1 '%c' and the foreign tag on c3 '%c' should read empty", cells[1], cells[18]);
    CHECK(cells[63] == 'r' && cells[60] == 'k' && cells[3] == 'Q', "h8 '%c' e8 '%c' d1 '%c'", cells[63], cells[60], cells[3]);
}

static void test_publish(void)
{
    static LabSnapshot s;                   /* large: not on the stack */
    memset(&s, 0, sizeof s);
    s.phase = LAB_PHASE_SCAN; s.phase_time = 9; s.move_from = 12; s.move_to = 28;
    memcpy(s.final_board, start, 64);
    stand_in_start();
    stand_in.online = true;
    stand_in.piece[12] = 0; stand_in.piece[28] = 1;
    char expected[64];
    live_board_cells(stand_in.piece, true, expected);
    live_board_publish(NULL, &s);
    CHECK(!memcmp(s.final_board, expected, 64) && !memcmp(s.board, expected, 64), "publish did not put the live board in");
    CHECK(s.move_from == -1 && s.move_to == 28, "publish: move_from %d (want -1), move_to %d (kept)", s.move_from, s.move_to);
    AcqSnapshot a;
    acq_snapshot(expected, 4, &a);
    CHECK(a.completed == s.acquisition.completed && a.revealed == s.acquisition.revealed && s.scan_index == a.completed,
          "publish: the acquisition is not the live board's (%d squares, want %d)", s.acquisition.completed, a.completed);
    stand_in.online = false;
    live_board_publish(NULL, &s);
    CHECK(!memcmp(s.final_board, start, 64), "offline: publish should give the start position");
}

static void test_pace(void)
{
    float pace = acq_board_ms_per_s();
    CHECK(fabsf(pace - 30.6f) < 1e-4f, "scan.board_ms_per_s %.2f, want 30.6 (LAB_QUALITY)", pace);
    for (int chain = 0; chain < 4; chain++) {
        double sweep = acq_sweep_ms(start, chain);
        CHECK(fabs(sweep - 191.44) < 1e-3, "chain %d: a start-position sweep is %.3f ms, want 191.44", chain, sweep);
    }
    double seconds = acq_sweep_ms(start, 0) / (pace * 1.25);
    CHECK(fabs(seconds - 5.0) < .02, "a sweep takes %.3f s on the CRT at animation_speed 1.25, want 5.0", seconds);
    /* the second display's snapshot and the main CRT's reads agree at every moment */
    stand_in_start();
    char cells[64];
    stand_in.piece[12] = 0; stand_in.piece[28] = 1; stand_in.piece[1] = 0;
    live_board_cells(stand_in.piece, true, cells);
    const char *boards[2] = { start, cells };
    int disagree = 0;
    for (int b = 0; b < 2; b++)
        for (double elapsed = -1; elapsed <= 18; elapsed += .01) {
            AcqSnapshot s;
            acq_snapshot(boards[b], elapsed, &s);
            double ms = acq_board_ms(elapsed, pace);
            int completed = 0;
            for (int chain = 0; chain < 4; chain++) {
                AcqRead r;
                acq_chain_read(boards[b], chain, ms < 0 ? 0 : ms, &r);
                int square = r.read < 0 ? acq_square_for_batch(15, chain) : r.square;
                if (s.chain[chain].square != square) disagree++;
            }
            for (int sq = 0; sq < 64; sq++) {
                bool read = ms >= 0 && ms >= acq_first_read_end_ms(boards[b], sq);
                completed += read;
                if (read != ((s.revealed >> sq) & 1)) disagree++;
                if (read && s.pieces[sq] != (boards[b][sq] == ' ' ? ' ' : boards[b][sq])) disagree++;
            }
            if (completed != s.completed) disagree++;
        }
    CHECK(disagree == 0, "the snapshot and the chains' reads disagree %d times", disagree);
    /* the knob at its original 0: the old modelled 15 s sweep */
    lab_quality_toggle_original();
    AcqSnapshot old;
    acq_snapshot(start, 7.5, &old);
    CHECK(acq_board_ms_per_s() == 0 && old.duration_us == 16 * 20000 && old.batch == 8, "knob 0: not the old 15 s model (batch %d)", old.batch);
    lab_quality_toggle_original();
}

int main(void)
{
    setenv("LAB_QUALITY_FILE", "/nonexistent/quality.conf", 1);
    setenv("LAB_QUALITY", "scan.measured_map=1,scan.board_ms_per_s=30.6", 1);
    unsetenv("LAB_QUALITY_PRESET");
    unsetenv("LAB_ACQUISITION_REPLAY");
    lab_quality_init(NULL);
    test_cells();
    test_publish();
    test_pace();
    printf("scan_live_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

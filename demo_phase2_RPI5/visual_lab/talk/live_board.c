/*
 * live_board.c - the live chessboard in the talk's chessboard scenes (live_board.h says where).
 *
 * The chessboard module keeps the piece the game reads on every square; this turns it into the
 * snapshot's cells and puts them where the SCAN and SYSTEM scenes and the second display read the
 * board. Nothing here talks to the board: chessboard() is polled by the visitor's game each frame.
 */
#include "live_board.h"
#include "../play/chessboard.h"
#include "../tree3d/acquisition_model.h"

#include <ctype.h>
#include <string.h>

void live_board_cells(const uint8_t piece[64], bool online, char out[64])
{
    static const char start[65] = "RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
    if (!online) { memcpy(out, start, 64); return; }
    for (int square = 0; square < 64; square++) {
        int type = piece[square] & 7;
        char letter = type >= 1 && type <= 6 ? " PNBRQK"[type] : ' ';    /* 7: not in the table */
        out[square] = (piece[square] & 8) ? (char)tolower((unsigned char)letter) : letter;
    }
}

void live_board_publish(const TalkPageContext *ctx, LabSnapshot *state)
{
    (void)ctx;
    const Chessboard *board = chessboard();
    char cells[64];
    live_board_cells(board->piece, board->online, cells);
    memcpy(state->final_board, cells, 64);
    memcpy(state->board, cells, 64);
    state->move_from = -1;               /* a board as it stands: no move was found on it */
    if (state->phase >= LAB_PHASE_SCAN) {   /* as snapshot_at derives it, from these cells */
        acq_snapshot(cells, state->phase == LAB_PHASE_SCAN ? state->phase_time - 5 : 15, &state->acquisition);
        state->scan_index = state->acquisition.completed;
    }
}

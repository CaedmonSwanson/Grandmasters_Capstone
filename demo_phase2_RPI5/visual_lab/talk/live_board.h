/*
 * live_board.h - the talk's chessboard scenes show the real chessboard as it stands.
 *
 * On ctrl_scan ("Board Scan") and on the first full-system view (title, sys_overview) the pieces of the
 * 3D chessboard are the live set-up: the piece the chessboard link reads on each square, named by the
 * fixed piece table (visual_lab/play/chessboard.c, piece_tags.c), as the game reads them. With no
 * chessboard online (this Mac) they are the start position. A page's publish hook puts the board into
 * the frame's snapshot (live_board_publish): the boards the scenes draw, the scan's acquisition, and no
 * move (move_from -1: nothing was moved), so the second display, which gets the snapshot over the link,
 * shows the same pieces and the same sweep.
 */
#ifndef TALK_LIVE_BOARD_H
#define TALK_LIVE_BOARD_H

#include "talk_page.h"

#include <stdbool.h>
#include <stdint.h>

/* The snapshot's cells (a1 = 0; P N B R Q K, lowercase black, ' ' empty) from the chessboard's squares
 * (0 empty, chess.h type + 8 for black, 7 a tag not in the table: drawn empty); offline: the start position. */
void live_board_cells(const uint8_t piece[64], bool online, char out[64]);
/* A page's publish hook: the live board into this frame's snapshot. */
void live_board_publish(const TalkPageContext *ctx, LabSnapshot *state);

#endif

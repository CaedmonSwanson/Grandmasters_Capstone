/*
 * piece_tags.h - the fixed piece table: which RFID tag is which chess piece.
 *
 * Every piece of the set carries an RFID tag with its own UID. The table
 * visual_lab/play/piece_tags.tsv lists the UIDs and the piece each one is; it was
 * read once from the board with the pieces in the start position
 * (tools/read_piece_tags.py --start). The game names every piece by this table
 * (chessboard.c binds each tag the chessboard reads to the table's piece), never by
 * the square a piece was first seen on: a king set up on the queen's square is
 * still the king.
 *
 * The table is read from that path, relative to the project folder the programs run
 * in, or from the file LAB_PIECE_TAGS names (tests). Lines starting with '#' are
 * comments; every other line is "UID in hex<TAB>piece code (chess.h: 1 pawn .. 6
 * king, +8 black)<TAB>name<TAB>start square". A missing or malformed table is one
 * loud line in the log and leaves the table empty: every tag is then "not in the
 * table", and the game says so on the CRT. No raylib.
 */
#ifndef PLAY_PIECE_TAGS_H
#define PLAY_PIECE_TAGS_H

#include <stdint.h>

#define PIECE_TAG_UID_MAX 10   /* bytes: the readers report UIDs of 4, 7 or 10 */

/* Read the table (again) and log what came of it. Returns how many tags it holds
 * (0: none, it could not be read). The calls below read it first if needed. */
int piece_tags_load(void);
/* The piece whose tag has this UID (type, + 8 for black), or 0: not in the table. */
uint8_t piece_tags_find(const uint8_t *uid, int length);
int piece_tags_count(void);
/* Why the table could not be read ("visual_lab/play/piece_tags.tsv, line 7: ..."), or NULL. */
const char *piece_tags_problem(void);

#endif

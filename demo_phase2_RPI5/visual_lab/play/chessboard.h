/*
 * chessboard.h - the chessboard as the Pi 5 sees it, through the input board.
 *
 * The chessboard control board (software/chessboard, the team's firmware) reads
 * the RFID tag under every square and has a red and a green LED in every square.
 * It talks to the input board over a UART link (the RJ45 cable), and the input
 * board passes its messages to the Pi as
 * "@CB <type> <hex>" lines and passes our "CB <type> <hex>" commands on
 * (visual_lab/board_io/PROTOCOL.txt, protocol 2). The messages themselves are
 * described in software/chessboard/docs/packet.md.
 *
 * This module keeps what the game needs: the piece read on every square, which
 * squares have a working reader, and whether the chessboard is online. It sends
 * the LED picture the game asks for. When the chessboard comes online, or has
 * restarted, it turns on square events and asks for the whole board; after that
 * every change arrives as an event, and the whole board is asked for again every
 * two seconds in case an event was missed.
 *
 * The chessboard reports for each square the piece it has bound to the tag there.
 * This module does the binding, by the fixed piece table (piece_tags.c), never
 * from a position: it reads the tags' UIDs and binds each UID to the table's
 * piece. A tag the table does not know stays unknown (7) and is marked foreign.
 * No raylib: tests/play_test.c drives it through board_link_feed().
 */
#ifndef PLAY_CHESSBOARD_H
#define PLAY_CHESSBOARD_H

#include <stdbool.h>
#include <stdint.h>

#define CHESSBOARD_UNKNOWN 7  /* a tag the board has no piece bound to (yet) */

typedef struct {
    bool online;        /* the input board hears the chessboard, and its pieces have arrived */
    uint8_t piece[64];  /* each square: 0 empty, else type | 8 for black (as chess.h), or 7 unknown */
    uint64_t sensed;    /* squares with a working RFID reader; the others always read empty */
    uint64_t foreign;   /* squares whose tag is not in the piece table (they read 7) */
    bool reading;       /* tags are being read and bound: piece[] is not final yet */
    uint32_t changes;   /* counts every change of the fields above */
} Chessboard;

/* Once a frame, after board_link_poll(): read the messages, send what is due. */
void chessboard_poll(double now);
const Chessboard *chessboard(void);

/* The LED picture: bit n of red / green lights that LED on square n (a1 = 0). */
void chessboard_set_leds(uint64_t red, uint64_t green);

/* Read every tag on the board again and bind it by the piece table (READ TAGS;
 * also done by itself when the chessboard comes online or restarts). */
void chessboard_read_tags(void);

/* Tests: forget everything. */
void chessboard_reset(void);

#endif

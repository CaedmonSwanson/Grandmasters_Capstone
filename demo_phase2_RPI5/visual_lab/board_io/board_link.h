#ifndef LAB_BOARD_LINK_H
#define LAB_BOARD_LINK_H
/* The primary's side of the sensor control board link (visual_lab/board_io/PROTOCOL.txt).
 *
 * The board's PSoC 6 talks over its KitProg3's USB-UART. Once a frame, on the render thread
 * and without a thread of its own, board_link_poll opens the port when there is one, reads
 * whatever has arrived (non-blocking, a few hundred microseconds at most), splits it into
 * lines, parses every line into a LabBoardEvent and keeps the board's state (LabBoardIO,
 * presentation.h) and a ring of the newest events, each with a sequence number. It sends
 * "?" when the port opens and every 2 s until the board answers, "P 1" / "P 0" when the
 * show's paused state changes and after every HELLO, and logs each command it sends as a
 * LAB_BEV_SENT event. An unplugged port is closed and looked for again once a second.
 *
 * Which port: LAB_BOARD_PORT (a path; "none" or "off" disables the link); otherwise on Linux
 * the first /dev/serial/by-id/ *KitProg3*if02, otherwise (macOS) none. Nothing here is ever
 * modeled: with no port the state says ABSENT and there are no events.
 *
 * No raylib, no graphics: tests/board_link_test.c runs it against a pseudo-terminal. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tree3d/presentation.h"

/* Once a frame. now: the primary's monotonic clock in seconds (raylib's GetTime()); events
 * are stamped with it, the 2 s LIVE rule and the retries run on it. */
void board_link_poll(double now);
/* The show's paused state (any phase, the interlude included): "P 0" / "P 1" go out when it
 * changes and after every HELLO. Call once a frame; cheap when nothing changes. */
void board_link_set_paused(bool paused,double now);
/* "V n": the board shows the number n (0-9999). False if there is no port. */
bool board_link_send_value(int value,double now);
/* A press of the dial's push switch (@BTN T DIAL 1) since the last call: the show pauses or
 * resumes as with Space. One press per call; a second one in the same frame waits a frame. */
bool board_link_take_dial_press(void);
/* A press of any button (LAB_BOARD_BTN_*) since the last call for it: one press per call. */
bool board_link_take_press(int button);
/* Any command line for the board ("SEG 12.34", "LAMP 2", "CB 02"...; PROTOCOL.txt, protocol 2).
 * Not logged as an event (the play mode sends many). False if there is no port. */
bool board_link_send(const char *line,double now);
/* ---- the speaker on the input board (protocol 2 TONE, visual_lab/board_io/speaker.c) ---- */
/* While wanted (speaker.c, on the render thread), "TONE OFF" (silence) goes out after every HELLO:
 * a firmware with the speaker answers @TONE, an older one ignores it. Not logged as events. */
void board_link_want_tone(bool wanted);
/* Any thread: 1 the board is LIVE and answered TONE since its last HELLO, -1 it is LIVE but left
 * the question unanswered for 1.5 s (a firmware without the speaker), 0 not known (no port, not
 * LIVE, no HELLO yet, or the question still out). Updated by board_link_poll. */
int board_link_tone_state(void);
/* Any thread: the @TONE answers since the start (tests, logs). */
unsigned board_link_tone_answers(void);
/* Any thread (the speaker's helper): one command line, written whole under the link's lock, never
 * to a closed or reused port. Not logged as an event. False if there is no port or the write failed. */
bool board_link_send_any_thread(const char *line);
/* ---- the chessboard behind the input board (protocol 2; visual_lab/play/chessboard.c) ---- */
/* The input board's last @CBLINK: true while it hears the chessboard. */
bool board_link_chessboard_up(void);
/* The next "@CB <type> <payload>" message, oldest first. False when there is none. */
bool board_link_take_chessboard(uint8_t *type,uint8_t payload[72],uint8_t *len);
/* The state and the newest LAB_BOARD_EVENTS events, oldest first (valid until the next poll). */
const LabBoardIO *board_link_state(void);
void board_link_close(void);

/* ---- the pure parts (tests) ---------------------------------------------------------- */
/* One protocol line, without its newline ("\r" already removed). False: not a valid board
 * line (counted as bad by the link). On success out->kind and its fields are set, raw holds
 * the line (truncated to LAB_BOARD_RAW-1 characters), seq and host_seconds are 0. */
bool board_link_parse(const char *line,LabBoardEvent *out);
/* HELLO's firmware and protocol fields as LabBoardIO.firmware shows them ("ece453-ctl 1"). */
bool board_link_parse_hello_name(const char *line,char *out,size_t size);
/* Microseconds from earlier to later on the board's 32-bit clock, across its wrap (71.6 min). */
static inline uint32_t board_link_us_between(uint32_t later,uint32_t earlier){return later-earlier;}
/* Tests: bytes as if read from the port at time now (any split into pieces gives the same
 * events). Works with or without a port open. */
void board_link_feed(const char *bytes,size_t n,double now);
/* Tests: forget everything (closes the port; the next poll looks for one again). */
void board_link_reset(void);
#endif

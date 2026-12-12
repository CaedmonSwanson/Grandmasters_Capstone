/*
 * cb_link.h - the input board's end of the link to the chessboard control board:
 * a UART on J302 since 2026-12-05 (hw_psoc6.c; it was SPI before). The input board
 * polls; the rules are the chessboard team's protocol v1,
 * software/chessboard/docs/packet.md (sections 2-5 and 10).
 *
 * Every 20 ms the board exchanges one 80-byte frame with the chessboard. It sends
 * the command that waits for an acknowledgement (the same seq again until the
 * chessboard acknowledges it) or a NOP. Each new chessboard message goes to
 * ctl_logic.c, which prints it to the Pi as an @CB line, and is acknowledged only
 * once that line is queued: a UART that is behind makes the chessboard repeat the
 * message, it never loses it. Commands from the Pi ("CB ...") wait in a queue of 8
 * and go out one at a time. The link is up while valid frames arrive and down
 * after 500 ms without one; going down drops the queued commands and the sequence
 * numbers, which then re-synchronise from the next valid frame.
 *
 * Portable C like ctl_logic.c: the platform provides plat_now_us() and
 * plat_cb_exchange() (ctl_logic.h); on the board that is hw_psoc6.c, in the host
 * tests a simulated chessboard (test/sim_chessboard.c).
 */
#ifndef CB_LINK_H
#define CB_LINK_H

#include <stdbool.h>
#include <stdint.h>

#define CB_LINK_POLL_US    20000u     /* one frame exchange every 20 ms (one takes about 15 ms) */
#define CB_LINK_DOWN_US   500000u     /* no valid frame for this long: the link is down */
#define CB_LINK_QUEUE          8u     /* commands queued, the outstanding one included */

void cb_link_init(void);
void cb_link_poll(void);              /* main loop: exchanges a frame when one is due */
bool cb_link_up(void);
/* Queue a command. A SET_LEDS replaces one still waiting to be sent, so the newest
 * LED picture wins. False if the link is down or the queue is full. */
bool cb_link_send(uint8_t type, const uint8_t *payload, uint8_t len);
void cb_link_status_again(void);      /* forward the next STATUS even if unchanged */

typedef struct {
    uint32_t valid;                   /* frames that passed pkt_valid() */
    uint32_t invalid;                 /* frames that did not (CRC, SOF, nobody there) */
    uint32_t retransmits;             /* command frames sent again before their ack */
} cb_link_counts_t;
cb_link_counts_t cb_link_counts(void);
/* The first 24 bytes of the last frame the chessboard sent (valid or not): what
 * actually arrives on MISO, for the @CBDIAG line. */
void cb_link_last_bytes(uint8_t out[24]);

/* ---- provided by ctl_logic.c ------------------------------------------------ */
/* A chessboard message for the Pi. True once its @CB line is queued; false when
 * the UART queue has no room for it (the chessboard then offers it again). */
bool ctl_cb_message(uint8_t type, const uint8_t *payload, uint8_t len);
void ctl_cb_link(bool up);            /* the link went up or down: @CBLINK */

#endif /* CB_LINK_H */

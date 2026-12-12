/*
 * sim_chessboard.h - a simulated chessboard control board at the far end of the
 * input board's SPI link, for the host tests (host_test.c) and pty_board.c.
 *
 * Its link layer mirrors the chessboard firmware's source/tasks/task_host.c
 * (software/chessboard): after every 80-byte transaction it checks the frame it
 * got, retires its own message once the input board acknowledges it, takes a new
 * command (and so acknowledges it), and arms its next frame: the same message
 * again, the next queued one, or an idle STATUS. Behind the link sits a small model
 * of the board, sim_cb below; its commands answer as task_game.c does. Every piece
 * carries a tag with its own UID (the real set's, from the Pi's piece table), and
 * the board reports on each square the piece CALIBRATE has bound to that UID, 7
 * while none is, exactly as game_state.c does.
 */
#ifndef SIM_CHESSBOARD_H
#define SIM_CHESSBOARD_H

#include <stdbool.h>
#include <stdint.h>

#define SIM_UID_LEN 7           /* the set's tags all have 7-byte UIDs */
#define SIM_MAX_TAGS 48         /* bindings the chessboard keeps (its GAME_MAX_TAGS) */

/* The model. Read it freely; the fields marked "set" are the knobs to turn. */
typedef struct {
    uint8_t piece[64];          /* what stands on each square (piece byte, 0 = empty, 7 = a tag of no piece of the set) */
    uint8_t uid[64][SIM_UID_LEN];   /* the UID of the tag on each square */
    struct { uint8_t uid[SIM_UID_LEN]; uint8_t piece; } bind[SIM_MAX_TAGS];   /* CALIBRATE's bindings: UID -> piece */
    uint8_t nbind;
    uint16_t boards_present;    /* set: bit chain*4 + slot; squares of absent boards read empty */
    bool just_booted;           /* until the first GET_INFO */
    uint8_t config;             /* PKT_CFG_* flags from SET_CONFIG */
    uint16_t state_seq;
    uint64_t red, green;        /* the square LEDs, bit n = square n */
    bool link_ok;               /* set false: its frames arrive with a bad CRC */
    bool busy;                  /* set true: it takes no command, so acknowledges none */
    uint8_t extra_pending;      /* set: added to STATUS.pending */
    uint32_t executed[16];      /* commands carried out, by type */
} sim_cb_t;
extern sim_cb_t sim_cb;

void sim_cb_init(void);                                    /* power on: empty board, all 16 RFID boards */
void sim_cb_reboot(void);                                  /* JUST_BOOTED again, no tag bound, seq from 1 */
void sim_cb_transfer(const uint8_t *mosi, uint8_t *miso);  /* one 80-byte transaction */
bool sim_cb_post(uint8_t type, const void *payload, uint8_t len);   /* queue a message (task_host.c host_send) */
uint8_t sim_cb_reading(uint32_t square);                   /* the piece the board reports on a square */
/* One control command (pty_board's stdin): start, clear, lift e2, put e4 P,
 * move e2e4, swap e1 d1, foreign e4, boards FFFF, unbind, reboot, link 0, link 1.
 * False if not understood. */
bool sim_cb_control(const char *line);

#endif /* SIM_CHESSBOARD_H */

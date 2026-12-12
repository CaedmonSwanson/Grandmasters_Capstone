/*
 * cb_link.c - the link to the chessboard control board (see cb_link.h).
 *
 * One exchange per poll, as packet.md's reference host loop: build our frame
 * (the outstanding command or a NOP, with our ack), send its 80 bytes, then read the
 * chessboard's frame: its ack retires our command, a new message (seq != 0) goes
 * to the Pi, an idle STATUS (seq 0) goes to the Pi when it says something new.
 * The chessboard's side of these rules is its source/tasks/task_host.c.
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic warning "-Wextra"
#pragma GCC diagnostic warning "-Wshadow"
#pragma GCC diagnostic warning "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include "cb_link.h"

#include <string.h>

#include "ctl_logic.h"
#include "packet_protocol.h"

typedef struct {
    uint8_t type;
    uint8_t len;
    uint8_t payload[PKT_MAX_PAYLOAD];
} cb_cmd_t;

static struct {
    bool up;                            /* valid frames are arriving */
    uint32_t last_poll;                 /* when the last exchange began */
    uint32_t last_valid;                /* when the last valid frame arrived */
    cb_cmd_t queue[CB_LINK_QUEUE];      /* queue[0] goes first... */
    uint32_t queued;
    bool sent;                          /* ...and once sent it waits for its ack, as cmd_seq */
    uint8_t cmd_seq;                    /* the last seq we used */
    uint8_t board_seq;                  /* the last chessboard seq processed: our ack */
    uint8_t status[PKT_MAX_PAYLOAD];    /* the last STATUS forwarded to the Pi */
    uint8_t status_len;
    bool status_known;                  /* status[] is valid (forgotten when the link drops) */
    bool status_again;                  /* forward the next STATUS even if unchanged */
    cb_link_counts_t counts;
    uint8_t last_bytes[24];             /* the start of the last frame received */
} lk;

void cb_link_init(void)
{
    memset(&lk, 0, sizeof lk);          /* down until a valid frame arrives */
    lk.last_poll = plat_now_us();
}

bool cb_link_up(void) { return lk.up; }
void cb_link_status_again(void) { lk.status_again = true; }
cb_link_counts_t cb_link_counts(void) { return lk.counts; }
void cb_link_last_bytes(uint8_t out[24]) { memcpy(out, lk.last_bytes, sizeof lk.last_bytes); }

static void drop(uint32_t i)            /* remove queue[i] */
{
    lk.queued--;
    memmove(&lk.queue[i], &lk.queue[i + 1u], (lk.queued - i) * sizeof lk.queue[0]);
}

bool cb_link_send(uint8_t type, const uint8_t *payload, uint8_t len)
{
    if (!lk.up || len > PKT_MAX_PAYLOAD) return false;   /* nothing is queued before the seq sync */
    if (type == PKT_CMD_SET_LEDS) {
        /* At most one SET_LEDS waits unsent: the new one takes its place at the
         * back, after any other LED command, so the newest picture wins. */
        for (uint32_t i = lk.sent ? 1u : 0u; i < lk.queued; i++) {
            if (lk.queue[i].type == PKT_CMD_SET_LEDS) {
                drop(i);
                break;
            }
        }
    }
    if (lk.queued == CB_LINK_QUEUE) return false;
    cb_cmd_t *c = &lk.queue[lk.queued++];
    c->type = type;
    c->len = len;
    if (len > 0u) memcpy(c->payload, payload, len);
    return true;
}

/* No valid frame for CB_LINK_DOWN_US: forget everything that belonged to it. */
static void link_down(void)
{
    lk.up = false;
    lk.queued = 0u;                     /* commands not yet acknowledged are dropped */
    lk.sent = false;
    lk.board_seq = 0u;                  /* re-synchronise from the next valid frame */
    lk.status_known = false;            /* the first STATUS after it is always forwarded */
    lk.status_again = false;
    ctl_cb_link(false);
}

/* An idle STATUS frame (seq 0): to the Pi when it says something new. */
static void status_frame(const pkt_frame_t *rx)
{
    /* A restarted chessboard counts its messages from seq 1 again. */
    if (rx->len > 0u && (rx->payload[0] & PKT_STATUS_JUST_BOOTED) != 0u) lk.board_seq = 0u;

    bool same = lk.status_known && rx->len == lk.status_len;
    for (uint32_t i = 0; same && i < rx->len; i++)
        if (i != 1u && rx->payload[i] != lk.status[i]) same = false;   /* byte 1, pending, is not news */
    if (same && !lk.status_again) return;
    if (!ctl_cb_message(rx->type, rx->payload, rx->len)) return;      /* no room: the next one tries */
    memcpy(lk.status, rx->payload, rx->len);
    lk.status_len = rx->len;
    lk.status_known = true;
    lk.status_again = false;
}

void cb_link_poll(void)
{
    uint32_t now = plat_now_us();
    if ((int32_t)(now - lk.last_poll) < (int32_t)CB_LINK_POLL_US) return;
    lk.last_poll = now;

    pkt_frame_t tx, rx;
    if (lk.queued > 0u) {               /* the outstanding command, again until acknowledged */
        if (lk.sent) {
            lk.counts.retransmits++;
        } else {
            lk.cmd_seq = pkt_next_seq(lk.cmd_seq);
            lk.sent = true;
        }
        pkt_build(&tx, PKT_SOF_HOST, lk.queue[0].type, lk.cmd_seq, lk.board_seq, lk.queue[0].payload,
                  lk.queue[0].len);
    } else {
        pkt_build(&tx, PKT_SOF_HOST, PKT_CMD_NOP, PKT_SEQ_NONE, lk.board_seq, NULL, 0u);
    }
    plat_cb_exchange((const uint8_t *)&tx, (uint8_t *)&rx, PKT_FRAME_LEN);
    memcpy(lk.last_bytes, &rx, sizeof lk.last_bytes);

    if (!pkt_valid(&rx, PKT_SOF_BOARD)) {
        lk.counts.invalid++;
        if (lk.up && (int32_t)(now - lk.last_valid) >= (int32_t)CB_LINK_DOWN_US) link_down();
        return;
    }
    lk.counts.valid++;
    lk.last_valid = now;
    if (!lk.up) {
        /* (Re)start: our first seq follows the chessboard's ack, so it can never
         * look like a repeat of a command it has already taken (packet.md 5.5). */
        lk.up = true;
        lk.cmd_seq = rx.ack;
        ctl_cb_link(true);
    }
    if (lk.sent && rx.ack == lk.cmd_seq) {      /* acknowledged: the next one may go */
        drop(0u);
        lk.sent = false;
    }
    if (rx.seq != PKT_SEQ_NONE) {
        /* A new message is acknowledged (our next ack) only once the Pi's line is queued. */
        if (rx.seq != lk.board_seq && ctl_cb_message(rx.type, rx.payload, rx.len)) lk.board_seq = rx.seq;
    } else if (rx.type == PKT_MSG_STATUS) {
        status_frame(&rx);
    }
}

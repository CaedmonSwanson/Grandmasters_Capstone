/**
 * @file task_host.c
 * @brief Host link protocol engine (stop-and-wait SEQ/ACK) over the J400 UART.
 *
 * For every valid frame the host sends (drivers/host_link.c):
 *   1. If its ACK equals the SEQ of the message we are currently offering,
 *      that message is delivered: forget it.
 *   2. If it carries a new command (SEQ != 0 and != last processed SEQ),
 *      forward it to task_game. Only then does our ACK advance, so a command
 *      that could not be queued is simply retransmitted by the host.
 *   3. Answer with the next frame: the un-ACKed message again, else the next
 *      queued message with a new SEQ, else an idle STATUS frame (SEQ 0).
 * (Until 2026-12-05 the frames went over SPI; see host_link.h.)
 */
#include "task_host.h"

#include <string.h>

#include <FreeRTOS.h>
#include <queue.h>
#include <task.h>

#include "app_config.h"
#include "app_messages.h"
#include "host_link.h"
#include "packet_protocol.h"
#include "task_game.h"

typedef struct
{
    uint8_t type;
    uint8_t len;
    uint8_t payload[PKT_MAX_PAYLOAD];
} host_out_t;

static QueueHandle_t out_q;
static StaticQueue_t out_q_buf;
static uint8_t       out_q_storage[HOST_TX_QUEUE_LEN * sizeof(host_out_t)];

/* Protocol state (owned by task_host) */
static host_out_t cur;                  /* Message being offered to the host */
static bool       cur_valid;
static uint8_t    cur_seq;
static uint8_t    cur_sent;             /* Completed transactions that carried cur */
static bool       tx_carries_cur;       /* The armed frame is cur (not STATUS) */
static uint8_t    last_host_seq;        /* Our ACK field */

static volatile uint16_t crc_errors;

static void process_frame(const pkt_frame_t *rx)
{
    if (!pkt_valid(rx, PKT_SOF_HOST))
    {
        crc_errors++;
        return;
    }

    /* 2. Delivery of our message. The host built this frame before it saw the
     *    frame we sent in the same transaction, so only an ACK arriving after
     *    cur has been fully transmitted at least once counts (this also stops
     *    a stale ACK from a previous board session acknowledging SEQ 1). */
    if (cur_valid && (cur_sent > 0) && (rx->ack == cur_seq))
    {
        cur_valid = false;
    }
    else if (cur_valid && tx_carries_cur && (cur_sent < 255u))
    {
        cur_sent++;
    }

    /* 3. New command */
    if ((rx->seq != PKT_SEQ_NONE) && (rx->seq != last_host_seq))
    {
        game_msg_t msg;

        msg.kind = GAME_MSG_HOST_CMD;
        msg.u.cmd.type = rx->type;
        msg.u.cmd.seq = rx->seq;
        msg.u.cmd.len = rx->len;
        memcpy(msg.u.cmd.payload, rx->payload, sizeof(msg.u.cmd.payload));

        if (task_game_post(&msg, 0))
        {
            last_host_seq = rx->seq;
        }
    }
}

static void build_next(pkt_frame_t *tx)
{
    if (!cur_valid && (xQueueReceive(out_q, &cur, 0) == pdTRUE))
    {
        cur_valid = true;
        cur_seq = pkt_next_seq(cur_seq);
        cur_sent = 0;
    }

    tx_carries_cur = cur_valid;
    if (cur_valid)
    {
        pkt_build(tx, PKT_SOF_BOARD, cur.type, cur_seq, last_host_seq, cur.payload, cur.len);
    }
    else
    {
        pkt_status_t st;

        task_game_get_status(&st);
        st.pending = (uint8_t)uxQueueMessagesWaiting(out_q);
        pkt_build(tx, PKT_SOF_BOARD, PKT_MSG_STATUS, PKT_SEQ_NONE, last_host_seq, &st, sizeof(st));
    }
}

static void task_host(void *param)
{
    pkt_frame_t rx;
    pkt_frame_t tx;

    (void)param;

    if (host_link_init() != CY_RSLT_SUCCESS)
    {
        vTaskSuspend(NULL);
    }

    for (;;)
    {
        if (host_link_receive(&rx, 100u))
        {
            process_frame(&rx);
            build_next(&tx);
            host_link_send(&tx);
        }
    }
}

void task_host_start(void)
{
    BaseType_t ok;

    out_q = xQueueCreateStatic(HOST_TX_QUEUE_LEN, sizeof(host_out_t), out_q_storage, &out_q_buf);
    configASSERT(out_q != NULL);

    ok = xTaskCreate(task_host, "Host", TASK_HOST_STACK, NULL, TASK_HOST_PRIORITY, NULL);
    configASSERT(ok == pdPASS);
    (void)ok;
}

bool host_send(uint8_t type, const void *payload, uint8_t len)
{
    host_out_t m;

    if (len > PKT_MAX_PAYLOAD)
    {
        return false;
    }
    memset(&m, 0, sizeof(m));
    m.type = type;
    m.len = len;
    if ((payload != NULL) && (len > 0))
    {
        memcpy(m.payload, payload, len);
    }
    return xQueueSend(out_q, &m, 0) == pdTRUE;
}

void task_host_link_stats(uint16_t *crc, uint16_t *partial)
{
    uint32_t frames, skipped;

    host_link_stats(&frames, &skipped);
    *crc = crc_errors;
    *partial = (uint16_t)(skipped > 0xFFFFu ? 0xFFFFu : skipped);   /* bytes skipped while resynchronising */
}

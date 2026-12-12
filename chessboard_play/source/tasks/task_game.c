/**
 * @file task_game.c
 * @brief Board model owner: debounce, move detection, host command handling.
 */
#include "task_game.h"

#include <string.h>

#include <FreeRTOS.h>
#include <queue.h>
#include <task.h>

#include "app_config.h"
#include "game_state.h"
#include "leds.h"
#include "task_chain.h"
#include "task_host.h"

typedef struct
{
    uint8_t  flags;         /* PKT_CFG_* */
    uint16_t stable_ms;
    uint16_t removal_ms;
} game_cfg_t;

static game_state_t   gs;
static game_cfg_t     cfg;
static bool           just_booted = true;
static uint32_t       last_led_cmd_ms;  /* when the host last set the LEDs */

static QueueHandle_t  game_q;
static StaticQueue_t  game_q_buf;
static uint8_t        game_q_storage[GAME_QUEUE_LEN * sizeof(game_msg_t)];

static pkt_status_t   status_snapshot;

/******************************************************************************/
/* Outgoing helpers                                                           */
/******************************************************************************/
static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void send_board_state(uint8_t extra_flags)
{
    pkt_board_state_t st;

    st.state_seq = gs.state_seq;
    st.flags = (uint8_t)(extra_flags | (gs_differs(&gs) ? PKT_BOARD_DIFF : 0));
    gs_pieces(&gs, st.pieces);
    (void)host_send(PKT_RSP_BOARD_STATE, &st, sizeof(st));
}

static void send_nack(const host_cmd_t *cmd, uint8_t error)
{
    pkt_nack_t n = { .seq = cmd->seq, .type = cmd->type, .error = error };

    (void)host_send(PKT_RSP_NACK, &n, sizeof(n));
}

static void update_status(void)
{
    pkt_status_t s;
    uint32_t     t = now_ms();

    memset(&s, 0, sizeof(s));
    if (gs.nbind > 0)                                    s.flags |= PKT_STATUS_CALIBRATED;
    if ((task_chain_readers_ok() == task_chain_boards_present()) &&
        (task_chain_boards_present() != 0))              s.flags |= PKT_STATUS_SCANNING;
    if (gs_is_stable(&gs, t, cfg.stable_ms))             s.flags |= PKT_STATUS_STABLE;
    if (gs_differs(&gs))                                 s.flags |= PKT_STATUS_DIFF;
    if (task_chain_any_fault())                          s.flags |= PKT_STATUS_READER_FAULT;
    if (just_booted)                                     s.flags |= PKT_STATUS_JUST_BOOTED;
    s.state_seq = gs.state_seq;
    s.occupancy = gs_occupancy(&gs);
    s.boards_present = task_chain_boards_present();
    s.readers_ok = task_chain_readers_ok();

    taskENTER_CRITICAL();
    status_snapshot = s;
    taskEXIT_CRITICAL();
}

/******************************************************************************/
/* Host commands                                                              */
/******************************************************************************/
static void handle_host_cmd(const host_cmd_t *cmd)
{
    switch (cmd->type)
    {
        case PKT_CMD_NOP:
            break;

        case PKT_CMD_GET_INFO:
        {
            pkt_info_t info =
            {
                .proto_version = PKT_VERSION,
                .fw_major = FW_VERSION_MAJOR,
                .fw_minor = FW_VERSION_MINOR,
                .fw_patch = FW_VERSION_PATCH,
                .num_chains = NUM_CHAINS,
                .boards_per_chain = BOARDS_PER_CHAIN,
                .squares_per_board = ANTENNAS_PER_BOARD,
                .reserved = 0,
                .uptime_ms = now_ms(),
            };
            just_booted = false;
            (void)host_send(PKT_RSP_INFO, &info, sizeof(info));
            break;
        }

        case PKT_CMD_GET_BOARD:
            send_board_state(0);
            break;

        case PKT_CMD_SET_LEDS:
            last_led_cmd_ms = now_ms();
        {
            pkt_set_leds_t p;
            if (cmd->len != sizeof(p)) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
            memcpy(&p, cmd->payload, sizeof(p));
            leds_set(p.red, p.green);
            break;
        }

        case PKT_CMD_SHOW_MOVE:
            last_led_cmd_ms = now_ms();
        {
            pkt_show_move_t p;
            if (cmd->len != sizeof(p)) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
            memcpy(&p, cmd->payload, sizeof(p));
            if (((p.from >= NUM_SQUARES) && (p.from != PKT_SQUARE_NONE)) ||
                ((p.to >= NUM_SQUARES) && (p.to != PKT_SQUARE_NONE)))
            {
                send_nack(cmd, PKT_NACK_BAD_PARAM);
                break;
            }
            leds_show_move(p.from, p.to);
            break;
        }

        case PKT_CMD_CLEAR_LEDS:
            last_led_cmd_ms = now_ms();
            leds_set(0, 0);
            break;

        case PKT_CMD_CALIBRATE:
        {
            pkt_calibrate_t        p;
            pkt_calibrate_result_t r;

            memset(&p, 0, sizeof(p));
            if (cmd->len < 1) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
            p.flags = cmd->payload[0];
            if (!(p.flags & PKT_CAL_FLAG_STANDARD))
            {
                if (cmd->len != sizeof(p)) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
                memcpy(p.pieces, &cmd->payload[1], sizeof(p.pieces));
            }
            gs_calibrate(&gs, p.pieces, p.flags, &r);
            (void)host_send(PKT_RSP_CALIBRATE, &r, sizeof(r));
            break;
        }

        case PKT_CMD_RESYNC:
            gs_resync(&gs);
            send_board_state(0);
            break;

        case PKT_CMD_SET_CONFIG:
        {
            pkt_config_t p;
            if (cmd->len != sizeof(p)) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
            memcpy(&p, cmd->payload, sizeof(p));
            cfg.flags = p.flags;
            if (p.stable_ms != 0)  cfg.stable_ms = p.stable_ms;
            if (p.removal_ms != 0) cfg.removal_ms = p.removal_ms;
            break;
        }

        case PKT_CMD_GET_SQUARE:
        {
            pkt_square_info_t r;
            uint8_t           sq;

            if (cmd->len != sizeof(pkt_get_square_t)) { send_nack(cmd, PKT_NACK_BAD_LENGTH); break; }
            sq = cmd->payload[0];
            if (sq >= NUM_SQUARES) { send_nack(cmd, PKT_NACK_BAD_PARAM); break; }

            memset(&r, 0, sizeof(r));
            r.square = sq;
            r.status = gs.sq[sq].status;
            r.piece = gs_piece_at(&gs, sq);
            r.uid_len = gs.sq[sq].uid.len;
            memcpy(r.uid, gs.sq[sq].uid.b, sizeof(r.uid));
            r.last_error = gs.sq[sq].last_err;
            (void)host_send(PKT_RSP_SQUARE, &r, sizeof(r));
            break;
        }

        case PKT_CMD_GET_DIAG:
        {
            pkt_diag_t d;

            memset(&d, 0, sizeof(d));
            for (uint8_t i = 0; i < NUM_BOARDS; i++)
            {
                task_chain_board_diag(i, &d.board[i]);
            }
            {
                uint16_t crc, partial;
                task_host_link_stats(&crc, &partial);
                d.link_crc_errors = crc;
                d.link_partial_frames = partial;
            }
            (void)host_send(PKT_RSP_DIAG, &d, sizeof(d));
            break;
        }

        case PKT_CMD_REINIT_READERS:
            task_chain_signal((uint8_t)((1u << NUM_CHAINS) - 1u), CHAIN_EVT_REINIT);
            break;

        default:
            send_nack(cmd, PKT_NACK_UNKNOWN_TYPE);
            break;
    }
}

/******************************************************************************/
/* Task                                                                       */
/******************************************************************************/
static void handle_reading(const square_reading_t *r)
{
    gs_square_change_t change;

    if (gs_observe(&gs, r->square, r->status, r->uid, r->uid_len, r->err, now_ms(), &change) &&
        (cfg.flags & PKT_CFG_SQUARE_EVENTS))
    {
        pkt_square_event_t e =
        {
            .square = change.square, .kind = change.kind, .piece = change.piece, .reserved = 0,
        };
        (void)host_send(PKT_EVT_SQUARE, &e, sizeof(e));
    }
}

static void evaluate(void)
{
    pkt_move_t move;

    switch (gs_evaluate(&gs, now_ms(), cfg.stable_ms, cfg.removal_ms, &move))
    {
        case GS_EVAL_MOVE:
            (void)host_send(PKT_EVT_MOVE, &move, sizeof(move));
            if (cfg.flags & PKT_CFG_AUTO_STATE)
            {
                send_board_state(0);
            }
            break;

        case GS_EVAL_UNRESOLVED:
            send_board_state(PKT_BOARD_UNRESOLVED);
            break;

        case GS_EVAL_NONE:
        default:
            break;
    }
}

static void task_game(void *param)
{
    game_msg_t msg;
    TickType_t last_eval = xTaskGetTickCount();

    (void)param;

    for (;;)
    {
        if (xQueueReceive(game_q, &msg, pdMS_TO_TICKS(GAME_TICK_MS)) == pdTRUE)
        {
            if (msg.kind == GAME_MSG_READING)
            {
                handle_reading(&msg.u.reading);
            }
            else
            {
                handle_host_cmd(&msg.u.cmd);
            }
        }

        if ((xTaskGetTickCount() - last_eval) >= pdMS_TO_TICKS(GAME_TICK_MS))
        {
            last_eval = xTaskGetTickCount();
            evaluate();
            update_status();
            /* No host driving the LEDs: show which squares read a tag (green). The
             * host's next SET_LEDS takes over again. */
            if ((now_ms() - last_led_cmd_ms) >= GAME_LEDS_IDLE_MS)
            {
                leds_set(0, gs_occupancy(&gs));
            }
        }
    }
}

void task_game_start(void)
{
    BaseType_t ok;

    gs_init(&gs);
    cfg.flags = 0;
    cfg.stable_ms = GAME_STABLE_MS_DEFAULT;
    cfg.removal_ms = GAME_REMOVAL_MS_DEFAULT;
    update_status();

    game_q = xQueueCreateStatic(GAME_QUEUE_LEN, sizeof(game_msg_t), game_q_storage, &game_q_buf);
    configASSERT(game_q != NULL);

    ok = xTaskCreate(task_game, "Game", TASK_GAME_STACK, NULL, TASK_GAME_PRIORITY, NULL);
    configASSERT(ok == pdPASS);
    (void)ok;
}

bool task_game_post(const game_msg_t *msg, TickType_t wait)
{
    return xQueueSend(game_q, msg, wait) == pdTRUE;
}

void task_game_get_status(pkt_status_t *out)
{
    taskENTER_CRITICAL();
    *out = status_snapshot;
    taskEXIT_CRITICAL();
}

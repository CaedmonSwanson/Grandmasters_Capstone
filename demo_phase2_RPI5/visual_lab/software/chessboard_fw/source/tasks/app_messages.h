/**
 * @file app_messages.h
 * @brief Messages passed between tasks.
 *
 *   task_chain[0..3] --(GAME_MSG_READING)--> task_game <--(GAME_MSG_HOST_CMD)-- task_host
 *   task_game --(host_send())--> task_host outgoing queue
 *   task_game --(leds_set())--> chain tasks (event group)
 */
#ifndef APP_MESSAGES_H
#define APP_MESSAGES_H

#include <stdint.h>

#include "packet_protocol.h"

typedef enum
{
    GAME_MSG_READING = 0,
    GAME_MSG_HOST_CMD,
} game_msg_kind_t;

typedef struct
{
    uint8_t square;
    uint8_t status;         /* PKT_SQ_EMPTY / TAG / ERROR / NO_READER */
    uint8_t err;            /* st25r100_status_t of the read          */
    uint8_t uid_len;
    uint8_t uid[10];
} square_reading_t;

typedef struct
{
    uint8_t type;
    uint8_t seq;
    uint8_t len;
    uint8_t payload[PKT_MAX_PAYLOAD];
} host_cmd_t;

typedef struct
{
    game_msg_kind_t kind;
    union
    {
        square_reading_t reading;
        host_cmd_t       cmd;
    } u;
} game_msg_t;

#endif /* APP_MESSAGES_H */

/**
 * @file task_game.h
 * @brief
 * Owns the board model (game_state.c). Consumes square readings from the
 * chain tasks and commands from the host link, detects moves and queues
 * messages for the host.
 */
#ifndef TASK_GAME_H
#define TASK_GAME_H

#include <stdbool.h>

#include <FreeRTOS.h>

#include "app_messages.h"
#include "packet_protocol.h"

void task_game_start(void);

/* Post a reading or host command (any task). */
bool task_game_post(const game_msg_t *msg, TickType_t wait);

/* Latest status snapshot, for the host link's idle STATUS frames. */
void task_game_get_status(pkt_status_t *out);

#endif /* TASK_GAME_H */

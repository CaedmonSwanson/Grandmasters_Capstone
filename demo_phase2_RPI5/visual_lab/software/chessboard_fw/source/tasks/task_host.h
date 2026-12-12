/**
 * @file task_host.h
 * @brief
 * Host link protocol engine (see docs/packet.md). Runs the SEQ/ACK
 * stop-and-wait scheme on top of host_link.c and forwards commands to
 * task_game.
 */
#ifndef TASK_HOST_H
#define TASK_HOST_H

#include <stdbool.h>
#include <stdint.h>

void task_host_start(void);

/* Queue a board -> host message (any task). False if the queue is full. */
bool host_send(uint8_t type, const void *payload, uint8_t len);

void task_host_link_stats(uint16_t *crc_errors, uint16_t *partial_frames);

#endif /* TASK_HOST_H */

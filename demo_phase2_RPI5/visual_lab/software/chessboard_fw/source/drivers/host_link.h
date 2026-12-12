/**
 * @file host_link.h
 * @brief
 * The link to the host (the input board) on J400, as a UART.
 *
 * The protocol is unchanged (docs/packet.md: 80-byte frames with a CRC and
 * SEQ/ACK in both directions); only the way the bytes travel changed. Until
 * 2026-12-05 they went over SPI, but on the built boards the SPI clock (J400
 * pin 3) coupled into chip select (pin 4) and broke nearly every frame: J400
 * has no ground pin. Now SCB7 runs a UART at HOST_UART_BAUD 8N1 on pin 1
 * (P4_0, RX, from the host) and pin 2 (P4_1, TX, to the host), and pins 3 and 4
 * (P4_2, P4_3) are driven low: with the host doing the same at its end, the
 * cable carries two ground wires. The host sends a frame and the board answers
 * every valid one with its own; bytes that do not form a valid frame are
 * skipped until the next host start byte.
 */
#ifndef HOST_LINK_H
#define HOST_LINK_H

#include <stdbool.h>
#include <stdint.h>

#include "cyhal.h"

#include "packet_protocol.h"

#define HOST_UART_BAUD          115200u

/* SCB7 as the UART, J400 pins 3 and 4 as grounds. */
cy_rslt_t host_link_init(void);

/* The next valid host frame, waiting at most timeout_ms. False on timeout. */
bool host_link_receive(pkt_frame_t *rx, uint32_t timeout_ms);

/* Send one frame to the host. */
void host_link_send(const pkt_frame_t *tx);

/* Valid frames received, and bytes skipped while looking for one (noise, or a
 * frame broken in transit). */
void host_link_stats(uint32_t *frames, uint32_t *skipped);

#endif /* HOST_LINK_H */

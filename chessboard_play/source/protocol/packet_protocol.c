/**
 * @file packet_protocol.c
 * @brief Portable frame helpers for the host <-> control board protocol.
 */
#include "packet_protocol.h"

#include <string.h>

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, xorout 0.
 * Check value: "123456789" -> 0x29B1. */
uint16_t pkt_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;

    while (len--)
    {
        crc ^= (uint16_t)(*data++) << 8;
        for (int i = 0; i < 8; i++)
        {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

void pkt_build(pkt_frame_t *f, uint8_t sof, uint8_t type, uint8_t seq, uint8_t ack,
               const void *payload, uint8_t len)
{
    if (len > PKT_MAX_PAYLOAD)
    {
        len = PKT_MAX_PAYLOAD;
    }

    memset(f, 0, sizeof(*f));
    f->sof = sof;
    f->version = PKT_VERSION;
    f->type = type;
    f->seq = seq;
    f->ack = ack;
    f->len = len;
    if ((payload != NULL) && (len > 0))
    {
        memcpy(f->payload, payload, len);
    }
    f->crc = pkt_crc16((const uint8_t *)f, PKT_FRAME_LEN - PKT_CRC_LEN);
}

bool pkt_valid(const pkt_frame_t *f, uint8_t expected_sof)
{
    return (f->sof == expected_sof) &&
           (f->version == PKT_VERSION) &&
           (f->len <= PKT_MAX_PAYLOAD) &&
           (f->crc == pkt_crc16((const uint8_t *)f, PKT_FRAME_LEN - PKT_CRC_LEN));
}

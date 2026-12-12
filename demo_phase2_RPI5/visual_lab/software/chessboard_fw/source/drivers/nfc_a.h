/**
 * @file nfc_a.h
 * @brief
 * ISO 14443-3A activation (WUPA, anticollision, SELECT through all cascade
 * levels) on top of the ST25R100 driver. Ported from
 * agminer-demo3-7segment/proj_cm4/source/task_nfc.c (nfc_a_activate).
 *
 * One tag per antenna is expected; a second tag is reported as a collision
 * rather than resolved.
 */
#ifndef NFC_A_H
#define NFC_A_H

#include <stdint.h>

#include "st25r100.h"

#define NFC_A_UID_MAX           10u

typedef struct
{
    uint16_t atqa;
    uint8_t  sak;
    uint8_t  uid_len;               /* 4, 7, or 10 bytes */
    uint8_t  uid[NFC_A_UID_MAX];
} nfc_a_tag_t;

/* Wake the tag in the field and select it. The field must already be on. */
st25r100_status_t nfc_a_activate(st25r100_t *dev, nfc_a_tag_t *tag);

#endif /* NFC_A_H */

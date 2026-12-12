/**
 * @file nfc_a.c
 * @brief ISO 14443-3A activation (ported from agminer-demo3-7segment task_nfc.c).
 */
#include "nfc_a.h"

#include <string.h>

#define NFC_A_CMD_WUPA          0x52u   /* Wake-up, 7-bit short frame             */
#define NFC_A_NVB_ANTICOLL      0x20u   /* ANTICOLLISION: no UID bits known yet   */
#define NFC_A_NVB_SELECT        0x70u   /* SELECT: all 40 UID + BCC bits follow   */
#define NFC_A_CASCADE_TAG       0x88u   /* UID continues at the next cascade level */
#define NFC_A_SAK_UID_INCOMPLETE 0x04u

#define NFC_A_WUPA_TIMEOUT_US   1000u   /* ATQA comes ~90 us after WUPA           */
#define NFC_A_CMD_TIMEOUT_US    5000u

/* SEL codes for cascade levels 1-3 */
static const uint8_t nfc_a_sel[3] = { 0x93, 0x95, 0x97 };

st25r100_status_t nfc_a_activate(st25r100_t *dev, nfc_a_tag_t *tag)
{
    st25r100_status_t status;
    uint8_t  cmd[7];
    uint8_t  resp[5];
    uint16_t len;
    uint8_t  level;
    uint8_t  uid_bytes;

    memset(tag, 0, sizeof(*tag));

    /* WUPA (rather than REQA) also wakes a tag left in HALT */
    cmd[0] = NFC_A_CMD_WUPA;
    status = st25r100_transceive(dev, cmd, 7, false, resp, sizeof(resp), &len, NFC_A_WUPA_TIMEOUT_US);
    if (status != ST25R100_OK)
    {
        return status;
    }
    if (len != 2)
    {
        return ST25R100_ERR_FRAMING;
    }
    tag->atqa = (uint16_t)(resp[0] | (resp[1] << 8));

    for (level = 0; level < 3; level++)
    {
        /* ANTICOLLISION: the tag answers 4 UID bytes and their BCC (XOR) */
        cmd[0] = nfc_a_sel[level];
        cmd[1] = NFC_A_NVB_ANTICOLL;
        status = st25r100_transceive(dev, cmd, 2 * 8, false, resp, sizeof(resp), &len, NFC_A_CMD_TIMEOUT_US);
        if (status != ST25R100_OK)
        {
            return status;
        }
        if (len != 5 || (resp[0] ^ resp[1] ^ resp[2] ^ resp[3]) != resp[4])
        {
            return ST25R100_ERR_FRAMING;
        }
        /* Two tags that differ from the first bit can merge into an all-zero
         * frame with a valid BCC; no real UID is all zeros */
        if ((resp[0] | resp[1] | resp[2] | resp[3]) == 0)
        {
            return ST25R100_ERR_COLLISION;
        }

        /* SELECT this level with the bytes just received; the tag answers SAK */
        cmd[1] = NFC_A_NVB_SELECT;
        memcpy(&cmd[2], resp, 5);
        status = st25r100_transceive(dev, cmd, 7 * 8, true, resp, sizeof(resp), &len, NFC_A_CMD_TIMEOUT_US);
        if (status != ST25R100_OK)
        {
            return status;
        }
        if (len != 1)
        {
            return ST25R100_ERR_FRAMING;
        }
        tag->sak = resp[0];

        /* A leading cascade tag means only 3 UID bytes at this level */
        uid_bytes = (cmd[2] == NFC_A_CASCADE_TAG) ? 3 : 4;
        if ((tag->uid_len + uid_bytes) > NFC_A_UID_MAX)
        {
            return ST25R100_ERR_FRAMING;
        }
        memcpy(&tag->uid[tag->uid_len], &cmd[6 - uid_bytes], uid_bytes);
        tag->uid_len += uid_bytes;

        if ((tag->sak & NFC_A_SAK_UID_INCOMPLETE) == 0)
        {
            return ST25R100_OK;
        }
    }

    /* UID still incomplete after three cascade levels */
    return ST25R100_ERR_FRAMING;
}

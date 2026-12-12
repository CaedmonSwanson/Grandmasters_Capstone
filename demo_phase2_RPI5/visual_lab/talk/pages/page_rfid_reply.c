/*
 * page_rfid_reply.c - the overlay of the window slide rfid_reply, "The answer" (RFID 54.0 to 63.95:
 * a tag's reply comes back byte by byte, sixteen bytes and a CRC). The row is built and switched off
 * (TALK_OFF; LAB_TALK_DECK_ALL=1 shows it).
 *
 * It draws one CARD under the scene's READER / TAG panel that says what the frame is: an example
 * read with real NFC-A coding (tree3d/rfid_model.c), not this project's own traffic, because the
 * board's firmware only reads each tag's UID (chessboard_play/README.md). deck_hw.md 2.12 is the
 * design.
 */
#include "../hw_captions.h"
#include "../talk_kit.h"

static void overlay(const TalkPageContext *ctx)
{
    hw_begin(ctx);
    static const char *const lines[2] = { "16 bytes and a CRC, real NFC-A coding", "the board itself only needs each tag's UID" };
    hw_card((Rectangle){ 1095, 780, 480, 160 }, kit()->mint, 1.0f, "THE ANSWER", "AN EXAMPLE READ", lines, 2);
    hw_end();
}

const TalkPage page_rfid_reply = { .id = "rfid_reply", .overlay = overlay,
                                   .needs = "the RFID scene (the example read, tree3d/rfid_model.c)" };

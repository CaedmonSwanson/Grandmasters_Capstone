/*
 * pcb_view_logic.c - the PCB window's rules without a window (pcb_view_logic.h): the dial's
 * detents since the last frame, wrapping a step round a list, and the board of a slide.
 *
 * A detent event carries a = 1 for a clockwise step (the number on the input board goes up)
 * and a = 2 for one back (board_io/board_link.c:107-111). The events are oldest first, so the
 * walk adds up every detent newer than the last one seen. The slide table names the boards
 * of the hardware slides of the deck (TK/talk_deck.c): the four RFID slides show the RFID
 * module, the scan and the control board slide the chessboard's control board, the live
 * input board slide the input board, then the power board and the VGA adapter.
 */
#include "pcb_view_logic.h"

#include <string.h>

int pcb_dial_steps(PcbDial *dial, const LabBoardIO *io)
{
    if (!dial || !io) return 0;
    uint32_t count = io->count < LAB_BOARD_EVENTS ? io->count : LAB_BOARD_EVENTS;
    uint32_t newest = count ? io->events[count - 1].seq : 0;
    if (!dial->primed) {                  /* the first look: only note where the events stand */
        dial->primed = true;
        dial->seen = newest;
        return 0;
    }
    if (newest < dial->seen) dial->seen = 0;   /* the link started again: every event listed is new */
    int steps = 0;
    for (uint32_t i = 0; i < count; i++) {
        const LabBoardEvent *e = &io->events[i];
        if (e->seq <= dial->seen || e->kind != LAB_BEV_DETENT) continue;
        if (e->a == 1) steps++;
        else if (e->a == 2) steps--;
    }
    if (newest > dial->seen) dial->seen = newest;
    return steps;
}

int pcb_wrap(int value, int count)
{
    if (count < 1) return 0;
    int r = value % count;
    return r < 0 ? r + count : r;
}

const char *pcb_board_for_slide(const char *slide_id)
{
    if (!slide_id) return NULL;
    if (!strncmp(slide_id, "rfid_", 5)) return "rfid";
    static const struct { const char *slide, *board; } table[] = {
        { "ctrl_scan", "chessboard" }, { "ctrl_board", "chessboard" }, { "input_live", "sensor" },
        { "power_board", "power" },    { "vga_adapter", "dac" },
    };
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
        if (!strcmp(slide_id, table[i].slide)) return table[i].board;
    return NULL;
}

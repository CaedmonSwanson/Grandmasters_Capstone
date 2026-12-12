/*
 * pcb_view_logic.h - the PCB window's small rules that need no window: how many dial detents
 * arrived since the last look, how a step goes round a list, and which board a slide is about.
 *
 * The input board reports each detent of its dial as an event with a rising sequence number
 * (presentation.h, LabBoardIO; board_io/board_link.c keeps the newest 24). The window calls
 * pcb_dial_steps once a frame: the first call only notes where the events stand, so nothing
 * that happened before the window looked is replayed; a sequence that went backwards (the
 * link was reset) is read from its start again. No raylib here: tests/pcb_logic_test.c
 * (make check_pcb_logic) runs these with the real board_link.c and no window. pcb.md 2.7.
 */
#ifndef LAB_PCB_VIEW_LOGIC_H
#define LAB_PCB_VIEW_LOGIC_H

#include <stdbool.h>
#include <stdint.h>
#include "presentation.h"

typedef struct { uint32_t seen; bool primed; } PcbDial;   /* zero it to start */

int pcb_dial_steps(PcbDial *dial, const LabBoardIO *io);   /* net detents since the last call, clockwise positive */
int pcb_wrap(int value, int count);                        /* into 0..count-1, both directions; 0 when count < 1 */
const char *pcb_board_for_slide(const char *slide_id);     /* "rfid", "chessboard", "sensor", "power", "dac"; NULL: none */

#endif

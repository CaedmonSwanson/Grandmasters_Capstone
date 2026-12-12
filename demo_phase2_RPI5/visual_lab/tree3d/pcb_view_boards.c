/*
 * pcb_view_boards.c - the boards the PCB window shows, borrowed from the scenes that already
 * loaded them (pcb_view_scene_boards in pcb_view.h; design/pcb.md 2.4.1).
 *
 * The main program loads the five boards once at start-up for its 3D scenes: the RFID module
 * for the scan (full_board.c) and the other four for the system tour (system_scene.c), each at
 * full and at middle detail on the GPU. The window asks for a board by its id and gets a
 * shallow copy of the scene's board: the same primitives and meshes, nothing loaded twice.
 * The window must never pcb_unload such a copy. False for an unknown id, or before the scenes
 * are loaded (the window then says the board is not loaded).
 */
#include "pcb_view.h"
#include "full_board.h"
#include "system_scene.h"
#include <string.h>

bool pcb_view_scene_boards(const char *board_id, int detail, PcbBoard *out)
{
    if (!board_id || !out) return false;
    if (!strcmp(board_id, "rfid")) return full_board_pcb(detail, out);
    /* The system tour's boards, in its own order (system_scene_board: 0 chessboard .. 3 dac). */
    static const char *tour[] = { "chessboard", "sensor", "power", "dac" };
    for (int i = 0; i < 4; i++)
        if (!strcmp(board_id, tour[i])) return system_scene_board(i, detail, out);
    return false;
}

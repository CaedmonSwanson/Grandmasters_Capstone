#ifndef LAB_FULL_BOARD_H
#define LAB_FULL_BOARD_H
#include "raylib.h"
#include "presentation.h"
#include "../pcb/pcb.h"
#include <stdbool.h>

bool full_board_init(Font body, Font mono);
void full_board_draw(const LabSnapshot *snapshot, int width, int height,
                     float orbit_x, float orbit_y, float zoom);
int full_board_pick(const LabSnapshot *snapshot,int width,int height,
                    float orbit_x,float orbit_y,float zoom,Vector2 pointer);
/* World-only draw for the following system tour. The caller owns BeginMode3D
 * and projection/viewport. layer_rank 0 shows all copper, 1..4 isolates it. */
void full_board_world(const LabSnapshot *snapshot,double scan_time,int layer_rank,
                      float opacity,bool show_chess_surface);
Camera3D full_board_end_camera(int width,int height,float orbit_x,float orbit_y,
                              float zoom,const LabSnapshot *snapshot);
Rectangle full_board_end_viewport(int width,int height);
Vector3 full_board_module_center(int index);
Vector3 full_board_square_center(int square);
Vector3 full_board_native_point(const LabSnapshot *snapshot,int module,Vector3 local);
void full_board_close(void);
/* The scan at the firmware's pace (knob scan.board_ms_per_s, board milliseconds a SCAN second; original
 * 0: the old single 15 s sweep): acquisition_model.c's model, which the second display runs too. Each
 * chain's read now: which of its 16 reads (board * 4 + antenna, the firmware's order), its square, and
 * the step of the read. read -1: the chain pauses between sweeps. */
enum { FULL_BOARD_OFF = ACQ_STEP_OFF, FULL_BOARD_SELECT = ACQ_STEP_SELECT, FULL_BOARD_SETTLE = ACQ_STEP_SETTLE,
       FULL_BOARD_GUARD = ACQ_STEP_GUARD, FULL_BOARD_WUPA = ACQ_STEP_WUPA, FULL_BOARD_STEPS = ACQ_STEPS };
typedef AcqRead FullBoardRead;
float full_board_board_ms_per_s(void);                              /* 0: not paced */
int full_board_scan_reads(const LabSnapshot *snapshot, FullBoardRead out[4]);   /* 4, or 0 when not paced or before the scan */
/* The same reads at any board time (the SYSTEM scene's ribbons follow the sweep with it). */
void full_board_chain_reads(const char board[64], double board_ms, FullBoardRead out[4]);
/* How lit (0..1) a read's SPI lanes (and the addressed board's chip select) and its I2C lanes are now. */
void full_board_read_activity(const FullBoardRead *read, float *spi, float *i2c);
/* SYSTEM's cross-fade out of SCAN: a different pcb.overview_px for the array
 * while it runs (0: the knob's own value). Set before each full_board_world. */
void full_board_overview_override(float px_per_mm);
/* The RFID module's board as loaded here, for the PCB window on the main CRT: its primitives and
 * its meshes on the GPU. detail 0: full; 1: the same board with the middle-detail layers.
 * A shallow copy: never pcb_unload it. False before full_board_init. */
bool full_board_pcb(int detail, PcbBoard *out);
#endif

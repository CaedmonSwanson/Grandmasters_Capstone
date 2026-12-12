#ifndef LAB_SENSOR_LIVE_H
#define LAB_SENSOR_LIVE_H
/* board3d lane: the live sensor control board on the system scene's 3D PCB.
 *
 * Nothing here is modeled. The primary's board link (visual_lab/board_io/board_link.c) puts the
 * board's state and newest events in each snapshot (LabSnapshot.live_board); this module turns
 * them into light on the copper, in wall-clock time (a paused or slowed show still shows the
 * board as it happens):
 *   - a signal edge or transaction is a bright pulse that runs along the net's copper from the
 *     pad that drives it (distance along the copper, computed once from sensor.pcbviz), brighter
 *     on the branch toward the part it is meant for (the I2C bus: the expander addressed), then
 *     fades: a readable, slowed-down picture of a microsecond event;
 *   - current paths glow steadily while they carry current (lit segments, lit LEDs, held
 *     buttons, closed encoder contacts), filling from their driver when they turn on, with a
 *     slow ripple in the direction of the current;
 *   - the power planes glow while the board is live, a little brighter with the current drawn;
 *   - a layer of parts above the copper: the four 7-segment displays (DS800-DS803) with exactly
 *     the segments the board reports, the LEDs, the dial (its pointer turns with the number),
 *     the buttons, and the chips an event reaches.
 * The causal chain is kept readable: a write to the displays starts when the input that caused
 * it has reached the PSoC, and the digits change when that write reaches its expander, never
 * more than system.sensor_lag_s behind the board.
 * Per-net meshes are made once at start-up (two draw calls a frame for the whole board, nets
 * that are dark are dropped in the vertex shader). */
#include "raylib.h"
#include "presentation.h"
#include "../pcb/pcb.h"
#include <stdbool.h>
#include <stddef.h>

bool sensor_live_init(const PcbBoard *board); /* the sensor board, loaded (board coordinates centred) */
void sensor_live_close(void);
/* The snapshot's board, once per drawn frame (repeat calls are harmless). now: GetTime(). */
void sensor_live_update(const LabBoardIO *io,double now);
/* Inside BeginMode3D, right after one copper layer of the sensor board (raw 1 top, 32 bottom)
 * is drawn with transform at (the board's own); alpha: the board's visibility. */
void sensor_live_draw_layer(int raw,Matrix at,float alpha);
/* Inside BeginMode3D after the board: the parts layer. origin: the board's centre in the world;
 * top: the top copper's height in board coordinates; top_visible: the top layer is shown. */
void sensor_live_draw_parts(Vector3 origin,float top,float alpha,bool top_visible);
/* The power planes' extra glow (0: board not live; else 0.35..1 with the current drawn). */
float sensor_live_power(void);
/* After EndMode3D: short tags at the parts events reach (real data: the bytes written, the
 * button, the dial's number), in mono at px pixels (the show: 17; the talk: 22). */
void sensor_live_tags(Camera3D camera,Rectangle area,Vector3 origin,float top,Font mono,float fade,float px);
/* The boxes (canvas pixels) of the tags the last sensor_live_tags call drew, up to max; returns how many.
 * The talk's captions on the board's slide keep clear of them (its caption check). */
int sensor_live_tag_rects(Rectangle *out,int max);
/* The stage's status: title ("LIVE" / "NO BOARD" / ...), a line saying why or what to do,
 * the counters; level 0 no port, 1 port silent, 2 live. */
void sensor_live_status(char *title,size_t title_size,char *line,size_t line_size,char *counts,size_t counts_size,int *level);
/* UART traffic on the KitProg3's USB cable: lines received (toward the Pi) and commands sent
 * (toward the board), as fractions 0..1 along the cable from the board; returns how many. */
int sensor_live_cable(float *along,int *toward_pi,int max);
#endif

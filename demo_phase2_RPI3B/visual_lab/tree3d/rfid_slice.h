#ifndef ECE453_RFID_SLICE_H
#define ECE453_RFID_SLICE_H
/* The companion display's x/z field section at y = 0, as raw field data.
 * Computing it is the expensive part of the RFID view (1440 retarded-field
 * kernels, up to seven applications each per frame). The Pi 5 master computes
 * it with this module and ships the samples over the link; the Pi 3B+ only
 * uploads and draws them. The same module runs on the display itself when no
 * master data is arriving, so the picture is identical either way.
 * Pure model code: no raylib, no sockets. */
#include <stdbool.h>
#include "rfid_physics.h"

#define RFID_SLICE_X 40
#define RFID_SLICE_Y 3
#define RFID_SLICE_Z 36
#define RFID_SLICE_CELLS (RFID_SLICE_X*RFID_SLICE_Z)
#define RFID_SLICE_ARROWS 132 /* every third cell, x = 3..36 by z = 3..33 */
extern const float rfid_slice_low[3],rfid_slice_high[3]; /* metres */

typedef struct RfidSlice {
    bool valid;
    float wall_time;        /* RFID phase seconds this was computed for */
    double playback;        /* playback rate it was computed for */
    double physical_s;      /* model time (the deliberately nonlinear clock) */
    double peak_delta;      /* largest |load-difference B| in the section, tesla */
    float total_gradient[RFID_SLICE_CELLS]; /* |grad |B_total||, T/mm, index z*X+x */
    float delta_gradient[RFID_SLICE_CELLS]; /* |grad |B_load-difference||, T/mm */
    float arrow_x[RFID_SLICE_ARROWS],arrow_z[RFID_SLICE_ARROWS]; /* total B at the arrow cells, tesla */
} RfidSlice;

/* Requires rfp_init() to have succeeded. Allocates the kernels (about 1.9 MiB). */
bool rfid_slice_init(void);
bool rfid_slice_ready(void);
/* wall_time: seconds into the RFID phase. Unchanged inputs return immediately. */
void rfid_slice_compute(float wall_time,double playback,RfidSlice *out);
/* A source of ready-made sections (the Pi 5's precomputed field, rfid.c). While
 * one is installed and returns true, rfid_slice_compute() hands out its section
 * and evaluates nothing. NULL removes it. The Pi 3B+ never installs one. */
typedef bool (*RfidSliceSource)(float wall_time,double playback,RfidSlice *out);
void rfid_slice_set_source(RfidSliceSource source);
void rfid_slice_close(void);
#endif

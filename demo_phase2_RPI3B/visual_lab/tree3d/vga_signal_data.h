#ifndef LAB_VGA_SIGNAL_DATA_H
#define LAB_VGA_SIGNAL_DATA_H
#include <stdint.h>
/* Sampled presentation pixels, not a network protocol or a 189 MHz simulation. */
#define VGA_SCOPE_SAMPLES 1024
/* Peak-detect bins are anchored to integer pixel clocks, never to the moving
 * viewport. Sixteen clocks/bin covers the fastest RGB inspection window. */
#define VGA_SCOPE_BIN_CLOCKS 16
#define VGA_RGB_BEGIN 68.0
#define VGA_RGB_END 103.0
#define VGA_SCOPE_END 110.0
#define VGA_PIXEL_CLOCK_HZ 189000000.0
#define VGA_H_ACTIVE 1600
#define VGA_H_FRONT 64
#define VGA_H_SYNC 192
#define VGA_H_BACK 304
#define VGA_H_TOTAL 2160
#define VGA_V_ACTIVE 1200
#define VGA_V_TOTAL 1250
/* Logical brightness codes at the middle visible scanline. duty is the physical
 * GPIO bit high fraction across sampled pixels INCLUDING display blanking. */
typedef struct {
    uint32_t valid;
    /* Diagnostic cursor: 80x80 footprint, one representative row per80 rows.
     * All1600 active pixel clocks and560 blank clocks are retained per row.
     * Omitted rows are disclosed; this is not a literal slowed full frame. */
    uint32_t inspect_active,scan_active;
    uint8_t current_physical[3],current_logical[3];
    float current_volts[3];
    int scan_x,scan_y,box_x,box_y,box_w,box_h;
    int h_region; /* active/front/sync/back/vertical blank =0..4 */
    double trace_tick,scope_start_us,scope_end_us,scope_fill;
    double scope_first_tick;
    int scope_count;
    /* Logical code extrema preserve narrow analog pulses. Physical bit AND/OR
     * preserve a high/low transition even when it lasts only one pixel clock. */
    uint8_t scope[3][VGA_SCOPE_SAMPLES];
    uint8_t scope_first[3][VGA_SCOPE_SAMPLES];
    uint8_t scope_min[3][VGA_SCOPE_SAMPLES],scope_max[3][VGA_SCOPE_SAMPLES];
    uint8_t scope_bit_and[3][VGA_SCOPE_SAMPLES],scope_bit_or[3][VGA_SCOPE_SAMPLES];
    uint8_t scanline[3][VGA_SCOPE_SAMPLES];
    float duty[3][6];
    float mean_volts[3],peak_volts[3];
} VgaTelemetry;
#endif

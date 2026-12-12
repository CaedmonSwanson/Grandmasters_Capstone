/* vga_signal.h - the VGA adapter as the show models it: its 18 GPIO bits, LEDs and resistor ladders
 * (from the adapter's own PCB and schematic), the raster the scope samples from a frame at the
 * system tour's 68-110 s, and the scope picture the second display draws. Both programs compile it
 * (vga_signal.c); voltages are the resistor network's, computed, not measured. */
#ifndef LAB_VGA_SIGNAL_H
#define LAB_VGA_SIGNAL_H
#include "raylib.h"
#include "presentation.h"
#include "vga_signal_data.h"
#include <stdbool.h>
typedef struct {
    int channel,bit,gpio,pin,component;
    float x,y; /* Centered native PCB millimetres, same frame as pcb_load. */
} VgaLed;
extern const VgaLed vga_leds[18];
extern const int vga_gpio_pins[3][6];
extern const double vga_dac_resistors[6];
const char *vga_header_name(int physical_pin);
int vga_header_gpio(int physical_pin);
Vector2 vga_header_position(int physical_pin);
/* 0=R,1=G,2=B; -1 outside the 15/10/10-second color inspections. */
int vga_signal_channel(double system_time);
/* 0=red,1=green,2=blue,3=full RGB; -1 outside raster inspection. */
int vga_signal_segment(double system_time);
double vga_signal_segment_begin(int segment);
Color vga_signal_color(double system_time);
bool vga_signal_scope_active(double system_time);
/* The talk's vga_adapter loop (SYSTEM 103 to 110, played again and again): its play `loop` (0 the
 * first) shows one pass in the order all three colours, red, green, blue, then again. Given the loop's
 * SYSTEM time, returns the time of that pass to show (red 68-83, green 83-93, blue 93-103, all 103-110,
 * fitted to the loop's 7 s); *rate: its seconds a second of the loop. */
double vga_signal_cycle_time(int loop,double system_time,double *rate);
/* A 6-bit logical code as the model's board gets it on its six GPIO bits: reversed for the reversed
 * board, as it is for the corrected one (vga_signal_set_board). */
unsigned vga_reverse6(unsigned code);
double vga_dac_voltage(unsigned physical_code);   /* that board's colour line, into 75 ohm */
double vga_active_fraction(void);
bool vga_signal_net_active(const char *net,const VgaTelemetry *v);
bool vga_signal_led_on(int channel,int bit,const VgaTelemetry *v);
void vga_signal_sample_raster(Image image,double system_time,VgaTelemetry *out);
/* The same without the whole-frame statistics (left 0), for a caller that supplies them. */
void vga_signal_sample_raster_window(Image image,double system_time,VgaTelemetry *out);
/* The raster cursor and its read-out ("ACTIVE PIXELS / X0752 Y0040 / R10 G18 B08") at the lower left,
 * on the show's band, which sits on the scene's strip. */
void vga_signal_draw_cursor(const VgaTelemetry *v,int channel,Font mono);
/* The same for the talk, whose slides hide that strip (SYSTEM_HIDE_HUD): the read-out's backing is
 * fitted to its words instead of the band, so no lone bar crosses the scene. */
void vga_signal_draw_cursor_fitted(const VgaTelemetry *v,int channel,Font mono);
void vga_signal_sample_image(Image image,VgaTelemetry *out);
void vga_signal_draw_scope(const LabSnapshot *snapshot,int width,int height,Font body,Font mono);
/* The adapter board this display drives (LAB_BOARD_* of output_map.h): behind the knob
 * vga.model_follows_board (original 0) the 3D adapter, its LEDs, the GPIO words and the scope's bit
 * traces are then that board's (deck_hw.md 2.10); the voltages are the same on both boards. Before any
 * call, and with the knob at 0, the model is the reversed board it was drawn from. The Pi 5 calls it
 * once after lab_output_init, the Pi 3B+ at start and whenever the peer's board changes. */
void vga_signal_set_board(int board);
#endif

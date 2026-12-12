#ifndef LAB_CIRCUIT_MODEL_H
#define LAB_CIRCUIT_MODEL_H
#include <stdbool.h>
#include <stddef.h>
/* Hardware values are transcribed from native SchDoc components and PcbDoc
 * pad/net membership. See circuit_sources.txt for the unresolved feedback BOM.
 * This is an educational ideal circuit model, not a TI silicon macro-model. */
typedef struct {
    double input_v, target_v, l_h, c_f, cap_esr_ohm, switching_hz;
    double softstart_s, ldo_v, top_as_exported_ohm, bottom_as_exported_ohm;
} CircuitPowerDesign;
typedef struct {
    double time_s, input_v, v5_v, v3_v, i5_a, i3_a;
    bool recorded;
} CircuitPowerObservation;
typedef struct {
    double switch_v, inductor_a, capacitor_a, output_v, duty;
    double inductor_pp_a, capacitor_ripple_pp_v, esr_ripple_pp_v;
} CircuitSwitchSample;
const CircuitPowerDesign *circuit_power_design(void);
CircuitSwitchSample circuit_switch_sample(double seconds,double load_a);
double circuit_exported_feedback_v(void);
double circuit_ldo_heat_w(double input_v,double output_v,double load_a);
double circuit_capacitor_droop_v(double delta_a,double seconds);
CircuitPowerObservation circuit_power_envelope(double seconds);
/* Feed samples from a future hardware adapter, or import a CSV trace today.
 * CSV: time_s,vin_v,v5_v,v3_v,i5_a,i3_a. First sample can be a header.
 * Samples must be finite and monotonically increasing. No inferred values are
 * inserted into a recording; interpolation is explicit at query time. */
bool circuit_power_feed(CircuitPowerObservation sample);
bool circuit_power_load_csv(const char *path);
const char *circuit_power_trace_error(void);
void circuit_power_clear_trace(void);
size_t circuit_power_trace_count(void);
double circuit_power_trace_duration(void);
CircuitPowerObservation circuit_power_observe(double seconds);
/* UART wire levels: start=0, eight data bits LSB first, stop=1. */
int circuit_uart_level(unsigned char byte,int bit_position);
#endif

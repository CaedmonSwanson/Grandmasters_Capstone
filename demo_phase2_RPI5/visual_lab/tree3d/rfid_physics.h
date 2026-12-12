#ifndef ECE453_RFID_PHYSICS_H
#define ECE453_RFID_PHYSICS_H
#include <stdbool.h>
#include <stdint.h>
#include "rfid_model.h"

/* All coordinates metres, time seconds, magnetic fields tesla; phasors are peak. */
#define RFP_C 299792458.0
#define RFP_MU0 1.25663706212e-6
#define RFP_DELAY_BINS 128
#define RFP_DELAY_STEP_S 1.0e-11 /* 10 ps; delays rounded UP, never acausal */
#define RFP_KERNEL_TERMS 48
#define RFP_ANIMATION_SECONDS 64.0

typedef struct { double x,y,z; } RfpVec3;
typedef struct { double re,im; } RfpComplex;
typedef enum {
    RFP_STARTUP_FRONT, RFP_RING_UP, RFP_ENERGIZE, RFP_COMMAND,
    RFP_TURNAROUND, RFP_FIRST_BITS, RFP_REPLY, RFP_COMPLETE,
    RFP_LOAD_FRONT /* appended to preserve previous enum values */
} RfpStage;
typedef struct {
    double wall_s,physical_s,physical_rate; /* physical seconds per wall second */
    double tx_cells,rx_cells;
    int complete_data_bits,complete_coded_bits,complete_bytes;
    RfpStage stage;
} RfpTime;
typedef struct {
    double carrier_hz,subcarrier_hz,bit_s;
    double reader_l_h,reader_r_ohm,reader_c_f;
    double tag_l_h,tag_r_ohm,tag_c_f,tag_load_off_ohm,tag_load_on_ohm;
    double mutual_h,coupling_k,source_peak_v,tag_height_m;
    double reader_outer_m,reader_turn_pitch_m,tag_outer_radius_m,tag_turn_pitch_m;
    int reader_turns,tag_turns;
    double startup_tau_s,load_edge_s,coupling_delay_s;
    double tx_start_s,tx_end_s,last_tx_pause_end_s,frame_delay_s,rx_start_s,rx_end_s;
    double load_front_start_s,load_front_end_s;
} RfpParameters;
typedef struct {
    RfpComplex reader_a,tag_a,reflected_ohm,input_ohm,tag_terminal_v;
    double input_w,reader_loss_w,tag_coil_loss_w,tag_load_w;
} RfpPhasor;
typedef struct {
    double physical_s,source_v,reader_a,tag_a,reader_da_dt,tag_da_dt;
    double reader_reference_a,tag_reference_a,reader_reference_da_dt,tag_reference_da_dt;
    double reader_no_tag_a,reader_no_tag_da_dt;
    double tag_emf_v,tag_terminal_v;
    double carrier_envelope,load_gate,load_switch,load_ohms;
    double reflected_ohms,reflected_reactance_ohms;
    double receive_v; /* ideal coherent carrier rejection, 1-ohm input-current sense, volts */
    double receive_amplitude_v; /* fundamental subcarrier peak at that same virtual sense point */
    double rx_cells;
} RfpState;
typedef struct {
    RfpVec3 reader_t,tag_t,total_t;
    RfpVec3 reference_t,delta_t; /* same powered tag, load modulation disabled; total-reference */
    RfpVec3 no_tag_t,tag_effect_t; /* reader alone at same source voltage; total-no_tag */
} RfpField;
typedef struct {
    uint8_t delay,source; /* 0 reader, 1 tag */
    float near[3],radiation[3]; /* mu0/(4pi) dl cross R / R^3 and / (c R^2) */
} RfpKernelTerm;
typedef struct {
    uint16_t count;
    RfpKernelTerm term[RFP_KERNEL_TERMS];
} RfpKernel;
typedef struct {
    double physical_s;
    double current[2][RFP_DELAY_BINS],derivative[2][RFP_DELAY_BINS];
    double reference[2][RFP_DELAY_BINS],reference_derivative[2][RFP_DELAY_BINS];
    double no_tag[RFP_DELAY_BINS],no_tag_derivative[RFP_DELAY_BINS];
} RfpPreparedFrame;

bool rfp_init(const RfidModel *protocol); /* NULL constructs the existing example frame */
const RfpParameters *rfp_parameters(void);
RfpPhasor rfp_phasor(double load_ohms);
RfpTime rfp_timeline(double wall_s); /* clamps to 0..64 */
double rfp_load_view_blend(double wall_s); /* eased inspection blend, not physical gain */
const char *rfp_stage_name(RfpStage stage);
RfpState rfp_state(double physical_s);
RfpField rfp_field(RfpVec3 metres,double physical_s); /* exact segment retardation, slow reference */
bool rfp_kernel_init(RfpKernel *kernel,RfpVec3 metres); /* false beyond 0.38m delay domain */
void rfp_prepare_frame(RfpPreparedFrame *frame,double physical_s);
/* Same physical envelope/load/derivatives, carrier phase offset only; no future samples.
 * RMS magnitude = sqrt((|B_phase0|^2 + |B_quadrature|^2)/2).
 * This is a local frozen-envelope carrier RMS, not a future-time cycle integral. */
void rfp_prepare_phase(RfpPreparedFrame *frame,double physical_s,double phase_offset_rad);
void rfp_prepare_quadrature(RfpPreparedFrame *frame,double physical_s);
/* Counterfactual held load, 0=off and 1=on, same physical envelopes and carrier
 * phase offset; load derivative is zero. For explicitly labeled subcarrier RMS,
 * weight off/on carrier RMS squares by 1-duty/duty; duty = .5*Manchester gate. */
void rfp_prepare_load_phase(RfpPreparedFrame *frame,double physical_s,double phase_offset_rad,double forced_switch);
RfpField rfp_kernel_apply(const RfpKernel *kernel,const RfpPreparedFrame *frame);
RfpField rfp_kernel_field(const RfpKernel *kernel,double physical_s); /* cached prepared frame */
RfpVec3 rfp_static_loop_field(double radius_m,double z_m,int segments,double current_a);

/* ---- Support for the precomputed ("baked") field, tools/rfid_bake.c ----------
 * Read-only views of the model above; nothing here changes what it computes. */
/* Identifies the model INPUTS: literal parameters, protocol bits, constants and a
 * few derived values rounded to nine digits. Never the raw derived doubles: the
 * Mac's and the Pi's compilers fuse multiply-adds differently, so those can
 * differ in their last bits between the machine that bakes and the one that plays. */
#define RFP_MODEL_REVISION 1 /* raise by hand when the physics changes in a way the inputs do not show */
uint64_t rfp_fingerprint(void);
int rfp_segment_count(void);
void rfp_segment(int index,RfpVec3 *mid,RfpVec3 *dl,int *source); /* source 0 reader, 1 tag */
/* The coefficients of one straight piece, exactly as the kernels sum them. */
void rfp_segment_coefficients(RfpVec3 mid,RfpVec3 dl,RfpVec3 at,RfpVec3 *near,RfpVec3 *radiation,double *delay_s);
typedef struct { double current[2],derivative[2],reference[2],reference_derivative[2]; } RfpCurrents;
/* Both loop currents at one instant; arguments as rfp_prepare_load_phase (forced_switch < 0: the real load). */
void rfp_currents(double physical_s,double phase_offset_rad,double forced_switch,RfpCurrents *out);
#endif

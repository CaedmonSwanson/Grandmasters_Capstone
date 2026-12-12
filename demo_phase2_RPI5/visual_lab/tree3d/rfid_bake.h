#ifndef ECE453_RFID_BAKE_H
#define ECE453_RFID_BAKE_H
/* The precomputed ("baked") RFID field: file format, reader, and the display
 * rules the bake tool shares with the live view.
 *
 * tools/rfid_bake.c evaluates the model of rfid_physics.c on the development
 * machine for every display frame of the 64-second phase (70 a second) and
 * writes one file per resolution level, visual_lab/assets/rfid_bake/field_L<n>.rfb.
 * rfid.c then only looks a frame up, uploads an 8-bit volume when the frame
 * names a different one, and ray-marches it; no field arithmetic runs on the Pi.
 *
 * Frames reuse stored volumes: a row names a volume and a level offset, so a
 * still picture whose brightness changes, an exact loop and a near-loop cost one
 * volume per distinct picture. Only the two slow-motion propagation scenes hold
 * a volume for every frame.
 *
 * Little-endian, fixed-width, naturally aligned: the same bytes on the Mac that
 * bakes and the Pi that plays. Pure C, no raylib. */
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rfid_model.h"
#include "rfid_slice.h"

#define RFB_MAGIC "RFBAKE01"
#define RFB_VERSION 3
#define RFB_FRAMES_PER_SECOND 70
enum { RFB_R8LOG=0,   /* one byte a voxel: log10 level, one quadrant, mirrored by the sampler */
       RFB_LEGACY=1 };/* float32 gradient on the full grid: today's linear interpolation, for comparison only */
enum { RFB_TOTAL=0,RFB_LOAD=1 }; /* the two views the cloud crossfades */

typedef struct {
    char magic[8];
    uint32_t version,header_bytes;
    uint64_t fingerprint;        /* rfb_fingerprint() of the model that was baked */
    uint64_t file_bytes;
    uint32_t fps,frame_count;
    uint32_t stored[3],full[3];  /* texels in a volume; nodes of the whole grid */
    float low[3],high[3];        /* the whole box, metres, relative to the reader coil */
    uint32_t encoding,mirrored;  /* mirrored: x and y hold one quadrant */
    float code_range;            /* R8LOG: decades between code 0 and code 255 */
    float tolerance;             /* decades a reused volume may differ from its frame */
    float delay_step_ps;         /* arrival-time rounding used for the volumes */
    uint32_t antenna_pieces;     /* straight pieces per side of the reader coil used for the volumes */
    uint32_t volume_count,volume_bytes;
    uint32_t line_set_count,section_count;
    uint64_t volumes_offset,frames_offset,arrows_offset,sections_offset,line_index_offset,line_data_offset,line_data_bytes;
    double bake_seconds;
    char note[96];               /* the command line that made it */
} RfbHeader;

typedef struct {
    double physical_s;           /* model time of this frame */
    int32_t volume[2];           /* stored volume per view; -1: nothing visible */
    float offset[2];             /* R8LOG: level = stored level + offset (decades relative to the scale top).
                                    LEGACY: level = log10(stored * 10^offset) */
    float top[2];                /* scale tops of both views, T/mm */
    float peak[2];               /* largest gradient of both views, T/mm */
    float delta_reference;       /* tesla; what rfid_delta_reference() publishes */
    float load_blend;            /* 0 total field .. 1 load-difference view */
    float march_low[2][3],march_high[2][3]; /* box holding everything visible, metres */
    int32_t line_set;            /* -1: no field lines */
    float line_scale;            /* field of this frame / field the set was traced in; negative: arrowheads reversed */
} RfbFrame;

/* Field lines of one traced pattern: polylines of {x,y,z,strength}. Positions
 * are the box mapped onto -32767..32767; strength is 100*log10(|B| in tesla) of
 * the step that ends at the point. */
typedef struct { uint64_t offset;uint32_t lines,points; } RfbLineSet;
typedef struct { uint16_t points;int8_t direction;uint8_t reserved; } RfbLineHead;
typedef struct { int16_t x,y,z,strength; } RfbLinePoint;

/* One of the 216 arrows: direction*127; bit 7 of visible is the sign of Bz
 * (set: positive), the rest is visibility*127. A zero direction draws nothing. */
#define RFB_ARROWS 216
typedef struct { int8_t x,y,z;uint8_t visible; } RfbArrow;

/* The companion display's section, as rfid_slice_compute() returns it. The two
 * gradient blocks are 16-bit logarithms: code = (log10(T/mm)+RFB_SECTION_FLOOR)*RFB_SECTION_STEPS, 0 = zero. */
#define RFB_SECTION_FLOOR 33.0
#define RFB_SECTION_STEPS 1820.0
typedef struct {
    double peak_delta;
    float arrow_x[RFID_SLICE_ARROWS],arrow_z[RFID_SLICE_ARROWS];
    uint16_t total[RFID_SLICE_CELLS],delta[RFID_SLICE_CELLS];
} RfbSection;

/* ---- display rules shared by the bake tool and the live view --------------------
 * RFV_DISPLAY_REVISION must be raised by hand whenever these rules, or the copies
 * of them the live path in rfid.c still carries, change: it is part of the
 * fingerprint, so an old bake is then refused instead of shown. */
#define RFV_DISPLAY_REVISION 1
#define RFV_BOX_LOW {-.039f,-.039f,-.031f}
#define RFV_BOX_HIGH {.039f,.039f,.043f}
#define RFV_LOG_SPAN 3.0f           /* decades of gradient the cloud shows below its scale top */
#define RFV_GRADIENT_PER_FIELD .3f  /* scale top in T/mm for a field scale in T */
#define RFV_LINE_SEEDS 32
#define RFV_LINE_STEPS 210
#define RFV_LINE_STEP_M .00075
static inline float rfv_ease(float x){x=fmaxf(0,fminf(1,x));return x*x*(3-2*x);}
/* How far the cloud's scalar has moved from the instantaneous field towards the
 * carrier RMS, and on towards the subcarrier average: from the model time one
 * (nominal 60 Hz) display frame covers. */
static inline void rfv_blends(double physical_rate,double playback,double rx_cells,float *rms,float *average){
    double per_frame=physical_rate*fmax(playback,1)/60;
    *rms=rfv_ease((float)(log10(fmax(1e-15,per_frame*RFID_CARRIER_HZ))+.95)/1.05f);
    *average=rx_cells>=0?rfv_ease((float)(log10(fmax(1e-15,per_frame*RFID_SUBCARRIER_HZ))+.95)/1.05f):0;
}
/* Field scale of the total view: ramps with the start-up, then fixed at 100 uT. */
static inline float rfv_total_reference(double physical_s){
    return physical_s<1e-6?(float)fmin(1e-4,fmax(1e-12,1e-10*pow(physical_s/.2e-9,2))):1e-4f;
}
/* Field scale of the load-difference view: follows its own peak. */
static inline float rfv_delta_reference(double peak_delta){return (float)fmax(1e-12,1.2*peak_delta);}

/* ---- reader ---------------------------------------------------------------------- */
typedef struct RfbFile RfbFile;
uint64_t rfb_fingerprint(void); /* rfp_init() must have succeeded */
/* Reads and checks the header, then loads the rest on a background thread so the
 * caller never waits on the card. NULL with a reason when the file is missing,
 * damaged, or baked from a different model. */
RfbFile *rfb_open(const char *path,char *reason,size_t reason_size);
bool rfb_ready(RfbFile *file);                     /* the whole file is in memory */
bool rfb_wait(RfbFile *file,double seconds);       /* blocks up to that long; true when ready */
bool rfb_failed(RfbFile *file);
double rfb_load_seconds(RfbFile *file);
void rfb_close(RfbFile *file);
const RfbHeader *rfb_header(const RfbFile *file);
/* Everything below requires rfb_ready(). */
const RfbFrame *rfb_frame(const RfbFile *file,int index);
const void *rfb_volume(const RfbFile *file,int volume);
const RfbArrow *rfb_arrows(const RfbFile *file,int frame);
const RfbSection *rfb_section(const RfbFile *file,int frame);
const RfbLineSet *rfb_line_set(const RfbFile *file,int set,const uint8_t **data,size_t *bytes); /* bytes: line data from there to its end */
#endif

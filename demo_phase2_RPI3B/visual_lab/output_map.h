#ifndef LAB_OUTPUT_MAP_H
#define LAB_OUTPUT_MAP_H
/* What each CRT's adapter board receives for every 8-bit colour value:
 *
 *   8-bit value -> master curve -> red/green/blue curve -> 6-bit DAC level -> board bit order
 *
 * The result is one table per channel, 256 entries, each the 6-bit code put
 * on that channel's six bus pins. With identity curves the level is the 8-bit
 * value's top six bits (v >> 2), exactly the encoding the CRTs always had.
 *
 * Boards: the "corrected" board has bit 0 (lowest GPIO of a channel) as its
 * least significant resistor; the "reversed" board has the six resistor
 * weights in the opposite order, so the six bits are sent reversed.
 *
 * Pure C, no raylib: shared by both programs, the link and the tests. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { LAB_BOARD_CORRECTED=0, LAB_BOARD_REVERSED=1 };
const char *lab_board_name(int board);      /* "corrected" / "reversed" */
int lab_board_parse(const char *text);      /* LAB_BOARD_*, or -1 */
unsigned lab_reverse6(unsigned code);

enum { LAB_CURVE_MASTER=0, LAB_CURVE_RED, LAB_CURVE_GREEN, LAB_CURVE_BLUE, LAB_CURVE_COUNT };
/* How the curve leaves a point (its "out" side, towards the next point) or
 * arrives at it (its "in" side, from the previous point). A segment between
 * two points is shaped by the left point's out mode and the right point's in mode.
 *   SMOOTH  tangent from the neighbours (a smooth spline through the points)
 *   LINEAR  straight towards the other point
 *   EASE    flat at the point (eases in/out of it: round tops and feet)
 *   QUAD    steep at the point: the sharp end of a parabola (EASE out + QUAD in = x^2)
 *   BEZIER  a handle the editor can drag
 *   STEP    hold: out = keep this level until the next point, in = jump to this level at once
 *   WAVE    a wiggle that grows out of / into the point
 *   BOUNCE  bounces off this point's level */
enum { LAB_SEG_SMOOTH=0, LAB_SEG_LINEAR, LAB_SEG_EASE, LAB_SEG_QUAD, LAB_SEG_BEZIER, LAB_SEG_STEP, LAB_SEG_WAVE, LAB_SEG_BOUNCE, LAB_SEG_COUNT };
const char *lab_seg_name(int mode);         /* "smooth", "linear", ... (files, link, UI) */
int lab_seg_parse(const char *text);        /* LAB_SEG_*, or -1 */

#define LAB_CURVE_MAX_POINTS 24
#define LAB_CURVE_MIN_GAP (1.0f/255.0f)     /* points stay at least one input step apart */
typedef struct {
    float x,y;                  /* input and output, 0..1; x increasing. Any point may sit anywhere:
                                 * before the first point and after the last the curve is flat. */
    uint8_t in,out;             /* LAB_SEG_* */
    float in_dx,in_dy;          /* BEZIER handles, relative to the point: in_dx <= 0 */
    float out_dx,out_dy;        /*                                         out_dx >= 0 */
} LabCurvePoint;
typedef struct { int count; LabCurvePoint p[LAB_CURVE_MAX_POINTS]; } LabCurve;
typedef struct { LabCurve c[LAB_CURVE_COUNT]; } LabCurves;

void lab_curve_identity(LabCurve *c);
void lab_curves_identity(LabCurves *c);
bool lab_curve_is_identity(const LabCurve *c);
bool lab_curves_is_identity(const LabCurves *c);
bool lab_curves_equal(const LabCurves *a,const LabCurves *b);
/* Makes any curve valid: finite values in 0..1, sorted, one input step apart, modes, handles. */
void lab_curve_sanitize(LabCurve *c);
/* The curve's output for input x (both 0..1); the output is clamped to 0..1. */
float lab_curve_eval(const LabCurve *c,float x);
/* A new point at (x,y), or one input step beside a point already at that input; the
 * curve stays sorted. Its index, or -1 when the curve is full. */
int lab_curve_insert(LabCurve *c,float x,float y);
bool lab_curve_remove(LabCurve *c,int index);   /* any point, while more than two remain */
/* Drags point index to (x,y) anywhere in 0..1, past other points too: the curve
 * re-sorts and the point's new index is returned. Dropped onto another point it
 * sits one input step beside it. lab_curve_move is the same without the index. */
int lab_curve_drag(LabCurve *c,int index,float x,float y);
void lab_curve_move(LabCurve *c,int index,float x,float y);
/* The tangent handle a side currently has, whatever its mode (relative to the
 * point): what the editor draws, and the start of a BEZIER handle. */
void lab_curve_handle(const LabCurve *c,int index,bool out,float *dx,float *dy);
/* Sets a side's mode; switching to BEZIER starts the handle at the current tangent. */
void lab_curve_set_mode(LabCurve *c,int index,bool out,int mode);

/* codes[channel][value]: the 6-bit code for the board's pins (channel 0 red, 1 green, 2 blue). */
void lab_output_codes(const LabCurves *curves,int board,uint8_t codes[3][256]);
/* The 8-bit value after the curves (before the 6-bit level), for the editor's read-out. */
int lab_output_value(const LabCurves *curves,int channel,int value);

/* Text form, one line per curve:  master 0:0:smooth:smooth 0.5:0.8:ease:quad 1:1:smooth:smooth
 * A BEZIER side adds its handle: x:y:in:out:in_dx:in_dy:out_dx:out_dy. Lines may be
 * joined with ';' (one-line form for the link). Unknown lines are ignored. */
size_t lab_curves_format(const LabCurves *curves,char *out,size_t size,bool one_line);
bool lab_curves_parse(const char *text,LabCurves *curves);
#endif

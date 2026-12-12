#ifndef LAB_TEST_PATTERNS_H
#define LAB_TEST_PATTERNS_H
/* Colour tests on both CRTs, from the TESTS tab of the CURVES window on the Pi 5:
 * the earlier demo's make color R,G,B / color_ramp / color_sweep / color_bars
 * (~/Desktop/ece453_demo_pi5/chess_engine/demo/pi5/crt_test.c), drawn the same way.
 * Levels are the DAC's 6-bit levels 0..63, drawn as level<<2 on every physical
 * pixel and shown through the board's encoding only: no curves, no overlay, no
 * pointer. Both displays hold the test until Esc ends it (output_control.h). */
#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>

enum { LAB_TEST_NONE, LAB_TEST_SOLID, LAB_TEST_RAMP, LAB_TEST_SWEEP, LAB_TEST_BARS, LAB_TEST_KINDS };
/* RAMP and SWEEP: which channel carries the levels. CYCLE: red, green, blue, then
 * all three (grey), LAB_TEST_HOLD_SECONDS each, as the earlier demo did by default. */
enum { LAB_TEST_CYCLE=-1, LAB_TEST_RED=0, LAB_TEST_GREEN=1, LAB_TEST_BLUE=2, LAB_TEST_ALL=3 };
#define LAB_TEST_HOLD_SECONDS 5.0

typedef struct {
    int kind;      /* LAB_TEST_* */
    int channel;   /* RAMP, SWEEP: LAB_TEST_CYCLE or LAB_TEST_RED..LAB_TEST_ALL */
    int level[3];  /* SOLID: R, G, B, each 0..63 */
} LabTest;

/*   SOLID  every pixel R,G,B                                   (make color R,G,B)
 *   RAMP   0,1,2,...,63 repeating, one level per pixel column  (make color_ramp)
 *   SWEEP  0,1,0,2,...,0,63 repeating (126 columns)            (make color_sweep)
 *   BARS   8 colour bars, 64 grey steps, grid, border, a moving dot (make color_bars) */
const char *lab_test_name(int kind);            /* "solid" "ramp" "sweep" "bars" ("off" for NONE) */
const char *lab_test_title(int kind);           /* "SOLID COLOR" "COLOR RAMP" "DAC SWEEP" "COLOR BARS" */
/* The link's text form: "<name> <channel> <r> <g> <b>", e.g. "ramp -1 0 0 0", "solid 0 5 5 5".
 * Parse is strict (false and *t untouched on anything malformed or out of range). */
void lab_test_format(const LabTest *t,char *out,size_t size);
bool lab_test_parse(const char *text,LabTest *t);
/* RAMP/SWEEP `elapsed` seconds in: the channel shown (LAB_TEST_RED..LAB_TEST_ALL). */
int lab_test_phase(const LabTest *t,double elapsed);
/* One frame into the bound target, width x height physical pixels (it clears it). */
void lab_test_draw(const LabTest *t,double elapsed,int width,int height);
/* One line for the log and the window, e.g. "COLOR RAMP 0..63, GREEN" or "SOLID COLOR 5,5,5"
 * (user-facing text is American spelling, as on the video's "Color Test" title card). */
void lab_test_describe(const LabTest *t,double elapsed,char *out,size_t size);
#endif

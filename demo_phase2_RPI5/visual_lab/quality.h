#ifndef LAB_QUALITY_H
#define LAB_QUALITY_H
#include <stdbool.h>
/* Named picture-quality settings ("knobs") for the optimized display.
 *
 * Code asks for a knob by name and passes its ORIGINAL value: what the program
 * did before the knob existed.
 *
 *     float scale=lab_quality("rfid.scene_scale",1.0f);
 *
 * With no settings file, or with "preset = original", every knob returns its
 * original value and the picture is exactly the unoptimized one. The tuned
 * values live in config/quality.conf, one "name = value" per line.
 *
 * Sources, later ones win:
 *   the original value given in the code
 *   config/quality.conf, or the file named by LAB_QUALITY_FILE
 *   LAB_QUALITY="name=value,name=value"      (for experiments and benchmarks)
 * LAB_QUALITY_PRESET=original forces the originals whatever the file says.
 *
 * The file is re-read when it changes (checked once a second), so values can be
 * tuned over SSH while the show runs. lab_quality_toggle_original() flips the
 * whole picture between tuned and original for a live comparison.
 *
 * Render thread only. A lookup is a short scan of a small table: fetch a knob
 * once per frame or per pass, not inside per-object loops. */
void lab_quality_init(const char *path);   /* NULL: config/quality.conf */
float lab_quality(const char *name,float original);
bool lab_quality_poll(double now_seconds); /* once a frame; true when any value changed */
unsigned lab_quality_generation(void);     /* increases whenever values change: rebuild cached resources when it moves */
void lab_quality_toggle_original(void);
bool lab_quality_is_original(void);
void lab_quality_log(void);                /* every knob used so far: name, current value, original value */
#endif

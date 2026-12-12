#ifndef LAB_CHESS_MODELS_H
#define LAB_CHESS_MODELS_H
#include "raylib.h"
#include <stdbool.h>

/* Downloaded CC0 GLB meshes, normalized once to a one-unit base diameter,
 * centered on XY with their feet at Z=0. Call after opening a GL context. */
bool chess_models_init(void);
/* opacity fades the whole presentation. Solid mode uses a 25%-alpha shell
 * plus welded crease/silhouette strokes; wire mode omits only the shell. */
void chess_models_draw(char piece, Vector3 base, float diameter, float opacity, bool wire);
/* Strokes as one GPU-instanced shape instead of two immediate cylinders per
 * edge: same edges, radii and colours (stroke.instanced). With that on, a
 * piece whose wide stroke is under simple_px pixels across uses four-sided
 * prisms without end caps (stroke.simple_px). Set once a frame. */
void chess_models_strokes(bool instanced,float simple_px,bool ribbon); /* ribbon: under simple_px, bands facing the eye (stroke.ribbon) */
/* Measurement only (debug.skip_parts 512: strokes, 1024: shells). Set once a frame. */
void chess_models_debug_skip(int mask);
float chess_models_height(char piece, float diameter);
void chess_models_close(void);
#endif

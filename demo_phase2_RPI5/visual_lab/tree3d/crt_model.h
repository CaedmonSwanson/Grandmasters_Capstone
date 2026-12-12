#ifndef LAB_CRT_MODEL_H
#define LAB_CRT_MODEL_H
#include "raylib.h"
#include <stdbool.h>

/* Generic downloaded CRT stand-in for the KDS1911; see asset ATTRIBUTION.txt.
 * World coordinates are millimetres, Z up. center is the FOOT centre.
 * At scale=1 the cabinet is 400mm wide, facing -Y. yaw is radians about Z.
 * The supplied texture must be a RenderTexture's .texture (Y-inverted).
 * No UI, camera, phase timing or screen capture is owned by this module. */
typedef struct {
    Vector3 center, normal, right, up;
    float width, height;
    Vector3 corners[4]; /* top-left, top-right, bottom-right, bottom-left */
} CrtScreen;

bool crt_model_init(void);
void crt_model_draw(Vector3 center,float scale,float yaw,Texture2D frozen_tree,
                    float opacity,double time);
CrtScreen crt_model_screen(Vector3 center,float scale,float yaw);
/* Exact on-axis framing distance for a vertical field of view in degrees. */
float crt_model_screen_distance(CrtScreen screen,float vertical_fov_degrees);
void crt_model_close(void);
#endif

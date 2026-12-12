#ifndef LAB_CAMERA_CONTROL_H
#define LAB_CAMERA_CONTROL_H
#include "raylib.h"
/* Drag deltas are fractions of the view span; accumulated world_pan moves
 * eye and orbit target together. Legacy pan_x/y remain for projection tests. */
typedef struct { float orbit_x,orbit_y,zoom,pan_x,pan_y; Vector3 world_pan; } LabCameraOffset;
void lab_camera_set_pan(float x,float y);
void lab_camera_set_offset(LabCameraOffset offset);
void lab_camera_pan(LabCameraOffset *offset,float dx,float dy);
Camera3D lab_camera_apply(Camera3D camera);
LabCameraOffset lab_camera_return(LabCameraOffset from,double elapsed);
/* Whole-object visibility for the view being drawn. lab_view_begin() captures
 * the matrices in use: call it inside BeginMode3D, after any projection
 * override. lab_view_box() is false only when the box lies entirely beyond one
 * side of the view volume, so skipping the object cannot change a pixel; with
 * the knob scene.cull at 0 (original) it is always true.
 * lab_view_pixels_per_mm() is the on-screen size of a millimetre at a point. */
void lab_view_begin(float viewport_height);
bool lab_view_box(Vector3 low,Vector3 high);
float lab_view_pixels_per_mm(Vector3 point);
/* A per-object detail switch with hysteresis. It becomes "small" when scale
 * falls below threshold, as a plain comparison would, and leaves it only once
 * scale is 15 % above it, so an object near the threshold under a slowly
 * moving camera or user drag does not flip on every frame. The state carries
 * over only while the scale moves continuously (under a fifth of the
 * threshold since the object was last drawn); after a seek, a jump or a
 * paused capture it is the plain comparison. Threshold 0: never small. */
typedef struct { float scale; bool small; } LabDetail;
bool lab_view_small(LabDetail *detail,float scale,float threshold);
#endif

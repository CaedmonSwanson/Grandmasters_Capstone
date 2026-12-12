#ifndef LAB_DISPLAY_REDIRECT_H
#define LAB_DISPLAY_REDIRECT_H
/* Force-included (-include) for renderer sources only, never for display.c.
 * It routes the calls that place drawing on a render target through
 * visual_lab/display.c, so that a scene can be drawn into a rectangle of a
 * larger target as if that rectangle were a target of its own
 * (lab_display_begin_region: the 3D scene straight into the canvas, without a
 * target and a full-screen copy of its own). Outside such a region every one
 * of them does exactly what the original does. Signatures are identical, so
 * the library headers' own prototypes become the shims' prototypes and no
 * renderer source needs editing. */
#define rlViewport lab_region_viewport
#define rlScissor lab_region_scissor
#define BeginScissorMode lab_region_begin_scissor
#define glGetIntegerv lab_region_get_integerv
#endif

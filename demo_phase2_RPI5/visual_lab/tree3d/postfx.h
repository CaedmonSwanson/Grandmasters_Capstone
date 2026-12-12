#ifndef LAB_POSTFX_H
#define LAB_POSTFX_H
#include "raylib.h"
#include <stdbool.h>
bool lab_glow_init(int width,int height);
void lab_glow_present(RenderTexture2D source,RenderTexture2D destination,float strength);
void lab_glow_close(void);
void lab_color_present(RenderTexture2D source,RenderTexture2D destination,Color channel);
/* pipeline.mono_in_canvas (scenes_b): the raster inspection's channel picture made in the canvas pass itself.
 * lab_glow_mono(&colour) makes the next lab_glow_present write it (NULL: full colour); the canvas pass's 2D
 * drawing goes between lab_mono_ui_begin and lab_mono_ui_end. */
bool lab_glow_can_mono(void);
void lab_glow_mono(const Color *channel);
void lab_mono_ui_begin(Color channel);
void lab_mono_ui_end(void);
/* A render target with no depth buffer, for passes that only draw in 2D. */
RenderTexture2D lab_color_target(int width,int height);
#endif

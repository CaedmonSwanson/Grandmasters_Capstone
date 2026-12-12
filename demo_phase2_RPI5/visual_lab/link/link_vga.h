#ifndef LAB_LINK_VGA_H
#define LAB_LINK_VGA_H
/* Scope telemetry across the link. The master samples its own frame into a
 * LinkVgaCapture (15 representative scanlines of 6-bit codes plus whole-frame
 * statistics); the secondary rebuilds VgaTelemetry from it every frame with
 * the same vga_signal_sample_raster() the master runs, so both scopes show the
 * same trace without a packet per frame. */
#include "raylib.h"
#include "link_proto.h"

/* Master: reduce the sampled frame to what the raster model reads from it. */
void link_vga_from_image(Image frame,int segment,const VgaTelemetry *statistics,LinkVgaCapture *out);
/* Secondary: telemetry for system-phase time t from a received capture. */
void link_vga_telemetry(const LinkVgaCapture *capture,double system_time,VgaTelemetry *out);
#endif

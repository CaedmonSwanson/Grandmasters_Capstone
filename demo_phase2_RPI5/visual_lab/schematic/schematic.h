#ifndef VISUAL_SCHEMATIC_H
#define VISUAL_SCHEMATIC_H
#include "raylib.h"
bool sch_open(const char *board_id);
void sch_input(Rectangle viewport);
void sch_draw(Rectangle viewport, Font font);
void sch_close(void);
/* Call outside any render target, before sch_draw in the same frame: with
 * secondary.schematic_cache the sheet is drawn ahead into a cache that
 * sch_draw then copies (same pixels). Without it this does nothing. */
void sch_prepare(Rectangle viewport, Font font);
/* ---- for a caller with its own frame (the PCB VIEWER on the main CRT) ----
 * The sheets of the board opened with sch_open, and a view of one sheet through a rectangle c of
 * the caller's own coordinates: no strip, no hint line, no clipping, no input read here. */
int sch_sheet_count(void);
int sch_sheet(void);                               /* the sheet loaded now */
const char *sch_sheet_name(int index);             /* "" when out of range */
bool sch_select(int index);                        /* load that sheet */
int sch_sheet_items(void);                         /* its lines, boxes, dots and texts */
void sch_view_fit(Rectangle c);                    /* the whole sheet inside c */
void sch_view_fit_content(Rectangle c,float limit); /* what the sheet draws inside c, as Altium's Fit All
                                                       Objects (a sparse sheet fills the view); zoom <= limit */
void sch_view_pan(Vector2 delta);                  /* by a pointer movement in pixels */
void sch_view_zoom(Vector2 at,float factor,float limit); /* about a point; zoom stays in [.08, limit] */
float sch_view_scale(void);                        /* pixels per sheet unit */
/* Into the bound target: the caller's (c.x, c.y) lands on the target's (0,0); scale is target
 * pixels per caller pixel (2: a supersampled target). dark: re-inked for a dark screen instead of
 * the SchDoc's colours on paper. fonts[0..count-1]: one face at rising sizes. */
void sch_view_draw(Rectangle c,float scale,bool dark,const Font *fonts,int count);
#endif

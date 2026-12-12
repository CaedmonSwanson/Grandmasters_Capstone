#ifndef VISUAL_LAB_PCB_H
#define VISUAL_LAB_PCB_H

#include "raylib.h"
#include <stdbool.h>
#include <stdint.h>

#define PCB_MAX_LAYERS 24
#define PCB_MAX_BOARDS 24

typedef enum { PCB_TRACK, PCB_PAD, PCB_POUR, PCB_VIA, PCB_SILK, PCB_BASE, PCB_DRILL, PCB_GROUPS } PcbGroup;
typedef enum { PCB_SEGMENT, PCB_ARC, PCB_PAD_SHAPE, PCB_VIA_SHAPE, PCB_TRIANGLE, PCB_HOLE } PcbKind;
typedef struct {
    int raw_id;
    float z;
    char name[128];
    bool copper;
    Color color;
    Mesh mesh[PCB_GROUPS];
    bool uploaded[PCB_GROUPS];
} PcbLayer;
typedef struct {
    PcbKind kind;
    int layer, net, shape, end_layer;
    // Segment: x,y,x2,y2,width. Arc: x,y,radius,start,end,width.
    // Pad: x,y,sx,sy,rotation,shape,hole,radius_fraction.
    float x, y, x2, y2, x3, y3, width, radius, start, end, sx, sy, rotation, hole, corner;
} PcbPrimitive;
typedef struct { int id; char *name; } PcbNet;
typedef struct { int id; float x,y,rotation; char designator[64], footprint[192]; } PcbComponent;
typedef struct { int layer,mirror; float x,y,height,rotation; char *text; } PcbLabel;
typedef struct {
    char id[64], name[128], source[768], path[1024];
    float x0,y0,x1,y1, origin_x,origin_y, thickness;
    PcbLayer layers[PCB_MAX_LAYERS];
    int layer_count,copper_count;
    PcbPrimitive *items;
    int count, capacity;
    PcbNet *nets; int net_count;
    PcbComponent *components; int component_count;
    PcbLabel *labels; int label_count;
    Vector2 *outline; int outline_count;
    int tracks,pads,vias,pours,triangles;
    bool valid;
} PcbBoard;
typedef struct { char id[64], name[128], path[1024]; } PcbEntry;
typedef struct {
    uint32_t visible;
    bool pours,pads,tracks,labels,holes,substrate,grid;
    float separation;
    float yaw,tilt,span;
    Vector2 target;
    int selected_net;
    bool orbiting;
} PcbView;

int pcb_catalog(const char *directory, PcbEntry *entries, int maximum);
bool pcb_load(PcbBoard *board, const PcbEntry *entry);
void pcb_unload(PcbBoard *board);
void pcb_upload(PcbBoard *board);
/* pcb_upload in two halves, for a board prepared on another thread:
 * pcb_prepare builds every mesh at full detail without any OpenGL call (any
 * thread, but not while pcb_upload_far/_mid/... run elsewhere: they set the
 * detail), pcb_upload_prepared then uploads the built meshes on the GL thread.
 * Together the very meshes of pcb_upload. pcb_unload frees either state. */
void pcb_prepare(PcbBoard *board);
void pcb_upload_prepared(PcbBoard *board);
/* The same meshes with far fewer triangles, for a board drawn small: see
 * far_detail in render.c. Use on a copy whose meshes are not uploaded yet. */
void pcb_upload_far(PcbBoard *board);
/* The same copper at a middle detail (six-sided caps, eight-sided via rings with
 * their holes, area kept), welded and indexed, for boards a few pixels per
 * millimetre across. pcb_upload's own output is unchanged. */
void pcb_upload_mid(PcbBoard *board);
/* Far detail with fewer triangles: rectangular and slightly rounded pads as two
 * triangles, via discs as triangles of the same area, pour slivers under
 * 0.01 mm2 left out. For boards well under 3 pixels per millimetre. */
void pcb_upload_far_trimmed(PcbBoard *board);
/* The trimmed far detail with the pour corners merged on a grid of cell mm
 * (each to the mean of its cell; collapsed triangles left out): for boards
 * drawn at about a pixel per millimetre or less. */
void pcb_upload_far_merged(PcbBoard *board,float cell);
void pcb_view_reset(PcbView *view, const PcbBoard *board);
Camera3D pcb_camera(const PcbView *view, float aspect);
/* The camera's gestures for a view drawn in area (any viewer of a board uses these):
 * fit the board as now turned, orbit and pan by a pointer movement in pixels, zoom about
 * the pointer by wheel notches; pcb_view_same: nothing the picture depends on differs. */
void pcb_view_fit(PcbView *view, const PcbBoard *board, Rectangle area);
void pcb_view_orbit(PcbView *view, Vector2 delta);
void pcb_view_pan(PcbView *view, Rectangle area, Vector2 delta);
void pcb_view_zoom(PcbView *view, Rectangle area, Vector2 pointer, float wheel);
bool pcb_view_same(const PcbView *a, const PcbView *b);
float pcb_layer_z(const PcbBoard *board, const PcbView *view, int index);
Vector2 pcb_pointer(const PcbView *view, Rectangle viewport, Vector2 pointer);
void pcb_scene(const PcbBoard *board, const PcbView *view, Font font);
void pcb_labels(const PcbBoard *board, const PcbView *view, Font font);
void pcb_highlight(const PcbBoard *board, const PcbView *view);
int pcb_pick_net(const PcbBoard *board, const PcbView *view, Vector2 point, float tolerance);
int pcb_pick_screen(const PcbBoard *board, const PcbView *view, Rectangle viewport, Vector2 pointer, float tolerance_pixels);
int pcb_pick_component(const PcbBoard *board, Vector2 point, float tolerance);
const char *pcb_net_name(const PcbBoard *board, int net);
bool pcb_layer_visible(const PcbBoard *board, const PcbView *view, int layer_index);
int pcb_layer_index(const PcbBoard *board, int raw_id);

#endif

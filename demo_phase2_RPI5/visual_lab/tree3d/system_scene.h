/* system_scene.h - the SYSTEM phase: the chessboard, its control board, the input board, the power
 * board, the Pi 5 with its VGA adapter and the CRT, toured board by board (system_timeline.h), and the
 * talk's options for its SYSTEM slides (the end of this file; system_scene.c says more). */
#ifndef LAB_SYSTEM_SCENE_H
#define LAB_SYSTEM_SCENE_H
#include "raylib.h"
#include "presentation.h"
#include "system_timeline.h"
#include "crt_model.h"
#include "../pcb/pcb.h"
#include <stdbool.h>
bool system_scene_init(Font body,Font mono);
void system_scene_draw(const LabSnapshot *snapshot,int width,int height,
                       float orbit_x,float orbit_y,float zoom,Texture2D frozen_tree);
/* Draw inside the final canvas texture after monochrome conversion. Tiny
 * white LED cores are exposure cues; sampled electrical values stay intact. */
/* The scope's sample of a frame, gathered on the GPU (system.scope_gather):
 * grid = the 267 x 200 pixels vga_signal_sample_image reads from a 1600 x 1200
 * frame (x = 3, 9, ... 1599; y = 3, 9, ... 1197), in its order, so that
 * vga_signal_sample_image(grid) gives the same statistics; rows = 1600 x 16:
 * the 15 raster rows (y = 40, 120, ... 1160) and, as a 16th, the middle row
 * (y = 600) the statistics' scanline comes from. Image rows are top-down, as
 * after ImageFlipVertical. Reads back about 0.3 MB instead of 7.7 MB. False
 * if the source is not 1600 x 1200 or a target or the shader is missing. */
bool system_scene_scope_gather(RenderTexture2D source,Image *grid,Image *rows);
/* The frozen tree picture has been (re)drawn: keep a mipmapped copy for the CRT
 * glass while it is drawn small (system.glass_mips_px). Call after each change. */
void system_scene_glass_picture(Texture2D picture);
void system_scene_led_overlay(const LabSnapshot *snapshot,int width,int height,
                              float orbit_x,float orbit_y,float zoom);
Camera3D system_scene_camera(const LabSnapshot *snapshot,int width,int height,
                            float orbit_x,float orbit_y,float zoom);
/* SYS_* IDs select assemblies; SYS_COUNT + 0..15 select native RFID PCBs. */
int system_scene_pick(const LabSnapshot *snapshot,int width,int height,
                      float orbit_x,float orbit_y,float zoom,Vector2 pointer);
Camera3D system_scene_focus_camera(const LabSnapshot *snapshot,int selection,
                                  float orbit_x,float orbit_y,float zoom);
const char *system_scene_selection_name(int selection);
/* Capture the actual rendered camera, including current pan/orbit, immediately
 * before selecting a board and resetting the caller's manual offsets. */
void system_scene_focus_from(Camera3D current);
void system_scene_set_focus(int selection,float blend);
void system_scene_close(void);
/* Call inside a 3D pass of an earlier phase (the board scan does): records the
 * cables' fixed geometry one cable per call, so the tour starts with nothing
 * left to prepare. Does nothing unless system.static_cables is on. */
void system_scene_prepare(const LabSnapshot *snapshot);
Rectangle system_scene_layer_rect(int layer);
/* Native centered DAC coordinates transformed onto the 40-pin Pi header. */
Vector3 system_scene_dac_point(Vector3 local);
Vector3 system_scene_gpio_pin(int physical_pin);
/* CPU-only geometry export for routing validation and future harness tooling. */
#define LAB_ROUTE_WAYPOINTS 16
#define LAB_ROUTE_SAMPLES 160
typedef struct {Vector3 waypoint[LAB_ROUTE_WAYPOINTS],point[LAB_ROUTE_SAMPLES];int waypoint_count,count,from,to;const char*label;} LabCableRoute;
int system_scene_routes(const LabSnapshot*s,LabCableRoute*out,int capacity);
/* ---- the talk (phase2_primary --talk; CONTRACT.md 5.16, deck_hw.md 2.3, pcb.md 2.4.1) ----
 * The scene's options for a talk slide: which of its own 2D parts are left out (the overlay page
 * draws there instead), labels at least this large, the adapter seated and every link active at
 * any time, a camera of the page's own. NULL gives the show's picture. The talk sets them at every
 * slide entry (talk_loop.inc), so none leaks into the next slide. */
enum { SYSTEM_HIDE_HUD=1, SYSTEM_HIDE_NAMES=2, SYSTEM_HIDE_PINS=4, SYSTEM_HIDE_TAGS=8,
       SYSTEM_HIDE_CABLE_LABELS=16, SYSTEM_HIDE_ALL=31 };
typedef struct {
    unsigned hide;        /* which of the scene's own 2D parts are left out */
    float min_text_px;    /* its remaining labels are drawn at least this large; 0 = as designed */
    bool adapter_seated;  /* the VGA adapter and its lead are drawn seated at any phase time */
    bool all_links;       /* every data cable is active (markers), whatever the stage */
    bool camera_on;       /* use .camera instead of the timeline's camera */
    Camera3D camera;
} SystemTalk;
void system_scene_talk(const SystemTalk *options);            /* copied, kept until the next call; NULL: the show's picture */
bool system_scene_project(Vector3 world_mm, Vector2 *canvas); /* camera and viewport of the last draw; false behind it */
/* True when the last draw showed nothing that moves by itself: no part of the input board (its live layer,
 * tags, KitProg3 lead, status panel) and no LED or net of the adapter lit by the VGA samples. With the
 * scene's time, camera, options and snapshot unchanged, drawing it again gives the same picture (the talk
 * then shows a held SYSTEM window from a texture: talk.held_system). False before the first draw. */
bool system_scene_still(void);
/* A part of a tour board (stage SYS_CHESS, SYS_SENSOR, SYS_POWER or SYS_DAC) by designator, the
 * instance-th of that name from 0, height_mm above the board, in world millimetres. */
bool system_scene_part(int stage, const char *designator, int instance, float height_mm, Vector3 *world_mm);
/* Fixed views for a page's own camera (SystemTalk.camera): the overview the tour shows at 4-8 s; the
 * CRT square on from 850 mm; the CRT with its glass filling the canvas (the end of the fly-in). */
enum { SYSTEM_POSE_OVERVIEW, SYSTEM_POSE_CRT_FRONT, SYSTEM_POSE_CRT_FILL };
Camera3D system_scene_pose(int pose);
/* From a to b by t (0..1) around the moving target: direction and distance blend, never through it. */
Camera3D system_scene_pose_blend(Camera3D a, Camera3D b, float t);
/* Where a stop of the tour (SYS_*) stands in the layout the scene draws: system_timeline.h's places, or with
 * system.real_layout the boards as they stand on the built table (system_scene.c says where). */
Vector3 system_scene_node(int id);
/* The second display, drawn in the real layout only: the Pi 3B+'s centre and its CRT's foot (crt_model.h,
 * facing -Y like the main one). False in the show's layout. */
bool system_scene_second_display(Vector3 *pi, Vector3 *crt_foot);
/* The second CRT's glass as the last frame drew it (crt_model_screen at its foot and scale: with
 * system.crt_sizes 14/19 of the main CRT, the 14 in beside the 19 in) and that scale. False in the show's layout. */
bool system_scene_second_crt(CrtScreen *glass, float *scale);
/* The tour's boards as loaded: 0 chessboard, 1 sensor, 2 power, 3 dac. detail 0: full; 1: mid detail.
 * A shallow copy: never pcb_unload it. False before system_scene_init. */
bool system_scene_board(int index, int detail, PcbBoard *out);
#endif

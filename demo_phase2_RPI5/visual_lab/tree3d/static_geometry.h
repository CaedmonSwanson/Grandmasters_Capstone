#ifndef LAB_STATIC_GEOMETRY_H
#define LAB_STATIC_GEOMETRY_H
#include "raylib.h"
/* Geometry that is the same on every frame, kept on the GPU instead of being
 * regenerated and re-uploaded through raylib's immediate-mode batch.
 *
 * A set is RECORDED from the ordinary drawing code: between lab_static_begin()
 * and lab_static_end() every DrawLine3D, DrawTriangle3D, DrawCylinderEx,
 * DrawCubeV, DrawSphere ... goes into the set instead of onto the screen, so a
 * baked set holds exactly the vertices and colours raylib would have drawn.
 * Bake with the opacity that varies at run time set to 1 and pass that opacity
 * as the tint's alpha when drawing.
 *
 * Within a set every triangle is drawn before every line, each in recorded
 * order. Textured quads are not recorded. */
typedef struct { unsigned vao,buffer[2]; int triangles,lines; } LabStatic; /* vertex counts; vao 0: nothing baked */
enum { LAB_STATIC_TRIANGLES=1,LAB_STATIC_LINES=2,LAB_STATIC_ALL=3 };
void lab_static_begin(void);
/* Recording goes through a bounded batch: call this at least once per 200
 * changes between lines and triangles, or per 60,000 vertices. */
void lab_static_collect(void);
LabStatic lab_static_end(void);
void lab_static_draw(const LabStatic *geometry,Matrix transform,Color tint,float alpha,int parts); /* colour = baked colour x tint; its alpha also x alpha */
void lab_static_unload(LabStatic *geometry);

/* View-dependent outline strokes (chess pieces, CRT cabinet). Each stroke is
 * the pair of prisms the immediate path drew with two DrawCylinderEx calls: a
 * wide dim one and a thin bright one. The CPU only lists the visible strokes;
 * the prisms themselves are one instanced shape expanded on the GPU. */
typedef struct { Vector3 a,b,u,v; float strength; } LabStroke; /* u,v: cross-section axes from lab_stroke */
typedef struct { int sides; float wide_radius,thin_radius,wide_alpha; Color wide,thin; bool open; } LabStrokeStyle; /* open: prisms without end caps; sides 2: ribbons facing the eye (stroke.ribbon) */
bool lab_stroke(LabStroke *out,Vector3 a,Vector3 b,float strength); /* false for a zero-length stroke */
bool lab_strokes_ready(int sides,bool open);
void lab_strokes_draw(const LabStroke *strokes,int count,const LabStrokeStyle *style,float opacity);
void lab_static_close(void);

/* Camera-facing discs drawn as the two faces of a closed solid of the same
 * outline would be (each disc blended as twice over in colour, and the alpha
 * channel exactly as two blends leave it). One instanced quad per disc.
 * data: centre x,y,z and radius per disc; rgba: its colour. lab_discs_draw
 * multiplies the alpha by alpha, places the set with transform. */
typedef struct { unsigned vao,shape,instances; int count; } LabDiscs;
LabDiscs lab_discs_make(const float *data,const unsigned char *rgba,int count);
void lab_discs_draw(const LabDiscs *discs,Matrix transform,float alpha);
void lab_discs_unload(LabDiscs *discs);

/* raylib's default shader without its texture fetch: colour = vertex colour x
 * colDiffuse (vertex_colors) or colDiffuse alone (meshes without colours, no
 * varyings). Everything here is drawn with the 1x1 white default texture and,
 * for meshes, a white default vertex colour, so the result is the same bits;
 * the fragment stage does less work (knob pcb.flat_shader). Returns the
 * default shader if one cannot be built. */
Shader lab_flat_shader(bool vertex_colors);
void lab_static_flat(bool on); /* lab_static_draw uses it from now on (set once a frame) */
/* DrawMesh for colourless meshes with the flat shader, without DrawMesh's per-call
 * material work: the same MVP, computed in DrawMesh's order, and the same colour
 * uniform. Between begin and end only lab_flat_mesh may draw. begin returns false
 * (and draws nothing) if the flat shader is unavailable. */
bool lab_flat_mesh_begin(void);
void lab_flat_mesh(const Mesh *mesh,Matrix transform,Color color);
void lab_flat_mesh_end(void);

/* Measurement only (knob debug.scene_probe, original 0): the render thread's
 * CPU time and the GPU time of a scene's content, printed per half second of
 * show time as "PROBE ..." lines (average and worst frame). lab_probe_end
 * drains the GPU, so run it with pipeline.pass_timing=1 (the GPU is then idle
 * when the scene starts) and never in the show. lab_probe_mark(slot) charges
 * the CPU time since the previous mark to one of LAB_PROBE_SLOTS parts. */
#define LAB_PROBE_SLOTS 8
void lab_probe_begin(void);
void lab_probe_mark(int slot);
void lab_probe_end(int phase,double phase_time);
#endif

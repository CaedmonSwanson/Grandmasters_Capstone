/* One ordered, connected view of the recorded search tree.
 * Each child owns a non-overlapping part of its parent's corridor. The camera
 * progressively magnifies that nested space; z always means actual chess ply.
 * Included after Trace/Node and the drawing helpers in main.c.
 */
#ifdef __APPLE__
#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include "tree_retention.h"
#include "tree_detail.h"
#include "../quality.h"
#include <time.h>

#define TREE_PLY_SPACING 160.0f
#define TREE_LIVE_PLY_SPACING 192.0f
#define TREE_EYE_TRAIL_PLY 2.1f
#define TREE_FRAME_PROGRESS .35f
#define TREE_VIEW_ANGLE_DEGREES 10.0f
#define TREE_DEPTH_SCALE_PER_PLY .55f
typedef struct { double x,y,w,h; } TreeTerritory;
typedef struct { Vector2 center,scale; float ply,front; int focus,iteration; bool switching; } TreeFocus;
typedef enum { TREE_ROUTE_NORMAL, TREE_ROUTE_BACKTRACK, TREE_ROUTE_NEW_PV } TreeRouteLeg;
#define TREE_ROUTE_SECONDS_PER_PLY .5
#define TREE_FORWARD_SLOT_SECONDS 2.0
/* Search-context counters use four virtual units per iteration. Keep this
 * clock independent of presentation speed and frozen during PV reroutes. */
#define TREE_CONTEXT_UNITS_PER_ITERATION 4.0
typedef struct {
    int iteration,pv_iteration,previous_iteration,shared_ply,from_ply,to_ply;
    TreeRouteLeg leg;
    double elapsed,duration,base_time,slot_elapsed,slot_start,normal_start;
    float ply;
} TreeClock;
typedef struct {
    double start,normal,end;
    int previous,shared,from,to,exit;
} TreeSlot;
typedef struct { float x,y,z; unsigned char r,g,b,a; } TreeVertex;
static Vector3 *tree_positions;
static TreeTerritory *tree_territory;
static unsigned char *tree_selected,*tree_principal;
static unsigned char *tree_context_selected;
static int *tree_context_parent;
static int tree_pv[65],tree_pv_count,tree_edge_count;
static int tree_iteration_pv[65][65],tree_iteration_pv_count[65];
static int tree_iteration_first[65],tree_iteration_edges[65];
static int tree_context_edges[65],tree_context_count;
static bool tree_live_mode;
static int tree_replay_limit=10;
static double tree_duration=15;
static bool tree_geometry_ready,tree_uploaded;
static unsigned tree_geometry_generation; /* moves whenever the drawn geometry is freed */
static unsigned tree_vao,tree_vbo;
static unsigned tree_context_vao,tree_context_vbo;
typedef struct {int first,count;} TreePruneRange;
static TreePruneRange tree_prune_ranges[65],tree_context_prune_ranges[65];
static unsigned tree_prune_ebo,tree_context_prune_ebo;
static Shader tree_line_shader;
static int tree_mvp_loc,tree_center_loc,tree_scale_loc,tree_front_loc,tree_gain_loc,tree_replay_loc,tree_fog_loc,tree_spacing_loc,tree_opacity_loc,tree_depth_scale_loc;
static int tree_point_pass_loc;
/* Picture-quality settings of the edge pass, fetched once a frame (see
 * ../quality.h and the tree section of config/quality.conf). With every
 * value at its original the pass below is the unoptimized one, call for call. */
#define TREE_POINT_PX 5.0f
#define TREE_LOD_LEVELS 24
#define TREE_LOD_SAMPLES 160
typedef struct {
    float budget;       /* what the edge pass may cost in a frame, in fragments; 0 = no limit */
    float primitive;    /* fragments one drawn edge or point is charged on top of its pixels */
    float onset;        /* 0: that charge always applies; else it (and charged_budget) phases in from this many budgets of pixels to one more */
    float charged_budget; /* the budget once the charge applies in full; 0 = budget */
    float slack;        /* a frame this much over budget is still drawn whole */
    float share;        /* part of the budget still unspent that one level may take */
    float boost;        /* a thinned level may be brightened by up to this factor */
    float alpha_floor;  /* edges and prune points fainter than this are not rasterized */
    float point_far;    /* size in pixels of the farthest prune points; 5 = one size at every distance */
    float edge_px;      /* width in pixels of every drawn edge */
    int near_plies,layer_scale,layer_filter;
    bool fast,log,blocks;
    /* tree.detail: the view-dependent level of detail (TREE_GEOMETRY.txt, "LEVEL OF DETAIL") */
    bool detail;
    float detail_px,reach,edge_budget,glow,band;
    /* tree.detail = 2: MAX_EDGES (TREE_GEOMETRY.txt, "MAX EDGES"). max_edges: the share of
     * the frame's loaded lines it may draw (0-1); fade: FADE; point_fraction: the largest a
     * prune point may be, as a share of its territory on screen. */
    bool max_edges_mode;
    float max_edges,fade,point_fraction;
} TreeTuning;
/* One GPU layer: an iteration of the active tree, or a run of iterations of
 * the retained context, with the brightness it is drawn at. */
typedef struct { bool context; int first,last; float gain,opacity; } TreeDraw;
typedef struct { float ax,ay,bx,by; unsigned char ply,prune; } TreeLodSample;
typedef struct { int edges,samples,first; } TreeLodBucket;
typedef struct {
    float levels[TREE_LOD_LEVELS][4]; /* per child ply: keep threshold, 1/fade band, brightness, fog */
    float kept[TREE_LOD_LEVELS];
    float estimate,planned;           /* cost in fragments if everything were drawn, and with this plan */
    float primitives,primitives_planned; /* edges and points in view, likewise */
} TreeLodPlan;
typedef struct {
    Shader shader;
    int mvp,center,scale,front,spacing,depth_scale,gain,opacity,reveal,floor,point,levels,band;
    int eye,extra; /* tree_max_vs only: the camera in the warped world, and its second vec4 */
    int rule,map;  /* tree_cov_vs only: the coverage rule and the share map (tree_coverage.inc) */
    int back,view_half; /* tree_cov_vs and tree_show_vs: lines that run backwards (TREE_BACK_GLSL) */
} TreeProgram;
/* Edge blocks (tree.blocks). The GPU's binner shades every vertex of a draw,
 * also those the vertex shader then throws away: drawing every layer whole
 * cost 15-19 ms of binning a frame on the Pi 5 (about 8 ns a vertex, two
 * million vertices). So each iteration's edges are also listed in an index
 * buffer by level, cut into blocks of edges that lie together (consecutive
 * node ids: one corner of the tree), and inside a block sorted into 64 bins by
 * the same rank the thinning uses. A frame draws, of each block that can be
 * on screen, only the bins its level's share keeps. The vertex buffer and the
 * vertex shader are unchanged: gl_VertexID of an indexed draw is the index,
 * so every edge has the same rank and is kept or dropped exactly as before. */
#define TREE_BLOCK_BINS 64
#define TREE_BLOCK_MIN 256          /* edges in a block, at least */
#define TREE_BLOCKS_PER_LEVEL 32    /* and at most this many blocks to a level of one iteration */
typedef struct {
    int level,first,point_first;     /* child ply; first edge and first prune point in the index buffers */
    float x0,y0,x1,y1,alpha;         /* layout-space box of both ends of every edge; brightest vertex alpha */
    int edge_at[TREE_BLOCK_BINS+1],point_at[TREE_BLOCK_BINS+1]; /* edges and points in the bins below each bin */
    /* Detail chunks only (TreeBlockSet.chunked): log2 of the largest keep key and of
     * the largest child territory (area, layout units) in the chunk, and its middle
     * edge (parent x,y, child x,y) for the pixel estimate. */
    float lkmax,lsmax2,sample[4];
    /* Detail chunks only: the raw z range of both ends of every edge. Plies past the
     * last level (TREE_LOD_LEVELS-1) share its chunks, so the level alone does not
     * give the depth (MAX_EDGES culls and measures distance with these). */
    float z0,z1;
    /* Detail chunks only: the first TREE_BLOCK_REPS lines of the chunk's list (keyed 2: in keep-rank
     * order, an evenly spread subset), parent x,y,z and child x,y,z: the coverage plan's sample of where
     * its lines lie (tree_coverage.inc). reps: how many (fewer in a smaller chunk). */
    float rep[8][6];int reps;unsigned char rep_code[8],rep_mask[8]; /* and their territory codes and union-iteration masks (detail bytes 0 and 1) */
} TreeBlock;
#define TREE_BLOCK_REPS 8
/* Detail chunks in groups of up to TREE_GROUP_CHUNKS neighbours of one level, for
 * culling a whole group at once: their merged box and brightest vertex. */
#define TREE_GROUP_CHUNKS 16
typedef struct { int first,count,level; float x0,y0,x1,y1,alpha,umax; bool always; float z0,z1; long edges; } TreeChunkGroup; /* umax: the largest lsmax2-lkmax; always: holds never-thinned edges; edges: of all its chunks */
typedef struct {
    TreeBlock *blocks;int block_count;
    int iteration_first[65],iteration_blocks[65];
    TreeChunkGroup *groups;int group_count,iteration_group_first[65],iteration_groups[65]; /* detail chunks only */
    unsigned *lines,*points;int line_count,point_count; /* index arrays, until uploaded */
    unsigned line_ebo,point_ebo,vao,prune_ebo;      /* the vertex array's own prune index buffer, restored after drawing */
    bool ready;
    bool chunked; /* detail chunks (tree_chunks_make) instead of thinning blocks (tree_blocks_make) */
    unsigned char keyed; /* detail chunks: sorted by the detail rule's key (1) or by keep rank alone (2, MAX_EDGES) */
} TreeBlockSet;
static TreeBlockSet tree_block_sets[2];  /* kind 0 the active geometry, 1 the retained context */
/* MAX_EDGES (tree.detail = 2): the drawn vertex arrays, also kept on the CPU (tree_upload_adopt), so the
 * plan can test the lines of chunks partly in view one by one. NULL otherwise. */
static TreeVertex *tree_cpu_vertices[2];
/* With them, the keep bytes (TREE_DETAIL_BYTES) of every edge's child end, by edge (vertex index / 2): the
 * picks' copy of the coverage shader's rule (tree_pick_keep). NULL otherwise. */
static unsigned char *tree_cpu_child_detail[2];
static TreeLodBucket tree_lod_bucket[2][65][TREE_LOD_LEVELS];
static TreeLodSample *tree_lod_sample;
static TreeProgram tree_fast_lines,tree_fast_points;
static int tree_programs_state;          /* 0 not tried, 1 ready, -1 the driver rejected the thinning pair */
static TreeProgram tree_detail_lines,tree_detail_points;
static int tree_detail_programs_state;   /* likewise for the level-of-detail pair (tree.detail) */
static TreeProgram tree_max_lines,tree_max_points;
static int tree_max_programs_state;      /* likewise for the MAX_EDGES pair (tree.detail = 2) */
/* The territory size and keep rank of every edge's child node, four bytes a vertex,
 * in a buffer of their own at this attribute location (raylib's own use 0-8). */
#define TREE_DETAIL_ATTRIB 12
#define TREE_DETAIL_BYTES 4
#define TREE_NEXT_ATTRIB 13      /* the vertex buffer again, one vertex on (TreeVertex.x,y,z of vertex i+1) */
#define TREE_DETAIL_ALWAYS 255   /* the code of an edge that is never thinned (a principal variation) */
static unsigned tree_detail_vbo[2];      /* of the drawn geometry: edges, retained context */
/* Which edge lists the next build makes: the render thread copies tree.detail here
 * every frame, so a live build on the loader thread follows the setting. 0 thinning
 * blocks, 1 detail chunks sorted by the detail key, 2 (MAX_EDGES) detail chunks sorted
 * by keep rank alone. */
static volatile int tree_detail_build_mode;
static _Thread_local bool tree_chunk_rank_keys; /* the build in progress sorts its chunks by rank (mode 2) */
/* (MAX_EDGES's programs refused by the driver: chunks for the level of detail, which then draws them.) */
/* tree.detail, read only here: 0 the per-level thinning (the original, also the X key's original
 * preset), 1 the level of detail, 2 MAX_EDGES. Left out of config/quality.conf it takes this
 * platform's default (the user's choice, 2026-11-18: the Pi 5 back to the level of detail it ran
 * before 2026-11-17, BUDGET from config/tree.conf; the Mac keeps MAX_EDGES); a line there sets
 * it on every platform. */
#ifdef __APPLE__
#define TREE_DETAIL_PLATFORM_DEFAULT 2
#else
#define TREE_DETAIL_PLATFORM_DEFAULT 1
#endif
static float tree_detail_setting(void){
    float v=lab_quality("tree.detail",-1); /* -1: not set (the original preset gives -1 too) */
    return v>=0?v:lab_quality_is_original()?0:TREE_DETAIL_PLATFORM_DEFAULT;
}
static int tree_build_mode_setting(void){float mode=tree_detail_setting();return mode<=0?0:mode>=2&&tree_max_programs_state>=0?2:1;}
static int tree_wide_lines_state;        /* 0 not tried, 1 honoured, -1 refused by this driver */
static RenderTexture2D tree_layer;       /* the edge pass at reduced resolution (tree.layer_scale) */
static int tree_layer_filter=-1;
static bool tree_layer_refused;          /* the driver could not make the layer: do not retry every frame */
_Static_assert(TREE_LOD_LEVELS==24,"tree_fast_vs declares levelLod[24] and clamps levels to 23");

/* Measurement only (tree.cost_log): the render thread's CPU clock, and where tree_scene_recorded passed its stages. */
static double tree_thread_seconds(void){struct timespec now;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&now);return (double)now.tv_sec+now.tv_nsec*1e-9;}
static double tree_wall_seconds(void){struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);return (double)now.tv_sec+now.tv_nsec*1e-9;}
/* The live loader thread builds the geometry (tree_build). Measurement knobs, read from
 * the environment by that thread: LAB_LOADER_CPUS=LIST pins it (Linux, once), and
 * LAB_LOADER_DUTY=F (0..1) paces the build: after every ~4 ms of work it sleeps so that
 * it runs only F of the time, using that share of the memory bandwidth. */
static _Thread_local double tree_pace_mark;static _Thread_local float tree_pace_duty;
static void tree_build_thread_begin(bool live){
#if defined(__linux__)&&defined(LAB_PATHS_H)
    static _Thread_local bool pinned;
    if(live&&!pinned){pinned=true;lab_platform_apply_cpus("LAB_LOADER_CPUS");}
#endif
    const char *duty=live?getenv("LAB_LOADER_DUTY"):NULL;
    tree_pace_duty=duty&&*duty?(float)atof(duty):0;tree_pace_mark=tree_wall_seconds();
}
static void tree_build_pace(void){
    if(!(tree_pace_duty>0&&tree_pace_duty<1))return;
    double now=tree_wall_seconds(),worked=now-tree_pace_mark;
    if(worked<.004)return;
    double rest=worked*(1-tree_pace_duty)/tree_pace_duty;
    struct timespec pause={(time_t)rest,(long)((rest-(double)(time_t)rest)*1e9)};nanosleep(&pause,NULL);
    tree_pace_mark=tree_wall_seconds();
}
static unsigned tree_edge_rank24(unsigned e);
static double tree_stage_mark[3];static bool tree_stage_on;
#define TREE_STAGE(i) do{if(tree_stage_on)tree_stage_mark[i]=tree_thread_seconds();}while(0)
static void tree_configure(bool live,double duration){
    tree_live_mode=live;tree_duration=duration>0?duration:live?40:15;
    if(!lab_quality_is_original())tree_detail_build_mode=tree_build_mode_setting(); /* render thread; read by the next build (any thread) */
}
/* tree.clock_limits: the depth limits tied to the animation clock. 1: a frame draws the
 * union only through search depth DEPTH+5 (GEOMETRY), hides plies past DEPTH+5 and the
 * slot's progress, and grows in over the first 0.8 s and when a depth is admitted. 0:
 * every loaded depth and every ply, whatever the clock. Unset, they follow tree.detail:
 * off with MAX_EDGES (2), on otherwise (as before). */
static bool tree_clock_limits(void){
    float v=lab_quality("tree.clock_limits",-1);
    return v>=0?v>0:tree_detail_setting()<2;
}
static float tree_ply_spacing(void){return tree_live_mode?TREE_LIVE_PLY_SPACING:TREE_PLY_SPACING;}
static float tree_camera_height(void){return tanf(TREE_VIEW_ANGLE_DEGREES*DEG2RAD)*TREE_EYE_TRAIL_PLY*tree_ply_spacing();}
static float tree_depth_scale(TreeFocus focus){return tree_live_mode?powf(TREE_DEPTH_SCALE_PER_PLY,focus.ply):1;}
/* The presenter admits deeper completed iterations at playback boundaries.
 * This limit is independent of uploaded preview geometry and survives an
 * upload/rebuild. A new turn explicitly restores its startup horizon. */
static void tree_set_replay_limit(int depth){tree_replay_limit=depth<1?1:depth>10?10:depth;}
static const char *tree_style_name(int style){(void)style;return "SEARCH TREE";}
static Vector3 tree_position(int id,int style){
    (void)style;
    return tree_geometry_ready&&id>0&&id<=trace.count?tree_positions[id]:v3(0,0,0);
}
static bool keep_edge(int id,const Node *n,int style){
    (void)style;return n->parent&&tree_selected&&tree_selected[id];
}
/* ---- The geometry of one trace, built on any thread ------------------------
 * Everything the layout derives from a trace, and the vertex arrays the GPU
 * draws, are computed into a TreeBuild without touching the file-scope state
 * above or OpenGL. The live game builds on its loader thread (live_view.c), so
 * neither a deeper depth nor the next turn's tree is laid out on the render
 * thread; the render thread uploads the arrays a few megabytes a frame
 * (TreeUpload) and installs the whole build between two frames. The recorded
 * show builds and uploads at once at start-up, as it always did. */
typedef struct {
    bool live;const Node *nodes;int count,deepest,roots[65]; /* nodes: the caller's trace, during the build only */
    Vector3 *positions;TreeTerritory *territory;
    unsigned char *selected,*principal,*context_selected;int *context_parent;
    unsigned char *context_mask; /* per retained path: bit d-3 when iteration d (3..10) has it too (tree_cov_vs drops the union's copy) */
    int pv[65],pv_count,edge_count;
    int iteration_pv[65][65],iteration_pv_count[65];
    int iteration_first[65],iteration_edges[65];
    int context_edges[65],context_count;
    TreeLodBucket lod_bucket[2][65][TREE_LOD_LEVELS];TreeLodSample *lod_sample;
    TreePruneRange prune_ranges[65],context_prune_ranges[65];
    TreeVertex *vertices,*context_vertices;size_t vertex_count,context_vertex_count;
    unsigned char *detail,*context_detail;  /* TREE_DETAIL_BYTES a vertex: territory code, 0, keep rank (16 bits); both ends carry the child's */
    int *edge_of,*context_edge_of;          /* node id -> edge number in each vertex array, -1 none (build only) */
    unsigned *prunes,*context_prunes;int prune_count,context_prune_count;
    TreeBlockSet blocks[2];bool blocks_made[2];double blocks_ms,layout_ms; /* the edge blocks of both vertex arrays (tree.blocks); build times */
    int *edge_node[2];                      /* inspect lane: the node id of every edge (vertex pair) of both arrays */
} TreeBuild;
/* inspect lane (tree_inspect.inc): the drawn geometry's edge -> node id, [0] the edges, [1] the retained context. */
static int *tree_edge_node[2];
static TreeBuild *tree_built; /* the installed layout's vertex arrays, until tree_upload sends them */
static float tree_spacing_for(bool live){return live?TREE_LIVE_PLY_SPACING:TREE_PLY_SPACING;}
static bool tree_build_keeps(const TreeBuild *b,int id){return b->nodes[id].parent&&b->selected[id];}
static _Thread_local const Node *tree_order_nodes; /* qsort has no context argument on every libc */
static int tree_child_order(const void *left,const void *right){
    int a=*(const int*)left,b=*(const int*)right;
    int order=strcmp(tree_order_nodes[a].san,tree_order_nodes[b].san);
    return order?order:(a>b)-(a<b);
}
/* Keep the explored surroundings between iterations. A move path is stored
 * once, at the first iteration in which it was retained. Neither transposed
 * positions nor unrelated SAN-identical moves are merged. The active
 * iteration is still drawn separately with its own search verdicts and PV. */
static bool tree_build_context(TreeBuild *b){
    size_t capacity=1;while(capacity<((size_t)b->count+1)*2)capacity*=2;
    int *table=calloc(capacity,sizeof(*table));
    int *canonical=calloc((size_t)b->count+1,sizeof(*canonical));
    b->context_selected=calloc((size_t)b->count+1,1);
    b->context_parent=calloc((size_t)b->count+1,sizeof(*b->context_parent));
    b->context_mask=calloc((size_t)b->count+1,1);
    if(!table||!canonical||!b->context_selected||!b->context_parent||!b->context_mask){free(table);free(canonical);return false;}
    for(int id=1;id<=b->count;id++){
        if(!(id&4095))tree_build_pace();
        const Node*n=&b->nodes[id];if(!n->parent)continue;
        int parent=canonical[n->parent];
        unsigned hash=2166136261u^(unsigned)parent;
        for(const unsigned char*s=(const unsigned char*)n->san;*s;s++)hash=(hash^*s)*16777619u;
        size_t slot=hash&(capacity-1);
        while(table[slot]){
            int prior=table[slot];
            if(canonical[b->nodes[prior].parent]==parent&&!strcmp(b->nodes[prior].san,n->san))break;
            slot=(slot+1)&(capacity-1);
        }
        if(!table[slot]){
            table[slot]=id;b->context_selected[id]=1;b->context_count++;
            b->context_parent[id]=parent?parent:n->parent;
            b->context_edges[n->iteration]++;
        }
        canonical[id]=table[slot];
        if(n->iteration>=3&&n->iteration<=10)b->context_mask[canonical[id]]|=(unsigned char)(1u<<(n->iteration-3));
    }
    free(table);free(canonical);return true;
}
/* Opacity baked into an edge's vertices: near levels of the active tree are
 * brighter, the retained context is one dim value. */
static unsigned char tree_edge_alpha(bool context,int ply){return context?43:ply<=2?100:ply==3?54:25;}
/* A fixed, evenly spaced sample of the edges of every iteration and level.
 * Each frame projects the sample instead of the tree to learn how many
 * fragments each level would cost (tree_lod_plan). Kind 0 is the active
 * geometry, kind 1 the retained context; both in vertex-buffer order. */
static bool tree_build_lod(TreeBuild *b){
    memset(b->lod_bucket,0,sizeof(b->lod_bucket));
    for(int id=1;id<=b->count;id++){
        const Node*n=&b->nodes[id];int level=n->ply<TREE_LOD_LEVELS?n->ply:TREE_LOD_LEVELS-1;
        if(tree_build_keeps(b,id))b->lod_bucket[0][n->iteration][level].edges++;
        if(b->context_selected&&b->context_selected[id])b->lod_bucket[1][n->iteration][level].edges++;
    }
    int total=0;
    for(int kind=0;kind<2;kind++)for(int d=0;d<65;d++)for(int level=0;level<TREE_LOD_LEVELS;level++){
        TreeLodBucket *k=&b->lod_bucket[kind][d][level];k->first=total;
        k->samples=k->edges<TREE_LOD_SAMPLES?k->edges:TREE_LOD_SAMPLES;total+=k->samples;
    }
    b->lod_sample=calloc((size_t)total+1,sizeof(*b->lod_sample));
    int (*seen)[65][TREE_LOD_LEVELS]=calloc(2,sizeof(*seen));
    if(!b->lod_sample||!seen){free(seen);return false;}
    for(int id=1;id<=b->count;id++){
        const Node*n=&b->nodes[id];int level=n->ply<TREE_LOD_LEVELS?n->ply:TREE_LOD_LEVELS-1;
        for(int kind=0;kind<2;kind++){
            if(kind?!(b->context_selected&&b->context_selected[id]):!tree_build_keeps(b,id))continue;
            TreeLodBucket *k=&b->lod_bucket[kind][n->iteration][level];
            /* The bucket is cut into `samples` equal runs of edges and the middle
             * edge of each run is its sample. Not the first: the first edge of an
             * iteration's level is its principal variation (searched first), the
             * streak nearest the camera in forward travel, and counting it for a
             * whole run overstated those frames by up to 2.3 times. */
            long long j=seen[kind][n->iteration][level]++,slot=j*k->samples/k->edges;
            long long run=(slot*k->edges+k->samples-1)/k->samples,next=((slot+1)*k->edges+k->samples-1)/k->samples;
            if(j!=run+(next-run)/2)continue;
            Vector3 a=b->positions[n->parent],c=b->positions[id];
            b->lod_sample[k->first+slot]=(TreeLodSample){a.x,a.y,c.x,c.y,(unsigned char)n->ply,n->status==3};
        }
    }
    free(seen);return true;
}
static bool tree_build_layout(TreeBuild *b){
    if(b->count<1)return false;
    size_t count=(size_t)b->count+1;float spacing=tree_spacing_for(b->live);
    b->positions=calloc(count,sizeof(Vector3));b->territory=calloc(count,sizeof(TreeTerritory));
    b->selected=calloc(count,1);b->principal=calloc(count,1);
    if(!b->positions||!b->territory||!b->selected||!b->principal)return false;
    int id;
    for(int iteration=1;iteration<=b->deepest;iteration++){
        id=b->roots[iteration];
        int *length=&b->iteration_pv_count[iteration];
        while(id>0&&id<=b->count&&*length<65&&b->nodes[id].iteration==iteration){
            b->iteration_pv[iteration][(*length)++]=id;
            if(b->live||iteration==b->deepest)b->principal[id]=1;
            int next=b->nodes[id].best;
            if(next&& (next>b->count||b->nodes[next].parent!=id))return false;
            id=next;
        }
    }
    b->pv_count=b->iteration_pv_count[b->deepest];
    memcpy(b->pv,b->iteration_pv[b->deepest],sizeof(b->pv));
    if(!b->pv_count)return false;
    tree_order_nodes=b->nodes;
    for(id=1;id<=b->count;id++){
        if(!(id&4095))tree_build_pace();
        const Node*n=&b->nodes[id];
        if(!n->parent)b->territory[id]=(TreeTerritory){-1.5,-1,3,2};
        TreeTerritory r=b->territory[id];
        b->positions[id]=v3((float)(r.x+r.w*.5),(float)(r.y+r.h*.5),n->ply*spacing);
        double sum=0;int children[256],child_count=0;
        for(int c=n->first;c;c=b->nodes[c].next){
            if(child_count>=256)return false;
            children[child_count++]=c;
            sum+=b->live?1:pow((double)b->nodes[c].size,.24);
        }
        /* Legal move order, unlike search order and subtree size, does not
         * change when a different move is searched first at the next depth.
         * The live exporter retains sibling candidates around the actual PV. */
        if(b->live&&child_count>1)qsort(children,(size_t)child_count,sizeof(*children),tree_child_order);
        bool horizontal=r.w>=r.h;double cursor=horizontal?r.x:r.y;
        int columns=b->live?(int)lround(sqrt(child_count*r.w/fmax(r.h,1e-12))):1;
        if(columns<1)columns=1;
        if(columns>child_count&&child_count)columns=child_count;
        int rows=(child_count+columns-1)/columns;if(rows<1)rows=1;
        for(int child=0;child<child_count;child++){
            int c=children[child];double part=(b->live?1:pow((double)b->nodes[c].size,.24))/fmax(sum,1);
            TreeTerritory q=r;
            // Ordered, inset partitions are always contained in the parent.
            if(b->live){
                /* A regular two-dimensional fan keeps each actual level
                 * spread through the view instead of alternating between
                 * a single horizontal row and a single vertical column. */
                q.w=r.w/columns;q.h=r.h/rows;
                q.x=r.x+(child%columns)*q.w;q.y=r.y+(child/columns)*q.h;
            }else if(horizontal){q.x=cursor;q.w=r.w*part;cursor+=q.w;}
            else{q.y=cursor;q.h=r.h*part;cursor+=q.h;}
            q.x+=q.w*.012;q.y+=q.h*.012;q.w*=.976;q.h*=.976;
            b->territory[c]=q;
        }
        // Iterations remain independently replayable; nothing merges unrelated
        // move paths into a synthetic deeper search.
        b->selected[id]=1;
    }
    // Closing the selected set over its ancestors prevents floating fragments.
    for(id=b->count;id>0;id--)if(b->selected[id]&&b->nodes[id].parent)b->selected[b->nodes[id].parent]=1;
    for(id=1;id<=b->count;id++)if(tree_build_keeps(b,id)){
        int iteration=b->nodes[id].iteration;
        if(!b->iteration_edges[iteration])b->iteration_first[iteration]=b->edge_count;
        b->iteration_edges[iteration]++;b->edge_count++;
    }
    if(b->live&&!tree_build_context(b))return false;
    return tree_build_lod(b);
}
static Color tree_branch_color(const Node *node,unsigned char opacity);
/* Index only recorded prunes and only their child endpoints in the edge
 * vertex array. Iteration ranges share exactly the same reveal/fade as the
 * edges; no per-frame trace walk or screen-space marker quota is needed. */
static int tree_build_prunes(const TreeBuild *b,bool context,unsigned *indices,TreePruneRange ranges[65]){
    memset(ranges,0,65*sizeof(*ranges));int edge=0,count=0;
    for(int id=1;id<=b->count;id++){
        const Node*n=&b->nodes[id];
        if(context?!b->context_selected[id]:!tree_build_keeps(b,id))continue;
        if(n->status==3){
            TreePruneRange *range=&ranges[n->iteration];
            if(!range->count)range->first=count;
            indices[count++]=(unsigned)(edge*2+1);range->count++;
        }
        edge++;
    }
    return count;
}
/* The size of a node's territory as one byte for the detail rule: the geometric
 * mean of its sides on a log scale, an eighth of an octave a step (0 = 2^-32
 * layout units, 254 = 0.84). Principal-variation edges are never thinned. */
static unsigned char tree_detail_code(const TreeBuild *b,int id){
    if(b->principal[id])return TREE_DETAIL_ALWAYS;
    TreeTerritory r=b->territory[id];double area=r.w*r.h;
    if(!(area>0))return 0;
    double c=(.5*log2(area)+32)*8;
    return (unsigned char)(c<0?0:c>254?254:lround(c));
}
/* The keep rank of every node, stratified down the tree: a child's rank is
 * (its place among its siblings + its parent's rank) / the number of siblings. The
 * detail rule keeps an edge while its rank is under a threshold p, so a family of k
 * keeps the floor or ceiling of k*p members, never none by chance while k*p >= 1;
 * below that whole families are kept, spread evenly among their cousins, and so on
 * up the tree: at every distance the kept lines are spread over the tree as evenly
 * as its shape allows (mip-mapping of the tree). The first sibling (the move the
 * search took first) is a family's representative. */
static float *tree_build_ranks(const TreeBuild *b){
    float *rank=malloc(((size_t)b->count+1)*sizeof(float));if(!rank)return NULL;
    for(int id=1;id<=b->count;id++){
        if(!(id&4095))tree_build_pace();
        if(!b->nodes[id].parent)rank[id]=(float)(tree_edge_rank24((unsigned)id)>>8)*(1.f/65536.f);
        int k=0;for(int c=b->nodes[id].first;c&&k<100000;c=b->nodes[c].next)k++;
        int slot=0;for(int c=b->nodes[id].first;c&&slot<k;c=b->nodes[c].next){if(c>id&&c<=b->count)rank[c]=((float)slot+rank[id])/(float)k;slot++;}
    }
    return rank;
}
static void tree_detail_bytes(unsigned char *out,unsigned char code,float rank){
    unsigned r=(unsigned)fminf(65535.f,fmaxf(0.f,rank*65536.f));
    out[0]=code;out[1]=0;out[2]=(unsigned char)(r&255);out[3]=(unsigned char)(r>>8);
}
static bool tree_build_vertices(TreeBuild *b){
    b->vertices=malloc(((size_t)b->edge_count*2+1)*sizeof(*b->vertices));
    b->prunes=malloc(((size_t)b->edge_count+1)*sizeof(*b->prunes));
    b->detail=malloc(((size_t)b->edge_count*2+1)*TREE_DETAIL_BYTES);b->edge_of=malloc(((size_t)b->count+1)*sizeof(int));
    b->edge_node[0]=malloc(((size_t)b->edge_count+1)*sizeof(int)); /* inspect lane */
    float *rank=tree_build_ranks(b);
    if(!b->vertices||!b->prunes||!b->detail||!b->edge_of||!b->edge_node[0]||!rank){free(rank);return false;}
    size_t at=0;
    for(int id=0;id<=b->count;id++)b->edge_of[id]=-1;
    for(int id=1;id<=b->count;id++){
        if(!(id&4095))tree_build_pace();
        const Node*n=&b->nodes[id];if(!tree_build_keeps(b,id))continue;
        Color c=tree_branch_color(n,tree_edge_alpha(false,n->ply));
        if(b->principal[id]&&!b->live)c=alpha(gold,.9f);
        Vector3 p=b->positions[n->parent],q=b->positions[id];
        b->edge_of[id]=(int)(at/2);b->edge_node[0][at/2]=id;unsigned char code=tree_detail_code(b,id);
        tree_detail_bytes(b->detail+at*TREE_DETAIL_BYTES,code,rank[id]);tree_detail_bytes(b->detail+(at+1)*TREE_DETAIL_BYTES,code,rank[id]);
        b->vertices[at++]=(TreeVertex){p.x,p.y,p.z,c.r,c.g,c.b,c.a};b->vertices[at++]=(TreeVertex){q.x,q.y,q.z,c.r,c.g,c.b,c.a};
    }
    b->vertex_count=at;b->vertices[at]=(TreeVertex){0}; /* one vertex past the last: read, not drawn, as "the next vertex" (TREE_NEXT_ATTRIB) */
    b->prune_count=tree_build_prunes(b,false,b->prunes,b->prune_ranges);
    if(b->live&&b->context_count){
        b->context_vertices=malloc(((size_t)b->context_count*2+1)*sizeof(*b->context_vertices));
        b->context_prunes=malloc(((size_t)b->context_count+1)*sizeof(*b->context_prunes));
        b->context_detail=malloc(((size_t)b->context_count*2+1)*TREE_DETAIL_BYTES);b->context_edge_of=malloc(((size_t)b->count+1)*sizeof(int));
        b->edge_node[1]=malloc(((size_t)b->context_count+1)*sizeof(int)); /* inspect lane */
        if(!b->context_vertices||!b->context_prunes||!b->context_detail||!b->context_edge_of||!b->edge_node[1]){free(rank);return false;}
        at=0;
        for(int id=0;id<=b->count;id++)b->context_edge_of[id]=-1;
        for(int id=1;id<=b->count;id++)if(b->context_selected[id]){
            const Node*n=&b->nodes[id];
            /* A retained path keeps the score recorded in that iteration;
             * the active iteration supplies current verdict markers. */
            Color c=tree_branch_color(n,tree_edge_alpha(true,n->ply));
            Vector3 p=b->positions[b->context_parent[id]],q=b->positions[id];
            b->context_edge_of[id]=(int)(at/2);b->edge_node[1][at/2]=id;unsigned char code=tree_detail_code(b,id);
            tree_detail_bytes(b->context_detail+at*TREE_DETAIL_BYTES,code,rank[id]);tree_detail_bytes(b->context_detail+(at+1)*TREE_DETAIL_BYTES,code,rank[id]);
            b->context_detail[at*TREE_DETAIL_BYTES+1]=b->context_detail[(at+1)*TREE_DETAIL_BYTES+1]=b->context_mask[id];
            b->context_vertices[at++]=(TreeVertex){p.x,p.y,p.z,c.r,c.g,c.b,c.a};
            b->context_vertices[at++]=(TreeVertex){q.x,q.y,q.z,c.r,c.g,c.b,c.a};
        }
        b->context_vertex_count=at;b->context_vertices[at]=(TreeVertex){0};
        b->context_prune_count=tree_build_prunes(b,true,b->context_prunes,b->context_prune_ranges);
    }
    free(rank);return true;
}
/* Build only, while b->nodes is valid: the edge numbers of one vertex array in
 * depth-first order of each iteration's search tree, laid out in the array's
 * iteration ranges (first_of NULL: the ranges follow each other from 0). A run of
 * these at one level is a compact corner of the tree: the detail chunks. Edges the
 * walk does not reach (none, in a valid trace) follow in vertex order. */
static int *tree_build_order(const TreeBuild *b,const int *edge_of,int edges,const int first_of[65],const int count[65]){
    int *order=malloc(((size_t)edges+1)*sizeof(int));unsigned char *seen=calloc((size_t)edges+1,1);
    if(!order||!seen){free(order);free(seen);return NULL;}
    for(int d=1,at=0;d<65;d++){
        int start=first_of?first_of[d]:at,n=count[d],pos=start;at+=count[d];
        if(n<=0||start<0||start+n>edges)continue;
        int root=b->roots[d];long steps=0,limit=2L*b->count+2;
        for(int id=root;id>0&&id<=b->count&&pos<start+n&&steps++<limit;){
            int e=edge_of[id];
            if(e>=start&&e<start+n&&!seen[e]){seen[e]=1;order[pos++]=e;}
            if(b->nodes[id].first)id=b->nodes[id].first;
            else{
                while(id&&id!=root&&!b->nodes[id].next)id=b->nodes[id].parent;
                id=id&&id!=root?b->nodes[id].next:0;
            }
        }
        for(int e=start;e<start+n&&pos<start+n;e++)if(!seen[e]){seen[e]=1;order[pos++]=e;}
    }
    free(seen);return order;
}
static void tree_build_free(TreeBuild *b){
    if(!b)return;
    free(b->positions);free(b->territory);free(b->selected);free(b->principal);free(b->context_selected);free(b->context_parent);free(b->context_mask);
    free(b->lod_sample);free(b->vertices);free(b->context_vertices);free(b->prunes);free(b->context_prunes);
    free(b->detail);free(b->context_detail);free(b->edge_of);free(b->context_edge_of);
    for(int k=0;k<2;k++){free(b->blocks[k].blocks);free(b->blocks[k].lines);free(b->blocks[k].points);free(b->blocks[k].groups);free(b->edge_node[k]);}
    free(b);
}
static bool tree_blocks_make(TreeBlockSet *set,const TreeVertex *v,int edges,const unsigned *prunes,int prune_count,
                             const int first_of[65],const int count[65],float spacing);
static void tree_blocks_free(TreeBlockSet *set);
static bool tree_chunks_make(TreeBlockSet *set,const TreeVertex *v,unsigned char *code,const int *order,int edges,
                             const unsigned *prunes,int prune_count,const int first_of[65],const int count[65],float spacing);
/* Any thread. The trace is only read, and only during this call. */
static TreeBuild *tree_build(const Trace *t,bool live){
    TreeBuild *b=calloc(1,sizeof(*b));if(!b)return NULL;
    tree_build_thread_begin(live);
    b->live=live;b->nodes=t->nodes;b->count=t->count;b->deepest=t->deepest;memcpy(b->roots,t->roots,sizeof(b->roots));
    double build_started=tree_wall_seconds();
    bool ok=t->nodes&&tree_build_layout(b)&&tree_build_vertices(b);
    b->layout_ms=(tree_wall_seconds()-build_started)*1e3;
    /* The edge blocks come from the vertex arrays alone, so they are made here
     * with the rest of the build: on the live game's loader thread. Their index
     * lists reach the GPU with the other parts (TreeUpload). The detail chunks
     * (tree.detail) also need the depth-first order of the tree. */
    double started=tree_wall_seconds();float spacing=tree_spacing_for(live);
    int mode=tree_detail_build_mode; /* one read: the render thread may change it meanwhile */
    tree_chunk_rank_keys=mode>=2;
    if(ok&&mode>0){
        int *order=tree_build_order(b,b->edge_of,(int)(b->vertex_count/2),b->iteration_first,b->iteration_edges);
        int *context_order=live&&b->context_count?tree_build_order(b,b->context_edge_of,(int)(b->context_vertex_count/2),NULL,b->context_edges):NULL;
        b->nodes=NULL;
        b->blocks_made[0]=order&&tree_chunks_make(&b->blocks[0],b->vertices,b->detail,order,(int)(b->vertex_count/2),b->prunes,b->prune_count,b->iteration_first,b->iteration_edges,spacing);
        if(live&&b->context_count)
            b->blocks_made[1]=context_order&&tree_chunks_make(&b->blocks[1],b->context_vertices,b->context_detail,context_order,(int)(b->context_vertex_count/2),
                                                             b->context_prunes,b->context_prune_count,NULL,b->context_edges,spacing);
        free(order);free(context_order);
    }
    b->nodes=NULL;
    free(b->edge_of);free(b->context_edge_of);b->edge_of=b->context_edge_of=NULL;
    if(!ok){tree_build_free(b);return NULL;}
    if(mode<=0){ /* (the sets are still empty here: only one kind is made) */
        tree_blocks_free(&b->blocks[0]);tree_blocks_free(&b->blocks[1]);
        b->blocks_made[0]=tree_blocks_make(&b->blocks[0],b->vertices,(int)(b->vertex_count/2),b->prunes,b->prune_count,b->iteration_first,b->iteration_edges,spacing);
        if(live&&b->context_count)
            b->blocks_made[1]=tree_blocks_make(&b->blocks[1],b->context_vertices,(int)(b->context_vertex_count/2),b->context_prunes,b->context_prune_count,NULL,b->context_edges,spacing);
    }
    b->blocks_ms=(tree_wall_seconds()-started)*1e3;
    return b;
}
/* Render thread: the build's layout becomes the one drawn (with trace already
 * replaced by the build's trace). Its vertex arrays stay with the build. */
static void tree_install_layout(TreeBuild *b){
    tree_positions=b->positions;tree_territory=b->territory;tree_selected=b->selected;tree_principal=b->principal;
    tree_context_selected=b->context_selected;tree_context_parent=b->context_parent;tree_lod_sample=b->lod_sample;
    b->positions=NULL;b->territory=NULL;b->selected=b->principal=b->context_selected=NULL;b->context_parent=NULL;b->lod_sample=NULL;
    memcpy(tree_pv,b->pv,sizeof(tree_pv));tree_pv_count=b->pv_count;tree_edge_count=b->edge_count;
    memcpy(tree_iteration_pv,b->iteration_pv,sizeof(tree_iteration_pv));memcpy(tree_iteration_pv_count,b->iteration_pv_count,sizeof(tree_iteration_pv_count));
    memcpy(tree_iteration_first,b->iteration_first,sizeof(tree_iteration_first));memcpy(tree_iteration_edges,b->iteration_edges,sizeof(tree_iteration_edges));
    memcpy(tree_context_edges,b->context_edges,sizeof(tree_context_edges));tree_context_count=b->context_count;
    memcpy(tree_lod_bucket,b->lod_bucket,sizeof(tree_lod_bucket));
    memcpy(tree_prune_ranges,b->prune_ranges,sizeof(tree_prune_ranges));memcpy(tree_context_prune_ranges,b->context_prune_ranges,sizeof(tree_context_prune_ranges));
    for(int k=0;k<2;k++){free(tree_edge_node[k]);tree_edge_node[k]=b->edge_node[k];b->edge_node[k]=NULL;} /* inspect lane */
    tree_geometry_ready=true;
}
/* Measurement only (LAB_TREE_SYNTH=N, recorded show): a scale test before the
 * recorder keeps millions of nodes. Every node one ply above the deepest of the
 * final iteration receives about N more children (N/2 to 3N/2, half of them pruned),
 * appended after its own, so the recorded tree grows to several million edges
 * where a real deep search has most of its nodes. Existing nodes keep their ids,
 * sizes and order; their territories are unchanged down to that ply. */
static void tree_synthesize(void){
    const char *e=getenv("LAB_TREE_SYNTH");int per=e?atoi(e):0;
    if(per<=0||tree_live_mode||trace.count<1)return;
    int d=trace.deepest,ply=trace.max_ply-1;long added=0;
    for(int id=1;id<=trace.count;id++)if(trace.nodes[id].iteration==d&&trace.nodes[id].ply==ply)added+=per/2+(long)(tree_edge_rank24((unsigned)id)%(unsigned)(per+1));
    if(trace.count+added>20000000L)added=20000000L-trace.count;
    Node *grown=realloc(trace.nodes,((size_t)trace.count+(size_t)added+1)*sizeof(Node));if(!grown)return;
    trace.nodes=grown;int count=trace.count;long made=0;
    for(int id=1;id<=count&&made<added;id++){
        Node *parent=&trace.nodes[id];if(parent->iteration!=d||parent->ply!=ply)continue;
        int k=per/2+(int)(tree_edge_rank24((unsigned)id)%(unsigned)(per+1)),last=parent->first;
        while(last&&trace.nodes[last].next)last=trace.nodes[last].next;
        for(int j=0;j<k&&made<added;j++){
            int child=++trace.count;made++;unsigned h=tree_edge_rank24((unsigned)child);
            trace.nodes[child]=(Node){.parent=id,.ply=ply+1,.iteration=d,.status=h&1?3:2,.flags=0,
                .score=parent->score==40000?0:parent->score+(int)(h%301)-150,.best=0,.first=0,.next=0,.size=1};
            snprintf(trace.nodes[child].san,sizeof(trace.nodes[child].san),"~%d",j);
            if(last)trace.nodes[last].next=child;else trace.nodes[id].first=child;
            last=child;
        }
    }
    printf("Tree: LAB_TREE_SYNTH=%d added %ld synthetic nodes at ply %d (now %d nodes).\n",per,made,ply+1,trace.count);fflush(stdout);
}
static bool tree_layout(void){
    if(tree_geometry_ready)return true;
    if(trace.count<1)return false;
    if(!lab_quality_is_original())tree_detail_build_mode=tree_build_mode_setting(); /* render thread: the recorded show and --validate */
    static bool synthesized;if(!synthesized){synthesized=true;tree_synthesize();}
    TreeBuild *b=tree_build(&trace,tree_live_mode);
    if(!b)return false;
    tree_install_layout(b);tree_build_free(tree_built);tree_built=b;return true;
}
static int tree_available_iteration(int requested){
    requested=requested<1?1:requested>trace.deepest?trace.deepest:requested;
    for(int i=requested;i>0;i--)if(tree_iteration_pv_count[i])return i;
    for(int i=1;i<=trace.deepest;i++)if(tree_iteration_pv_count[i])return i;
    return 0;
}
static float tree_motion_ease(float t){t=sat(t);return sat(t*t*t*(10+t*(-15+6*t)));}
static int tree_corresponding_node(int id,int iteration);
static int tree_detail_context(int id){
    if(!tree_live_mode||trace.nodes[id].ply<2||trace.nodes[id].size>=800)return id;
    /* Detail labels may use a richer recorded ancestor when a PV leaf is
     * sparse. This affects only which real nodes are annotated; it cannot
     * change the camera position, framing or speed. */
    int context=id;
    while(trace.nodes[context].parent&&trace.nodes[context].size<1500)context=trace.nodes[context].parent;
    return context;
}
/* Frame width retains surrounding branches. Pan follows the actual PV;
 * the presentation keeps a fixed front-facing orientation. */
static TreeTerritory tree_camera_frame(int iteration,float ply){
    int *pv=tree_iteration_pv[iteration];
    /* Advance framing through the nested territories from the first step.
     * A hard six-ply lag used to freeze zoom, then start it at full speed. */
    float surrounding=Clamp(ply*TREE_FRAME_PROGRESS,0,(float)(tree_iteration_pv_count[iteration]-1));
    int lo=(int)surrounding,hi=lo+1<tree_iteration_pv_count[iteration]?lo+1:lo;
    float f=surrounding-lo;
    TreeTerritory a=tree_territory[pv[lo]],b=tree_territory[pv[hi]];
    return(TreeTerritory){0,0,
        exp(log(fmax(a.w,1e-12))*(1-f)+log(fmax(b.w,1e-12))*f),
        exp(log(fmax(a.h,1e-12))*(1-f)+log(fmax(b.h,1e-12))*f)};
}
static Vector3 tree_pv_point(int iteration,float level){
    int count=tree_iteration_pv_count[iteration];
    if(!count)return v3(0,0,level*tree_ply_spacing());
    int *pv=tree_iteration_pv[iteration];
    if(level<0){Vector3 root=tree_positions[pv[0]];root.z=level*tree_ply_spacing();return root;}
    level=Clamp(level,0,(float)(count-1));
    int lo=(int)level,hi=lo+1<count?lo+1:lo;
    return Vector3Lerp(tree_positions[pv[lo]],tree_positions[pv[hi]],level-lo);
}
static TreeFocus tree_focus_at_ply(int iteration,float level){
    int count=tree_iteration_pv_count[iteration];
    if(!count)return(TreeFocus){.scale={1,1},.front=-130};
    int *pv=tree_iteration_pv[iteration];
    level=Clamp(level,0,(float)(count-1));
    int lo=(int)level;
    TreeTerritory frame=tree_camera_frame(iteration,level);
    Vector3 point=tree_pv_point(iteration,level);
    /* Pan to the current PV segment without steering the camera sideways.
     * A shorter trail starts actual forward travel earlier in the opening. */
    return(TreeFocus){.center={point.x,point.y},.scale={(float)(468/frame.w),(float)(312/frame.h)},
        .ply=level,.front=(level-TREE_EYE_TRAIL_PLY)*tree_ply_spacing(),.focus=pv[lo],.iteration=iteration};
}
static int tree_common_ply(int left,int right){
    int n=tree_iteration_pv_count[left]<tree_iteration_pv_count[right]?tree_iteration_pv_count[left]:tree_iteration_pv_count[right];
    int common=0;
    for(int i=1;i<n;i++){
        if(strcmp(trace.nodes[tree_iteration_pv[left][i]].san,trace.nodes[tree_iteration_pv[right][i]].san))break;
        common=i;
    }
    return common;
}
/* A completed iteration adds its route before its two-second exploration.
 * Build all potential slots so the presenter can query the next boundary.
 * Only the separately admitted replay horizon contributes to the duration;
 * deeper geometry uploads cannot extend a turn that the presenter closed. */
static void tree_schedule(TreeSlot slots[11]){
    double start=0;int previous=0,exit_ply=0;
    memset(slots,0,sizeof(TreeSlot)*11);
    for(int d=1;d<=10;d++){
        TreeSlot *slot=&slots[d];slot->start=start;slot->previous=previous;
        slot->from=exit_ply;slot->to=exit_ply;slot->shared=exit_ply;slot->exit=d;
        if(tree_iteration_pv_count[d]){
            int maximum=tree_iteration_pv_count[d]-1;
            slot->to=exit_ply<maximum?exit_ply:maximum;
            slot->exit=d<maximum?d:maximum;
            if(previous){
                slot->shared=tree_common_ply(previous,d);
                if(slot->shared>slot->from)slot->shared=slot->from;
                if(slot->shared>slot->to)slot->shared=slot->to;
            }else slot->shared=slot->from=slot->to=0;
            previous=d;
        }
        slot->normal=start+((slot->from-slot->shared)+(slot->to-slot->shared))*TREE_ROUTE_SECONDS_PER_PLY;
        slot->end=slot->normal+TREE_FORWARD_SLOT_SECONDS;start=slot->end;exit_ply=slot->exit;
    }
}
static double tree_total_duration(void){
    if(!tree_live_mode)return tree_duration;
    TreeSlot slots[11];tree_schedule(slots);return slots[tree_replay_limit].end;
}
static double tree_iteration_start(int iteration){
    TreeSlot slots[11];tree_schedule(slots);
    iteration=iteration<1?1:iteration>10?10:iteration;return slots[iteration].start;
}
/* Distance along the presentation route, independent of wall time or seek
 * direction. Used only to retain outgoing render layers through one more ply. */
static double tree_travel_distance(double t){
    TreeSlot slots[11];tree_schedule(slots);double distance=0;
    for(int d=1;d<=tree_replay_limit;d++){
        TreeSlot s=slots[d];if(t<=s.start)break;
        double up=s.from-s.shared,down=s.to-s.shared;
        double route=fmin(up+down,fmax(0,t-s.start)/TREE_ROUTE_SECONDS_PER_PLY);
        double normal=fmin(1,fmax(0,t-s.normal)/TREE_FORWARD_SLOT_SECONDS)*abs(s.exit-s.to);
        distance+=route+normal;
    }
    return distance;
}
static float tree_iteration_retention(int old_iteration,double t){
    if(old_iteration<1||old_iteration>=tree_replay_limit)return 0;
    TreeSlot slots[11];tree_schedule(slots);TreeSlot next=slots[old_iteration+1];
    double handoff=next.start+(next.from-next.shared)*TREE_ROUTE_SECONDS_PER_PLY;
    if(t<handoff)return 0;
    return tree_retention_opacity((float)(tree_travel_distance(t)-tree_travel_distance(handoff)));
}
static TreeClock tree_clock(double t){
    TreeSlot slots[11];tree_schedule(slots);t=fmax(0,t);
    int d=1;while(d<tree_replay_limit&&t>=slots[d].end)d++;
    TreeSlot s=slots[d];double elapsed=fmax(0,t-s.start);
    double up=(s.from-s.shared)*TREE_ROUTE_SECONDS_PER_PLY,down=(s.to-s.shared)*TREE_ROUTE_SECONDS_PER_PLY;
    TreeClock clock={.iteration=d,.previous_iteration=s.previous,.shared_ply=s.shared,
        .from_ply=s.from,.to_ply=s.to,.slot_elapsed=elapsed,.slot_start=s.start,.normal_start=s.normal};
    if(elapsed<up){
        clock.leg=TREE_ROUTE_BACKTRACK;clock.pv_iteration=s.previous;
        clock.elapsed=elapsed;clock.duration=up;clock.ply=s.from-(float)(elapsed/TREE_ROUTE_SECONDS_PER_PLY);
        clock.base_time=(d-1)*TREE_CONTEXT_UNITS_PER_ITERATION;
    }else if(elapsed<up+down){
        clock.leg=TREE_ROUTE_NEW_PV;clock.pv_iteration=d;
        clock.elapsed=elapsed-up;clock.duration=down;clock.ply=s.shared+(float)(clock.elapsed/TREE_ROUTE_SECONDS_PER_PLY);
        clock.base_time=(d-1)*TREE_CONTEXT_UNITS_PER_ITERATION;
    }else{
        clock.leg=TREE_ROUTE_NORMAL;clock.pv_iteration=d;
        clock.elapsed=fmin(TREE_FORWARD_SLOT_SECONDS,fmax(0,t-s.normal));clock.duration=TREE_FORWARD_SLOT_SECONDS;
        clock.ply=mixf((float)s.to,(float)s.exit,(float)(clock.elapsed/TREE_FORWARD_SLOT_SECONDS));
        clock.base_time=((d-1)+clock.elapsed/TREE_FORWARD_SLOT_SECONDS)*TREE_CONTEXT_UNITS_PER_ITERATION;
    }
    return clock;
}
static int tree_display_iteration(float t){
    return tree_available_iteration(tree_live_mode?tree_clock(t).iteration:search_context_iteration(t));
}
static TreeFocus tree_live_focus(float t){
    TreeClock clock=tree_clock(t);int iteration=tree_available_iteration(clock.pv_iteration);
    if(!iteration)return(TreeFocus){.scale={1,1},.front=-130};
    TreeFocus f=tree_focus_at_ply(iteration,clock.ply);
    /* A shared move path has the same canonical camera frame in every
     * iteration. There is no separate arrival or one-second reframe that
     * could compete with the following ordinary forward step. */
    f.switching=clock.leg!=TREE_ROUTE_NORMAL;return f;
}
static TreeFocus tree_focus(float t){
    if(tree_live_mode)return tree_live_focus(t);
    if(!tree_pv_count)return(TreeFocus){.scale={1,1},.front=-130};
    // Start with an overview, then enlarge successive actual PV territories.
    // The nonuniform x/y magnification is an explicit semantic zoom, not extra ply.
    float p=sat(t/(float)tree_duration),travel=smooth(p);
    float front=mixf(-130,trace.max_ply*TREE_PLY_SPACING-310,travel);
    float level=Clamp((front+35)/TREE_PLY_SPACING,0,fmaxf(0,tree_pv_count-1.001f));
    int lo=(int)level,hi=lo+1<tree_pv_count?lo+1:lo;
    float f=smooth(level-lo);
    TreeTerritory a=tree_territory[tree_pv[lo]],b=tree_territory[tree_pv[hi]];
    double w=exp(log(fmax(a.w,1e-12))*(1-f)+log(fmax(b.w,1e-12))*f);
    double h=exp(log(fmax(a.h,1e-12))*(1-f)+log(fmax(b.h,1e-12))*f);
    // Keep the destination subtree inside the shrinking viewport. Linear
    // center interpolation can miss a small, off-center child during zoom.
    double cx=fmax(a.x+w*.5,fmin(a.x+a.w-w*.5,b.x+b.w*.5));
    double cy=fmax(a.y+h*.5,fmin(a.y+a.h-h*.5,b.y+b.h*.5));
    return (TreeFocus){.center={(float)cx,(float)cy},.scale={(float)(300/w),(float)(180/h)},.ply=level,.front=front,.focus=tree_pv[lo],.iteration=trace.deepest};
}
static Vector3 tree_focused_point(Vector3 p,TreeFocus focus){
    p.x=(p.x-focus.center.x)*focus.scale.x;p.y=(p.y-focus.center.y)*focus.scale.y;
    p.z=focus.front+(p.z-focus.front)*tree_depth_scale(focus);return p;
}
static Vector3 tree_focused_position(int id,TreeFocus focus){return tree_focused_point(tree_position(id,0),focus);}
/* ---- l2-camera: clip planes that follow the camera and the tree ----------------------
 * The warped box of everything loaded (every depth and every ply, under the focus f's
 * stretch and depth squeeze), and the near and far planes that keep all of it inside the
 * view volume at any manual zoom (tree_explore.inc): the edge pass's projection and its
 * culling, MAX_EDGES's plan and raylib's own drawing (families, PV, markers) use them.
 * The animation's camera keeps the original planes (.01 / 10000) wherever those already
 * held the tree; raylib's default far plane (1000) no longer cuts the gold PV line in the
 * opening plies. tree.clip_follow = 0: the fixed planes, as before (for comparison).
 * An exception to quality.h's rule that the original preset is the unoptimized picture:
 * its original value is 1, because this is a camera feature, not a quality cut. With
 * the fixed planes the free camera's zoomed-out views draw nothing (all clipped), so the
 * X key's comparison would be meaningless there; at the animation's own camera the two
 * differ only in a few sphere rim pixels and the PV line's far end. */
static bool tree_warped_bounds(TreeFocus f,Vector3 *lo,Vector3 *hi){
    if(!tree_geometry_ready||!tree_territory||trace.count<1)return false;
    TreeTerritory r={-1.5,-1,3,2}; /* every root's territory (tree_build_layout) */
    for(int d=1;d<=trace.deepest&&d<65;d++)if(trace.roots[d]>0&&trace.roots[d]<=trace.count){r=tree_territory[trace.roots[d]];break;}
    float ds=tree_depth_scale(f),z1=(float)trace.max_ply*tree_ply_spacing();
    float xa=((float)r.x-f.center.x)*f.scale.x,xb=((float)(r.x+r.w)-f.center.x)*f.scale.x;
    float ya=((float)r.y-f.center.y)*f.scale.y,yb=((float)(r.y+r.h)-f.center.y)*f.scale.y;
    float za=f.front+(0-f.front)*ds,zb=f.front+(z1-f.front)*ds;
    *lo=v3(fminf(xa,xb),fminf(ya,yb),fminf(za,zb));*hi=v3(fmaxf(xa,xb),fmaxf(ya,yb),fmaxf(za,zb));
    return isfinite(lo->x)&&isfinite(lo->y)&&isfinite(lo->z)&&isfinite(hi->x)&&isfinite(hi->y)&&isfinite(hi->z);
}
static void tree_clip_planes(Camera3D c,TreeFocus f,float *near_plane,float *far_plane){
    *near_plane=.01f;*far_plane=10000; /* the original planes */
    Vector3 lo,hi;
    if(lab_quality("tree.clip_follow",1)<=0||!tree_warped_bounds(f,&lo,&hi))return;
    Vector3 e=c.position;float distance=Vector3Distance(c.position,c.target);
    float fx=fmaxf(fabsf(lo.x-e.x),fabsf(hi.x-e.x)),fy=fmaxf(fabsf(lo.y-e.y),fabsf(hi.y-e.y)),fz=fmaxf(fabsf(lo.z-e.z),fabsf(hi.z-e.z));
    float ox=fmaxf(0,fmaxf(lo.x-e.x,e.x-hi.x)),oy=fmaxf(0,fmaxf(lo.y-e.y,e.y-hi.y)),oz=fmaxf(0,fmaxf(lo.z-e.z,e.z-hi.z));
    float farthest=sqrtf(fx*fx+fy*fy+fz*fz),outside=sqrtf(ox*ox+oy*oy+oz*oz); /* to the box's farthest corner; to the box (0: inside) */
    float far_plane_=fmaxf(10000,farthest*1.05f+1);
    /* Nothing nearer than 1/500 of the target's distance is lost; while the whole tree lies far
     * ahead the near plane may come out to a millionth of the far one (depth precision). */
    float near_plane_=fminf(.01f,.002f*distance);
    near_plane_=fmaxf(near_plane_,fminf(.5f*outside,far_plane_*1e-6f));
    if(!(near_plane_>0)||!(far_plane_>near_plane_*2)||!isfinite(far_plane_))return;
    *near_plane=near_plane_;*far_plane=far_plane_;
}
/* ---- end l2-camera ---- */
static Camera3D tree_camera(int style,float t,ViewOffset control){
    (void)style;TreeFocus f=tree_focus(t);
    Camera3D c={0};c.position=v3(7,12,f.front);c.target=v3(0,0,f.front+250);c.up=v3(0,1,0);c.fovy=tree_live_mode?50:68;c.projection=CAMERA_PERSPECTIVE;
    if(tree_live_mode){
        float depth_scale=tree_depth_scale(f),lift=tree_camera_height()*depth_scale;
        c.position=v3(0,lift,f.front);
        c.target=v3(0,lift,f.front+(f.ply*tree_ply_spacing()-f.front)*depth_scale);
    }
    return offset_camera(c,control);
}
static const char *tree_line_vs=
    "#version 330\n"
    "in vec3 vertexPosition;in vec4 vertexColor;uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;\n"
    "uniform float front;uniform float plySpacing;uniform float depthScale;out vec4 lineColor;out float ahead;out float plyDepth;\n"
    "void main(){vec3 p=vertexPosition;p.xy=(p.xy-focusCenter)*focusScale;ahead=p.z-front;p.z=front+ahead*depthScale;gl_Position=mvp*vec4(p,1);gl_PointSize=5.0;lineColor=vertexColor;plyDepth=vertexPosition.z/plySpacing;}";
static const char *tree_line_fs=
    "#version 330\n"
    "in vec4 lineColor;in float ahead;in float plyDepth;uniform float detailGain;uniform float replayDepth;uniform float fogDistance;uniform float layerOpacity;uniform int pointPass;out vec4 finalColor;\n"
    "void main(){float fog=exp(-max(0.0,ahead-100.0)/fogDistance);float reveal=1.0-smoothstep(replayDepth,replayDepth+.12,plyDepth);"
    "if(pointPass!=0){float disc=1.0-smoothstep(.65,1.0,length(gl_PointCoord*2.0-1.0));finalColor=vec4(1.0,.12,.12,min(.95,lineColor.a*detailGain*5.0)*fog*reveal*layerOpacity*disc);}"
    "else finalColor=vec4(lineColor.rgb,min(.8,lineColor.a*detailGain)*fog*reveal*layerOpacity);}";
static Color tree_branch_color(const Node *node,unsigned char opacity){
    /* The minimax recorder stores White-perspective centipawns unchanged,
     * including returned alpha/beta bounds. Rescued PV nodes may be DONE but
     * still have TREE_NO_SCORE (40000); never color that sentinel as a win. */
    /* Quiescence nodes (deeper than their iteration's main search; the recorder
     * marks them TREE_Q) are a dimmer cool cyan whatever their verdict. */
    if(node->ply>node->iteration&&node->iteration>0)return (Color){64,196,232,(unsigned char)(opacity*.7f)};
    if(node->status==3)return (Color){255,40,40,opacity};
    if(node->score==40000)return (Color){132,142,138,opacity};
    float amount=tanhf(fabsf((float)node->score)/150.0f);
    Color neutral={180,207,65,opacity};
    Color end=node->score<0?(Color){255,133,30,opacity}:(Color){46,222,116,opacity};
    return (Color){(unsigned char)(neutral.r+(end.r-neutral.r)*amount),
                   (unsigned char)(neutral.g+(end.g-neutral.g)*amount),
                   (unsigned char)(neutral.b+(end.b-neutral.b)*amount),opacity};
}
static void tree_draw_prunes(bool context,int first_iteration,int last_iteration){
    TreePruneRange *ranges=context?tree_context_prune_ranges:tree_prune_ranges;
    int first=0,count=0;
    for(int d=first_iteration;d<=last_iteration;d++)if(ranges[d].count){
        if(!count)first=ranges[d].first;
        count+=ranges[d].count;
    }
    if(!count)return;
    int points=1;rlSetUniform(tree_point_pass_loc,&points,SHADER_UNIFORM_INT,1);
    glDrawElements(GL_POINTS,count,GL_UNSIGNED_INT,(const void*)((size_t)first*sizeof(unsigned)));
    points=0;rlSetUniform(tree_point_pass_loc,&points,SHADER_UNIFORM_INT,1);
}
static void tree_draw_iteration(int iteration){
    glDrawArrays(GL_LINES,tree_iteration_first[iteration]*2,tree_iteration_edges[iteration]*2);
    tree_draw_prunes(false,iteration,iteration);
}
static void tree_draw_context(int first_iteration,int last_iteration){
    int first=0,count=0;
    for(int d=1;d<first_iteration;d++)first+=tree_context_edges[d];
    for(int d=first_iteration;d<=last_iteration;d++)count+=tree_context_edges[d];
    glDrawArrays(GL_LINES,first*2,count*2);
    tree_draw_prunes(true,first_iteration,last_iteration);
}
/* The thinning pair draws the same picture as tree_line_vs/fs with less work
 * per fragment: everything that is constant along an edge (gain, fog, layer
 * opacity) is computed at its vertices, edges and prune points have their own
 * program, and an edge that cannot show produces no fragments at all. An edge
 * is dropped, by moving both of its vertices outside the clip volume, when its
 * level's share thins it out (levelLod), when it is fainter than alphaFloor,
 * or when it lies wholly beyond the reveal limit.
 * gl_VertexID>>1 numbers the edge: every GL_LINES range starts at an even
 * vertex (parent even, child odd) and a prune point indexes its child vertex,
 * so both ends of an edge and its point reach the same decision. */
static const char *tree_fast_vs=
    "in vec3 vertexPosition;in vec4 vertexColor;uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;\n"
    "uniform float front;uniform float plySpacing;uniform float depthScale;uniform float detailGain;uniform float layerOpacity;\n"
    "uniform float revealLimit;uniform float alphaFloor;uniform vec3 pointSize;uniform vec4 levelLod[24];\n"
    "flat out vec3 lineColor;out float lineAlpha;out float plyDepth;\n"
    "void main(){vec3 p=vertexPosition;p.xy=(p.xy-focusCenter)*focusScale;p.z=front+(p.z-front)*depthScale;vec4 clip=mvp*vec4(p,1.0);\n"
    "plyDepth=vertexPosition.z/plySpacing;int own=min(int(plyDepth+.5),23);int child=min(own+1-(gl_VertexID&1),23);vec4 lod=levelLod[child];\n"
    "uint h=uint(gl_VertexID>>1)*2654435761u;h^=h>>15;h*=2246822519u;h^=h>>13;\n"
    "float fade=clamp((lod.x-float(h>>8)*(1.0/16777216.0))*lod.y,0.0,1.0);\n"
    "#ifdef POINT_PASS\n"
    "float peak=min(.95,vertexColor.a*detailGain*5.0)*lod.w*layerOpacity;bool hidden=float(child)>=revealLimit;\n"
    "lineAlpha=min(.95,vertexColor.a*detailGain*5.0*lod.z)*lod.w*layerOpacity*fade*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0);\n"
    "gl_PointSize=clamp(pointSize.x/clip.w,pointSize.y,pointSize.z);\n"
    "#else\n"
    "float peak=min(.8,vertexColor.a*detailGain)*levelLod[max(child-1,0)].w*layerOpacity;bool hidden=float(child-1)>=revealLimit;\n"
    "lineAlpha=min(.8,vertexColor.a*detailGain*lod.z)*levelLod[own].w*layerOpacity*fade;\n"
    "#endif\n"
    "lineColor=vertexColor.rgb;gl_Position=(hidden||fade<=0.0||peak<alphaFloor)?vec4(2.0,2.0,2.0,1.0):clip;}";
static const char *tree_fast_line_fs=
    "#version 330\n"
    "flat in vec3 lineColor;in float lineAlpha;in float plyDepth;uniform float revealLimit;out vec4 finalColor;\n"
    "void main(){finalColor=vec4(lineColor,lineAlpha*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0));}";
static const char *tree_fast_point_fs=
    "#version 330\n"
    "in float lineAlpha;out vec4 finalColor;\n"
    "void main(){vec2 c=gl_PointCoord*2.0-1.0;finalColor=vec4(1.0,.12,.12,lineAlpha*clamp((1.0-dot(c,c))*1.73,0.0,1.0));}";
/* The level-of-detail pair (tree.detail). The same picture as tree_fast_vs, with
 * the per-level share replaced by a screen-space rule for every edge: its child's
 * territory spans s layout units (vertexDetail, 2^(code/8-32)); at its level's
 * depth that is s*sqrt(sx*sy)*pixels-per-unit on screen. levelLod[child].x holds
 * log2((pixels per unit / DETAIL)^2) - 64 for that level, so pe below is the
 * territory's area in DETAIL x DETAIL cells: at 1 or more the edge is drawn, below
 * it the edge is kept while its keep rank (vertexDetail.zw, stratified down the tree:
 * tree_build_ranks) is under pe (one edge in each cell),
 * fading over a band of detailBand.x around it, and brightened by 1/pe, at most
 * detailBand.y (GLOW), to stand for the edges not drawn. pe depends only on the
 * edge's level and its own code, so both ends and its prune point agree.
 * levelLod[].y is the level's fog. */
static const char *tree_detail_vs=
    "in vec3 vertexPosition;in vec4 vertexColor;layout(location=12) in vec4 vertexDetail;uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;\n"
    "uniform float front;uniform float plySpacing;uniform float depthScale;uniform float detailGain;uniform float layerOpacity;\n"
    "uniform float revealLimit;uniform float alphaFloor;uniform vec3 pointSize;uniform vec4 levelLod[24];uniform vec4 detailBand;\n"
    "flat out vec3 lineColor;out float lineAlpha;out float plyDepth;\n"
    "void main(){vec3 p=vertexPosition;p.xy=(p.xy-focusCenter)*focusScale;p.z=front+(p.z-front)*depthScale;vec4 clip=mvp*vec4(p,1.0);\n"
    "plyDepth=vertexPosition.z/plySpacing;int own=min(int(plyDepth+.5),23);int child=min(own+1-(gl_VertexID&1),23);vec4 lod=levelLod[child];\n"
    "float rank=(vertexDetail.z+vertexDetail.w*256.0+.5)*(1.0/65536.0);\n"
    "float pe=vertexDetail.x>254.5?64.0:exp2(min(vertexDetail.x*.25+lod.x,6.0));\n"
    "float fade=clamp((pe-rank)/(2.0*detailBand.x*pe)+.5,0.0,1.0);float boost=min(detailBand.y,1.0/min(pe,1.0));\n"
    "#ifdef POINT_PASS\n"
    /* A prune point is at most detailBand.z of its own territory's side on screen (lod.z: log2 of the level's
     * (pixels per unit)^2), so a dense grid reads as fine texture, not filled tiles; below a pixel it covers
     * size^2 of one and is kept, at one pixel, by the same rank as the edges. */
    "float size=clamp(pointSize.x/clip.w,pointSize.y,pointSize.z);\n"
    "if(detailBand.z>0.0&&vertexDetail.x<254.5){size=min(size,detailBand.z*exp2(vertexDetail.x*.125-32.0+lod.z*.5));\n"
    "if(size<1.0){float cover=size*size;fade*=clamp((cover-rank)/(2.0*detailBand.x*cover)+.5,0.0,1.0);}}\n"
    "float peak=min(.95,vertexColor.a*detailGain*5.0*boost)*lod.y*layerOpacity;bool hidden=float(child)>=revealLimit;\n"
    "lineAlpha=min(.95,vertexColor.a*detailGain*5.0*boost)*lod.y*layerOpacity*fade*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0);\n"
    "gl_PointSize=max(size,1.0);\n"
    "#else\n"
    "float peak=min(.8,vertexColor.a*detailGain*boost)*levelLod[max(child-1,0)].y*layerOpacity;bool hidden=float(child-1)>=revealLimit;\n"
    "lineAlpha=min(.8,vertexColor.a*detailGain*boost)*levelLod[own].y*layerOpacity*fade;\n"
    "#endif\n"
    "lineColor=vertexColor.rgb;gl_Position=(hidden||fade<=0.0||peak<alphaFloor)?vec4(2.0,2.0,2.0,1.0):clip;}";
/* The MAX_EDGES pair (tree.detail = 2; TREE_GEOMETRY.txt, "MAX EDGES"). The same warp as
 * tree_detail_vs; what a frame draws is set by the camera's position alone. Each vertex
 * measures its distance d from the camera (eyePosition, in the warped world) and is kept
 * while d is inside the frame's cut, fading out over the cut's band (detailBand.x: the
 * outer end of the band, beyond which nothing shows; .y: 1/its width): tree_max_plan places
 * the cut so the frame draws about MAX_EDGES lines, nearest first, and leaves it at
 * infinity when everything in view fits. FADE dims lines with distance, never to nothing:
 * 1/(1 + k (d - near)), k = 4 FADE / (far - near) over the distances drawn this frame
 * (detailBand.z k, .w near), so the farthest line drawn is 1/(1 + 4 FADE) as bright as the
 * nearest at any zoom. No thinning, no clock: a line in view is
 * drawn unless it is past the cut (revealLimit is past every ply unless tree.clock_limits).
 * A prune point is at most maxExtra.x of its own territory's side on screen (.y: pixels per
 * layout unit at unit depth); below a pixel it is kept by its keep rank, as tree_detail_vs. */
/* ---- Lines that run backwards (tree.back_fade; TREE_GEOMETRY.txt, "LINES THAT RUN BACKWARDS") ----
 * The flight's warp magnifies XY up to 10^5 around the PV point and squeezes depth by .55^ply,
 * so every family shallower than the camera is a flat disc across the depth axis. Seen from the
 * side (the free camera's orbit), such a disc projects all around its parent: half its lines run
 * against the depth direction on screen, toward the root, and those heading for the camera sweep
 * to the screen's edges. backFade measures one line: the angle on screen between the line (parent
 * to child) and the depth axis at the same point (both as the derivative of the projection, so a
 * line whose other end is behind the eye is measured by its visible part); past 100 degrees it
 * fades, gone at 125. backRule: x strength (the knob, times how oblique the view is: 0 while the
 * view looks along the depth axis within 35 degrees, as the flight's own camera does, full from 60),
 * y the cosine where fading starts, z 1/the cosine band; viewHalf: half the target in pixels.
 * Only a line's parent end can measure it (it reads its child as vertexNext); the value reaches
 * the fragments as a flat varying with the parent as the provoking vertex (glProvokingVertex
 * around the draws), so both ends of a line always take the same decision. */
#define TREE_BACK_GLSL \
    "uniform vec4 backRule;uniform vec2 viewHalf;\n" \
    "float backFade(vec4 a,vec4 b,vec4 dz){if(backRule.x<=0.0)return 0.0;vec4 at=a.w>1e-6?a:b;if(at.w<=1e-6)return 0.0;vec4 d=b-a;\n" \
    "vec2 e=(d.xy*at.w-at.xy*d.w)*viewHalf,z=(dz.xy*at.w-at.xy*dz.w)*viewHalf;float n=dot(e,e)*dot(z,z);if(!(n>1e-30))return 0.0;\n" \
    "return backRule.x*clamp((backRule.y-dot(e,z)*inversesqrt(n))*backRule.z,0.0,1.0);}\n"
#define TREE_BACK_COS_START -.17365f /* 100 degrees from the depth direction on screen: fading starts */
#define TREE_BACK_COS_GONE  -.57358f /* 125 degrees: gone */
#ifndef GL_FIRST_VERTEX_CONVENTION
#define GL_FIRST_VERTEX_CONVENTION 0x8E4D
#define GL_LAST_VERTEX_CONVENTION 0x8E4E
#endif
#ifndef __APPLE__
GLAPI void APIENTRY glProvokingVertex(GLenum mode);
#endif
/* The frame's rule for camera c (backRule); x = 0: off (tree.back_fade 0, the original, or a view
 * along the depth axis). */
static void tree_back_rule(Camera3D c,float rule[4]){
    float strength=Clamp(lab_quality("tree.back_fade",0),0,1);
    Vector3 f=Vector3Normalize(Vector3Subtract(c.target,c.position));
    float along=fabsf(f.z),u=Clamp((.81915f-along)/(.81915f-.5f),0,1); /* cos 35 .. cos 60 degrees */
    rule[0]=strength*u*u*(3-2*u);rule[1]=TREE_BACK_COS_START;rule[2]=1.f/(TREE_BACK_COS_START-TREE_BACK_COS_GONE);rule[3]=0;
}
/* backFade on the CPU (the picks; tree_explore's "rays"): parent and child clip coordinates, the
 * depth axis's clip-space direction (the MVP's third column). */
static float tree_back_fade(const float a[4],const float b[4],const float dz[4],const float rule[4],float half_w,float half_h){
    if(!(rule[0]>0))return 0;
    const float *at=a[3]>1e-6f?a:b;if(!(at[3]>1e-6f))return 0;
    float d[4]={b[0]-a[0],b[1]-a[1],b[2]-a[2],b[3]-a[3]};
    float ex=(d[0]*at[3]-at[0]*d[3])*half_w,ey=(d[1]*at[3]-at[1]*d[3])*half_h,zx=(dz[0]*at[3]-at[0]*dz[3])*half_w,zy=(dz[1]*at[3]-at[1]*dz[3])*half_h;
    float n=(ex*ex+ey*ey)*(zx*zx+zy*zy);if(!(n>1e-30f))return 0;
    return rule[0]*Clamp((rule[1]-(ex*zx+ey*zy)/sqrtf(n))*rule[2],0,1);
}
static const char *tree_max_vs=
    "in vec3 vertexPosition;in vec4 vertexColor;layout(location=12) in vec4 vertexDetail;uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;\n"
    "uniform float front;uniform float plySpacing;uniform float depthScale;uniform float detailGain;uniform float layerOpacity;\n"
    "uniform float revealLimit;uniform vec3 pointSize;uniform vec4 detailBand;uniform vec3 eyePosition;uniform vec4 maxExtra;\n"
    "flat out vec3 lineColor;out float lineAlpha;flat out float lineKeep;out float plyDepth;\n"
    "#ifndef POINT_PASS\nflat out float lineBack;\n#endif\n" /* (tree_max_line_fs's; the distance cut's lines are not measured: 0) */
    "void main(){vec3 p=vertexPosition;p.xy=(p.xy-focusCenter)*focusScale;p.z=front+(p.z-front)*depthScale;vec4 clip=mvp*vec4(p,1.0);\n"
    "plyDepth=vertexPosition.z/plySpacing;int child=int(plyDepth+.5)+1-(gl_VertexID&1);\n"
    "float d=distance(p,eyePosition);float keep=clamp((detailBand.x-d)*detailBand.y,0.0,1.0);lineKeep=keep;\n"
    "float fog=1.0/(1.0+detailBand.z*max(0.0,d-detailBand.w));\n"
    "#ifdef POINT_PASS\n"
    "float size=clamp(pointSize.x/clip.w,pointSize.y,pointSize.z);\n"
    "if(maxExtra.x>0.0&&vertexDetail.x<254.5){size=min(size,maxExtra.x*exp2(vertexDetail.x*.125-32.0)*maxExtra.y/max(clip.w,1e-6));\n"
    "if(size<1.0){float rank=(vertexDetail.z+vertexDetail.w*256.0+.5)*(1.0/65536.0),cover=size*size;keep*=clamp((cover-rank)/cover+.5,0.0,1.0);}}\n"
    "bool hidden=float(child)>=revealLimit||keep<=0.0;\n"
    "lineAlpha=min(.95,vertexColor.a*detailGain*5.0)*fog*layerOpacity*keep*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0);\n"
    "gl_PointSize=max(size,1.0);\n"
    "#else\n"
    "bool hidden=float(child-1)>=revealLimit;\n"
    "lineAlpha=min(.8,vertexColor.a*detailGain)*fog*layerOpacity;lineBack=0.0;\n"
    "#endif\n"
    "lineColor=vertexColor.rgb;gl_Position=hidden?vec4(2.0,2.0,2.0,1.0):clip;}";
/* MAX_EDGES lines: the whole line takes its child end's keep (lineKeep is flat; the child,
 * the second vertex, is OpenGL's default provoking vertex), as its prune point does.
 * The segments' program (tree_show_vs) computes lineKeep from the child at both ends and
 * lineBack (backFade) at the parent end, and draws with the parent as the provoking vertex. */
static const char *tree_max_line_fs=
    "#version 330\n"
    "flat in vec3 lineColor;in float lineAlpha;flat in float lineKeep;flat in float lineBack;in float plyDepth;uniform float revealLimit;out vec4 finalColor;\n"
    "void main(){finalColor=vec4(lineColor,lineAlpha*lineKeep*(1.0-lineBack)*clamp((revealLimit-plyDepth)*8.3333,0.0,1.0));}";
static bool tree_program_load_with(TreeProgram *program,bool points,const char *source,const char *fragment);
static bool tree_program_load_from(TreeProgram *program,bool points,const char *source){
    return tree_program_load_with(program,points,source,points?tree_fast_point_fs:tree_fast_line_fs);
}
static bool tree_program_load_with(TreeProgram *program,bool points,const char *source,const char *fragment){
    char vs[8192];
    if(snprintf(vs,sizeof(vs),"#version 330\n%s%s",points?"#define POINT_PASS\n":"",source)>=(int)sizeof(vs)){printf("Tree: a shader source is longer than %d bytes.\n",(int)sizeof(vs));return false;}
    Shader shader=LoadShaderFromMemory(vs,fragment);
    if(!shader.id||shader.id==rlGetShaderIdDefault())return false;
    /* Both vertex arrays were laid out for tree_line_shader's attribute slots. */
    if(GetShaderLocationAttrib(shader,"vertexPosition")!=GetShaderLocationAttrib(tree_line_shader,"vertexPosition")||
       GetShaderLocationAttrib(shader,"vertexColor")!=GetShaderLocationAttrib(tree_line_shader,"vertexColor")){UnloadShader(shader);return false;}
    *program=(TreeProgram){shader,GetShaderLocation(shader,"mvp"),GetShaderLocation(shader,"focusCenter"),GetShaderLocation(shader,"focusScale"),
        GetShaderLocation(shader,"front"),GetShaderLocation(shader,"plySpacing"),GetShaderLocation(shader,"depthScale"),
        GetShaderLocation(shader,"detailGain"),GetShaderLocation(shader,"layerOpacity"),GetShaderLocation(shader,"revealLimit"),
        GetShaderLocation(shader,"alphaFloor"),GetShaderLocation(shader,"pointSize"),GetShaderLocation(shader,"levelLod"),
        GetShaderLocation(shader,"detailBand"),GetShaderLocation(shader,"eyePosition"),GetShaderLocation(shader,"maxExtra"),
        GetShaderLocation(shader,"coverRule"),GetShaderLocation(shader,"coverMap"),
        GetShaderLocation(shader,"backRule"),GetShaderLocation(shader,"viewHalf")};
    return true;
}
/* A program's backwards-line uniforms for this frame (a program without them ignores the call). */
static void tree_program_back(const TreeProgram *program,const float rule[4],float half_w,float half_h){
    if(program->back<0)return;
    float half[2]={half_w,half_h};rlEnableShader(program->shader.id);
    rlSetUniform(program->back,rule,SHADER_UNIFORM_VEC4,1);if(program->view_half>=0)rlSetUniform(program->view_half,half,SHADER_UNIFORM_VEC2,1);
}
static bool tree_program_load(TreeProgram *program,bool points){return tree_program_load_from(program,points,tree_fast_vs);}
/* Compiled on first use and kept for the life of the window: a live turn
 * uploads new geometry up to four times and must not recompile each time. */
static bool tree_programs_ready(void){
    if(!tree_programs_state){
        tree_programs_state=tree_program_load(&tree_fast_lines,false)&&tree_program_load(&tree_fast_points,true)?1:-1;
        if(tree_programs_state<0)printf("Tree: thinning shaders rejected by this driver; every edge is drawn as before.\n");
        fflush(stdout);
    }
    return tree_programs_state>0;
}
static bool tree_detail_programs_ready(void){
    if(!tree_detail_programs_state){
        tree_detail_programs_state=tree_line_shader.id&&tree_program_load_from(&tree_detail_lines,false,tree_detail_vs)&&
                                   tree_program_load_from(&tree_detail_points,true,tree_detail_vs)?1:-1;
        if(tree_detail_programs_state<0)printf("Tree: level-of-detail shaders rejected by this driver; the thinning pass is used.\n");
        fflush(stdout);
    }
    return tree_detail_programs_state>0;
}
static bool tree_max_programs_ready(void){
    if(!tree_max_programs_state){
        tree_max_programs_state=tree_line_shader.id&&tree_program_load_with(&tree_max_lines,false,tree_max_vs,tree_max_line_fs)&&
                                tree_program_load_from(&tree_max_points,true,tree_max_vs)?1:-1;
        if(tree_max_programs_state<0)printf("Tree: MAX_EDGES shaders rejected by this driver; the level-of-detail pass is used.\n");
        fflush(stdout);
    }
    return tree_max_programs_state>0;
}
static void tree_program_frame_levels(const TreeProgram *program,Matrix mvp,TreeFocus f,float reveal_limit,float alpha_floor,const float point[3],const float levels[][4]);
static void tree_program_frame(const TreeProgram *program,Matrix mvp,TreeFocus f,float reveal_limit,float alpha_floor,const float point[3],const TreeLodPlan *plan){
    tree_program_frame_levels(program,mvp,f,reveal_limit,alpha_floor,point,plan->levels);
}
static void tree_program_frame_levels(const TreeProgram *program,Matrix mvp,TreeFocus f,float reveal_limit,float alpha_floor,const float point[3],const float levels[][4]){
    float spacing=tree_ply_spacing(),depth_scale=tree_depth_scale(f);
    rlEnableShader(program->shader.id);rlSetUniformMatrix(program->mvp,mvp);
    rlSetUniform(program->center,&f.center.x,SHADER_UNIFORM_VEC2,1);rlSetUniform(program->scale,&f.scale.x,SHADER_UNIFORM_VEC2,1);
    rlSetUniform(program->front,&f.front,SHADER_UNIFORM_FLOAT,1);rlSetUniform(program->spacing,&spacing,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(program->depth_scale,&depth_scale,SHADER_UNIFORM_FLOAT,1);rlSetUniform(program->reveal,&reveal_limit,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(program->floor,&alpha_floor,SHADER_UNIFORM_FLOAT,1);rlSetUniform(program->point,point,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(program->levels,levels,SHADER_UNIFORM_VEC4,TREE_LOD_LEVELS);
}
static void tree_fast_draw_with(const TreeDraw *draw,const TreeProgram *line_program,const TreeProgram *point_program);
static void tree_fast_draw(const TreeDraw *draw){tree_fast_draw_with(draw,&tree_fast_lines,&tree_fast_points);}
/* A whole layer through one program pair: its vertex shader drops what is not drawn. */
static void tree_fast_draw_with(const TreeDraw *draw,const TreeProgram *line_program,const TreeProgram *point_program){
    const TreePruneRange *ranges=draw->context?tree_context_prune_ranges:tree_prune_ranges;
    int first=0,count=0,prune_first=0,prunes=0;
    if(draw->context){
        for(int d=1;d<draw->first;d++)first+=tree_context_edges[d];
        for(int d=draw->first;d<=draw->last;d++)count+=tree_context_edges[d];
    }else{first=tree_iteration_first[draw->first];count=tree_iteration_edges[draw->first];}
    for(int d=draw->first;d<=draw->last;d++)if(ranges[d].count){
        if(!prunes)prune_first=ranges[d].first;
        prunes+=ranges[d].count;
    }
    if(count){
        rlEnableShader(line_program->shader.id);
        rlSetUniform(line_program->gain,&draw->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(line_program->opacity,&draw->opacity,SHADER_UNIFORM_FLOAT,1);
        glDrawArrays(GL_LINES,first*2,count*2);
    }
    if(prunes){
        rlEnableShader(point_program->shader.id);
        rlSetUniform(point_program->gain,&draw->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(point_program->opacity,&draw->opacity,SHADER_UNIFORM_FLOAT,1);
        glDrawElements(GL_POINTS,prunes,GL_UNSIGNED_INT,(const void*)((size_t)prune_first*sizeof(unsigned)));
    }
}
#ifndef __APPLE__
GLAPI void APIENTRY glMultiDrawElements(GLenum mode,const GLsizei *count,GLenum type,const void *const *indices,GLsizei drawcount);
#endif
/* What the vertex shader needs to decide that a block draws nothing: the
 * frame's transform, and per level the reveal limit and the alpha floor. */
typedef struct { Matrix m; float cx,cy,sx,sy,front,depth_scale,spacing,mx,my,reveal,floor; bool all; } TreeCull;
/* Whether every edge of the block lies outside one plane of the view (widened
 * by a few pixels for wide lines and points): the box's eight corners through
 * tree_fast_vs's transform. The tests are linear in clip space, so a box whose
 * corners are all outside one plane is outside it everywhere, behind the eye too. */
/* tree_block_outside for any box of one level: 0 outside the view, 2 wholly inside
 * it (every corner inside every plane), 1 otherwise. */
static int tree_box_test(float x0,float y0,float x1,float y1,int level,const TreeCull *k){
    const Matrix m=k->m;
    float xs[2]={(x0-k->cx)*k->sx,(x1-k->cx)*k->sx},ys[2]={(y0-k->cy)*k->sy,(y1-k->cy)*k->sy};
    float zs[2]={k->front+((level-1)*k->spacing-k->front)*k->depth_scale,k->front+(level*k->spacing-k->front)*k->depth_scale};
    unsigned all=63,any=0;
    for(int i=0;i<8;i++){
        float x=xs[i&1],y=ys[(i>>1)&1],z=zs[i>>2];
        float cx=m.m0*x+m.m4*y+m.m8*z+m.m12,cy=m.m1*x+m.m5*y+m.m9*z+m.m13,cz=m.m2*x+m.m6*y+m.m10*z+m.m14,cw=m.m3*x+m.m7*y+m.m11*z+m.m15;
        float wx=cw*(1+k->mx),wy=cw*(1+k->my);
        unsigned code=(unsigned)(cx<-wx)|(unsigned)(cx>wx)<<1|(unsigned)(cy<-wy)<<2|(unsigned)(cy>wy)<<3|(unsigned)(cz<-cw)<<4|(unsigned)(cz>cw)<<5;
        all&=code;any|=code;
    }
    return all?0:any?1:2;
}
static bool tree_block_outside(const TreeBlock *b,const TreeCull *k){
    const Matrix m=k->m;
    float xs[2]={(b->x0-k->cx)*k->sx,(b->x1-k->cx)*k->sx},ys[2]={(b->y0-k->cy)*k->sy,(b->y1-k->cy)*k->sy};
    float zs[2]={k->front+((b->level-1)*k->spacing-k->front)*k->depth_scale,k->front+(b->level*k->spacing-k->front)*k->depth_scale};
    unsigned all=63;
    for(int i=0;i<8&&all;i++){
        float x=xs[i&1],y=ys[(i>>1)&1],z=zs[i>>2];
        float cx=m.m0*x+m.m4*y+m.m8*z+m.m12,cy=m.m1*x+m.m5*y+m.m9*z+m.m13,cz=m.m2*x+m.m6*y+m.m10*z+m.m14,cw=m.m3*x+m.m7*y+m.m11*z+m.m15;
        float wx=cw*(1+k->mx),wy=cw*(1+k->my);
        all&=(unsigned)(cx<-wx)|(unsigned)(cx>wx)<<1|(unsigned)(cy<-wy)<<2|(unsigned)(cy>wy)<<3|(unsigned)(cz<-cw)<<4|(unsigned)(cz>cw)<<5;
    }
    return all!=0;
}
/* tree_box_test for a box whose raw z range is given (z0..z1) instead of a level's two
 * plies: 0 outside the view, 2 wholly inside, 1 otherwise. The MAX_EDGES plan uses the
 * chunks' own z ranges, which stay right for plies past the last level. */
static int tree_box_test_z(float x0,float y0,float x1,float y1,float z0,float z1,const TreeCull *k){
    const Matrix m=k->m;
    float xs[2]={(x0-k->cx)*k->sx,(x1-k->cx)*k->sx},ys[2]={(y0-k->cy)*k->sy,(y1-k->cy)*k->sy};
    float zs[2]={k->front+(z0-k->front)*k->depth_scale,k->front+(z1-k->front)*k->depth_scale};
    unsigned all=63,any=0;
    for(int i=0;i<8;i++){
        float x=xs[i&1],y=ys[(i>>1)&1],z=zs[i>>2];
        float cx=m.m0*x+m.m4*y+m.m8*z+m.m12,cy=m.m1*x+m.m5*y+m.m9*z+m.m13,cz=m.m2*x+m.m6*y+m.m10*z+m.m14,cw=m.m3*x+m.m7*y+m.m11*z+m.m15;
        float wx=cw*(1+k->mx),wy=cw*(1+k->my);
        unsigned code=(unsigned)(cx<-wx)|(unsigned)(cx>wx)<<1|(unsigned)(cy<-wy)<<2|(unsigned)(cy>wy)<<3|(unsigned)(cz<-cw)<<4|(unsigned)(cz>cw)<<5;
        all&=code;any|=code;
    }
    return all?0:any?1:2;
}
/* tree_fast_draw by blocks: of every block that can be on screen, the bins of
 * edges and prune points that its level's share keeps; neighbouring ranges
 * are merged. The vertex shader still makes the exact per-edge decision. */
static GLsizei *tree_range_counts;static const void **tree_range_offsets;static int tree_range_capacity;
/* The frozen tree picture in slices (tree.portal_slices, main.c): this call
 * draws only the edge-pass primitives (edges, then prune points, of every
 * layer in drawing order) numbered from..to-1; `at` counts all of them, and
 * the rest of the scene is drawn only when `rest` is set. Drawn into the same
 * target over several frames, in the same order, the picture is the same. */
static struct { bool on,rest; long from,to,at; } tree_portal_slice;
/* Of a range of count primitives starting at unit `at`, the part this slice draws. */
static bool tree_slice_clip(long count,long *skip,long *keep){
    long at=tree_portal_slice.at;tree_portal_slice.at+=count;*skip=0;*keep=count;
    if(!tree_portal_slice.on)return count>0;
    long a=at>tree_portal_slice.from?at:tree_portal_slice.from,b=at+count<tree_portal_slice.to?at+count:tree_portal_slice.to;
    if(b<=a)return false;
    *skip=a-at;*keep=b-a;return true;
}
/* Whether the frozen tree picture can be drawn in slices: every layer of it is
 * then drawn through the block lists, which tree_portal_slice can split, and
 * straight into the target (a half-resolution layer is cleared each draw). */
static bool tree_portal_sliceable(void){
    float mode=tree_detail_setting();
    bool detail=mode>0&&tree_block_sets[0].chunked&&(!tree_context_count||tree_block_sets[1].chunked)&&
                (mode>=2?tree_max_programs_ready():tree_detail_programs_ready());
    return tree_uploaded&&tree_block_sets[0].ready&&(!tree_live_mode||!tree_context_count||tree_block_sets[1].ready)&&
           (detail||(lab_quality("tree.blocks",0)>0&&!tree_block_sets[0].chunked))&&lab_quality("tree.layer_scale",1)<2&&tree_programs_ready();
}
static void tree_block_draw(const TreeDraw *d,const TreeLodPlan *plan,const TreeCull *k){
    TreeBlockSet *set=&tree_block_sets[d->context];
    if(2*set->block_count+2>tree_range_capacity){
        int capacity=2*set->block_count+2;GLsizei *counts=realloc(tree_range_counts,(size_t)capacity*sizeof(*counts));
        if(counts)tree_range_counts=counts;
        const void **offsets=realloc(tree_range_offsets,(size_t)capacity*sizeof(*offsets));
        if(offsets)tree_range_offsets=offsets;
        if(!counts||!offsets)return;
        tree_range_capacity=capacity;
    }
    GLsizei *line_counts=tree_range_counts,*point_counts=tree_range_counts+set->block_count+1;
    const void **line_at=tree_range_offsets,**point_at=tree_range_offsets+set->block_count+1;
    int lines=0,points=0;size_t line_end=0,point_end=0;
    for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++){
        int first=set->iteration_first[iteration],last=first+set->iteration_blocks[iteration];
        for(int i=first;i<last;i++){
            const TreeBlock *b=&set->blocks[i];int p=b->level;
            if(p<1||p>=TREE_LOD_LEVELS)continue;
            float keep=plan->levels[p][0];if(keep<=0)continue;
            int bins=keep>=1?TREE_BLOCK_BINS:(int)(keep*TREE_BLOCK_BINS)+1;if(bins>TREE_BLOCK_BINS)bins=TREE_BLOCK_BINS;
            bool line_on=p-1<k->reveal&&fminf(.8f,b->alpha*d->gain)*plan->levels[p-1][3]*d->opacity>=k->floor;
            bool point_on=p<k->reveal&&fminf(.95f,b->alpha*d->gain*5)*plan->levels[p][3]*d->opacity>=k->floor;
            int edges=line_on?b->edge_at[bins]:0,prunes=point_on?b->point_at[bins]:0;
            if((!edges&&!prunes)||(!k->all&&tree_block_outside(b,k)))continue;
            if(edges){
                size_t at=(size_t)b->first*2;
                if(lines&&line_end==at)line_counts[lines-1]+=edges*2;
                else{line_at[lines]=(const void*)(at*sizeof(unsigned));line_counts[lines++]=edges*2;}
                line_end=at+(size_t)edges*2;
            }
            if(prunes){
                size_t at=(size_t)b->point_first;
                if(points&&point_end==at)point_counts[points-1]+=prunes;
                else{point_at[points]=(const void*)(at*sizeof(unsigned));point_counts[points++]=prunes;}
                point_end=at+(size_t)prunes;
            }
        }
    }
    /* A portal slice keeps only its share of the ranges, in the same order. */
    for(int pass=0;pass<2;pass++){
        GLsizei *counts=pass?point_counts:line_counts;const void **at=pass?point_at:line_at;int *n=pass?&points:&lines,kept=0,per=pass?1:2;
        for(int i=0;i<*n;i++){
            long skip,keep;if(!tree_slice_clip(counts[i]/per,&skip,&keep))continue;
            at[kept]=(const void*)((size_t)at[i]+(size_t)skip*per*sizeof(unsigned));counts[kept++]=(GLsizei)(keep*per);
        }
        *n=kept;
    }
    if(lines){
        rlEnableShader(tree_fast_lines.shader.id);
        rlSetUniform(tree_fast_lines.gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_fast_lines.opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->line_ebo);glMultiDrawElements(GL_LINES,line_counts,GL_UNSIGNED_INT,line_at,lines);
    }
    if(points){
        rlEnableShader(tree_fast_points.shader.id);
        rlSetUniform(tree_fast_points.gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_fast_points.opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->point_ebo);glMultiDrawElements(GL_POINTS,point_counts,GL_UNSIGNED_INT,point_at,points);
    }
    rlEnableVertexBufferElement(set->prune_ebo); /* what the vertex array held */
}
/* Fragments of a GL line between two clip-space points (x,y,w) in a view of
 * half_w x half_h pixels each side of the centre: the longer axis of the part
 * in front of the eye and inside the view. */
static float tree_lod_line_pixels(float ax,float ay,float aw,float bx,float by,float bw,float half_w,float half_h){
    const float near=.01f;
    if(aw<near&&bw<near)return 0;
    if(aw<near){float u=(near-aw)/(bw-aw);ax+=(bx-ax)*u;ay+=(by-ay)*u;aw=near;}
    else if(bw<near){float u=(near-bw)/(aw-bw);bx+=(ax-bx)*u;by+=(ay-by)*u;bw=near;}
    float x=ax/aw*half_w,y=ay/aw*half_h,dx=bx/bw*half_w-x,dy=by/bw*half_h-y,enter=0,leave=1;
    const float step[4]={-dx,dx,-dy,dy},room[4]={x+half_w,half_w-x,y+half_h,half_h-y};
    for(int side=0;side<4;side++){
        if(step[side]==0){if(room[side]<0)return 0;continue;}
        float at=room[side]/step[side];
        if(step[side]<0){if(at>leave)return 0;if(at>enter)enter=at;}
        else{if(at<enter)return 0;if(at<leave)leave=at;}
    }
    return fmaxf(fabsf(dx),fabsf(dy))*(leave-enter);
}
/* Far-first thinning. When the camera is near the root the whole tree is in
 * view and its far levels cost tens of millions of blended fragments that
 * saturate into one mass. Estimate each level's fragments from the sample,
 * serve the levels nearest the camera in full, and give every farther level a
 * share of what is left of the budget. A pure function of the camera pose and
 * the uploaded geometry, so pausing, seeking and reverse play are stable.
 * width/height/line_px/point are in pixels of the target being drawn. */
static void tree_lod_plan(const TreeTuning *q,const TreeDraw *draws,int draw_count,TreeFocus f,Matrix m,float fog_distance,
                          float reveal_limit,float width,float height,float line_px,const float point[3],TreeLodPlan *plan){
    float spacing=tree_ply_spacing(),depth_scale=tree_depth_scale(f),half_w=width*.5f,half_h=height*.5f;
    float cost[TREE_LOD_LEVELS]={0},drawn[TREE_LOD_LEVELS]={0};
    memset(plan,0,sizeof(*plan));
    for(int p=0;p<TREE_LOD_LEVELS;p++){
        plan->levels[p][0]=2;plan->levels[p][1]=1;plan->levels[p][2]=1;plan->kept[p]=1;
        plan->levels[p][3]=expf(-fmaxf(0,p*spacing-f.front-100)/fog_distance);
    }
    if((q->budget<=0&&!q->log)||!tree_lod_sample)return;
    for(int i=0;i<draw_count;i++){
        const TreeDraw *d=&draws[i];if(d->gain<=0||d->opacity<=0)continue;
        for(int iteration=d->first;iteration<=d->last;iteration++)for(int p=1;p<TREE_LOD_LEVELS;p++){
            const TreeLodBucket *b=&tree_lod_bucket[d->context][iteration][p];
            if(!b->samples||p*spacing<=f.front)continue; /* empty, or wholly behind the eye */
            /* The same tests the vertex shader applies to this level. */
            float a=tree_edge_alpha(d->context,p)/255.f;
            bool lines=fminf(.8f,a*d->gain)*plan->levels[p-1][3]*d->opacity>=q->alpha_floor&&p-1<reveal_limit;
            bool points=fminf(.95f,a*d->gain*5)*plan->levels[p][3]*d->opacity>=q->alpha_floor&&p<reveal_limit;
            if(!lines&&!points)continue;
            float line_sum=0,point_sum=0;int in_view=0;
            for(int k=0;k<b->samples;k++){
                const TreeLodSample *s=&tree_lod_sample[b->first+k];
                /* The vertex shader's transform: semantic zoom about the focus, compressed depth, then mvp. */
                float z=f.front+(s->ply*spacing-f.front)*depth_scale,x=(s->bx-f.center.x)*f.scale.x,y=(s->by-f.center.y)*f.scale.y;
                float bx=m.m0*x+m.m4*y+m.m8*z+m.m12,by=m.m1*x+m.m5*y+m.m9*z+m.m13,bw=m.m3*x+m.m7*y+m.m11*z+m.m15;
                if(lines){
                    z-=spacing*depth_scale;x=(s->ax-f.center.x)*f.scale.x;y=(s->ay-f.center.y)*f.scale.y;
                    float pixels=tree_lod_line_pixels(m.m0*x+m.m4*y+m.m8*z+m.m12,m.m1*x+m.m5*y+m.m9*z+m.m13,m.m3*x+m.m7*y+m.m11*z+m.m15,bx,by,bw,half_w,half_h);
                    line_sum+=pixels;in_view+=pixels>0;
                }
                if(points&&s->prune&&bw>.01f&&fabsf(bx)<=bw&&fabsf(by)<=bw){
                    float size=Clamp(point[0]/bw,point[1],point[2]);point_sum+=size*size;in_view++;
                }
            }
            /* An edge or point that reaches the screen is shaded and set up
             * in its tiles however few pixels it covers; on this GPU that
             * outweighs the pixels of a short streak or a prune point. */
            drawn[p]+=(float)in_view*b->edges/b->samples;
            cost[p]+=(line_sum*line_px+point_sum)*b->edges/b->samples;
        }
    }
    /* The charge for primitives (tree.lod_primitive_cost). With an onset it
     * applies only to frames whose pixels alone are well over the budget (the
     * overview and the bottom of a PV switch, where tens of thousands of tiny
     * far edges cost more than their pixels); ordinary travel keeps the
     * pixel-only plan. It phases in over one budget, so nothing pops. */
    float pixels=0,charge=q->primitive,budget=q->budget;
    for(int p=1;p<TREE_LOD_LEVELS;p++)pixels+=cost[p];
    if(q->onset>0&&q->budget>0){
        float factor=Clamp(pixels/q->budget-q->onset,0,1);
        charge*=factor;if(q->charged_budget>0)budget=q->budget+(q->charged_budget-q->budget)*factor;
    }
    for(int p=1;p<TREE_LOD_LEVELS;p++){cost[p]+=charge*drawn[p];plan->estimate+=cost[p];plan->primitives+=drawn[p];}
    /* Ordinary forward travel sits just under the budget and now and then a
     * little over it. A frame within the slack is drawn whole, and the
     * allowance then falls back to the budget over the next half budget, so
     * thinning sets in gradually and only for frames that really are heavy. */
    float over=budget>0?plan->estimate/budget:0;
    float remaining=budget*(1+q->slack*Clamp((1.5f+q->slack-over)*2,0,1));
    /* Nearest level first: each farther level may take a share of what is
     * left, so the farthest still get something; what the farthest did not
     * need then goes back to the thinned levels, again nearest first. */
    int complete=budget>0?(int)floorf(f.ply)+q->near_plies:TREE_LOD_LEVELS;
    for(int p=1;p<TREE_LOD_LEVELS;p++){
        if(cost[p]>0&&p>complete)plan->kept[p]=fminf(1,fmaxf(0,remaining)*q->share/cost[p]);
        remaining-=cost[p]*plan->kept[p];
    }
    for(int p=1;p<TREE_LOD_LEVELS&&remaining>0;p++)if(plan->kept[p]<1){
        float more=fminf(cost[p]*(1-plan->kept[p]),remaining);
        plan->kept[p]+=more/cost[p];remaining-=more;
    }
    for(int p=1;p<TREE_LOD_LEVELS;p++){
        float keep=plan->kept[p];plan->planned+=cost[p]*keep;plan->primitives_planned+=drawn[p]*keep;
        if(keep>=1)continue;
        /* Every edge has a fixed rank in 0..1 and is drawn while its rank is
         * below its level's share, fading over the last quarter of the share
         * so that edges come and go singly, never a level at once. The band
         * closes as the share nears one, where the level is exactly complete.
         * The kept edges are brightened to stand for the dropped ones. */
        float band=.25f*keep*fminf(1,2*(1-keep));
        plan->levels[p][0]=keep;plan->levels[p][1]=1/fmaxf(band,1e-6f);
        plan->levels[p][2]=keep>0?fminf(q->boost,1/(keep-band*.5f)):1;
    }
}
/* ---- Level of detail (tree.detail) -------------------------------------------
 * The TREE panel's sliders (tree_detail.h) and the plan of each frame. See
 * TREE_GEOMETRY.txt, "LEVEL OF DETAIL". Render thread. */
static TreeDetailSlider tree_detail_table[]={
    {"DETAIL","px","right: coarser; a branch is drawn in full only while each of its moves spans this many pixels",1,24,3,3,true,1},
    {"REACH","plies","right: full detail further ahead of the camera; past it each ply keeps a quarter of the lines",0,12,8,8,false,1},
#ifdef __APPLE__
#define TREE_DETAIL_BUDGET_DEFAULT 600   /* the Mac's GPU: ~26 times the Pi 5's per edge */
#else
#define TREE_DETAIL_BUDGET_DEFAULT 65    /* the Pi 5: ~7.7 ms of GPU for edges, inside a 14.3 ms frame */
#endif
    {"BUDGET","k edges","right: more lines a frame (counted as short on-screen edges at the Pi's cost) before DETAIL rises",10,1500,TREE_DETAIL_BUDGET_DEFAULT,TREE_DETAIL_BUDGET_DEFAULT,true,0},
    {"GLOW","x","right: thinned branches brighter, standing in for the lines not drawn",1,8,3,3,true,1},
};
#define TREE_DETAIL_COUNT ((int)(sizeof(tree_detail_table)/sizeof(tree_detail_table[0])))
/* tree.detail = 2: MAX_EDGES, the panel's sliders instead of the four above (TREE_GEOMETRY.txt,
 * "MAX EDGES"). MAX_EDGES is a share of all the lines loaded into the frame's layers. */
static TreeDetailSlider tree_max_table[]={
#ifdef __APPLE__
#define TREE_MAX_EDGES_DEFAULT 5     /* the Mac: with the coverage policy 97 % like every line in view (tests/TREE_DENSITY.txt), ~2 ms of its GPU */
#else
#define TREE_MAX_EDGES_DEFAULT 1     /* the Pi 5, measured 2026-11-17 on the show (crt): 2 % dropped the flight to 42-45 fps
                                      * (t 19-28 s); 1 % holds 70 there apart from short dips (avg ~67, start 55). Was 2. */
#endif
    {"MAX_EDGES","%","right: more lines; past this share of all loaded lines, lines are thinned where they overlap most (tree.max_policy 0: farthest cut first)",.01f,100,TREE_MAX_EDGES_DEFAULT,TREE_MAX_EDGES_DEFAULT,true,2},
    {"FADE","x","right: farther lines dimmer; the farthest drawn is 1/(1+4 FADE) as bright as the nearest; 0: all equally bright",0,4,.25f,.25f,false,2},
};
#define TREE_MAX_COUNT ((int)(sizeof(tree_max_table)/sizeof(tree_max_table[0])))
static bool tree_detail_defaults_read;
static TreeDetailStats tree_detail_last;
/* The sliders the panel shows: MAX_EDGES's with tree.detail = 2, else the level of detail's. */
static TreeDetailSlider *tree_sliders(int *count){
    if(tree_detail_setting()>=2){*count=TREE_MAX_COUNT;return tree_max_table;}
    *count=TREE_DETAIL_COUNT;return tree_detail_table;
}
static void tree_slider_put(TreeDetailSlider *s,float value){s->value=value<s->min?s->min:value>s->max?s->max:value;}
int tree_detail_slider_count(void){int n;tree_sliders(&n);return n;}
TreeDetailSlider tree_detail_slider(int index){
    int n;TreeDetailSlider *table=tree_sliders(&n);
    if(index<0||index>=n)return (TreeDetailSlider){0};
    return table[index];
}
void tree_detail_set_value(int index,float value){
    int n;TreeDetailSlider *table=tree_sliders(&n);
    if(index<0||index>=n||!isfinite(value))return;
    tree_slider_put(&table[index],value);
}
TreeDetailStats tree_detail_stats(void){return tree_detail_last;}
/* The slider defaults may be set for a run (measurement: LAB_QUALITY=tree.detail_px=6,...,
 * tree.max_edges_pct=5,tree.fade=0); read once, then only the panel moves them. */
static void tree_detail_read_defaults(void){
    if(tree_detail_defaults_read)return;
    tree_detail_defaults_read=true;
    const char *names[]={"tree.detail_px","tree.detail_reach","tree.detail_budget_k","tree.detail_glow"};
    for(int i=0;i<TREE_DETAIL_COUNT&&i<4;i++){
        float v=lab_quality(names[i],-1);
        if(v>=0){tree_slider_put(&tree_detail_table[i],v);tree_detail_table[i].initial=tree_detail_table[i].value;}
    }
    const char *max_names[]={"tree.max_edges_pct","tree.fade"};
    for(int i=0;i<TREE_MAX_COUNT&&i<2;i++){
        float v=lab_quality(max_names[i],-1);
        if(v>=0){tree_slider_put(&tree_max_table[i],v);tree_max_table[i].initial=tree_max_table[i].value;}
    }
}
/* A chunk on screen this frame: the log2 offset of its threshold (u - 2 log2 DETAIL is
 * log2 of threshold/largest key), the pixels one of its edges and prune points cost,
 * and what is submitted. */
typedef struct { int block; float u,len,plen,share; bool lines,points; int edges,prunes; } TreeDetailItem;
typedef struct {
    float levels[TREE_LOD_LEVELS][4]; /* per child level: x log2 of the keep factor (tree_detail_vs), y fog */
    int first[16],count[16];          /* the items of each layer, in drawing order */
    float detail_px,kept,fragments,submitted,cost_ms;
    int deepest,items;
} TreeDetailPlan;
static TreeDetailItem *tree_detail_items;static int tree_detail_item_capacity;
/* Edges (or prune points) of a chunk whose key is below 2^x times its largest key: exact
 * at the bins' edges and linear in between (whole: every bin the threshold reaches). */
static float tree_chunk_count(const int at[TREE_BLOCK_BINS+1],float x,bool whole){
    float pos=64+4*x;
    if(pos>=64)return (float)at[64];
    if(pos<0)return whole?(float)at[1]:0;
    int b=(int)pos;
    return whole?(float)at[b+1]:at[b]+(at[b+1]-at[b])*(pos-b);
}
/* What the edge pass costs the Pi 5's GPU (measured 2026-11-16, phase2b_lanes/bench_lines:
 * the edge shader on a 1600x1200 blended target): an edge or prune point that reaches the
 * screen ~86 ns plus ~2.2 ns a pixel it covers (2-pixel lines); one sent but dropped by
 * the vertex shader ~7.3 ns. A short on-screen edge (~9 px) is ~119 ns: BUDGET counts those. */
#define TREE_COST_SHOWN_NS 86.f
#define TREE_COST_PIXEL_NS 2.2f
#define TREE_COST_SENT_NS 7.3f
#define TREE_COST_UNIT_NS 119.f
static float tree_detail_eval(const TreeDetailItem *items,int n,float log_detail,float band_reach,float *kept,float *fragments){
    const TreeBlockSet *sets=tree_block_sets;float k=0,frag=0,sent=0;
    for(int i=0;i<n;i++){
        const TreeDetailItem *it=&items[i];
        /* items of both vertex arrays: the block index is tagged with the array in bit 30 */
        const TreeBlock *b=&sets[it->block>>30].blocks[it->block&0x3fffffff];float x=it->u-2*log_detail;
        float e=it->lines?tree_chunk_count(b->edge_at,x,false):0,p=it->points?tree_chunk_count(b->point_at,x,false):0;
        float se=it->lines?tree_chunk_count(b->edge_at,x+band_reach,true):0,sp=it->points?tree_chunk_count(b->point_at,x+band_reach,true):0;
        k+=(e+p)*it->share;frag+=(e*it->len+p*it->plen)*it->share;sent+=fmaxf(0,se+sp-(e+p)*it->share);
    }
    *kept=k;*fragments=frag;
    return k*TREE_COST_SHOWN_NS+frag*TREE_COST_PIXEL_NS+sent*TREE_COST_SENT_NS; /* ns */
}
/* The plan: which chunks can be on screen, the per-level factors of the detail rule,
 * and DETAIL raised (in the log domain, by bisection) until the frame's edges and
 * prune points fit the edge budget and their pixels the fragment budget. A pure
 * function of the camera pose, the sliders and the uploaded geometry. */
static void tree_detail_plan(const TreeTuning *q,const TreeDraw *draws,int draw_count,TreeFocus f,Camera3D c,Matrix m,float fog_distance,
                             float reveal_limit,float width,float height,float line_px,const float point[3],const TreeCull *cull,bool full,TreeDetailPlan *plan){
    float spacing=tree_ply_spacing(),depth_scale=tree_depth_scale(f),half_w=width*.5f,half_h=height*.5f;
    memset(plan,0,sizeof(*plan));
    float ls2[TREE_LOD_LEVELS],true_ls2[TREE_LOD_LEVELS];
    float focal=height*.5f/tanf(c.fovy*DEG2RAD*.5f),zoom=sqrtf(fabsf(f.scale.x*f.scale.y));
    Vector3 forward=Vector3Normalize(Vector3Subtract(c.target,c.position));
    for(int p=0;p<TREE_LOD_LEVELS;p++){
        plan->levels[p][1]=expf(-fmaxf(0,p*spacing-f.front-100)/fog_distance);
        /* Pixels per layout unit at the level's depth, on the view axis. */
        float z=f.front+(p*spacing-f.front)*depth_scale;
        float w=forward.x*(c.target.x-c.position.x)+forward.y*(c.target.y-c.position.y)+forward.z*(z-c.position.z);
        if(full||w<=1e-3f)ls2[p]=true_ls2[p]=200;
        else{true_ls2[p]=2*log2f(focal/w*zoom);ls2[p]=true_ls2[p]-2*fmaxf(0,p-f.ply-q->reach);}
    }
    /* DETAIL is set for the Pi's 2-pixel lines: with lines line_px wide the cell is
     * line_px/2 of it, so a driver with 1-pixel lines (the Mac) covers the same share
     * of a dense region with twice the lines each way. */
    float log_detail0=log2f(fmaxf(q->detail_px*line_px*.5f,.25f));
    int n=0;
    for(int i=0;i<draw_count&&i<16;i++){
        const TreeDraw *d=&draws[i];plan->first[i]=n;
        const TreeBlockSet *set=&tree_block_sets[d->context];
        if(d->gain<=0||d->opacity<=0||!set->ready||!set->chunked)continue;
        for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++)
        for(int gi=set->iteration_group_first[iteration];gi<set->iteration_group_first[iteration]+set->iteration_groups[iteration];gi++){
            const TreeChunkGroup *g=&set->groups[gi];int p=g->level;
            if(p<1||p>=TREE_LOD_LEVELS)continue;
            /* The same tests as the vertex shader, for the group's brightest vertex. */
            bool group_lines=p-1<reveal_limit&&fminf(.8f,g->alpha*d->gain*q->glow)*plan->levels[p-1][1]*d->opacity>=q->alpha_floor;
            bool group_points=p<reveal_limit&&fminf(.95f,g->alpha*d->gain*5*q->glow)*plan->levels[p][1]*d->opacity>=q->alpha_floor;
            if(!group_lines&&!group_points)continue;
            /* Nothing of the group can be kept at the slider's DETAIL (raising it only removes more):
             * skip it, unless it holds never-thinned edges. */
            float skip_below=-16.5f+2*log_detail0-log2f(1+q->band);
            if(!g->always&&ls2[p]<100&&g->umax+ls2[p]<skip_below)continue;
            int view=cull->all?2:tree_box_test(g->x0,g->y0,g->x1,g->y1,p,cull);
            if(!view)continue;
            for(int j=g->first;j<g->first+g->count;j++){
                const TreeBlock *b=&set->blocks[j];
                bool lines=group_lines&&b->edge_at[64]&&fminf(.8f,b->alpha*d->gain*q->glow)*plan->levels[p-1][1]*d->opacity>=q->alpha_floor;
                bool points=group_points&&b->point_at[64]&&fminf(.95f,b->alpha*d->gain*5*q->glow)*plan->levels[p][1]*d->opacity>=q->alpha_floor;
                if((!lines&&!points)||(ls2[p]<100&&b->edge_at[1]==0&&b->point_at[1]==0&&b->lsmax2-b->lkmax+ls2[p]<skip_below)||(view==1&&tree_block_outside(b,cull)))continue;
                if(n>=tree_detail_item_capacity){
                    int capacity=tree_detail_item_capacity?tree_detail_item_capacity*2:4096;
                    TreeDetailItem *grown=realloc(tree_detail_items,(size_t)capacity*sizeof(*grown));
                    if(!grown)goto planned;
                    tree_detail_items=grown;tree_detail_item_capacity=capacity;
                }
                TreeDetailItem *it=&tree_detail_items[n++];
                /* chunks sorted by rank alone (built for MAX_EDGES) are submitted whole; the shader decides */
                *it=(TreeDetailItem){.block=j|(d->context?1<<30:0),.u=ls2[p]>=100||set->keyed==2?1000:b->lsmax2+ls2[p]-b->lkmax,.share=1,.lines=lines,.points=points};
                /* What one edge and one prune point of this chunk cost in pixels: its middle edge, projected. */
                float za=f.front+((p-1)*spacing-f.front)*depth_scale,zb=f.front+(p*spacing-f.front)*depth_scale;
                float ax=(b->sample[0]-f.center.x)*f.scale.x,ay=(b->sample[1]-f.center.y)*f.scale.y;
                float bx=(b->sample[2]-f.center.x)*f.scale.x,by=(b->sample[3]-f.center.y)*f.scale.y;
                float bw=m.m3*bx+m.m7*by+m.m11*zb+m.m15;
                if(lines)it->len=line_px*fmaxf(1,tree_lod_line_pixels(m.m0*ax+m.m4*ay+m.m8*za+m.m12,m.m1*ax+m.m5*ay+m.m9*za+m.m13,m.m3*ax+m.m7*ay+m.m11*za+m.m15,
                                                                    m.m0*bx+m.m4*by+m.m8*zb+m.m12,m.m1*bx+m.m5*by+m.m9*zb+m.m13,bw,half_w,half_h));
                if(points&&bw>.01f){float size=Clamp(point[0]/bw,point[1],point[2]);it->plen=size*size;}
                /* The part of a chunk that lies across the edge of the view counts in proportion: the share
                 * of its box, projected at both of its levels' depths, that is on screen. (A chunk of a near
                 * level around the camera may hold a thousand edges of which a few are in view.) */
                it->share=1;
                if(view==1){
                    float lo_x=INFINITY,lo_y=INFINITY,hi_x=-INFINITY,hi_y=-INFINITY;bool behind=false;
                    for(int c=0;c<8&&!behind;c++){
                        float x=((c&1?b->x1:b->x0)-f.center.x)*f.scale.x,y=((c&2?b->y1:b->y0)-f.center.y)*f.scale.y,z=c&4?zb:za;
                        float w=m.m3*x+m.m7*y+m.m11*z+m.m15;
                        if(w<=.01f){behind=true;break;}
                        float nx=(m.m0*x+m.m4*y+m.m8*z+m.m12)/w,ny=(m.m1*x+m.m5*y+m.m9*z+m.m13)/w;
                        lo_x=fminf(lo_x,nx);hi_x=fmaxf(hi_x,nx);lo_y=fminf(lo_y,ny);hi_y=fmaxf(hi_y,ny);
                    }
                    if(!behind){
                        float area=fmaxf(hi_x-lo_x,1e-6f)*fmaxf(hi_y-lo_y,1e-6f);
                        float in=fmaxf(0,fminf(hi_x,1)-fmaxf(lo_x,-1))*fmaxf(0,fminf(hi_y,1)-fmaxf(lo_y,-1));
                        it->share=Clamp(in/area,.002f,1);
                    }
                }
            }
        }
        plan->count[i]=n-plan->first[i];
    }
planned:
    for(int i=0;i<draw_count&&i<16;i++)if(plan->first[i]+plan->count[i]>n)plan->count[i]=n-plan->first[i]>0?n-plan->first[i]:0;
    plan->items=n;
    float log_detail=log_detail0,kept,fragments,band_reach=log2f(1+q->band);
    /* The limit: BUDGET short on-screen edges' worth of GPU time (TREE_COST_*). */
    float limit=q->edge_budget*TREE_COST_UNIT_NS,cost=tree_detail_eval(tree_detail_items,n,log_detail,band_reach,&kept,&fragments);
    if(!full&&limit>0&&cost>limit){
        float lo=log_detail,hi=log_detail+8; /* DETAIL raised up to 256 times, to 1/128 of an octave (0.5 %) */
        for(int step=0;step<10;step++){
            float mid=(lo+hi)*.5f;
            if(tree_detail_eval(tree_detail_items,n,mid,band_reach,&kept,&fragments)>limit)lo=mid;else hi=mid;
        }
        log_detail=hi;cost=tree_detail_eval(tree_detail_items,n,log_detail,band_reach,&kept,&fragments);
    }
    plan->cost_ms=cost*1e-6f;
    for(int p=0;p<TREE_LOD_LEVELS;p++){
        plan->levels[p][0]=ls2[p]>=100?100:ls2[p]-2*log_detail-64;
        plan->levels[p][2]=ls2[p]>=100?200:true_ls2[p]; /* log2 (px per unit)^2 without REACH: the prune points' cap */
    }
    /* Submit every bin the fade band can reach. */
    float reach=band_reach,submitted=0;int deepest=0;
    for(int i=0;i<n;i++){
        TreeDetailItem *it=&tree_detail_items[i];const TreeBlock *b=&tree_block_sets[it->block>>30].blocks[it->block&0x3fffffff];
        float x=it->u-2*log_detail+reach;
        it->edges=it->lines?(int)tree_chunk_count(b->edge_at,x,true):0;it->prunes=it->points?(int)tree_chunk_count(b->point_at,x,true):0;
        submitted+=it->edges+it->prunes;
        if(it->edges&&b->level>deepest)deepest=b->level;
    }
    plan->detail_px=exp2f(log_detail)*2/line_px;plan->kept=kept;plan->fragments=fragments;plan->submitted=submitted;plan->deepest=deepest;
}
/* ---- MAX_EDGES (tree.detail = 2) ----------------------------------------------------
 * What a frame draws depends on where the camera is, not on the animation clock
 * (TREE_GEOMETRY.txt, "MAX EDGES"). Every line of the frame's layers that is in view is a
 * candidate, all plies included. A line is kept or cut whole, with its prune point, by the
 * distance from the camera to its child end (where the point sits; the child is OpenGL's
 * provoking vertex of the line): when the lines in view number more than MAX_EDGES (a share
 * of every line in the frame's layers), the cut distance is placed so that about MAX_EDGES
 * of them have their child end nearer than it, chunks wholly past it are not submitted,
 * and the shader (tree_max_vs) fades lines out across the cut, over the distances that hold
 * TREE_MAX_BAND of MAX_EDGES. Nothing else removes a line.
 * The counts are exact for chunks partly in view (each line is tested; the vertex arrays
 * stay on the CPU in this mode, tree_upload_adopt) and assume an even spread of distances
 * inside chunks wholly in view. Render thread. */
typedef struct { float dmin,dmax,count; } TreeMaxSpan;   /* count: lines spread evenly over dmin..dmax; 0 for exact chunks */
static TreeMaxSpan *tree_max_spans;static int tree_max_span_capacity;
static float *tree_max_exact;static long tree_max_exact_count,tree_max_exact_capacity; /* parent distances, lines of chunks partly in view */
#define TREE_MAX_BAND .10f /* the cut fades over this share of MAX_EDGES, half each side of it */
#define TREE_MAX_BINS 4096
static double tree_max_hist[TREE_MAX_BINS];
typedef struct {
    float outer,inv_band,fade_k,fade_near,px_unit; /* the shader's cut (outer end, 1/width), FADE's slope and start, px per layout unit at unit depth */
    Vector3 eye;
    double total,in_view,budget,drawn,dmin,dmax,cut;  /* lines: in the layers, in view, allowed, drawn; distances in view, the cut (inf: none) */
    long exact;                                      /* lines counted one by one */
    int deepest;
    double submitted;int items;                      /* lines and prune points handed to the GPU, in `items` chunk ranges (tree_detail_items) */
} TreeMaxFrame;
static TreeMaxFrame tree_max_frame;
static bool tree_max_push(float d){
    if(tree_max_exact_count>=tree_max_exact_capacity){
        long capacity=tree_max_exact_capacity?tree_max_exact_capacity*2:1<<16;
        float *grown=realloc(tree_max_exact,(size_t)capacity*sizeof(*grown));if(!grown)return false;
        tree_max_exact=grown;tree_max_exact_capacity=capacity;
    }
    tree_max_exact[tree_max_exact_count++]=d;return true;
}
/* Whether the segment a-b (clip coordinates) reaches the view volume, widened by mx, my. */
static bool tree_max_segment_in_view(const float a[4],const float b[4],float mx,float my){
    for(int k=0;k<6;k++){
        int axis=k>>1;float s=(k&1)?-1.f:1.f,widen=axis==0?1+mx:axis==1?1+my:1;
        if(a[3]*widen+s*a[axis]<0&&b[3]*widen+s*b[axis]<0)return false;
    }
    return true;
}
static void tree_max_plan(const TreeTuning *q,const TreeDraw *draws,int draw_count,TreeFocus f,Camera3D c,Matrix m,float reveal_limit,
                          float height,const TreeCull *cull,bool full,TreeDetailPlan *plan){
    memset(plan,0,sizeof(*plan));
    TreeMaxFrame *mf=&tree_max_frame;memset(mf,0,sizeof(*mf));
    float spacing=tree_ply_spacing(),ds=tree_depth_scale(f);Vector3 eye=c.position;
    int n=0;double total=0,in_view=0,dlo=INFINITY,dhi=0;tree_max_exact_count=0;
    for(int i=0;i<draw_count&&i<16;i++){
        const TreeDraw *d=&draws[i];plan->first[i]=n;
        const TreeBlockSet *set=&tree_block_sets[d->context];
        if(d->gain<=0||d->opacity<=0||!set->ready||!set->chunked)continue;
        const TreeVertex *vertices=tree_cpu_vertices[d->context];
        for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++)
        for(int gi=set->iteration_group_first[iteration];gi<set->iteration_group_first[iteration]+set->iteration_groups[iteration];gi++){
            const TreeChunkGroup *g=&set->groups[gi];
            total+=g->edges;
            if(g->z0>=reveal_limit*spacing)continue; /* the clock's reveal: only with tree.clock_limits (else past every ply) */
            int view=cull->all?2:tree_box_test_z(g->x0,g->y0,g->x1,g->y1,g->z0,g->z1,cull);
            if(!view)continue;
            for(int j=g->first;j<g->first+g->count;j++){
                const TreeBlock *b=&set->blocks[j];
                int edges=b->edge_at[TREE_BLOCK_BINS],points=b->point_at[TREE_BLOCK_BINS];
                if(!edges&&!points)continue;
                int chunk_view=view==2?2:tree_box_test_z(b->x0,b->y0,b->x1,b->y1,b->z0,b->z1,cull);
                if(!chunk_view)continue;
                if(n>=tree_detail_item_capacity||n>=tree_max_span_capacity){
                    int capacity=tree_detail_item_capacity>tree_max_span_capacity?tree_detail_item_capacity:tree_max_span_capacity;
                    capacity=capacity?capacity*2:4096;
                    TreeDetailItem *grown=realloc(tree_detail_items,(size_t)capacity*sizeof(*grown));
                    if(!grown)goto planned;
                    tree_detail_items=grown;tree_detail_item_capacity=capacity;
                    TreeMaxSpan *spans=realloc(tree_max_spans,(size_t)capacity*sizeof(*spans));
                    if(!spans)goto planned;
                    tree_max_spans=spans;tree_max_span_capacity=capacity;
                }
                TreeMaxSpan span;
                if(chunk_view==1&&vertices&&set->lines){
                    /* Partly in view: every line tested, its child end's distance kept. */
                    long before=tree_max_exact_count;float emin=INFINITY,emax=0;const Matrix mm=m;
                    for(int e=0;e<edges;e++){
                        unsigned vi=set->lines[2*((size_t)b->first+e)];const TreeVertex *ends=&vertices[vi];
                        float w[2][4],px=0,py=0,pz=0;
                        for(int s=0;s<2;s++){
                            float x=(ends[s].x-f.center.x)*f.scale.x,y=(ends[s].y-f.center.y)*f.scale.y,z=f.front+(ends[s].z-f.front)*ds;
                            if(s){px=x;py=y;pz=z;}
                            w[s][0]=mm.m0*x+mm.m4*y+mm.m8*z+mm.m12;w[s][1]=mm.m1*x+mm.m5*y+mm.m9*z+mm.m13;
                            w[s][2]=mm.m2*x+mm.m6*y+mm.m10*z+mm.m14;w[s][3]=mm.m3*x+mm.m7*y+mm.m11*z+mm.m15;
                        }
                        if(!tree_max_segment_in_view(w[0],w[1],cull->mx,cull->my))continue;
                        float dd=sqrtf((px-eye.x)*(px-eye.x)+(py-eye.y)*(py-eye.y)+(pz-eye.z)*(pz-eye.z));
                        if(!tree_max_push(dd))break;
                        emin=fminf(emin,dd);emax=fmaxf(emax,dd);
                    }
                    long counted=tree_max_exact_count-before;
                    if(!counted&&!points)continue; /* nothing of it in view */
                    if(!counted){emin=0;emax=0;}
                    span=(TreeMaxSpan){emin,emax,0};in_view+=counted;
                }else{
                    /* Wholly in view (or no CPU copy): its lines' child ends, spread over the box at the children's plies
                     * (one ply; the last level holds every deeper ply). */
                    float pz1=b->z1,pz0=fminf(b->z1,fmaxf(b->z0+spacing,b->level*spacing));
                    float xa=(b->x0-f.center.x)*f.scale.x,xb=(b->x1-f.center.x)*f.scale.x,ya=(b->y0-f.center.y)*f.scale.y,yb=(b->y1-f.center.y)*f.scale.y;
                    float za=f.front+(pz0-f.front)*ds,zb=f.front+(pz1-f.front)*ds;
                    float lx=fminf(xa,xb),hx=fmaxf(xa,xb),ly=fminf(ya,yb),hy=fmaxf(ya,yb),lz=fminf(za,zb),hz=fmaxf(za,zb);
                    float nx=Clamp(eye.x,lx,hx)-eye.x,ny=Clamp(eye.y,ly,hy)-eye.y,nz=Clamp(eye.z,lz,hz)-eye.z;
                    float fx=fmaxf(fabsf(lx-eye.x),fabsf(hx-eye.x)),fy=fmaxf(fabsf(ly-eye.y),fabsf(hy-eye.y)),fz=fmaxf(fabsf(lz-eye.z),fabsf(hz-eye.z));
                    span=(TreeMaxSpan){sqrtf(nx*nx+ny*ny+nz*nz),sqrtf(fx*fx+fy*fy+fz*fz),(float)edges};
                    in_view+=edges;
                }
                tree_detail_items[n]=(TreeDetailItem){.block=j|(d->context?1<<30:0),.share=1,.lines=edges>0,.points=points>0,.edges=edges,.prunes=points};
                tree_max_spans[n]=span;
                if(span.count>0||span.dmax>0){dlo=fmin(dlo,span.dmin);dhi=fmax(dhi,span.dmax);}
                n++;
            }
        }
        plan->count[i]=n-plan->first[i];
    }
planned:
    for(int i=0;i<draw_count&&i<16;i++)if(plan->first[i]+plan->count[i]>n)plan->count[i]=n-plan->first[i]>0?n-plan->first[i]:0;
    /* MAX_EDGES: the cut, from a histogram of the child ends' distances (log bins). */
    double budget=full?total:q->max_edges*total,cut=INFINITY,band_lo=0,band_hi=0;
    if(in_view>budget){
        if(budget<1||!(dhi>0))cut=0;
        else if(!(dhi>fmax(dlo,0)*(1+1e-6)))cut=INFINITY; /* every line in view at one distance: distance cannot choose, all are drawn */
        else{
            double l0=log(fmax(dlo,dhi*1e-7)),l1=log(dhi)+1e-9,scale=TREE_MAX_BINS/(l1-l0);
            memset(tree_max_hist,0,sizeof(tree_max_hist));
            #define TREE_MAX_BIN(d) ((int)fmin(TREE_MAX_BINS-1,fmax(0,(log(fmax((d),1e-30))-l0)*scale)))
            for(long k=0;k<tree_max_exact_count;k++)tree_max_hist[TREE_MAX_BIN(tree_max_exact[k])]+=1;
            /* l2-camera: chunks wholly in view spread their lines evenly over dmin..dmax. A bin gets the
             * share of a span between its edges, G(edge[b+1]) - G(edge[b]) with G(x) the span's lines
             * nearer than x: summed over every span at once with running sums over the edges (a slope and
             * an offset from the edge after dmin, the whole count from the edge after dmax), O(1) a chunk
             * instead of O(its bins). The same histogram as bin by bin, except that the lines of a span
             * nearer than the lowest edge (dhi 1e-7) now count in bin 0 instead of being dropped; with the
             * whole tree in view this took 5-8 ms a frame on the Mac (7,000 chunks, hundreds of bins each). */
            static double edge_slope[TREE_MAX_BINS+2],edge_offset[TREE_MAX_BINS+2],edge_done[TREE_MAX_BINS+2];
            memset(edge_slope,0,sizeof(edge_slope));memset(edge_offset,0,sizeof(edge_offset));memset(edge_done,0,sizeof(edge_done));
            for(int k=0;k<n;k++){
                const TreeMaxSpan *s=&tree_max_spans[k];if(!(s->count>0))continue;
                int b0=TREE_MAX_BIN(s->dmin),b1=TREE_MAX_BIN(s->dmax);
                if(b0==b1||!(s->dmax>s->dmin)){tree_max_hist[b0]+=s->count;continue;}
                double per=s->count/(s->dmax-s->dmin);
                edge_slope[b0+1]+=per;edge_offset[b0+1]-=per*s->dmin;
                edge_slope[b1+1]-=per;edge_offset[b1+1]+=per*s->dmin;edge_done[b1+1]+=s->count;
            }
            double running_slope=0,running_offset=0,running_done=0,below=0;
            for(int e=0;e<=TREE_MAX_BINS;e++){
                running_slope+=edge_slope[e];running_offset+=edge_offset[e];running_done+=edge_done[e];
                double nearer=running_slope*exp(l0+e/scale)+running_offset+running_done;
                if(e)tree_max_hist[e-1]+=nearer-below;
                below=nearer;
            }
            #undef TREE_MAX_BIN
            /* The distance by which `target` lines' child ends lie nearer (log bins, linear inside one). */
            #define TREE_MAX_QUANTILE(target,out) do{double acc_=0;(out)=dhi;\
                for(int bin=0;bin<TREE_MAX_BINS;bin++){\
                    if(acc_+tree_max_hist[bin]>=(target)){double frac_=tree_max_hist[bin]>0?((target)-acc_)/tree_max_hist[bin]:0;\
                        double lo_=exp(l0+bin/scale),hi_=exp(l0+(bin+1)/scale);(out)=lo_+(hi_-lo_)*frac_;break;}\
                    acc_+=tree_max_hist[bin];}}while(0)
            /* The band holds TREE_MAX_BAND of MAX_EDGES, half each side of the cut: lines fade in and out
             * a few at a time as the camera moves, however many share one distance (a whole ply of the
             * overview lies within a few percent of one distance). */
            /* ...and no wider than the lines in view exceed MAX_EDGES, so one line over it never dims many. */
            double half=fmin(budget*TREE_MAX_BAND*.5,in_view-budget);
            TREE_MAX_QUANTILE(budget,cut);
            TREE_MAX_QUANTILE(budget-half,band_lo);
            TREE_MAX_QUANTILE(budget+half,band_hi);
            #undef TREE_MAX_QUANTILE
        }
    }
    /* Submit only the chunks that reach inside the outer end of the cut's band. */
    double outer=isinf(cut)?INFINITY:cut<=0?0:fmax(band_hi,cut);
    int kept=0,deepest=0;
    for(int i=0;i<draw_count&&i<16;i++){
        int from=plan->first[i],count=plan->count[i];plan->first[i]=kept;
        for(int k=from;k<from+count;k++){
            if(!(tree_max_spans[k].dmin<outer))continue;
            tree_detail_items[kept]=tree_detail_items[k];tree_max_spans[kept]=tree_max_spans[k];kept++;
            const TreeBlock *b=&tree_block_sets[tree_detail_items[k].block>>30].blocks[tree_detail_items[k].block&0x3fffffff];
            if(tree_detail_items[k].edges){int p=(int)lroundf(b->z1/spacing);if(p>deepest)deepest=p;}
        }
        plan->count[i]=kept-plan->first[i];
    }
    plan->items=kept;
    double drawn=isinf(cut)?in_view:fmin(in_view,budget);
    plan->kept=(float)drawn;plan->submitted=0;plan->deepest=deepest;
    for(int k=0;k<kept;k++)plan->submitted+=tree_detail_items[k].edges+tree_detail_items[k].prunes;
    /* The shader's figures. */
    mf->outer=isinf(cut)?1e30f:(float)outer;mf->inv_band=isinf(cut)?1:(float)(1/fmax(outer-band_lo,fmax(outer,1)*1e-6));
    /* FADE over the distances drawn: from the nearest line in view to the cut (or the farthest in view). */
    double fade_far=isinf(cut)?dhi:outer,fade_near=isinf(dlo)?0:dlo;
    mf->fade_k=full||!(fade_far>fade_near)?0:(float)(4*q->fade/(fade_far-fade_near));mf->fade_near=(float)fade_near;mf->eye=eye;
    mf->px_unit=height*.5f/tanf(c.fovy*DEG2RAD*.5f)*sqrtf(fabsf(f.scale.x*f.scale.y));
    mf->total=total;mf->in_view=in_view;mf->budget=budget;mf->drawn=drawn;mf->dmin=isinf(dlo)?0:dlo;mf->dmax=dhi;mf->cut=cut;
    mf->exact=tree_max_exact_count;mf->deepest=deepest;mf->submitted=plan->submitted;mf->items=plan->items;
}
/* MAX_EDGES by coverage (tree.max_policy = 1): tree_cov_plan and its shader pair. */
#include "tree_coverage.inc"

/* ---- What the presented tree frame drew, for picking: the inspector's hover and click
 * (tree_inspect.inc) and the free camera's wheel (tree_explore.inc). The chunk ranges the frame
 * submitted, layer by layer, and the rule its shader then applied to each line (MAX_EDGES's
 * distance cut, the coverage share map, the segments' sweep floor and replay order), so a pick
 * offers exactly the lines on screen: in the flight (tree_scene_recorded) and in the segments
 * after it (tree_show.inc). Recorded by presented frames only: the frozen pictures' plans run
 * in between and overwrite the plans' own arrays, so the pick keeps copies. */
enum { TREE_PICK_ALL, TREE_PICK_DISTANCE, TREE_PICK_COVERAGE };
typedef struct { int block,from,to,layer;float floor; } TreePickRange; /* block: index, | 1<<30 the context's set; lines [from,to) of its list; floor: the keep a line has at least (the fly-by's sweep) */
typedef struct { bool context;float opacity;double reveal; } TreePickLayer; /* reveal: lines numbered (vertex index / 2) from here on are not drawn yet (the replay) */
typedef struct {
    bool valid;unsigned generation;const Node *nodes;      /* the geometry and the trace it was drawn from */
    TreeFocus f;Camera3D c;Matrix mvp;float width,height,near_w; /* the frame's warp, camera, MVP (its near plane: clip w) */
    float clock_reveal;                                      /* plies past this hidden (tree.clock_limits); 1e9 none */
    int rule;Vector3 eye;float outer,inv_band;               /* TREE_PICK_DISTANCE: tree_max_vs's cut */
    float *cov_log;int cov_w,cov_h,cov_capacity;float band,far_start,far_decay,length,half_w,half_h,px_unit;int skip_bit; /* TREE_PICK_COVERAGE: tree_cov_vs */
    float back[4];                                           /* the lines that run backwards: the frame's backRule (x 0: none faded) */
    int layer_count;TreePickLayer layer[16];
    TreePickRange *ranges;int range_count,range_capacity;
} TreePickFrame;
static TreePickFrame tree_pick_last;
static void tree_pick_begin(TreeFocus f,Camera3D c,Matrix mvp,int width,int height,float near_w){
    TreePickFrame *p=&tree_pick_last;
    p->valid=true;p->generation=tree_geometry_generation;p->nodes=trace.nodes;
    p->f=f;p->c=c;p->mvp=mvp;p->width=(float)width;p->height=(float)height;p->near_w=near_w;p->clock_reveal=1e9f;
    p->rule=TREE_PICK_ALL;p->layer_count=0;p->range_count=0;memset(p->back,0,sizeof(p->back));
}
/* The frame's backwards-line rule (tree_back_rule), for tree_pick_keep. */
static void tree_pick_back(const float rule[4]){memcpy(tree_pick_last.back,rule,sizeof(tree_pick_last.back));}
static int tree_pick_layer(bool context,float opacity,double reveal){
    TreePickFrame *p=&tree_pick_last;if(p->layer_count>=16)return -1;
    p->layer[p->layer_count]=(TreePickLayer){context,opacity,reveal};return p->layer_count++;
}
static void tree_pick_range(int block,int from,int to,int layer,float floor){
    TreePickFrame *p=&tree_pick_last;if(to<=from||layer<0||layer>=p->layer_count)return;
    if(p->range_count>=p->range_capacity){
        int capacity=p->range_capacity?p->range_capacity*2:4096;TreePickRange *grown=realloc(p->ranges,(size_t)capacity*sizeof(*grown));
        if(!grown)return;
        p->ranges=grown;p->range_capacity=capacity;
    }
    p->ranges[p->range_count++]=(TreePickRange){block,from,to,layer,floor};
}
static void tree_pick_distance(Vector3 eye,float outer,float inv_band){
    TreePickFrame *p=&tree_pick_last;
    if(outer<1e29f){p->rule=TREE_PICK_DISTANCE;p->eye=eye;p->outer=outer;p->inv_band=inv_band;}
}
/* After tree_cov_plan: its share map and the rule's knobs (nothing thinned: every submitted line). */
static void tree_pick_coverage(const TreeCoverTuning *k){
    TreePickFrame *p=&tree_pick_last;
    if(isinf(tree_cov_last.level))return;
    int n=tree_cov_w*tree_cov_h;
    if(n>p->cov_capacity){float *grown=realloc(p->cov_log,(size_t)n*sizeof(float));if(!grown)return;p->cov_log=grown;p->cov_capacity=n;}
    memcpy(p->cov_log,tree_cov_log,(size_t)n*sizeof(float));
    p->rule=TREE_PICK_COVERAGE;p->cov_w=tree_cov_w;p->cov_h=tree_cov_h;
    p->band=k->band;p->far_start=tree_cov_last.far_start;p->far_decay=k->far_plies>0?k->far_decay:0;p->length=k->length;
    p->half_w=tree_cov_half[0];p->half_h=tree_cov_half[1];p->px_unit=tree_max_frame.px_unit;
    p->skip_bit=tree_cov_skipping&&tree_cov_presented_depth>=3&&tree_cov_presented_depth<=10?1<<(tree_cov_presented_depth-3):0;
}
static inline void tree_pick_clip(const TreePickFrame *p,float x,float y,float z,float out[4]){
    float ds=tree_depth_scale(p->f),px=(x-p->f.center.x)*p->f.scale.x,py=(y-p->f.center.y)*p->f.scale.y,pz=p->f.front+(z-p->f.front)*ds;
    const Matrix m=p->mvp;
    out[0]=m.m0*px+m.m4*py+m.m8*pz+m.m12;out[1]=m.m1*px+m.m5*py+m.m9*pz+m.m13;out[2]=m.m2*px+m.m6*py+m.m10*pz+m.m14;out[3]=m.m3*px+m.m7*py+m.m11*pz+m.m15;
}
/* The keep (0..1) the frame's shader gave the line of array `kind` whose parent end is vertex vi: its child
 * (vertex vi + 1) at clip coordinates cc through the frame's MVP; floor: its range's. tree_max_vs keeps by
 * the child end's distance; tree_cov_vs by its place in its chunk's rank order against the share map at
 * the child end (the same expression, with the same bytes). */
static float tree_pick_keep(const TreePickFrame *p,int kind,unsigned vi,const TreeVertex *child,const float cc[4],float floor){
    float keep=1;
    if(p->rule==TREE_PICK_DISTANCE){
        float ds=tree_depth_scale(p->f);
        float x=(child->x-p->f.center.x)*p->f.scale.x-p->eye.x,y=(child->y-p->f.center.y)*p->f.scale.y-p->eye.y,z=p->f.front+(child->z-p->f.front)*ds-p->eye.z;
        keep=Clamp((p->outer-sqrtf(x*x+y*y+z*z))*p->inv_band,0,1);
    }else if(p->rule==TREE_PICK_COVERAGE&&tree_cpu_child_detail[kind]){
        const unsigned char *rec=tree_cpu_child_detail[kind]+(size_t)(vi/2)*TREE_DETAIL_BYTES;
        if(kind==1&&p->skip_bit&&(rec[1]&p->skip_bit))keep=0; /* the union's copy of a presented line (tree.max_union_skip) */
        else if(rec[0]!=TREE_DETAIL_ALWAYS){
            float lq=64,lt=0;
            if(cc[3]>1e-6f){ /* the share map, as the shader's bilinear lookup reads it (clamped to its edge) */
                float g=Clamp(cc[0]/cc[3]*.5f+.5f,0,1)*p->cov_w-.5f,h=Clamp(cc[1]/cc[3]*.5f+.5f,0,1)*p->cov_h-.5f;
                int i0=(int)floorf(g),j0=(int)floorf(h);float fx=g-i0,fy=h-j0;int i1=i0+1,j1=j0+1,W=p->cov_w,H=p->cov_h;
                i0=i0<0?0:i0>=W?W-1:i0;i1=i1<0?0:i1>=W?W-1:i1;j0=j0<0?0:j0>=H?H-1:j0;j1=j1<0?0:j1>=H?H-1:j1;
                const float *L=p->cov_log;
                lq=(L[j0*W+i0]*(1-fx)+L[j0*W+i1]*fx)*(1-fy)+(L[j1*W+i0]*(1-fx)+L[j1*W+i1]*fx)*fy;
                if(p->length>0){ /* LENGTH: one ply's step at the child end, plus two of its territory's sides */
                    float pc[4];tree_pick_clip(p,child->x,child->y,child->z-tree_ply_spacing(),pc);float zl=0;
                    if(pc[3]>1e-6f){float dx=(cc[0]/cc[3]-pc[0]/pc[3])*p->half_w,dy=(cc[1]/cc[3]-pc[1]/pc[3])*p->half_h;zl=sqrtf(dx*dx+dy*dy);}
                    lt=p->length*log2f(fmaxf(1,zl+2*exp2f(rec[0]*.125f-32)*p->px_unit/cc[3]));
                }
            }
            float ply=floorf(child->z/tree_ply_spacing()+.5f),s=exp2f(fminf(0,lq+lt-p->far_decay*fmaxf(0,ply-p->far_start)));
            float rank=((float)(rec[2]|rec[3]<<8)+.5f)/65536.f,bw=p->band*s*fminf(1,2*(1-s));
            keep=bw>0?Clamp((s-rank)/bw+.5f,0,1):(rank<s?1.f:0.f);
        }
    }
    keep=fmaxf(keep,floor);
    if(p->back[0]>0&&tree_cpu_vertices[kind]){ /* a line that runs backwards fades (backFade, at its parent end) */
        const TreeVertex *parent=&tree_cpu_vertices[kind][vi];float pc[4];tree_pick_clip(p,parent->x,parent->y,parent->z,pc);
        const Matrix m=p->mvp;const float dz[4]={m.m8,m.m9,m.m10,m.m11};
        keep*=1-tree_back_fade(pc,cc,dz,p->back,p->width*.5f,p->height*.5f);
    }
    return keep;
}
/* The flight's layers and the plan's submitted items, layer by layer (tree_detail_items; plan NULL: none). */
static void tree_pick_plan(const TreeDraw *draws,int draw_count,const TreeDetailPlan *plan){
    for(int i=0;i<draw_count&&i<16;i++)tree_pick_layer(draws[i].context,draws[i].gain>0?draws[i].opacity:0,INFINITY);
    if(plan)for(int i=0;i<draw_count&&i<16;i++)
        for(int j=plan->first[i];j<plan->first[i]+plan->count[i];j++){
            const TreeDetailItem *it=&tree_detail_items[j];
            if(it->edges&&(it->block>>30)==(draws[i].context?1:0))tree_pick_range(it->block,0,it->edges,i,0);
        }
}
/* Whether the record still describes the drawn geometry and trace. */
static bool tree_pick_current(const TreePickFrame *p){return p->valid&&p->generation==tree_geometry_generation&&p->nodes==trace.nodes;}
/* tree_block_draw for detail chunks: the bins the plan submits, neighbouring ranges merged. */
static void tree_detail_draw(const TreeDraw *d,int index,const TreeDetailPlan *plan);
static void tree_chunks_draw(const TreeDraw *d,int index,const TreeDetailPlan *plan,const TreeProgram *line_program,const TreeProgram *point_program);
static void tree_detail_draw(const TreeDraw *d,int index,const TreeDetailPlan *plan){tree_chunks_draw(d,index,plan,&tree_detail_lines,&tree_detail_points);}
/* The submitted items' ranges, drawn through one program pair (detail or MAX_EDGES). */
static void tree_chunks_draw(const TreeDraw *d,int index,const TreeDetailPlan *plan,const TreeProgram *line_program,const TreeProgram *point_program){
    TreeBlockSet *set=&tree_block_sets[d->context];int items=index<16?plan->count[index]:0;
    if(2*items+2>tree_range_capacity){
        int capacity=2*items+2;GLsizei *counts=realloc(tree_range_counts,(size_t)capacity*sizeof(*counts));
        if(counts)tree_range_counts=counts;
        const void **offsets=realloc(tree_range_offsets,(size_t)capacity*sizeof(*offsets));
        if(offsets)tree_range_offsets=offsets;
        if(!counts||!offsets)return;
        tree_range_capacity=capacity;
    }
    GLsizei *line_counts=tree_range_counts,*point_counts=tree_range_counts+items+1;
    const void **line_at=tree_range_offsets,**point_at=tree_range_offsets+items+1;
    int lines=0,points=0;size_t line_end=0,point_end=0;
    for(int i=plan->first[index];i<plan->first[index]+items;i++){
        const TreeDetailItem *it=&tree_detail_items[i];const TreeBlock *b=&set->blocks[it->block&0x3fffffff];
        if(it->edges){
            size_t at=(size_t)b->first*2;
            if(lines&&line_end==at)line_counts[lines-1]+=it->edges*2;
            else{line_at[lines]=(const void*)(at*sizeof(unsigned));line_counts[lines++]=it->edges*2;}
            line_end=at+(size_t)it->edges*2;
        }
        if(it->prunes){
            size_t at=(size_t)b->point_first;
            if(points&&point_end==at)point_counts[points-1]+=it->prunes;
            else{point_at[points]=(const void*)(at*sizeof(unsigned));point_counts[points++]=it->prunes;}
            point_end=at+(size_t)it->prunes;
        }
    }
    for(int pass=0;pass<2;pass++){ /* a portal slice keeps only its share of the ranges, in the same order */
        GLsizei *counts=pass?point_counts:line_counts;const void **at=pass?point_at:line_at;int *count=pass?&points:&lines,kept=0,per=pass?1:2;
        for(int i=0;i<*count;i++){
            long skip,keep;if(!tree_slice_clip(counts[i]/per,&skip,&keep))continue;
            at[kept]=(const void*)((size_t)at[i]+(size_t)skip*per*sizeof(unsigned));counts[kept++]=(GLsizei)(keep*per);
        }
        *count=kept;
    }
    if(lines){
        rlEnableShader(line_program->shader.id);
        rlSetUniform(line_program->gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(line_program->opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->line_ebo);glMultiDrawElements(GL_LINES,line_counts,GL_UNSIGNED_INT,line_at,lines);
    }
    if(points){
        rlEnableShader(point_program->shader.id);
        rlSetUniform(point_program->gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(point_program->opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->point_ebo);glMultiDrawElements(GL_POINTS,point_counts,GL_UNSIGNED_INT,point_at,points);
    }
    rlEnableVertexBufferElement(set->prune_ebo); /* what the vertex array held */
}
/* The thinning rank of edge e, exactly as tree_fast_vs computes it from gl_VertexID>>1, in 1/2^24. */
static unsigned tree_edge_rank24(unsigned e){unsigned h=e*2654435761u;h^=h>>15;h*=2246822519u;h^=h>>13;return h>>8;}
static void tree_blocks_free(TreeBlockSet *set){
    if(set->line_ebo)rlUnloadVertexBuffer(set->line_ebo);
    if(set->point_ebo)rlUnloadVertexBuffer(set->point_ebo);
    free(set->blocks);free(set->lines);free(set->points);free(set->groups);memset(set,0,sizeof(*set));
}
/* Any thread, arrays only: the blocks of one vertex array (TreeBlock). edges
 * edges in iteration ranges first[d]..first[d]+count[d]-1 (first NULL: the
 * ranges follow each other from 0, as in the context array); prunes are the
 * child-vertex indices of the pruned edges, as tree_prune_indices lists them. */
static bool tree_blocks_make(TreeBlockSet *set,const TreeVertex *v,int edges,const unsigned *prunes,int prune_count,
                             const int first_of[65],const int count[65],float spacing){
    memset(set,0,sizeof(*set));
    if(edges<=0)return true;
    unsigned char *pruned=calloc((size_t)edges,1);int *level=malloc((size_t)edges*sizeof(int));
    set->lines=malloc((size_t)edges*2*sizeof(unsigned));set->points=malloc(((size_t)prune_count+1)*sizeof(unsigned));
    int capacity=0,starts[65];
    for(int d=0,at=0;d<65;d++){starts[d]=first_of?first_of[d]:at;at+=count[d];
        if(count[d]>0)capacity+=TREE_LOD_LEVELS+count[d]/TREE_BLOCK_MIN+1;}
    set->blocks=calloc((size_t)capacity+1,sizeof(TreeBlock));
    if(!pruned||!level||!set->lines||!set->points||!set->blocks){free(pruned);free(level);tree_blocks_free(set);return false;}
    for(int i=0;i<prune_count;i++){unsigned e=prunes[i]>>1;if(e<(unsigned)edges)pruned[e]=1;}
    for(int d=1;d<65;d++){
        int f=starts[d],n=count[d];set->iteration_first[d]=set->block_count;
        if(n<=0)continue;
        if(f<0||f+n>edges)break;
        /* Bin every edge by level, then by its place among that level's edges (node
         * order: neighbours in the tree), then by rank: a counting sort. */
        int per_level[TREE_LOD_LEVELS]={0},size[TREE_LOD_LEVELS],base[TREE_LOD_LEVELS],seen[TREE_LOD_LEVELS]={0},blocks=0;
        float per_ply=1/spacing;
        for(int e=f;e<f+n;e++){int p=(int)(v[2*e+1].z*per_ply+.5f);p=p<0?0:p>=TREE_LOD_LEVELS?TREE_LOD_LEVELS-1:p;level[e]=p;per_level[p]++;}
        for(int p=0;p<TREE_LOD_LEVELS;p++){
            int s=(per_level[p]+TREE_BLOCKS_PER_LEVEL-1)/TREE_BLOCKS_PER_LEVEL;size[p]=s<TREE_BLOCK_MIN?TREE_BLOCK_MIN:s;
            base[p]=blocks;blocks+=(per_level[p]+size[p]-1)/size[p];
        }
        if(set->block_count+blocks>capacity)break; /* cannot happen: capacity counts every level's blocks */
        /* Sequential passes only (the vertex array is tens of megabytes): keys,
         * counts and boxes in node order, then the index lists by scattering. */
        int bins=blocks*TREE_BLOCK_BINS,*histogram=calloc((size_t)bins+1,sizeof(int)),*point_histogram=calloc((size_t)bins+1,sizeof(int));
        if(!histogram||!point_histogram){free(histogram);free(point_histogram);break;}
        TreeBlock *block=&set->blocks[set->block_count];
        for(int k=0;k<blocks;k++){block[k].x0=block[k].y0=INFINITY;block[k].x1=block[k].y1=-INFINITY;}
        int pruned_here=0;
        for(int e=f;e<f+n;e++){
            int p=level[e],local=base[p]+seen[p]++/size[p],bin=(int)(tree_edge_rank24((unsigned)e)>>18),key=local*TREE_BLOCK_BINS+bin;
            TreeBlock *b=&block[local];const TreeVertex *a=&v[2*e],*c=&v[2*e+1];
            level[e]=key;histogram[key+1]++;b->level=p;b->edge_at[bin+1]++;
            b->x0=fminf(b->x0,fminf(a->x,c->x));b->x1=fmaxf(b->x1,fmaxf(a->x,c->x));
            b->y0=fminf(b->y0,fminf(a->y,c->y));b->y1=fmaxf(b->y1,fmaxf(a->y,c->y));
            b->alpha=fmaxf(b->alpha,fmaxf(a->a,c->a)/255.f);
            if(pruned[e]){point_histogram[key+1]++;b->point_at[bin+1]++;pruned_here++;}
        }
        for(int k=0;k<bins;k++){histogram[k+1]+=histogram[k];point_histogram[k+1]+=point_histogram[k];}
        for(int k=0;k<blocks;k++){
            block[k].first=set->line_count+histogram[k*TREE_BLOCK_BINS];block[k].point_first=set->point_count+point_histogram[k*TREE_BLOCK_BINS];
            for(int j=0;j<TREE_BLOCK_BINS;j++){block[k].edge_at[j+1]+=block[k].edge_at[j];block[k].point_at[j+1]+=block[k].point_at[j];}
        }
        /* In node order within a bin, as a stable sort would leave them. */
        for(int e=f;e<f+n;e++){
            int key=level[e],at=set->line_count+histogram[key]++;
            set->lines[2*at]=(unsigned)(2*e);set->lines[2*at+1]=(unsigned)(2*e+1);
            if(pruned[e])set->points[set->point_count+point_histogram[key]++]=(unsigned)(2*e+1);
        }
        set->line_count+=n;set->point_count+=pruned_here;
        free(histogram);free(point_histogram);
        set->block_count+=blocks;set->iteration_blocks[d]=blocks;
    }
    free(pruned);free(level);
    return true;
}
/* Detail chunks (tree.detail). Each iteration's edges are cut, level by level, into
 * runs of TREE_CHUNK_EDGES in depth-first order (order[]): a chunk is one compact
 * corner of one level, with its layout box for culling. Inside a chunk the edges are
 * sorted by a keep key so that the edges the detail rule keeps at any distance are a
 * prefix of the chunk: tree_detail_vs keeps an edge while its rank r < pe, pe being
 * its child territory's area s^2 times a per-level factor; with s_max the largest
 * territory in the chunk that is key = r * (s_max/s)^2 < s_max^2 * factor, one
 * threshold for the whole chunk. Keys are bucketed in 64 quarter-octave bins below
 * the chunk's largest key (bin 0 also holds the never-thinned PV edges, key 0), so a
 * frame submits whole bins up to the threshold and the vertex shader makes the exact
 * per-edge decision. Prune points follow their edge's key. Any thread, arrays only. */
#ifndef TREE_CHUNK_EDGES
#define TREE_CHUNK_EDGES 512
#endif
static int tree_chunk_bin(float key,float kmax){
    if(!(key>0))return 0;
    float b=floorf(64+4*log2f(key/kmax));
    return b<0?0:b>63?63:(int)b;
}
static bool tree_chunks_make(TreeBlockSet *set,const TreeVertex *v,unsigned char *code,const int *order,int edges,
                             const unsigned *prunes,int prune_count,const int first_of[65],const int count[65],float spacing){
    memset(set,0,sizeof(*set));set->chunked=true;set->keyed=tree_chunk_rank_keys?2:1;
    if(edges<=0)return true;
    unsigned char *pruned=calloc((size_t)edges,1);int *list=malloc((size_t)edges*sizeof(int));
    float *key=malloc(TREE_CHUNK_EDGES*sizeof(float));unsigned char *bin=malloc(TREE_CHUNK_EDGES);
    const int chunk_lines=TREE_CHUNK_EDGES; /* (MAX_EDGES measured 64-256: less submitted, more plan and GPU time) */
    int sorted[TREE_CHUNK_EDGES],swap[TREE_CHUNK_EDGES]; /* keyed 2: the chunk's lines by keep rank (a radix sort of the 16-bit ranks) */
    set->lines=malloc((size_t)edges*2*sizeof(unsigned));set->points=malloc(((size_t)prune_count+1)*sizeof(unsigned));
    long capacity=0;int starts[65];
    for(int d=0,at=0;d<65;d++){starts[d]=first_of?first_of[d]:at;at+=count[d];
        if(count[d]>0)capacity+=TREE_LOD_LEVELS+count[d]/chunk_lines+1;}
    set->blocks=calloc((size_t)capacity+1,sizeof(TreeBlock));
    if(!pruned||!list||!key||!bin||!set->lines||!set->points||!set->blocks){
        free(pruned);free(list);free(key);free(bin);tree_blocks_free(set);set->chunked=true;set->keyed=tree_chunk_rank_keys?2:1;return false;
    }
    for(int i=0;i<prune_count;i++){unsigned e=prunes[i]>>1;if(e<(unsigned)edges)pruned[e]=1;}
    float per_ply=1/spacing;
    for(int d=1;d<65;d++){
        int f=starts[d],n=count[d];set->iteration_first[d]=set->block_count;
        if(n<=0)continue;
        if(f<0||f+n>edges)break;
        /* The iteration's edges by level, each level in depth-first order. */
        int per_level[TREE_LOD_LEVELS]={0},cursor[TREE_LOD_LEVELS];
        for(int k=f;k<f+n;k++){int e=order[k],p=(int)(v[2*e+1].z*per_ply+.5f);p=p<0?0:p>=TREE_LOD_LEVELS?TREE_LOD_LEVELS-1:p;per_level[p]++;}
        for(int p=0,at=f;p<TREE_LOD_LEVELS;p++){cursor[p]=at;at+=per_level[p];}
        for(int k=f;k<f+n;k++){int e=order[k],p=(int)(v[2*e+1].z*per_ply+.5f);p=p<0?0:p>=TREE_LOD_LEVELS?TREE_LOD_LEVELS-1:p;list[cursor[p]++]=e;}
        for(int p=0,at=f;p<TREE_LOD_LEVELS;at+=per_level[p],p++)for(int c0=at;c0<at+per_level[p];c0+=chunk_lines){
            if(set->block_count>=capacity)break; /* cannot happen: capacity counts every level's chunks */
            if(!(set->block_count&7))tree_build_pace();
            int m=at+per_level[p]-c0;if(m>chunk_lines)m=chunk_lines;
            const int *chunk=list+c0;
            TreeBlock *b=&set->blocks[set->block_count++];
            memset(b,0,sizeof(*b));b->level=p;b->x0=b->y0=b->z0=INFINITY;b->x1=b->y1=b->z1=-INFINITY;
            int cmax=-1;
            for(int k=0;k<m;k++){int c=code[(2*chunk[k]+1)*TREE_DETAIL_BYTES];if(c!=TREE_DETAIL_ALWAYS&&c>cmax)cmax=c;}
            if(cmax<0)cmax=254;
            float kmax=0;
            for(int k=0;k<m;k++){
                const unsigned char *rec=code+(size_t)(2*chunk[k]+1)*TREE_DETAIL_BYTES;int e=chunk[k],c=rec[0];
                float r=((float)(rec[2]|rec[3]<<8)+.5f)*(1.0f/65536.0f); /* the rank tree_detail_vs reads */
                key[k]=c==TREE_DETAIL_ALWAYS?0:r*exp2f((cmax-c)*.25f); /* (keyed 2: replaced below) */
                if(key[k]>kmax)kmax=key[k];
                const TreeVertex *a=&v[2*e],*q=&v[2*e+1];
                b->x0=fminf(b->x0,fminf(a->x,q->x));b->x1=fmaxf(b->x1,fmaxf(a->x,q->x));
                b->y0=fminf(b->y0,fminf(a->y,q->y));b->y1=fmaxf(b->y1,fmaxf(a->y,q->y));
                b->z0=fminf(b->z0,fminf(a->z,q->z));b->z1=fmaxf(b->z1,fmaxf(a->z,q->z));
                b->alpha=fmaxf(b->alpha,fmaxf(a->a,q->a)/255.f);
            }
            if(!(kmax>0))kmax=1;
            if(set->keyed==2){
                /* MAX_EDGES: each line's keep value becomes its place among the chunk's lines in rank order
                 * (principal-variation lines first), (place + 1/2) / lines: "value < s" then keeps exactly
                 * the share s of every chunk, an evenly spread subset as the rank's (tree_cov_vs). Written
                 * into both vertices' detail bytes, where the shaders read the rank. */
                for(int k=0;k<m;k++)sorted[k]=k;
                for(int pass=0;pass<2;pass++){
                    int counts[257]={0};
                    for(int k=0;k<m;k++){const unsigned char *rec=code+(size_t)(2*chunk[sorted[k]]+1)*TREE_DETAIL_BYTES;
                        unsigned r=rec[0]==TREE_DETAIL_ALWAYS?0:(unsigned)(rec[2]|rec[3]<<8);counts[((r>>(8*pass))&255)+1]++;}
                    for(int j=0;j<256;j++)counts[j+1]+=counts[j];
                    for(int k=0;k<m;k++){const unsigned char *rec=code+(size_t)(2*chunk[sorted[k]]+1)*TREE_DETAIL_BYTES;
                        unsigned r=rec[0]==TREE_DETAIL_ALWAYS?0:(unsigned)(rec[2]|rec[3]<<8);swap[counts[(r>>(8*pass))&255]++]=sorted[k];}
                    memcpy(sorted,swap,(size_t)m*sizeof(int));
                }
                kmax=0;
                for(int i=0;i<m;i++){
                    int k=sorted[i];float qv=((float)i+.5f)/(float)m;unsigned q16=(unsigned)fminf(65535.f,qv*65536.f);
                    for(int end=0;end<2;end++){unsigned char *rec=code+(size_t)(2*chunk[k]+end)*TREE_DETAIL_BYTES;rec[2]=(unsigned char)(q16&255);rec[3]=(unsigned char)(q16>>8);}
                    key[k]=code[(size_t)(2*chunk[k]+1)*TREE_DETAIL_BYTES]==TREE_DETAIL_ALWAYS?0:qv;if(key[k]>kmax)kmax=key[k];
                }
                if(!(kmax>0))kmax=1;
            }else for(int k=0;k<m;k++)sorted[k]=k;
            int pruned_here=0;
            for(int k=0;k<m;k++){
                bin[k]=(unsigned char)tree_chunk_bin(key[k],kmax);b->edge_at[bin[k]+1]++;
                if(pruned[chunk[k]]){b->point_at[bin[k]+1]++;pruned_here++;}
            }
            for(int j=0;j<TREE_BLOCK_BINS;j++){b->edge_at[j+1]+=b->edge_at[j];b->point_at[j+1]+=b->point_at[j];}
            b->first=set->line_count;b->point_first=set->point_count;
            int fill[TREE_BLOCK_BINS],point_fill[TREE_BLOCK_BINS];
            for(int j=0;j<TREE_BLOCK_BINS;j++){fill[j]=b->edge_at[j];point_fill[j]=b->point_at[j];}
            for(int i=0;i<m;i++){ /* in depth-first order within a bin (keyed 2: in rank order) */
                int k=sorted[i],e=chunk[k],at2=b->first+fill[bin[k]]++;
                set->lines[2*at2]=(unsigned)(2*e);set->lines[2*at2+1]=(unsigned)(2*e+1);
                if(pruned[e])set->points[b->point_first+point_fill[bin[k]]++]=(unsigned)(2*e+1);
            }
            b->reps=m<TREE_BLOCK_REPS?m:TREE_BLOCK_REPS;
            for(int r=0;r<b->reps;r++){
                unsigned first=set->lines[2*((size_t)b->first+r)];const TreeVertex *pa=&v[first],*ch=&v[first+1];
                b->rep[r][0]=pa->x;b->rep[r][1]=pa->y;b->rep[r][2]=pa->z;b->rep[r][3]=ch->x;b->rep[r][4]=ch->y;b->rep[r][5]=ch->z;
                b->rep_code[r]=code[(size_t)(first+1)*TREE_DETAIL_BYTES];b->rep_mask[r]=code[(size_t)(first+1)*TREE_DETAIL_BYTES+1];
            }
            set->line_count+=m;set->point_count+=pruned_here;
            b->lkmax=log2f(kmax);b->lsmax2=cmax*.25f-64;
            const TreeVertex *sa=&v[2*chunk[m/2]],*sb=&v[2*chunk[m/2]+1];
            b->sample[0]=sa->x;b->sample[1]=sa->y;b->sample[2]=sb->x;b->sample[3]=sb->y;
        }
        set->iteration_blocks[d]=set->block_count-set->iteration_first[d];
    }
    free(pruned);free(list);free(key);free(bin);
    /* Groups: runs of chunks of one iteration and level. */
    set->groups=calloc((size_t)set->block_count/TREE_GROUP_CHUNKS+(size_t)65*TREE_LOD_LEVELS+1,sizeof(TreeChunkGroup));
    if(!set->groups)return false;
    for(int d=1;d<65;d++){
        set->iteration_group_first[d]=set->group_count;
        int first=set->iteration_first[d],last=first+set->iteration_blocks[d];
        for(int j=first;j<last;){
            TreeChunkGroup *g=&set->groups[set->group_count++];const TreeBlock *b=&set->blocks[j];
            *g=(TreeChunkGroup){j,0,b->level,b->x0,b->y0,b->x1,b->y1,b->alpha,-INFINITY,false,b->z0,b->z1,0};
            while(j<last&&g->count<TREE_GROUP_CHUNKS&&set->blocks[j].level==g->level){
                b=&set->blocks[j++];g->count++;g->edges+=b->edge_at[TREE_BLOCK_BINS];
                g->x0=fminf(g->x0,b->x0);g->y0=fminf(g->y0,b->y0);g->x1=fmaxf(g->x1,b->x1);g->y1=fmaxf(g->y1,b->y1);g->alpha=fmaxf(g->alpha,b->alpha);
                g->z0=fminf(g->z0,b->z0);g->z1=fmaxf(g->z1,b->z1);
                g->umax=fmaxf(g->umax,b->lsmax2-b->lkmax);g->always|=b->edge_at[1]>0||b->point_at[1]>0;
            }
        }
        set->iteration_groups[d]=set->group_count-set->iteration_group_first[d];
    }
    return true;
}
/* The edge program; compiled once and kept for the next live upload. */
static bool tree_line_shader_ready(void){
    if(tree_line_shader.id)return true;
    Shader shader=LoadShaderFromMemory(tree_line_vs,tree_line_fs);
    if(!shader.id||shader.id==rlGetShaderIdDefault())return false;
    tree_line_shader=shader;
    tree_mvp_loc=GetShaderLocation(tree_line_shader,"mvp");tree_center_loc=GetShaderLocation(tree_line_shader,"focusCenter");
    tree_scale_loc=GetShaderLocation(tree_line_shader,"focusScale");tree_front_loc=GetShaderLocation(tree_line_shader,"front");
    tree_gain_loc=GetShaderLocation(tree_line_shader,"detailGain");tree_replay_loc=GetShaderLocation(tree_line_shader,"replayDepth");
    tree_fog_loc=GetShaderLocation(tree_line_shader,"fogDistance");
    tree_spacing_loc=GetShaderLocation(tree_line_shader,"plySpacing");tree_opacity_loc=GetShaderLocation(tree_line_shader,"layerOpacity");
    tree_depth_scale_loc=GetShaderLocation(tree_line_shader,"depthScale");
    tree_point_pass_loc=GetShaderLocation(tree_line_shader,"pointPass");
    return true;
}
/* A build's vertex arrays and edge-block index lists on their way into GPU
 * buffers of their own, a part at a time; the geometry being drawn is
 * untouched until tree_upload_install. Parts 0-3 belong to the edges' vertex
 * array, 4-7 to the retained context's: the vertices, the prune points (the
 * array's own element buffer), the block lines and the block points. */
#define TREE_UPLOAD_PARTS 10 /* 8 and 9: the detail codes of the edges' and the context's vertices */
static bool tree_part_element(int part){return part<8&&part%4!=0;}
typedef struct {
    TreeBuild *build;
    unsigned vao,context_vao;
    unsigned buffer[TREE_UPLOAD_PARTS];
    size_t capacity[TREE_UPLOAD_PARTS],done[TREE_UPLOAD_PARTS];
    bool created;
} TreeUpload;
/* GPU buffers are kept for reuse instead of deleted: creating one at full
 * size costs the Pi 5 about 0.8 ms per MB in a single call (the driver
 * allocates and maps every page at once), writing into a kept one only the
 * copy. Capacity is rounded up so a somewhat larger tree still fits; a kept
 * buffer is reused only 0.1 s (7 frames) after the GPU last drew it, so that
 * writing it never waits for a frame still in flight. */
#define TREE_POOL 24
typedef struct { unsigned id; size_t capacity; double freed; bool element; int part; } TreeBuffer; /* part: the upload part it was made or last used for */
static TreeBuffer tree_pool[TREE_POOL];static int tree_pool_count;
static size_t tree_drawn_capacity[TREE_UPLOAD_PARTS]; /* of the drawn geometry's buffers, by upload part */
static unsigned tree_buffer_take(size_t bytes,bool element,size_t *capacity,int part){
    int best=-1;double now=GetTime();
    /* A kept buffer of the same part first (made ahead in pairs, one for the drawn and one
     * for the incoming geometry), so small parts do not take the large ones; then any. */
    for(int pass=0;pass<2&&best<0;pass++)for(int i=0;i<tree_pool_count;i++){
        const TreeBuffer *b=&tree_pool[i];
        if((pass||b->part==part)&&b->element==element&&b->capacity>=bytes&&now-b->freed>.1&&(best<0||b->capacity<tree_pool[best].capacity))best=i;
    }
    if(best>=0){
        unsigned id=tree_pool[best].id;*capacity=tree_pool[best].capacity;tree_pool[best]=tree_pool[--tree_pool_count];
        if(element)rlEnableVertexBufferElement(id);else rlEnableVertexBuffer(id); /* bound into the vertex array being made */
        return id;
    }
    const size_t mb=1u<<20;*capacity=(bytes+bytes/4+mb-1)/mb*mb;
    double started=GetTime();
    unsigned id=element?rlLoadVertexBufferElement(NULL,(int)*capacity,false):rlLoadVertexBuffer(NULL,(int)*capacity,false);
    /* Worth knowing: on the Pi 5 this stalls the frame ~0.8 ms per MB (see tree.pool_warm_k). */
    printf("Tree: no kept buffer fits %.1f MB (upload part %d); made one of %u MB in %.1f ms\n",bytes/1048576.0,part,(unsigned)(*capacity/mb),(GetTime()-started)*1000);fflush(stdout);
    return id;
}
static void tree_buffer_give(unsigned id,size_t capacity,bool element,int part);
/* Live game, at start-up (inside "Loading"): the pool's buffers made once at
 * sizes a deep turn needs, for the drawn and the incoming geometry, so no
 * frame of the show ever waits for a buffer to be made. Depth 9-10 measured
 * about 18-23 MB of edges and 10-14 MB of retained context; the block line
 * lists are a quarter of their vertices, the prune and block point lists a
 * few MB at most. */
static void tree_pool_warm(void){
    const size_t mb=1u<<20;
    size_t sizes[]={32*mb,32*mb,16*mb,16*mb,                 /* vertices: edges and context, twice */
                    8*mb,8*mb,4*mb,4*mb,                     /* their detail codes and ranks (four bytes a vertex) */
                    8*mb,8*mb,8*mb,8*mb,                     /* block lines */
                    4*mb,4*mb,4*mb,4*mb,4*mb,4*mb,4*mb,4*mb};/* prune points and block points */
    /* tree.pool_warm_k: make them for a geometry of this many thousand edges instead (the
     * deepest turn's union; the retained context is taken as 0.8 of it, prune points as
     * 0.7), so that later depths and turns reuse them and no frame waits for a buffer
     * to be made (each costs ~0.8 ms per MB, in one frame). 0 = the sizes above (original). */
    float warm=lab_quality("tree.pool_warm_k",0)*1000;
    if(warm>0){
        double e=warm,c=warm*.8;
        size_t made[]={(size_t)(e*32),(size_t)(e*32),(size_t)(c*32),(size_t)(c*32),
                       (size_t)(e*2*TREE_DETAIL_BYTES),(size_t)(e*2*TREE_DETAIL_BYTES),(size_t)(c*2*TREE_DETAIL_BYTES),(size_t)(c*2*TREE_DETAIL_BYTES),
                       (size_t)(e*8),(size_t)(e*8),(size_t)(c*8),(size_t)(c*8),
                       (size_t)(e*.7*4),(size_t)(e*.7*4),(size_t)(e*.7*4),(size_t)(e*.7*4),(size_t)(c*.7*4),(size_t)(c*.7*4),(size_t)(c*.7*4),(size_t)(c*.7*4)};
        for(int i=0;i<(int)(sizeof(sizes)/sizeof(sizes[0]));i++)sizes[i]=(made[i]+mb-1)/mb*mb;
    }
    /* The upload part each is for (TREE_UPLOAD_PARTS): vertices 0/4, detail 8/9, block lines 2/6, prune and block points 1,3/5,7. */
    const int parts[]={0,0,4,4,8,8,9,9,2,2,6,6,1,1,3,3,5,5,7,7};
    double started=GetTime();size_t total=0;unsigned vao=rlLoadVertexArray();rlEnableVertexArray(vao); /* element buffers bind into a vertex array */
    for(int i=0;i<(int)(sizeof(sizes)/sizeof(sizes[0]))&&tree_pool_count<TREE_POOL;i++){
        bool element=i>=8;unsigned id=element?rlLoadVertexBufferElement(NULL,(int)sizes[i],false):rlLoadVertexBuffer(NULL,(int)sizes[i],false);
        if(id){tree_pool[tree_pool_count++]=(TreeBuffer){id,sizes[i],started-1,element,warm>0?parts[i]:-1};total+=sizes[i];}
    }
    rlDisableVertexArray();rlDisableVertexBuffer();rlUnloadVertexArray(vao);
    printf("Tree: %d GPU buffers (%u MB) made ahead in %.1f ms\n",tree_pool_count,(unsigned)(total/mb),(GetTime()-started)*1000);fflush(stdout);
}
/* tree.pool_mb: the most the kept buffers may hold together, in MB (0, the original:
 * only TREE_POOL buffers). Each deeper live depth is larger than the last, so without
 * it outgrown buffers pile up to TREE_POOL of them; with it the smallest kept ones are
 * deleted first, and a buffer larger than the whole bound is not kept at all. */
static void tree_buffer_give(unsigned id,size_t capacity,bool element,int part){
    if(!id)return;
    if(!capacity){rlUnloadVertexBuffer(id);return;}
    size_t bound=(size_t)fmaxf(0,lab_quality("tree.pool_mb",0))*((size_t)1<<20),kept=0;
    for(int i=0;i<tree_pool_count;i++)kept+=tree_pool[i].capacity;
    if(bound&&capacity>bound){rlUnloadVertexBuffer(id);return;}
    while(bound&&tree_pool_count&&kept+capacity>bound){
        int smallest=0;for(int i=1;i<tree_pool_count;i++)if(tree_pool[i].capacity<tree_pool[smallest].capacity)smallest=i;
        kept-=tree_pool[smallest].capacity;rlUnloadVertexBuffer(tree_pool[smallest].id);tree_pool[smallest]=tree_pool[--tree_pool_count];
    }
    if(tree_pool_count==TREE_POOL){ /* keep the larger ones */
        int smallest=0;for(int i=1;i<TREE_POOL;i++)if(tree_pool[i].capacity<tree_pool[smallest].capacity)smallest=i;
        if(tree_pool[smallest].capacity>=capacity){rlUnloadVertexBuffer(id);return;}
        rlUnloadVertexBuffer(tree_pool[smallest].id);tree_pool[smallest]=tree_pool[--tree_pool_count];
    }
    tree_pool[tree_pool_count++]=(TreeBuffer){id,capacity,GetTime(),element,part};
}
static size_t tree_upload_bytes(const TreeBuild *b,int part){
    if(part==8)return b->detail?b->vertex_count*TREE_DETAIL_BYTES:0;
    if(part==9)return b->context_detail?b->context_vertex_count*TREE_DETAIL_BYTES:0;
    const TreeBlockSet *set=&b->blocks[part/4];
    switch(part){
    case 0:return b->vertex_count?(b->vertex_count+1)*sizeof(TreeVertex):0; /* + the vertex TREE_NEXT_ATTRIB reads past the last */
    case 1:return (size_t)b->prune_count*sizeof(unsigned);
    case 4:return b->context_vertex_count?(b->context_vertex_count+1)*sizeof(TreeVertex):0;
    case 5:return (size_t)b->context_prune_count*sizeof(unsigned);
    case 2:case 6:return set->lines?(size_t)set->line_count*2*sizeof(unsigned):0;
    default:return set->points?(size_t)set->point_count*sizeof(unsigned):0;
    }
}
static const unsigned char *tree_upload_data(const TreeBuild *b,int part){
    if(part==8)return b->detail;
    if(part==9)return b->context_detail;
    const TreeBlockSet *set=&b->blocks[part/4];
    switch(part){
    case 0:return (const unsigned char*)b->vertices;
    case 1:return (const unsigned char*)b->prunes;
    case 4:return (const unsigned char*)b->context_vertices;
    case 5:return (const unsigned char*)b->context_prunes;
    case 2:case 6:return (const unsigned char*)set->lines;
    default:return (const unsigned char*)set->points;
    }
}
/* Render thread: one vertex array (parts first..first+3) with storage only;
 * the data follows in parts. Element buffers bind into the bound vertex array
 * as they are made, so the prune buffer is bound again last: drawing expects
 * the array to hold it (tree_block_draw binds the block lists and restores it). */
static unsigned tree_upload_array(TreeUpload *u,int first){
    const TreeBuild *b=u->build;
    int pos=GetShaderLocationAttrib(tree_line_shader,"vertexPosition"),color=GetShaderLocationAttrib(tree_line_shader,"vertexColor");
    unsigned vao=rlLoadVertexArray();rlEnableVertexArray(vao);
    u->buffer[first]=tree_buffer_take(tree_upload_bytes(b,first),false,&u->capacity[first],first);
    rlSetVertexAttribute((unsigned)pos,3,RL_FLOAT,false,sizeof(TreeVertex),0);rlEnableVertexAttribute((unsigned)pos);
    rlSetVertexAttribute((unsigned)color,4,RL_UNSIGNED_BYTE,true,sizeof(TreeVertex),12);rlEnableVertexAttribute((unsigned)color);
    /* The next vertex's position: for a line's parent end, its child end (tree_cov_vs decides a line by its child end at both ends). */
    rlSetVertexAttribute(TREE_NEXT_ATTRIB,3,RL_FLOAT,false,sizeof(TreeVertex),sizeof(TreeVertex));rlEnableVertexAttribute(TREE_NEXT_ATTRIB);
    /* The detail codes and ranks (tree_detail_vs), four bytes a vertex in a buffer of their own. */
    int detail=8+first/4;size_t detail_bytes=tree_upload_bytes(b,detail);
    if(detail_bytes){
        u->buffer[detail]=tree_buffer_take(detail_bytes,false,&u->capacity[detail],detail);
        rlSetVertexAttribute(TREE_DETAIL_ATTRIB,4,RL_UNSIGNED_BYTE,false,TREE_DETAIL_BYTES,0);rlEnableVertexAttribute(TREE_DETAIL_ATTRIB);
    }
    for(int part=first+1;part<first+4;part++){
        size_t bytes=tree_upload_bytes(b,part);
        if(bytes)u->buffer[part]=tree_buffer_take(bytes,true,&u->capacity[part],part);
    }
    rlEnableVertexBufferElement(u->buffer[first+1]);
    rlDisableVertexArray();rlDisableVertexBuffer();
    return vao;
}
/* Upload timing for the log (LAB_UPLOAD_LOG=1: every step; otherwise steps over 8 ms). */
static double tree_upload_clock(void){return GetTime();}
static bool tree_upload_verbose(void){static int on=-1;if(on<0){const char *e=getenv("LAB_UPLOAD_LOG");on=e&&*e&&*e!='0';}return on;}
static bool tree_upload_step_inner(TreeUpload *u,size_t budget);
/* tree.upload_ms (0, the original: none): a partial step (a frame's share) also stops
 * once this many milliseconds have gone, copying in 256 KB slices, so a copy that is
 * slow while the loader lays out a depth costs more frames, never a refresh. */
static double tree_upload_deadline;
/* Sends up to budget bytes (SIZE_MAX: all of it); true once everything is on the GPU. */
static bool tree_upload_step(TreeUpload *u,size_t budget){
    double started=tree_upload_clock();size_t before=0;for(int i=0;i<TREE_UPLOAD_PARTS;i++)before+=u->done[i];
    float limit_ms=budget==SIZE_MAX?0:lab_quality("tree.upload_ms",0);
    tree_upload_deadline=limit_ms>0?started+limit_ms*1e-3:0;
    bool created=u->created,done=tree_upload_step_inner(u,budget);
    double ms=(tree_upload_clock()-started)*1000;size_t after=0;for(int i=0;i<TREE_UPLOAD_PARTS;i++)after+=u->done[i];
    if(ms>8||tree_upload_verbose()){printf("Tree upload: %s%.2f MB in %.2f ms%s\n",created?"":"buffers created, ",(after-before)/1048576.0,ms,done?" (complete)":"");fflush(stdout);}
    return done;
}
static bool tree_upload_step_inner(TreeUpload *u,size_t budget){
    TreeBuild *b=u->build;if(!b)return false;
    if(!u->created){
        if(!tree_line_shader_ready())return false;
        u->vao=tree_upload_array(u,0);
        if(b->live&&b->context_count)u->context_vao=tree_upload_array(u,4);
        u->created=true;
    }
    for(int part=0;part<TREE_UPLOAD_PARTS;part++){
        size_t size=tree_upload_bytes(b,part);const unsigned char *data=tree_upload_data(b,part);
        unsigned buffer=u->buffer[part],array=part<4||part==8?u->vao:u->context_vao;
        if(!buffer||!data){u->done[part]=size;continue;}
        while(u->done[part]<size){
            if(!budget)return false;
            if(tree_upload_deadline>0&&tree_upload_clock()>=tree_upload_deadline)return false; /* tree.upload_ms */
            size_t chunk=size-u->done[part];if(chunk>budget)chunk=budget;
            if(tree_upload_deadline>0&&chunk>(256u<<10))chunk=256u<<10;
            if(tree_part_element(part)){ /* an element buffer is part of its vertex array's state: bind that, not whatever is bound */
                rlEnableVertexArray(array);rlUpdateVertexBufferElements(buffer,data+u->done[part],(int)chunk,(int)u->done[part]);
                if(part%4!=1)rlEnableVertexBufferElement(u->buffer[(part&~3)+1]); /* the array keeps its prune points */
                rlDisableVertexArray();
            }else{rlUpdateVertexBuffer(buffer,data+u->done[part],(int)chunk,(int)u->done[part]);rlDisableVertexBuffer();}
            u->done[part]+=chunk;budget-=chunk;
        }
    }
    return true;
}
static size_t tree_upload_total(const TreeUpload *u){
    size_t total=0;for(int part=0;part<TREE_UPLOAD_PARTS&&u->build;part++)total+=tree_upload_bytes(u->build,part);
    return total;
}
static void tree_upload_discard(TreeUpload *u){
    if(u->vao)rlUnloadVertexArray(u->vao);if(u->context_vao)rlUnloadVertexArray(u->context_vao);
    for(int part=0;part<TREE_UPLOAD_PARTS;part++){
        tree_buffer_give(u->buffer[part],u->capacity[part],tree_part_element(part),part);
        /* Never drawn (the upload was superseded before install): no frame in flight reads
         * it, so it is reusable at once, e.g. by the upload that replaces this one. */
        for(int i=0;i<tree_pool_count;i++)if(u->buffer[part]&&tree_pool[i].id==u->buffer[part])tree_pool[i].freed=-INFINITY;
    }
    tree_build_free(u->build);*u=(TreeUpload){0};
}
/* The finished buffers become the drawn ones; the build's arrays are freed. */
static void tree_upload_adopt(TreeUpload *u){
    TreeBuild *b=u->build;
    tree_vao=u->vao;tree_vbo=u->buffer[0];tree_prune_ebo=u->buffer[1];
    tree_context_vao=u->context_vao;tree_context_vbo=u->buffer[4];tree_context_prune_ebo=u->buffer[5];
    tree_detail_vbo[0]=u->buffer[8];tree_detail_vbo[1]=u->buffer[9];
    memcpy(tree_drawn_capacity,u->capacity,sizeof(tree_drawn_capacity));
    /* MAX_EDGES counts the lines of chunks partly in view one by one: it keeps the vertex arrays and
     * the chunks' line lists on the CPU (freed with the geometry, tree_free). */
    bool keep_cpu=b->blocks_made[0]&&b->blocks[0].chunked; /* any build with detail chunks: tree.detail may become 2 later */
    if(keep_cpu){tree_cpu_vertices[0]=b->vertices;tree_cpu_vertices[1]=b->context_vertices;b->vertices=b->context_vertices=NULL;}
    for(int k=0;k<2&&keep_cpu;k++){ /* the child ends' keep bytes, for the picks (tree_pick_keep) */
        const unsigned char *all=k?b->context_detail:b->detail;size_t edges=(k?b->context_vertex_count:b->vertex_count)/2;
        free(tree_cpu_child_detail[k]);tree_cpu_child_detail[k]=all&&edges?malloc(edges*TREE_DETAIL_BYTES):NULL;
        if(tree_cpu_child_detail[k])for(size_t e=0;e<edges;e++)memcpy(tree_cpu_child_detail[k]+e*TREE_DETAIL_BYTES,all+(2*e+1)*TREE_DETAIL_BYTES,TREE_DETAIL_BYTES);
    }
    for(int k=0;k<2;k++){ /* the edge blocks: made with the build, their lists now in GPU buffers */
        TreeBlockSet *set=&tree_block_sets[k],*made=&b->blocks[k];
        if(!keep_cpu||!made->chunked){free(made->lines);made->lines=NULL;}
        free(made->points);made->points=NULL;
        *set=*made;memset(made,0,sizeof(*made));
        set->vao=k?tree_context_vao:tree_vao;set->prune_ebo=k?tree_context_prune_ebo:tree_prune_ebo;
        set->line_ebo=u->buffer[4*k+2];set->point_ebo=u->buffer[4*k+3];
        set->ready=b->blocks_made[k]&&set->vao&&(!set->line_count||set->line_ebo)&&(!set->point_count||set->point_ebo);
    }
    tree_uploaded=tree_vao&&tree_vbo;
    printf("Ordered tree: %d real edges across recorded iterations; final %d; %d + %d %s in %.1f ms (layout and vertices %.1f ms).\n",tree_edge_count,tree_iteration_edges[trace.deepest],
        tree_block_sets[0].block_count,tree_block_sets[1].block_count,tree_block_sets[0].chunked?"detail chunks":"edge blocks",b->blocks_ms,b->layout_ms);
    tree_build_free(b);*u=(TreeUpload){0};
}
static void tree_free(void);
/* Render thread, between frames: a completely uploaded build replaces the
 * drawn geometry. The caller has already put the build's trace in trace. */
static void tree_upload_install(TreeUpload *u){
    double a=tree_upload_clock();tree_free();double b=tree_upload_clock();tree_install_layout(u->build);tree_upload_adopt(u);double c=tree_upload_clock();
    if((c-a)*1000>8||tree_upload_verbose()){printf("Tree install: %.2f ms (old geometry freed in %.2f ms)\n",(c-a)*1000,(b-a)*1000);fflush(stdout);}
}
/* The recorded show and --validate: lay out and upload at once, as before. */
static bool tree_upload(void){
    if(tree_uploaded)return true;
    if(!tree_geometry_ready&&!tree_layout())return false;
    if(!tree_built)return false;
    TreeUpload u={.build=tree_built};tree_built=NULL;
    if(!tree_upload_step(&u,SIZE_MAX)){tree_upload_discard(&u);return false;}
    tree_upload_adopt(&u);return tree_uploaded;
}
static void tree_free(void){
    tree_geometry_generation++; /* caches of the drawn geometry (tree_detail_search) start again */
    for(int k=0;k<2;k++){ /* the block lists' buffers go back to the pool with the rest */
        TreeBlockSet *set=&tree_block_sets[k];
        tree_buffer_give(set->line_ebo,tree_drawn_capacity[4*k+2],true,4*k+2);tree_buffer_give(set->point_ebo,tree_drawn_capacity[4*k+3],true,4*k+3);
        set->line_ebo=set->point_ebo=0;tree_blocks_free(set);
    }
    if(tree_vao)rlUnloadVertexArray(tree_vao);if(tree_context_vao)rlUnloadVertexArray(tree_context_vao);
    tree_buffer_give(tree_vbo,tree_drawn_capacity[0],false,0);tree_buffer_give(tree_prune_ebo,tree_drawn_capacity[1],true,1);
    tree_buffer_give(tree_context_vbo,tree_drawn_capacity[4],false,4);tree_buffer_give(tree_context_prune_ebo,tree_drawn_capacity[5],true,5);
    tree_buffer_give(tree_detail_vbo[0],tree_drawn_capacity[8],false,8);tree_buffer_give(tree_detail_vbo[1],tree_drawn_capacity[9],false,9);
    tree_detail_vbo[0]=tree_detail_vbo[1]=0;
    free(tree_cpu_vertices[0]);free(tree_cpu_vertices[1]);tree_cpu_vertices[0]=tree_cpu_vertices[1]=NULL;
    free(tree_cpu_child_detail[0]);free(tree_cpu_child_detail[1]);tree_cpu_child_detail[0]=tree_cpu_child_detail[1]=NULL;
    tree_pick_last.valid=false; /* its ranges index the geometry freed here */
    free(tree_edge_node[0]);free(tree_edge_node[1]);tree_edge_node[0]=tree_edge_node[1]=NULL; /* inspect lane */
    memset(tree_drawn_capacity,0,sizeof(tree_drawn_capacity));
    tree_prune_ebo=tree_context_prune_ebo=0;
    memset(tree_prune_ranges,0,sizeof(tree_prune_ranges));memset(tree_context_prune_ranges,0,sizeof(tree_context_prune_ranges));
    tree_vao=tree_vbo=0;
    tree_context_vao=tree_context_vbo=0;tree_context_count=0;
    free(tree_positions);free(tree_territory);free(tree_selected);free(tree_principal);
    free(tree_context_selected);tree_context_selected=NULL;
    free(tree_context_parent);tree_context_parent=NULL;
    free(tree_lod_sample);tree_lod_sample=NULL;memset(tree_lod_bucket,0,sizeof(tree_lod_bucket));
    tree_build_free(tree_built);tree_built=NULL;
    tree_positions=NULL;tree_territory=NULL;tree_selected=tree_principal=NULL;tree_geometry_ready=tree_uploaded=false;tree_pv_count=tree_edge_count=0;
    memset(tree_iteration_first,0,sizeof(tree_iteration_first));memset(tree_iteration_edges,0,sizeof(tree_iteration_edges));
    memset(tree_context_edges,0,sizeof(tree_context_edges));
    memset(tree_iteration_pv,0,sizeof(tree_iteration_pv));memset(tree_iteration_pv_count,0,sizeof(tree_iteration_pv_count));
}
static TreeTuning tree_tuning(bool full_snapshot){
    TreeTuning q;
    float budget=lab_quality("tree.fragment_budget",0);
    /* The frozen CRT-screen still is one frame per turn: it keeps every edge. */
    q.budget=full_snapshot?0:budget;
    /* On the Pi 5 an edge or point that reaches the screen costs about as
     * much as 90 fragments (roughly 0.5 ms per million fragments, 4.4 ms per
     * 100,000 primitives). 0, the original, budgets pixels only. */
    q.primitive=fmaxf(0,lab_quality("tree.lod_primitive_cost",0));
    /* tree.lod_primitive_onset: 0 (original) charges every frame; otherwise the
     * charge, and the budget tree.lod_primitive_budget that goes with it, phase
     * in between onset and onset+1 budgets of pixel cost (see tree_lod_plan). */
    q.onset=fmaxf(0,lab_quality("tree.lod_primitive_onset",0));
    q.charged_budget=fmaxf(0,lab_quality("tree.lod_primitive_budget",0));
    q.slack=Clamp(lab_quality("tree.lod_slack",.15f),0,1);
    q.share=Clamp(lab_quality("tree.lod_share",.6f),.05f,1);
    q.boost=fmaxf(1,lab_quality("tree.lod_boost",3));
    q.near_plies=(int)lab_quality("tree.lod_near_plies",2);
    q.alpha_floor=fmaxf(0,lab_quality("tree.alpha_floor",0));
    q.point_far=Clamp(lab_quality("tree.point_far_px",TREE_POINT_PX),.5f,TREE_POINT_PX);
    q.edge_px=Clamp(lab_quality("tree.edge_px",1),1,8);
    q.layer_scale=(int)Clamp(lab_quality("tree.layer_scale",1),1,4);
    q.layer_filter=lab_quality("tree.layer_smooth",0)>0;
    q.log=lab_quality("tree.lod_log",0)>0;
    /* Draw only the blocks of edges that can be on screen, and of those only
     * the part the thinning keeps (see TreeBlock). 0, the original, draws every
     * layer whole and lets the vertex shader drop what is not drawn. */
    q.blocks=lab_quality("tree.blocks",0)>0;
    /* The view-dependent level of detail and its sliders (tree_detail.h). 0, the
     * original, is the per-level thinning above. The fragment budget stays in force
     * as the second limit; the slider BUDGET counts edges and prune points. */
    q.detail=tree_detail_setting()>0;
    /* The next build makes the lists this path draws; the original preset (the X key) draws
     * neither kind, so it leaves the choice as it was. */
    if(!lab_quality_is_original())tree_detail_build_mode=tree_build_mode_setting();
    tree_detail_read_defaults();
    q.detail_px=tree_detail_table[0].value;q.reach=tree_detail_table[1].value;
    q.edge_budget=full_snapshot?0:tree_detail_table[2].value*1000;q.glow=tree_detail_table[3].value;
    /* The detail path's one limit is BUDGET, in GPU time (TREE_COST_*: pixels included);
     * tree.fragment_budget is the per-level thinning's. */
    q.band=Clamp(lab_quality("tree.detail_band",.5f),.05f,1);
    /* tree.detail = 2: MAX_EDGES instead of the level of detail (its own sliders; the chunks are the same). */
    q.max_edges_mode=tree_detail_setting()>=2;
    q.max_edges=Clamp(tree_max_table[0].value/100.f,0,1);q.fade=Clamp(tree_max_table[1].value,0,8);
    q.point_fraction=Clamp(lab_quality("tree.detail_point_fraction",.55f),0,4);
    q.fast=lab_quality("tree.fast_shader",0)>0||q.budget>0||q.alpha_floor>0||q.point_far<TREE_POINT_PX||q.layer_scale>1||q.blocks||q.detail;
    return q;
}
/* Wide lines are optional in OpenGL: a forward-compatible core context (the
 * development Mac) refuses every width but 1. Ask the driver once. */
static bool tree_wide_lines(float width){
    if(width<=1)return false;
    if(!tree_wide_lines_state){
        float range[2]={1,1};
        for(int i=0;i<16&&glGetError()!=GL_NO_ERROR;i++){}
        glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE,range);glLineWidth(width);
        GLenum error=glGetError();glLineWidth(1);
        tree_wide_lines_state=error==GL_NO_ERROR&&range[1]>=width?1:-1;
        printf("Tree edges: driver line widths %.1f to %.1f px; width %.1f %s (GL error 0x%04x).\n",range[0],range[1],width,
            tree_wide_lines_state>0?"honoured":"refused, edges stay 1 px wide unless tree.layer_scale doubles them",(unsigned)error);fflush(stdout);
    }
    return tree_wide_lines_state>0;
}
static void tree_layer_free(void){
    if(tree_layer.texture.id)rlUnloadTexture(tree_layer.texture.id);
    if(tree_layer.id)rlUnloadFramebuffer(tree_layer.id);
    tree_layer=(RenderTexture2D){0};tree_layer_filter=-1;
}
/* Colour only: the edge pass neither tests nor writes depth. Creating it
 * leaves the default framebuffer bound; the caller rebinds its target. */
static bool tree_layer_ensure(int width,int height,int smooth){
    if(width<1||height<1||tree_layer_refused)return false;
    if(tree_layer.id&&(tree_layer.texture.width!=width||tree_layer.texture.height!=height))tree_layer_free();
    if(!tree_layer.id){
        tree_layer.id=rlLoadFramebuffer();
        tree_layer.texture=(Texture2D){rlLoadTexture(NULL,width,height,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,1),width,height,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        if(tree_layer.id&&tree_layer.texture.id)rlFramebufferAttach(tree_layer.id,tree_layer.texture.id,RL_ATTACHMENT_COLOR_CHANNEL0,RL_ATTACHMENT_TEXTURE2D,0);
        if(!tree_layer.id||!tree_layer.texture.id||!rlFramebufferComplete(tree_layer.id)){
            tree_layer_free();tree_layer_refused=true;
            printf("Tree: no %dx%d edge layer on this driver; edges are drawn directly.\n",width,height);fflush(stdout);
            return false;
        }
        rlTextureParameters(tree_layer.texture.id,RL_TEXTURE_WRAP_S,RL_TEXTURE_WRAP_CLAMP);
        rlTextureParameters(tree_layer.texture.id,RL_TEXTURE_WRAP_T,RL_TEXTURE_WRAP_CLAMP);
    }
    if(smooth!=tree_layer_filter){
        rlTextureParameters(tree_layer.texture.id,RL_TEXTURE_MAG_FILTER,smooth?RL_TEXTURE_FILTER_LINEAR:RL_TEXTURE_FILTER_NEAREST);
        rlTextureParameters(tree_layer.texture.id,RL_TEXTURE_MIN_FILTER,smooth?RL_TEXTURE_FILTER_LINEAR:RL_TEXTURE_FILTER_NEAREST);
        tree_layer_filter=smooth;
    }
    return true;
}
/* An edge of the CPU batch at a set pixel width: a camera-facing strip. The
 * batch has no line width of its own, and GL's is refused by some drivers. */
static float tree_edge_nearest=.05f; /* l2-camera: the strips' own near cut, set per frame with the clip planes */
static void tree_edge(Vector3 a,Vector3 b,Color color,Camera3D c,int height,float px){
    if(px<=1){line(a,b,color);return;}
    Vector3 forward=Vector3Normalize(Vector3Subtract(c.target,c.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,c.up)),up=Vector3CrossProduct(right,forward);
    float da=Vector3DotProduct(Vector3Subtract(a,c.position),forward),db=Vector3DotProduct(Vector3Subtract(b,c.position),forward);
    const float nearest=tree_edge_nearest;
    if(da<nearest&&db<nearest)return; /* behind the eye, as GL would clip it */
    if(da<nearest){a=Vector3Lerp(a,b,(nearest-da)/(db-da));da=nearest;}
    else if(db<nearest){b=Vector3Lerp(b,a,(nearest-db)/(da-db));db=nearest;}
    Vector3 ra=Vector3Subtract(a,c.position),rb=Vector3Subtract(b,c.position);
    float dx=Vector3DotProduct(rb,right)/db-Vector3DotProduct(ra,right)/da,dy=Vector3DotProduct(rb,up)/db-Vector3DotProduct(ra,up)/da;
    float length=sqrtf(dx*dx+dy*dy);if(length<1e-9f)return;
    /* Half the width in world units at each end: one pixel spans 2*depth*tan(fovy/2)/height. */
    float unit=px*tanf(c.fovy*DEG2RAD*.5f)/height;
    Vector3 side=Vector3Add(Vector3Scale(right,-dy/length),Vector3Scale(up,dx/length));
    Vector3 sa=Vector3Scale(side,unit*da),sb=Vector3Scale(side,unit*db);
    Vector3 a0=Vector3Subtract(a,sa),a1=Vector3Add(a,sa),b0=Vector3Subtract(b,sb),b1=Vector3Add(b,sb);
    /* Both windings: whichever faces away is culled. */
    DrawTriangle3D(a0,a1,b1,color);DrawTriangle3D(a0,b1,b0,color);
    DrawTriangle3D(a0,b1,a1,color);DrawTriangle3D(a0,b0,b1,color);
}
/* GetWorldToScreenEx(p,c,width,height), with its two matrices built once per
 * camera and size instead of on every call (it is called for up to thousands
 * of detail nodes a frame). The same matrices and arithmetic: identical results. */
static Vector2 tree_world_to_screen(Vector3 p,Camera3D c,int width,int height){
    static Camera3D camera;static int w=-1,h=-1;static Matrix view,projection;
    if(width!=w||height!=h||memcmp(&camera,&c,sizeof(c))){
        camera=c;w=width;h=height;projection=MatrixIdentity();
        if(c.projection==CAMERA_PERSPECTIVE)projection=MatrixPerspective(c.fovy*DEG2RAD,((double)width/(double)height),rlGetCullDistanceNear(),rlGetCullDistanceFar());
        else return GetWorldToScreenEx(p,c,width,height);
        view=MatrixLookAt(c.position,c.target,c.up);
    }
    Quaternion world={p.x,p.y,p.z,1.0f};world=QuaternionTransform(world,view);world=QuaternionTransform(world,projection);
    Vector3 ndc={world.x/world.w,-world.y/world.w,world.z/world.w};
    return (Vector2){(ndc.x+1.0f)/2.0f*(float)width,(ndc.y+1.0f)/2.0f*(float)height};
}
static bool tree_project_visible(Vector3 p,Camera3D c,int width,int height,Vector2 *q){
    if(Vector3DotProduct(Vector3Subtract(p,c.position),Vector3Subtract(c.target,c.position))<=0)return false;
    *q=tree_world_to_screen(p,c,width,height);return q->x>25&&q->x<width-25&&q->y>115&&q->y<height-115;
}
static void tree_outline(TreeTerritory r,float z,TreeFocus f,Color color){
    float x=(float)(r.x-f.center.x)*f.scale.x,y=(float)(r.y-f.center.y)*f.scale.y;
    float w=(float)r.w*f.scale.x,h=(float)r.h*f.scale.y;
    if(w>5000||h>5000)return;
    line(v3(x,y,z),v3(x+w,y,z),color);line(v3(x+w,y,z),v3(x+w,y+h,z),color);
    line(v3(x+w,y+h,z),v3(x,y+h,z),color);line(v3(x,y+h,z),v3(x,y,z),color);
}
typedef struct { int iteration,preview; float depth; bool building; } TreeReplay;
static TreeReplay tree_replay(float t,bool full_snapshot){
    bool limits=tree_clock_limits();
    if(tree_live_mode){
        int iteration=full_snapshot?tree_available_iteration(tree_replay_limit):tree_display_iteration(t);
        /* Without the clock limits every loaded depth is drawn, to every ply. */
        int preview=tree_available_iteration(limits?iteration+5:trace.deepest);
        float depth=full_snapshot||!limits?trace.max_ply+1:fminf(trace.max_ply+1,(float)(tree_clock(t).base_time/TREE_CONTEXT_UNITS_PER_ITERATION)+6);
        if(limits&&!full_snapshot&&t<.8f)depth*=tree_motion_ease(t/.8f);
        return(TreeReplay){iteration,preview,depth,!full_snapshot&&t<.8f};
    }
    bool building=!full_snapshot&&t<2;
    int iteration=full_snapshot?trace.deepest:search_context_iteration(t);
    /* Without the clock limits the deepest iteration is drawn too (dimmer, under the presented one). */
    return(TreeReplay){iteration,limits?iteration:trace.deepest,building&&limits?fmaxf(0,t)*4:trace.max_ply+1,building};
}
static bool tree_on_pv(int id,int iteration){
    int ply=trace.nodes[id].ply;
    if(ply<0||ply>=tree_iteration_pv_count[iteration])return false;
    while(ply>0&&id){
        if(strcmp(trace.nodes[id].san,trace.nodes[tree_iteration_pv[iteration][ply]].san))return false;
        id=trace.nodes[id].parent;ply--;
    }
    return ply==0;
}
static int tree_corresponding_node(int id,int iteration){
    int path[65],length=0;
    for(int p=id;p&&trace.nodes[p].parent&&length<65;p=trace.nodes[p].parent)path[length++]=p;
    int match=trace.roots[iteration];
    for(int i=length-1;i>=0&&match;i--){
        int child=trace.nodes[match].first;
        while(child&&strcmp(trace.nodes[child].san,trace.nodes[path[i]].san))child=trace.nodes[child].next;
        if(!child)return id;
        match=child;
    }
    return match?match:id;
}
/* DrawSphereWires(p,r,4,6,c) with its 648 sine and cosine calls a sphere
 * taken once: the same expressions raylib evaluates, kept in a table, drawn
 * through the same transform. Identical vertices; the TT markers draw up to 128
 * of these a frame. */
static void tree_sphere_wires_4_6(Vector3 center,float radius,Color color){
    enum {RINGS=4,SLICES=6};static Vector3 unit[(RINGS+2)*SLICES*6];static bool ready;
    if(!ready){
        int n=0;
        for(int i=0;i<RINGS+2;i++)for(int j=0;j<SLICES;j++){
            const int ring[6]={i,i+1,i+1,i+1,i+1,i},slice[6]={j,j+1,j+1,j,j,j};
            for(int k=0;k<6;k++){
                int ri=ring[k],sj=slice[k];
                unit[n++]=(Vector3){cosf(DEG2RAD*(270+(180.0f/(RINGS+1))*ri))*sinf(DEG2RAD*(360.0f*sj/SLICES)),
                                    sinf(DEG2RAD*(270+(180.0f/(RINGS+1))*ri)),
                                    cosf(DEG2RAD*(270+(180.0f/(RINGS+1))*ri))*cosf(DEG2RAD*(360.0f*sj/SLICES))};
            }
        }
        ready=true;
    }
    rlPushMatrix();rlTranslatef(center.x,center.y,center.z);rlScalef(radius,radius,radius);
    rlBegin(RL_LINES);rlColor4ub(color.r,color.g,color.b,color.a);
    for(int k=0;k<(RINGS+2)*SLICES*6;k++)rlVertex3f(unit[k].x,unit[k].y,unit[k].z);
    rlEnd();rlPopMatrix();
}
typedef struct {int parent;float opacity;} TreeFamily;
/* ---- inspect lane: what a tree frame drew, for picking and highlights (tree_inspect.inc) ----
 * Called (when set) by tree_scene_recorded for every presented frame (never the frozen
 * pictures), inside its 3D mode after the edges, families and markers: the frame's own
 * warp (f), camera, MVP, layers, the plan's submitted chunks (plan: NULL when the edges did
 * not go through chunk lists), and the CPU-drawn focus families and best line. */
typedef struct {
    TreeFocus f;Camera3D c;Matrix mvp;int width,height;
    const TreeDraw *draws;int draw_count;
    const TreeDetailPlan *plan;bool max_mode;
    const TreeFamily *families;int family_count;
    int pv_iteration;float replay;const int *active_pv;int active_pv_count;bool building;float edge_px;
    const TreePickFrame *pick; /* the lines the frame drew (tree_pick_last; NULL: none through chunk lists) */
    float near_w;              /* its near plane (clip w) */
    bool pv_ahead;             /* the flight: only best-line nodes ahead of the camera (z) are offered */
} TreeInspectFrame;
static void (*tree_inspect_hook)(const TreeInspectFrame *frame);
/* The bounded breadth-first detail search behind TT markers and move labels, kept until
 * its inputs change (see tree_scene_recorded). */
typedef struct { int id; Vector3 position; unsigned char group,best,tt,pruned; } TreeDetailNode;
typedef struct {
    TreeDetailNode node[4096];int count;
    int parents[4],family_count,replay_ply,pv_iteration,trace_count;const Node *nodes;const Vector3 *positions;unsigned generation;bool live,valid;
} TreeDetailSearch;
static TreeDetailSearch tree_detail_cache;
static bool tree_on_pv(int id,int iteration);
static int tree_detail_context(int id);
static const TreeDetailSearch *tree_detail_search(const int parents[4],int family_count,float replay,int pv_iteration){
    TreeDetailSearch *s=&tree_detail_cache;
    /* ply <= replay for integer plies: the floor of replay is the input (replay is never negative here). */
    int replay_ply=(int)floorf(replay);
    bool same=s->valid&&s->family_count==family_count&&s->replay_ply==replay_ply&&s->pv_iteration==pv_iteration&&
              s->nodes==trace.nodes&&s->trace_count==trace.count&&s->positions==tree_positions&&s->live==tree_live_mode&&s->generation==tree_geometry_generation;
    for(int i=0;same&&i<family_count;i++)same=s->parents[i]==parents[i];
    if(same)return s;
    s->valid=true;s->family_count=family_count;s->replay_ply=replay_ply;s->pv_iteration=pv_iteration;
    s->nodes=trace.nodes;s->trace_count=trace.count;s->positions=tree_positions;s->live=tree_live_mode;s->generation=tree_geometry_generation;
    for(int i=0;i<family_count;i++)s->parents[i]=parents[i];
    int details=0;
    for(int group=0;group<family_count;group++){
        int root=tree_live_mode?tree_detail_context(parents[group]):parents[group];
        int prior=-1;for(int i=0;i<details;i++)if(s->node[i].id==root){prior=i;break;}
        if(prior>=0)continue;
        int begin=details,limit=details+4096/family_count,detail_ply=trace.nodes[root].ply;
        s->node[details++]=(TreeDetailNode){.id=root,.group=(unsigned char)group};
        for(int i=begin;i<details&&details<limit;i++)for(int id=trace.nodes[s->node[i].id].first;id&&details<limit;id=trace.nodes[id].next){
            if(trace.nodes[id].ply<=replay&&trace.nodes[id].ply<=detail_ply+5)
                s->node[details++]=(TreeDetailNode){.id=id,.group=(unsigned char)group};
        }
    }
    for(int i=0;i<details;i++){
        TreeDetailNode *d=&s->node[i];const Node *n=&trace.nodes[d->id];
        d->position=tree_position(d->id,0);d->tt=(n->flags&2)!=0;d->pruned=n->status==3;
        d->best=tree_live_mode?tree_on_pv(d->id,pv_iteration):tree_principal[d->id]!=0;
    }
    s->count=details;return s;
}
static Color tree_fade(Color color,float opacity){color.a=(unsigned char)(color.a*sat(opacity));return color;}
/* The frame's backwards-line rule for the CPU-drawn focus families (as the GPU lines: tree_back_rule; x 0 off),
 * with the MVP and half the target's size it is measured in. */
static struct { float rule[4];Matrix mvp;float half_w,half_h; } tree_family_back;
static int tree_draw_family(TreeFamily family,TreeFocus f,Camera3D camera,int pv_iteration,float replay,int height,float edge_px){
    Node*parent=&trace.nodes[family.parent];Vector3 start=tree_focused_position(family.parent,f);int count=0;
    const Matrix m=tree_family_back.mvp;float sc[4]={0},ec[4];const float dz[4]={m.m8,m.m9,m.m10,m.m11};
    if(tree_family_back.rule[0]>0){sc[0]=m.m0*start.x+m.m4*start.y+m.m8*start.z+m.m12;sc[1]=m.m1*start.x+m.m5*start.y+m.m9*start.z+m.m13;sc[2]=m.m2*start.x+m.m6*start.y+m.m10*start.z+m.m14;sc[3]=m.m3*start.x+m.m7*start.y+m.m11*start.z+m.m15;}
    for(int id=parent->first;id;id=trace.nodes[id].next){
        Node*n=&trace.nodes[id];if(n->ply>replay)continue;
        Vector3 end=tree_focused_position(id,f);count++; /* (the header's count of candidates: every child, drawn or faded) */
        bool best=tree_live_mode?tree_on_pv(id,pv_iteration):id==parent->best;
        float opacity=family.opacity;
        if(!best&&tree_family_back.rule[0]>0){ /* a line that runs backwards on screen fades, as the GPU's (the best line never) */
            ec[0]=m.m0*end.x+m.m4*end.y+m.m8*end.z+m.m12;ec[1]=m.m1*end.x+m.m5*end.y+m.m9*end.z+m.m13;ec[2]=m.m2*end.x+m.m6*end.y+m.m10*end.z+m.m14;ec[3]=m.m3*end.x+m.m7*end.y+m.m11*end.z+m.m15;
            opacity*=1-tree_back_fade(sc,ec,dz,tree_family_back.rule,tree_family_back.half_w,tree_family_back.half_h);
            if(opacity<=0)continue;
        }
        Color col=best?gold:tree_branch_color(n,170);
        col=tree_fade(col,opacity);tree_edge(start,end,col,camera,height,edge_px);
        DrawSphereEx(end,fminf(.95f,Vector3Distance(end,camera.position)*.0023f),4,6,col);
        tree_outline(tree_territory[id],end.z,f,tree_fade(best?alpha(gold,.22f):(Color){34,78,54,55},opacity));
    }
    return count;
}
/* Render time remains the camera pose. full_snapshot selects the mature,
 * recorded tree independently of that pose for the CRT's frozen screen.
 * It never mutates live playback or the companion's completed-depth facts. */
static void tree_scene_recorded(int style,float t,int width,int height,ViewOffset control,bool full_snapshot){
    /* The panel's read-out describes the frame on screen: zeros unless this frame's
     * edges went through the level of detail (off, the original preset, nothing
     * drawn); the frozen portal picture (full_snapshot) never touches it. */
    if(!full_snapshot){tree_detail_last=(TreeDetailStats){0};tree_pick_last.valid=false;} /* (the pick's record: set again below when the edges go through chunk lists) */
    const TreeDetailPlan *inspect_plan=NULL;bool inspect_max=false; /* inspect lane: this frame's submitted chunks */
    (void)style;if(!tree_uploaded)return;
    if(full_snapshot)tree_portal_slice.at=0;
    TreeFocus f=tree_focus(t);Camera3D c=tree_camera(0,t,control);
    TreeReplay playback=tree_replay(t,full_snapshot);int iteration=playback.iteration;
    if(!iteration||!f.focus)return;
    int pv_iteration=full_snapshot?playback.iteration:f.iteration;
    int geometry_iteration=tree_live_mode&&!full_snapshot?pv_iteration:iteration;
    int *active_pv=tree_iteration_pv[pv_iteration],active_pv_count=tree_iteration_pv_count[pv_iteration];
    TreeTuning q=tree_tuning(full_snapshot);
    /* l2-camera: the planes follow the camera and the tree (tree_clip_planes), here and in every BeginMode3D below */
    float clip_near,clip_far;tree_clip_planes(c,f,&clip_near,&clip_far);
    double raylib_near=rlGetCullDistanceNear(),raylib_far=rlGetCullDistanceFar();
    bool clip_follow=lab_quality("tree.clip_follow",1)>0;
    if(clip_follow)rlSetClipPlanes(clip_near,clip_far);
    tree_edge_nearest=clip_follow?fmaxf(clip_near,fminf(.05f,.002f*Vector3Distance(c.position,c.target))):.05f;
    Matrix view=MatrixLookAt(c.position,c.target,c.up),projection=MatrixPerspective(c.fovy*DEG2RAD,(double)width/height,clip_near,clip_far);
    Matrix mvp=MatrixMultiply(view,projection);
    float gain=1+.8f*powf(f.ply,1.5f);
    // Deeper silhouettes are already completed real iterations. They remain
    // dimmer than the currently replayed search; their future PV is not gold.
    float replay=playback.depth,spacing=tree_ply_spacing(),depth_scale=tree_depth_scale(f),fog=tree_live_mode?1680:350;
    /* This frame's GPU layers in drawing order: retained context, outgoing
     * iterations, recorded previews, then the active iteration. */
    TreeDraw draws[16];int draw_count=0,context_count=0,retained_edges=0;
    if(tree_live_mode){
        for(int d=1;d<=playback.preview;d++)context_count+=tree_context_edges[d];
        float context_gain=2+gain*.62f;
        if(!tree_clock_limits())draws[draw_count++]=(TreeDraw){true,1,playback.preview,context_gain,1}; /* every loaded depth, no grow-in */
        else{
            int previous=tree_available_iteration(iteration+4),previous_count=0;
            for(int d=1;d<=previous;d++)previous_count+=tree_context_edges[d];
            float grow=full_snapshot||iteration<=1||previous==playback.preview?1:tree_motion_ease((float)(t-tree_iteration_start(iteration))/.8f);
            draws[draw_count++]=(TreeDraw){true,1,previous,context_gain,1};
            if(context_count>previous_count)draws[draw_count++]=(TreeDraw){true,previous+1,playback.preview,context_gain*grow,1};
        }
    }
    if(tree_live_mode&&!full_snapshot){
        for(int old=1;old<geometry_iteration;old++){
            float opacity=tree_iteration_retention(old,t);if(opacity<=0)continue;
            draws[draw_count++]=(TreeDraw){false,old,old,gain,opacity};
            retained_edges+=tree_iteration_edges[old];
        }
    }
    if(!tree_live_mode&&playback.preview!=geometry_iteration){
        int prior_preview=tree_available_iteration(iteration+2);
        float grow=full_snapshot||!tree_clock_limits()||iteration<=1||prior_preview==playback.preview?1:tree_motion_ease((float)(t-tree_iteration_start(iteration))/1.4f);
        if(grow<1&&prior_preview!=geometry_iteration)draws[draw_count++]=(TreeDraw){false,prior_preview,prior_preview,gain*.76f*(1-grow),1};
        draws[draw_count++]=(TreeDraw){false,playback.preview,playback.preview,gain*.76f*grow,1};
    }
    draws[draw_count++]=(TreeDraw){false,geometry_iteration,geometry_iteration,gain,1};
    /* Measurement only (tree.test_skip, never in the settings file): 1 the GPU edge pass, 2 families, PV and markers, 4 labels and panels,
     * 8 (with tree.blocks) every block is drawn, none is culled as off screen: for checking that culling never removes a visible edge. */
    int test_skip=full_snapshot?0:(int)lab_quality("tree.test_skip",0);
    if(test_skip&1)draw_count=0;
    bool fast=q.fast&&tree_programs_ready(),layered=false;
    if(fast&&q.layer_scale>1){
        rlDrawRenderBatchActive();unsigned target=rlGetActiveFramebuffer();
        layered=tree_layer_ensure(width/q.layer_scale,height/q.layer_scale,q.layer_filter);
        rlEnableFramebuffer(target);
    }
    /* Sizes in pixels of the target the edges are rasterized into: a layer
     * pixel covers layer_scale screen pixels each way. */
    float layer_scale=layered?(float)q.layer_scale:1,line_px=fmaxf(1,q.edge_px/layer_scale);
    bool wide=tree_wide_lines(line_px);
    if(!wide)line_px=1;
    if(!fast){
        BeginMode3D(c);rlDrawRenderBatchActive();rlDisableDepthMask();
        GLboolean point_size_enabled=glIsEnabled(GL_PROGRAM_POINT_SIZE);glEnable(GL_PROGRAM_POINT_SIZE);
        if(wide)rlSetLineWidth(line_px);
        rlEnableShader(tree_line_shader.id);rlSetUniformMatrix(tree_mvp_loc,mvp);
        rlSetUniform(tree_center_loc,&f.center.x,SHADER_UNIFORM_VEC2,1);rlSetUniform(tree_scale_loc,&f.scale.x,SHADER_UNIFORM_VEC2,1);rlSetUniform(tree_front_loc,&f.front,SHADER_UNIFORM_FLOAT,1);
        rlSetUniform(tree_replay_loc,&replay,SHADER_UNIFORM_FLOAT,1);
        rlSetUniform(tree_spacing_loc,&spacing,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_depth_scale_loc,&depth_scale,SHADER_UNIFORM_FLOAT,1);
        rlSetUniform(tree_fog_loc,&fog,SHADER_UNIFORM_FLOAT,1);
        for(int i=0;i<draw_count;i++){
            const TreeDraw *d=&draws[i];
            rlEnableVertexArray(d->context?tree_context_vao:tree_vao);
            rlSetUniform(tree_gain_loc,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_opacity_loc,&d->opacity,SHADER_UNIFORM_FLOAT,1);
            if(d->context)tree_draw_context(d->first,d->last);else tree_draw_iteration(d->first);
        }
        rlDisableVertexArray();rlDisableShader();rlEnableDepthMask();
        if(wide)rlSetLineWidth(1);
        if(!point_size_enabled)glDisable(GL_PROGRAM_POINT_SIZE);
    }else{
        /* Prune points keep their size out to 1.5 plies beyond the live focus
         * and shrink with distance from there, as perspective would, to point_far. */
        float point_depth=(TREE_EYE_TRAIL_PLY+1.5f)*spacing*depth_scale;
        float point[3]={TREE_POINT_PX/layer_scale*point_depth,fminf(q.point_far,TREE_POINT_PX)/layer_scale,TREE_POINT_PX/layer_scale};
        TreeLodPlan plan;double plan_started=q.log?GetTime():0;
        float target_w=width/layer_scale,target_h=height/layer_scale;
        TreeCull cull={mvp,f.center.x,f.center.y,f.scale.x,f.scale.y,f.front,depth_scale,spacing,12/target_w,12/target_h,replay+.12f,q.alpha_floor,(test_skip&8)!=0};
        /* tree.detail: the view-dependent level of detail instead of the per-level thinning. */
        /* Only on lists made for it: geometry built while tree.detail was 0 (or under the
         * original preset) has thinning blocks, drawn by the per-level path until the next build. */
        bool chunked=tree_block_sets[0].chunked&&(!tree_context_count||tree_block_sets[1].chunked);
        /* Chunks sorted by keep rank alone (built while tree.detail was 2) cannot be thinned by the level of
         * detail's prefixes (they would be submitted whole and its DETAIL pinned at its ceiling): until the
         * next build after a switch to tree.detail = 1, they are drawn by MAX_EDGES. */
        bool rank_keyed=chunked&&(tree_block_sets[0].keyed==2||(tree_context_count&&tree_block_sets[1].keyed==2));
        /* tree.detail = 2: MAX_EDGES (the camera's position alone decides); else the level of detail. */
        bool max_mode=(q.max_edges_mode||rank_keyed)&&chunked&&tree_max_programs_ready();
        if(rank_keyed&&!q.max_edges_mode&&!full_snapshot){
            static unsigned noted=~0u;
            if(noted!=tree_geometry_generation){noted=tree_geometry_generation;printf("Tree: this geometry was built for MAX_EDGES (tree.detail = 2); it is drawn that way until the next build.\n");fflush(stdout);}
        }
        /* tree.max_policy = 1: MAX_EDGES spread over the screen by coverage (tree_coverage.inc), else the distance cut. */
        TreeCoverTuning cover=tree_cov_tuning();bool cover_mode=max_mode&&cover.on&&tree_cov_programs_ready();
        if(cover_mode)tree_cov_presented(&cover,geometry_iteration,2+gain*.62f,tree_live_mode,full_snapshot);
        bool detail=!max_mode&&q.detail&&tree_detail_programs_ready()&&chunked&&!rank_keyed;
        static TreeDetailPlan detail_plan;
        if(max_mode){
            double cpu=tree_thread_seconds();
            if(cover_mode)tree_cov_plan(&q,&cover,draws,draw_count,f,c,mvp,replay+.12f,target_w,target_h,line_px,&cull,full_snapshot,&detail_plan);
            else tree_max_plan(&q,draws,draw_count,f,c,mvp,replay+.12f,target_h,&cull,full_snapshot,&detail_plan);
            float cpu_ms=(float)((tree_thread_seconds()-cpu)*1e3);
            if(!full_snapshot){
                const TreeMaxFrame *mf=&tree_max_frame;
                float span=(float)(mf->dmax-mf->dmin);
                float cut_share=isinf(mf->cut)?1:span>0?Clamp((float)((mf->cut-mf->dmin)/span),0,1):1;
                tree_detail_last=(TreeDetailStats){(long)mf->drawn,(long)mf->total,detail_plan.deepest,0,cpu_ms,(long)mf->in_view,(long)mf->budget,cut_share,cover_mode?3:2};
                if(q.log){
                    static double next_max_report;
                    if(GetTime()>=next_max_report){
                        next_max_report=GetTime()+1;
                        if(cover_mode)printf("Tree max (coverage) t=%.2f ply=%.2f: MAX_EDGES %.3g%% = %.0fk of %.0fk lines in the layers; %.0fk in view, %.0fk drawn, level %s line px/px (%.0f of %d tiles thinned), deepest ply %d, %d chunks, %.0fk submitted, FADE %.2f, plan %.3f ms\n",
                            t,f.ply,100*q.max_edges,mf->budget/1e3,mf->total/1e3,mf->in_view/1e3,mf->drawn/1e3,isinf(tree_cov_last.level)?"none":TextFormat("%.3g",tree_cov_last.level),
                            tree_cov_last.thinned_tiles,tree_cov_w*tree_cov_h,detail_plan.deepest,detail_plan.items,detail_plan.submitted/1e3,q.fade,cpu_ms);
                        else printf("Tree max t=%.2f ply=%.2f: MAX_EDGES %.3g%% = %.0fk of %.0fk lines in the layers; %.0fk in view, %.0fk drawn, cut %s (%.0f%% of the view's depth), deepest ply %d, %d chunks, %.0fk submitted, FADE %.2f, plan %.3f ms\n",
                            t,f.ply,100*q.max_edges,mf->budget/1e3,mf->total/1e3,mf->in_view/1e3,mf->drawn/1e3,isinf(mf->cut)?"none":TextFormat("at %.4g",mf->cut),100*cut_share,
                            detail_plan.deepest,detail_plan.items,detail_plan.submitted/1e3,q.fade,cpu_ms);
                        fflush(stdout);
                    }
                }
            }
        }else if(detail){
            double cpu=tree_thread_seconds();
            tree_detail_plan(&q,draws,draw_count,f,c,mvp,fog,replay+.12f,target_w,target_h,line_px,point,&cull,full_snapshot,&detail_plan);
            float cpu_ms=(float)((tree_thread_seconds()-cpu)*1e3);
            if(!full_snapshot){
                long loaded=tree_edge_count+tree_context_count;
                tree_detail_last=(TreeDetailStats){(long)detail_plan.kept,loaded,detail_plan.deepest,detail_plan.detail_px,cpu_ms,0,0,1,0};
                if(q.log){
                    static double next_detail_report;
                    if(GetTime()>=next_detail_report){
                        next_detail_report=GetTime()+1;
                        printf("Tree detail t=%.2f ply=%.2f: DETAIL %.2f px (slider %.2f), %.0fk kept, %.0fk submitted, %.2fM fragments, est. %.1f ms GPU (Pi 5), %d chunks on screen, deepest %d, plan %.3f ms\n",
                            t,f.ply,detail_plan.detail_px,q.detail_px,detail_plan.kept/1e3,detail_plan.submitted/1e3,detail_plan.fragments/1e6,detail_plan.cost_ms,detail_plan.items,detail_plan.deepest,cpu_ms);
                        fflush(stdout);
                    }
                }
            }
        }else tree_lod_plan(&q,draws,draw_count,f,mvp,fog,replay+.12f,width/layer_scale,height/layer_scale,line_px,point,&plan);
        if(max_mode||detail){inspect_plan=&detail_plan;inspect_max=max_mode;} /* inspect lane */
        /* Lines that run backwards on screen fade (tree.back_fade, the coverage program; the frozen picture never) */
        float back[4]={0,0,0,0};if(cover_mode&&!full_snapshot)tree_back_rule(c,back);
        if(!full_snapshot){ /* what this frame draws, for the picks (tree_pick_last) */
            tree_pick_begin(f,c,mvp,width,height,clip_near);tree_pick_last.clock_reveal=replay+.12f;tree_pick_back(back);
            if(cover_mode)tree_pick_coverage(&cover);
            else if(max_mode)tree_pick_distance(tree_max_frame.eye,tree_max_frame.outer,tree_max_frame.inv_band);
            tree_pick_plan(draws,draw_count,max_mode||detail?&detail_plan:NULL);
        }
        if(q.log&&!full_snapshot&&!detail&&!max_mode){
            static double next_report;
            if(GetTime()>=next_report){
                next_report=GetTime()+1;
                printf("Tree thinning t=%.2f ply=%.2f: cost %.2fM (%.0fk edges and points) estimated, %.2fM (%.0fk) planned in %.2f ms; kept by level",
                    t,f.ply,plan.estimate/1e6,plan.primitives/1e3,plan.planned/1e6,plan.primitives_planned/1e3,(GetTime()-plan_started)*1e3);
                for(int p=1;p<=trace.max_ply&&p<TREE_LOD_LEVELS;p++)printf(" %d:%.0f%%",p,plan.kept[p]*100);
                printf("\n");fflush(stdout);
            }
        }
        TREE_STAGE(0);
        int viewport[4]={0,0,width,height};unsigned target=0;
        if(layered){
            /* Mesa keeps the scene's pending clear as its own job, so stepping
             * out to the layer and back costs one small job, not a reload. */
            rlDrawRenderBatchActive();glGetIntegerv(GL_VIEWPORT,viewport);target=rlGetActiveFramebuffer();
            rlEnableFramebuffer(tree_layer.id);rlViewport(0,0,tree_layer.texture.width,tree_layer.texture.height);
            rlClearColor(bg.r,bg.g,bg.b,bg.a);rlClearScreenBuffers();
        }else{
            /* Nothing has written depth yet, so the test the original pass ran always passed. */
            BeginMode3D(c);rlDrawRenderBatchActive();rlDisableDepthTest();
        }
        GLboolean point_size_enabled=glIsEnabled(GL_PROGRAM_POINT_SIZE);glEnable(GL_PROGRAM_POINT_SIZE);
        if(wide)rlSetLineWidth(line_px);
        if(cover_mode)tree_cov_bind(mvp,f,replay+.12f,point,detail_plan.levels,&cover,full_snapshot?0:q.point_fraction,back);
        if(back[0]>0)glProvokingVertex(GL_FIRST_VERTEX_CONVENTION); /* lineBack: the parent end's (restored below) */
        else if(max_mode){
            const TreeMaxFrame *mf=&tree_max_frame;
            float band[4]={mf->outer,mf->inv_band,mf->fade_k,mf->fade_near},eye[3]={mf->eye.x,mf->eye.y,mf->eye.z};
            float extra[4]={full_snapshot?0:q.point_fraction,mf->px_unit,0,0};
            const TreeProgram *programs[2]={&tree_max_lines,&tree_max_points};
            for(int k=0;k<2;k++){
                tree_program_frame_levels(programs[k],mvp,f,replay+.12f,q.alpha_floor,point,detail_plan.levels);
                rlSetUniform(programs[k]->band,band,SHADER_UNIFORM_VEC4,1);rlSetUniform(programs[k]->eye,eye,SHADER_UNIFORM_VEC3,1);
                rlSetUniform(programs[k]->extra,extra,SHADER_UNIFORM_VEC4,1);
            }
        }else if(detail){
            /* tree.detail_point_fraction: the largest a prune point may be, as a share of its territory (0: no limit) */
            float band[4]={q.band,q.glow,full_snapshot?0:Clamp(lab_quality("tree.detail_point_fraction",.55f),0,4),0};
            tree_program_frame_levels(&tree_detail_lines,mvp,f,replay+.12f,q.alpha_floor,point,detail_plan.levels);rlSetUniform(tree_detail_lines.band,band,SHADER_UNIFORM_VEC4,1);
            tree_program_frame_levels(&tree_detail_points,mvp,f,replay+.12f,q.alpha_floor,point,detail_plan.levels);rlSetUniform(tree_detail_points.band,band,SHADER_UNIFORM_VEC4,1);
        }else{
            tree_program_frame(&tree_fast_lines,mvp,f,replay+.12f,q.alpha_floor,point,&plan);
            tree_program_frame(&tree_fast_points,mvp,f,replay+.12f,q.alpha_floor,point,&plan);
        }
        for(int i=0;i<draw_count;i++){
            const TreeDraw *d=&draws[i];if(d->gain<=0||d->opacity<=0)continue;
            const TreeBlockSet *set=&tree_block_sets[d->context];
            rlEnableVertexArray(d->context?tree_context_vao:tree_vao);
            /* Each path draws through its own lists when the geometry has them (a build
             * follows tree.detail), else every edge of the layer through its shader. */
            if(max_mode){
                const TreeProgram *lines=cover_mode?&tree_cov_lines:&tree_max_lines,*points=cover_mode?&tree_cov_points:&tree_max_points;
                if(cover_mode)tree_cov_layer(d);
                if(set->ready&&set->chunked&&i<16)tree_chunks_draw(d,i,&detail_plan,lines,points);else tree_fast_draw_with(d,lines,points);
            }
            else if(detail){if(set->ready&&set->chunked&&i<16)tree_detail_draw(d,i,&detail_plan);else tree_fast_draw_with(d,&tree_detail_lines,&tree_detail_points);}
            else if(q.blocks&&set->ready&&!set->chunked)tree_block_draw(d,&plan,&cull);else tree_fast_draw(d);
        }
        rlDisableVertexArray();rlDisableShader();
        if(cover_mode)tree_cov_unbind();
        if(back[0]>0)glProvokingVertex(GL_LAST_VERTEX_CONVENTION);
        if(wide)rlSetLineWidth(1);
        if(!point_size_enabled)glDisable(GL_PROGRAM_POINT_SIZE);
        if(layered){
            /* The layer was cleared to the scene's background and blended as
             * the scene would have been, so it replaces those pixels outright. */
            rlEnableFramebuffer(target);rlViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
            rlDisableColorBlend();
            DrawTexturePro(tree_layer.texture,(Rectangle){0,0,(float)tree_layer.texture.width,(float)-tree_layer.texture.height},
                (Rectangle){0,0,(float)width,(float)height},(Vector2){0,0},0,WHITE);
            rlDrawRenderBatchActive();rlEnableColorBlend();
            BeginMode3D(c);
        }else rlEnableDepthTest();
    }
    rlSetClipPlanes(raylib_near,raylib_far); /* l2-camera: this frame's BeginMode3D calls are made; raylib's defaults for the other scenes */
    if(full_snapshot&&tree_portal_slice.on&&!tree_portal_slice.rest){EndMode3D();return;} /* a portal slice: edges only */
    if(tree_stage_on){rlDrawRenderBatchActive();TREE_STAGE(1);}
    int focus=playback.building?trace.roots[iteration]:f.focus;
    if(tree_live_mode&&!playback.building&&!f.switching)focus=tree_corresponding_node(focus,playback.preview);
    Node*parent=&trace.nodes[focus];Vector3 start=tree_focused_position(focus,f);
    TreeFamily families[4]={{focus,1}};int family_count=1;
    if(tree_live_mode&&!playback.building){
        TreeClock clock=tree_clock(t);int direction=clock.leg==TREE_ROUTE_BACKTRACK?-1:1;
        TreeRetainedPly retained[2];int count=tree_retention_trail(f.ply,direction,active_pv_count-1,retained);
        for(int i=0;i<count;i++){
            int id=active_pv[retained[i].ply];if(!f.switching)id=tree_corresponding_node(id,playback.preview);
            families[family_count++]=(TreeFamily){id,retained[i].opacity};
        }
        int next=(int)f.ply+direction;
        float fraction=f.ply-floorf(f.ply),fade=tree_motion_ease(direction>0?fraction:1-fraction);
        if(next>=0&&next<active_pv_count&&fade>0){
            int id=active_pv[next];if(!f.switching)id=tree_corresponding_node(id,playback.preview);
            families[family_count++]=(TreeFamily){id,fade};
        }
    }
    if(test_skip&2)family_count=0;
    if(test_skip&2){}else if(playback.building)DrawSphereEx(start,1.25f,5,8,gold);
    memset(&tree_family_back,0,sizeof(tree_family_back)); /* the families' lines that run backwards fade as the GPU's (tree.back_fade) */
    if(!full_snapshot){tree_back_rule(c,tree_family_back.rule);tree_family_back.mvp=mvp;tree_family_back.half_w=width*.5f;tree_family_back.half_h=height*.5f;}
    int child_count=family_count?tree_draw_family(families[0],f,c,pv_iteration,replay,height,q.edge_px):0;
    for(int i=1;i<family_count;i++)tree_draw_family(families[i],f,c,pv_iteration,replay,height,q.edge_px);
    // The best continuation is explicit, with one node per real ply.
    for(int k=0;!playback.building&&!(test_skip&2)&&k<active_pv_count;k++){
        Vector3 a=tree_focused_position(active_pv[k],f);
        if(k+1<active_pv_count)tree_edge(a,tree_focused_position(active_pv[k+1],f),alpha(gold,.92f),c,height,q.edge_px);
        if(a.z>c.position.z)DrawSphereEx(a,fminf(1.8f,Vector3Distance(a,c.position)*.0035f),5,7,gold);
    }
    // Bounded breadth-first detail supplies TT markers and move labels.
    // Every pruned endpoint is already drawn by the unbudgeted GPU pass.
    /* The search depends only on the focus families, the revealed ply, the PV iteration
     * and the geometry, which change a few times a ply: it is cached on exactly those, with
     * what the markers and labels read of each node (tree_detail_search). Walking up to
     * 4096 nodes and reading them again for markers and three label passes every frame was
     * the render thread's work that slowed most while the live loader streams through
     * memory. Same nodes, same order, same picture. */
    int parents[4];for(int i=0;i<family_count;i++)parents[i]=families[i].parent;
    const TreeDetailSearch *search=tree_detail_search(parents,family_count,replay,pv_iteration);
    int details=search->count;float detail_opacity[4096];
    for(int i=0;i<details;i++)detail_opacity[i]=families[search->node[i].group].opacity;
    Vector2 markers[128];int marker_count=0;
    for(int i=1;i<details&&marker_count<128;i++){
        if(!search->node[i].tt)continue;
        Vector3 p=tree_focused_point(search->node[i].position,f);Vector2 q;
        if(!tree_project_visible(p,c,width,height,&q)||Vector3Distance(p,c.position)>1250)continue;
        bool crowded=false;for(int k=0;k<marker_count;k++)if(Vector2DistanceSqr(q,markers[k])<196)crowded=true;
        if(crowded)continue;markers[marker_count++]=q;
        float r=Clamp(Vector3Distance(p,c.position)*.0035f,1.1f*depth_scale,3.5f*depth_scale);
        Color color=tree_fade((Color){83,157,255,235},detail_opacity[i]);
        DrawSphereEx(p,r,5,7,color);tree_sphere_wires_4_6(p,r*1.7f,tree_fade(color,.32f));
    }
    if(tree_inspect_hook&&!full_snapshot){ /* inspect lane: picking and the selection's highlight, in this frame's 3D mode */
        TreeInspectFrame frame={f,c,mvp,width,height,draws,draw_count,inspect_plan,inspect_max,families,family_count,
                                pv_iteration,replay,active_pv,active_pv_count,playback.building,q.edge_px,
                                fast&&tree_pick_current(&tree_pick_last)?&tree_pick_last:NULL,clip_near,true};
        tree_inspect_hook(&frame);
    }
    if(tree_stage_on){rlDrawRenderBatchActive();TREE_STAGE(2);}
    EndMode3D();if(test_skip&4)return;shown_edges=tree_iteration_edges[geometry_iteration]+context_count+retained_edges+(!tree_live_mode&&playback.preview!=geometry_iteration?tree_iteration_edges[playback.preview]:0);
    Vector2 occupied[28];int labels=0;
    /* Mark the next real waypoints on the slightly elevated tracking view,
     * keeping the gold route legible among the surrounding branches. */
    if(tree_live_mode&&!playback.building){
        int next=(int)floorf(f.front/tree_ply_spacing())+1;if(next<1)next=1;
        for(int k=next;k<active_pv_count&&k<next+3;k++){
            Vector2 q;Vector3 p=tree_focused_position(active_pv[k],f);
            if(!tree_project_visible(p,c,width,height,&q))continue;
            bool crowded=false;for(int i=0;i<labels;i++)if(Vector2DistanceSqr(q,occupied[i])<18000)crowded=true;
            if(crowded)continue;
            DrawCircleLines((int)q.x,(int)q.y,k==next?9:6,alpha(gold,.85f));
            DrawRectangle((int)q.x+12,(int)q.y-17,175,32,(Color){4,15,10,235});
            text(mono,TextFormat("%s  / %d",trace.nodes[active_pv[k]].san,k),q.x+18,q.y-12,18,gold);
            occupied[labels++]=q;
        }
    }
    // Prioritize the current PV, then nearby TT events and searched moves. Also
    // draw descendants several levels ahead as soon as they have screen room.
    for(int pass=0;pass<3;pass++)for(int i=1;i<details&&labels<28;i++){
        const TreeDetailNode *dn=&search->node[i];bool best=dn->best,tt=dn->tt;
        if(pass==0&&!best)continue;if(pass==1&&(best||!tt))continue;
        if(pass==2&&(best||tt||dn->pruned))continue;
        Vector3 point=tree_focused_point(dn->position,f);Vector2 q;
        float distance=Vector3Distance(point,c.position);if(distance>1450||!tree_project_visible(point,c,width,height,&q))continue;
        bool overlaps=false;for(int k=0;k<labels;k++)if(fabsf(q.x-occupied[k].x)<125&&fabsf(q.y-occupied[k].y)<33)overlaps=true;
        if(overlaps)continue;occupied[labels++]=q;
        Color color=tree_fade(best?gold:tt?(Color){109,175,255,255}:ink,detail_opacity[i]);
        float size=distance>700?15:18;const char *san=trace.nodes[dn->id].san;
        DrawRectangle((int)q.x+7,(int)q.y-15,114,30,tree_fade((Color){4,15,10,229},detail_opacity[i]));
        text(mono,san,q.x+13,q.y-12,size,color);
    }
    // Fixed, compact depth ruler keeps the zoom tied to actual chess depth.
    DrawRectangle(28,24,690,94,(Color){4,15,10,235});
    TreeClock route=tree_clock(t);
    const char *stage=route.leg==TREE_ROUTE_BACKTRACK?"BACKTRACK":route.leg==TREE_ROUTE_NEW_PV?"NEW PV":"ITERATIVE DEEPENING";
    const char *route_title=f.switching?TextFormat("%s  /  SHARED PLY %d  /  %.1fs",stage,route.shared_ply,route.duration-route.elapsed):stage;
    text(mono,tree_live_mode?route_title:"ROOT / MOVE / REPLY",44,37,13,f.switching?gold:mint);
    text(font,TextFormat("%s  /  %d candidate continuations",parent->ply?parent->san:"Starting position",child_count),44,67,23,ink);
    /* One box per main-search ply; every quiescence ply deeper than that shares one "Q" box. */
    int main_plies=tree_live_mode&&trace.deepest>0&&trace.max_ply>trace.deepest?trace.deepest:trace.max_ply;
    bool quiescence=trace.max_ply>main_plies;int boxes=main_plies+1+(quiescence?1:0);
    float ply_step=fminf(55.f,(width-760.f)/boxes);
    float ply_start=width-28-(boxes*ply_step-9);
    for(int k=0;k<boxes;k++){
        float x=ply_start+k*ply_step;bool q_box=k>main_plies,active=!q_box&&k==(int)f.ply;
        DrawRectangle((int)x,35,(int)(ply_step-9),32,active?(Color){42,64,39,255}:(Color){8,25,17,235});
        const char *number=q_box?"Q":TextFormat("%d",k);float label_width=measure(mono,number,13).x;
        text(mono,number,x+(ply_step-9-label_width)*.5f,40,13,active?gold:q_box?(Color){64,196,232,255}:muted);
    }
    text(mono,tree_live_mode?TextFormat("DEPTH %d / 10  |  GEOMETRY %d  |  PLY %.1f",iteration,playback.preview,f.ply):TextFormat("DEPTH %d / %d  |  ACTUAL PLY",iteration,trace.deepest),ply_start,80,11,muted);
    DrawRectangle(28,height-100,width-56,77,(Color){4,15,10,235});
    text(mono,"BEST LINE",44,height-86,12,gold);float x=180;
    for(int k=0;k<active_pv_count&&x<width-170;k++){
        const char*s=k?trace.nodes[active_pv[k]].san:"ROOT";
        bool active=k==(int)f.ply;text(mono,s,x,height-87,14,active?gold:ink);x+=measure(mono,s,14).x+24;
        if(k+1<active_pv_count){text(mono,"->",x,height-87,12,muted);x+=39;}
    }
    text(mono,tree_live_mode?(quiescence?"Gold: PV   Eval (White): green + / orange -   Red: pruned   Blue: TT   Gray: unknown   Dim: prior paths   Cyan: quiescence":
                                          "Gold: PV   Eval (White): green + / orange -   Red: pruned   Blue: TT   Gray: unknown   Dim: prior paths"):
                             "Gold: PV   Eval (White): green + / orange -   Red: pruned   Blue: TT   Gray: unknown",44,height-53,11,muted);
}
/* Measurement only (tree.cost_log=1, never in the settings file): the render
 * thread's CPU time spent building the tree scene, including raylib's batch
 * flush, printed once a second as the mean and the worst frame. */
static void tree_cost_note(float t,double cpu,double wall,const double stage[4]){
    static struct { unsigned frames; double cpu,cpu_max,wall,wall_max,next,stage[4],stage_max[4]; } cost;
    cost.frames++;cost.cpu+=cpu;cost.wall+=wall;
    if(cpu>cost.cpu_max)cost.cpu_max=cpu;if(wall>cost.wall_max)cost.wall_max=wall;
    for(int i=0;i<4;i++){cost.stage[i]+=stage[i];if(stage[i]>cost.stage_max[i])cost.stage_max[i]=stage[i];}
    double now=GetTime();if(now<cost.next)return;
    printf("Tree cost t=%.2f: %u frames, cpu %.2f ms mean %.2f worst, wall %.2f mean %.2f worst; stages (setup+plan, edges, families+markers, labels) mean %.2f %.2f %.2f %.2f worst %.2f %.2f %.2f %.2f\n",
        t,cost.frames,1e3*cost.cpu/cost.frames,1e3*cost.cpu_max,1e3*cost.wall/cost.frames,1e3*cost.wall_max,
        1e3*cost.stage[0]/cost.frames,1e3*cost.stage[1]/cost.frames,1e3*cost.stage[2]/cost.frames,1e3*cost.stage[3]/cost.frames,
        1e3*cost.stage_max[0],1e3*cost.stage_max[1],1e3*cost.stage_max[2],1e3*cost.stage_max[3]);fflush(stdout);
    memset(&cost,0,sizeof(cost));cost.next=now+1;
}
static void tree_scene(int style,float t,int width,int height,ViewOffset control){
    if(lab_quality("tree.cost_log",0)<=0){tree_scene_recorded(style,t,width,height,control,false);return;}
    double cpu=tree_thread_seconds(),wall=GetTime();
    memset(tree_stage_mark,0,sizeof(tree_stage_mark));tree_stage_on=true;
    tree_scene_recorded(style,t,width,height,control,false);rlDrawRenderBatchActive();tree_stage_on=false;
    double end=tree_thread_seconds(),stage[4]={0};
    if(tree_stage_mark[0]>0&&tree_stage_mark[1]>0&&tree_stage_mark[2]>0){
        stage[0]=tree_stage_mark[0]-cpu;stage[1]=tree_stage_mark[1]-tree_stage_mark[0];stage[2]=tree_stage_mark[2]-tree_stage_mark[1];stage[3]=end-tree_stage_mark[2];
    }
    tree_cost_note(t,end-cpu,GetTime()-wall,stage);
}
static bool tree_validate_density(void){
    if(!tree_geometry_ready&&!tree_layout())return false;
    bool good=true;int disconnected=0,outside=0,invalid=0;
    for(int id=1;id<=trace.count;id++){
        Node*n=&trace.nodes[id];Vector3 p=tree_position(id,0);
        if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.z)||fabsf(p.z-n->ply*tree_ply_spacing())>.01f)invalid++;
        if(n->best<0||n->best>trace.count||(n->best&&trace.nodes[n->best].parent!=id))invalid++;
        if(n->parent){
            if(n->ply!=trace.nodes[n->parent].ply+1||n->iteration!=trace.nodes[n->parent].iteration)invalid++;
            TreeTerritory a=tree_territory[n->parent],b=tree_territory[id];
            if(b.x<a.x-1e-12||b.y<a.y-1e-12||b.x+b.w>a.x+a.w+1e-12||b.y+b.h>a.y+a.h+1e-12)outside++;
            if(tree_selected[id]&&!tree_selected[n->parent])disconnected++;
        }
    }
    if(disconnected||outside||invalid||tree_edge_count<(tree_live_mode?1:600000))good=false;
    // Rendering policy is testable without a graphics context: a mature CRT
    // preview and a live root-only beginning share camera0, not replay state.
    TreeReplay live_start=tree_replay(0,false),early=tree_replay(.6f,false);
    TreeReplay complete=tree_replay(2,false),portal=tree_replay(0,true);
    /* The reveal grows over the first two seconds only with the clock's limits (tree.clock_limits);
     * without them every ply is revealed from the first frame. */
    bool limits=tree_clock_limits();
    float start_depth=limits?0:trace.max_ply+1,early_depth=limits?2.4f:trace.max_ply+1;
    if(!tree_live_mode&&(live_start.iteration!=1||live_start.depth!=start_depth||!live_start.building||
       early.iteration!=3||fabsf(early.depth-early_depth)>1e-5f||!early.building||
       complete.iteration!=trace.deepest||complete.building||
       portal.iteration!=trace.deepest||portal.building||portal.depth<=trace.max_ply))good=false;
    int sum=0,edge=0;
    for(int iteration=1;iteration<=trace.deepest;iteration++){
        if(tree_iteration_first[iteration]!=sum||tree_iteration_edges[iteration]<=0)good=false;
        sum+=tree_iteration_edges[iteration];
    }
    for(int id=1;id<=trace.count;id++)if(keep_edge(id,&trace.nodes[id],0)){
        int iteration=trace.nodes[id].iteration;
        if(edge<tree_iteration_first[iteration]||edge>=tree_iteration_first[iteration]+tree_iteration_edges[iteration])good=false;
        edge++;
    }
    if(sum!=tree_edge_count)good=false;
    printf("Replay: %s; %d final edges.\n",tree_live_mode?"four seconds per iteration / changing PV":"two-second buildup / recorded final PV",tree_iteration_edges[trace.deepest]);
    printf("Hierarchy: %d retained real edges; disconnected=%d, outside parent corridor=%d, invalid ply/position=%d.\n",tree_edge_count,disconnected,outside,invalid);
    const float times[]={0,2,7,12,14.9f};
    for(int i=0;i<5;i++){
        TreeFocus f=tree_focus(times[i]);int detail=0;TreeTerritory r=tree_territory[f.focus];
        for(int id=1;id<=trace.count;id++)if(keep_edge(id,&trace.nodes[id],0)){
            Vector3 p=tree_position(id,0);
            if(p.z>f.front&&p.x>=r.x&&p.x<=r.x+r.w&&p.y>=r.y&&p.y<=r.y+r.h)detail++;
        }
        printf("Focus t=%.1f: actual ply %.2f, %d connected descendant edges ahead.\n",times[i],f.ply,detail);
        if(!isfinite(f.scale.x)||!isfinite(f.scale.y)||(!tree_live_mode&&detail<1))good=false;
    }
    return good;
}

/* The show's three segments after the search tree's flight (TREE_GEOMETRY.txt, "SHOW
 * SEGMENTS"), live game only:
 *   FINAL 11.5 s   the final position the flight reached (the presented best line's leaf)
 *                  with the engine's evaluation, term by term (eval_view.h): its 10 s
 *                  animation, then 1.5 s on the finished score before the fade
 *   FLY-BY  15 s   the camera pulls out of that leaf, swings 90 degrees to look at the
 *                  whole tree from the side and flies around and through it in two loops
 *                  (only with tree.show_flyby = 1; config/quality.conf has 0: FINAL, then REPLAY)
 *   REPLAY  2 s a completed depth: a near top-down view, root at the bottom, deeper
 *                  plies going up; every depth's own lines appear in the search's order,
 *                  earlier depths stay as a dimmer union
 * They follow the flight inside the tree phase: TREE_SECONDS = tree_show_total(). The
 * flight (tree_total_duration, tree_clock, tree_focus) is unchanged; seeking, pausing and
 * reverse play work because every frame here is a pure function of the presentation time
 * and the installed geometry. tree.show_segments = 0 brings back the flight alone; the
 * recorded fixture (--recorded) keeps its 15-second tree.
 * Included by main.c right after tree_geometry.inc. Render thread. */
#include "eval_view.h"

#define TREE_SHOW_FINAL_SECONDS (LAB_EVAL_SECONDS+1.5) /* the eval's score settles at 9.6 s: held, then faded over the last 0.4 s */
#define TREE_SHOW_FLYBY_SECONDS 15.0
#define TREE_SHOW_DEPTH_SECONDS 2.0
enum { TREE_SHOW_FLIGHT, TREE_SHOW_FINAL, TREE_SHOW_FLYBY, TREE_SHOW_REPLAY };
/* The replay's own caption and depth boxes (tree_show_replay). The talk clears it at start
 * (talk_loop.inc): its tree_real overlay draws a plate and depth boxes of its own, at the
 * talk's sizes (bot.md 2.14). The show and play mode never touch it. */
static bool tree_show_captions = true;
/* The talk's camera for its hold on the whole search (talk_loop.inc: tree_real's last window).
 * While it is set, REPLAY's pose leaves tree.replay_window out, as the knob's original 0 does:
 * every ply replayed so far fits the picture, the root near its bottom. The show and play mode
 * never touch it, so their REPLAY keeps the knob as the user set it. */
static bool tree_show_fit_whole = false;

static bool tree_show_on(void){return tree_live_mode&&lab_quality("tree.show_segments",1)>.5f;}
/* The FLY-BY in the show: tree.show_flyby (original 1; config/quality.conf 0 since 2026-11-17: the
 * user keeps FINAL then REPLAY, "the cleanest one"). Its code stays; with it off FINAL fades out to
 * the background and REPLAY fades in from it. */
static bool tree_show_flyby_on(void){return lab_quality("tree.show_flyby",1)>.5f;}
static double tree_show_flyby_seconds(void){return tree_show_flyby_on()?TREE_SHOW_FLYBY_SECONDS:0;}
/* The depths the replay plays: every completed iteration up to the admitted one that has
 * geometry and a best line. */
static int tree_show_depth_list(int list[65]){
    int n=0;
    for(int d=1;d<=tree_replay_limit&&d<65;d++)if(tree_iteration_edges[d]>0&&tree_iteration_pv_count[d]>0){if(list)list[n]=d;n++;}
    return n;
}
static double tree_show_extra(void){
    return tree_show_on()?TREE_SHOW_FINAL_SECONDS+tree_show_flyby_seconds()+TREE_SHOW_DEPTH_SECONDS*tree_show_depth_list(NULL):0;
}
/* Where a segment starts in the tree phase (the script's "segment NAME", the timeline's marks). */
static double tree_show_start(int segment){
    if(segment<=TREE_SHOW_FLIGHT)return 0;
    double at=tree_total_duration();                      /* FINAL */
    if(segment>=TREE_SHOW_FLYBY)at+=TREE_SHOW_FINAL_SECONDS; /* FLY-BY (where REPLAY starts when it is off) */
    if(segment>=TREE_SHOW_REPLAY)at+=tree_show_flyby_seconds();
    return at;
}
/* The tree phase: the flight, then the segments (main.c's tree_seconds). */
static double tree_show_total(void){return tree_total_duration()+tree_show_extra();}
typedef struct {
    int segment;               /* TREE_SHOW_* */
    double start,length,local; /* the segment's place in the tree phase and the time into it */
    int depth,index,depths;    /* REPLAY: the depth replayed, its place in the list, the list's length */
    double depth_local;        /* REPLAY: seconds into that depth's slot */
} TreeShowAt;
static TreeShowAt tree_show_at(double t){
    double at=tree_total_duration();
    TreeShowAt a={TREE_SHOW_FLIGHT,0,at,t,0,0,0,0};
    if(!tree_show_on()||t<at)return a;
    if(t<at+TREE_SHOW_FINAL_SECONDS)return(TreeShowAt){TREE_SHOW_FINAL,at,TREE_SHOW_FINAL_SECONDS,t-at,0,0,0,0};
    at+=TREE_SHOW_FINAL_SECONDS;
    if(tree_show_flyby_on()){
        if(t<at+TREE_SHOW_FLYBY_SECONDS)return(TreeShowAt){TREE_SHOW_FLYBY,at,TREE_SHOW_FLYBY_SECONDS,t-at,0,0,0,0};
        at+=TREE_SHOW_FLYBY_SECONDS;
    }
    int list[65],n=tree_show_depth_list(list);
    a=(TreeShowAt){TREE_SHOW_REPLAY,at,TREE_SHOW_DEPTH_SECONDS*n,fmin(fmax(0,t-at),TREE_SHOW_DEPTH_SECONDS*n),0,0,n,0};
    if(n){
        a.index=(int)floor(a.local/TREE_SHOW_DEPTH_SECONDS);if(a.index>n-1)a.index=n-1;if(a.index<0)a.index=0;
        a.depth=list[a.index];a.depth_local=fmin(TREE_SHOW_DEPTH_SECONDS,a.local-a.index*TREE_SHOW_DEPTH_SECONDS);
    }
    return a;
}

/* ---- Views: the warp of tree_focused_point (center, scale, front, depth scale) and a camera
 * in the warped world, with near and far planes around the whole tree. A warp is given by its
 * depth scale; tree_depth_scale reads it back from the focus ply (.55^ply). */
typedef struct { Vector2 center,scale; float front,depth; } TreeShowWarp;
typedef struct { TreeShowWarp warp; Vector3 position,target,up; float fovy; } TreeShowPose;
typedef struct { TreeFocus warp; Camera3D camera; float near,far; } TreeShowView;
static TreeFocus tree_show_focus(TreeShowWarp w){
    TreeFocus f={0};f.center=w.center;f.scale=w.scale;f.front=w.front;
    f.ply=tree_live_mode?logf(fmaxf(w.depth,1e-12f))/logf(TREE_DEPTH_SCALE_PER_PLY):0;
    f.iteration=tree_available_iteration(tree_replay_limit);f.focus=f.iteration?tree_iteration_pv[f.iteration][0]:0;
    return f;
}
static Vector3 tree_show_warped(TreeShowWarp w,Vector3 raw){
    return v3((raw.x-w.center.x)*w.scale.x,(raw.y-w.center.y)*w.scale.y,w.front+(raw.z-w.front)*w.depth);
}
static float tree_show_loglerp(float a,float b,float t){return expf(logf(fmaxf(a,1e-20f))*(1-t)+logf(fmaxf(b,1e-20f))*t);}
static TreeShowWarp tree_show_warp_mix(TreeShowWarp a,TreeShowWarp b,float t){
    return(TreeShowWarp){Vector2Lerp(a.center,b.center,t),{tree_show_loglerp(a.scale.x,b.scale.x,t),tree_show_loglerp(a.scale.y,b.scale.y,t)},
                         mixf(a.front,b.front,t),tree_show_loglerp(a.depth,b.depth,t)};
}
static Vector3 tree_show_unit(Vector3 a,Vector3 b,float t){ /* between two unit vectors along the great circle */
    float d=Clamp(Vector3DotProduct(a,b),-1,1),angle=acosf(d);
    if(angle<1e-4f)return b;
    if(angle>3.14f){Vector3 side=fabsf(a.y)<.9f?v3(0,1,0):v3(1,0,0);b=Vector3Normalize(Vector3Add(Vector3Scale(b,.999f),Vector3Scale(side,.04f)));angle=acosf(Clamp(Vector3DotProduct(a,b),-1,1));}
    float s=sinf(angle);
    return Vector3Normalize(Vector3Add(Vector3Scale(a,sinf((1-t)*angle)/s),Vector3Scale(b,sinf(t*angle)/s)));
}
static TreeShowPose tree_show_pose_mix(TreeShowPose a,TreeShowPose b,float t){
    if(t<=0)return a;
    if(t>=1)return b;
    TreeShowPose p;p.warp=tree_show_warp_mix(a.warp,b.warp,t);
    p.position=Vector3Lerp(a.position,b.position,t);p.target=Vector3Lerp(a.target,b.target,t);
    p.up=tree_show_unit(Vector3Normalize(a.up),Vector3Normalize(b.up),t);p.fovy=mixf(a.fovy,b.fovy,t);
    return p;
}
static float tree_show_ease(float t){t=sat(t);return t*t*t*(10+t*(-15+6*t));}
/* Near and far planes that hold the whole warped tree (its root territory, every ply). */
static TreeShowView tree_show_view(TreeShowPose p,ViewOffset control){
    TreeShowView v={tree_show_focus(p.warp),{p.position,p.target,p.up,p.fovy,CAMERA_PERSPECTIVE},.01f,1000};
    v.camera=offset_camera(v.camera,control);
    float zmax=fmaxf(1,(float)trace.max_ply)*tree_ply_spacing(),far=0;
    for(int i=0;i<8;i++){
        Vector3 q=tree_show_warped(p.warp,v3(i&1?1.5f:-1.5f,i&2?1.f:-1.f,i&4?zmax:0));
        float d=Vector3Distance(q,v.camera.position);if(d>far)far=d;
    }
    v.far=far*1.02f+1;v.near=Clamp(v.far*1e-7f,1e-4f,.01f); /* lines are not depth-tested: only clipping needs the planes */
    return v;
}
static Matrix tree_show_mvp(const TreeShowView *v,int width,int height){
    Matrix view=MatrixLookAt(v->camera.position,v->camera.target,v->camera.up);
    Matrix projection=MatrixPerspective(v->camera.fovy*DEG2RAD,(double)width/height,v->near,v->far);
    return MatrixMultiply(view,projection);
}

/* ---- The segments' line program: tree_max_vs (the warp, the MAX_EDGES cut by the distance
 * from the camera with its fade band, FADE, the prune points' size cap) plus two rules.
 * showFar: a line past the cut is drawn at this brightness instead of dropped (the fly-by's
 * sweep window; 1 the replay: no cut). As in tree_max_vs a line is cut by its child end's keep
 * (lineKeep, flat: the child is the provoking vertex) in the fragment shader, never by moving one
 * vertex away: its two ends lie at different distances. Only the search order (the same for
 * both ends) drops whole lines. showEdge, the replay's search order: gl_VertexID>>1 numbers
 * the line in its vertex array (an indexed draw passes the index); an iteration's lines are
 * stored in node-id order, and the recorder numbers a node's children together when it
 * expands the node, in the order it searches them, so node ids follow the search: every
 * family is numbered after all families expanded before it (checked on the Mac's opening
 * session, 3.7 M nodes: no exception). Lines numbered from showEdge.x on are not drawn yet;
 * those up to 1/showEdge.y below it form the search's bright frontier (.z: how far their
 * colour goes to white, .w: extra brightness). */
static const char *tree_show_vs=
    "in vec3 vertexPosition;in vec4 vertexColor;layout(location=12) in vec4 vertexDetail;layout(location=13) in vec3 vertexNext;uniform mat4 mvp;uniform vec2 focusCenter;uniform vec2 focusScale;\n"
    "uniform float front;uniform float plySpacing;uniform float depthScale;uniform float detailGain;uniform float layerOpacity;\n"
    "uniform float revealLimit;uniform vec3 pointSize;uniform vec4 detailBand;uniform vec3 eyePosition;uniform vec4 maxExtra;uniform vec4 showEdge;uniform float showFar;\n"
    "flat out vec3 lineColor;out float lineAlpha;flat out float lineKeep;out float plyDepth;\n"
    "#ifndef POINT_PASS\nflat out float lineBack;\n#endif\n"
    TREE_BACK_GLSL
    "vec3 warp(vec3 v){v.xy=(v.xy-focusCenter)*focusScale;v.z=front+(v.z-front)*depthScale;return v;}\n"
    "void main(){vec3 p=warp(vertexPosition);vec4 clip=mvp*vec4(p,1.0);\n"
    "plyDepth=vertexPosition.z/plySpacing;\n"
    /* the keep by the child end's distance at both ends (a line's parent reads its child as vertexNext), so the flat
     * lineKeep is the child's whichever end provokes; the fog by each end's own */
    "#ifdef POINT_PASS\nvec3 q=p;\n#else\nvec3 q=(gl_VertexID&1)!=0?p:warp(vertexNext);\n#endif\n"
    "float d=distance(p,eyePosition);float keep=max(clamp((detailBand.x-distance(q,eyePosition))*detailBand.y,0.0,1.0),showFar);\n"
    "float fog=1.0/(1.0+detailBand.z*max(0.0,d-detailBand.w));\n"
    "float behind=showEdge.x-float(gl_VertexID>>1);float glow=behind>0.0&&showEdge.y>0.0?clamp(1.0-behind*showEdge.y,0.0,1.0):0.0;\n"
    "lineColor=mix(vertexColor.rgb,vec3(1.0,.96,.80),glow*showEdge.z);lineKeep=keep;\n"
    "#ifdef POINT_PASS\n"
    "float size=clamp(pointSize.x/clip.w,pointSize.y,pointSize.z);\n"
    "if(maxExtra.x>0.0&&vertexDetail.x<254.5){size=min(size,maxExtra.x*exp2(vertexDetail.x*.125-32.0)*maxExtra.y/max(clip.w,1e-6));\n"
    "if(size<1.0){float rank=(vertexDetail.z+vertexDetail.w*256.0+.5)*(1.0/65536.0),cover=size*size;keep*=clamp((cover-rank)/cover+.5,0.0,1.0);}}\n"
    "lineAlpha=min(.95,vertexColor.a*detailGain*5.0)*fog*layerOpacity*keep;gl_PointSize=max(size,1.0);\n"
    "bool hidden=keep<=0.0||behind<=0.0;\n"
    "#else\n"
    "lineAlpha=min(.9,vertexColor.a*detailGain*(1.0+glow*showEdge.w))*fog*layerOpacity;bool hidden=behind<=0.0;\n"
    "lineBack=(gl_VertexID&1)==0?backFade(clip,mvp*vec4(q,1.0),mvp[2]):0.0;\n" /* the parent end (the provoking vertex) measures the line */
    "#endif\n"
    "gl_Position=hidden?vec4(2.0,2.0,2.0,1.0):clip;}";
static TreeProgram tree_show_lines,tree_show_points;
static int tree_show_programs_state,tree_show_edge_loc[2],tree_show_far_loc[2];
static bool tree_show_programs_ready(void){
    if(!tree_show_programs_state){
        tree_show_programs_state=tree_line_shader.id&&tree_program_load_with(&tree_show_lines,false,tree_show_vs,tree_max_line_fs)&&
                                 tree_program_load_from(&tree_show_points,true,tree_show_vs)?1:-1;
        if(tree_show_programs_state>0)for(int k=0;k<2;k++){
            Shader s=k?tree_show_points.shader:tree_show_lines.shader;
            tree_show_edge_loc[k]=GetShaderLocation(s,"showEdge");tree_show_far_loc[k]=GetShaderLocation(s,"showFar");
        }else printf("Tree show: the segments' line shaders were rejected by this driver; the segments draw no lines.\n");
        fflush(stdout);
    }
    return tree_show_programs_state>0;
}

/* ---- Ranges of chunks to draw: lines [from,to) and prune points [pfrom,pto) of a chunk's
 * lists (TreeBlock: its lines in keep order: by keep rank alone in MAX_EDGES builds, keyed 2,
 * the default: an evenly spread subset of every family and corner; by the detail key, the
 * largest territories first, in tree.detail = 1 builds. Either way a prefix of every chunk is an
 * even thinning of the whole tree, and any window of it a sample spread over the chunk). */
typedef struct { int block,from,to,pfrom,pto; } TreeShowRange; /* block: index, | 1<<30 for the context's set */
typedef struct { int first[16],count[16],total,capacity; TreeShowRange *ranges; } TreeShowList; /* ranges: kept across frames */
static void tree_show_list_clear(TreeShowList *list){memset(list->first,0,sizeof(list->first));memset(list->count,0,sizeof(list->count));list->total=0;}
static bool tree_show_push(TreeShowList *list,int block,int from,int to,int pfrom,int pto){
    if(to<=from&&pto<=pfrom)return true;
    if(list->total>=list->capacity){
        int capacity=list->capacity?list->capacity*2:8192;
        TreeShowRange *grown=realloc(list->ranges,(size_t)capacity*sizeof(*grown));if(!grown)return false;
        list->ranges=grown;list->capacity=capacity;
    }
    list->ranges[list->total++]=(TreeShowRange){block,from,to,pfrom,pto};return true;
}
/* The prefix of a chunk that holds `keep` of its lines: whole bins, the smallest that do. */
static int tree_show_prefix_bin(const TreeBlock *b,float keep){
    if(keep>=1)return TREE_BLOCK_BINS;
    if(keep<=0)return 0;
    float want=keep*b->edge_at[TREE_BLOCK_BINS];int bin=1;
    while(bin<TREE_BLOCK_BINS&&b->edge_at[bin]<want)bin++;
    return bin;
}
/* Every chunk of the layers in view: the prefix of its keep order that holds its share (lists[i]
 * for layer i). A layer with a budget (lines > 0) shares it out by level: every level keeps at
 * least 4 % of the budget's lines (all of a small level: the root's moves and their replies cost
 * little and carry the tree's shape), the levels that hold the most share the rest evenly; else
 * every chunk keeps `keep`. */
typedef struct { TreeDraw draw; float keep,reveal,frontier,far,lines; } TreeShowLayer; /* far: showFar; lines: THIN budget */
static int *tree_show_seen;static int tree_show_seen_capacity;
static double tree_show_kept[16]; /* lines each layer kept, from the last tree_show_prefix_list */
static double tree_show_prefix_list(const TreeShowLayer *layers,int n,const TreeCull *cull,TreeShowList *list,double *in_view){
    static double per_level[16][TREE_LOD_LEVELS];static float keep[16][TREE_LOD_LEVELS];
    memset(per_level,0,sizeof(per_level));int seen=0;
    for(int i=0;i<n&&i<16;i++){
        const TreeDraw *d=&layers[i].draw;const TreeBlockSet *set=&tree_block_sets[d->context];
        if(d->gain<=0||d->opacity<=0||!set->ready||!set->chunked)continue;
        if(layers[i].lines<=0&&layers[i].keep<=0)continue;
        for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++)
        for(int gi=set->iteration_group_first[iteration];gi<set->iteration_group_first[iteration]+set->iteration_groups[iteration];gi++){
            const TreeChunkGroup *g=&set->groups[gi];
            int view=tree_box_test_z(g->x0,g->y0,g->x1,g->y1,g->z0,g->z1,cull);if(!view)continue;
            for(int j=g->first;j<g->first+g->count;j++){
                const TreeBlock *b=&set->blocks[j];int all=b->edge_at[TREE_BLOCK_BINS];if(!all)continue;
                if(view==1&&!tree_box_test_z(b->x0,b->y0,b->x1,b->y1,b->z0,b->z1,cull))continue;
                if(seen>=tree_show_seen_capacity){
                    int capacity=tree_show_seen_capacity?tree_show_seen_capacity*2:8192;
                    int *grown=realloc(tree_show_seen,(size_t)capacity*sizeof(*grown));if(!grown)goto counted;
                    tree_show_seen=grown;tree_show_seen_capacity=capacity;
                }
                tree_show_seen[seen++]=j|(d->context?1<<30:0)|(i<<26);
                per_level[i][b->level<TREE_LOD_LEVELS?b->level:TREE_LOD_LEVELS-1]+=all;
                if(in_view)*in_view+=all;
            }
        }
    }
counted:
    for(int i=0;i<n&&i<16;i++){
        for(int p=0;p<TREE_LOD_LEVELS;p++)keep[i][p]=layers[i].keep;
        double budget=layers[i].lines;if(budget<=0)continue;
        double floor_lines=fmax(200,.04*budget),lo=0,hi=1;
        for(int step=0;step<24;step++){ /* the even share f of the big levels: bisection */
            double f=.5*(lo+hi),sum=0;
            for(int p=0;p<TREE_LOD_LEVELS;p++)if(per_level[i][p]>0)sum+=per_level[i][p]*fmin(1,fmax(f,floor_lines/per_level[i][p]));
            if(sum>budget)hi=f;else lo=f;
        }
        for(int p=0;p<TREE_LOD_LEVELS;p++)keep[i][p]=per_level[i][p]>0?(float)fmin(1,fmax(lo,floor_lines/per_level[i][p])):1;
    }
    double kept=0;
    for(int i=0;i<16;i++)tree_show_kept[i]=0;
    for(int i=0;i<n&&i<16;i++){list->first[i]=list->total;list->count[i]=0;}
    for(int i=0;i<n&&i<16;i++){
        list->first[i]=list->total;
        for(int k=0;k<seen;k++){
            if(((tree_show_seen[k]>>26)&15)!=i)continue;
            int block=tree_show_seen[k]&~(15<<26);const TreeBlock *b=&tree_block_sets[block>>30].blocks[block&0x3fffffff];
            int bin=tree_show_prefix_bin(b,keep[i][b->level<TREE_LOD_LEVELS?b->level:TREE_LOD_LEVELS-1]);
            if(!tree_show_push(list,block,0,b->edge_at[bin],0,b->point_at[bin]))break;
            kept+=b->edge_at[bin];tree_show_kept[i]+=b->edge_at[bin];
        }
        list->count[i]=list->total-list->first[i];
    }
    return kept;
}
/* A list's ranges for layer i through the segments' programs, neighbouring ranges merged. */
static GLsizei *tree_show_counts;static const void **tree_show_offsets;static int tree_show_count_capacity;
static void tree_show_draw_list(const TreeDraw *d,int i,const TreeShowList *list){
    TreeBlockSet *set=&tree_block_sets[d->context];int items=i<16?list->count[i]:0;
    if(!items||!set->ready)return;
    if(2*items+2>tree_show_count_capacity){
        int capacity=2*items+2;GLsizei *counts=realloc(tree_show_counts,(size_t)capacity*sizeof(*counts));
        if(counts)tree_show_counts=counts;
        const void **offsets=realloc(tree_show_offsets,(size_t)capacity*sizeof(*offsets));
        if(offsets)tree_show_offsets=offsets;
        if(!counts||!offsets)return;
        tree_show_count_capacity=capacity;
    }
    GLsizei *line_counts=tree_show_counts,*point_counts=tree_show_counts+items+1;
    const void **line_at=tree_show_offsets,**point_at=tree_show_offsets+items+1;
    int lines=0,points=0;size_t line_end=0,point_end=0;
    for(int k=list->first[i];k<list->first[i]+items;k++){
        const TreeShowRange *r=&list->ranges[k];const TreeBlock *b=&set->blocks[r->block&0x3fffffff];
        if(r->to>r->from){
            size_t at=(size_t)(b->first+r->from)*2;
            if(lines&&line_end==at)line_counts[lines-1]+=(r->to-r->from)*2;
            else{line_at[lines]=(const void*)(at*sizeof(unsigned));line_counts[lines++]=(r->to-r->from)*2;}
            line_end=at+(size_t)(r->to-r->from)*2;
        }
        if(r->pto>r->pfrom){
            size_t at=(size_t)(b->point_first+r->pfrom);
            if(points&&point_end==at)point_counts[points-1]+=r->pto-r->pfrom;
            else{point_at[points]=(const void*)(at*sizeof(unsigned));point_counts[points++]=r->pto-r->pfrom;}
            point_end=at+(size_t)(r->pto-r->pfrom);
        }
    }
    if(lines){
        rlEnableShader(tree_show_lines.shader.id);
        rlSetUniform(tree_show_lines.gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_show_lines.opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->line_ebo);glMultiDrawElements(GL_LINES,line_counts,GL_UNSIGNED_INT,line_at,lines);
    }
    if(points){
        rlEnableShader(tree_show_points.shader.id);
        rlSetUniform(tree_show_points.gain,&d->gain,SHADER_UNIFORM_FLOAT,1);rlSetUniform(tree_show_points.opacity,&d->opacity,SHADER_UNIFORM_FLOAT,1);
        rlEnableVertexBufferElement(set->point_ebo);glMultiDrawElements(GL_POINTS,point_counts,GL_UNSIGNED_INT,point_at,points);
    }
    rlEnableVertexBufferElement(set->prune_ebo); /* what the vertex array held */
}

/* ---- The edge pass of a segment's frame.
 * FLY-BY (rule MAX): the MAX_EDGES rule (lines in view, the farthest cut first past the share,
 * the cut's fade band, FADE) through tree_show_flyby_plan, and a window: `window` of every
 * chunk's list in view, at a place in it that sweeps with the fly-by's time, is drawn whatever
 * its distance (at showFar brightness past the cut), so the whole tree is always there and every
 * line comes up in turn while the camera's neighbourhood is drawn in full. The two passes split
 * each chunk's list, so no line is drawn twice.
 * REPLAY (rule THIN): every chunk in view keeps its layer's share of its lines (by level:
 * tree_show_prefix_list), no distance cut, and the search order of showEdge. */
enum { TREE_SHOW_MAX, TREE_SHOW_THIN };
typedef struct { double total,in_view,budget,drawn; float cpu_ms,cut_share,record_ms; int deepest,ranges; } TreeShowStats; /* record_ms: the picks' record (tree_pick_last) */
static TreeShowStats tree_show_stats;
static TreeShowList tree_show_near,tree_show_window_list;
/* The presented depth, and the lines of the flight's last frame: every loaded depth's union
 * and the presented depth's own lines (what MAX_EDGES is a share of). */
static int tree_show_iteration(void){return tree_available_iteration(tree_replay_limit);}
static long tree_show_layer_lines(void){
    long total=0;int deepest=trace.deepest<64?trace.deepest:64;
    for(int d=1;d<=deepest;d++)total+=tree_context_edges[d];
    return total+tree_iteration_edges[tree_show_iteration()];
}
/* The fly-by's MAX_EDGES plan. The rule is tree_max_plan's (the lines in view, nearest child
 * end first, cut past MAX_EDGES with a fade band of 10 % of it, FADE over the distances
 * drawn), but it counts by chunk, not by line: a chunk's lines are spread evenly over the
 * distances its box spans (from the camera: the nearest point of the box of its child ends to
 * the farthest corner), times the share of its box on screen when it crosses the edge of the
 * view, added to a histogram of log distance as a difference array (constant time a chunk).
 * tree_max_plan tests every line of a chunk that crosses the view one by one: from the side
 * and inside the tree that is up to a million lines, 3-8 ms a frame on the Mac, too much for
 * the Pi 5. Here the count is within a few percent there (some tens at worst); the shader's
 * cut is exact per line. The window's lines are a share of MAX_EDGES too (the cut's budget is
 * the rest). */
typedef struct { int block; float dmin,dmax,lines; } TreeShowNear; /* lines: spread over dmin..dmax (0: sampled instead) */
#define TREE_SHOW_SAMPLES 6
#define TREE_SHOW_SAMPLE_CAPACITY 131072
static Vector2 tree_show_sample[TREE_SHOW_SAMPLE_CAPACITY]; /* distance, lines it stands for */
static TreeShowNear *tree_show_candidates;static int tree_show_candidate_capacity;
#define TREE_SHOW_BINS 512
static double tree_show_hist[TREE_SHOW_BINS+1];
/* The window of a chunk's list the fly-by's sweep shows at `phase` (0..1): lines [*from, *from +
 * *size), wrapping past the end. */
static void tree_show_window(int all,float window,float phase,int *from,int *size){
    int n=(int)ceilf(window*all);if(n>all)n=all;if(n<0)n=0;
    int at=(int)floorf(phase*all);at%=all>0?all:1;if(at<0)at+=all;
    *from=at;*size=n;
}
static void tree_show_flyby_plan(const TreeShowLayer *layers,int count,TreeFocus f,Camera3D c,Matrix m,const TreeCull *cull,float share,float window,float phase,float fade,float band[4],int width,int height){
    (void)width;(void)height;
    float ds=tree_depth_scale(f),spacing=tree_ply_spacing();Vector3 eye=c.position;
    int candidates=0,samples=0;double in_view=0,dlo=INFINITY,dhi=0,window_lines=0;
    for(int i=0;i<count&&i<16;i++){
        const TreeDraw *d=&layers[i].draw;
        const TreeBlockSet *set=&tree_block_sets[d->context];const TreeVertex *vertices=tree_cpu_vertices[d->context];
        if(d->gain<=0||d->opacity<=0||!set->ready||!set->chunked)continue;
        for(int iteration=d->first;iteration<=d->last&&iteration<65;iteration++)
        for(int gi=set->iteration_group_first[iteration];gi<set->iteration_group_first[iteration]+set->iteration_groups[iteration];gi++){
            const TreeChunkGroup *g=&set->groups[gi];
            int view=tree_box_test_z(g->x0,g->y0,g->x1,g->y1,g->z0,g->z1,cull);if(!view)continue;
            for(int j=g->first;j<g->first+g->count;j++){
                const TreeBlock *b=&set->blocks[j];int all=b->edge_at[TREE_BLOCK_BINS];if(!all)continue;
                int chunk_view=view==2?2:tree_box_test_z(b->x0,b->y0,b->x1,b->y1,b->z0,b->z1,cull);if(!chunk_view)continue;
                int size=(int)fminf((float)all,ceilf(window*all));
                /* the box of its child ends, warped */
                float pz1=b->z1,pz0=fminf(b->z1,fmaxf(b->z0+spacing,b->level*spacing));
                float xa=(b->x0-f.center.x)*f.scale.x,xb=(b->x1-f.center.x)*f.scale.x,ya=(b->y0-f.center.y)*f.scale.y,yb=(b->y1-f.center.y)*f.scale.y;
                float za=f.front+(pz0-f.front)*ds,zb=f.front+(pz1-f.front)*ds;
                float lx=fminf(xa,xb),hx=fmaxf(xa,xb),ly=fminf(ya,yb),hy=fmaxf(ya,yb),lz=fminf(za,zb),hz=fmaxf(za,zb);
                float nx=Clamp(eye.x,lx,hx)-eye.x,ny=Clamp(eye.y,ly,hy)-eye.y,nz=Clamp(eye.z,lz,hz)-eye.z;
                float fx=fmaxf(fabsf(lx-eye.x),fabsf(hx-eye.x)),fy=fmaxf(fabsf(ly-eye.y),fabsf(hy-eye.y)),fz=fmaxf(fabsf(lz-eye.z),fabsf(hz-eye.z));
                /* A chunk across the edge of the view: TREE_SHOW_SAMPLES of its lines (spread over its
                 * list, which is in keep order: no spatial pattern) tested exactly, for the share on
                 * screen and where in distance those lie. */
                float on=1;int sampled=0;
                if(chunk_view==1&&vertices&&set->lines){
                    int in=0;
                    for(int k=0;k<TREE_SHOW_SAMPLES;k++){
                        unsigned vi=set->lines[2*((size_t)b->first+(size_t)((k+.5f)*all/TREE_SHOW_SAMPLES))];const TreeVertex *ends=&vertices[vi];
                        float w[2][4],px=0,py=0,pz=0;
                        for(int e=0;e<2;e++){
                            float x=(ends[e].x-f.center.x)*f.scale.x,y=(ends[e].y-f.center.y)*f.scale.y,z=f.front+(ends[e].z-f.front)*ds;
                            if(e){px=x;py=y;pz=z;}
                            w[e][0]=m.m0*x+m.m4*y+m.m8*z+m.m12;w[e][1]=m.m1*x+m.m5*y+m.m9*z+m.m13;w[e][2]=m.m2*x+m.m6*y+m.m10*z+m.m14;w[e][3]=m.m3*x+m.m7*y+m.m11*z+m.m15;
                        }
                        if(!tree_max_segment_in_view(w[0],w[1],cull->mx,cull->my))continue;
                        float dd=sqrtf((px-eye.x)*(px-eye.x)+(py-eye.y)*(py-eye.y)+(pz-eye.z)*(pz-eye.z));
                        if(samples>=TREE_SHOW_SAMPLE_CAPACITY)break;
                        tree_show_sample[samples++]=(Vector2){dd,(float)all/TREE_SHOW_SAMPLES};in++;dlo=fmin(dlo,dd);dhi=fmax(dhi,dd);
                    }
                    on=(float)in/TREE_SHOW_SAMPLES;sampled=1; /* (still a candidate: the shader decides line by line) */
                }
                if(candidates>=tree_show_candidate_capacity){
                    int capacity=tree_show_candidate_capacity?tree_show_candidate_capacity*2:8192;
                    TreeShowNear *grown=realloc(tree_show_candidates,(size_t)capacity*sizeof(*grown));if(!grown)goto counted;
                    tree_show_candidates=grown;tree_show_candidate_capacity=capacity;
                }
                TreeShowNear *cand=&tree_show_candidates[candidates++];
                cand->block=j|(d->context?1<<30:0)|(i<<26);cand->dmin=sqrtf(nx*nx+ny*ny+nz*nz);cand->dmax=sqrtf(fx*fx+fy*fy+fz*fz);cand->lines=sampled?0:all*on;
                in_view+=all*on;window_lines+=size*on;
                if(!sampled){dlo=fmin(dlo,cand->dmin);dhi=fmax(dhi,cand->dmax);}
            }
        }
counted:;
    }
    double total=(double)tree_show_layer_lines(),budget=share*total*(1-Clamp(window/fmaxf(share,1e-9f),0,.9f)),cut=INFINITY,band_lo=0,outer=INFINITY;
    if(in_view>budget&&dhi>0){
        double floor_d=fmax(dhi*1e-6,1e-4),l0=log(fmax(dlo,floor_d)),l1=log(dhi)+1e-9,scale=TREE_SHOW_BINS/fmax(l1-l0,1e-9);
        memset(tree_show_hist,0,sizeof(tree_show_hist));
        /* each chunk's lines spread evenly in distance: its first and last bins take the parts of
         * them they hold, the bins between a density (lines a unit of distance) through a
         * difference array, times each bin's width (constant time a chunk) */
        static double density[TREE_SHOW_BINS+1];memset(density,0,sizeof(density));
        #define TREE_SHOW_EDGE(k) exp(l0+(k)/scale)
        for(int k=0;k<candidates;k++){
            const TreeShowNear *cand=&tree_show_candidates[k];
            double a=fmax(cand->dmin,floor_d),b=fmax(cand->dmax,a);
            int b0=(int)Clamp((float)((log(a)-l0)*scale),0,TREE_SHOW_BINS-1),b1=(int)Clamp((float)((log(b)-l0)*scale),0,TREE_SHOW_BINS-1);
            if(!(cand->lines>0))continue;
            if(b0==b1||!(b>a)){tree_show_hist[b0]+=cand->lines;continue;}
            double per=cand->lines/(b-a);
            tree_show_hist[b0]+=per*(TREE_SHOW_EDGE(b0+1)-a);tree_show_hist[b1]+=per*(b-TREE_SHOW_EDGE(b1));
            if(b1>b0+1){density[b0+1]+=per;density[b1]-=per;}
        }
        for(int k=0;k<samples;k++)tree_show_hist[(int)Clamp((float)((log(fmax(tree_show_sample[k].x,floor_d))-l0)*scale),0,TREE_SHOW_BINS-1)]+=tree_show_sample[k].y;
        for(int k=1;k<TREE_SHOW_BINS;k++)density[k]+=density[k-1];
        for(int k=0;k<TREE_SHOW_BINS;k++)tree_show_hist[k]+=density[k]*(TREE_SHOW_EDGE(k+1)-TREE_SHOW_EDGE(k));
        #undef TREE_SHOW_EDGE
        double half=fmin(budget*TREE_MAX_BAND*.5,in_view-budget),targets[3]={budget-half,budget,budget+half},found[3];
        for(int q=0;q<3;q++){
            double acc=0;found[q]=dhi;
            for(int k=0;k<TREE_SHOW_BINS;k++){
                if(acc+tree_show_hist[k]>=targets[q]){double frac=tree_show_hist[k]>0?(targets[q]-acc)/tree_show_hist[k]:0;found[q]=exp(l0+(k+frac)/scale);break;}
                acc+=tree_show_hist[k];
            }
        }
        band_lo=found[0];cut=found[1];outer=fmax(found[2],cut);
        if(budget<1)cut=outer=band_lo=0;
    }
    band[0]=isinf(outer)?1e30f:(float)outer;band[1]=isinf(outer)?1:(float)(1/fmax(outer-band_lo,fmax(outer,1)*1e-6));
    double fade_far=isinf(cut)?dhi:outer,fade_near=isinf(dlo)?0:dlo;
    band[2]=fade_far>fade_near?(float)(4*fade/(fade_far-fade_near)):0;band[3]=(float)fade_near;
    /* The two passes, in the layers' order. A chunk wholly inside the cut: the near pass draws all
     * of it (one range, merged with its neighbours'). One wholly past it: only its window. One
     * across it: its window, and the near pass the rest of its lines and every prune point (the
     * window's lines go without theirs). */
    for(int i=0;i<count&&i<16;i++){
        tree_show_near.first[i]=tree_show_near.total;tree_show_window_list.first[i]=tree_show_window_list.total;
        for(int k=0;k<candidates;k++){
            const TreeShowNear *cand=&tree_show_candidates[k];if(((cand->block>>26)&15)!=i)continue;
            int block=cand->block&~(15<<26);const TreeBlock *b=&tree_block_sets[block>>30].blocks[block&0x3fffffff];
            int all=b->edge_at[TREE_BLOCK_BINS],points=b->point_at[TREE_BLOCK_BINS],from,size;tree_show_window(all,window,phase,&from,&size);
            if(cand->dmax<outer||!size){
                if(cand->dmin<outer&&!tree_show_push(&tree_show_near,block,0,all,0,points))break;
                continue;
            }
            int end=from+size<all?from+size:all,wrap=from+size-end;
            if(!tree_show_push(&tree_show_window_list,block,from,end,0,0)||!tree_show_push(&tree_show_window_list,block,0,wrap,0,0))break;
            if(cand->dmin<outer&&(!tree_show_push(&tree_show_near,block,wrap,from,0,points)||!tree_show_push(&tree_show_near,block,end,all,0,0)))break;
        }
        tree_show_near.count[i]=tree_show_near.total-tree_show_near.first[i];tree_show_window_list.count[i]=tree_show_window_list.total-tree_show_window_list.first[i];
    }
    double span=dhi-(isinf(dlo)?0:dlo);
    tree_show_stats.total=total;tree_show_stats.in_view=in_view;tree_show_stats.budget=share*total;
    tree_show_stats.drawn=fmin(in_view,budget)+window_lines;
    tree_show_stats.cut_share=isinf(cut)?1:span>0?Clamp((float)((cut-dlo)/span),0,1):1;
}
static void tree_show_edges(const TreeShowLayer *layers,int n,const TreeShowView *v,int width,int height,int rule,float share,float window,float sweep,float point_depth,float fade){
    double cpu=tree_thread_seconds();
    memset(&tree_show_stats,0,sizeof(tree_show_stats));
    if(!tree_uploaded||!tree_line_shader.id||!tree_show_programs_ready())return;
    TreeTuning q=tree_tuning(false);q.max_edges=Clamp(share,0,1);q.fade=fade;
    const TreeFocus f=v->warp;const Camera3D c=v->camera;
    Matrix mvp=tree_show_mvp(v,width,height);
    float spacing=tree_ply_spacing(),ds=tree_depth_scale(f),line_px=fmaxf(1,q.edge_px);
    bool wide=tree_wide_lines(line_px);if(!wide)line_px=1;
    TreeCull cull={mvp,f.center.x,f.center.y,f.scale.x,f.scale.y,f.front,ds,spacing,12.f/width,12.f/height,1e9f,0,false};
    int count=n<16?n:16;TreeDraw draws[16];for(int i=0;i<count;i++)draws[i]=layers[i].draw;
    bool chunked=tree_block_sets[0].ready&&tree_block_sets[0].chunked&&(!tree_context_count||(tree_block_sets[1].ready&&tree_block_sets[1].chunked));
    float band[4]={1e30f,1,0,0},eye[3]={c.position.x,c.position.y,c.position.z};
    tree_show_list_clear(&tree_show_near);tree_show_list_clear(&tree_show_window_list);
    if(chunked&&rule==TREE_SHOW_MAX){
        tree_show_flyby_plan(layers,count,f,c,mvp,&cull,share,window,sweep,fade,band,width,height);
    }else if(chunked){
        double in_view=0;tree_show_stats.drawn=tree_show_prefix_list(layers,count,&cull,&tree_show_window_list,&in_view);
        tree_show_stats.in_view=in_view;tree_show_stats.cut_share=1;
    }
    tree_show_stats.ranges=tree_show_near.total+tree_show_window_list.total;
    /* What this frame draws, for the picks (tree_pick_last: the inspector, the free camera's wheel): the
     * near pass under the cut, the fly-by's sweep window at its floor brightness, the replay's lists up
     * to each layer's place in the search order. */
    double record_started=tree_thread_seconds();
    float back[4];tree_back_rule(c,back); /* lines that run backwards on screen fade (tree.back_fade) */
    tree_pick_begin(f,c,mvp,width,height,v->near);tree_pick_back(back);
    if(rule==TREE_SHOW_MAX)tree_pick_distance(c.position,band[0],band[1]);
    for(int i=0;i<count;i++)tree_pick_layer(draws[i].context,draws[i].gain>0?draws[i].opacity:0,layers[i].reveal);
    for(int pass=0;pass<2&&chunked;pass++){
        const TreeShowList *list=pass?&tree_show_near:&tree_show_window_list;
        for(int i=0;i<count;i++){
            float floor=pass?0:rule==TREE_SHOW_MAX?layers[i].far:1;
            for(int k=list->first[i];k<list->first[i]+list->count[i];k++){const TreeShowRange *r=&list->ranges[k];tree_pick_range(r->block,r->from,r->to,i,floor);}
        }
    }
    tree_show_stats.record_ms=(float)((tree_thread_seconds()-record_started)*1e3);
    float point[3]={TREE_POINT_PX*point_depth,fminf(q.point_far,TREE_POINT_PX),TREE_POINT_PX};
    float extra[4]={q.point_fraction,height*.5f/tanf(c.fovy*DEG2RAD*.5f)*sqrtf(fabsf(f.scale.x*f.scale.y)),0,0};
    static float levels[TREE_LOD_LEVELS][4];
    rlDrawRenderBatchActive();rlDisableDepthTest();
    GLboolean point_size_enabled=glIsEnabled(GL_PROGRAM_POINT_SIZE);glEnable(GL_PROGRAM_POINT_SIZE);
    if(wide)rlSetLineWidth(line_px);
    const TreeProgram *programs[2]={&tree_show_lines,&tree_show_points};
    for(int k=0;k<2;k++){
        tree_program_frame_levels(programs[k],mvp,f,1e9f,0,point,(const float(*)[4])levels);
        rlSetUniform(programs[k]->band,band,SHADER_UNIFORM_VEC4,1);rlSetUniform(programs[k]->eye,eye,SHADER_UNIFORM_VEC3,1);
        rlSetUniform(programs[k]->extra,extra,SHADER_UNIFORM_VEC4,1);
    }
    tree_program_back(&tree_show_lines,back,width*.5f,height*.5f);
    glProvokingVertex(GL_FIRST_VERTEX_CONVENTION); /* lineBack: the parent end's; lineKeep is the child's at both ends */
    for(int pass=0;pass<2;pass++){
        const TreeShowList *list=pass?&tree_show_near:&tree_show_window_list;
        for(int i=0;i<count;i++){
            const TreeDraw *d=&draws[i];if(d->gain<=0||d->opacity<=0)continue;
            /* (finite: a uniform at infinity times 0 would be NaN, which drivers clamp differently) */
            float edge[4]={layers[i].reveal<1e30f?layers[i].reveal:1e30f,layers[i].frontier>0?1.f/layers[i].frontier:0,.8f,2.5f},far=pass?0:rule==TREE_SHOW_MAX?layers[i].far:1;
            for(int k=0;k<2;k++){rlEnableShader(programs[k]->shader.id);rlSetUniform(tree_show_edge_loc[k],edge,SHADER_UNIFORM_VEC4,1);rlSetUniform(tree_show_far_loc[k],&far,SHADER_UNIFORM_FLOAT,1);}
            rlEnableVertexArray(d->context?tree_context_vao:tree_vao);
            if(chunked)tree_show_draw_list(d,i,list);
            else if(pass==0)tree_fast_draw_with(d,&tree_show_lines,&tree_show_points); /* geometry without chunks: every line of the layer */
        }
    }
    glProvokingVertex(GL_LAST_VERTEX_CONVENTION);
    rlDisableVertexArray();rlDisableShader();
    if(wide)rlSetLineWidth(1);
    if(!point_size_enabled)glDisable(GL_PROGRAM_POINT_SIZE);
    rlEnableDepthTest();
    tree_show_stats.cpu_ms=(float)((tree_thread_seconds()-cpu)*1e3);
}

/* ---- The views of the segments ---------------------------------------------------------
 * The fly-by and the replay share one warp scale (TREE_SHOW_SCALE layout units to one warped
 * unit across the root territory, so the tree is 900 x 600 wide), which makes the tree long
 * and slender from the side (the main search's plies are 192 apart: depth 10 is 1920 long,
 * quiescence reaches further) and lets the camera stay in one world from the fly-by into the
 * replay. Why not the flight's warp: it magnifies one point (the PV) by up to 10^5 and
 * squeezes depth by .55^ply, which from the side is a flat sheet. */
#define TREE_SHOW_SCALE 300.0f
static TreeShowWarp tree_show_side_warp(void){return(TreeShowWarp){{0,0},{TREE_SHOW_SCALE,TREE_SHOW_SCALE},0,1};}
/* The flight's last frame as a pose: tree_focus at the end of the flight and tree_camera's live
 * camera, without the manual offsets (the pose they are applied to comes later, once). */
static TreeShowPose tree_show_flight_end(void){
    TreeFocus f=tree_focus((float)tree_total_duration());float ds=tree_depth_scale(f),lift=tree_camera_height()*ds;
    return(TreeShowPose){{f.center,f.scale,f.front,ds},v3(0,lift,f.front),v3(0,lift,f.front+(f.ply*tree_ply_spacing()-f.front)*ds),v3(0,1,0),50};
}
static float tree_show_main_end(void){return fmaxf(2,(float)trace.deepest)*tree_ply_spacing();} /* raw z of the deepest main-search ply */
/* FLY-BY, 15 s. 0-3 s: a powers-of-ten pull-out from the flight's last frame (camera on the
 * best line's leaf, looking down the depth axis): the warp's magnification and depth squeeze
 * relax to the side warp while the camera backs away, turns 90 degrees to the side and the
 * aim moves from the leaf to the tree's middle: the whole tree side on, root to the left
 * (held to 4.3 s). Then two loops around the depth axis (the camera rolls about it, so the
 * axis stays across the screen): down past the root end, into the tree and along it through
 * the main search's plies, looking sideways and a little ahead, out past the deepest ones.
 * 12.5-15 s: up and around to the replay's first view, looking down on the root. The path is
 * a Catmull-Rom curve through keys of (time, angle around the axis, place along it, distance
 * from it, look-ahead), lengths in units of the main search's depth. */
#define TREE_SHOW_PULL 3.0f
#define TREE_SHOW_LOOPS_END 12.5f
static float tree_show_overview_distance(void){return 2.6f*TREE_SHOW_SCALE*1.5f/tanf(25*DEG2RAD);}
typedef struct { float t,angle,z,radius,lead; } TreeShowKey;
static const TreeShowKey tree_show_keys[]={
    { 3.0f,-.55f, .45f,1.05f, .12f},  /* the overview: side on, from 30 degrees above, a little from the root's end */
    { 4.3f,-.40f, .45f, .95f, .10f},  /* held, drifting in */
    { 5.6f, 1.40f, .02f, .40f, .15f},  /* down to the root end */
    { 7.4f, 4.20f, .45f, .14f, .15f},  /* the first loop, forward near the axis: the opening plies, the bulk */
    { 9.2f, 7.70f, .95f, .18f, .10f},  /* ...to the deepest main plies */
    {10.9f,10.40f, .70f, .30f,-.12f},  /* the second loop, back through the bulk on an outer ring */
    {12.5f,12.40f, .30f, .45f,-.10f},  /* towards the root, upright again */
};
#define TREE_SHOW_KEYS ((int)(sizeof(tree_show_keys)/sizeof(tree_show_keys[0])))
static float tree_show_spline(float p0,float p1,float p2,float p3,float u){ /* Catmull-Rom between p1 and p2 */
    return .5f*((2*p1)+(-p0+p2)*u+(2*p0-5*p1+4*p2-p3)*u*u+(-p0+3*p1-3*p2+p3)*u*u*u);
}
static void tree_show_loop_pose(float t,Vector3 *position,Vector3 *target,Vector3 *up){
    float main_end=tree_show_main_end();int k=0;
    t=Clamp(t,tree_show_keys[0].t,tree_show_keys[TREE_SHOW_KEYS-1].t);
    while(k<TREE_SHOW_KEYS-2&&t>=tree_show_keys[k+1].t)k++;
    const TreeShowKey *a=&tree_show_keys[k>0?k-1:0],*b=&tree_show_keys[k],*c=&tree_show_keys[k+1],*d=&tree_show_keys[k+2<TREE_SHOW_KEYS?k+2:k+1];
    float u=(t-b->t)/(c->t-b->t);
    float angle=PI+tree_show_spline(a->angle,b->angle,c->angle,d->angle,u);
    float z=tree_show_spline(a->z,b->z,c->z,d->z,u)*main_end;
    float radius=fmaxf(.02f,tree_show_spline(a->radius,b->radius,c->radius,d->radius,u))*main_end;
    float lead=tree_show_spline(a->lead,b->lead,c->lead,d->lead,u)*main_end;
    *position=v3(radius*cosf(angle),radius*sinf(angle),z);
    *target=v3(0,0,z+lead);
    *up=v3(sinf(angle),-cosf(angle),0);
}
static TreeShowPose tree_show_replay_pose(double replay_local,int depth_from,int depth_to,float progress);
static TreeShowPose tree_show_flyby_pose(float t){
    TreeShowWarp side=tree_show_side_warp();
    if(t<TREE_SHOW_PULL){
        TreeShowPose start=tree_show_flight_end();
        Vector3 loop_position,loop_target,loop_up;tree_show_loop_pose(TREE_SHOW_PULL,&loop_position,&loop_target,&loop_up);
        float u=t/TREE_SHOW_PULL;
        /* the leaf's sparse neighbourhood goes by fast, the tree's own scale slowly */
        float zoom=1-powf(1-u,2.2f),turn=tree_show_ease((u-.3f)/.6f),aim=tree_show_ease((u-.55f)/.45f);
        float lift0=start.target.y,d0=Vector3Distance(start.position,start.target),d1=Vector3Distance(loop_position,loop_target);
        /* the aim in the raw layout: the leaf, then the middle of the tree the overview looks at */
        Vector3 leaf=v3(start.warp.center.x,start.warp.center.y,(start.target.z-start.warp.front)/start.warp.depth+start.warp.front);
        Vector3 aim_raw=Vector3Lerp(leaf,v3(0,0,loop_target.z),aim);
        TreeShowPose p;p.warp=tree_show_warp_mix(start.warp,side,zoom);p.warp.center=(Vector2){aim_raw.x,aim_raw.y};
        p.target=tree_show_warped(p.warp,aim_raw);p.target.y+=lift0*(1-zoom);
        Vector3 dir=tree_show_unit(v3(0,0,-1),Vector3Normalize(Vector3Subtract(loop_position,loop_target)),turn);
        p.position=Vector3Add(p.target,Vector3Scale(dir,tree_show_loglerp(d0,d1,zoom)));
        p.up=tree_show_unit(Vector3Normalize(start.up),loop_up,turn);p.fovy=start.fovy;
        return p;
    }
    TreeShowPose loops={side,{0},{0},{0},50};
    tree_show_loop_pose(t,&loops.position,&loops.target,&loops.up);
    if(t<TREE_SHOW_LOOPS_END)return loops;
    TreeShowPose replay=tree_show_replay_pose(0,1,1,0);
    return tree_show_pose_mix(loops,replay,tree_show_ease((t-TREE_SHOW_LOOPS_END)/(TREE_SHOW_FLYBY_SECONDS-TREE_SHOW_LOOPS_END)));
}
/* REPLAY: a near top-down view (screen up = deeper). Two knobs, the originals giving the replay
 * as it was first made (config/quality.conf):
 *   tree.replay_tilt     degrees the view leans from straight down towards the root, about the
 *                        same target (original 28: the camera behind the root, looking 62 degrees
 *                        below the depth axis; 8: nearly straight down)
 *   tree.replay_advance  0..1, how much of the growth from depth to depth the camera follows
 *                        forward instead of squeezing the plies into the picture (original 0: the
 *                        camera stays put and the warp's depth scale fits plies 0..depth+.85 to the
 *                        picture, so each new depth pushes the plies below it down the screen; 1:
 *                        every depth keeps the last depth's ply spacing and the camera moves forward
 *                        one ply a depth). The depth scale is the last depth's fit times
 *                        (last / plies)^(1 - advance); the target moves along the depth axis so the
 *                        plies replayed so far end where the fit ends (the top of the picture); at
 *                        the last depth the picture is the fit's whatever the advance. */
#define TREE_SHOW_TILT_DEGREES 28.0f
static float tree_show_replay_fit(float plies){ /* depth scale at which plies 0..plies fill the picture's height */
    float height=2*tree_show_overview_distance()*.42f*tanf(25*DEG2RAD); /* the view's height at the tree */
    return height*.86f/fmaxf(1.5f,plies)/tree_ply_spacing();
}
static TreeShowPose tree_show_replay_pose(double replay_local,int depth_from,int depth_to,float progress){
    (void)replay_local;
    float plies=mixf((float)depth_from,(float)depth_to,tree_show_ease(progress))+.85f;
    float distance=tree_show_overview_distance()*.42f,tilt=Clamp(lab_quality("tree.replay_tilt",TREE_SHOW_TILT_DEGREES),-60,80)*DEG2RAD;
    float height=2*distance*tanf(25*DEG2RAD),depth=tree_show_replay_fit(plies);
    Vector3 target=v3(0,0,height*.43f); /* the root sits near the bottom of the picture */
    float advance=Clamp(lab_quality("tree.replay_advance",0),0,1);
    /* tree.replay_window (original 0: off): the user, 2026-11-18, "by the 2-3rd iteration [the root]
     * should be 90% of the way to the bottom of the screen, and it can go off and beyond the bottom
     * of the screen for the later iteration depths". Up to this many plies fill the picture from
     * 10 % above its bottom (the root) to 78 % (the newest level, under the caption); deeper replays
     * keep that ply spacing and the camera follows the newest level, so the root leaves the bottom.
     * The talk's hold on the whole search leaves it out (tree_show_fit_whole). */
    float window=tree_show_fit_whole?0:lab_quality("tree.replay_window",0);
    if(window>0){
        const float root_at=.10f,newest_at=.78f; /* fractions of the picture's height, from its bottom */
        float now=fmaxf(1.5f,plies),span=fminf(now,fmaxf(1.5f,window));
        depth=height*(newest_at-root_at)/span/tree_ply_spacing();
        target.z=now*tree_ply_spacing()*depth-height*(newest_at-.5f);
    }else if(advance>0){
        int list[65],n=tree_show_depth_list(list);
        float now=fmaxf(1.5f,plies),last=fmaxf(now,n?(float)list[n-1]+.85f:now);
        depth=tree_show_replay_fit(last)*powf(last/now,1-advance);
        target.z+=now*tree_ply_spacing()*depth-height*.86f; /* the plies' end where the fit puts it */
    }
    TreeShowWarp w={{0,0},{TREE_SHOW_SCALE,TREE_SHOW_SCALE},0,depth};
    Vector3 position=Vector3Add(target,v3(0,distance*cosf(tilt),-distance*sinf(tilt)));
    return(TreeShowPose){w,position,target,v3(0,0,1),50};
}

/* The replay's pose at a time of it (tree_show_at). */
static TreeShowPose tree_show_replay_pose_at(const TreeShowAt *at){
    int list[65];tree_show_depth_list(list);int k=at->index;
    return tree_show_replay_pose(at->local,k?list[k-1]:1,at->depth,k?(float)(at->depth_local/TREE_SHOW_DEPTH_SECONDS):1);
}
/* The camera and warp a segment draws at show time t with the manual offset: FLY-BY and REPLAY (false for the
 * flight and FINAL, which has no 3D scene). The free camera (tree_explore.inc) zooms, pans and frames in the
 * picture on screen with it. */
static bool tree_show_segment_view(double t,ViewOffset control,TreeShowView *v){
    if(!tree_uploaded)return false;
    TreeShowAt at=tree_show_at(t);
    if(at.segment==TREE_SHOW_FLYBY){*v=tree_show_view(tree_show_flyby_pose((float)at.local),control);return true;}
    if(at.segment==TREE_SHOW_REPLAY&&at.depths>0){*v=tree_show_view(tree_show_replay_pose_at(&at),control);return true;}
    return false;
}
static bool tree_show_is_final(double t){return tree_show_at(t).segment==TREE_SHOW_FINAL;}
/* The inspector's frame hook (tree_inspect.inc: hover, click, the selection's marks) in a segment's 3D mode,
 * after its edges: the lines it drew (tree_pick_last) and its best line's first pv_count nodes. */
static void tree_show_inspect(const TreeShowView *v,int width,int height,int pv_iteration,int pv_count){
    if(!tree_inspect_hook||pv_iteration<1||pv_iteration>64)return;
    TreeInspectFrame frame={v->warp,v->camera,tree_show_mvp(v,width,height),width,height,NULL,0,NULL,false,NULL,0,pv_iteration,1e9f,
                            tree_iteration_pv[pv_iteration],pv_count,false,tree_tuning(false).edge_px,
                            tree_pick_current(&tree_pick_last)?&tree_pick_last:NULL,v->near,false};
    tree_inspect_hook(&frame);
}

/* ---- Budgets. MAX_EDGES (the DETAIL panel's slider) bounds every segment, as a share of
 * the lines of the flight's last frame (the union of every loaded depth and the presented
 * depth's own lines); each segment has a ceiling of its own so the Mac stays fluid with the
 * slider at 100 %: tree.flyby_max_edges_pct (5) and tree.replay_max_edges_pct (15: on the
 * Mac the last depths' frames then take 4-7 ms of GPU; 30 % took 8-13 ms). The fly-by's
 * window is tree.flyby_window (0.4) of its share. */
static float tree_show_share(const char *ceiling,float original){
    float slider=tree_tuning(false).max_edges;
    /* With the level of detail (tree.detail 1, the Pis' default) the MAX_EDGES slider is hidden and
     * keeps its default, 1 % on the Pi: a sparse REPLAY. tree.show_detail1_pct stands in for it there
     * (original 0: the slider, as with tree.detail 2; config/quality.conf has 5, the Mac's MAX_EDGES default). */
    float stand_in=lab_quality("tree.show_detail1_pct",0);
    if(stand_in>0&&tree_detail_setting()<2)slider=Clamp(stand_in,.01f,100)/100.f;
    return fminf(slider,Clamp(lab_quality(ceiling,original),.01f,100)/100.f);
}
static void tree_show_note_stats(void){
    const TreeShowStats *s=&tree_show_stats;
    tree_detail_last=(TreeDetailStats){(long)s->drawn,(long)s->total,s->deepest,0,s->cpu_ms,(long)s->in_view,(long)s->budget,s->cut_share,2};
}
/* The best line of `iteration` in gold (its first `edges` lines, in the search's numbering:
 * a PV line is drawn once the replay has reached it; INT_MAX: all). */
static long tree_show_edge_number(int id){
    int d=trace.nodes[id].iteration;return tree_iteration_first[d]+(long)(id-trace.roots[d]-1);
}
static void tree_show_best_line(const TreeShowView *v,int iteration,double reveal,float opacity,int height){
    int count=tree_iteration_pv_count[iteration];if(count<2||opacity<=0)return;
    const int *pv=tree_iteration_pv[iteration];TreeShowWarp w={v->warp.center,v->warp.scale,v->warp.front,tree_depth_scale(v->warp)};
    for(int k=0;k+1<count;k++){
        if((double)tree_show_edge_number(pv[k+1])>=reveal)break;
        Vector3 a=tree_show_warped(w,tree_position(pv[k],0)),b=tree_show_warped(w,tree_position(pv[k+1],0));
        tree_edge(a,b,alpha(gold,.95f*opacity),v->camera,height,2.5f);
        float r=Vector3Distance(b,v->camera.position)*.004f;
        DrawSphereEx(b,r,5,7,alpha(gold,opacity));
        if(!k)DrawSphereEx(a,r*1.3f,5,7,alpha(gold,opacity));
    }
}
static void tree_show_begin_3d(const TreeShowView *v){
    rlDrawRenderBatchActive();rlSetClipPlanes(v->near,v->far);BeginMode3D(v->camera);
}
static void tree_show_end_3d(void){EndMode3D();rlSetClipPlanes(RL_CULL_DISTANCE_NEAR,RL_CULL_DISTANCE_FAR);}
static void tree_show_panel(float x,float y,float w,float h){DrawRectangle((int)x,(int)y,(int)w,(int)h,(Color){4,15,10,235});}
static const char *tree_show_count(double n){
    if(n>=1e6)return TextFormat("%.2f M",n/1e6);
    if(n>=1e4)return TextFormat("%.0f k",n/1e3);
    return TextFormat("%.0f",n);
}
static void tree_show_fade(int width,int height,float amount){
    if(amount>0)DrawRectangle(0,0,width,height,alpha(bg,amount));
}

/* Drivers finish a program's compilation at its first draw (the Mac's took ~50 ms in the fly-by's
 * first frame): one line and one prune point of each vertex array through the segments' programs,
 * fully transparent, in the FINAL segment's still picture, once per installed geometry. */
static void tree_show_warm(void){
    static unsigned warmed=~0u;
    if(warmed==tree_geometry_generation||!tree_uploaded||!tree_vao||!tree_show_programs_ready())return;
    warmed=tree_geometry_generation;
    rlDrawRenderBatchActive();
    float zero=0,far_keep=1,band[4]={1e30f,1,0,0},edge[4]={1e30f,0,0,0};
    GLboolean point_size_enabled=glIsEnabled(GL_PROGRAM_POINT_SIZE);glEnable(GL_PROGRAM_POINT_SIZE);
    const TreeProgram *programs[2]={&tree_show_lines,&tree_show_points};
    for(int k=0;k<2;k++){
        rlEnableShader(programs[k]->shader.id);rlSetUniformMatrix(programs[k]->mvp,MatrixIdentity());
        rlSetUniform(programs[k]->opacity,&zero,SHADER_UNIFORM_FLOAT,1);rlSetUniform(programs[k]->band,band,SHADER_UNIFORM_VEC4,1);
        rlSetUniform(tree_show_edge_loc[k],edge,SHADER_UNIFORM_VEC4,1);rlSetUniform(tree_show_far_loc[k],&far_keep,SHADER_UNIFORM_FLOAT,1);
        for(int array=0;array<2;array++){
            unsigned vao=array?tree_context_vao:tree_vao;if(!vao)continue;
            rlEnableVertexArray(vao);glDrawArrays(k?GL_POINTS:GL_LINES,0,k?1:2);
        }
    }
    rlDisableVertexArray();rlDisableShader();
    if(!point_size_enabled)glDisable(GL_PROGRAM_POINT_SIZE);
}

/* ---- FINAL: the position the flight ended on, and the engine's evaluation of it. */
static void tree_show_final(double local,int width,int height,const LabSnapshot *state){
    static char board[64];static LabEvalBreakdown breakdown;static bool computed;
    if(!computed||memcmp(board,state->board,64)){memcpy(board,state->board,64);lab_eval_compute(board,&breakdown);computed=true;}
    tree_show_warm(); /* the segments' programs compiled and first drawn here, not in the fly-by's first frame */
    char title[160]; /* (draw_scene has cleared the scene to the background) */
    if(state->pv_length>0)snprintf(title,sizeof(title),"Final position of the best line, depth %d: %s ... %s",state->iteration,state->pv_san[0],state->pv_san[state->pv_length-1]);
    else snprintf(title,sizeof(title),"Final position of the best line, depth %d",state->iteration);
    lab_eval_draw(board,&breakdown,(float)local,(Rectangle){0,0,(float)width,(float)height},font,mono,title);
    float in=(float)(1-local/.35),out=(float)((local-(TREE_SHOW_FINAL_SECONDS-.4))/.4);
    tree_show_fade(width,height,fmaxf(sat(in),sat(out)));
}

/* ---- FLY-BY ---- */
static void tree_show_flyby(double local,int width,int height,ViewOffset control,const LabSnapshot *state){
    (void)state;
    TreeShowPose pose=tree_show_flyby_pose((float)local);TreeShowView v=tree_show_view(pose,control);
    int iteration=tree_show_iteration(),deepest=trace.deepest;
    float share=tree_show_share("tree.flyby_max_edges_pct",5),window=share*Clamp(lab_quality("tree.flyby_window",.4f),0,.9f);
    /* Brightness: the flight's at the start, the fly-by's own once out of the leaf; lower from
     * far away, where the whole side of the tree overlaps (no white-out), full inside it. At the
     * end the tree dissolves while the camera settles over the root: the replay rebuilds it. */
    float out=tree_show_ease((float)local/TREE_SHOW_PULL);
    float flight_gain=1+.8f*powf(tree_focus((float)tree_total_duration()).ply,1.5f); /* tree_scene_recorded's gain at the flight's end */
    float axis=Vector2Length((Vector2){pose.position.x,pose.position.y}),near_gain=Clamp(.2f+.8f*TREE_SHOW_SCALE*.9f/fmaxf(axis,1),.2f,1);
    float gain=tree_show_loglerp(flight_gain,4.4f*near_gain,out),context_gain=tree_show_loglerp(2+flight_gain*.62f,3.f*near_gain,out);
    float dissolve=1-tree_show_ease(((float)local-(TREE_SHOW_FLYBY_SECONDS-1.6f))/1.4f);
    TreeShowLayer layers[2]={{{true,1,deepest,context_gain,dissolve},window,INFINITY,0,.4f,0},{{false,iteration,iteration,gain,dissolve},window,INFINITY,0,.4f,0}};
    float point_depth=Vector3Distance(v.camera.position,v.camera.target)*.6f;
    tree_show_begin_3d(&v);
    /* The sweep: every chunk's window passes through its whole list tree.flyby_sweeps times
     * between 1.2 s and 14.2 s, so every line has that many chances to be drawn from wherever the
     * camera is then (measured on the Mac's opening session: 4 passes draw 98-99 % of the 2.4 M
     * distinct move paths at least once, at MAX_EDGES 2 % and 5 %). */
    float sweeps=Clamp(lab_quality("tree.flyby_sweeps",4),0,32);
    float sweep=fmodf(Clamp(((float)local-1.2f)/13.f,0,.99999f)*sweeps,1);
    if(dissolve>0)tree_show_edges(layers,2,&v,width,height,TREE_SHOW_MAX,share,window,sweep,point_depth,tree_tuning(false).fade);
    tree_show_stats.total=fmax(tree_show_stats.total,(double)tree_show_layer_lines());
    tree_show_best_line(&v,iteration,INFINITY,dissolve,height);
    if(dissolve>.2f)tree_show_inspect(&v,width,height,iteration,tree_iteration_pv_count[iteration]);
    tree_show_end_3d();tree_show_note_stats();
    /* caption */
    tree_show_panel(28,24,700,94);
    text(mono,"FLY-BY  /  THE WHOLE SEARCH, SIDE ON",44,37,13,mint);
    text(font,TextFormat("Depths 1-%d: %s move paths, %s lines of depth %d",deepest,tree_show_count(tree_context_count),tree_show_count(tree_iteration_edges[iteration]),iteration),44,67,21,ink);
    const char *note=TextFormat("%s LINES: NEAREST + A SWEEP OF ALL  |  MAX_EDGES %.3g%%",tree_show_count(tree_show_stats.drawn),100*share);
    text(mono,note,width-28-measure(mono,note,11).x,37,11,muted);
    tree_show_fade(width,height,sat((float)(1-local/.45)));
}

/* ---- REPLAY ---- */
static void tree_show_replay(const TreeShowAt *at,int width,int height,ViewOffset control,const LabSnapshot *state){
    int list[65],n=tree_show_depth_list(list);if(!n)return;
    int k=at->index,d=at->depth;double local=at->depth_local;
    float reveal_time=(float)(TREE_SHOW_DEPTH_SECONDS*.8),progress=(float)sat((float)(local/reveal_time));
    TreeShowView v=tree_show_view(tree_show_replay_pose_at(at),control);
    double first=tree_iteration_first[d],lines=tree_iteration_edges[d];
    /* the budget: MAX_EDGES of the flight's last frame; the depth replayed gets two thirds */
    float share=tree_show_share("tree.replay_max_edges_pct",15);
    double budget=share*(double)tree_show_layer_lines(),union_lines=0;
    for(int dd=1;k&&dd<=list[k-1];dd++)union_lines+=tree_context_edges[dd];
    /* The depth replayed gets two thirds of the budget, the union of the earlier ones the rest,
     * in two layers: the paths first seen in the depth before (from the depth replayed's
     * brightness down to the union's over the first 0.3 s: the depth just replayed settles into
     * the union without a jump and without drawing its lines twice) and the older ones. */
    double active_budget=fmin(lines,budget*.67),union_budget=fmin(union_lines,fmax(budget-active_budget,budget*.33));
    float settle=tree_show_ease((float)(local/.3));
    int older=k>=2?list[k-2]:0;double newer_lines=0;
    for(int dd=older+1;k&&dd<=list[k-1];dd++)newer_lines+=tree_context_edges[dd];
    double newer_budget=union_lines>0?union_budget*newer_lines/union_lines:0;
    TreeShowLayer layers[3];int count=0;
    if(older)layers[count++]=(TreeShowLayer){{true,1,older,1.7f,1},1,INFINITY,0,1,(float)(union_budget-newer_budget)};
    if(k)layers[count++]=(TreeShowLayer){{true,older+1,list[k-1],mixf(4,1.7f,settle),1},1,INFINITY,0,1,(float)newer_budget};
    double reveal=first+progress*lines,frontier=fmax(8,lines*.035);
    layers[count++]=(TreeShowLayer){{false,d,d,4,1},1,(float)(progress>=1?INFINITY:reveal),(float)frontier,1,(float)active_budget};
    tree_show_begin_3d(&v);
    tree_show_edges(layers,count,&v,width,height,TREE_SHOW_THIN,1,0,0,Vector3Distance(v.camera.position,v.camera.target),0);
    tree_show_stats.total=(double)tree_show_layer_lines();tree_show_stats.budget=budget;
    tree_show_stats.drawn-=tree_show_kept[count-1]*(1-progress); /* the depth replayed: only what it has reached */
    tree_show_best_line(&v,d,progress>=1?INFINITY:reveal,1,height);
    int pv_count=tree_iteration_pv_count[d];
    if(progress<1){int reached=1;while(reached<pv_count&&(double)tree_show_edge_number(tree_iteration_pv[d][reached])<reveal)reached++;pv_count=reached;}
    tree_show_inspect(&v,width,height,d,pv_count);
    tree_show_end_3d();tree_show_note_stats();
    if(tree_show_captions){ /* caption: depth, lines replayed, nodes, best move */
        tree_show_panel(28,24,width-56,94);
        text(mono,TextFormat("ITERATIVE DEEPENING REPLAY  /  DEPTH %d OF %d  /  2 S A DEPTH",d,list[n-1]),44,37,13,mint);
        double shown=progress*lines;
        const char *best=state&&state->pv_length>0?state->pv_san[0]:"";
        text(font,TextFormat("Depth %d: %s of %s recorded lines in the search's order   |   best move %s %+.2f",d,tree_show_count(shown),tree_show_count(lines),best,state?state->score_cp/100.0:0),44,67,21,ink);
        if(state&&state->stats.available){
            const char *nodes=TextFormat("%s NODES SEARCHED THROUGH DEPTH %d",tree_show_count((double)state->stats.nodes_visited),d);
            text(mono,nodes,width-44-measure(mono,nodes,11).x,37,11,muted);
        }
        /* the depths as boxes, the one replayed filling up */
        float box=fminf(52.f,(width-120.f)/n),x0=width-28-n*box;
        for(int i=0;i<n;i++){
            float x=x0+i*box;Color edge=i<k?(Color){63,110,80,255}:i==k?gold:(Color){33,58,43,255};
            DrawRectangle((int)x,height-48,(int)(box-6),22,(Color){8,25,17,235});
            if(i<k)DrawRectangle((int)x,height-48,(int)(box-6),22,(Color){30,64,45,255});
            if(i==k)DrawRectangle((int)x,height-48,(int)((box-6)*progress),22,(Color){74,66,35,255});
            DrawRectangleLines((int)x,height-48,(int)(box-6),22,edge);
            const char *label=TextFormat("%d",list[i]);text(mono,label,x+(box-6-measure(mono,label,12).x)*.5f,height-44,12,i==k?gold:i<k?ink:muted);
        }
    }
    /* Without the fly-by (tree.show_flyby 0) the replay follows FINAL, which faded out to the background: it fades in from it */
    if(!tree_show_flyby_on())tree_show_fade(width,height,sat((float)(1-at->local/.4)));
}

/* ---- One line in the log for each segment played through: its frames, the intervals between
 * them (mean, 95th percentile, worst, how many over 25 ms), the lines drawn and the edge pass's
 * render-thread CPU (plan and submission), e.g.
 *   Tree show: FLY-BY 15.0 s, 1050 frames, interval 14.3 / 15.1 / 19.8 ms (0 over 25 ms), 118 k lines, edge pass cpu 0.4 / 1.2 ms */
static const char *const tree_show_names[]={"FLIGHT","FINAL","FLY-BY","REPLAY"};
static struct { int segment;double start,last,length;unsigned frames,over;float ms[4096];double cpu,cpu_max,lines,record;bool reported; } tree_show_log;
static int tree_show_float_order(const void *a,const void *b){float x=*(const float*)a,y=*(const float*)b;return(x>y)-(x<y);}
static void tree_show_log_report(void){
    if(tree_show_log.reported||tree_show_log.frames<10)return;
    tree_show_log.reported=true;unsigned n=tree_show_log.frames<4096?tree_show_log.frames:4096;double sum=0,worst=0;
    for(unsigned i=0;i<n;i++){sum+=tree_show_log.ms[i];if(tree_show_log.ms[i]>worst)worst=tree_show_log.ms[i];}
    qsort(tree_show_log.ms,n,sizeof(float),tree_show_float_order);
    printf("Tree show: %s %.1f s, %u frames, interval %.1f / %.1f / %.1f ms (mean / p95 / worst; %u over 25 ms), %s lines, edge pass cpu %.2f / %.2f ms (the picks' record %.3f)\n",
        tree_show_names[tree_show_log.segment],tree_show_log.last-tree_show_log.start,tree_show_log.frames,sum/n,tree_show_log.ms[(n-1)*95/100],worst,tree_show_log.over,
        tree_show_count(tree_show_log.lines/tree_show_log.frames),tree_show_log.cpu/tree_show_log.frames,tree_show_log.cpu_max,tree_show_log.record/tree_show_log.frames);
    fflush(stdout);
}
static void tree_show_log_frame(const TreeShowAt *at){
    double now=GetTime();
    if(at->segment!=tree_show_log.segment||now-tree_show_log.last>.5){
        tree_show_log_report();
        memset(&tree_show_log,0,sizeof(tree_show_log));tree_show_log.segment=at->segment;tree_show_log.start=now;tree_show_log.length=at->length;
    }else{
        float ms=(float)((now-tree_show_log.last)*1e3);tree_show_log.ms[tree_show_log.frames%4096]=ms;tree_show_log.frames++;tree_show_log.over+=ms>25;
        tree_show_log.cpu+=tree_show_stats.cpu_ms;tree_show_log.record+=tree_show_stats.record_ms;tree_show_log.cpu_max=fmax(tree_show_log.cpu_max,tree_show_stats.cpu_ms);tree_show_log.lines+=tree_show_stats.drawn;
    }
    tree_show_log.last=now;
    if(at->length-at->local<.04)tree_show_log_report(); /* its last frame */
}

/* ---- main.c's side ----------------------------------------------------------------------- */
/* draw_scene, tree phase: draws the segment at t (true), or leaves the frame to the flight. */
static bool tree_show_scene(double t,int width,int height,ViewOffset control,const LabSnapshot *state){
    TreeShowAt at=tree_show_at(t);
    if(at.segment==TREE_SHOW_FLIGHT||!tree_uploaded)return false;
    tree_detail_last=(TreeDetailStats){0};memset(&tree_show_stats,0,sizeof(tree_show_stats));
    tree_pick_last.valid=false; /* tree_show_edges records what it draws */
    if(at.segment==TREE_SHOW_FINAL)tree_show_final(at.local,width,height,state);
    else if(at.segment==TREE_SHOW_FLYBY)tree_show_flyby(at.local,width,height,control,state);
    else tree_show_replay(&at,width,height,control,state);
    tree_show_log_frame(&at);
    return true;
}
/* The header's title in the tree phase. */
static const char *tree_show_title(double t){
    TreeShowAt at=tree_show_at(t);
    return at.segment==TREE_SHOW_FINAL?"FINAL POSITION / EVALUATION":at.segment==TREE_SHOW_FLYBY?"SEARCH TREE / FLY-BY":
           at.segment==TREE_SHOW_REPLAY?"ITERATIVE DEEPENING / REPLAY":tree_style_name(0);
}
/* snapshot_at, live game: in the replay the snapshot (and the second display) shows the depth
 * replayed: its counters and score, its best line and the position after its best move. */
static void tree_show_snapshot(double t,double *counters_time,float *focus_ply,int *pv_iteration){
    if(!(t<tree_show_total()))return; /* the later phases (snapshot_at passes the tree phase's end): unchanged */
    TreeShowAt at=tree_show_at(t);
    if(at.segment!=TREE_SHOW_REPLAY||!at.depth)return;
    *counters_time=at.depth*TREE_CONTEXT_UNITS_PER_ITERATION-1e-6;*pv_iteration=at.depth;*focus_ply=1;
}
/* draw_timeline: the segments' marks inside the tree phase (x0, width: the bar; total: the playlist). */
static void tree_show_timeline(float x0,float width,double total,double now){
    if(!tree_show_on()||!(total>0))return;
    const int segments[3]={TREE_SHOW_FINAL,TREE_SHOW_FLYBY,TREE_SHOW_REPLAY};
    const char *names[3]={"EVAL","FLY-BY","REPLAY"};int current=now<tree_show_total()?tree_show_at(now).segment:-1; /* (the later phases: none) */
    for(int i=0;i<3;i++){
        if(segments[i]==TREE_SHOW_FLYBY&&!tree_show_flyby_on())continue;
        float x=x0+width*(float)(tree_show_start(segments[i])/total);
        DrawLine((int)x,1152,(int)x,1162,(Color){96,129,109,255});
        text(mono,names[i],x+3,1143,9,current==segments[i]?mint:muted);
    }
}

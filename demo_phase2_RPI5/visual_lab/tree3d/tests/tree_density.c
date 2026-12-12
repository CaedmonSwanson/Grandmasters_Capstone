/* Visual density of the search tree: how much of the full picture a line policy keeps.
 * Measurement only; see TREE_DENSITY.txt next to this file.
 *
 * Loads one turn of a saved live session with the program's own loader (live_view.c),
 * lays it out and uploads it with the program's own code (tree_geometry.inc), then, in a
 * hidden window that never shows or takes focus, renders the tree's GPU edge pass alone
 * (edges and prune points; no families, PV, markers, labels or panels: tree.test_skip = 6)
 * on a black background for hundreds of camera poses: the show's own camera at many tree
 * times, and manual offsets (orbits up to 90 degrees, zoom-outs x2..x50, pans, side views).
 * Each pose is drawn once as REFERENCE (every loaded line in view: MAX_EDGES 100 %, no cut)
 * and once per POLICY under test (any tree.* knobs), read back and compared:
 *     coverage      pixels lit in the reference that are also lit in the policy
 *     similarity    luminance, sum(min)/sum(max), per pixel and per 4x4 block (the block
 *                   figure is the headline: the eye sees density, not single pixels)
 *     deficit tiles 32x32 tiles lit in the reference (>= 2 %) of which the policy lights
 *                   under half
 *     lines         the plan's lines in view, drawn and submitted, and the submitted lines
 *                   that reach the screen (each costs the Pi 5 ~86 ns, alpha 0 or not)
 *     time          the edge pass's GPU time on this machine (timer query), its fragments
 *                   (samples passed), the plan's CPU time, and the Pi 5 estimate from the
 *                   measured costs (TREE_COST_*: 86 ns a line on screen, 2.2 ns a pixel of
 *                   its 2-px lines, 7.3 ns a line sent but dropped)
 * Writes report.md, poses.tsv and side-by-side REFERENCE | POLICY | DIFF images of each
 * policy's worst poses (DIFF: grey lit in both, red lit only in the reference, green only
 * in the policy).
 *     make tree-density && LAB_HIDDEN_WINDOW=1 build/tree_density --policy cov5=tree.max_edges_pct=5
 * (the window is hidden whatever the environment says). Usage: TREE_DENSITY.txt next to this file. */
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
/* The live loader, with its static parser. */
#include "../live_view.c"

/* ---- picture-quality knobs: config/quality.conf (the program's own reader), with each
 * render's own settings on top (REFERENCE or the policy under test) ---------------------- */
#define lab_quality lab_quality_from_file
#define lab_quality_is_original lab_quality_file_is_original
#include "../../quality.c"
#undef lab_quality
#undef lab_quality_is_original
typedef struct { char name[64]; float value; } DensityKnob;
static DensityKnob density_knobs[64];static int density_knob_count;
float lab_quality(const char *name,float original){
    for(int i=density_knob_count-1;i>=0;i--)if(!strcmp(density_knobs[i].name,name))return density_knobs[i].value;
    return lab_quality_from_file(name,original);
}
bool lab_quality_is_original(void){return false;}
static void density_knob_set(const char *name,float value){
    for(int i=0;i<density_knob_count;i++)if(!strcmp(density_knobs[i].name,name)){density_knobs[i].value=value;return;}
    if(density_knob_count<64){snprintf(density_knobs[density_knob_count].name,64,"%s",name);density_knobs[density_knob_count++].value=value;}
}

/* ---- what tree_geometry.inc takes from main.c ---------------------------------------- */
#include "../camera_control.h"
typedef LabCameraOffset ViewOffset;
static Trace trace;
static Font font,mono;
static Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255},bg={0,0,0,255};
static int shown_edges;
static float sat(float x){return fmaxf(0,fminf(1,x));}
static float mixf(float a,float b,float t){return a+(b-a)*t;}
static float smooth(float x){x=sat(x);return x*x*(3-2*x);}
static Color alpha(Color c,float a){c.a=(unsigned char)(255*sat(a));return c;}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
static void line(Vector3 a,Vector3 b,Color c){DrawLine3D(a,b,c);}
static void text(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.5f,c);}
static Vector2 measure(Font f,const char*s,float size){return MeasureTextEx(f,s,size,.5f);}
/* main.c's offset_camera, statement for statement */
static Camera3D offset_camera(Camera3D c,ViewOffset control){
    if(fabsf(control.orbit_x)+fabsf(control.orbit_y)>.001f){
        Vector3 d=Vector3Subtract(c.position,c.target);
        d=Vector3RotateByAxisAngle(d,v3(0,1,0),control.orbit_x);
        Vector3 right=Vector3Normalize(Vector3CrossProduct(Vector3Subtract(c.target,c.position),c.up));
        d=Vector3RotateByAxisAngle(d,right,control.orbit_y);
        c.position=Vector3Add(c.target,d);
    }
    c.position=Vector3Add(c.target,Vector3Scale(Vector3Subtract(c.position,c.target),control.zoom));
    return lab_camera_apply(c);
}
static int search_context_iteration(double t){int d=1+(int)floor(fmax(0,t)*4);return d>8?8:d;}
#include "../tree_geometry.inc"
#include "../camera_control.c"

/* ---- options ------------------------------------------------------------------------- */
#define DENSITY_MAX_POLICIES 16
typedef struct { char name[48]; char knobs[512]; } DensityPolicy;
static struct {
    const char *session,*out;unsigned turn;int depth,times,offsets,seed,worst,scale,lit,pace_ms,tile,repeat,only,slice_pace_ms;long slice;
    DensityPolicy reference,policy[DENSITY_MAX_POLICIES];int policies;bool list;double temporal;
} opt={.session="/tmp/ece453-live-NpzVau",.out="build/tree_density_out",.times=40,.offsets=4,.seed=1,.worst=6,.scale=1,.lit=6,.tile=32,.repeat=1,.only=-1,.slice=1000000,.slice_pace_ms=2,
       .reference={"reference","tree.max_edges_pct=100"}};
/* "name=value,name=value": tree.max_edges_pct and tree.fade are the DETAIL panel's sliders
 * (MAX_EDGES and FADE), the rest are knobs (lab_quality). Unset sliders: MAX_EDGES 100, FADE
 * the run's default. */
static void apply_knobs(const char *knobs){
    density_knob_count=0;density_knob_set("tree.test_skip",6); /* the GPU edge pass only */
    float pct=100,fade=tree_max_table[1].initial;
    char copy[512];snprintf(copy,sizeof(copy),"%s",knobs);
    for(char *save=NULL,*pair=strtok_r(copy,",",&save);pair;pair=strtok_r(NULL,",",&save)){
        char *eq=strchr(pair,'=');if(!eq)continue;*eq=0;const char *name=pair;float value=strtof(eq+1,NULL);
        while(*name==' ')name++;
        if(!strcmp(name,"tree.max_edges_pct"))pct=value;else if(!strcmp(name,"tree.fade"))fade=value;else density_knob_set(name,value);
    }
    tree_detail_set_value(0,pct);tree_detail_set_value(1,fade);
}

/* ---- poses ----------------------------------------------------------------------------- */
enum {POSE_SHOW,POSE_ORBIT,POSE_ZOOM,POSE_PAN,POSE_SIDE,POSE_KINDS};
static const char *pose_kind_name[POSE_KINDS]={"show","orbit","zoomout","pan","side"};
typedef struct { double t; LabCameraOffset c; int kind; } Pose;
static uint64_t rng_state;
static double rnd(void){rng_state^=rng_state<<13;rng_state^=rng_state>>7;rng_state^=rng_state<<17;return (double)(rng_state>>11)*(1.0/9007199254740992.0);}
static double uni(double a,double b){return a+(b-a)*rnd();}
static double logu(double a,double b){return exp(uni(log(a),log(b)));}
static int make_poses(Pose *poses,double duration){
    int n=0;rng_state=0x9E3779B97F4A7C15ull^(uint64_t)opt.seed*0xD1B54A32D192ED03ull;if(!rng_state)rng_state=1;
    for(int i=0;i<opt.times;i++){
        double t=opt.times>1?duration*i/(opt.times-1):0;if(t>=duration)t=duration-.001;
        poses[n++]=(Pose){t,{.zoom=1},POSE_SHOW};
        for(int k=0;k<opt.offsets;k++){
            int kind=1+k%(POSE_KINDS-1);LabCameraOffset c={.zoom=1};double sign=rnd()<.5?-1:1;
            switch(kind){
            case POSE_ORBIT:c.orbit_x=(float)(sign*uni(.15,PI/2));c.orbit_y=(float)uni(-.5,.5);c.zoom=(float)logu(1,2.5);break;
            case POSE_ZOOM:c.zoom=(float)logu(2,50);c.orbit_x=(float)uni(-.25,.25);c.orbit_y=(float)uni(-.15,.15);break;
            case POSE_PAN:c.pan_x=(float)uni(-.6,.6);c.pan_y=(float)uni(-.45,.45);c.zoom=(float)logu(1,6);break;
            default:c.orbit_x=(float)(sign*(PI/2+uni(-.15,.15)));c.orbit_y=(float)uni(-.25,.25);c.zoom=(float)logu(1.5,25);break;
            }
            poses[n++]=(Pose){t,c,kind};
        }
    }
    return n;
}

/* ---- one render ------------------------------------------------------------------------ */
static int RW,RH;static RenderTexture2D target;static unsigned queries[2];
typedef struct {
    double gpu_ms,plan_ms,fragments,in_view,drawn,submitted,on_screen,budget,total,cut_share;int deepest;
    double rule_kept,rule_raster; /* coverage policy: the shader's rule on the CPU, lines kept (fades counted) and lines rasterized; -1 otherwise */
    double rule_missing;          /* lines in view the rule would keep (fades counted) that were not submitted */
} RenderStats;
/* The detail bytes the GPU receives for every vertex of both arrays (territory code, union mask, keep
 * value), copied from the build before its upload frees them. */
static unsigned char *cpu_detail[2];
static void cpu_keep_detail(const TreeBuild *b){
    if(b->detail){size_t n=b->vertex_count*TREE_DETAIL_BYTES;cpu_detail[0]=malloc(n);memcpy(cpu_detail[0],b->detail,n);}
    if(b->context_detail){size_t n=b->context_vertex_count*TREE_DETAIL_BYTES;cpu_detail[1]=malloc(n);memcpy(cpu_detail[1],b->context_detail,n);}
}
/* The coverage shader's rule (tree_cov_vs) for every submitted line, on the CPU, with the share map
 * the plan uploaded: lines kept (each counted by its fade) and lines that reach the rasterizer. */
static void cpu_rule(Pose *p,RenderStats *s){
    s->rule_kept=s->rule_raster=s->rule_missing=-1;
    if(lab_quality("tree.max_policy",0)<1||!cpu_detail[0])return;
    TreeFocus f=tree_focus((float)p->t);Camera3D c=tree_camera(0,(float)p->t,p->c);
    Matrix m=MatrixMultiply(MatrixLookAt(c.position,c.target,c.up),MatrixPerspective(c.fovy*DEG2RAD,(double)RW/RH,.01,10000));
    float ds=tree_depth_scale(f),spacing=tree_ply_spacing(),band=Clamp(lab_quality("tree.max_band",.3f),.02f,1);
    float decay=lab_quality("tree.max_far_plies",0)>0?Clamp(lab_quality("tree.max_far_decay",1),0,8):0,far_start=tree_cov_last.far_start;
    float gamma=Clamp(lab_quality("tree.max_length",0),0,2),px_unit=tree_max_frame.px_unit,half_w=RW*.5f,half_h=RH*.5f;
    double kept=0,raster=0,missing=0;
    for(int i=0;i<tree_max_frame.items;i++){
        const TreeDetailItem *it=&tree_detail_items[i];int kind=it->block>>30;const TreeBlockSet *set=&tree_block_sets[kind];
        const TreeBlock *b=&set->blocks[it->block&0x3fffffff];const TreeVertex *v=tree_cpu_vertices[kind];
        if(!v||!set->lines)continue;
        for(int e=0;e<b->edge_at[TREE_BLOCK_BINS];e++){
            unsigned vi=set->lines[2*((size_t)b->first+e)];const TreeVertex *ends=&v[vi];float w[2][4];
            for(int k=0;k<2;k++){
                float x=(ends[k].x-f.center.x)*f.scale.x,y=(ends[k].y-f.center.y)*f.scale.y,z=f.front+(ends[k].z-f.front)*ds;
                w[k][0]=m.m0*x+m.m4*y+m.m8*z+m.m12;w[k][1]=m.m1*x+m.m5*y+m.m9*z+m.m13;w[k][2]=m.m2*x+m.m6*y+m.m10*z+m.m14;w[k][3]=m.m3*x+m.m7*y+m.m11*z+m.m15;
            }
            const unsigned char *rec=cpu_detail[kind]?cpu_detail[kind]+(size_t)(vi+1)*TREE_DETAIL_BYTES:NULL;if(!rec)continue;
            float rank=((float)(rec[2]|rec[3]<<8)+.5f)/65536.f,lq=64;
            if(kind==1&&tree_cov_skipping&&tree_cov_presented_depth>=3&&tree_cov_presented_depth<=10&&(rec[1]&(1<<(tree_cov_presented_depth-3))))continue;
            float lt=0;
            if(w[1][3]>1e-6f){
                float g=tree_cov_gx(w[1][0]/w[1][3]),h=tree_cov_gy(w[1][1]/w[1][3]);
                int i0=(int)floorf(g),j0=(int)floorf(h);float fx=g-i0,fy=h-j0;int i1=i0+1,j1=j0+1;
                i0=i0<0?0:i0>=tree_cov_w?tree_cov_w-1:i0;i1=i1<0?0:i1>=tree_cov_w?tree_cov_w-1:i1;j0=j0<0?0:j0>=tree_cov_h?tree_cov_h-1:j0;j1=j1<0?0:j1>=tree_cov_h?tree_cov_h-1:j1;
                const float *L=tree_cov_log;int W=tree_cov_w;
                lq=(L[j0*W+i0]*(1-fx)+L[j0*W+i1]*fx)*(1-fy)+(L[j1*W+i0]*(1-fx)+L[j1*W+i1]*fx)*fy;
                if(gamma>0){
                    float x=(ends[1].x-f.center.x)*f.scale.x,y=(ends[1].y-f.center.y)*f.scale.y,zp=f.front+(ends[1].z-spacing-f.front)*ds;
                    float wp=m.m3*x+m.m7*y+m.m11*zp+m.m15,zl=0;
                    if(wp>1e-6f){float dx=(w[1][0]/w[1][3]-(m.m0*x+m.m4*y+m.m8*zp+m.m12)/wp)*half_w,dy=(w[1][1]/w[1][3]-(m.m1*x+m.m5*y+m.m9*zp+m.m13)/wp)*half_h;zl=sqrtf(dx*dx+dy*dy);}
                    lt=gamma*log2f(fmaxf(1,zl+2*exp2f(rec[0]*.125f-32)*px_unit/w[1][3]));
                }
            }
            float ply=floorf(ends[1].z/spacing+.5f),sh=rec[0]==TREE_DETAIL_ALWAYS?1:exp2f(fminf(0,lq+lt-decay*fmaxf(0,ply-far_start)));
            float bw=band*sh*fminf(1,2*(1-sh)),keep=bw>0?Clamp((sh-fmaxf(rank,0))/bw+.5f,0,1):(fmaxf(rank,0)<sh?1:0);
            if(keep<=0||!tree_max_segment_in_view(w[0],w[1],0,0))continue;
            if(e>=it->edges){missing+=keep;continue;}
            kept+=keep;raster++;
        }
    }
    s->rule_kept=kept;s->rule_raster=raster;s->rule_missing=missing;
}
/* Submitted lines that reach the view volume: the plan's chunk ranges, each line clipped as the
 * GPU would (a submitted line on screen costs the Pi 5 ~86 ns whatever its alpha). */
static double submitted_on_screen(Pose *p){
    TreeFocus f=tree_focus((float)p->t);Camera3D c=tree_camera(0,(float)p->t,p->c);
    Matrix m=MatrixMultiply(MatrixLookAt(c.position,c.target,c.up),MatrixPerspective(c.fovy*DEG2RAD,(double)RW/RH,.01,10000));
    float ds=tree_depth_scale(f);double count=0;
    for(int i=0;i<tree_max_frame.items;i++){
        const TreeDetailItem *it=&tree_detail_items[i];int kind=it->block>>30;const TreeBlockSet *set=&tree_block_sets[kind];
        const TreeBlock *b=&set->blocks[it->block&0x3fffffff];const TreeVertex *v=tree_cpu_vertices[kind];
        if(!v||!set->lines){count+=it->edges;continue;}
        for(int e=0;e<it->edges;e++){
            const TreeVertex *ends=&v[set->lines[2*((size_t)b->first+e)]];float w[2][4];
            for(int s=0;s<2;s++){
                float x=(ends[s].x-f.center.x)*f.scale.x,y=(ends[s].y-f.center.y)*f.scale.y,z=f.front+(ends[s].z-f.front)*ds;
                w[s][0]=m.m0*x+m.m4*y+m.m8*z+m.m12;w[s][1]=m.m1*x+m.m5*y+m.m9*z+m.m13;w[s][2]=m.m2*x+m.m6*y+m.m10*z+m.m14;w[s][3]=m.m3*x+m.m7*y+m.m11*z+m.m15;
            }
            count+=tree_max_segment_in_view(w[0],w[1],0,0);
        }
    }
    return count;
}
static void pause_ms(int ms){if(ms>0){struct timespec pause={ms/1000,(long)(ms%1000)*1000000L};nanosleep(&pause,NULL);}}
/* One frame of the edge pass, drawn in slices of opt.slice primitives (the frozen portal's
 * mechanism, tree_portal_slice: the same primitives in the same order, the same pixels), each
 * finished before the next, so no single GPU job is long while the machine is in use. */
static void render(Pose *p,const char *knobs,unsigned char *pixels,RenderStats *s,bool count_screen){
    apply_knobs(knobs);lab_camera_set_offset(p->c);
    double best_gpu=INFINITY;
    for(int r=0;r<(opt.repeat>0?opt.repeat:1);r++){
        double gpu=0,fragments=0;
        tree_portal_slice.on=opt.slice>0;tree_portal_slice.rest=false;
        for(long from=0;;from+=opt.slice){
            tree_portal_slice.from=from;tree_portal_slice.to=from+opt.slice;tree_portal_slice.at=0;
            BeginTextureMode(target);if(!from)ClearBackground(BLACK);rlDrawRenderBatchActive();glFinish();
            glBeginQuery(GL_TIME_ELAPSED,queries[0]);glBeginQuery(GL_SAMPLES_PASSED,queries[1]);
            tree_scene_recorded(0,(float)p->t,RW,RH,p->c,false);rlDrawRenderBatchActive();
            glEndQuery(GL_SAMPLES_PASSED);glEndQuery(GL_TIME_ELAPSED);
            bool last=!tree_portal_slice.on||tree_portal_slice.at<=tree_portal_slice.to;
            if(r==0&&last)glReadPixels(0,0,RW,RH,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            EndTextureMode();
            GLuint64 ns=0,samples=0;glGetQueryObjectui64v(queries[0],GL_QUERY_RESULT,&ns);glGetQueryObjectui64v(queries[1],GL_QUERY_RESULT,&samples);
            gpu+=ns*1e-6;fragments+=(double)samples;
            if(last)break;
            pause_ms(opt.slice_pace_ms);
        }
        tree_portal_slice.on=false;
        if(gpu<best_gpu)best_gpu=gpu;
        s->fragments=fragments;
    }
    const TreeMaxFrame *mf=&tree_max_frame;TreeDetailStats d=tree_detail_stats();
    s->gpu_ms=best_gpu;s->plan_ms=d.cpu_ms;s->in_view=mf->in_view;s->drawn=mf->drawn;s->submitted=mf->submitted;s->budget=mf->budget;s->total=mf->total;
    s->cut_share=d.cut_share;s->deepest=d.deepest_ply;
    s->on_screen=count_screen?submitted_on_screen(p):0;
    if(count_screen)cpu_rule(p,s);else s->rule_kept=s->rule_raster=s->rule_missing=-1;
    pause_ms(opt.pace_ms);
}

/* ---- comparison ------------------------------------------------------------------------ */
typedef struct { double coverage,block_sim,pixel_sim,lum_ratio,ref_lit,pol_lit;int deficit_tiles,lit_tiles;double change,ref_change; } Compare;
/* How much a picture changes from one frame to the next (--temporal): the luminance moved, as a share of the first. */
static double frame_change(const unsigned char *a,const unsigned char *b){
    /* on 8x8 blocks: a line moving within its block changes nothing, a line appearing or vanishing does */
    double moved=0,sum=0;
    for(int by=0;by<RH/8;by++)for(int bx=0;bx<RW/8;bx++){
        int sa=0,sb=0;for(int y=0;y<8;y++)for(int x=0;x<8;x++){long i=(long)(by*8+y)*RW+bx*8+x;sa+=a[i];sb+=b[i];}
        moved+=abs(sa-sb);sum+=sa;
    }
    return sum>0?moved/sum:0;
}
static unsigned char *lum_of(const unsigned char *rgba,unsigned char *out){
    for(long i=0;i<(long)RW*RH;i++){const unsigned char *q=rgba+4*i;out[i]=(unsigned char)((54*q[0]+183*q[1]+19*q[2])>>8);}
    return out;
}
static Compare compare(const unsigned char *ref,const unsigned char *pol){
    Compare c={0};double both=0,smin=0,smax=0,sr=0,sp=0;
    int tw=(RW+opt.tile-1)/opt.tile,th=(RH+opt.tile-1)/opt.tile;
    int *tile_ref=calloc((size_t)tw*th,sizeof(int)),*tile_both=calloc((size_t)tw*th,sizeof(int)),*tile_area=calloc((size_t)tw*th,sizeof(int));
    for(int y=0;y<RH;y++)for(int x=0;x<RW;x++){
        long i=(long)y*RW+x;int a=ref[i],b=pol[i];bool la=a>=opt.lit,lb=b>=opt.lit;
        c.ref_lit+=la;c.pol_lit+=lb;both+=la&&lb;smin+=a<b?a:b;smax+=a>b?a:b;sr+=a;sp+=b;
        int t=(y/opt.tile)*tw+x/opt.tile;tile_area[t]++;tile_ref[t]+=la;tile_both[t]+=la&&lb;
    }
    c.coverage=c.ref_lit>0?both/c.ref_lit:1;c.pixel_sim=smax>0?smin/smax:1;c.lum_ratio=sr>0?sp/sr:1;
    for(int t=0;t<tw*th;t++)if(tile_ref[t]>=.02*tile_area[t]){c.lit_tiles++;if(tile_both[t]<.5*tile_ref[t])c.deficit_tiles++;}
    /* 4x4 blocks: mean luminance */
    double bmin=0,bmax=0;
    for(int by=0;by<RH/4;by++)for(int bx=0;bx<RW/4;bx++){
        int a=0,b=0;
        for(int y=0;y<4;y++)for(int x=0;x<4;x++){long i=(long)(by*4+y)*RW+bx*4+x;a+=ref[i];b+=pol[i];}
        bmin+=a<b?a:b;bmax+=a>b?a:b;
    }
    c.block_sim=bmax>0?bmin/bmax:1;
    free(tile_ref);free(tile_both);free(tile_area);return c;
}
/* REFERENCE | POLICY | DIFF, halved (each output pixel the brightest of its 2x2) when wide, top row first. */
static void save_side_by_side(const char *path,const unsigned char *ref,const unsigned char *pol){
    int half=RW>=1000?2:1,w=RW/half,h=RH/half;
    Image img=GenImageColor(3*w,h,BLACK);unsigned char *o=img.data;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++)for(int panel=0;panel<3;panel++){
        unsigned char px[4]={0,0,0,255};
        for(int dy=0;dy<half;dy++)for(int dx=0;dx<half;dx++){
            long i=((long)(RH-1-(y*half+dy))*RW+x*half+dx)*4; /* the read-back's first row is the bottom */
            unsigned char q[3];
            if(panel<2){const unsigned char *s=panel?pol:ref;q[0]=s[i];q[1]=s[i+1];q[2]=s[i+2];}
            else{
                int a=(54*ref[i]+183*ref[i+1]+19*ref[i+2])>>8,b=(54*pol[i]+183*pol[i+1]+19*pol[i+2])>>8;
                bool la=a>=opt.lit,lb=b>=opt.lit;
                if(la&&lb){int g=60+a/2;q[0]=q[1]=q[2]=(unsigned char)(g>255?255:g);}
                else if(la){q[0]=255;q[1]=40;q[2]=40;}else if(lb){q[0]=40;q[1]=220;q[2]=60;}else q[0]=q[1]=q[2]=0;
            }
            for(int k=0;k<3;k++)if(q[k]>px[k])px[k]=q[k];
        }
        unsigned char *d=o+((long)y*3*w+panel*w+x)*4;memcpy(d,px,4);
    }
    for(int y=0;y<h;y++){unsigned char *d=o+((long)y*3*w+w)*4;d[0]=d[1]=d[2]=90;d=o+((long)y*3*w+2*w)*4;d[0]=d[1]=d[2]=90;}
    ExportImage(img,path);UnloadImage(img);
}

/* ---- statistics ------------------------------------------------------------------------ */
static double wall(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static int cmp_double(const void *a,const void *b){double x=*(const double*)a,y=*(const double*)b;return (x>y)-(x<y);}
typedef struct { double mean,p10,p50,p95,min,max; } Summary;
static Summary summarize(const double *v,int n){
    Summary s={0};if(n<=0)return s;double *c=malloc((size_t)n*sizeof(double));memcpy(c,v,(size_t)n*sizeof(double));qsort(c,(size_t)n,sizeof(double),cmp_double);
    for(int i=0;i<n;i++)s.mean+=c[i];s.mean/=n;
    s.min=c[0];s.max=c[n-1];s.p10=c[(int)(.10*(n-1))];s.p50=c[(int)(.50*(n-1))];s.p95=c[(int)(.95*(n-1))];
    free(c);return s;
}
/* The Pi 5's edge pass, from the measured costs: a line or point on screen 86 ns, a pixel of
 * its 2-px lines 2.2 ns (fragments here are 1-px lines at 1/scale resolution), a line sent
 * but dropped 7.3 ns. */
static double pi_estimate_ms(const RenderStats *s){
    double pi_fragments=s->fragments*2*opt.scale,on=s->rule_raster>=0?s->rule_raster:s->on_screen>0?s->on_screen:s->drawn;
    return (on*TREE_COST_SHOWN_NS+pi_fragments*TREE_COST_PIXEL_NS+fmax(0,s->submitted-on)*TREE_COST_SENT_NS)*1e-6;
}

static void usage(const char *argv0){
    fprintf(stderr,
        "usage: %s [options]\n"
        "  --session DIR        saved live session (default /tmp/ece453-live-NpzVau)\n"
        "  --turn N             its turn (default 0)    --depth D   load depths 1..D only (default all completed)\n"
        "  --times N            show times sampled over the tree's duration (default 40)\n"
        "  --offsets N          manual camera offsets per time besides the show's camera (default 4: orbit, zoom-out, pan, side)\n"
        "  --seed N             their random seed (default 1)\n"
        "  --policy NAME=KNOBS  a policy under test, e.g. cut10=tree.max_edges_pct=10,tree.fade=0.25 (repeatable)\n"
        "  --reference KNOBS    the reference's settings (default tree.max_edges_pct=100: every line in view)\n"
        "  --out DIR            report.md, poses.tsv, images (default build/tree_density_out)\n"
        "  --worst N            images of each policy's N worst poses (default 6)\n"
        "  --scale S            render at 1600/S x 1030/S (default 1; 2 is close to the Pi's 2-px lines)\n"
        "  --lit L              a pixel is lit at luminance >= L of 255 (default 6)\n"
        "  --tile T             deficit tile size in pixels (default 32)\n"
        "  --repeat N           renders per policy for the GPU time, the fastest kept (default 1)\n"
        "  --pace MS            pause after each render, to share the GPU (default 0)\n"
        "  --slice N            draw each frame in GPU jobs of N primitives (default 1000000; 0: one job; a sliced frame's GPU time includes each job's overhead)\n"
        "  --only I             only pose I (all its images are saved)\n"
        "  --temporal DT        also render each show pose DT seconds later: how much each picture changes\n"
        "                       between the two frames (a policy changing much more than REFERENCE pops lines)\n"
        "  --list               print the poses and exit\n",argv0);
}
int main(int argc,char **argv){
    (void)font;(void)mono;(void)ink;(void)muted;(void)mint;(void)gold;(void)bg;(void)shown_edges;
    for(int i=1;i<argc;i++){
        const char *a=argv[i],*v=i+1<argc?argv[i+1]:NULL;
        #define TAKE(field,conv) if(!strcmp(a,"--" #field)&&v){opt.field=conv;i++;continue;}
        TAKE(session,v)TAKE(out,v)TAKE(turn,(unsigned)atoi(v))TAKE(depth,atoi(v))TAKE(times,atoi(v))TAKE(offsets,atoi(v))TAKE(seed,atoi(v))
        TAKE(worst,atoi(v))TAKE(scale,atoi(v))TAKE(lit,atoi(v))TAKE(tile,atoi(v))TAKE(repeat,atoi(v))TAKE(only,atoi(v))
        #undef TAKE
        if(!strcmp(a,"--pace")&&v){opt.pace_ms=atoi(v);i++;continue;}
        if(!strcmp(a,"--slice")&&v){opt.slice=atol(v);i++;continue;}
        if(!strcmp(a,"--temporal")&&v){opt.temporal=atof(v);i++;continue;}
        if(!strcmp(a,"--list")){opt.list=true;continue;}
        if(!strcmp(a,"--reference")&&v){snprintf(opt.reference.knobs,sizeof(opt.reference.knobs),"%s",v);i++;continue;}
        if(!strcmp(a,"--policy")&&v&&opt.policies<DENSITY_MAX_POLICIES){
            DensityPolicy *p=&opt.policy[opt.policies++];const char *eq=strchr(v,'=');
            if(!eq){snprintf(p->name,sizeof(p->name),"%s",v);p->knobs[0]=0;}
            else{snprintf(p->name,sizeof(p->name),"%.*s",(int)(eq-v),v);snprintf(p->knobs,sizeof(p->knobs),"%s",eq+1);}
            i++;continue;
        }
        usage(argv[0]);return 2;
    }
    if(opt.scale<1)opt.scale=1;if(opt.tile<4)opt.tile=4;
    if(!opt.policies){opt.policy[0]=(DensityPolicy){"max5","tree.max_edges_pct=5"};opt.policies=1;}
    RW=1600/opt.scale;RH=1030/opt.scale;
    lab_quality_init(NULL); /* config/quality.conf, or LAB_QUALITY_FILE */
    LabLiveState state;
    if(!lab_live_read_turn(opt.session,opt.turn,&state)){fprintf(stderr,"Cannot read turn %u of %s\n",opt.turn,opt.session);return 1;}
    if(opt.depth>0&&(unsigned)opt.depth<state.completed_depth)state.completed_depth=(unsigned)opt.depth;
    Trace t={0};char error[256];double started=wall();
    if(!load_trace(opt.session,&state,&t,error,sizeof(error),0,false)){fprintf(stderr,"%s\n",error);return 1;}
    trace=t;
    /* A hidden window: never shown, never takes focus (this program is for measuring while the machine is in use). */
    SetTraceLogLevel(LOG_WARNING);SetConfigFlags(FLAG_WINDOW_HIDDEN);InitWindow(320,200,"tree_density");
    if(!IsWindowReady()){fprintf(stderr,"No GL context\n");return 1;}
    tree_configure(true,40);
    if(!tree_detail_build_mode){fprintf(stderr,"tree.detail is 0 in the quality settings: no detail chunks to plan with\n");return 1;}
    TreeBuild *built=tree_build(&trace,true);if(!built){fprintf(stderr,"Layout failed\n");return 1;}
    cpu_keep_detail(built);
    TreeUpload upload={.build=built};
    if(!tree_upload_step(&upload,SIZE_MAX)){fprintf(stderr,"Upload failed\n");return 1;}
    tree_upload_install(&upload);
    tree_set_replay_limit((int)state.completed_depth);
    double duration=tree_total_duration();tree_configure(true,duration);
    printf("Loaded %s turn %u depths 1-%u: %d records, %d lines + %d union lines, tree duration %.2f s, in %.1f s\n",
        opt.session,opt.turn,state.completed_depth,trace.count,tree_edge_count,tree_context_count,duration,wall()-started);fflush(stdout);
    target=LoadRenderTexture(RW,RH);glGenQueries(2,queries);
    { TreeTuning warm=tree_tuning(false);(void)warm; } /* the sliders' defaults are read once, here */
    int pose_capacity=opt.times*(1+opt.offsets)+1;Pose *poses=calloc((size_t)pose_capacity,sizeof(Pose));
    int pose_count=make_poses(poses,duration);
    if(opt.list){
        for(int i=0;i<pose_count;i++)printf("%d\t%s\tt=%.2f\torbit %.2f %.2f\tzoom %.2f\tpan %.2f %.2f\n",i,pose_kind_name[poses[i].kind],poses[i].t,
            poses[i].c.orbit_x,poses[i].c.orbit_y,poses[i].c.zoom,poses[i].c.pan_x,poses[i].c.pan_y);
        return 0;
    }
    mkdir(opt.out,0755);
    int first_pose=opt.only>=0&&opt.only<pose_count?opt.only:0,last_pose=opt.only>=0&&opt.only<pose_count?opt.only+1:pose_count;
    int n=last_pose-first_pose,P=opt.policies;
    unsigned char *ref=malloc((size_t)RW*RH*4),*pol=malloc((size_t)RW*RH*4),*ref_lum=malloc((size_t)RW*RH),*pol_lum=malloc((size_t)RW*RH);
    unsigned char *later=malloc((size_t)RW*RH*4),*later_lum=malloc((size_t)RW*RH);double ref_change=0;
    RenderStats *rs=calloc((size_t)n,sizeof(RenderStats)),*ps=calloc((size_t)n*P,sizeof(RenderStats));Compare *cmp=calloc((size_t)n*P,sizeof(Compare));
    char path[1024];snprintf(path,sizeof(path),"%s/poses.tsv",opt.out);FILE *tsv=fopen(path,"w");
    if(!ref||!pol||!ref_lum||!pol_lum||!rs||!ps||!cmp||!tsv){fprintf(stderr,"Cannot allocate or write %s\n",path);return 1;}
    fprintf(tsv,"pose\tkind\tt\torbit_x\torbit_y\tzoom\tpan_x\tpan_y\tpolicy\tcoverage\tblock_sim\tpixel_sim\tlum_ratio\tref_lit_px\tpol_lit_px\tdeficit_tiles\tlit_tiles\t"
                "ref_in_view\tref_gpu_ms\tref_fragments\tdrawn\tsubmitted\ton_screen\tbudget\tdeepest\tgpu_ms\tfragments\tplan_ms\tpi_ms\tref_pi_ms\trule_kept\trule_raster\trule_missing\tchange\tref_change\n");
    double run_started=wall();
    for(int k=0;k<n;k++){
        Pose *p=&poses[first_pose+k];
        render(p,opt.reference.knobs,ref,&rs[k],false);rs[k].on_screen=rs[k].in_view;lum_of(ref,ref_lum);
        bool temporal=opt.temporal>0&&p->kind==POSE_SHOW;Pose next=*p;next.t=p->t+opt.temporal;
        if(temporal){RenderStats scratch;render(&next,opt.reference.knobs,later,&scratch,false);lum_of(later,later_lum);ref_change=frame_change(ref_lum,later_lum);}
        for(int j=0;j<P;j++){
            RenderStats *s=&ps[k*P+j];render(p,opt.policy[j].knobs,pol,s,true);lum_of(pol,pol_lum);
            Compare *c=&cmp[k*P+j];*c=compare(ref_lum,pol_lum);c->change=c->ref_change=-1;
            if(temporal){RenderStats scratch;render(&next,opt.policy[j].knobs,later,&scratch,false);lum_of(later,later_lum);c->change=frame_change(pol_lum,later_lum);c->ref_change=ref_change;}
            fprintf(tsv,"%d\t%s\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%s\t%.4f\t%.4f\t%.4f\t%.3f\t%.0f\t%.0f\t%d\t%d\t%.0f\t%.3f\t%.0f\t%.0f\t%.0f\t%.0f\t%.0f\t%d\t%.3f\t%.0f\t%.3f\t%.2f\t%.2f\t%.0f\t%.0f\t%.0f\t%.4f\t%.4f\n",
                first_pose+k,pose_kind_name[p->kind],p->t,p->c.orbit_x,p->c.orbit_y,p->c.zoom,p->c.pan_x,p->c.pan_y,opt.policy[j].name,
                c->coverage,c->block_sim,c->pixel_sim,c->lum_ratio,c->ref_lit,c->pol_lit,c->deficit_tiles,c->lit_tiles,
                rs[k].in_view,rs[k].gpu_ms,rs[k].fragments,s->drawn,s->submitted,s->on_screen,s->budget,s->deepest,s->gpu_ms,s->fragments,s->plan_ms,pi_estimate_ms(s),pi_estimate_ms(&rs[k]),s->rule_kept,s->rule_raster,s->rule_missing,c->change,c->ref_change);
            if(opt.only>=0){snprintf(path,sizeof(path),"%s/pose%03d_%s.png",opt.out,first_pose+k,opt.policy[j].name);save_side_by_side(path,ref,pol);}
        }
        fflush(tsv);
        if(k%10==9||k==n-1){printf("  %d/%d poses (%.0f s)\n",k+1,n,wall()-run_started);fflush(stdout);}
    }
    fclose(tsv);
    /* The worst poses of each policy, rendered again for their images. */
    int *order=malloc((size_t)n*sizeof(int));
    if(opt.only<0&&opt.worst>0)for(int j=0;j<P;j++){
        for(int k=0;k<n;k++)order[k]=k;
        for(int a=0;a<n;a++)for(int b=a+1;b<n;b++)if(cmp[order[b]*P+j].block_sim<cmp[order[a]*P+j].block_sim){int x=order[a];order[a]=order[b];order[b]=x;}
        for(int w=0;w<opt.worst&&w<n;w++){
            int k=order[w];Pose *p=&poses[first_pose+k];RenderStats scratch;
            render(p,opt.reference.knobs,ref,&scratch,false);render(p,opt.policy[j].knobs,pol,&scratch,false);
            snprintf(path,sizeof(path),"%s/%s_worst%d_pose%03d.png",opt.out,opt.policy[j].name,w+1,first_pose+k);save_side_by_side(path,ref,pol);
        }
    }
    /* report.md */
    snprintf(path,sizeof(path),"%s/report.md",opt.out);FILE *md=fopen(path,"w");if(!md){fprintf(stderr,"Cannot write %s\n",path);return 1;}
    int kinds[POSE_KINDS]={0};for(int k=0;k<n;k++)kinds[poses[first_pose+k].kind]++;
    fprintf(md,"# Tree density: %s turn %u, depths 1-%u\n\n%d records: %d lines + %d union lines. Render %dx%d (scale %d), lit at luminance >= %d, tiles %d px.\n"
               "Poses: %d (show %d, orbit %d, zoom-out %d, pan %d, side %d), seed %d. Reference: `%s`.\n\n",
        opt.session,opt.turn,state.completed_depth,trace.count,tree_edge_count,tree_context_count,RW,RH,opt.scale,opt.lit,opt.tile,
        n,kinds[0],kinds[1],kinds[2],kinds[3],kinds[4],opt.seed,opt.reference.knobs);
    double *v=malloc((size_t)n*sizeof(double));
    #define SUMMARY(name,expr) Summary name;do{for(int k=0;k<n;k++)v[k]=(expr);name=summarize(v,n);}while(0)
    SUMMARY(rv,rs[k].in_view);SUMMARY(rg,rs[k].gpu_ms);SUMMARY(rf,rs[k].fragments);SUMMARY(rp,pi_estimate_ms(&rs[k]));
    fprintf(md,"Reference: lines in view mean %.0f, max %.0f; GPU %.2f ms mean, %.2f p95, %.2f max; fragments mean %.0f; Pi 5 estimate %.1f ms mean, %.1f p95, %.1f max.\n\n",
        rv.mean,rv.max,rg.mean,rg.p95,rg.max,rf.mean,rp.mean,rp.p95,rp.max);
    fprintf(md,"| policy | coverage mean | p10 | min | block sim mean | p10 | min | pixel sim | lum ratio | deficit tiles | drawn mean | max | submitted mean | max | on screen mean | GPU ms mean | p95 | plan ms mean | max | Pi ms mean | p95 | max |\n"
               "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|\n");
    for(int j=0;j<P;j++){
        SUMMARY(cov,cmp[k*P+j].coverage);SUMMARY(bs,cmp[k*P+j].block_sim);SUMMARY(px,cmp[k*P+j].pixel_sim);SUMMARY(lr,cmp[k*P+j].lum_ratio);
        SUMMARY(dt,(double)cmp[k*P+j].deficit_tiles);SUMMARY(dr,ps[k*P+j].drawn);SUMMARY(sb,ps[k*P+j].submitted);SUMMARY(os,ps[k*P+j].on_screen);
        SUMMARY(gp,ps[k*P+j].gpu_ms);SUMMARY(pl,ps[k*P+j].plan_ms);SUMMARY(pi,pi_estimate_ms(&ps[k*P+j]));
        fprintf(md,"| %s | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.3f | %.1f | %.0f | %.0f | %.0f | %.0f | %.0f | %.2f | %.2f | %.3f | %.3f | %.2f | %.2f | %.2f |\n",
            opt.policy[j].name,cov.mean,cov.p10,cov.min,bs.mean,bs.p10,bs.min,px.mean,lr.mean,dt.mean,dr.mean,dr.max,sb.mean,sb.max,os.mean,gp.mean,gp.p95,pl.mean,pl.max,pi.mean,pi.p95,pi.max);
    }
    for(int j=0;j<P;j++){
        double ratio=0,worst=0;int m=0;
        for(int k=0;k<n;k++){const RenderStats *s=&ps[k*P+j];if(s->rule_kept<0||s->drawn<1000)continue;double r=s->rule_kept/s->drawn;ratio+=r;worst=fmax(worst,fabs(r-1));m++;}
        double miss=0,miss_worst=0;for(int k=0;k<n;k++){const RenderStats *s=&ps[k*P+j];if(s->rule_missing<0||s->rule_kept<=0)continue;miss+=s->rule_missing/(s->rule_kept+s->rule_missing);miss_worst=fmax(miss_worst,s->rule_missing/(s->rule_kept+s->rule_missing));}
        if(m)fprintf(md,"\n%s: the shader's rule (on the CPU) keeps %.3f of the plan's drawn lines on average (frames with 1000+ drawn), worst %.1f %% off; lines the rule keeps but not submitted %.2f %% on average, worst %.2f %%.",
            opt.policy[j].name,ratio/m,100*worst,100*miss/n,100*miss_worst);
    }
    if(opt.temporal>0)for(int j=0;j<P;j++){
        double ratio=0;int m=0;for(int k=0;k<n;k++){const Compare *c=&cmp[k*P+j];if(c->change<0||c->ref_change<=1e-6)continue;ratio+=c->change/c->ref_change;m++;}
        if(m)fprintf(md,"\n%s: over %.3f s of the show camera the picture changes %.2f times as much as REFERENCE does (mean of %d show poses; 1 = no extra popping).",opt.policy[j].name,opt.temporal,ratio/m,m);
    }
    fprintf(md,"\n\nPolicies:\n\n");for(int j=0;j<P;j++)fprintf(md,"- **%s**: `%s`\n",opt.policy[j].name,opt.policy[j].knobs[0]?opt.policy[j].knobs:"(the run's defaults)");
    fprintf(md,"\nBy pose kind (block similarity mean / coverage mean / drawn mean):\n\n| policy |");
    for(int kind=0;kind<POSE_KINDS;kind++)fprintf(md," %s |",pose_kind_name[kind]);
    fprintf(md,"\n|---|");for(int kind=0;kind<POSE_KINDS;kind++)fprintf(md,"---|");fprintf(md,"\n");
    for(int j=0;j<P;j++){
        fprintf(md,"| %s |",opt.policy[j].name);
        for(int kind=0;kind<POSE_KINDS;kind++){
            double b=0,c=0,d=0;int m=0;
            for(int k=0;k<n;k++)if(poses[first_pose+k].kind==kind){b+=cmp[k*P+j].block_sim;c+=cmp[k*P+j].coverage;d+=ps[k*P+j].drawn;m++;}
            if(m)fprintf(md," %.3f / %.3f / %.0f |",b/m,c/m,d/m);else fprintf(md," - |");
        }
        fprintf(md,"\n");
    }
    if(opt.only<0&&opt.worst>0){
        fprintf(md,"\nWorst poses (block similarity), images REFERENCE | POLICY | DIFF (grey both, red reference only, green policy only):\n\n");
        for(int j=0;j<P;j++){
            for(int k=0;k<n;k++)order[k]=k;
            for(int a=0;a<n;a++)for(int b=a+1;b<n;b++)if(cmp[order[b]*P+j].block_sim<cmp[order[a]*P+j].block_sim){int x=order[a];order[a]=order[b];order[b]=x;}
            for(int w=0;w<opt.worst&&w<n;w++){
                int k=order[w];const Pose *p=&poses[first_pose+k];const Compare *c=&cmp[k*P+j];const RenderStats *s=&ps[k*P+j];
                fprintf(md,"- %s worst %d: pose %d (%s, t=%.2f, orbit %.2f/%.2f, zoom %.2f, pan %.2f/%.2f): block sim %.3f, coverage %.3f, %d deficit tiles of %d, drawn %.0f of %.0f in view, submitted %.0f; `%s_worst%d_pose%03d.png`\n",
                    opt.policy[j].name,w+1,first_pose+k,pose_kind_name[p->kind],p->t,p->c.orbit_x,p->c.orbit_y,p->c.zoom,p->c.pan_x,p->c.pan_y,c->block_sim,c->coverage,c->deficit_tiles,c->lit_tiles,
                    s->drawn,s->in_view,s->submitted,opt.policy[j].name,w+1,first_pose+k);
            }
        }
    }
    #undef SUMMARY
    fclose(md);
    printf("Report: %s/report.md (%d poses x %d policies in %.0f s)\n",opt.out,n,P,wall()-run_started);
    /* summary to stdout */
    snprintf(path,sizeof(path),"%s/report.md",opt.out);FILE *again=fopen(path,"r");
    if(again){char row[2048];int lines=0;while(fgets(row,sizeof(row),again)&&lines<12+P){fputs(row,stdout);lines++;}fclose(again);}
    UnloadRenderTexture(target);tree_free();CloseWindow();
    return 0;
}

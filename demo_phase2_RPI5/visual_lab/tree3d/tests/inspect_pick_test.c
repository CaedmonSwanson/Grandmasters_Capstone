/* inspect lane: the primary's pick (tree_inspect.inc: chunk boxes first, then the lines of the
 * chunks under the pointer) against a brute-force scan of every line the frame drew, for 1,500
 * pointers at each of five poses of the live show (half of them on drawn line ends), on a saved
 * live session, with the program's own loader, layout, chunks and MAX_EDGES plan. No window.
 *     build/visual_inspect_pick_check SESSION [MAX_EDGES_PERCENT]      (run from the project)
 * Exit 1 if any pick differs. */
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../live_view.c"
typedef struct {float orbit_x,orbit_y,zoom,pan_x,pan_y;Vector3 world_pan;} ViewOffset;
static Trace trace;
static Font font,mono;
static Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255},bg={4,13,11,255};
static int shown_edges;static unsigned live_turn;
static float sat(float x){return fmaxf(0,fminf(1,x));}
static float mixf(float a,float b,float t){return a+(b-a)*t;}
static float smooth(float x){x=sat(x);return x*x*(3-2*x);}
static Color alpha(Color c,float a){c.a=(unsigned char)(255*sat(a));return c;}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
static void line(Vector3 a,Vector3 b,Color c){DrawLine3D(a,b,c);}
static void text(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.5f,c);}
static Vector2 measure(Font f,const char*s,float size){return MeasureTextEx(f,s,size,.5f);}
static Camera3D offset_camera(Camera3D c,ViewOffset control){c.position=Vector3Add(c.target,Vector3Scale(Vector3Subtract(c.position,c.target),control.zoom));return c;}
static int search_context_iteration(double t){int d=1+(int)floor(fmax(0,t)*4);return d>8?8:d;}
#define SCENE_Y 96
#define CW 1600
#define SH 1030
#include "../tree_geometry.inc"
static char tree_script_select[16]; /* tree_explore.inc's (LAB_CAMERA_SCRIPT "select"), which this test does not include */
#include "../tree_inspect.inc"
#define WIDTH 1600
#define HEIGHT 1030
static double now_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec*1e-6;}
static uint32_t rs=12345;static uint32_t rnd(void){rs^=rs<<13;rs^=rs>>17;rs^=rs<<5;return rs;}
/* every drawn line of the plan, no box test */
static void brute(const TreeInspectFrame *fr,const InspectView *v,Vector2 p,InspectHit *best){
    const TreeDetailPlan *plan=fr->plan;const TreeMaxFrame *mf=&tree_max_frame;float spacing=tree_ply_spacing();
    for(int i=0;i<fr->draw_count&&i<16;i++){
        const TreeDraw *d=&fr->draws[i];if(d->gain<=0||d->opacity<.2f)continue;
        int kind=d->context?1:0;const TreeBlockSet *set=&tree_block_sets[kind];const TreeVertex *verts=tree_cpu_vertices[kind];const int *edge_node=tree_edge_node[kind];
        for(int j=plan->first[i];j<plan->first[i]+plan->count[i];j++){
            const TreeDetailItem *it=&tree_detail_items[j];if(!it->edges||(it->block>>30)!=kind)continue;
            const TreeBlock *b=&set->blocks[it->block&0x3fffffff];
            for(int e=0;e<it->edges;e++){
                unsigned vi=set->lines[2*((size_t)b->first+e)];const TreeVertex *pa=&verts[vi],*ch=&verts[vi+1];
                if(ch->z/spacing-1>=fr->replay+.12f)continue;
                float ca[4],cb[4];inspect_clip(v,pa->x,pa->y,pa->z,ca);inspect_clip(v,ch->x,ch->y,ch->z,cb);
                if(fr->max_mode&&mf->outer<1e29f){float x=(ch->x-v->f.center.x)*v->f.scale.x-mf->eye.x,y=(ch->y-v->f.center.y)*v->f.scale.y-mf->eye.y,z=v->f.front+(ch->z-v->f.front)*v->ds-mf->eye.z;
                    if((mf->outer-sqrtf(x*x+y*y+z*z))*mf->inv_band<.3f)continue;}
                float distance;bool parent_end,at_node;if(!inspect_segment(v,ca,cb,p,&distance,&parent_end,&at_node))continue;
                int child=edge_node[vi/2],id=parent_end?(kind?tree_context_parent[child]:trace.nodes[child].parent):child;
                inspect_offer(best,id,distance,at_node,parent_end?ca[3]:cb[3],p);
            }
        }
    }
}
int main(int argc,char **argv){
    (void)font;(void)mono;(void)ink;(void)muted;(void)mint;(void)gold;(void)bg;(void)shown_edges;
    if(argc<2){fprintf(stderr,"usage: %s SESSION [MAX_EDGES_PERCENT]\n",argv[0]);return 2;}
    const char *session=argv[1];float pct=argc>2?atof(argv[2]):100;
    lab_quality_init(NULL);
    LabLiveState state;if(!lab_live_read_turn(session,0,&state))return 1;
    Trace t={0};char error[256];if(!load_trace(session,&state,&t,error,sizeof(error),0,false)){fprintf(stderr,"%s\n",error);return 1;}
    trace=t;tree_configure(true,40);tree_detail_build_mode=1;TreeBuild *B=tree_build(&trace,true);if(!B)return 1;
    tree_install_layout(B);for(int k=0;k<2;k++){tree_block_sets[k]=B->blocks[k];tree_block_sets[k].ready=B->blocks_made[k];}
    tree_cpu_vertices[0]=B->vertices;tree_cpu_vertices[1]=B->context_vertices;tree_uploaded=true;tree_set_replay_limit(10);
    tree_max_table[0].value=pct;
    printf("tree.detail %.0f, MAX_EDGES %.3g%%, %d edges + %d context, maps %s\n",tree_detail_setting(),pct,tree_edge_count,tree_context_count,tree_edge_node[0]&&tree_edge_node[1]?"present":"MISSING");
    float poses[]={.9f,7,17.5f,22,38};float zooms[]={1,1,1,1,1};
    long total=0,same=0,both_none=0,mismatch=0;double fast_ms=0,slow_ms=0,worst_fast=0;long fast_lines=0;
    for(int pi=0;pi<5;pi++){
        ViewOffset control={0,0,zooms[pi],0,0,{0,0,0}};
        TreeFocus f=tree_focus(poses[pi]);Camera3D c=tree_camera(0,poses[pi],control);TreeReplay pb=tree_replay(poses[pi],false);
        Matrix view=MatrixLookAt(c.position,c.target,c.up),proj=MatrixPerspective(c.fovy*DEG2RAD,(double)WIDTH/HEIGHT,.01,10000),mvp=MatrixMultiply(view,proj);
        TreeTuning q=tree_tuning(false);float gain=1+.8f*powf(f.ply,1.5f);TreeDraw draws[16];int n=0;
        draws[n++]=(TreeDraw){true,1,pb.preview,2+gain*.62f,1};
        for(int old=1;old<f.iteration;old++){float op=tree_iteration_retention(old,poses[pi]);if(op>0)draws[n++]=(TreeDraw){false,old,old,gain,op};}
        draws[n++]=(TreeDraw){false,f.iteration,f.iteration,gain,1};
        float ds=tree_depth_scale(f),spacing=tree_ply_spacing();
        TreeCull cull={mvp,f.center.x,f.center.y,f.scale.x,f.scale.y,f.front,ds,spacing,12.f/WIDTH,12.f/HEIGHT,pb.depth+.12f,q.alpha_floor,false};
        static TreeDetailPlan plan;tree_max_plan(&q,draws,n,f,c,mvp,pb.depth+.12f,HEIGHT,&cull,false,&plan);
        /* the frame's record, as tree_scene_recorded makes it (tree_pick_last) */
        tree_pick_begin(f,c,mvp,WIDTH,HEIGHT,.01f);tree_pick_last.clock_reveal=pb.depth+.12f;
        tree_pick_distance(tree_max_frame.eye,tree_max_frame.outer,tree_max_frame.inv_band);tree_pick_plan(draws,n,&plan);
        TreeInspectFrame fr={f,c,mvp,WIDTH,HEIGHT,draws,n,&plan,true,NULL,0,f.iteration,pb.depth,NULL,0,false,1,&tree_pick_last,.01f,true};
        InspectView v;inspect_view(&fr,&v);
        long pose_mismatch=0;
        for(int k=0;k<1500;k++){
            Vector2 p={(float)(rnd()%WIDTH),(float)(rnd()%HEIGHT)};
            /* half the pointers on drawn line ends, where picks matter */
            if(k%2){int i=rnd()%(plan.items?plan.items:1);const TreeDetailItem *it=&tree_detail_items[i];int kind=it->block>>30;const TreeBlockSet *set=&tree_block_sets[kind];
                const TreeBlock *b=&set->blocks[it->block&0x3fffffff];if(it->edges){unsigned vi=set->lines[2*((size_t)b->first+rnd()%it->edges)];const TreeVertex *ch=&tree_cpu_vertices[kind][vi+1];
                float cl[4];inspect_clip(&v,ch->x,ch->y,ch->z,cl);if(cl[3]>.01f){p=inspect_screen(&v,cl);p.x+=(float)((int)(rnd()%7)-3);p.y+=(float)((int)(rnd()%7)-3);}}}
            InspectHit a={0},b={0};insp.lines_tested=0;
            double t0=now_ms();inspect_pick_lines(&fr,&v,p,&a,INSPECT_FIND_NONE,NULL);double t1=now_ms();fast_lines+=insp.lines_tested;
            brute(&fr,&v,p,&b);double t2=now_ms();
            fast_ms+=t1-t0;slow_ms+=t2-t1;if(t1-t0>worst_fast)worst_fast=t1-t0;total++;
            if(!a.id&&!b.id)both_none++;
            if(a.id==b.id||(a.id&&b.id&&fabsf(a.rank-b.rank)<1e-4f))same++;else{mismatch++;pose_mismatch++;if(mismatch<6)printf("  mismatch at (%.0f,%.0f): boxes #%d %.2f px, brute #%d %.2f px\n",p.x,p.y,a.id,a.distance,b.id,b.distance);}
        }
        printf("pose t=%.1f (ply %.2f): %d items, %ld mismatches of 1500\n",poses[pi],f.ply,plan.items,pose_mismatch);
    }
    printf("%ld pointers: %ld same pick (%ld with nothing in reach), %ld different; chunk boxes %.3f ms mean %.3f worst (%ld lines mean), brute force %.3f ms mean\n",
           total,same,both_none,mismatch,fast_ms/total,worst_fast,fast_lines/total,slow_ms/total);
    return mismatch?1:0;
}

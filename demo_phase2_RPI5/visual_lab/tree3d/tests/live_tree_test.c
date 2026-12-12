/* Pure layout/camera regression. No window or GPU context is opened. */
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int parent,ply,iteration,status,flags,score,best,first,next;
    unsigned int size;
    char san[20];
} Node;
typedef struct {Node *nodes;int count,max_ply,iterations,roots[65],deepest;} Trace;
typedef struct {float zoom;} ViewOffset;
static Trace trace;
static Font font,mono;
static Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255},bg={4,13,11,255};
static int shown_edges;
static float sat(float x){return fmaxf(0,fminf(1,x));}
static float mixf(float a,float b,float t){return a+(b-a)*t;}
static float smooth(float x){x=sat(x);return x*x*(3-2*x);}
static Color alpha(Color c,float a){c.a=(unsigned char)(255*sat(a));return c;}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
static void line(Vector3 a,Vector3 b,Color c){DrawLine3D(a,b,c);}
static void text(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.5f,c);}
static Vector2 measure(Font f,const char*s,float size){return MeasureTextEx(f,s,size,.5f);}
static Camera3D offset_camera(Camera3D c,ViewOffset control){(void)control;return c;}
static int search_context_iteration(double t){int d=1+(int)floor(fmax(0,t)*4);return d>8?8:d;}
/* Stands in for visual_lab/quality.c: every picture-quality knob at its original value. */
float lab_quality(const char *name,float original){(void)name;return original;}
bool lab_quality_is_original(void){return false;}
#include "../tree_geometry.inc"

static int append_node(int parent,int ply,int depth,const char *san){
    int id=++trace.count;assert(id<10000);
    Node*n=&trace.nodes[id];n->parent=parent;n->ply=ply;n->iteration=depth;
    n->status=id%7==0?3:2;n->flags=id%11==0?2:0;snprintf(n->san,sizeof(n->san),"%s",san);
    if(ply<depth){
        /* Reverse search order in alternate iterations; the position's legal
         * candidate set and move identities remain unchanged. */
        int left,right;
        if(depth%2){left=append_node(id,ply+1,depth,"a3");right=append_node(id,ply+1,depth,"h6");}
        else{right=append_node(id,ply+1,depth,"h6");left=append_node(id,ply+1,depth,"a3");}
        n=&trace.nodes[id];n->first=depth%2?left:right;
        trace.nodes[n->first].next=depth%2?right:left;
        int choice_depth=depth==10?9:depth; /* Last PV only extends. */
        int choose_left=(choice_depth+ply)%2;
        if(depth==6)choose_left=ply<3?(5+ply)%2:ply==3?1:0;
        n->best=choose_left?left:right;
        n->size=1+trace.nodes[left].size+trace.nodes[right].size;
    }else n->size=1;
    return id;
}
static void same_focus(TreeFocus a,TreeFocus b){
    assert(a.center.x==b.center.x&&a.center.y==b.center.y);
    assert(a.scale.x==b.scale.x&&a.scale.y==b.scale.y);
    assert(a.ply==b.ply&&a.front==b.front&&a.focus==b.focus&&a.iteration==b.iteration&&a.switching==b.switching);
}
static Vector3 camera_to_tree(Vector3 p,TreeFocus focus){
    return(Vector3){p.x/focus.scale.x+focus.center.x,p.y/focus.scale.y+focus.center.y,
        focus.front+(p.z-focus.front)/tree_depth_scale(focus)};
}
/* Independently intersect the gold polyline with a point's Z plane.
 * Compare in displayed XY units so a small raw-coordinate error cannot hide
 * an off-axis camera after magnification. Allow only float roundoff. */
static Vector3 check_gold_point(Vector3 p,TreeFocus focus){
    int *pv=tree_iteration_pv[focus.iteration],count=tree_iteration_pv_count[focus.iteration];
    assert(count>0);
    Vector3 a=tree_position(pv[0],0),b=a;
    double fraction=0;
    if(p.z>a.z&&count>1){
        int segment=0;
        while(segment+2<count&&tree_position(pv[segment+1],0).z<p.z)segment++;
        a=tree_position(pv[segment],0);b=tree_position(pv[segment+1],0);
        fraction=((double)p.z-a.z)/(b.z-a.z);
        assert(fraction>=-1e-6&&fraction<=1+1e-6);
    }else assert(p.z<=a.z+.001f); /* Straight approach before the root. */
    double x=a.x+((double)b.x-a.x)*fraction,y=a.y+((double)b.y-a.y)*fraction;
    double tol_x=4*FLT_EPSILON*fmax(1,fmax(fabs(a.x),fabs(b.x)))*focus.scale.x+1e-5;
    double tol_y=4*FLT_EPSILON*fmax(1,fmax(fabs(a.y),fabs(b.y)))*focus.scale.y+1e-5;
    assert(fabs((p.x-x)*focus.scale.x)<tol_x);
    assert(fabs((p.y-y)*focus.scale.y)<tol_y);
    return(Vector3){(float)x,(float)y,p.z};
}
static void check_camera_above_gold(float time){
    TreeFocus focus=tree_focus(time);Camera3D camera=tree_camera(0,time,(ViewOffset){1});
    float depth_scale=tree_depth_scale(focus);assert(depth_scale>0&&depth_scale<=1);
    float lift=tree_camera_height()*depth_scale;assert(lift>0);
    Vector3 offset={0,lift,0};
    Vector3 eye=camera_to_tree(Vector3Subtract(camera.position,offset),focus);
    Vector3 target=camera_to_tree(Vector3Subtract(camera.target,offset),focus);
    assert(fabsf(eye.z-focus.front)<.001f);
    /* Inverting compressed Z amplifies float quantization near a large
     * absolute front. Bound that roundoff, then evaluate XY at the exact
     * intended logical-ply plane rather than a noisy reconstructed Z. */
    float z_tolerance=4*FLT_EPSILON*fmaxf(1,fmaxf(fabsf(focus.front),fabsf(camera.target.z)))/depth_scale+.001f;
    float aim_z=focus.ply*tree_ply_spacing();
    assert(fabsf(target.z-aim_z)<z_tolerance);target.z=aim_z;
    assert(target.z>eye.z&&camera.target.z>camera.position.z);
    /* Camera translation follows the logical PV point in XY while its Z
     * trails behind. Looking straight forward must never turn toward a
     * different segment, including on the return/new-PV legs. */
    assert(camera.position.x==camera.target.x&&camera.position.y==camera.target.y);
    assert(eye.x==target.x&&eye.y==target.y);
    check_gold_point((Vector3){eye.x,eye.y,aim_z},focus);
    Vector3 gold=check_gold_point(target,focus);
    /* Equal eye/aim elevation puts the gold destination below center by a
     * fixed viewing angle. It stays horizontally centered as XY pans along
     * the actual PV, regardless of compression, depth, or branch changes. */
    gold=(Vector3){(gold.x-focus.center.x)*focus.scale.x,(gold.y-focus.center.y)*focus.scale.y,
        focus.front+(gold.z-focus.front)*depth_scale};
    Vector3 forward=Vector3Normalize(Vector3Subtract(camera.target,camera.position));
    assert(fabsf(forward.x)<1e-6f&&fabsf(forward.y)<1e-6f&&fabsf(forward.z-1)<1e-6f);
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,camera.up));
    Vector3 screen_up=Vector3CrossProduct(right,forward);
    Vector3 to_gold=Vector3Subtract(gold,camera.position);
    float depth=Vector3DotProduct(to_gold,forward);assert(depth>0);
    float vertical=Vector3DotProduct(to_gold,screen_up)/(depth*tanf(camera.fovy*DEG2RAD*.5f));
    float horizontal=Vector3DotProduct(to_gold,right)/(depth*tanf(camera.fovy*DEG2RAD*.5f));
    float expected_vertical=-tanf(TREE_VIEW_ANGLE_DEGREES*DEG2RAD)/tanf(camera.fovy*DEG2RAD*.5f);
    assert(expected_vertical<-.37f&&expected_vertical>-.39f);
    assert(fabsf(vertical-expected_vertical)<.005f&&fabsf(horizontal)<.005f);
    Vector3 raw=tree_position(focus.focus,0),projected=tree_focused_position(focus.focus,focus);
    Vector3 restored=camera_to_tree(projected,focus);
    float roundtrip_z=4*FLT_EPSILON*fmaxf(1,fmaxf(fabsf(focus.front),fabsf(projected.z)))/depth_scale+.001f;
    assert(fabsf(restored.z-raw.z)<roundtrip_z);
    assert(fabsf(restored.x-raw.x)<4*FLT_EPSILON*fmaxf(1,fabsf(raw.x)));
    assert(fabsf(restored.y-raw.y)<4*FLT_EPSILON*fmaxf(1,fabsf(raw.y)));
}
static void check_child_territories(void){
    for(int id=1;id<=trace.count;id++){
        assert(fabsf(tree_position(id,0).z-trace.nodes[id].ply*tree_ply_spacing())<.001f);
        TreeTerritory parent=tree_territory[id];
        for(int a=trace.nodes[id].first;a;a=trace.nodes[a].next){
            TreeTerritory x=tree_territory[a];
            assert(x.w>0&&x.h>0);
            assert(x.x>=parent.x-1e-12&&x.y>=parent.y-1e-12);
            assert(x.x+x.w<=parent.x+parent.w+1e-12&&x.y+x.h<=parent.y+parent.h+1e-12);
            for(int b=trace.nodes[a].next;b;b=trace.nodes[b].next){
                TreeTerritory y=tree_territory[b];
                double overlap_x=fmin(x.x+x.w,y.x+y.w)-fmax(x.x,y.x);
                double overlap_y=fmin(x.y+x.h,y.y+y.h)-fmax(x.y,y.y);
                assert(overlap_x<=1e-12||overlap_y<=1e-12);
            }
        }
    }
}
static void check_zoom_progress(const TreeSlot slots[11]){
    double gains[11]={0},minimum=1e30,maximum=0,first=0,last=0;
    for(int d=1;d<=10;d++){
        int levels=slots[d].exit-slots[d].to;
        if(levels<=0)continue;
        TreeFocus a=tree_focus((float)slots[d].normal),b=tree_focus((float)slots[d].end);
        double gain=.5*(log((double)b.scale.x/a.scale.x)+log((double)b.scale.y/a.scale.y))-
            log((double)tree_depth_scale(b)/tree_depth_scale(a));
        gains[d]=gain/levels;assert(gains[d]>.0001);
        if(gains[d]<minimum)minimum=gains[d];if(gains[d]>maximum)maximum=gains[d];
        for(int tick=0;tick<16;tick++){
            double step=TREE_FORWARD_SLOT_SECONDS/16;
            a=tree_focus((float)(slots[d].normal+tick*step));
            b=tree_focus((float)(slots[d].normal+(tick+1)*step));
            double part=.5*(log((double)b.scale.x/a.scale.x)+log((double)b.scale.y/a.scale.y))-
                log((double)tree_depth_scale(b)/tree_depth_scale(a));
            assert(part>0); /* Zoom starts immediately and never stalls mid-slot. */
            assert(part*16>gain*.5&&part*16<gain*2);
        }
        if(d<=3)first+=gains[d];if(d>=8)last+=gains[d];
    }
    assert(maximum<minimum*2);
    assert(first>last*.5&&first<last*2); /* No early plateau / late burst. */
}
static void check_iteration_retention(const TreeSlot slots[11]){
    /* Depth 2 returns one level, then follows one new edge. The outgoing
     * depth-1 tree stays fully visible through that edge; its fade therefore
     * occupies the following two-second ordinary exploration, not 0.5s. */
    TreeSlot next=slots[2];
    assert(next.from-next.shared==1&&next.to-next.shared==1);
    double handoff=next.start+TREE_ROUTE_SECONDS_PER_PLY;
    assert(tree_iteration_retention(1,handoff-.0001)==0); /* Still primary before handoff. */
    assert(tree_iteration_retention(1,handoff)==1);
    assert(tree_iteration_retention(1,next.normal)==1);
    assert(fabsf(tree_iteration_retention(1,next.normal+TREE_FORWARD_SLOT_SECONDS*.5)-.5f)<1e-6f);
    assert(tree_iteration_retention(1,next.end)==0);
    /* A longer reroute reaches both retention boundaries before ordinary
     * exploration begins. Its longer retreat must not consume retention. */
    next=slots[8];
    assert(next.from-next.shared>=3&&next.to-next.shared>=3);
    handoff=next.start+(next.from-next.shared)*TREE_ROUTE_SECONDS_PER_PLY;
    assert(tree_iteration_retention(7,handoff-.0001)==0);
    assert(tree_iteration_retention(7,handoff)==1);
    assert(tree_iteration_retention(7,handoff+TREE_ROUTE_SECONDS_PER_PLY)==1);
    assert(fabsf(tree_iteration_retention(7,handoff+1.5*TREE_ROUTE_SECONDS_PER_PLY)-.5f)<1e-6f);
    assert(tree_iteration_retention(7,handoff+2*TREE_ROUTE_SECONDS_PER_PLY)==0);
    assert(handoff+2*TREE_ROUTE_SECONDS_PER_PLY<next.normal);
    /* An unchanged final PV has only its one normal forward level left.
     * The old tree remains fully retained even if wall time keeps passing. */
    next=slots[10];assert(next.start==next.normal);
    assert(tree_iteration_retention(9,next.start-.0001)==0);
    assert(tree_iteration_retention(9,next.start)==1);
    assert(tree_iteration_retention(9,next.end)==1);
    assert(tree_iteration_retention(9,next.end+100)==1);
    tree_set_replay_limit(9);assert(tree_iteration_retention(9,next.start)==0);
    tree_set_replay_limit(10);
    const int old[]={1,7,9};float sampled[701][3];
    for(int tick=0;tick<=700;tick++)for(int i=0;i<3;i++)sampled[tick][i]=tree_iteration_retention(old[i],tick*.1);
    for(int tick=700;tick>=0;tick--)for(int i=0;i<3;i++)assert(sampled[tick][i]==tree_iteration_retention(old[i],tick*.1));
}
/* The binary fixture gives every full move path an independent heap index.
 * A repeated SAN under another parent is therefore a different path, while
 * the same path in a later iteration must not add another history edge. */
static unsigned binary_path(int id){
    unsigned bits=0,length=0;
    for(int at=id;trace.nodes[at].parent;at=trace.nodes[at].parent){
        assert(!strcmp(trace.nodes[at].san,"a3")||!strcmp(trace.nodes[at].san,"h6"));
        if(!strcmp(trace.nodes[at].san,"h6"))bits|=1u<<length;
        length++;
    }
    return(1u<<length)|bits;
}
static void check_binary_context(void){
    int first[2048]={0},unique=0;
    for(int id=1;id<=trace.count;id++){
        if(!trace.nodes[id].parent){assert(!tree_context_selected[id]);continue;}
        unsigned path=binary_path(id);assert(path<2048);
        bool earliest=first[path]==0;
        assert((tree_context_selected[id]!=0)==earliest);
        if(!earliest)continue;
        first[path]=id;unique++;
        unsigned prefix=path>>1;
        int canonical_parent=prefix==1?trace.nodes[id].parent:first[prefix];
        assert(canonical_parent>0&&tree_context_parent[id]==canonical_parent);
        assert(trace.nodes[canonical_parent].ply+1==trace.nodes[id].ply);
        assert(prefix==1||tree_context_selected[canonical_parent]);
        Vector3 expected=tree_position(canonical_parent,0),local=tree_position(trace.nodes[id].parent,0);
        assert(expected.x==local.x&&expected.y==local.y&&expected.z==local.z);
    }
    assert(unique==(1<<(trace.deepest+1))-2&&tree_context_count==unique);
    int added=0;
    for(int depth=1;depth<=trace.deepest;depth++){
        assert(tree_context_edges[depth]==1<<depth);
        added+=tree_context_edges[depth];
    }
    assert(added==unique);
}
/* Far-first thinning is a pure function of the camera pose and the uploaded
 * geometry. The sample must account for every drawn edge; a budget must keep
 * the near levels whole, never exceed itself beyond them, and be repeatable. */
static void check_thinning(void){
    int edges[2]={0},next=0;
    for(int kind=0;kind<2;kind++)for(int d=0;d<65;d++)for(int p=0;p<TREE_LOD_LEVELS;p++){
        TreeLodBucket b=tree_lod_bucket[kind][d][p];edges[kind]+=b.edges;
        assert(b.first==next&&b.samples==(b.edges<TREE_LOD_SAMPLES?b.edges:TREE_LOD_SAMPLES));next+=b.samples;
        for(int k=0;k<b.samples;k++){
            TreeLodSample sample=tree_lod_sample[b.first+k];assert(sample.ply==p&&p>0);
            assert(sample.bx>=-1.5f&&sample.bx<=1.5f&&sample.by>=-1&&sample.by<=1); /* inside the root territory */
        }
    }
    assert(edges[0]==tree_edge_count&&edges[1]==tree_context_count);
    assert(tree_lod_line_pixels(-.5f,0,1,.5f,0,1,800,515)==800);     /* wholly in view: its longer axis */
    assert(tree_lod_line_pixels(0,0,1,3,0,1,800,515)==800);          /* cut at the right edge */
    assert(tree_lod_line_pixels(2,2,1,3,3,1,800,515)==0);            /* outside */
    assert(tree_lod_line_pixels(0,0,-1,.5f,0,-2,800,515)==0);        /* behind the eye */
    assert(tree_lod_line_pixels(0,0,-1,0,.5f,1,800,515)>0);          /* crossing the eye plane */
    TreeFocus f=tree_focus(0);Camera3D c=tree_camera(0,0,(ViewOffset){1});
    Matrix mvp=MatrixMultiply(MatrixLookAt(c.position,c.target,c.up),MatrixPerspective(c.fovy*DEG2RAD,1600.0/1030,.01,10000));
    const TreeDraw draws[2]={{true,1,10,2,1},{false,10,10,1,1}};
    const float point[3]={TREE_POINT_PX*(TREE_EYE_TRAIL_PLY+1.5f)*tree_ply_spacing()*tree_depth_scale(f),3,TREE_POINT_PX};
    TreeTuning q={.share=.6f,.boost=3,.near_plies=2};
    TreeLodPlan all,near,plan,again,more;
    q.log=true;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&all);q.log=false;
    assert(all.estimate>20000&&all.planned==all.estimate);
    for(int p=0;p<TREE_LOD_LEVELS;p++)assert(all.kept[p]==1&&all.levels[p][0]==2&&all.levels[p][2]==1);
    q.budget=1;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&near);
    q.budget=all.estimate*.25f;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&plan);
    tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&again);
    assert(!memcmp(&plan,&again,sizeof(plan)));
    assert(plan.estimate==all.estimate&&plan.planned<plan.estimate);
    assert(plan.planned<=near.planned+q.budget*1.001f);
    bool thinned=false;
    for(int p=1;p<TREE_LOD_LEVELS;p++){
        if(p<=2){assert(plan.kept[p]==1&&near.kept[p]==1);continue;} /* camera ply 0 + two near plies */
        assert(plan.kept[p]>=near.kept[p]&&plan.kept[p]<=1);
        if(plan.kept[p]<1){
            thinned=true;assert(plan.levels[p][0]==plan.kept[p]&&plan.levels[p][1]>0);
            assert(plan.levels[p][2]>=1&&plan.levels[p][2]<=q.boost);
        }else assert(plan.levels[p][0]==2);
    }
    assert(thinned);
    q.budget*=2;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&more);
    assert(more.planned>=plan.planned);
    for(int p=1;p<TREE_LOD_LEVELS;p++)assert(more.kept[p]>=plan.kept[p]-1e-6f);
    /* Charging every edge and point in view raises the cost by exactly that much. */
    q.budget=0;q.log=true;q.primitive=90;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&plan);q.log=false;q.primitive=0;
    assert(plan.primitives>100&&plan.primitives==all.primitives&&plan.primitives_planned==plan.primitives);
    assert(fabsf(plan.estimate-(all.estimate+90*all.primitives))<all.estimate*1e-4f);
    /* A frame within the slack over its budget is drawn whole; far over it, the budget holds. */
    q.slack=.15f;q.budget=all.estimate/1.1f;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&plan);
    for(int p=1;p<TREE_LOD_LEVELS;p++)assert(plan.kept[p]==1&&plan.levels[p][0]==2);
    q.budget=all.estimate/1.4f;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&plan);
    assert(plan.planned<plan.estimate&&plan.planned>q.budget&&plan.planned<=near.planned+q.budget*1.151f);
    q.budget=all.estimate*.25f;tree_lod_plan(&q,draws,2,f,mvp,1680,12,1600,1030,1,point,&plan);
    assert(!memcmp(&plan,&again,sizeof(plan)));
}
static void check_wide_grid(void){
    trace=(Trace){0};trace.nodes=calloc(100,sizeof(Node));assert(trace.nodes);
    const int fanout[]={5,7,20};
    for(int iteration=1;iteration<=3;iteration++){
        int root=++trace.count;trace.roots[iteration]=root;
        trace.nodes[root]=(Node){.iteration=iteration,.status=2,.size=(unsigned)fanout[iteration-1]+1};
        snprintf(trace.nodes[root].san,20,"ROOT");
        for(int move=0;move<fanout[iteration-1];move++){
            int id=++trace.count;
            trace.nodes[id]=(Node){.parent=root,.ply=1,.iteration=iteration,.status=2,.size=1,.next=trace.nodes[root].first};
            snprintf(trace.nodes[id].san,20,"m%02d",move);
            trace.nodes[root].first=id;
        }
        trace.nodes[root].best=root+1;
    }
    trace.deepest=trace.iterations=3;trace.max_ply=1;
    tree_configure(true,40);assert(tree_layout());check_child_territories();
    for(int iteration=1;iteration<=3;iteration++){
        int root=trace.roots[iteration],first=trace.nodes[root].first;
        bool different_x=false,different_y=false;
        for(int id=first;id;id=trace.nodes[id].next){
            different_x|=fabs(tree_territory[id].x-tree_territory[first].x)>1e-9;
            different_y|=fabs(tree_territory[id].y-tree_territory[first].y)>1e-9;
        }
        assert(different_x&&different_y); /* A genuine 2D fan, including incomplete last rows. */
    }
    tree_free();free(trace.nodes);trace=(Trace){0};
}
int main(void){
    trace.nodes=calloc(10000,sizeof(Node));assert(trace.nodes);
    for(int depth=1;depth<=10;depth++)trace.roots[depth]=append_node(0,0,depth,"ROOT");
    trace.max_ply=trace.deepest=trace.iterations=10;
    tree_configure(true,40);assert(tree_layout());
    check_binary_context();check_child_territories();check_thinning();
    TreeSlot slots[11];tree_schedule(slots);
    assert(TREE_FORWARD_SLOT_SECONDS==2&&TREE_ROUTE_SECONDS_PER_PLY==.5);
    assert(tree_display_iteration(0)==1&&tree_display_iteration(1.999f)==1&&tree_clock(2).iteration==2);
    assert(tree_total_duration()>20&&tree_clock(tree_total_duration()).iteration==10);
    assert(tree_replay(0,false).preview==6&&tree_replay((float)slots[2].start,false).preview==7);
    assert(tree_replay(0,true).iteration==10&&!tree_replay(0,true).building);
    assert(slots[6].from==5&&slots[6].shared==3&&slots[6].to==5);
    assert(slots[6].normal-slots[6].start==2); /* 5 -> 3 -> 5, half a second per edge. */
    assert(slots[10].normal==slots[10].start); /* Last PV only extends. */
    for(int d=1;d<=10;d++){
        assert(slots[d].end-slots[d].normal==TREE_FORWARD_SLOT_SECONDS);
        if(d>1)assert(slots[d].start==slots[d-1].end);
        TreeClock start=tree_clock(slots[d].start),normal=tree_clock(slots[d].normal);
        assert(start.iteration==d&&start.base_time==(d-1)*4);
        assert(normal.iteration==d&&normal.leg==TREE_ROUTE_NORMAL&&normal.elapsed==0);
        assert(normal.base_time==(d-1)*4);
        int route_edges=slots[d].from+slots[d].to-2*slots[d].shared;
        for(int edge=0;edge<route_edges;edge++){
            double edge_time=slots[d].start+edge*TREE_ROUTE_SECONDS_PER_PLY;
            TreeClock route=tree_clock(edge_time);
            int up=slots[d].from-slots[d].shared;
            assert(route.leg==(edge<up?TREE_ROUTE_BACKTRACK:TREE_ROUTE_NEW_PV));
            assert(route.pv_iteration==(edge<up?slots[d].previous:d));
            assert(route.base_time==(d-1)*4&&route.iteration==d);
            assert(route.ply==(edge<up?slots[d].from-edge:slots[d].shared+edge-up));
            assert(route.duration==(edge<up?up:route_edges-up)*TREE_ROUTE_SECONDS_PER_PLY);
            TreeFocus f=tree_focus((float)edge_time);
            assert(f.ply==route.ply); /* Two actual levels per second. */
        }
    }
    /* Equal territories are determined by move identity, not search order or
     * descendant counts. Same paths at later iterations must exactly align. */
    for(int a=1;a<=10;a++)for(int b=a+1;b<=10;b++){
        int p=trace.roots[a];
        for(int ply=0;ply<=a;ply++){
            int q=tree_corresponding_node(p,b);assert(trace.nodes[q].iteration==b);
            TreeTerritory x=tree_territory[p],y=tree_territory[q];
            assert(x.x==y.x&&x.y==y.y&&x.w==y.w&&x.h==y.h);
            if(ply<a)p=trace.nodes[p].first;
        }
    }
    /* Axial speed is a property of actual ply, not recorded subtree density.
     * Each normal slot covers its actual level range uniformly across two
     * seconds, including the first slot after landing on a different PV. */
    for(int d=1;d<=10;d++){
        TreeSlot slot=slots[d];float levels=(float)(slot.exit-slot.to);
        TreeFocus first=tree_focus((float)slot.normal);
        for(int quarter=1;quarter<=4;quarter++){
            double at=slot.normal+TREE_FORWARD_SLOT_SECONDS*quarter/4;
            TreeFocus f=tree_focus((float)at);
            assert(fabsf(f.ply-(slot.to+levels*quarter/4))<.0001f);
            assert(fabsf(f.front-first.front-tree_ply_spacing()*levels*quarter/4)<.01f);
            /* Companion counters retain their four-unit bins while wall
             * time advances twice as quickly through each normal slot. */
            assert(fabs(tree_clock(at).base_time-((d-1)*4+quarter))<1e-6);
        }
        for(int tick=0;tick<16;tick++){
            double step=TREE_FORWARD_SLOT_SECONDS/16;
            TreeFocus a=tree_focus((float)(slot.normal+tick*step));
            TreeFocus b=tree_focus((float)(slot.normal+(tick+1)*step));
            float expected=tree_ply_spacing()*levels/16;
            assert(fabsf(b.front-a.front-expected)<.01f);
            if(levels>0)assert(b.front>a.front); /* No arrival dead zone. */
        }
        int up=slot.from-slot.shared,down=slot.to-slot.shared;
        for(int quarter=0;quarter<(up+down)*4;quarter++){
            double step=TREE_ROUTE_SECONDS_PER_PLY*.25;
            double at=slot.start+quarter*step;
            TreeFocus a=tree_focus((float)at),b=tree_focus((float)(at+step));
            float expected=(quarter<up*4?-1.f:1.f)*tree_ply_spacing()*.25f;
            assert(fabsf(b.front-a.front-expected)<.01f);
        }
    }
    check_zoom_progress(slots);
    check_iteration_retention(slots);
    /* The former 800/1500-record thresholds made several slots almost static
     * and the next iteration reframe in a burst. Changing only those metadata
     * counts must not change any part of the camera pose. */
    const float density_times[]={.1f,1,3.9f,4.5f,6,8.2f,12.3f,16.5f,20.5f,24.5f,28,32,40,60,74.5f};
    TreeFocus density_saved[sizeof(density_times)/sizeof(*density_times)];
    for(unsigned k=0;k<sizeof(density_times)/sizeof(*density_times);k++)density_saved[k]=tree_focus(density_times[k]);
    unsigned *sizes=malloc(((size_t)trace.count+1)*sizeof(*sizes));assert(sizes);
    for(int id=1;id<=trace.count;id++)sizes[id]=trace.nodes[id].size;
    const unsigned thresholds[]={799,800,1499,1500};
    for(unsigned pass=0;pass<sizeof(thresholds)/sizeof(*thresholds);pass++){
        for(int id=1;id<=trace.count;id++)trace.nodes[id].size=thresholds[(id+pass)%4];
        for(unsigned k=0;k<sizeof(density_times)/sizeof(*density_times);k++)same_focus(density_saved[k],tree_focus(density_times[k]));
    }
    for(int id=1;id<=trace.count;id++)trace.nodes[id].size=sizes[id];free(sizes);
    /* Rebuild an actual shallower forest, then append the later immutable
     * iterations. Earlier poses must be bit-identical, not merely continuous
     * within the fully loaded fixture. */
    int full_count=trace.count;TreeFocus before_upload=tree_focus((float)(slots[3].normal+1.3));
    tree_free();trace.count=trace.roots[5]-1;trace.deepest=trace.iterations=trace.max_ply=4;
    assert(tree_layout());check_binary_context();check_child_territories();same_focus(before_upload,tree_focus((float)(slots[3].normal+1.3)));
    tree_free();trace.count=full_count;trace.deepest=trace.iterations=trace.max_ply=10;
    assert(tree_layout());check_binary_context();check_child_territories();same_focus(before_upload,tree_focus((float)(slots[3].normal+1.3)));
    int switches=0;int samples=(int)(tree_total_duration()*1000);
    for(int tick=0;tick<=samples;tick++){
        float t=tick*.001f;TreeFocus f=tree_focus(t);
        assert(isfinite(f.center.x)&&isfinite(f.center.y)&&isfinite(f.scale.x)&&isfinite(f.scale.y));
        assert(f.scale.x>0&&f.scale.y>0&&f.ply>=0&&f.ply<=10&&isfinite(f.front));
        assert(f.focus>0&&f.focus<=trace.count&&trace.nodes[f.focus].iteration==f.iteration);
        check_camera_above_gold(t);
        switches+=f.switching;
    }
    assert(switches>1000);
    for(int depth=2;depth<=10;depth++){
        double start=slots[depth].start,normal=slots[depth].normal;
        for(double boundary=start;boundary<=normal;boundary+=TREE_ROUTE_SECONDS_PER_PLY){
            TreeFocus a=tree_focus((float)(boundary-.0001)),b=tree_focus((float)(boundary+.0001));
            assert(Vector2Distance(a.center,b.center)<.001f);
            float join_tolerance=tree_ply_spacing()/TREE_ROUTE_SECONDS_PER_PLY*.0002f+.01f;
            assert(fabsf(a.front-b.front)<join_tolerance);
            assert(fabsf(logf(a.scale.x/b.scale.x))<.002f&&fabsf(logf(a.scale.y/b.scale.y))<.002f);
            Camera3D ca=tree_camera(0,(float)(boundary-.0001),(ViewOffset){1});
            Camera3D cb=tree_camera(0,(float)(boundary+.0001),(ViewOffset){1});
            Vector3 eye_a=camera_to_tree(ca.position,a),eye_b=camera_to_tree(cb.position,b);
            assert(Vector3Distance(eye_a,eye_b)<join_tolerance);
            Vector3 direction_a=Vector3Normalize(Vector3Subtract(ca.target,ca.position));
            Vector3 direction_b=Vector3Normalize(Vector3Subtract(cb.target,cb.position));
            assert(Vector3Distance(direction_a,direction_b)<.01f);
        }
    }
    double route=slots[6].start;
    assert(tree_focus((float)route).ply==5&&tree_focus((float)(route+.5)).ply==4);
    assert(tree_focus((float)(route+1)).ply==3&&tree_focus((float)(route+1.5)).ply==4);
    assert(tree_focus((float)(route+2)).ply==5);
    assert(!tree_focus((float)(slots[10].normal+1)).switching);
    const float times[]={0,.7f,4.1f,5.1f,6,9.5f,13.99f,24.02f,32.8f,37,39.9f,60.2f,74.4f};
    TreeFocus saved[sizeof(times)/sizeof(*times)];
    for(unsigned i=0;i<sizeof(times)/sizeof(*times);i++)saved[i]=tree_focus(times[i]);
    for(int i=(int)(sizeof(times)/sizeof(*times))-1;i>=0;i--)same_focus(saved[i],tree_focus(times[i]));
    /* Future uploads may extend the schedule but cannot rewrite earlier
     * camera frames. An unavailable requested depth must remain requestable. */
    int counts[65];memcpy(counts,tree_iteration_pv_count,sizeof(counts));
    float early_time=(float)(slots[3].normal+TREE_FORWARD_SLOT_SECONDS*.5);
    TreeFocus early=tree_focus(early_time);
    for(int d=5;d<=10;d++)tree_iteration_pv_count[d]=0;
    assert(tree_clock(slots[4].end+.1).iteration==5);
    assert(tree_display_iteration((float)(slots[4].end+.1))==4);
    same_focus(early,tree_focus(early_time));
    double partial=tree_total_duration();
    memcpy(tree_iteration_pv_count,counts,sizeof(counts));
    assert(tree_total_duration()>partial);
    same_focus(early,tree_focus(early_time));
    /* A TT-shortened or mating PV may end before the previous camera ply.
     * Return to that real endpoint without inventing an outbound leg. */
    tree_iteration_pv_count[6]=4;
    TreeSlot shortened[11];tree_schedule(shortened);
    assert(shortened[6].from==5&&shortened[6].shared==3&&shortened[6].to==3);
    assert(shortened[6].normal-shortened[6].start==1);
    TreeFocus short_a=tree_focus((float)(shortened[6].normal-.0001));
    TreeFocus short_b=tree_focus((float)(shortened[6].normal+.0001));
    assert(fabsf(short_a.front-short_b.front)<.04f&&Vector2Distance(short_a.center,short_b.center)<.001f);
    assert(fabsf(logf(short_a.scale.x/short_b.scale.x))<.002f);
    assert(tree_focus((float)(shortened[6].normal+TREE_FORWARD_SLOT_SECONDS*.5)).ply==3);
    tree_iteration_pv_count[6]=counts[6];
    /* Depth six is the initial admitted horizon. Deeper completed geometry
     * can preview ahead without extending playback or requesting a wait. */
    tree_set_replay_limit(6);
    assert(tree_total_duration()==slots[6].end);
    assert(tree_iteration_start(7)==tree_total_duration());
    TreeClock capped=tree_clock(100000);
    assert(capped.iteration==6&&capped.pv_iteration==6&&capped.base_time==24);
    assert(capped.leg==TREE_ROUTE_NORMAL&&capped.elapsed==TREE_FORWARD_SLOT_SECONDS);
    same_focus(tree_focus((float)tree_total_duration()),tree_focus(100000));
    assert(tree_replay((float)(slots[6].normal+2),false).preview==10);
    assert(tree_replay(0,true).iteration==6); /* Portal uses selected PV. */
    double six_end=tree_total_duration();TreeFocus six_pose=tree_focus((float)six_end);
    for(int d=7;d<=10;d++)tree_iteration_pv_count[d]=0;
    assert(tree_total_duration()==six_end&&tree_clock(100000).iteration==6);
    same_focus(six_pose,tree_focus((float)six_end));
    memcpy(tree_iteration_pv_count,counts,sizeof(counts));
    assert(tree_total_duration()==six_end); /* Late uploads do not reopen it. */
    same_focus(six_pose,tree_focus((float)six_end));
    tree_set_replay_limit(7); /* Root admits the next ready iteration. */
    assert(tree_total_duration()==slots[7].end&&tree_clock(six_end).iteration==7);
    TreeFocus next_pose=tree_focus((float)six_end);
    assert(Vector2Distance(six_pose.center,next_pose.center)<.0001f);
    assert(fabsf(six_pose.front-next_pose.front)<.0001f);
    assert(fabsf(logf(six_pose.scale.x/next_pose.scale.x))<.0001f);
    tree_set_replay_limit(6);tree_free();assert(tree_layout());
    assert(tree_total_duration()==six_end); /* Rebuild preserves admission. */
    same_focus(six_pose,tree_focus((float)six_end));
    tree_set_replay_limit(0);assert(tree_total_duration()==slots[1].end);
    tree_set_replay_limit(99);assert(tree_total_duration()==slots[10].end);
    tree_set_replay_limit(6);
    /* The old recorded mode is still a fixed final PV with its original clock. */
    tree_free();tree_configure(false,15);assert(tree_layout());
    check_child_territories();assert(tree_ply_spacing()==TREE_PLY_SPACING);
    assert(tree_depth_scale(tree_focus(5))==1);
    assert(!tree_focus(5).switching&&tree_focus(5).iteration==10);
    assert(tree_total_duration()==15&&tree_replay(0,true).iteration==10);
    tree_free();free(trace.nodes);
    check_wide_grid();
    printf("Live tree: %d finite camera poses with fixed +Z orientation, actual-PV XY panning, and gold destination consistently below center; invertible depth compression and sustained early/late projected zoom; compressed live / unchanged recorded spacing; 2s depth slots with preserved 4-unit companion clock and 0.5s-per-level ancestor routes; 5 -> 3 -> 5 = 2s; continuous position/direction joins; distance-based retained-iteration handoffs; uniform forward/route speed; density-independent framing; real partial/full rebuild stability; unique path union with canonical parents; contained nonoverlapping 2D territories; append-only scheduling; stable reordered paths, reverse seeking, depth-6 admission, opportunistic extension and late-upload freeze PASS (no window)\n",samples+1);
    return 0;
}

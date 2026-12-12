/* The search tree inspector on the primary (inspect lane). Included by main.c right after
 * tree_geometry.inc: it reads the drawn geometry's own state (chunk lists, the CPU copies of
 * the vertex arrays, the MAX_EDGES frame, the layout) and main.c's text helpers.
 *
 * HOVER  Every tree frame (tree_inspect_hook, called by tree_scene_recorded inside its 3D
 *   mode) finds the node or line nearest the pointer, within INSPECT_RADIUS_PX, among what that
 *   frame drew (tree_pick_last, TreePickFrame): the chunk ranges it submitted, layer by layer,
 *   of both vertex arrays (the iteration geometry and the retained context), each line kept or
 *   dropped by the rule its shader applied (MAX_EDGES's distance cut, the coverage share map,
 *   the segments' sweep and replay order: tree_pick_keep), plus the CPU-drawn focus families
 *   (the candidate spheres) and the best line; all with the frame's own warp and MVP. The
 *   flight calls the hook from tree_scene_recorded, FLY-BY and REPLAY from tree_show.inc. A chunk is tested by its box first (eight
 *   corners projected); only the lines of chunks whose screen box holds the pointer are
 *   projected one by one. A line stands for its child node, unless the pointer is at its
 *   parent end (a junction): then that parent. The result is kept while the pointer, the
 *   camera and the geometry are unchanged (a paused, still view costs nothing).
 * CLICK  A press and release without a drag (a drag still orbits) selects what is hovered and
 *   pauses the show, as the other inspection gestures do; a click on empty space or Esc clears
 *   it; resuming (Space, RESUME, the second display) clears it too, so the presentation never
 *   flies on with a stale selection. The selected node and its path from the root are drawn
 *   bright; the second display shows the node (LabInspect, filled by inspect_position.c).
 * SCRIPT  LAB_INSPECT_SCRIPT (measurement only: a hidden window cannot be clicked), steps
 *   "SECONDS ACTION [ARGS]" separated by ';', seconds counted from the first tree frame drawn:
 *     hover X Y         the pointer at canvas point X,Y (1600 x 1200)
 *     hover-node ID     the pointer on node ID's end, following it
 *     find KIND         the pointer on a drawn node of KIND nearest the view's centre
 *     click             as a mouse click at the pointer
 *     select KIND       find, then select that node (also select-node ID)
 *     clear | pause | play | log
 *     capture NAME      the primary canvas as NAME (in LAB_CAPTURE_DIR when relative)
 *   KIND: pruned qpruned seepruned searched leaf qleaf tt unknown pv any.
 * SOURCE  The live game is read from live_view (live_view_session, live_view_state). The talk has
 *   no live view: it shows a stored search, and inspect_set_source names that session instead
 *   (its root position comes from the game's moves when session.txt lists them).
 * TALK  inspect_set_talk: the hover follows the talk's own pointer also in a hidden window, and the
 *   tooltip and the selection's line are drawn at the talk's 22 px with the talk's keys. A held tree
 *   the talk shows from a picture drawn once (held_texture) asks inspect_held_seen what of the
 *   inspector that picture holds, and inspect_held_frame keeps its marks standing. */
#include "inspect_position.h"
#include "../talk/bot_cuts.h" /* bot_session_moves: the stored search's moves (session.txt) */

#define INSPECT_RADIUS_PX 6.0f      /* how near the pointer a line or node must be */
#define INSPECT_LINE_BUDGET 600000L /* lines projected in one frame at most (a dense overview) */
typedef struct { int id;float distance,rank,depth;Vector2 at;bool on_screen; } InspectHit; /* rank: distance, + INSPECT_INTERIOR_PX off a node */
#define INSPECT_INTERIOR_PX 1.5f    /* a node under the pointer beats a line merely passing it */
typedef struct { Matrix m;TreeFocus f;float ds,w,h,focal,near; } InspectView; /* near: the frame's near plane (clip w) */
enum { INSPECT_FIND_NONE,INSPECT_FIND_PRUNED,INSPECT_FIND_QPRUNED,INSPECT_FIND_SEARCHED,INSPECT_FIND_LEAF,INSPECT_FIND_QLEAF,
       INSPECT_FIND_TT,INSPECT_FIND_UNKNOWN,INSPECT_FIND_PV,INSPECT_FIND_ANY,INSPECT_FIND_SEEPRUNED };
typedef struct { double at;char action[16],arg[160];float x,y;int value; } InspectStep;
static struct {
    bool live;
    /* this frame's pointer, scene coordinates (main.c: inspect_update) */
    Vector2 pointer;bool pointer_on;double pointer_moved;bool hidden; /* hidden: LAB_HIDDEN_WINDOW (no hover from the real cursor) */
    /* hover, as of the last tree frame */
    InspectHit hover;unsigned hover_frame;
    struct { Matrix m;Vector2 pointer;TreeFocus f;int items,draws;unsigned generation;const Node *nodes;bool valid; } key; /* items, draws: the record's ranges and layers */
    long lines_tested;double pick_ms;unsigned skip_until; /* a heavy pick holds its result a frame or two */
    struct { double next,ms,worst;long lines,most;unsigned picks,frames; } summary; /* LAB_INSPECT_LOG: once a second */
    /* the tooltip of hover.id */
    int tip_id;char tip[7][112];int tip_lines,tip_score_line;Color tip_color;
    /* the selection */
    int sel_id,sel_iteration,sel_length;char sel_path[66][20];const Node *sel_nodes;int sel_count;
    uint32_t generation;LabInspect info;Vector2 sel_at;bool sel_on_screen;unsigned sel_frame; /* sel_frame: the frame that drew its marks */
    /* frames */
    unsigned frame,tree_frames;double first_tree_frame;
    /* measurement script */
    InspectStep steps[64];int step_count,next_step;int follow_id;int find_kind;bool find_select;bool want_pause;
    char capture[512];bool log;
    /* the session explained when there is no live view (the talk's stored search; inspect_set_source) */
    const char *source_session;const LabLiveState *source_state;char source_moves[4096];
} insp;

static float inspect_now(void){return insp.tree_frames?(float)(GetTime()-insp.first_tree_frame):0;}
static void inspect_view(const TreeInspectFrame *fr,InspectView *v){
    v->m=fr->mvp;v->f=fr->f;v->ds=tree_depth_scale(fr->f);v->w=(float)fr->width;v->h=(float)fr->height;
    v->focal=fr->height*.5f/tanf(fr->c.fovy*DEG2RAD*.5f);v->near=fr->near_w>0?fr->near_w:.01f;
}
/* Layout point -> clip coordinates, through the frame's warp (tree_focused_point) and MVP. */
static inline void inspect_clip(const InspectView *v,float x,float y,float z,float out[4]){
    float px=(x-v->f.center.x)*v->f.scale.x,py=(y-v->f.center.y)*v->f.scale.y,pz=v->f.front+(z-v->f.front)*v->ds;
    const Matrix m=v->m;
    out[0]=m.m0*px+m.m4*py+m.m8*pz+m.m12;out[1]=m.m1*px+m.m5*py+m.m9*pz+m.m13;
    out[2]=m.m2*px+m.m6*py+m.m10*pz+m.m14;out[3]=m.m3*px+m.m7*py+m.m11*pz+m.m15;
}
/* An already warped point (tree_focused_position) -> clip coordinates. */
static inline void inspect_clip_warped(const InspectView *v,Vector3 p,float out[4]){
    const Matrix m=v->m;
    out[0]=m.m0*p.x+m.m4*p.y+m.m8*p.z+m.m12;out[1]=m.m1*p.x+m.m5*p.y+m.m9*p.z+m.m13;
    out[2]=m.m2*p.x+m.m6*p.y+m.m10*p.z+m.m14;out[3]=m.m3*p.x+m.m7*p.y+m.m11*p.z+m.m15;
}
static inline Vector2 inspect_screen(const InspectView *v,const float c[4]){
    return (Vector2){(c[0]/c[3]*.5f+.5f)*v->w,(.5f-c[1]/c[3]*.5f)*v->h};
}
/* Scene points the pointer may pick at: not under the depth ruler or the best-line box. */
static bool inspect_pickable(Vector2 p,float w,float h){
    if(p.x<0||p.y<0||p.x>=w||p.y>=h)return false;
    if(p.x>=28&&p.x<=718&&p.y>=24&&p.y<=118)return false;
    if(p.x>=28&&p.x<=w-28&&p.y>=h-100&&p.y<=h-23)return false;
    return true;
}
/* Whether a layout box can hold a line within r pixels of p: its eight corners projected. */
static bool inspect_box_near(const InspectView *v,float x0,float y0,float z0,float x1,float y1,float z1,Vector2 p,float r){
    float lx=INFINITY,ly=INFINITY,hx=-INFINITY,hy=-INFINITY;int behind=0;
    for(int c=0;c<8;c++){
        float k[4];inspect_clip(v,c&1?x1:x0,c&2?y1:y0,c&4?z1:z0,k);
        if(k[3]<=v->near){behind++;continue;}
        Vector2 s=inspect_screen(v,k);lx=fminf(lx,s.x);hx=fmaxf(hx,s.x);ly=fminf(ly,s.y);hy=fmaxf(hy,s.y);
    }
    if(behind==8)return false;
    if(behind)return true; /* across the eye's plane: its lines decide */
    return p.x>=lx-r&&p.x<=hx+r&&p.y>=ly-r&&p.y<=hy+r;
}
/* A segment in clip coordinates against the pointer: the distance in pixels, whether the
 * nearest point is the parent end, and whether it is a node (either end) at all. */
static bool inspect_segment(const InspectView *v,const float a_in[4],const float b_in[4],Vector2 p,float *distance,bool *parent_end,bool *at_node){
    float a[4],b[4];memcpy(a,a_in,sizeof(a));memcpy(b,b_in,sizeof(b));const float near_w=v->near;
    bool a_clipped=false,b_clipped=false;
    if(a[3]<near_w&&b[3]<near_w)return false;
    if(a[3]<near_w){float u=(near_w-a[3])/(b[3]-a[3]);for(int i=0;i<4;i++)a[i]+=(b[i]-a[i])*u;a_clipped=true;}
    else if(b[3]<near_w){float u=(near_w-b[3])/(a[3]-b[3]);for(int i=0;i<4;i++)b[i]+=(a[i]-b[i])*u;b_clipped=true;}
    Vector2 sa=inspect_screen(v,a),sb=inspect_screen(v,b);
    float dx=sb.x-sa.x,dy=sb.y-sa.y,len2=dx*dx+dy*dy,t=len2>1e-6f?((p.x-sa.x)*dx+(p.y-sa.y)*dy)/len2:0;
    t=t<0?0:t>1?1:t;
    float cx=sa.x+dx*t-p.x,cy=sa.y+dy*t-p.y;*distance=sqrtf(cx*cx+cy*cy);
    *parent_end=!a_clipped&&t<=0&&len2>1;
    *at_node=(!a_clipped&&t<=0)||(!b_clipped&&t>=1);
    return true;
}
static void inspect_offer(InspectHit *best,int id,float distance,bool at_node,float depth,Vector2 at){
    if(id<=0||distance>INSPECT_RADIUS_PX)return;
    /* nearest on screen, a node before a line's middle; within half a pixel, the nearer to the eye (drawn brighter) */
    float rank=distance+(at_node?0:INSPECT_INTERIOR_PX);
    if(best->id&&!(rank<best->rank-.5f||(rank<=best->rank+.5f&&depth<best->depth)))return;
    *best=(InspectHit){id,distance,rank,depth,at,true};
}
/* The GPU lines this frame drew: the plan's submitted chunks of every layer. */
static void inspect_pick_lines(const TreeInspectFrame *fr,const InspectView *v,Vector2 p,InspectHit *best,int find_kind,InspectHit *found);
static bool inspect_kind_matches(int id,int kind){
    if(id<1||id>trace.count)return false;
    const Node *n=&trace.nodes[id];
    switch(kind){
    case INSPECT_FIND_PRUNED:return n->status==3&&!(n->flags&64);
    case INSPECT_FIND_QPRUNED:case INSPECT_FIND_SEEPRUNED:return n->status==3&&(n->flags&64);
    case INSPECT_FIND_SEARCHED:return n->status==2&&n->ply<n->iteration&&n->first&&!(n->flags&(2|64));
    case INSPECT_FIND_LEAF:return n->status==2&&n->ply==n->iteration&&!(n->flags&2);
    case INSPECT_FIND_QLEAF:return n->status==2&&(n->flags&64)&&!n->first;
    case INSPECT_FIND_TT:return n->status==2&&(n->flags&2);
    case INSPECT_FIND_UNKNOWN:return n->status==0;
    case INSPECT_FIND_PV:return (n->flags&16)!=0;
    default:return true;
    }
}
static void inspect_pick_lines(const TreeInspectFrame *fr,const InspectView *v,Vector2 p,InspectHit *best,int find_kind,InspectHit *found){
    const TreePickFrame *pk=fr->pick;if(!pk)return;
    float spacing=tree_ply_spacing();
    Vector2 centre={v->w*.5f,v->h*.45f};
    for(int r=0;r<pk->range_count;r++){
        const TreePickRange *rg=&pk->ranges[r];const TreePickLayer *layer=&pk->layer[rg->layer];
        if(layer->opacity<.2f)continue; /* a layer faded nearly out is not offered */
        int kind=rg->block>>30;const TreeBlockSet *set=&tree_block_sets[kind];
        const TreeVertex *verts=tree_cpu_vertices[kind];const int *edge_node=tree_edge_node[kind];
        if(!verts||!set->lines||!edge_node||!set->blocks||!set->chunked)continue;
        const TreeBlock *b=&set->blocks[rg->block&0x3fffffff];
        if(!find_kind&&!inspect_box_near(v,b->x0,b->y0,b->z0,b->x1,b->y1,b->z1,p,INSPECT_RADIUS_PX))continue;
        for(int e=rg->from;e<rg->to;e++){
            if(!find_kind&&insp.lines_tested>=INSPECT_LINE_BUDGET)return;
            insp.lines_tested++;
            unsigned vi=set->lines[2*((size_t)b->first+e)];
            if((double)(vi>>1)>=layer->reveal)continue; /* the replay: not reached yet */
            const TreeVertex *pa=&verts[vi],*ch=&verts[vi+1];
            if(ch->z/spacing-1>=pk->clock_reveal)continue; /* the clock's reveal (tree.clock_limits only) */
            float ca[4],cb[4];inspect_clip(v,ch->x,ch->y,ch->z,cb);
            if(tree_pick_keep(pk,kind,vi,ch,cb,rg->floor)<.3f)continue; /* the frame's rule dropped it (or faded it nearly out) */
            inspect_clip(v,pa->x,pa->y,pa->z,ca);
            int edge=(int)(vi/2),child=edge_node[edge];
            if(find_kind){ /* measurement: a node of that kind whose end is clear on screen */
                if(cb[3]<=.5f||!inspect_kind_matches(child,find_kind))continue;
                Vector2 s=inspect_screen(v,cb);
                if(!inspect_pickable(s,v->w,v->h)||s.x<80||s.x>v->w-80||s.y<140||s.y>v->h-130)continue;
                float dc=Vector2Distance(s,centre);
                if(found->id&&dc>=found->distance)continue;
                if(find_kind==INSPECT_FIND_SEEPRUNED){ /* a capture quiescence's SEE filter rejected: as the inspector explains it */
                    static LabInspect probe;if(!lab_inspect_explain(&trace,child,&probe)||!strstr(probe.headline,"SEE"))continue;
                }
                *found=(InspectHit){child,dc,dc,cb[3],s,true};
                continue;
            }
            float distance;bool parent_end,at_node;
            if(!inspect_segment(v,ca,cb,p,&distance,&parent_end,&at_node))continue;
            int id=child;
            if(parent_end)id=kind?tree_context_parent[child]:trace.nodes[child].parent;
            inspect_offer(best,id,distance,at_node,parent_end?ca[3]:cb[3],parent_end&&ca[3]>v->near?inspect_screen(v,ca):cb[3]>v->near?inspect_screen(v,cb):p);
        }
    }
}
/* The CPU-drawn parts: focus families (lines and candidate spheres) and the best line. */
static void inspect_pick_cpu(const TreeInspectFrame *fr,const InspectView *v,Vector2 p,InspectHit *best){
    for(int i=0;i<fr->family_count;i++){
        const TreeFamily *family=&fr->families[i];if(family->opacity<.3f)continue;
        Vector3 start=tree_focused_position(family->parent,fr->f);
        for(int id=trace.nodes[family->parent].first;id;id=trace.nodes[id].next){
            if(trace.nodes[id].ply>fr->replay)continue;
            Vector3 end=tree_focused_position(id,fr->f);
            float ce[4],cs[4];inspect_clip_warped(v,end,ce);inspect_clip_warped(v,start,cs);
            if(tree_family_back.rule[0]>0){ /* a child whose line runs backwards was faded by tree_draw_family: not offered */
                bool on_best=tree_live_mode?tree_on_pv(id,fr->pv_iteration):id==trace.nodes[family->parent].best;
                const Matrix m=fr->mvp;const float dz[4]={m.m8,m.m9,m.m10,m.m11};
                if(!on_best&&family->opacity*(1-tree_back_fade(cs,ce,dz,tree_family_back.rule,tree_family_back.half_w,tree_family_back.half_h))<.3f)continue;
            }
            if(ce[3]>v->near){
                Vector2 s=inspect_screen(v,ce);
                float radius=fminf(.95f,Vector3Distance(end,fr->c.position)*.0023f)*v->focal/ce[3];
                inspect_offer(best,id,fmaxf(0,Vector2Distance(s,p)-radius-1),true,ce[3]*.5f,s); /* a sphere is in front of the lines */
            }
            float distance;bool parent_end,at_node;
            if(inspect_segment(v,cs,ce,p,&distance,&parent_end,&at_node))
                inspect_offer(best,parent_end?family->parent:id,distance,at_node,ce[3],parent_end&&cs[3]>v->near?inspect_screen(v,cs):ce[3]>v->near?inspect_screen(v,ce):p);
        }
    }
    if(fr->building)return;
    for(int k=0;k<fr->active_pv_count;k++){
        Vector3 a=tree_focused_position(fr->active_pv[k],fr->f);float ca[4];inspect_clip_warped(v,a,ca);
        if(ca[3]>v->near&&(!fr->pv_ahead||a.z>fr->c.position.z)){
            Vector2 s=inspect_screen(v,ca);float radius=fminf(1.8f,Vector3Distance(a,fr->c.position)*.0035f)*v->focal/ca[3];
            inspect_offer(best,fr->active_pv[k],fmaxf(0,Vector2Distance(s,p)-radius-1),true,ca[3]*.5f,s);
        }
        if(k+1<fr->active_pv_count){
            Vector3 b=tree_focused_position(fr->active_pv[k+1],fr->f);float cb[4];inspect_clip_warped(v,b,cb);
            float distance;bool parent_end,at_node;
            if(inspect_segment(v,ca,cb,p,&distance,&parent_end,&at_node))
                inspect_offer(best,parent_end?fr->active_pv[k]:fr->active_pv[k+1],distance,at_node,cb[3],parent_end&&ca[3]>v->near?inspect_screen(v,ca):cb[3]>v->near?inspect_screen(v,cb):p);
        }
    }
}

/* ---- text ------------------------------------------------------------------------------- */
static void inspect_score(int cp,char out[32]){
    if(cp==40000)snprintf(out,32,"no score");
    else if(cp>=32500||cp<=-32500)snprintf(out,32,"%s",cp>0?"+inf":"-inf");
    else if(cp>=31000||cp<=-31000)snprintf(out,32,"%s mates (ply %d)",cp>0?"White":"Black",32000-abs(cp));
    else snprintf(out,32,"%+.2f",cp/100.0);
}
/* Depths whose own tree holds the move path of id (bit d). */
static int inspect_depths(int id){
    int path[66],n=0;for(int p=id;p&&n<66;p=trace.nodes[p].parent)path[n++]=p;
    int mask=0;
    for(int d=1;d<=trace.deepest&&d<31;d++){
        int at=trace.roots[d];if(at<1||at>trace.count)continue;
        for(int k=n-2;k>=0&&at;k--){
            int c=trace.nodes[at].first;while(c&&strcmp(trace.nodes[c].san,trace.nodes[path[k]].san))c=trace.nodes[c].next;
            at=c;
        }
        if(at)mask|=1<<d;
    }
    return mask;
}
/* "3,5-10": the depths of a mask (bit d), runs of three or more joined. */
static void inspect_depth_list(int mask,char *out,size_t size){
    size_t at=0;out[0]=0;
    for(int d=1;d<31&&at+8<size;d++){
        if(!(mask>>d&1))continue;
        int e=d;while(e+1<31&&(mask>>(e+1)&1))e++;
        if(e>=d+2)at+=(size_t)snprintf(out+at,size-at,"%s%d-%d",at?",":"",d,e);
        else{at+=(size_t)snprintf(out+at,size-at,"%s%d",at?",":"",d);e=d;}
        d=e;
    }
}
static Color inspect_score_color(const Node *n){
    if(n->ply>n->iteration&&n->iteration>0)return (Color){104,220,238,255};
    if(n->status==3)return (Color){255,96,96,255};
    if(n->score==40000)return (Color){170,180,176,255};
    return n->score>15?(Color){108,247,172,255}:n->score<-15?(Color){255,153,60,255}:(Color){200,224,96,255};
}
static void inspect_tooltip(int id){
    insp.tip_id=id;insp.tip_lines=0;if(id<1||id>trace.count)return;
    const Node *n=&trace.nodes[id];char sc[32],depths[64],path[96];
    int children=0,searched=0,pruned=0;for(int c=n->first;c;c=trace.nodes[c].next){children++;if(trace.nodes[c].status==2)searched++;else if(trace.nodes[c].status==3)pruned++;}
    /* the path's tail */
    const char *parts[8];int count=0;for(int p=id;p&&trace.nodes[p].parent&&count<8;p=trace.nodes[p].parent)parts[count++]=trace.nodes[p].san;
    size_t at=0;path[0]=0;bool longer=count==8&&trace.nodes[id].ply>8;
    if(longer)at+=(size_t)snprintf(path,sizeof(path),"... ");
    for(int k=count-1;k>=0&&at<sizeof(path);k--)at+=(size_t)snprintf(path+at,sizeof(path)-at,"%s%s",k<count-1?" ":"",parts[k]);
    inspect_score(n->score,sc);inspect_depth_list(inspect_depths(id),depths,sizeof(depths));
    const char *status=n->status==3?(n->flags&64?"pruned in quiescence (never searched)":"pruned (never searched)"):n->status==0?"unknown verdict":n->status==4?"aborted":
                       n->flags&2?"TT hit":n->flags&64?"quiescence (searched)":n->ply>=n->iteration?"leaf (quiescence evaluated)":"searched";
    const char *bound=n->flags&4?"  lower bound (fail high)":n->flags&8?"  upper bound (fail low)":n->score!=40000&&n->status==2?"  exact":"";
    snprintf(insp.tip[insp.tip_lines++],112,"%s   ply %d   depth %d",n->parent?n->san:"ROOT",n->ply,n->iteration);
    if(n->parent)snprintf(insp.tip[insp.tip_lines++],112,"%s",path);
    insp.tip_score_line=insp.tip_lines;snprintf(insp.tip[insp.tip_lines++],112,"%s (White)%s",sc,bound);
    snprintf(insp.tip[insp.tip_lines++],112,"%s%s",status,n->flags&16?"   PV":"");
    if(children)snprintf(insp.tip[insp.tip_lines++],112,"%d children recorded: %d searched, %d pruned",children,searched,pruned);
    else snprintf(insp.tip[insp.tip_lines++],112,"%s",n->flags&32?"children not kept by the sample":"no children recorded");
    snprintf(insp.tip[insp.tip_lines++],112,"recorded at depth%s %s",strchr(depths,',')||strchr(depths,'-')?"s":"",depths);
    insp.tip_color=inspect_score_color(n);
}

/* ---- selection ---------------------------------------------------------------------------- */
static const char *inspect_session(void){return insp.source_session?insp.source_session:live_view_session();}
static const LabLiveState *inspect_state(void){return insp.source_session?insp.source_state:live_view_state();}
static void inspect_root_now(void){
    if(!insp.live)return; /* recorded: set once at start */
    const LabLiveState *s=inspect_state();
    if(!s||s->magic!=LAB_LIVE_MAGIC||s->turn!=live_turn)return;
    /* the stored search: the exact root from the game's moves, when they replay to its root board */
    if(insp.source_session&&insp.source_moves[0]&&lab_inspect_root_moves(insp.source_moves,s->root_board))return;
    lab_inspect_root_live(live_turn,s->root_board);
}
static void inspect_clear(void){
    if(insp.sel_id){printf("Inspect: selection cleared\n");fflush(stdout);}
    insp.sel_id=0;insp.sel_on_screen=false;memset(&insp.info,0,sizeof(insp.info));
}
static void inspect_select(int id){
    if(id<1||id>trace.count){inspect_clear();return;}
    inspect_root_now();
    LabInspect info;if(!lab_inspect_explain(&trace,id,&info)){inspect_clear();return;}
    insp.sel_id=id;insp.info=info;insp.info.generation=++insp.generation;
    insp.sel_iteration=trace.nodes[id].iteration;insp.sel_nodes=trace.nodes;insp.sel_count=trace.count;
    int path[66],n=0;for(int p=id;p&&n<66;p=trace.nodes[p].parent)path[n++]=p;
    insp.sel_length=n;for(int k=0;k<n;k++)snprintf(insp.sel_path[k],20,"%s",trace.nodes[path[n-1-k]].san);
    printf("Inspect: selected #%d %s (ply %d, depth %d): %s\n",id,info.san[0]?info.san:"ROOT",info.ply,info.depth,info.headline);
    for(int i=0;i<LAB_INSPECT_LINES&&info.lines[i][0];i++)printf("Inspect:   %s\n",info.lines[i]);
    fflush(stdout);
}
/* A new trace (a deeper depth, a new turn) renumbers nodes: the selection is found again by
 * its depth and move path, or cleared. */
static void inspect_follow_trace(void){
    if(!insp.sel_id||(trace.nodes==insp.sel_nodes&&trace.count==insp.sel_count))return;
    int at=insp.sel_iteration>=1&&insp.sel_iteration<65?trace.roots[insp.sel_iteration]:0;
    for(int k=1;k<insp.sel_length&&at>0&&at<=trace.count;k++){
        int c=trace.nodes[at].first;while(c&&strcmp(trace.nodes[c].san,insp.sel_path[k]))c=trace.nodes[c].next;
        at=c;
    }
    if(at>0&&at<=trace.count&&trace.nodes&&trace.count){
        uint32_t generation=insp.info.generation;inspect_root_now();
        LabInspect info;if(lab_inspect_explain(&trace,at,&info)){insp.sel_id=at;insp.info=info;insp.info.generation=generation;insp.sel_nodes=trace.nodes;insp.sel_count=trace.count;return;}
    }
    inspect_clear();
}

/* ---- the frame hook --------------------------------------------------------------------------- */
static void inspect_draw_selection(const TreeInspectFrame *fr,const InspectView *v){
    insp.sel_on_screen=false;insp.sel_frame=insp.frame;
    if(insp.sel_id<1||insp.sel_id>trace.count)return;
    int path[66],n=0;for(int p=insp.sel_id;p&&n<66;p=trace.nodes[p].parent)path[n++]=p;
    rlDrawRenderBatchActive();rlDisableDepthTest();
    Color glow={255,236,170,235};
    for(int k=n-1;k>0;k--){
        Vector3 a=tree_focused_position(path[k],fr->f),b=tree_focused_position(path[k-1],fr->f);
        tree_edge(a,b,glow,fr->c,fr->height,fmaxf(3,fr->edge_px+2));
    }
    Vector3 at=tree_focused_position(insp.sel_id,fr->f);float k[4];inspect_clip_warped(v,at,k);
    if(k[3]>v->near){
        insp.sel_at=inspect_screen(v,k);insp.sel_on_screen=insp.sel_at.x>-50&&insp.sel_at.x<v->w+50&&insp.sel_at.y>-50&&insp.sel_at.y<v->h+50;
        float r=fminf(2.4f,Vector3Distance(at,fr->c.position)*.006f);DrawSphereEx(at,r,6,8,(Color){255,236,170,255});
    }
    rlDrawRenderBatchActive();rlEnableDepthTest();
}
static void inspect_hover_highlight(const TreeInspectFrame *fr){
    int id=insp.hover.id;if(id<1||id>trace.count||id==insp.sel_id)return;
    rlDrawRenderBatchActive();rlDisableDepthTest();
    Vector3 b=tree_focused_position(id,fr->f);
    if(trace.nodes[id].parent){Vector3 a=tree_focused_position(trace.nodes[id].parent,fr->f);tree_edge(a,b,(Color){255,255,255,200},fr->c,fr->height,fmaxf(2,fr->edge_px+1));}
    rlDrawRenderBatchActive();rlEnableDepthTest();
}
static void inspect_find(const TreeInspectFrame *fr,const InspectView *v){
    InspectHit found={0};insp.lines_tested=0;inspect_root_now();
    inspect_pick_lines(fr,v,(Vector2){0,0},NULL,insp.find_kind,&found);
    static const char *const names[]={"","pruned","qpruned","searched","leaf","qleaf","tt","unknown","pv","any","seepruned"};
    if(found.id){
        insp.pointer=found.at;insp.pointer_on=true;insp.follow_id=found.id;insp.key.valid=false;
        printf("Inspect script: find %s -> #%d %s at (%.0f,%.0f) of the scene (%ld lines scanned)\n",names[insp.find_kind],found.id,trace.nodes[found.id].san,found.at.x,found.at.y,insp.lines_tested);
        if(insp.find_select){inspect_select(found.id);insp.want_pause=true;}
    }else printf("Inspect script: find %s -> nothing drawn of that kind (%ld lines scanned)\n",names[insp.find_kind],insp.lines_tested);
    fflush(stdout);insp.find_kind=INSPECT_FIND_NONE;insp.find_select=false;
}
static void inspect_hook(const TreeInspectFrame *fr){
    if(!insp.tree_frames++)insp.first_tree_frame=GetTime();
    inspect_follow_trace();
    InspectView v;inspect_view(fr,&v);
    if(insp.find_kind)inspect_find(fr,&v);
    if(insp.follow_id>0&&insp.follow_id<=trace.count){ /* the script's pointer stays on its node */
        Vector3 at=tree_focused_position(insp.follow_id,fr->f);float k[4];inspect_clip_warped(&v,at,k);
        if(k[3]>v.near){insp.pointer=inspect_screen(&v,k);insp.pointer_on=true;}
    }
    if(insp.key.valid&&(insp.key.nodes!=trace.nodes||insp.key.generation!=tree_geometry_generation)){
        /* new geometry (a deeper depth, a new turn): ids of the old trace mean nothing now */
        insp.hover=(InspectHit){0};insp.tip_id=-1;insp.tip_lines=0;insp.skip_until=0;insp.key.valid=false;
    }
    bool on=insp.pointer_on&&inspect_pickable(insp.pointer,v.w,v.h);
    if(!on){insp.hover=(InspectHit){0};insp.key.valid=false;}
    else{
        const Node *nodes=trace.nodes;int items=fr->pick?fr->pick->range_count:-1,draws=fr->pick?fr->pick->layer_count:-1;
        bool same=insp.key.valid&&!memcmp(&insp.key.m,&fr->mvp,sizeof(Matrix))&&insp.key.pointer.x==insp.pointer.x&&insp.key.pointer.y==insp.pointer.y&&
                  !memcmp(&insp.key.f,&fr->f,sizeof(TreeFocus))&&insp.key.items==items&&insp.key.draws==draws&&
                  insp.key.generation==tree_geometry_generation&&insp.key.nodes==nodes;
        /* A heavy pick is not repeated on every frame: while the camera moves (the show plays) a
         * pick over 1 ms holds its result for up to five frames (about 1 ms a frame on average in
         * the densest overview); over a still view, the pointer moving, the limit is 3 ms. The
         * hovered node's mark follows it every frame meanwhile. */
        bool camera_moved=!insp.key.valid||memcmp(&insp.key.m,&fr->mvp,sizeof(Matrix))||memcmp(&insp.key.f,&fr->f,sizeof(TreeFocus));
        if(!same&&insp.frame>=insp.skip_until){
            double started=GetTime();InspectHit best={0};insp.lines_tested=0;
            inspect_pick_cpu(fr,&v,insp.pointer,&best);
            inspect_pick_lines(fr,&v,insp.pointer,&best,INSPECT_FIND_NONE,NULL);
            insp.hover=best;insp.pick_ms=(GetTime()-started)*1e3;
            double budget=camera_moved?1.0:3.0;
            insp.skip_until=insp.pick_ms>budget?insp.frame+1+(unsigned)fmin(5,insp.pick_ms/budget):0;
            insp.key.m=fr->mvp;insp.key.pointer=insp.pointer;insp.key.f=fr->f;insp.key.items=items;insp.key.draws=draws;
            insp.key.generation=tree_geometry_generation;insp.key.nodes=nodes;insp.key.valid=true;
            insp.summary.picks++;insp.summary.ms+=insp.pick_ms;insp.summary.lines+=insp.lines_tested;
            if(insp.pick_ms>insp.summary.worst)insp.summary.worst=insp.pick_ms;if(insp.lines_tested>insp.summary.most)insp.summary.most=insp.lines_tested;
        }
    }
    insp.summary.frames++;
    if(insp.log&&GetTime()>=insp.summary.next){
        if(insp.summary.picks)printf("Inspect picks: %u in %u frames, %.3f ms mean %.3f worst, %ld lines mean %ld most\n",insp.summary.picks,insp.summary.frames,
                                     insp.summary.ms/insp.summary.picks,insp.summary.worst,insp.summary.lines/insp.summary.picks,insp.summary.most);
        fflush(stdout);memset(&insp.summary,0,sizeof(insp.summary));insp.summary.next=GetTime()+1;
    }
    if(insp.hover.id>0&&insp.hover.id<=trace.count){ /* the mark on the node itself, this frame's projection */
        float k[4];inspect_clip_warped(&v,tree_focused_position(insp.hover.id,fr->f),k);
        insp.hover.on_screen=k[3]>v.near;if(insp.hover.on_screen)insp.hover.at=inspect_screen(&v,k);
    }
    insp.hover_frame=insp.frame;
    if(insp.hover.id!=insp.tip_id)inspect_tooltip(insp.hover.id);
    inspect_hover_highlight(fr);
    inspect_draw_selection(fr,&v);
}

/* ---- main.c's calls ------------------------------------------------------------------------------ */
static void inspect_parse_script(const char *script){
    char copy[4096];snprintf(copy,sizeof(copy),"%s",script);char *save=NULL;
    for(char *item=strtok_r(copy,";",&save);item&&insp.step_count<64;item=strtok_r(NULL,";",&save)){
        InspectStep s={0};char rest[200]="";
        if(sscanf(item," %lf %15s %199[^\n]",&s.at,s.action,rest)<2)continue;
        snprintf(s.arg,sizeof(s.arg),"%s",rest);
        if(!strcmp(s.action,"hover")&&sscanf(rest,"%f %f",&s.x,&s.y)!=2)continue;
        if(!strcmp(s.action,"hover-node")||!strcmp(s.action,"select-node"))s.value=atoi(rest);
        insp.steps[insp.step_count++]=s;
    }
    printf("Inspect script: %d steps (LAB_INSPECT_SCRIPT)\n",insp.step_count);fflush(stdout);
}
static int inspect_kind_named(const char *name){
    static const char *const names[]={"","pruned","qpruned","searched","leaf","qleaf","tt","unknown","pv","any","seepruned"};
    for(int k=1;k<=INSPECT_FIND_SEEPRUNED;k++)if(!strcmp(name,names[k]))return k;
    return INSPECT_FIND_ANY;
}
/* The session the inspector explains (spine.md 2.1): the talk's stored search, read from disk once
 * (state: its turn, kept by the caller for the whole run). NULL: the live view, as before. */
static void inspect_set_source(const char *session,const LabLiveState *state){
    insp.source_session=session&&state?session:NULL;insp.source_state=insp.source_session?state:NULL;insp.source_moves[0]=0;
    if(!insp.source_session)return;
    insp.live=true; /* a session is a live game's recording: its root is the turn's own */
    if(!bot_session_moves(session,insp.source_moves,sizeof(insp.source_moves)))insp.source_moves[0]=0;
    lab_inspect_note_live(session,state);
    printf("Inspect: the stored search %s (%s)\n",session,insp.source_moves[0]?"its root replayed from session.txt's moves":"its root from the board alone");fflush(stdout);
}
/* The talk (talk_loop.inc) calls this once at start; the show and play mode never do. Its pointer is
 * its own in a hidden window too: the talk's script parks it off every button or moves it
 * (talk_script.c, lab_display_script_mouse), so there the hover may follow it and the real cursor
 * of whoever uses the Mac is never read. Its words and sizes are the talk's: the tooltip and the
 * selection's line at 22 px and more, and P resumes there (Space is the next slide). */
static bool insp_talk;
static void inspect_set_talk(void){insp.hidden=false;insp_talk=true;}
/* Back to a recorded trace's root (its "# opening" line): the talk, when its stored search could not
 * be read after all and the fixture is loaded in its place. */
static void inspect_set_recorded(const char *trace_path){
    inspect_set_source(NULL,NULL);insp.live=false;lab_inspect_root_recorded(trace_path);
}
static void inspect_init(const char *trace_path,bool live){
    insp.live=live;tree_inspect_hook=inspect_hook;
    const char *hidden=getenv("LAB_HIDDEN_WINDOW");insp.hidden=hidden&&*hidden&&*hidden!='0';
    if(!live)lab_inspect_root_recorded(trace_path);
    const char *script=getenv("LAB_INSPECT_SCRIPT");if(script&&*script){inspect_parse_script(script);insp.log=true;}
    const char *log=getenv("LAB_INSPECT_LOG");if(log&&*log&&*log!='0')insp.log=true;
}
static bool inspect_click(void){
    if(insp.hover.id&&insp.hover_frame+2>=insp.frame&&insp.key.valid&&insp.key.nodes==trace.nodes&&insp.key.generation==tree_geometry_generation){inspect_select(insp.hover.id);return true;}
    inspect_clear();return false;
}
static bool inspect_escape(void){if(!insp.sel_id)return false;inspect_clear();return true;}
/* Once a frame before drawing: the pointer for this frame's pick, the live game's moves, the
 * script. pointer_ok: in the scene, no drag, no tool owning the mouse. */
static void inspect_update(int phase,Vector2 mouse,bool pointer_ok,bool *paused){
    insp.frame++;
    if(insp.live)lab_inspect_note_live(inspect_session(),inspect_state());
    if(phase!=LAB_PHASE_TREE){if(insp.sel_id)inspect_clear();insp.hover=(InspectHit){0};insp.pointer_on=false;return;}
    if(!insp.step_count){
        Vector2 at={mouse.x,mouse.y-SCENE_Y};
        if(at.x!=insp.pointer.x||at.y!=insp.pointer.y)insp.pointer_moved=GetTime();
        insp.pointer=at;
        /* Hover follows a pointer in use: moved in the last 3 s (display.c hides an idle pointer after 3 s)
         * or over a paused show; never a hidden window's (it reads the real cursor of whoever uses the Mac),
         * but the talk's, whose pointer is its own (inspect_set_talk). */
        insp.pointer_on=pointer_ok&&!insp.hidden&&(*paused||GetTime()-insp.pointer_moved<3);
    }
    while(insp.next_step<insp.step_count&&insp.tree_frames&&inspect_now()>=insp.steps[insp.next_step].at){
        InspectStep *s=&insp.steps[insp.next_step++];
        printf("Inspect script %.2f s: %s %s\n",inspect_now(),s->action,s->arg);fflush(stdout);
        if(!strcmp(s->action,"hover")){insp.pointer=(Vector2){s->x,s->y-SCENE_Y};insp.pointer_on=true;insp.follow_id=0;}
        else if(!strcmp(s->action,"hover-node")){insp.follow_id=s->value;}
        else if(!strcmp(s->action,"find")){insp.find_kind=inspect_kind_named(s->arg);insp.find_select=false;}
        else if(!strcmp(s->action,"select")){insp.find_kind=inspect_kind_named(s->arg);insp.find_select=true;}
        else if(!strcmp(s->action,"select-node")){inspect_select(s->value);insp.follow_id=s->value;*paused=true;}
        else if(!strcmp(s->action,"click")){if(inspect_click())*paused=true;}
        else if(!strcmp(s->action,"clear"))inspect_clear();
        else if(!strcmp(s->action,"pause"))*paused=true;
        else if(!strcmp(s->action,"play")){*paused=false;inspect_clear();} /* as a resume: main.c's resume check ran earlier this frame */
        else if(!strcmp(s->action,"capture"))snprintf(insp.capture,sizeof(insp.capture),"%s",s->arg);
        else if(!strcmp(s->action,"log")){
            printf("Inspect log: hover #%d (%.1f px, %ld lines tested, %.3f ms), selection #%d gen %u: %s\n",insp.hover.id,insp.hover.distance,insp.lines_tested,insp.pick_ms,
                   insp.sel_id,insp.info.generation,insp.sel_id?insp.info.headline:"-");
            for(int i=0;i<insp.tip_lines;i++)printf("Inspect log:   tooltip %s\n",insp.tip[i]);
            fflush(stdout);
        }
    }
    if(tree_script_select[0]){insp.find_kind=inspect_kind_named(tree_script_select);insp.find_select=true;tree_script_select[0]=0;} /* LAB_CAMERA_SCRIPT's select */
    if(insp.want_pause){*paused=true;insp.want_pause=false;}
}
/* The tooltip and the selection's marks, in the canvas pass (after the panels). */
static void inspect_draw_overlay(void){
    if(insp.sel_id&&insp.sel_on_screen&&insp.sel_frame+1>=insp.frame){ /* (not over FINAL's evaluation: no tree drawn) */
        Vector2 s={insp.sel_at.x,insp.sel_at.y+SCENE_Y};
        DrawCircleLines((int)s.x,(int)s.y,13,(Color){255,236,170,255});DrawCircleLines((int)s.x,(int)s.y,14,(Color){255,236,170,160});
    }
    if(insp.sel_id&&!insp_talk){ /* what is selected, above the best line's box */
        const char *line=TextFormat("INSPECTING  %s   (second display)      ESC or click empty space: clear    SPACE: resume",insp.info.headline);
        float w=fminf(CW-56,measure(mono,line,12).x+28);
        DrawRectangle(28,SCENE_Y+SH-136,(int)w,30,(Color){30,26,10,238});DrawRectangleLinesEx((Rectangle){28,SCENE_Y+SH-136,w,30},1,(Color){255,236,170,200});
        text(mono,line,42,SCENE_Y+SH-128,12,(Color){255,236,170,255});
    }else if(insp.sel_id){ /* the talk: its keys (Space is the next slide there, P resumes), at the talk's 22 px */
        const char *line=TextFormat("INSPECTING  %s      ESC or a click on empty space: clear    P: resume",insp.info.headline);
        if(measure(mono,line,16).x+32>CW-56)line=TextFormat("INSPECTING  %s      ESC: clear    P: resume",insp.info.headline); /* a long headline */
        float w=fminf(CW-56,measure(mono,line,16).x+32),y=SCENE_Y+SH-146;
        DrawRectangle(28,(int)y,(int)w,40,(Color){30,26,10,238});DrawRectangleLinesEx((Rectangle){28,y,w,40},1,(Color){255,236,170,200});
        text(mono,line,44,y+9,16,(Color){255,236,170,255});
    }
    if(!insp.hover.id||!insp.tip_lines||insp.hover_frame+1<insp.frame)return;
    Vector2 node={insp.hover.at.x,insp.hover.at.y+SCENE_Y},p={insp.pointer.x,insp.pointer.y+SCENE_Y};
    if(insp.hover.on_screen)DrawCircleLines((int)node.x,(int)node.y,7,(Color){255,255,255,220});
    /* mono 12 and 13 (16.6 and 17.9 px) in the show; 16 and 17 (22.1 and 23.5 px) in the talk */
    float width=0,size=insp_talk?16:12,head=insp_talk?17:13,line_h=insp_talk?27:19;
    for(int i=0;i<insp.tip_lines;i++)width=fmaxf(width,measure(mono,insp.tip[i],i?size:head).x);
    width+=24;float height=insp.tip_lines*line_h+14;
    float x=p.x+18,y=p.y+20;
    if(x+width>CW-8)x=p.x-18-width;
    if(y+height>SCENE_Y+SH-8)y=p.y-20-height;
    if(y<SCENE_Y+4)y=SCENE_Y+4;if(x<8)x=8;
    DrawRectangle((int)x,(int)y,(int)width,(int)height,(Color){4,15,10,242});
    DrawRectangleLinesEx((Rectangle){x,y,width,height},1,insp.tip_color);
    for(int i=0;i<insp.tip_lines;i++)text(mono,insp.tip[i],x+12,y+8+i*line_h,i?size:head,i==0?(Color){255,209,115,255}:i==insp.tip_score_line?insp.tip_color:(Color){203,235,219,255});
}
/* After the frame is drawn: the snapshot carries the selection; a script capture. */
static void inspect_frame_end(LabSnapshot *state,RenderTexture2D displayed){
    if(state->phase==LAB_PHASE_TREE&&insp.sel_id)state->inspect=insp.info;else memset(&state->inspect,0,sizeof(state->inspect));
    if(insp.capture[0]&&displayed.id){
        char path[1024];const char *dir=getenv("LAB_CAPTURE_DIR");
        if(insp.capture[0]=='/'||!dir||!*dir)snprintf(path,sizeof(path),"%s",insp.capture);else snprintf(path,sizeof(path),"%s/%s",dir,insp.capture);
        Image im=LoadImageFromTexture(displayed.texture);ImageFlipVertical(&im);bool ok=ExportImage(im,path);UnloadImage(im);
        printf("Inspect script: capture %s %s\n",path,ok?"saved":"FAILED");fflush(stdout);insp.capture[0]=0;
    }
}
/* ---- the talk's held picture (talk_loop.inc, held_texture; lane loop-e) ------------------------------
 * A held tree is shown from a picture drawn once while nothing it shows changes. The inspector's share of
 * that picture is the pointer the hover follows, the hovered node and the selection (the hover's and the
 * selection's marks are drawn in the scene). inspect_held_seen fills them, and says whether the tree's last
 * frame settled them: false while a pick for this pointer is still to come (a heavy pick holds its result
 * a frame or more) or a script step, a find or a capture is due; the tree must then be drawn again.
 * inspect_held_frame: a frame shows that picture in place of drawing the tree, so the marks drawn with it
 * stand for this frame too (the tooltip, the selection's ring, a click on the hovered node). */
typedef struct { bool pointer_on;Vector2 pointer;int hover,selected; } InspectSeen;
static bool inspect_held_seen(InspectSeen *seen){
    memset(seen,0,sizeof(*seen));
    seen->pointer_on=insp.pointer_on;if(insp.pointer_on)seen->pointer=insp.pointer;
    seen->hover=insp.hover.id;seen->selected=insp.sel_id;
    if(insp.find_kind||insp.follow_id||insp.want_pause||insp.capture[0]||insp.next_step<insp.step_count)return false;
    if(!(insp.pointer_on&&inspect_pickable(insp.pointer,CW,SH)))return insp.hover.id==0; /* the hook clears the hover */
    return insp.key.valid&&insp.key.pointer.x==insp.pointer.x&&insp.key.pointer.y==insp.pointer.y; /* picked for this pointer */
}
static void inspect_held_frame(void){insp.hover_frame=insp.frame;insp.sel_frame=insp.frame;}

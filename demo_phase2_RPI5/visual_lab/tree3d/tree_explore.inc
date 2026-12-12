/* The tree phase's free manual camera (l2-camera). Included by main.c right after
 * tree_geometry.inc: it reads the tree's layout, chunk lists and camera, and main.c's
 * input through the same redirected raylib calls (lab_input).
 *
 * Everything acts on main.c's manual offset (ViewOffset = LabCameraOffset: orbit about
 * the target, zoom = the eye's distance to the target over the animation's, world_pan =
 * the target's shift in the warped world). The animation's camera and its warp (XY
 * stretched around the PV point, depth squeezed by 0.55^ply) stay exactly as the
 * animation set them, so zoomed out the whole loaded tree is one huge flat picture;
 * tree_clip_planes (tree_geometry.inc) keeps all of it inside the view volume.
 *
 *   wheel                zoom toward the point under the pointer: the median depth of the lines
 *                        drawn within 24 px of it, weighted by apparent size (and 4x within
 *                        6 px), at most 4x the target's distance; else the target's depth.
 *                        The target (orbit pivot) then moves along the view to that depth
 *   W A S D              pan: up, left, down, right on screen (a view height a second)
 *   Q / E, - / +,        zoom out / in about the target at the view's centre (x2.5 a second)
 *   PageDown / PageUp
 *   Shift                4x faster (the wheel: three notches a notch)
 *   F                    frame the whole loaded tree (every depth and ply) from this direction
 *   Home or B            back to the animation's camera (smoothly; the show stays paused)
 * Left drag (orbit) and Shift+drag (pan) stay in main.c, which pauses on movement only: a
 * click without movement does nothing here (it is node selection's). Every one of these
 * pauses the show, as the gestures always did; resuming eases the camera back over three
 * seconds as before, on the same path as Home (tree_explore_between).
 * Limits: out to TREE_EXPLORE_MAX times the distance that frames the whole tree, in to
 * TREE_EXPLORE_MIN of the tree's size (float positions stop resolving well below that).
 * LAB_CAMERA_SCRIPT (measurement only: a hidden window takes no keys) drives the same
 * functions; see tree_explore_script below. */
#include <ctype.h>

#ifndef TREE_EXPLORE_W
#define TREE_EXPLORE_W CW   /* the scene the tree is drawn into (main.c) */
#define TREE_EXPLORE_H SH
#define TREE_EXPLORE_TOP SCENE_Y /* ...and its top on the canvas (the script's pixels are the canvas's) */
#endif
#define TREE_EXPLORE_WHEEL_STEP .85f   /* the distance to the target per wheel notch, x */
#define TREE_EXPLORE_KEY_ZOOM 2.5f     /* Q/E and the other zoom keys: x per second */
#define TREE_EXPLORE_KEY_PAN 1.f       /* W A S D: view heights per second */
#define TREE_EXPLORE_FAST 4.f          /* Shift */
#define TREE_EXPLORE_PICK_PX 6.f       /* lines this near the pointer count 4x those out to TREE_EXPLORE_PICK_WIDE px */
#define TREE_EXPLORE_PICK_WIDE 24.f
#define TREE_EXPLORE_PICK_LINES 150000 /* at most this many lines tested for one pick (~1 ms on the Mac) */
#define TREE_EXPLORE_REACH 4.f         /* a pick lies at most this many times the target's distance away */
#define TREE_EXPLORE_MIN 2e-6f         /* the nearest the camera comes to its target: this share of the tree's size */
#define TREE_EXPLORE_MAX 4.f           /* the farthest: this many times the distance that frames the whole tree */
#define TREE_EXPLORE_FRAME_SECONDS .8f
#define TREE_EXPLORE_HOME_SECONDS 1.5f

/* ---- the camera ---------------------------------------------------------------- */
/* The camera and the warp the tree phase draws a show time and an offset with (draw_scene sets the same
 * offset): the flight's (tree_camera, tree_focus) or, after it, the segment's (FLY-BY, REPLAY:
 * tree_show_segment_view), so the wheel, the keys and F act on the picture on screen. */
static Camera3D tree_explore_view(double t,ViewOffset o){
    lab_camera_set_offset(o);TreeShowView v;
    if(tree_show_segment_view(t,o,&v))return v.camera;
    return tree_camera(0,(float)t,o);
}
static TreeFocus tree_explore_focus(double t,ViewOffset o){
    lab_camera_set_offset(o);TreeShowView v;
    if(tree_show_segment_view(t,o,&v))return v.warp;
    return tree_focus((float)t);
}
/* A camera's frame on a w x h scene: eye, view direction, right, up; tan of half the field of
 * view; pixels per unit of x/z and y/z. Raylib's conventions (MatrixLookAt, MatrixPerspective). */
typedef struct { Vector3 eye,f,r,u; float th,aspect,sx,sy; int w,h; } TreeExploreLens;
static TreeExploreLens tree_explore_lens(Camera3D c,int w,int h){
    TreeExploreLens L={.eye=c.position,.w=w,.h=h};
    L.f=Vector3Normalize(Vector3Subtract(c.target,c.position));
    L.r=Vector3Normalize(Vector3CrossProduct(L.f,c.up));L.u=Vector3CrossProduct(L.r,L.f);
    L.th=tanf(c.fovy*DEG2RAD*.5f);L.aspect=(float)w/(float)h;
    L.sx=w*.5f/(L.th*L.aspect);L.sy=h*.5f/L.th;
    return L;
}
/* The direction from the eye through a scene pixel. */
static Vector3 tree_explore_ray(const TreeExploreLens *L,Vector2 px){
    float nx=(2*px.x/L->w-1)*L->th*L->aspect,ny=(1-2*px.y/L->h)*L->th;
    return Vector3Normalize(Vector3Add(L->f,Vector3Add(Vector3Scale(L->r,nx),Vector3Scale(L->u,ny))));
}
/* A point's scene pixel; false behind the eye. */
static bool tree_explore_project(const TreeExploreLens *L,Vector3 p,Vector2 *q){
    Vector3 v=Vector3Subtract(p,L->eye);float z=Vector3DotProduct(v,L->f);
    if(!(z>0))return false;
    q->x=L->w*.5f+Vector3DotProduct(v,L->r)/z*L->sx;q->y=L->h*.5f-Vector3DotProduct(v,L->u)/z*L->sy;return true;
}
/* A raw layout point in the warped world (tree_fast_vs's transform). */
static Vector3 tree_explore_warp(TreeFocus f,float ds,float x,float y,float z){
    return(Vector3){(x-f.center.x)*f.scale.x,(y-f.center.y)*f.scale.y,f.front+(z-f.front)*ds};
}
/* The distance from which this camera's direction frames the box lo..hi (the scene's top ruler and
 * bottom panel left free), and the box's centre. */
static float tree_explore_fit(Camera3D c,Vector3 lo,Vector3 hi,Vector3 *centre){
    TreeExploreLens L=tree_explore_lens(c,TREE_EXPLORE_W,TREE_EXPLORE_H);Vector3 m=Vector3Scale(Vector3Add(lo,hi),.5f);
    float tw=L.th*L.aspect*.92f,tv=L.th*.76f,distance=0;
    for(int i=0;i<8;i++){
        Vector3 v=Vector3Subtract((Vector3){i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z},m);
        float x=fabsf(Vector3DotProduct(v,L.r)),y=fabsf(Vector3DotProduct(v,L.u)),z=Vector3DotProduct(v,L.f);
        distance=fmaxf(distance,fmaxf(x/tw-z,y/tv-z));
    }
    if(centre)*centre=m;
    return fmaxf(distance,1e-4f);
}
/* How near and how far the camera may be from its target at this time. */
static bool tree_explore_limits(Camera3D c,TreeFocus f,float *nearest,float *farthest){
    Vector3 lo,hi;if(!tree_warped_bounds(f,&lo,&hi))return false;
    float size=fmaxf(hi.x-lo.x,fmaxf(hi.y-lo.y,hi.z-lo.z));
    *nearest=fmaxf(size*TREE_EXPLORE_MIN,1e-5f);
    *farthest=fmaxf(TREE_EXPLORE_MAX*tree_explore_fit(c,lo,hi,NULL),*nearest*10);
    return true;
}
/* A zoom factor k (new distance / old) kept inside the limits; a camera already outside them may only come back. */
static float tree_explore_limit(float distance,float k,float nearest,float farthest){
    if(!(distance>0)||!(k>0))return 1;
    float target=distance*k;
    if(k<1&&target<nearest)target=fminf(distance,nearest);
    if(k>1&&target>farthest)target=fmaxf(distance,farthest);
    return target/distance;
}
/* Zoom by k about the world point p: p keeps its place on screen; eye and target move toward it (k < 1). */
static void tree_explore_zoom_about(ViewOffset *o,Camera3D c,Vector3 p,float k){
    o->zoom*=k;o->world_pan=Vector3Add(o->world_pan,Vector3Scale(Vector3Subtract(p,c.target),1-k));
}
/* The target (the orbit's pivot, what Q/E zoom toward) slides along the view to this depth from the
 * eye; the picture does not change. After a zoom at the pointer it goes to the depth of the lines
 * there, so a drag then orbits about the tree, not about empty space before or behind it. */
static void tree_explore_refocus(ViewOffset *o,Camera3D c,float depth){
    Vector3 f=Vector3Normalize(Vector3Subtract(c.target,c.position));float distance=Vector3Distance(c.position,c.target);
    if(!(depth>0)||!(distance>0)||!isfinite(depth))return;
    o->world_pan=Vector3Add(o->world_pan,Vector3Scale(f,depth-distance));o->zoom*=depth/distance;
}
/* From offset a to offset b, s in 0..1: the orbit straight across, the distance geometrically and
 * the target on the path that keeps one point of the picture still (a zoom about it), so a long zoom
 * out or back in never ends by sliding across the tree. With equal distances: a straight pan. */
static ViewOffset tree_explore_between(ViewOffset a,ViewOffset b,float s){
    ViewOffset o=a;
    o.orbit_x=a.orbit_x+(b.orbit_x-a.orbit_x)*s;o.orbit_y=a.orbit_y+(b.orbit_y-a.orbit_y)*s;
    o.pan_x=a.pan_x+(b.pan_x-a.pan_x)*s;o.pan_y=a.pan_y+(b.pan_y-a.pan_y)*s;
    double za=fmax(a.zoom,1e-12),zb=fmax(b.zoom,1e-12),k=zb/za,z=za*pow(k,s),g=z/za;
    o.zoom=(float)z;
    if(fabs(k-1)<1e-4)o.world_pan=Vector3Lerp(a.world_pan,b.world_pan,s);
    else{
        double q[3],wa[3]={a.world_pan.x,a.world_pan.y,a.world_pan.z},wb[3]={b.world_pan.x,b.world_pan.y,b.world_pan.z},w[3];
        for(int i=0;i<3;i++){q[i]=(wb[i]-k*wa[i])/(1-k);w[i]=q[i]+g*(wa[i]-q[i]);}
        o.world_pan=(Vector3){(float)w[0],(float)w[1],(float)w[2]};
    }
    return o;
}
static float tree_explore_ease(float t){t=t<0?0:t>1?1:t;return t*t*t*(10+t*(-15+6*t));}
/* main.c's resume in the tree phase: back to the animation over `seconds`, as lab_camera_return
 * (same easing and duration) but on tree_explore_between's path (zooms of thousands). */
static ViewOffset tree_explore_return(ViewOffset from,double elapsed,double seconds){
    return tree_explore_between(from,(ViewOffset){.zoom=1},tree_explore_ease((float)(elapsed/seconds)));
}

/* ---- the point under the pointer ---------------------------------------------------- */
/* Whether a warped box can hold a line within r px of the ray: the ray against the box widened by r px
 * at the box's farthest point (conservative). */
static bool tree_explore_box_hit(const TreeExploreLens *L,Vector3 dir,Vector3 lo,Vector3 hi,float r){
    Vector3 e=L->eye;
    float fx=fmaxf(fabsf(lo.x-e.x),fabsf(hi.x-e.x)),fy=fmaxf(fabsf(lo.y-e.y),fabsf(hi.y-e.y)),fz=fmaxf(fabsf(lo.z-e.z),fabsf(hi.z-e.z));
    float pad=r*sqrtf(fx*fx+fy*fy+fz*fz)/fminf(L->sx,L->sy)*1.5f;
    float lo3[3]={lo.x-pad,lo.y-pad,lo.z-pad},hi3[3]={hi.x+pad,hi.y+pad,hi.z+pad},o3[3]={e.x,e.y,e.z},d3[3]={dir.x,dir.y,dir.z};
    float t0=0,t1=INFINITY;
    for(int i=0;i<3;i++){
        if(fabsf(d3[i])<1e-12f){if(o3[i]<lo3[i]||o3[i]>hi3[i])return false;continue;}
        float a=(lo3[i]-o3[i])/d3[i],b=(hi3[i]-o3[i])/d3[i];
        t0=fmaxf(t0,fminf(a,b));t1=fminf(t1,fmaxf(a,b));
        if(t0>t1)return false;
    }
    return true;
}
static bool tree_explore_raw_box_hit(const TreeExploreLens *L,Vector3 dir,TreeFocus f,float ds,float x0,float y0,float x1,float y1,float z0,float z1,float r){
    Vector3 a=tree_explore_warp(f,ds,x0,y0,z0),b=tree_explore_warp(f,ds,x1,y1,z1);
    return tree_explore_box_hit(L,dir,Vector3Min(a,b),Vector3Max(a,b),r);
}
/* The pointer's distance in pixels to the line a-b on screen (cut at the eye's front), and the depth
 * (along the view) of the line's point nearest it. */
static bool tree_explore_segment(const TreeExploreLens *L,Vector3 a,Vector3 b,Vector2 px,float front,float *pixels,float *depth){
    float za=Vector3DotProduct(Vector3Subtract(a,L->eye),L->f),zb=Vector3DotProduct(Vector3Subtract(b,L->eye),L->f);
    if(za<front&&zb<front)return false;
    if(za<front){a=Vector3Lerp(a,b,(front-za)/(zb-za));za=front;}
    else if(zb<front){b=Vector3Lerp(b,a,(front-zb)/(za-zb));zb=front;}
    Vector2 qa,qb;if(!tree_explore_project(L,a,&qa)||!tree_explore_project(L,b,&qb))return false;
    Vector2 ab=Vector2Subtract(qb,qa);float len2=Vector2DotProduct(ab,ab);
    float t=len2>1e-12f?Vector2DotProduct(Vector2Subtract(px,qa),ab)/len2:0;t=t<0?0:t>1?1:t;
    *pixels=Vector2Distance(px,Vector2Add(qa,Vector2Scale(ab,t)));
    *depth=1/((1-t)/za+t/zb); /* 1/depth is linear on screen */
    return true;
}
typedef struct { float depth,weight; } TreeExploreFound;
static int tree_explore_found_order(const void *a,const void *b){float x=((const TreeExploreFound*)a)->depth,y=((const TreeExploreFound*)b)->depth;return x<y?-1:x>y;}
/* The tree's point under a scene pixel: on the pixel's ray, at the weighted median depth of the lines
 * drawn within TREE_EXPLORE_PICK_WIDE px of it (weight: apparent size, 1/depth^2, and 4x within
 * TREE_EXPLORE_PICK_PX), at most TREE_EXPLORE_REACH times the target's distance. Only the lines the last
 * presented frame drew are candidates (tree_pick_last: its chunk ranges and its shader's rule, in the
 * flight and the segments alike). Uses the CPU copies of the vertex arrays and the chunks' boxes (kept by
 * MAX_EDGES and level-of-detail builds); false without them or with no line near. Called on wheel events
 * only (and not again for a still pointer, tree_explore_input). */
static bool tree_explore_pick(Camera3D c,TreeFocus f,Vector2 px,Vector3 *hit,long *tested_out){
    TreeExploreLens L=tree_explore_lens(c,TREE_EXPLORE_W,TREE_EXPLORE_H);Vector3 dir=tree_explore_ray(&L,px);
    float ds=tree_depth_scale(f),distance=Vector3Distance(c.position,c.target),front=fmaxf(distance*1e-4f,1e-7f);
    const TreePickFrame *pk=&tree_pick_last;float spacing=tree_ply_spacing();
    static TreeExploreFound *found;static int capacity;int count=0;long tested=0;
    if(!tree_pick_current(pk)){if(tested_out)*tested_out=0;return false;}
    if(!capacity){capacity=1<<16;found=malloc(capacity*sizeof(*found));if(!found){capacity=0;return false;}}
    for(int r=0;r<pk->range_count&&tested<TREE_EXPLORE_PICK_LINES;r++){
        const TreePickRange *rg=&pk->ranges[r];const TreePickLayer *layer=&pk->layer[rg->layer];
        if(layer->opacity<.2f)continue;
        int k=rg->block>>30;const TreeBlockSet *set=&tree_block_sets[k];const TreeVertex *v=tree_cpu_vertices[k];
        if(!set->ready||!set->chunked||!set->lines||!set->blocks||!v)continue;
        const TreeBlock *b=&set->blocks[rg->block&0x3fffffff];
        if(!tree_explore_raw_box_hit(&L,dir,f,ds,b->x0,b->y0,b->x1,b->y1,b->z0,b->z1,TREE_EXPLORE_PICK_WIDE))continue;
        for(int e=rg->from;e<rg->to&&tested<TREE_EXPLORE_PICK_LINES;e++){
            unsigned vi=set->lines[2*((size_t)b->first+e)];
            if((double)(vi>>1)>=layer->reveal)continue; /* the replay: not reached yet */
            const TreeVertex *pa=&v[vi],*pb=&v[vi+1];tested++;
            if(pb->z/spacing-1>=pk->clock_reveal)continue;
            float cc[4];tree_pick_clip(pk,pb->x,pb->y,pb->z,cc);
            if(tree_pick_keep(pk,k,vi,pb,cc,rg->floor)<.3f)continue; /* not drawn (or faded nearly out) by the frame's rule */
            Vector3 a=tree_explore_warp(f,ds,pa->x,pa->y,pa->z),q=tree_explore_warp(f,ds,pb->x,pb->y,pb->z);
            float pixels,depth;
            if(!tree_explore_segment(&L,a,q,px,front,&pixels,&depth)||pixels>TREE_EXPLORE_PICK_WIDE)continue;
            /* weight: apparent size (1/depth^2), and a quarter beyond TREE_EXPLORE_PICK_PX */
            if(count<capacity)found[count++]=(TreeExploreFound){depth,(pixels<=TREE_EXPLORE_PICK_PX?1.f:.25f)/(depth*depth)};
        }
    }
    if(tested_out)*tested_out=tested;
    if(!count)return false;
    /* The weighted median: lines at one depth give their plain median; seen side-on, where the ray
     * runs through the whole flat tree, the near lines the pointer is on decide, not the thousands far
     * behind them. A point far beyond the target (more than TREE_EXPLORE_REACH times its distance) is
     * reached over several events, not in one jump. */
    qsort(found,(size_t)count,sizeof(*found),tree_explore_found_order);
    double total=0,acc=0;for(int i=0;i<count;i++)total+=found[i].weight;
    float depth=found[count-1].depth;
    for(int i=0;i<count;i++){acc+=found[i].weight;if(acc>=.5*total){depth=found[i].depth;break;}}
    depth=fminf(depth,TREE_EXPLORE_REACH*distance);
    float along=Vector3DotProduct(dir,L.f);
    *hit=Vector3Add(L.eye,Vector3Scale(dir,depth/fmaxf(along,1e-6f)));
    return true;
}
/* The ray's point at the target's depth (the focal plane): the wheel's point when no line is near. */
static Vector3 tree_explore_focal(Camera3D c,Vector2 px){
    TreeExploreLens L=tree_explore_lens(c,TREE_EXPLORE_W,TREE_EXPLORE_H);Vector3 dir=tree_explore_ray(&L,px);
    return Vector3Add(L.eye,Vector3Scale(dir,Vector3Distance(c.position,c.target)/fmaxf(Vector3DotProduct(dir,L.f),1e-6f)));
}

/* ---- input ------------------------------------------------------------------------ */
/* The script's stand-ins for the keyboard and the wheel (tree_explore_script). */
enum {TREE_KEY_W=1,TREE_KEY_A=2,TREE_KEY_S=4,TREE_KEY_D=8,TREE_KEY_OUT=16,TREE_KEY_IN=32,TREE_KEY_SHIFT=64};
static struct { unsigned held;double held_until;float wheel;Vector2 at;bool frame,home; } tree_explore_fake;
static bool tree_explore_held(unsigned key){return (tree_explore_fake.held&key)&&GetTime()<tree_explore_fake.held_until;}
typedef struct { bool active;ViewOffset from,to,last;float elapsed,duration; } TreeExploreTween;
static TreeExploreTween tree_explore_tween;
typedef struct { bool valid,hit;double t;Vector2 at;Vector3 p;ViewOffset after;float distance; } TreeExplorePickCache;
static TreeExplorePickCache tree_explore_pick_cache; /* the wheel's last point (see tree_explore_input) */
static void tree_explore_start(ViewOffset from,ViewOffset to,float seconds){
    tree_explore_tween=(TreeExploreTween){true,from,to,from,0,seconds};
}
/* F: the offset that frames the whole loaded tree from the present direction. */
static bool tree_explore_framing(double t,ViewOffset o,ViewOffset *out){
    Camera3D c=tree_explore_view(t,o);Vector3 lo,hi,centre;
    if(!tree_warped_bounds(tree_explore_focus(t,o),&lo,&hi))return false;
    float distance=Vector3Distance(c.position,c.target),fit=tree_explore_fit(c,lo,hi,&centre);
    if(!(distance>0))return false;
    *out=o;out->zoom=o.zoom*fit/distance;out->world_pan=Vector3Add(o.world_pan,Vector3Subtract(centre,c.target));
    return true;
}
/* Once a frame in the tree phase, after main.c's drag handling. mouse: the pointer in scene pixels;
 * wheel_ok: it is over the scene (main.c's orbit area, not scrubbing). True when the camera was
 * moved by hand: main.c then pauses the show, as for the gestures. */
static bool tree_explore_input(double t,double dt,ViewOffset *o,Vector2 mouse,bool wheel_ok,bool paused){
    TreeExploreTween *tw=&tree_explore_tween;
    if(tree_show_is_final(t)){tw->active=false;return false;} /* the final position's evaluation: no 3D scene to move about */
    /* A glide (F, Home) runs while paused; resuming, a jump or a drag ends it (main.c moved the offset). */
    if(tw->active&&(!paused||memcmp(o,&tw->last,sizeof(*o))))tw->active=false;
    bool shift=IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT)||tree_explore_held(TREE_KEY_SHIFT);
    float wheel=wheel_ok?GetMouseWheelMove():0;Vector2 at=mouse;
    if(tree_explore_fake.wheel!=0){wheel=tree_explore_fake.wheel;at=tree_explore_fake.at;tree_explore_fake.wheel=0;}
    int out=(IsKeyDown(KEY_Q)||IsKeyDown(KEY_MINUS)||IsKeyDown(KEY_KP_SUBTRACT)||IsKeyDown(KEY_PAGE_DOWN)||tree_explore_held(TREE_KEY_OUT))-
            (IsKeyDown(KEY_E)||IsKeyDown(KEY_EQUAL)||IsKeyDown(KEY_KP_ADD)||IsKeyDown(KEY_PAGE_UP)||tree_explore_held(TREE_KEY_IN));
    float right=(float)((IsKeyDown(KEY_D)||tree_explore_held(TREE_KEY_D))-(IsKeyDown(KEY_A)||tree_explore_held(TREE_KEY_A)));
    float up=(float)((IsKeyDown(KEY_W)||tree_explore_held(TREE_KEY_W))-(IsKeyDown(KEY_S)||tree_explore_held(TREE_KEY_S)));
    bool frame=IsKeyPressed(KEY_F)||tree_explore_fake.frame,home=IsKeyPressed(KEY_HOME)||IsKeyPressed(KEY_B)||tree_explore_fake.home;
    tree_explore_fake.frame=tree_explore_fake.home=false;
    bool moved=false;float step=(float)fmin(dt,.1);
    if(wheel!=0||out||right!=0||up!=0||frame)tw->active=false;
    if(wheel!=0||out||right!=0||up!=0){
        TreeFocus f=tree_explore_focus(t,*o);float nearest=0,farthest=INFINITY;
        if(wheel!=0){
            Camera3D c=tree_explore_view(t,*o);float distance=Vector3Distance(c.position,c.target);
            float k=powf(shift?TREE_EXPLORE_WHEEL_STEP*TREE_EXPLORE_WHEEL_STEP*TREE_EXPLORE_WHEEL_STEP:TREE_EXPLORE_WHEEL_STEP,wheel);
            if(tree_explore_limits(c,f,&nearest,&farthest))k=tree_explore_limit(distance,k,nearest,farthest);
            if(k!=1){
                /* A scroll at a still pointer zooms about the same point: picked again only once the
                 * distance has changed 2x (finer lines decide then), or anything else moved the camera. */
                TreeExplorePickCache *pc=&tree_explore_pick_cache;Vector3 p;bool hit;
                bool reuse=pc->valid&&pc->t==t&&Vector2Distance(pc->at,at)<1&&!memcmp(o,&pc->after,sizeof(*o))&&
                           distance<pc->distance*2&&distance>pc->distance*.5f;
                if(reuse){p=pc->p;hit=pc->hit;}
                else{hit=tree_explore_pick(c,f,at,&p,NULL);if(!hit)p=tree_explore_focal(c,at);pc->distance=distance;}
                tree_explore_zoom_about(o,c,p,k);moved=true;
                if(hit){Camera3D z=tree_explore_view(t,*o);tree_explore_refocus(o,z,Vector3DotProduct(Vector3Subtract(p,z.position),Vector3Normalize(Vector3Subtract(z.target,z.position))));}
                pc->valid=true;pc->t=t;pc->at=at;pc->p=p;pc->hit=hit;pc->after=*o;
            }
        }
        if(out){ /* about the target (the pivot the wheel, F or Home left at the view's centre) */
            Camera3D c=tree_explore_view(t,*o);float distance=Vector3Distance(c.position,c.target);
            float k=powf(shift?TREE_EXPLORE_KEY_ZOOM*TREE_EXPLORE_FAST:TREE_EXPLORE_KEY_ZOOM,(float)out*step);
            if(tree_explore_limits(c,f,&nearest,&farthest))k=tree_explore_limit(distance,k,nearest,farthest);
            if(k!=1){o->zoom*=k;moved=true;}
        }
        if(right!=0||up!=0){ /* screen directions, a view height a second at the target's distance */
            Camera3D c=tree_explore_view(t,*o);TreeExploreLens L=tree_explore_lens(c,TREE_EXPLORE_W,TREE_EXPLORE_H);
            float span=2*Vector3Distance(c.position,c.target)*L.th*TREE_EXPLORE_KEY_PAN*(shift?TREE_EXPLORE_FAST:1)*step;
            o->world_pan=Vector3Add(o->world_pan,Vector3Add(Vector3Scale(L.r,right*span),Vector3Scale(L.u,up*span)));moved=true;
        }
    }
    if(frame){ViewOffset to;if(tree_explore_framing(t,*o,&to)){tree_explore_start(*o,to,TREE_EXPLORE_FRAME_SECONDS);moved=true;}}
    else if(home&&paused&&memcmp(o,&(ViewOffset){.zoom=1},sizeof(*o)))tree_explore_start(*o,(ViewOffset){.zoom=1},TREE_EXPLORE_HOME_SECONDS);
    if(tw->active&&!moved){
        tw->elapsed+=step;float s=tree_explore_ease(tw->elapsed/tw->duration);
        *o=tw->elapsed>=tw->duration?tw->to:tree_explore_between(tw->from,tw->to,s);
        tw->last=*o;if(tw->elapsed>=tw->duration)tw->active=false;
    }else if(tw->active)tw->last=*o; /* F's first frame: the glide starts from here next frame */
    return moved;
}
/* The footer's hint in the tree phase: the longest that fits in `room` pixels (main.c's font). */
static const char *tree_explore_hint(float room){
    static const char *const hints[]={
        "DRAG orbit  SHIFT+DRAG pan  WHEEL zoom at pointer  WASD pan  Q/E zoom  F whole tree  HOME back",
        "DRAG orbit  SHIFT+DRAG pan  WHEEL zoom  WASD pan  Q/E zoom  F all  HOME back",
        "DRAG orbit  SHIFT+DRAG pan  WHEEL zoom  WASD  Q/E  F all  HOME",
        "DRAG orbit  SHIFT+DRAG pan  WHEEL zoom"};
    for(int i=0;i<3;i++)if(measure(mono,hints[i],11).x<=room)return hints[i];
    return hints[3];
}

/* ---- LAB_CAMERA_SCRIPT (measurement only) ------------------------------------------- *
 * A hidden window takes no keys, so captures of the free camera are scripted. The steps, ';' or
 * newline separated, or "@FILE" with one step a line ('#' starts a comment), run one a frame once the
 * show is ready (a live game: its first depth drawn), through the same functions as the keys:
 *   pause | play              the show
 *   loaded N                  wait until search depth N is loaded (live game; the show goes on as it is)
 *   depth N                   wait for depth N, then pause in the middle of its ordinary two-second slot
 *   seek SECONDS              pause at this show time
 *   segment NAME SECONDS      pause this far into a segment of the tree phase: flight final flyby replay
 *   wait SECONDS | frames N   wait (wall time) | wait frames
 *   fps SECONDS               wait, then print the frame rate and the worst frame over that time
 *   wheel NOTCHES [X Y]       the wheel at canvas pixel X,Y (as in a capture; default the view's centre); + zooms in
 *   key KEYS SECONDS          hold keys for that long: KEYS from W A S D Q E SHIFT joined by '+'
 *   frame | home              F | Home
 *   drag DX DY [shift]        a left drag of DX,DY pixels in one frame: orbit, or with shift pan (as main.c)
 *   orbit X Y                 set the orbit (radians, X about the vertical axis, Y clamped to +-1.2)
 *   reset                     the manual offset back to none at once (no glide)
 *   capture PATH              the canvas of this frame (after it is drawn)
 *   select KIND               the inspector selects a drawn node of KIND nearest the view's centre and pauses
 *                             (tree_inspect.inc's KIND: pruned qpruned seepruned searched leaf qleaf tt unknown pv any)
 *   log                       one line: camera, clip planes, tree box, MAX_EDGES (the last frame's)
 *   rays [N]                  the last frame's GPU lines by the clip w of their ends (in front / an end behind
 *                             the near plane), pixels, backwards runs, and the N longest near-plane lines
 *   quit                      end the run
 * Example: LAB_CAMERA_SCRIPT="pause;loaded 9;depth 7;frame;wait 1.2;capture /tmp/whole.png;quit" */
typedef struct { char op[12];float a,b,c;int args;bool shift;char text[1024]; } TreeScriptStep;
static struct {
    TreeScriptStep *steps;int count,next;bool loaded,quit,capture_due;
    double until;int frames;char capture[1024];
    double fps_from,fps_last,fps_worst;long fps_frames;bool fps_on;
} tree_script;
static void tree_script_add(char *line){
    while(*line&&isspace((unsigned char)*line))line++;
    char *hash=strchr(line,'#');if(hash)*hash=0;
    size_t n=strlen(line);while(n&&isspace((unsigned char)line[n-1]))line[--n]=0;
    if(!n)return;
    TreeScriptStep *grown=realloc(tree_script.steps,(size_t)(tree_script.count+1)*sizeof(*grown));if(!grown)return;
    tree_script.steps=grown;TreeScriptStep *s=&grown[tree_script.count++];memset(s,0,sizeof(*s));
    char *rest=line;size_t op=strcspn(rest," \t");snprintf(s->op,sizeof(s->op),"%.*s",(int)(op<11?op:11),rest);
    for(char *p=s->op;*p;p++)*p=(char)tolower((unsigned char)*p);
    rest+=op;while(*rest&&isspace((unsigned char)*rest))rest++;
    snprintf(s->text,sizeof(s->text),"%s",rest);
    if(!strcmp(s->op,"key")){ /* KEYS SECONDS */
        size_t k=strcspn(rest," \t");s->text[k<sizeof(s->text)?k:sizeof(s->text)-1]=0;s->a=strtof(rest+k,NULL);s->args=1;return;
    }
    if(!strcmp(s->op,"capture")||!strcmp(s->op,"select")||!strcmp(s->op,"segment"))return;
    float *v[3]={&s->a,&s->b,&s->c};char *end=rest;
    for(int i=0;i<3;i++){char *was=end;float x=strtof(was,&end);if(end==was)break;*v[i]=x;s->args++;}
    if(strstr(rest,"shift"))s->shift=true;
}
static void tree_script_load(void){
    tree_script.loaded=true;const char *spec=getenv("LAB_CAMERA_SCRIPT");
    if(!spec||!*spec)return;
    char *text=NULL;
    if(spec[0]=='@'){
        FILE *file=fopen(spec+1,"rb");if(!file){fprintf(stderr,"Camera script: cannot read %s\n",spec+1);return;}
        fseek(file,0,SEEK_END);long size=ftell(file);fseek(file,0,SEEK_SET);
        text=size>=0?calloc((size_t)size+1,1):NULL;if(text&&fread(text,1,(size_t)size,file)!=(size_t)size){free(text);text=NULL;}
        fclose(file);
    }else{text=malloc(strlen(spec)+1);if(text)strcpy(text,spec);}
    if(!text)return;
    for(char *line=text,*next;line;line=next){
        next=strpbrk(line,";\n");if(next)*next++=0;
        tree_script_add(line);
    }
    free(text);
    printf("Camera script: %d steps (LAB_CAMERA_SCRIPT)\n",tree_script.count);fflush(stdout);
}
static char tree_script_select[16]; /* "select KIND": taken by the inspector's next frame (inspect_update) */
/* "rays [N]" (measurement only): the GPU lines the last tree frame drew (tree_pick_last: its chunk ranges and its
 * shader's keep), each classified by the clip w of its two ends against the frame's near plane: both in front,
 * the parent end behind it, the child end behind it (GL clips those at the near plane: the part left runs from the
 * end in front out to where the line meets the plane, usually far off screen). For each class: lines, the pixels
 * they cover on screen (visible length, clipped to the view), how many run "backwards" on screen (from the parent
 * side against the tree's depth direction there) and over 400 px; the plies of their ends; then the N longest
 * visible lines of the near-plane classes with their nodes, plies, raw z, both ends' w and screen ends.
 * Also checks the data: a child whose ply is not its parent's + 1. */
static bool tree_rays_screen_at(const TreePickFrame *pk,const float a_in[4],const float b_in[4],float near,float out[4],bool *a_clipped,bool *b_clipped);
static bool tree_rays_screen(const TreePickFrame *pk,const float a_in[4],const float b_in[4],float out[4],bool *a_clipped,bool *b_clipped){
    return tree_rays_screen_at(pk,a_in,b_in,pk->near_w,out,a_clipped,b_clipped);
}
/* The part of the clip-space segment a-b inside the view volume with w >= near (homogeneous Liang-Barsky in
 * doubles: no end is projected from near the eye, so nothing loses precision), in scene pixels (y down). */
static bool tree_rays_screen_at(const TreePickFrame *pk,const float a_in[4],const float b_in[4],float near,float out[4],bool *a_clipped,bool *b_clipped){
    double a[4],d[4],enter=0,leave=1;for(int i=0;i<4;i++){a[i]=a_in[i];d[i]=(double)b_in[i]-a_in[i];}
    *a_clipped=a_in[3]<near;*b_clipped=b_in[3]<near;
    /* planes p(t) = A + t B >= 0: w+x, w-x, w+y, w-y, w-near */
    const double A[5]={a[3]+a[0],a[3]-a[0],a[3]+a[1],a[3]-a[1],a[3]-near},B[5]={d[3]+d[0],d[3]-d[0],d[3]+d[1],d[3]-d[1],d[3]};
    for(int k=0;k<5;k++){
        if(B[k]==0){if(A[k]<0)return false;continue;}
        double t=-A[k]/B[k];
        if(B[k]>0){if(t>enter)enter=t;}else{if(t<leave)leave=t;}
        if(enter>leave)return false;
    }
    double W=pk->width,H=pk->height,p[2][2];
    for(int e=0;e<2;e++){
        double t=e?leave:enter,x=a[0]+d[0]*t,y=a[1]+d[1]*t,w=a[3]+d[3]*t;
        p[e][0]=(x/w*.5+.5)*W;p[e][1]=(1-(y/w*.5+.5))*H;
    }
    out[0]=(float)p[0][0];out[1]=(float)p[0][1];out[2]=(float)p[1][0];out[3]=(float)p[1][1];return true;
}
static float tree_rays_visible(const float s[4],float W,float H){ /* the segment is already inside the view: its length */
    (void)W;(void)H;float dx=s[2]-s[0],dy=s[3]-s[1];return sqrtf(dx*dx+dy*dy);
}
typedef struct { float px,wa,wb,s[4];int layer,kind,cls;unsigned vi; } TreeRayExample;
static float tree_rays_point_distance(const float s[4],float x,float y){
    float dx=s[2]-s[0],dy=s[3]-s[1],l2=dx*dx+dy*dy,u=l2>0?((x-s[0])*dx+(y-s[1])*dy)/l2:0;u=u<0?0:u>1?1:u;
    float qx=s[0]+dx*u-x,qy=s[1]+dy*u-y;return sqrtf(qx*qx+qy*qy);
}
/* at: list (instead of the longest near-plane lines) the lines passing within 3 px of scene pixel (ax, ay) */
static void tree_explore_rays(int examples,bool at,float ax,float ay){
    const TreePickFrame *pk=&tree_pick_last;
    if(!tree_pick_current(pk)){printf("Rays: no record of the last frame (not a chunked tree frame)\n");fflush(stdout);return;}
    float spacing=tree_ply_spacing();
    /* the tree's depth direction on screen at the camera's target */
    TreeFocus f=pk->f;float ds=tree_depth_scale(f);Vector3 t=pk->c.target;
    float ct[4],cz[4];const Matrix m=pk->mvp;
    #define TREE_RAYS_CLIP(o,X,Y,Z) do{o[0]=m.m0*(X)+m.m4*(Y)+m.m8*(Z)+m.m12;o[1]=m.m1*(X)+m.m5*(Y)+m.m9*(Z)+m.m13;o[2]=m.m2*(X)+m.m6*(Y)+m.m10*(Z)+m.m14;o[3]=m.m3*(X)+m.m7*(Y)+m.m11*(Z)+m.m15;}while(0)
    TREE_RAYS_CLIP(ct,t.x,t.y,t.z);TREE_RAYS_CLIP(cz,t.x,t.y,t.z+spacing*ds);
    #undef TREE_RAYS_CLIP
    float zx=cz[0]/cz[3]-ct[0]/ct[3],zy=-(cz[1]/cz[3]-ct[1]/ct[3]),zl=sqrtf(zx*zx+zy*zy);if(zl>0){zx/=zl;zy/=zl;}
    enum{FRONT,PARENT_BEHIND,CHILD_BEHIND,BOTH_BEHIND,CLASSES};
    static const char *const names[CLASSES]={"both ends in front","parent end behind the near plane","child end behind the near plane","both behind"};
    double lines[CLASSES]={0},pixels[CLASSES]={0},backwards[CLASSES]={0},backwards_px[CLASSES]={0},long_lines[CLASSES]={0};
    long by_ply[CLASSES][24]={{0}},context_lines[CLASSES]={0},odd_plies=0,odd_z=0,total=0;
    static TreeRayExample best[64];int nbest=0;bool front_examples=examples<0;if(examples<0)examples=-examples;if(examples>64)examples=64;
    /* By the nearest end's view depth over the target's (D: the eye's distance to its target, the depth the
     * view looks at): lines, pixels, lines over 400 px, backwards pixels; and what a fade of every fragment
     * nearer than k D would leave (each line clipped at w = k D instead of the near plane). */
    enum{BUCKETS=6};static const float bucket_top[BUCKETS]={0,.1f,.25f,.5f,1,1e30f};
    static const char *const bucket_names[BUCKETS]={"an end behind the eye","nearest end < 0.1 D","0.1-0.25 D","0.25-0.5 D","0.5-1 D","beyond D"};
    double b_lines[BUCKETS]={0},b_px[BUCKETS]={0},b_long[BUCKETS]={0},b_back_px[BUCKETS]={0};
    enum{CUTS=4};static const float cut_k[CUTS]={.1f,.2f,.35f,.5f};double cut_px[CUTS]={0},cut_long[CUTS]={0},cut_back_px[CUTS]={0};
    float D=Vector3Distance(pk->c.position,pk->c.target);long dropped_here=0;
    for(int r=0;r<pk->range_count;r++){
        const TreePickRange *rg=&pk->ranges[r];const TreePickLayer *layer=&pk->layer[rg->layer];
        if(layer->opacity<.05f)continue;
        int kind=rg->block>>30;const TreeBlockSet *set=&tree_block_sets[kind];const TreeVertex *v=tree_cpu_vertices[kind];
        if(!set->ready||!set->chunked||!set->lines||!set->blocks||!v)continue;
        const TreeBlock *b=&set->blocks[rg->block&0x3fffffff];
        for(int e=rg->from;e<rg->to;e++){
            unsigned vi=set->lines[2*((size_t)b->first+e)];
            if((double)(vi>>1)>=layer->reveal)continue;
            const TreeVertex *pa=&v[vi],*pb=&v[vi+1];
            if(pb->z/spacing-1>=pk->clock_reveal)continue;
            float ca[4],cb[4];tree_pick_clip(pk,pa->x,pa->y,pa->z,ca);tree_pick_clip(pk,pb->x,pb->y,pb->z,cb);
            float keep=tree_pick_keep(pk,kind,vi,pb,cb,rg->floor);
            if(at&&keep<.05f){ /* the point's lines the rule dropped: counted apart */
                float s0[4];bool a0,b0;
                if(tree_rays_screen(pk,ca,cb,s0,&a0,&b0)&&tree_rays_point_distance(s0,ax,ay)<3)dropped_here++;
            }
            if(keep<.05f)continue; /* not drawn by the frame's rule */
            total++;
            int pp=(int)lroundf(pa->z/spacing),cp=(int)lroundf(pb->z/spacing);
            if(cp!=pp+1)odd_plies++;
            if(fabsf(pa->z-pp*spacing)>1e-3f*spacing||fabsf(pb->z-cp*spacing)>1e-3f*spacing)odd_z++;
            int cls=ca[3]<pk->near_w&&cb[3]<pk->near_w?BOTH_BEHIND:ca[3]<pk->near_w?PARENT_BEHIND:cb[3]<pk->near_w?CHILD_BEHIND:FRONT;
            lines[cls]++;by_ply[cls][pp<23?pp:23]++;if(kind)context_lines[cls]++;
            float s[4];bool ac,bc;if(!tree_rays_screen(pk,ca,cb,s,&ac,&bc))continue;
            float px=tree_rays_visible(s,pk->width,pk->height);pixels[cls]+=px;
            /* backwards: more than 112.5 degrees on screen from the depth direction at the line (backFade at full
             * strength over one half; the rule's own measure, whatever tree.back_fade is) */
            static const float full_rule[4]={1,TREE_BACK_COS_START,1.f/(TREE_BACK_COS_START-TREE_BACK_COS_GONE),0};
            const float dzc[4]={m.m8,m.m9,m.m10,m.m11};
            bool back=tree_back_fade(ca,cb,dzc,full_rule,pk->width*.5f,pk->height*.5f)>.5f;
            if(back){backwards[cls]++;backwards_px[cls]+=px;}
            if(px>400)long_lines[cls]++;
            {
                float q=fminf(ca[3],cb[3])/fmaxf(D,1e-12f);int bk=0;while(bk<BUCKETS-1&&q>=bucket_top[bk])bk++;
                b_lines[bk]++;b_px[bk]+=px;b_long[bk]+=px>400;if(back)b_back_px[bk]+=px;
                for(int k=0;k<CUTS;k++){
                    float sk[4];bool ak,bk2;if(!tree_rays_screen_at(pk,ca,cb,cut_k[k]*D,sk,&ak,&bk2))continue;
                    float pk2=tree_rays_visible(sk,pk->width,pk->height);cut_px[k]+=pk2;cut_long[k]+=pk2>400;if(back)cut_back_px[k]+=pk2;
                }
            }
            if(at){
                if(px>0&&nbest<examples&&tree_rays_point_distance(s,ax,ay)<3)best[nbest++]=(TreeRayExample){px,ca[3],cb[3],{s[0],s[1],s[2],s[3]},rg->layer,kind,cls,vi};
            }else if((front_examples?cls==FRONT:cls!=FRONT)&&px>0&&examples>0){
                TreeRayExample x={px,ca[3],cb[3],{s[0],s[1],s[2],s[3]},rg->layer,kind,cls,vi};
                if(nbest<examples)best[nbest++]=x;
                else{int low=0;for(int i=1;i<nbest;i++)if(best[i].px<best[low].px)low=i;if(px>best[low].px)best[low]=x;}
            }
        }
    }
    printf("Rays: %ld lines drawn; near plane w %.4g; depth direction on screen (%.2f, %.2f); data: %ld children not one ply below their parent, %ld ends off their ply's z\n",
           total,pk->near_w,zx,zy,odd_plies,odd_z);
    if(at)printf("Rays:   at (%.0f, %.0f) of the scene: %d drawn lines listed, %ld submitted lines the rule dropped; %d ranges in the record\n",ax,ay,nbest,dropped_here,pk->range_count);
    for(int k=0;k<CLASSES;k++){
        if(!lines[k])continue;
        printf("Rays:   %-34s %8.0f lines (%ld context) %10.0f px on screen; backwards %6.0f lines %9.0f px; over 400 px %5.0f; parent plies",
               names[k],lines[k],context_lines[k],pixels[k],backwards[k],backwards_px[k],long_lines[k]);
        for(int p=0;p<24;p++)if(by_ply[k][p])printf(" %d:%ld",p,by_ply[k][p]);
        printf("\n");
    }
    printf("Rays:   by the nearest end's depth (D = %.4g):",D);
    for(int k=0;k<BUCKETS;k++)if(b_lines[k])printf("  %s: %.0f lines %.0f px, %.0f over 400 px, %.0f px backwards;",bucket_names[k],b_lines[k],b_px[k],b_long[k],b_back_px[k]);
    printf("\nRays:   a fade nearer than k D would leave:");
    for(int k=0;k<CUTS;k++)printf("  k %.2f: %.0f px, %.0f lines over 400 px, %.0f px backwards;",cut_k[k],cut_px[k],cut_long[k],cut_back_px[k]);
    printf("\n");
    for(int i=0;i<nbest;i++)for(int j=i+1;j<nbest;j++)if(best[j].px>best[i].px){TreeRayExample x=best[i];best[i]=best[j];best[j]=x;}
    for(int i=0;i<nbest;i++){
        const TreeRayExample *x=&best[i];const TreeVertex *v=tree_cpu_vertices[x->kind];const int *edge_node=tree_edge_node[x->kind];
        int child=edge_node?edge_node[x->vi/2]:0,parent=child>0&&child<=trace.count?trace.nodes[child].parent:0;
        /* the angle on screen between the line and the depth direction at its parent end (as backFade measures it) */
        float ca[4],cb[4];tree_pick_clip(pk,v[x->vi].x,v[x->vi].y,v[x->vi].z,ca);tree_pick_clip(pk,v[x->vi+1].x,v[x->vi+1].y,v[x->vi+1].z,cb);
        const float *at=ca[3]>1e-6f?ca:cb;float d[4]={cb[0]-ca[0],cb[1]-ca[1],cb[2]-ca[2],cb[3]-ca[3]},hw=pk->width*.5f,hh=pk->height*.5f;
        float ex=(d[0]*at[3]-at[0]*d[3])*hw,ey=(d[1]*at[3]-at[1]*d[3])*hh,zx2=(m.m8*at[3]-at[0]*m.m11)*hw,zy2=(m.m9*at[3]-at[1]*m.m11)*hh;
        float angle=acosf(Clamp((ex*zx2+ey*zy2)/sqrtf(fmaxf((ex*ex+ey*ey)*(zx2*zx2+zy2*zy2),1e-30f)),-1,1))*RAD2DEG;
        printf("Rays:   #%d %s, %.0f px: %s layer %d, node %d %s (ply %d) <- %d %s (ply %d), raw z %.0f -> %.0f, w parent %.4g child %.4g, screen (%.0f,%.0f) -> (%.0f,%.0f), %.0f deg from depth, depth dir (%.2f,%.2f)\n",
               i+1,names[x->cls],x->px,x->kind?"context":"iteration",x->layer,child,child>0&&child<=trace.count?trace.nodes[child].san:"?",child>0&&child<=trace.count?trace.nodes[child].ply:-1,
               parent,parent>0?trace.nodes[parent].san:"?",parent>0?trace.nodes[parent].ply:-1,v[x->vi].z,v[x->vi+1].z,x->wa,x->wb,x->s[0],x->s[1],x->s[2],x->s[3],angle,
               zx2/sqrtf(fmaxf(zx2*zx2+zy2*zy2,1e-30f)),-zy2/sqrtf(fmaxf(zx2*zx2+zy2*zy2,1e-30f)));
    }
    fflush(stdout);
}
static int tree_script_loaded_depth(void){return live_enabled?live_loaded_depth:trace.deepest;}
static void tree_explore_log(double t,ViewOffset o){
    Camera3D c=tree_explore_view(t,o);TreeFocus f=tree_explore_focus(t,o);Vector3 lo={0},hi={0};
    float near_plane,far_plane;tree_clip_planes(c,f,&near_plane,&far_plane);
    bool box=tree_warped_bounds(f,&lo,&hi);float fit=box?tree_explore_fit(c,lo,hi,NULL):0;
    const TreeMaxFrame *mf=&tree_max_frame;const TreeDetailStats *st=&tree_detail_last;
    printf("Camera log t=%.2f DEPTH %d ply %.2f: eye (%.4g %.4g %.4g) target (%.4g %.4g %.4g) distance %.4g = x%.4g of the animation's, "
           "orbit %.3f %.3f, clip %.3g..%.4g, tree box %.4g x %.4g x %.4g (whole tree framed from %.4g); "
           "last frame: %.0fk lines in view, %.0fk drawn of %.0fk loaded, cut %s, deepest ply %d, plan %.2f ms\n",
        t,tree_live_mode?tree_clock(t).iteration:trace.deepest,f.ply,c.position.x,c.position.y,c.position.z,c.target.x,c.target.y,c.target.z,
        Vector3Distance(c.position,c.target),o.zoom,o.orbit_x,o.orbit_y,near_plane,far_plane,hi.x-lo.x,hi.y-lo.y,hi.z-lo.z,fit,
        st->mode>=2?st->edges_in_view/1e3:0,st->edges_drawn/1e3,st->edges_loaded/1e3,
        st->mode==3?"coverage":st->mode!=2?"-":isinf(mf->cut)?"none":TextFormat("at %.4g (view %.4g..%.4g)",mf->cut,mf->dmin,mf->dmax),st->deepest_ply,st->cpu_ms);
    fflush(stdout);
}
static unsigned tree_script_keys(const char *keys){
    unsigned held=0;char word[16];
    for(const char *p=keys;*p;){
        size_t n=strcspn(p,"+");snprintf(word,sizeof(word),"%.*s",(int)(n<15?n:15),p);p+=n;if(*p=='+')p++;
        for(char *q=word;*q;q++)*q=(char)toupper((unsigned char)*q);
        held|=!strcmp(word,"W")?TREE_KEY_W:!strcmp(word,"A")?TREE_KEY_A:!strcmp(word,"S")?TREE_KEY_S:!strcmp(word,"D")?TREE_KEY_D:
              !strcmp(word,"Q")?TREE_KEY_OUT:!strcmp(word,"E")?TREE_KEY_IN:!strcmp(word,"SHIFT")?TREE_KEY_SHIFT:0u;
    }
    return held;
}
/* Once a frame, before main.c reads the frame's input. ready: the tree is drawn (not waiting). */
static void tree_explore_script(double now,double *timeline,bool *paused,ViewOffset *o,uint32_t *navigation,bool ready){
    if(!tree_script.loaded)tree_script_load();
    if(tree_script.fps_on){
        tree_script.fps_frames++;tree_script.fps_worst=fmax(tree_script.fps_worst,now-tree_script.fps_last);tree_script.fps_last=now;
        if(now>=tree_script.until){
            tree_script.fps_on=false;double span=now-tree_script.fps_from;
            printf("Camera script: %.1f fps over %.2f s (%ld frames), worst frame %.1f ms\n",tree_script.fps_frames/span,span,tree_script.fps_frames,tree_script.fps_worst*1e3);fflush(stdout);
        }
    }
    if(tree_script.next>=tree_script.count||!ready)return;
    if(tree_script.frames>0){tree_script.frames--;return;}
    if(now<tree_script.until)return;
    TreeScriptStep *s=&tree_script.steps[tree_script.next];const char *op=s->op;
    if(!strcmp(op,"loaded")||!strcmp(op,"depth")){
        if(tree_script_loaded_depth()<(int)s->a)return; /* not yet */
        if(!strcmp(op,"depth")&&tree_live_mode){
            int d=(int)Clamp(s->a,1,10);TreeSlot slots[11];tree_schedule(slots);
            *timeline=slots[d].normal+.5*TREE_FORWARD_SLOT_SECONDS;*paused=true;(*navigation)++;
        }
    }
    else if(!strcmp(op,"pause"))*paused=true;
    else if(!strcmp(op,"play"))*paused=false;
    else if(!strcmp(op,"seek")){*timeline=s->a;*paused=true;(*navigation)++;}
    else if(!strcmp(op,"segment")){
        char name[16]="";float into=0;sscanf(s->text,"%15s %f",name,&into);
        double at=!strcmp(name,"final")?tree_show_start(TREE_SHOW_FINAL):!strcmp(name,"flyby")?tree_show_start(TREE_SHOW_FLYBY): /* (the replay's start with tree.show_flyby 0) */
                  !strcmp(name,"replay")?tree_show_start(TREE_SHOW_REPLAY):0;
        *timeline=at+into;*paused=true;(*navigation)++;
    }
    else if(!strcmp(op,"wait"))tree_script.until=now+s->a;
    else if(!strcmp(op,"frames"))tree_script.frames=(int)s->a;
    else if(!strcmp(op,"fps")){tree_script.until=now+s->a;tree_script.fps_on=true;tree_script.fps_from=tree_script.fps_last=now;tree_script.fps_frames=0;tree_script.fps_worst=0;}
    else if(!strcmp(op,"wheel")){tree_explore_fake.wheel=s->a;tree_explore_fake.at=s->args>=3?(Vector2){s->b,s->c-(float)TREE_EXPLORE_TOP}:(Vector2){TREE_EXPLORE_W*.5f,TREE_EXPLORE_H*.5f};}
    else if(!strcmp(op,"key")){tree_explore_fake.held=tree_script_keys(s->text);tree_explore_fake.held_until=GetTime()+s->a;tree_script.until=now+s->a;}
    else if(!strcmp(op,"frame"))tree_explore_fake.frame=true;
    else if(!strcmp(op,"home"))tree_explore_fake.home=true;
    else if(!strcmp(op,"drag")){ /* main.c's drag, one frame of it */
        if(s->shift){tree_explore_view(*timeline,*o);lab_camera_pan(o,-s->a/(float)TREE_EXPLORE_H,s->b/(float)TREE_EXPLORE_H);}
        else{o->orbit_x+=s->a*.0025f;o->orbit_y=Clamp(o->orbit_y+s->b*.0025f,-1.2f,1.2f);}
        *paused=true;
    }
    else if(!strcmp(op,"orbit")){o->orbit_x=s->a;o->orbit_y=Clamp(s->b,-1.2f,1.2f);*paused=true;}
    else if(!strcmp(op,"reset")){*o=(ViewOffset){.zoom=1};tree_explore_tween.active=false;*paused=true;} /* the animation's camera at once */
    else if(!strcmp(op,"capture")){snprintf(tree_script.capture,sizeof(tree_script.capture),"%s",s->text);tree_script.capture_due=true;}
    else if(!strcmp(op,"select"))snprintf(tree_script_select,sizeof(tree_script_select),"%s",s->text);
    else if(!strcmp(op,"log"))tree_explore_log(*timeline,*o);
    else if(!strcmp(op,"rays"))tree_explore_rays(s->args?(int)s->a:12,s->args>=3,s->b,s->c-(float)TREE_EXPLORE_TOP); /* N < 0: the longest lines with both ends in front */
    else if(!strcmp(op,"quit"))tree_script.quit=true;
    else fprintf(stderr,"Camera script: unknown step \"%s\"\n",op);
    printf("Camera script %d/%d at %.2f s (show %.2f): %s %s\n",tree_script.next+1,tree_script.count,now,*timeline,op,s->text);fflush(stdout);
    tree_script.next++;
}
/* This frame's canvas is wanted (main.c then does not draw straight into the window). */
static bool tree_explore_capture_due(void){return tree_script.capture_due;}
/* After the frame is drawn: the script's capture. True when the script has ended the run. */
static bool tree_explore_after_frame(RenderTexture2D target){
    if(tree_script.capture_due){
        tree_script.capture_due=false;
        Image im=LoadImageFromTexture(target.texture);ImageFlipVertical(&im);bool ok=ExportImage(im,tree_script.capture);UnloadImage(im);
        printf("Camera script: %s %s\n",ok?"captured":"capture failed:",tree_script.capture);fflush(stdout);
    }
    return tree_script.quit;
}

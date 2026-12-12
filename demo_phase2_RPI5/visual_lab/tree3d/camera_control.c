#include "camera_control.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
static Vector2 pan;
static Vector3 world_pan;
static Camera3D last_camera;
void lab_camera_set_pan(float x,float y){pan=(Vector2){x,y};world_pan=(Vector3){0};}
void lab_camera_set_offset(LabCameraOffset o){pan=(Vector2){o.pan_x,o.pan_y};world_pan=o.world_pan;}
void lab_camera_pan(LabCameraOffset *o,float dx,float dy){
    Camera3D c=last_camera;
    Vector3 forward=Vector3Normalize(Vector3Subtract(c.target,c.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,c.up));
    Vector3 up=Vector3Normalize(Vector3CrossProduct(right,forward));
    float span=c.projection==CAMERA_ORTHOGRAPHIC?c.fovy:2*Vector3Distance(c.position,c.target)*tanf(c.fovy*DEG2RAD*.5f);
    o->world_pan=Vector3Add(o->world_pan,Vector3Scale(Vector3Add(Vector3Scale(right,dx),Vector3Scale(up,dy)),span));
}
Camera3D lab_camera_apply(Camera3D c){
    Vector3 forward=Vector3Normalize(Vector3Subtract(c.target,c.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,c.up));
    Vector3 up=Vector3Normalize(Vector3CrossProduct(right,forward));
    float span=c.projection==CAMERA_ORTHOGRAPHIC?c.fovy:2*Vector3Distance(c.position,c.target)*tanf(c.fovy*DEG2RAD*.5f);
    Vector3 shift=Vector3Add(Vector3Scale(right,pan.x*span),Vector3Scale(up,pan.y*span));
    shift=Vector3Add(shift,world_pan);c.position=Vector3Add(c.position,shift);c.target=Vector3Add(c.target,shift);last_camera=c;return c;
}
LabCameraOffset lab_camera_return(LabCameraOffset a,double elapsed){
    double t=fmax(0,fmin(1,elapsed/3.0));
    float keep=(float)(1-t*t*t*(10+t*(-15+6*t)));
    return(LabCameraOffset){a.orbit_x*keep,a.orbit_y*keep,expf(logf(fmaxf(a.zoom,.001f))*keep),a.pan_x*keep,a.pan_y*keep,Vector3Scale(a.world_pan,keep)};
}
static Matrix view_clip;
static float view_scale;
static bool view_cull;
static long view_frames,view_tests,view_skips;
static void view_report(void){
    /* One line at exit, so a run's log shows whether culling took part. */
    if(view_tests)printf("View culling: %ld views, %ld boxes tested, %ld skipped\n",view_frames,view_tests,view_skips);
}
void lab_view_begin(float viewport_height){
    Matrix projection=rlGetMatrixProjection();
    view_clip=MatrixMultiply(rlGetMatrixModelview(),projection);
    view_scale=projection.m5*viewport_height*.5f;
    view_cull=lab_quality("scene.cull",0)>=.5f;
    if(!view_frames++)atexit(view_report);
}
bool lab_view_box(Vector3 low,Vector3 high){
    if(!view_cull)return true;
    view_tests++;
    /* Clip-space test of the eight corners with a 2% guard band, so a line
     * on the very edge of the picture is never dropped. */
    int outside[6]={0};
    for(int i=0;i<8;i++){
        float x=i&1?high.x:low.x,y=i&2?high.y:low.y,z=i&4?high.z:low.z;
        float cx=view_clip.m0*x+view_clip.m4*y+view_clip.m8*z+view_clip.m12;
        float cy=view_clip.m1*x+view_clip.m5*y+view_clip.m9*z+view_clip.m13;
        float cz=view_clip.m2*x+view_clip.m6*y+view_clip.m10*z+view_clip.m14;
        float cw=view_clip.m3*x+view_clip.m7*y+view_clip.m11*z+view_clip.m15,guard=cw*1.02f;
        outside[0]+=cx<-guard;outside[1]+=cx>guard;outside[2]+=cy<-guard;outside[3]+=cy>guard;outside[4]+=cz<-cw;outside[5]+=cz>cw;
    }
    for(int k=0;k<6;k++)if(outside[k]==8){view_skips++;return false;}
    return true;
}
float lab_view_pixels_per_mm(Vector3 p){
    float cw=view_clip.m3*p.x+view_clip.m7*p.y+view_clip.m11*p.z+view_clip.m15;
    return view_scale/fmaxf(cw,.001f);
}
bool lab_view_small(LabDetail *d,float scale,float threshold){
    bool continuous=d->scale>0&&fabsf(scale-d->scale)<.2f*threshold;
    d->small=continuous&&d->small?scale<threshold*1.15f:scale<threshold;
    d->scale=scale;return d->small;
}

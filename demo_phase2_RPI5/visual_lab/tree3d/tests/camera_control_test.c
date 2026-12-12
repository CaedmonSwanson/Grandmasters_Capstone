#include "../camera_control.h"
#include "raymath.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void vector_near(Vector3 a,Vector3 b,float tolerance){assert(Vector3Distance(a,b)<tolerance);}
static void scalar_near(float a,float b,float tolerance){assert(fabsf(a-b)<tolerance);}
static bool finite_offset(LabCameraOffset a){return isfinite(a.orbit_x)&&isfinite(a.orbit_y)&&isfinite(a.zoom)&&isfinite(a.pan_x)&&isfinite(a.pan_y);}
static void offsets_near(LabCameraOffset a,LabCameraOffset b,float tolerance){
    scalar_near(a.orbit_x,b.orbit_x,tolerance);scalar_near(a.orbit_y,b.orbit_y,tolerance);
    scalar_near(a.zoom,b.zoom,tolerance);scalar_near(a.pan_x,b.pan_x,tolerance);scalar_near(a.pan_y,b.pan_y,tolerance);
}
static void check_pan(Camera3D camera,Vector3 expected_right,Vector3 expected_up){
    const float px=.25f,py=-.125f;
    float distance=Vector3Distance(camera.position,camera.target);
    float span=camera.projection==CAMERA_ORTHOGRAPHIC?camera.fovy:2*distance*tanf(camera.fovy*DEG2RAD*.5f);
    Vector3 expected=Vector3Add(Vector3Scale(expected_right,px*span),Vector3Scale(expected_up,py*span));
    lab_camera_set_pan(px,py);Camera3D result=lab_camera_apply(camera);
    vector_near(Vector3Subtract(result.position,camera.position),expected,.0001f);
    vector_near(Vector3Subtract(result.target,camera.target),expected,.0001f);
    vector_near(Vector3Subtract(result.position,result.target),Vector3Subtract(camera.position,camera.target),.0001f);
    vector_near(result.up,camera.up,.0001f);scalar_near(result.fovy,camera.fovy,.0001f);
    assert(result.projection==camera.projection);
    scalar_near(Vector3Distance(result.position,result.target),distance,.0001f);
    /* A fixed point in the focal plane moves in the opposite screen direction
     * to the camera. A full vertical span is exactly the viewport height. */
    Vector2 before=GetWorldToScreenEx(camera.target,camera,1600,1200);
    Vector2 after=GetWorldToScreenEx(camera.target,result,1600,1200);
    scalar_near(after.x-before.x,-px*1200,.005f);
    scalar_near(after.y-before.y,py*1200,.005f);
    lab_camera_set_pan(0,0);Camera3D reset=lab_camera_apply(camera);
    vector_near(reset.position,camera.position,.0001f);vector_near(reset.target,camera.target,.0001f);
}
int main(void){
    Camera3D y_up={.position={4,3,12},.target={4,3,2},.up={0,1,0},.fovy=70,.projection=CAMERA_PERSPECTIVE};
    Camera3D z_up={.position={4,-7,2},.target={4,3,2},.up={0,0,1},.fovy=35,.projection=CAMERA_PERSPECTIVE};
    check_pan(y_up,(Vector3){1,0,0},(Vector3){0,1,0});check_pan(z_up,(Vector3){1,0,0},(Vector3){0,0,1});
    y_up.projection=z_up.projection=CAMERA_ORTHOGRAPHIC;y_up.fovy=8;z_up.fovy=130;
    check_pan(y_up,(Vector3){1,0,0},(Vector3){0,1,0});check_pan(z_up,(Vector3){1,0,0},(Vector3){0,0,1});
    /* Pan establishes a world-space pivot. Rotating afterward must not rotate
     * that translation back around the original scene target. */
    LabCameraOffset panned={.zoom=1};lab_camera_set_offset(panned);lab_camera_apply(y_up);
    lab_camera_pan(&panned,.2f,-.1f);lab_camera_set_offset(panned);
    Camera3D translated=lab_camera_apply(y_up);
    Camera3D orbited=y_up;Vector3 delta=Vector3Subtract(y_up.position,y_up.target);
    orbited.position=Vector3Add(y_up.target,Vector3RotateByAxisAngle(delta,(Vector3){0,1,0},1.3f));
    Camera3D result=lab_camera_apply(orbited);vector_near(result.target,translated.target,.00001f);
    vector_near(Vector3Subtract(result.position,orbited.position),panned.world_pan,.00001f);
    vector_near(lab_camera_return(panned,3).world_pan,(Vector3){0},.00001f);
    lab_camera_set_offset((LabCameraOffset){.zoom=1});
    const LabCameraOffset identity={.zoom=1};
    for(int sample=0;sample<=1000;sample++){
        float zoom=.15f+(4-.15f)*sample/1000;
        LabCameraOffset from={.orbit_x=2.3f,.orbit_y=-1.2f,.zoom=zoom,.pan_x=-.8f,.pan_y=.6f};
        offsets_near(lab_camera_return(from,-2),from,.000001f);
        offsets_near(lab_camera_return(from,0),from,.000001f);
        offsets_near(lab_camera_return(from,3),identity,.000001f);
        offsets_near(lab_camera_return(from,30),identity,.000001f);
        LabCameraOffset previous=lab_camera_return(from,0);
        for(int tick=1;tick<=300;tick++){
            LabCameraOffset a=lab_camera_return(from,tick*.01);assert(finite_offset(a));
            assert(fabsf(a.orbit_x)<=fabsf(previous.orbit_x)+.000001f);
            assert(fabsf(a.orbit_y)<=fabsf(previous.orbit_y)+.000001f);
            assert(fabsf(a.pan_x)<=fabsf(previous.pan_x)+.000001f);
            assert(fabsf(a.pan_y)<=fabsf(previous.pan_y)+.000001f);
            assert(a.orbit_x>=0&&a.orbit_y<=0&&a.pan_x<=0&&a.pan_y>=0);
            assert(a.zoom>=fminf(zoom,1)-.000001f&&a.zoom<=fmaxf(zoom,1)+.000001f);
            if(zoom<1)assert(a.zoom>=previous.zoom-.000001f);
            else assert(a.zoom<=previous.zoom+.000001f);
            previous=a;
        }
        LabCameraOffset middle=lab_camera_return(from,1.5);
        scalar_near(middle.orbit_x,from.orbit_x*.5f,.000001f);
        scalar_near(middle.pan_y,from.pan_y*.5f,.000001f);
        scalar_near(middle.zoom,sqrtf(zoom),.000001f);
        /* Quintic ease has zero endpoint velocity; differences are measured
         * independently in offset and log zoom coordinates. */
        double dt=.001;
        LabCameraOffset near_start=lab_camera_return(from,dt),near_end=lab_camera_return(from,3-dt);
        assert(fabs((near_start.pan_x-from.pan_x)/dt)<.001);
        assert(fabs(near_end.pan_x/dt)<.001);
        assert(fabs(log(near_start.zoom/from.zoom)/dt)<.001);
        assert(fabs(log(near_end.zoom)/dt)<.001);
    }
    puts("Camera control: perspective/orthographic Y-up/Z-up pan and projection; 301,301 finite return samples; exact endpoints, monotone offsets/log zoom, zero endpoint velocity PASS");
    return 0;
}

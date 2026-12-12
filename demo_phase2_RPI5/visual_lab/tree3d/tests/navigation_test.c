#include "../navigation.h"
#include "../full_board.h"
#include "../camera_control.h"
#include "raymath.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>

static void selection_check(void){
    const double system_start=LAB_TREE_SECONDS+LAB_RFID_SECONDS+LAB_SCAN_SECONDS;
    uint32_t generation=47;
    for(int selection=0;selection<SYS_COUNT+16;selection++){
        double time=1.25;bool paused=false;uint32_t previous=generation;
        assert(lab_select_board(selection,&time,&paused,&generation));
        assert(paused&&generation==previous+1);
        if(selection==SYS_RFID||selection>=SYS_COUNT){
            assert(time>=LAB_TREE_SECONDS&&time<LAB_TREE_SECONDS+LAB_RFID_SECONDS);
        }else{
            assert(time>=system_start&&time<LAB_PLAYLIST_SECONDS);
            assert(lab_system_stage(time-system_start)==selection);
        }
    }
    const int invalid[]={-1,-2,SYS_COUNT+16,SYS_COUNT+17,INT_MIN,INT_MAX};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++)for(int initial_pause=0;initial_pause<2;initial_pause++){
        double time=79.25;bool paused=initial_pause!=0;uint32_t previous=generation;
        assert(!lab_select_board(invalid[i],&time,&paused,&generation));
        assert(time==79.25&&paused==(initial_pause!=0)&&generation==previous);
    }
}

static void companion_check(void){
    const double times[]={0,8,22,36,52,60,VGA_RGB_BEGIN-.001,VGA_RGB_BEGIN,
        (VGA_RGB_BEGIN+VGA_SCOPE_END)/2,VGA_SCOPE_END-.001,VGA_SCOPE_END,121};
    for(int phase=LAB_PHASE_TREE;phase<=LAB_PHASE_SYSTEM;phase++)for(unsigned t=0;t<sizeof(times)/sizeof(times[0]);t++){
        LabSnapshot s={.phase=phase,.phase_time=times[t],.inspected_board=-1,.playback_rate=1};
        const int expected=phase==LAB_PHASE_SYSTEM&&times[t]>=VGA_RGB_BEGIN&&times[t]<VGA_SCOPE_END?LAB_COMPANION_SCOPE:phase;
        assert(lab_companion_view(&s)==expected);
        for(int inspected=-1;inspected<SYS_COUNT+16;inspected++)for(int paused=0;paused<2;paused++){
            s.paused=paused;s.playback_rate=paused?0:1;s.inspected_board=inspected;
            assert(lab_companion_view(&s)==expected);
        }
    }
}

static Vector2 project(Vector3 world,Camera3D camera,Rectangle viewport){
    Vector2 p=GetWorldToScreenEx(world,camera,(int)viewport.width,(int)viewport.height);
    return(Vector2){p.x+viewport.x,p.y+viewport.y};
}
static void expect_pick(const LabSnapshot *s,LabCameraOffset control,Vector2 point,int expected){
    int actual=full_board_pick(s,1600,1030,control.orbit_x,control.orbit_y,control.zoom,point);
    if(actual!=expected)fprintf(stderr,"Pick at %.2f, %.2f: expected module %d, got %d\n",point.x,point.y,expected,actual);
    assert(actual==expected);
}
static void picking_check(void){
    LabSnapshot s={.phase=LAB_PHASE_SCAN,.phase_time=LAB_SCAN_SECONDS,.move_from=12,.move_to=28};
    const LabCameraOffset controls[]={
        {.zoom=1},
        {.orbit_x=.22f,.orbit_y=.10f,.zoom=1.25f,.world_pan={12,-9,3}},
        {.orbit_x=-.36f,.orbit_y=.16f,.zoom=1.3f,.pan_x=.025f,.pan_y=-.018f,.world_pan={-7,5,-2}}
    };
    Rectangle viewport=full_board_end_viewport(1600,1030);
    for(unsigned view=0;view<sizeof(controls)/sizeof(controls[0]);view++){
        LabCameraOffset control=controls[view];lab_camera_set_offset(control);
        Camera3D camera=lab_camera_apply(full_board_end_camera(1600,1030,control.orbit_x,control.orbit_y,control.zoom,&s));
        for(int module=0;module<16;module++){
            Vector3 center=full_board_module_center(module);center.z=3.6f;
            Vector2 point=project(center,camera,viewport);
            assert(CheckCollisionPointRec(point,viewport));
            expect_pick(&s,control,point,module);
            LabSnapshot hidden=s;hidden.phase_time=1.999;
            expect_pick(&hidden,control,point,-1);
        }
        /* The ten-millimetre assembly gaps must not select their neighbours. */
        for(int row=0;row<4;row++)for(int gap=0;gap<3;gap++){
            Vector3 left=full_board_module_center(row*4+gap);
            Vector3 bottom=full_board_module_center(gap*4+row);
            expect_pick(&s,control,project((Vector3){left.x+55,left.y,3.6f},camera,viewport),-1);
            expect_pick(&s,control,project((Vector3){bottom.x,bottom.y+55,3.6f},camera,viewport),-1);
        }
        const Vector3 outside[]={{-230,0,3.6f},{230,0,3.6f},{0,-230,3.6f},{0,230,3.6f}};
        for(unsigned i=0;i<sizeof(outside)/sizeof(outside[0]);i++)
            expect_pick(&s,control,project(outside[i],camera,viewport),-1);
        expect_pick(&s,control,(Vector2){viewport.x-1,viewport.y+viewport.height/2},-1);
        expect_pick(&s,control,(Vector2){viewport.x+viewport.width+1,viewport.y+viewport.height/2},-1);
        expect_pick(&s,control,(Vector2){viewport.x+viewport.width/2,viewport.y-1},-1);
        expect_pick(&s,control,(Vector2){viewport.x+viewport.width/2,viewport.y+viewport.height+1},-1);
        expect_pick(NULL,control,(Vector2){800,500},-1);
    }
    lab_camera_set_offset((LabCameraOffset){.zoom=1});
}
int main(void){
    selection_check();companion_check();picking_check();
    puts("Navigation: 23 board IDs seek the shared timeline; invalid IDs preserve state; companion pause/resume invariance; 16 PCB picks, gaps and hidden states across three pan/orbit views PASS (no window)");
    return 0;
}

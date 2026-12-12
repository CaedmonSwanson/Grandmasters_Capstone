#include "../system_scene.h"
#include "../full_board.h"
#include "../crt_model.h"
#include "../vga_signal.h"
#include "../camera_control.h"
#include "raymath.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void camera_valid(Camera3D c){
    assert(isfinite(c.position.x)&&isfinite(c.position.y)&&isfinite(c.position.z));
    assert(isfinite(c.target.x)&&isfinite(c.target.y)&&isfinite(c.target.z));
    Vector3 view=Vector3Subtract(c.target,c.position);
    assert(Vector3Length(view)>10);
    assert(Vector3Length(Vector3CrossProduct(Vector3Normalize(view),c.up))>.1f);
    assert(c.fovy>10&&c.fovy<90);
}
static void packet_check(void){
    const uint8_t known[]="123456789";
    assert(lab_demo_crc16(known,9)==0x29b1);
    LabSnapshot s={.phase=LAB_PHASE_SYSTEM,.move_from=12,.move_to=28};
    memset(s.final_board,' ',sizeof(s.final_board));
    const char pieces[]="PNBRQKpnbrqk";
    const uint8_t codes[]={1,2,3,4,5,6,9,10,11,12,13,14};
    memcpy(s.final_board,pieces,12);
    s.final_board[62]='.';s.final_board[63]=0; /* Non-piece cells stay empty. */
    for(int hop=0;hop<SYS_COUNT;hop++){
        uint8_t frame[LAB_DEMO_FRAME_BYTES];lab_demo_frame(&s,hop,frame);
        const uint8_t header[]={0xec,0x45,1,0x10,0,1,0,66};
        assert(!memcmp(frame,header,sizeof(header)));
        for(int i=0;i<64;i++)assert(frame[8+i]==(i<12?codes[i]:0));
        assert(frame[72]==12&&frame[73]==28);
        uint16_t stored=(uint16_t)((frame[74]<<8)|frame[75]);
        assert(lab_demo_crc16(frame,74)==stored);
        uint8_t wire[LAB_STATE_WIRE_MAX];size_t count=lab_state_cobs(frame,wire);
        char restored[64];int from=-1,to=-1;assert(lab_state_decode(wire,count,restored,&from,&to));
        assert(!memcmp(restored,pieces,12)&&from==12&&to==28);
        for(int i=12;i<64;i++)assert(restored[i]==' ');
        frame[8+28]^=1;assert(lab_demo_crc16(frame,74)!=stored);
    }
}
static void layer_check(void){
    unsigned ticks[SYS_COUNT][5]={{0}};
    for(int i=0;i<122000;i++){
        double t=(i+.5)*.001;int stage=lab_system_stage(t),layer=lab_system_layer(t);
        assert(layer>=0&&layer<=lab_system_nodes[stage].copper_layers);
        ticks[stage][layer]++;
    }
    for(int stage=1;stage<SYS_COUNT;stage++){
        for(int layer=1;layer<=lab_system_nodes[stage].copper_layers;layer++){
            assert(ticks[stage][layer]==2000); /* Every copper layer gets 2s. */
        }
    }
    const double begins[]={0,12,26,40,0,64,0};
    for(int stage=0;stage<SYS_COUNT;stage++){
        int layers=lab_system_nodes[stage].copper_layers;if(!layers||stage==SYS_RFID)continue;
        double begin=begins[stage];
        assert(lab_system_layer(begin-.001)==0);
        for(int layer=1;layer<=layers;layer++){
            double t=begin+(layer-1)*2;
            assert(lab_system_layer(t+.001)==layer);
            assert(lab_system_layer(t+1.999)==layer);
        }
        assert(lab_system_layer(begin+layers*2)==0);
    }
}
static void same_camera(Camera3D a,Camera3D b){
    assert(Vector3Distance(a.position,b.position)<.002f);
    assert(Vector3Distance(a.target,b.target)<.002f);
    assert(Vector3Distance(a.up,b.up)<.0001f);
    assert(fabsf(a.fovy-b.fovy)<.0001f);
}
static void focus_check(void){
    LabSnapshot s={.phase=LAB_PHASE_SYSTEM,.phase_time=72,.paused=true,.move_to=28};
    system_scene_set_focus(-1,0);
    LabCameraOffset manual={.orbit_x=2.8f,.orbit_y=-.65f,.zoom=.7f,.world_pan={150,-60,25}};
    lab_camera_set_offset(manual);
    Camera3D from=lab_camera_apply(system_scene_camera(&s,1600,1200,manual.orbit_x,manual.orbit_y,manual.zoom));
    system_scene_focus_from(from);lab_camera_set_offset((LabCameraOffset){.zoom=1});
    system_scene_set_focus(SYS_POWER,0);
    Camera3D previous=lab_camera_apply(system_scene_camera(&s,1600,1200,0,0,1));same_camera(previous,from);
    for(int tick=1;tick<=1200;tick++){
        system_scene_set_focus(SYS_POWER,(float)lab_system_ease(tick/1200.0));
        Camera3D current=system_scene_camera(&s,1600,1200,0,0,1);camera_valid(current);
        assert(Vector3Distance(current.position,previous.position)<6);
        assert(Vector3Distance(current.target,previous.target)<3);previous=current;
    }
    same_camera(previous,system_scene_focus_camera(&s,SYS_POWER,0,0,1));
    /* Retarget from an already inspected, panned and orbited board. */
    manual=(LabCameraOffset){.orbit_x=-2.6f,.orbit_y=-.9f,.zoom=.45f,.world_pan={-45,27,18}};
    lab_camera_set_offset(manual);
    from=lab_camera_apply(system_scene_camera(&s,1600,1200,manual.orbit_x,manual.orbit_y,manual.zoom));
    system_scene_focus_from(from);lab_camera_set_offset((LabCameraOffset){.zoom=1});
    system_scene_set_focus(SYS_COUNT+3,0);same_camera(system_scene_camera(&s,1600,1200,0,0,1),from);
    float partial=(float)lab_system_ease(.45/1.2);
    system_scene_set_focus(SYS_COUNT+3,partial);previous=system_scene_camera(&s,1600,1200,0,0,1);
    /* Resume partway through selection; the first frame retains that exact
     * intermediate camera instead of jumping to the destination board. */
    s.paused=false;system_scene_set_focus(SYS_COUNT+3,partial);
    same_camera(system_scene_camera(&s,1600,1200,0,0,1),previous);
    for(int tick=1;tick<=700;tick++){
        s.phase_time+=.001;system_scene_set_focus(SYS_COUNT+3,partial*(1-(float)lab_system_ease(tick/3000.0)));
        Camera3D current=system_scene_camera(&s,1600,1200,0,0,1);camera_valid(current);
        assert(Vector3Distance(current.position,previous.position)<6);previous=current;
    }
    /* Pausing during the return must freeze the visible pose even though the
     * UI's completed focus clock supplies a blend of one again. */
    s.paused=true;system_scene_set_focus(SYS_COUNT+3,1);
    same_camera(system_scene_camera(&s,1600,1200,0,0,1),previous);
    same_camera(system_scene_camera(&s,1600,1200,0,0,1),previous);
    s.paused=false;system_scene_set_focus(SYS_COUNT+3,1);
    same_camera(system_scene_camera(&s,1600,1200,0,0,1),previous);
    for(int tick=1;tick<=3000;tick++){
        s.phase_time+=.001;system_scene_set_focus(SYS_COUNT+3,1-(float)lab_system_ease(tick/3000.0));
        Camera3D current=system_scene_camera(&s,1600,1200,0,0,1);camera_valid(current);
        assert(Vector3Distance(current.position,previous.position)<6);previous=current;
    }
    system_scene_set_focus(-1,0);same_camera(system_scene_camera(&s,1600,1200,0,0,1),previous);
    /* Opposite views around one target must never collapse eye into target. */
    s.paused=true;from=system_scene_focus_camera(&s,SYS_SENSOR,PI,0,1);
    system_scene_focus_from(from);
    for(int i=0;i<=100;i++){
        system_scene_set_focus(SYS_SENSOR,i/100.f);
        Camera3D current=system_scene_camera(&s,1600,1200,0,0,1);camera_valid(current);
        assert(Vector3Distance(current.position,current.target)>200);
    }
    system_scene_set_focus(-1,0);lab_camera_set_offset((LabCameraOffset){.zoom=1});
}
static Vector3 route_outward(const LabCableRoute*r,bool end){
    return Vector3Normalize(Vector3Subtract(r->point[end?r->count-2:1],r->point[end?r->count-1:0]));
}
static void routing_check(void){
    LabSnapshot snapshot={.phase=LAB_PHASE_SYSTEM,.phase_time=72};LabCableRoute routes[32];
    const int orientations[]={0,1,8,9};
    for(unsigned orientation=0;orientation<sizeof(orientations)/sizeof(orientations[0]);orientation++){
        snapshot.move_to=orientations[orientation];int count=system_scene_routes(&snapshot,routes,32);assert(count==24);
        for(int i=0;i<count;i++){
            const LabCableRoute*r=&routes[i];assert(r->count>=2&&r->count<LAB_ROUTE_SAMPLES);assert(r->waypoint_count>=2);
            for(int j=1;j<r->waypoint_count;j++){
                Vector3 d=Vector3Subtract(r->waypoint[j],r->waypoint[j-1]);
                int changed=(fabsf(d.x)>.001f)+(fabsf(d.y)>.001f)+(fabsf(d.z)>.001f);
                assert(changed==1); /* Every trunk follows exactly one world axis. */
            }
            assert(Vector3Distance(route_outward(r,false),Vector3Normalize(Vector3Subtract(r->waypoint[1],r->waypoint[0])))<.001f);
            assert(Vector3Distance(route_outward(r,true),Vector3Normalize(Vector3Subtract(r->waypoint[r->waypoint_count-2],r->waypoint[r->waypoint_count-1])))<.001f);
            /* Check dense points along every rendered segment, not just the
             * waypoints: cables must stay out of all three board interiors.
             * The bridge's short native USB lead is allowed at its own port. */
            for(int j=1;j<r->count;j++)for(int step=0;step<=8;step++){
                Vector3 p=Vector3Lerp(r->point[j-1],r->point[j],step/8.f);
                for(int id=SYS_CHESS;id<=SYS_POWER;id++){
                    const LabSystemNode*n=&lab_system_nodes[id];
                    bool inside=fabsf(p.x-n->x)<46&&fabsf(p.y-n->y)<46&&p.z>n->z-4&&p.z<n->z+20;
                    if(inside){fprintf(stderr,"Cable %d cuts board %d at %.2f %.2f %.2f\n",i,id,p.x,p.y,p.z);assert(!inside);}
                }
            }
        }
        for(int row=0;row<4;row++){
            const LabCableRoute*r=&routes[row*4+3];Vector3 end=r->point[r->count-1];
            assert(end.x>372&&end.x<375);assert(fabsf(end.z-17)<.01f);
            assert(Vector3Distance(route_outward(r,true),(Vector3){-1,0,0})<.001f);
            if(row)assert(end.y>routes[(row-1)*4+3].point[routes[(row-1)*4+3].count-1].y);
        }
        assert(Vector3Distance(route_outward(&routes[16],false),(Vector3){0,-1,0})<.001f);
        assert(Vector3Distance(route_outward(&routes[16],true),(Vector3){-1,0,0})<.001f);
        assert(Vector3Distance(route_outward(&routes[17],false),(Vector3){0,1,0})<.001f);
        assert(Vector3Distance(route_outward(&routes[17],true),(Vector3){1,0,0})<.001f);
        assert(Vector3Distance(route_outward(&routes[18],false),(Vector3){0,1,0})<.001f);
        assert(Vector3Distance(route_outward(&routes[18],true),(Vector3){0,1,0})<.001f);
        Vector3 native_face=system_scene_dac_point((Vector3){26.320096f,-3.815536f,6.3f});
        assert(Vector3Distance(routes[18].point[0],native_face)<.0002f);
    }
    puts("Routing: 24 rounded orthogonal cables in all4PCB orientations; copper-interior clearance; rotated native J200 order; perpendicular RJ45/USB/VGA mating; native STEP socket alignment PASS");
}
int main(void){
    packet_check();layer_check();focus_check();routing_check();
    if(getenv("ECE453_CHECK_GPU_ASSETS")){
        SetTraceLogLevel(LOG_WARNING);SetConfigFlags(FLAG_WINDOW_HIDDEN);InitWindow(64,64,"Native hardware asset validation");
        assert(IsWindowReady());assert(system_scene_init(GetFontDefault(),GetFontDefault()));
        system_scene_close();CloseWindow();
        puts("Native hardware GPU assets: hidden-context load/upload/unload PASS");
    }
    for(int pin=1;pin<=40;pin++){
        Vector2 pad=vga_header_position(pin);
        Vector3 mounted=system_scene_dac_point((Vector3){pad.x,pad.y,0});
        assert(Vector3Distance(mounted,system_scene_gpio_pin(pin))<.0002f);
    }
    assert(lab_system_stage(59.999)==SYS_PI&&lab_system_stage(60)==SYS_DAC);
    assert(lab_system_stage(109.999)==SYS_DAC&&lab_system_stage(110)==SYS_CRT);
    LabSnapshot s={.phase=LAB_PHASE_SYSTEM,.move_to=28,.move_from=12};
    memset(s.final_board,' ',sizeof(s.final_board));s.final_board[28]='P';
    Camera3D previous=system_scene_camera(&s,1600,1200,0,0,1);
    Camera3D prior_end=full_board_end_camera(1600,1030,0,0,1,&s);
    assert(Vector3Distance(previous.position,prior_end.position)<.001f);
    assert(Vector3Distance(previous.target,prior_end.target)<.001f);
    for(int tick=0;tick<=122000;tick++){
        s.phase_time=tick*.001;Camera3D c=system_scene_camera(&s,1600,1200,0,0,1);
        camera_valid(c);
        /* A millisecond may cover fast travel, but never a cut between poses. */
        assert(Vector3Distance(c.position,previous.position)<4);
        assert(Vector3Distance(c.target,previous.target)<2);
        previous=c;
    }
    for(int square=0;square<64;square++){
        s.move_to=square;
        for(int tick=0;tick<=244;tick++){
            s.phase_time=tick*.5;
            camera_valid(system_scene_camera(&s,1600,1200,0,0,1));
        }
    }
    /* Conservative assembly box includes the complete CRT case, under-board
     * cable slack and full RFID array. The overview must leave HUD margins. */
    s.phase_time=4;Camera3D overview=system_scene_camera(&s,1600,1200,0,0,1);
    for(int corner=0;corner<8;corner++){
        Vector3 p={corner&1?1680:-220,corner&2?470:-300,corner&4?425:-60};
        Vector2 q=GetWorldToScreenEx(p,overview,1600,1200);
        assert(q.x>=48&&q.x<=1552&&q.y>=200&&q.y<=1040);
    }
    const LabSystemNode *n=&lab_system_nodes[SYS_CRT];
    CrtScreen glass=crt_model_screen((Vector3){n->x,n->y,n->z},1,0);
    assert(fabsf(glass.width/glass.height-4.f/3)<.00001f);
    s.phase_time=120.5;Camera3D portal=system_scene_camera(&s,1600,1200,0,0,1);
    const Vector2 expected[4]={{0,0},{1600,0},{1600,1200},{0,1200}};
    for(int i=0;i<4;i++){
        Vector2 actual=GetWorldToScreenEx(glass.corners[i],portal,1600,1200);
        assert(Vector2Distance(actual,expected[i])<.01f);
    }
    s.phase_time=122;
    Camera3D hold=system_scene_camera(&s,1600,1200,0,0,1);
    assert(Vector3Distance(hold.position,portal.position)<.001f);
    for(int stage=0;stage<SYS_COUNT;stage++){
        s.phase_time=(lab_system_stage_begin(stage)+lab_system_stage_end(stage))*.5;
        uint8_t bytes[LAB_DEMO_FRAME_BYTES];lab_demo_frame(&s,stage,bytes);
        for(unsigned i=0;i<LAB_DEMO_FRAME_BYTES*2;i++)assert(lab_system_packet_byte(&s,i)==bytes[i%LAB_DEMO_FRAME_BYTES]);
    }
    for(int i=0;i<16;i++){
        Camera3D focus=system_scene_focus_camera(&s,SYS_COUNT+i,0,0,1);camera_valid(focus);
        Vector3 center=full_board_module_center(i);assert(fabsf(center.x-focus.target.x)<.01f&&fabsf(center.y-focus.target.y)<.01f);
        s.phase_time=5;center.z=24;
        Camera3D overview=system_scene_camera(&s,1600,1200,0,0,1);
        Vector2 screen=GetWorldToScreenEx(center,overview,1600,1200);
        assert(system_scene_pick(&s,1600,1200,0,0,1,screen)==SYS_COUNT+i);
    }
    s.phase_time=24.25;
    Camera3D sensor=system_scene_camera(&s,1600,1200,0,0,1);
    const LabSystemNode*sn=&lab_system_nodes[SYS_SENSOR];
    Vector2 outside=GetWorldToScreenEx((Vector3){sn->x+54,sn->y,sn->z},sensor,1600,1200);
    assert(system_scene_pick(&s,1600,1200,0,0,1,outside)!=SYS_SENSOR);
    Vector2 inside=GetWorldToScreenEx((Vector3){sn->x+45,sn->y,sn->z},sensor,1600,1200);
    assert(system_scene_pick(&s,1600,1200,0,0,1,inside)==SYS_SENSOR);
    for(int tick=0;tick<8000;tick++)assert(lab_system_layer(tick*.001)==0);
    puts("System scene: 122,001 continuous camera samples; panned/orbited retarget and interrupted-return continuity; 64 destinations; 16 focus targets; 40 aligned GPIO contacts; 4:3 CRT framing; COBS/CRC board roundtrip; no repeated RFID tour; 2-second copper-layer dwells PASS");
    return 0;
}

#include "../pcb.h"
#include <assert.h>
#include <stdio.h>

static Vector2 screen_point(PcbView *v,Rectangle area,Vector3 p){
    Vector2 s=GetWorldToScreenEx(p,pcb_camera(v,area.width/area.height),(int)area.width,(int)area.height);
    return(Vector2){s.x+area.x,s.y+area.y};
}
int main(void){
    PcbBoard board={0};board.layer_count=board.copper_count=2;board.thickness=1.6f;
    board.layers[0]=(PcbLayer){.raw_id=1,.z=.8f,.copper=true};
    board.layers[1]=(PcbLayer){.raw_id=32,.z=-.8f,.copper=true};
    PcbPrimitive items[]={
        {.kind=PCB_SEGMENT,.layer=1,.net=11,.x=-10,.y=7,.x2=10,.y2=7,.width=.5f},
        {.kind=PCB_SEGMENT,.layer=32,.net=22,.x=-10,.y=-7,.x2=10,.y2=-7,.width=.5f}
    };
    board.items=items;board.count=2;
    PcbView view={.visible=3,.tracks=true,.pads=true,.span=80,.yaw=-25,.tilt=50,.separation=8};
    Rectangle area={244,145,934,680};
    for(int l=0;l<2;l++){
        Vector3 p={0,l==0?7:-7,pcb_layer_z(&board,&view,l)};
        Vector2 screen=screen_point(&view,area,p);
        int actual=pcb_pick_screen(&board,&view,area,screen,2);
        assert(actual==(l==0?11:22));
    }
    // Hidden copper must not be selectable, including when its projected point remains in view.
    view.visible=1;
    Vector2 lower=screen_point(&view,area,(Vector3){0,-7,pcb_layer_z(&board,&view,1)});
    assert(pcb_pick_screen(&board,&view,area,lower,2)==-1);
    view.tilt=0;view.yaw=0;view.separation=0;
    Vector2 upper=screen_point(&view,area,(Vector3){0,7,.8f});
    assert(pcb_pick_screen(&board,&view,area,upper,2)==11);
    puts("PCB picking: flat, orbited, exploded, and hidden-layer checks passed.");
    return 0;
}

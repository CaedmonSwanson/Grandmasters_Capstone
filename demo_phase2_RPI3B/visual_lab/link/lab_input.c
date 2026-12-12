/* Compiled WITHOUT lab_input_redirect.h: this file is the only renderer-side
 * code that talks to raylib's real input functions. */
#include "lab_input.h"
#include "link.h"
#include "../display.h"
#include <math.h>
#include <string.h>

/* Every key the presentation and the PCB/schematic explorers read. Only these
 * cross the link; add a key here when a new mode starts using it. */
static const int tracked[]={KEY_SPACE,KEY_TAB,KEY_ENTER,KEY_R,KEY_E,KEY_C,KEY_F,KEY_X,KEY_P,KEY_S,KEY_D,KEY_G,
    KEY_ZERO,KEY_ONE,KEY_TWO,KEY_THREE,KEY_FOUR,KEY_FIVE,KEY_SIX,KEY_SEVEN,KEY_EIGHT,KEY_NINE,
    KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_LEFT_BRACKET,KEY_RIGHT_BRACKET,KEY_MINUS,KEY_EQUAL,
    KEY_LEFT_SHIFT,KEY_RIGHT_SHIFT,KEY_HOME,KEY_END,KEY_PAGE_UP,KEY_PAGE_DOWN,
    KEY_W,KEY_A,KEY_Q,KEY_B,KEY_KP_ADD,KEY_KP_SUBTRACT}; /* the tree's free camera (tree_explore.inc) */
enum { KEYS=sizeof(tracked)/sizeof(tracked[0]) };
static int key_index(int key){for(int i=0;i<KEYS;i++)if(tracked[i]==key)return i;return -1;}

static struct {
    int role,width,height;
    bool shared,here,cursor_locked;
    /* Effective input for this display this frame. */
    Vector2 position,delta;float wheel;
    unsigned down,pressed,released;
    bool key_down[KEYS],key_pressed[KEYS];
    /* Master: the single pointer, in whichever display's logical pixels it is on. */
    Vector2 peer_position;
    unsigned remote_buttons;bool remote_keys[KEYS],peer_keys[KEYS];
    uint32_t pointer_seq;bool peer_told_away;
    /* Secondary: local device state already reported to the master. */
    unsigned sent_buttons;bool sent_keys[KEYS];
} in;

void lab_input_init(int role,int width,int height){
    memset(&in,0,sizeof(in));in.role=role;in.width=width;in.height=height;in.here=true;
    in.position=(Vector2){width*.5f,height*.5f};
}
bool lab_input_shared(void){return in.shared;}
bool lab_input_pointer_here(void){return !in.shared||in.here;}
static unsigned local_buttons(void){
    return (IsMouseButtonDown(MOUSE_BUTTON_LEFT)?1u:0)|(IsMouseButtonDown(MOUSE_BUTTON_RIGHT)?2u:0)|(IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)?4u:0);
}
static void set_shared(bool shared){
    if(shared==in.shared)return;
    in.shared=shared;
    /* A captured, hidden OS cursor yields unbounded relative motion, which is
     * what lets the pointer be pushed past a screen edge onto the other CRT. */
    if(shared){DisableCursor();in.cursor_locked=true;}
    else if(in.cursor_locked){EnableCursor();in.cursor_locked=false;}
    in.here=in.role==LINK_ROLE_PRIMARY||!shared;
    in.position=(Vector2){in.width*.5f,in.height*.5f};in.down=in.pressed=in.released=0;
    memset(in.key_down,0,sizeof(in.key_down));memset(in.remote_keys,0,sizeof(in.remote_keys));in.remote_buttons=0;
    link_log("pointer mode: %s",shared?"shared across both displays":"native per display");
}
static void apply_buttons(unsigned now_down){
    in.pressed|=now_down&~in.down;in.released|=in.down&~now_down;in.down=now_down;
}
static void apply_key(int index,bool down){
    if(index<0)return;
    if(down&&!in.key_down[index])in.key_pressed[index]=true;
    in.key_down[index]=down;
}

/* Which side of the primary the secondary sits on decides the crossing edge. */
static bool crosses_to_peer(int layout,Vector2 p,int w,int h){
    return layout==LINK_LAYOUT_SECONDARY_LEFT?p.x<0:layout==LINK_LAYOUT_SECONDARY_RIGHT?p.x>=w:layout==LINK_LAYOUT_SECONDARY_ABOVE?p.y<0:p.y>=h;
}
static bool crosses_to_primary(int layout,Vector2 p,int w,int h){
    return layout==LINK_LAYOUT_SECONDARY_LEFT?p.x>=w:layout==LINK_LAYOUT_SECONDARY_RIGHT?p.x<0:layout==LINK_LAYOUT_SECONDARY_ABOVE?p.y>=h:p.y<0;
}
static Vector2 clamp_to(Vector2 p,int w,int h){
    return (Vector2){fminf(fmaxf(p.x,0),(float)w-1),fminf(fmaxf(p.y,0),(float)h-1)};
}
/* Enter the other display at the matching fraction along the shared edge. */
static Vector2 enter(int layout,bool to_peer,Vector2 from,int fw,int fh,int tw,int th){
    bool horizontal=layout==LINK_LAYOUT_SECONDARY_LEFT||layout==LINK_LAYOUT_SECONDARY_RIGHT;
    bool far_edge=(layout==LINK_LAYOUT_SECONDARY_LEFT||layout==LINK_LAYOUT_SECONDARY_ABOVE)==to_peer;
    if(horizontal)return (Vector2){far_edge?(float)tw-1:0,fminf(fmaxf(from.y/fh,0),1)*(th-1)};
    return (Vector2){fminf(fmaxf(from.x/fw,0),1)*(tw-1),far_edge?(float)th-1:0};
}

static void master_frame(void){
    LinkInfo info;link_master_info(&info);
    bool peer=info.phase==LINK_UP&&info.peer_ready&&(info.caps&LINK_CAP_SHARED_POINTER)&&info.peer_w>0&&info.peer_h>0;
    Vector2 motion=lab_display_delta();float wheel=GetMouseWheelMove();unsigned buttons=local_buttons();
    bool keys[KEYS];for(int i=0;i<KEYS;i++)keys[i]=IsKeyDown(tracked[i]);
    /* Devices plugged into the secondary feed the same pointer. */
    LinkInput remote[32];int count=link_master_take_input(remote,32);Vector2 remote_motion={0};
    for(int i=0;i<count;i++){
        remote_motion.x+=remote[i].dx;remote_motion.y+=remote[i].dy;wheel+=remote[i].wheel;in.remote_buttons=remote[i].buttons;
        for(int k=0;k<remote[i].key_count;k++){int index=key_index(remote[i].keys[k].key);if(index>=0)in.remote_keys[index]=remote[i].keys[k].down!=0;}
    }
    if(!peer){in.remote_buttons=0;memset(in.remote_keys,0,sizeof(in.remote_keys));}
    buttons|=in.remote_buttons;for(int i=0;i<KEYS;i++)keys[i]=keys[i]||in.remote_keys[i];
    /* Equal mouse travel covers the same fraction of either screen. */
    float to_peer=peer?(float)info.peer_h/in.height:1,to_here=peer?(float)in.height/info.peer_h:1;
    Vector2 before=in.position;bool was_here=in.here;
    if(in.here){
        Vector2 next={in.position.x+motion.x+remote_motion.x*to_here,in.position.y+motion.y+remote_motion.y*to_here};
        if(peer&&!buttons&&crosses_to_peer(info.layout,next,in.width,in.height)){
            in.here=false;in.peer_position=enter(info.layout,true,next,in.width,in.height,info.peer_w,info.peer_h);
            in.position=clamp_to(next,in.width,in.height);
        }else in.position=clamp_to(next,in.width,in.height);
    }else if(!peer){
        in.here=true; /* the other display went away: bring the pointer home */
    }else{
        Vector2 next={in.peer_position.x+motion.x*to_peer+remote_motion.x,in.peer_position.y+motion.y*to_peer+remote_motion.y};
        if(!buttons&&crosses_to_primary(info.layout,next,info.peer_w,info.peer_h)){
            in.here=true;in.position=enter(info.layout,false,next,info.peer_w,info.peer_h,in.width,in.height);before=in.position;
        }else in.peer_position=clamp_to(next,info.peer_w,info.peer_h);
    }
    if(in.here){
        in.delta=was_here?(Vector2){in.position.x-before.x,in.position.y-before.y}:(Vector2){0,0};in.wheel=wheel;
        apply_buttons(buttons);for(int i=0;i<KEYS;i++)apply_key(i,keys[i]);
        if(peer&&!in.peer_told_away){ /* release anything the other display still thinks is held */
            LinkPointer away={.seq=++in.pointer_seq,.focus=0};
            for(int i=0;i<KEYS&&away.key_count<LINK_MAX_KEYS;i++)if(in.peer_keys[i]){away.keys[away.key_count++]=(LinkKey){(uint16_t)tracked[i],0};in.peer_keys[i]=false;}
            link_master_send_pointer(&away);in.peer_told_away=true;
        }
    }else{
        in.delta=(Vector2){0,0};in.wheel=0;apply_buttons(0);for(int i=0;i<KEYS;i++)apply_key(i,false);
        LinkPointer pointer={.seq=++in.pointer_seq,.focus=1,.x=in.peer_position.x,.y=in.peer_position.y,.wheel=wheel,.buttons=(uint8_t)buttons};
        for(int i=0;i<KEYS&&pointer.key_count<LINK_MAX_KEYS;i++)if(keys[i]!=in.peer_keys[i]){pointer.keys[pointer.key_count++]=(LinkKey){(uint16_t)tracked[i],keys[i]};in.peer_keys[i]=keys[i];}
        link_master_send_pointer(&pointer);in.peer_told_away=false;
    }
    if(!peer){in.peer_told_away=true;memset(in.peer_keys,0,sizeof(in.peer_keys));}
}
static void secondary_frame(void){
    LinkInfo info;link_secondary_info(&info);
    /* Report this device's own mouse and keyboard; the master decides where they act. */
    Vector2 motion=lab_display_delta();float wheel=GetMouseWheelMove();unsigned buttons=local_buttons();
    LinkInput report={.dx=motion.x,.dy=motion.y,.wheel=wheel,.buttons=(uint8_t)buttons};
    for(int i=0;i<KEYS&&report.key_count<LINK_MAX_KEYS;i++){
        bool down=IsKeyDown(tracked[i]);
        if(down!=in.sent_keys[i]){report.keys[report.key_count++]=(LinkKey){(uint16_t)tracked[i],down};in.sent_keys[i]=down;}
    }
    if(motion.x||motion.y||wheel||report.key_count||buttons!=in.sent_buttons){link_secondary_input(&report);in.sent_buttons=buttons;}
    Vector2 before=in.position;bool was_here=in.here;in.wheel=0;
    LinkPointer pointers[32];int count=link_secondary_take_pointer(pointers,32);
    for(int i=0;i<count;i++){
        in.here=pointers[i].focus!=0;
        if(in.here){in.position=(Vector2){pointers[i].x,pointers[i].y};in.wheel+=pointers[i].wheel;apply_buttons(pointers[i].buttons);}
        else apply_buttons(0);
        for(int k=0;k<pointers[i].key_count;k++)apply_key(key_index(pointers[i].keys[k].key),pointers[i].keys[k].down!=0);
    }
    if(info.phase!=LINK_UP){in.here=false;apply_buttons(0);for(int i=0;i<KEYS;i++)apply_key(i,false);memset(in.sent_keys,0,sizeof(in.sent_keys));in.sent_buttons=0;}
    in.delta=in.here&&was_here?(Vector2){in.position.x-before.x,in.position.y-before.y}:(Vector2){0,0};
}
void lab_input_begin_frame(void){
    in.pressed=in.released=0;memset(in.key_pressed,0,sizeof(in.key_pressed));
    LinkInfo info;
    if(in.role==LINK_ROLE_PRIMARY)link_master_info(&info);else link_secondary_info(&info);
    /* The master's configuration decides the mode; the secondary follows it
     * and falls back to its own devices whenever the link is down. */
    set_shared(info.pointer_mode==LINK_POINTER_SHARED&&(in.role==LINK_ROLE_PRIMARY||info.phase==LINK_UP));
    if(!in.shared)return;
    if(in.role==LINK_ROLE_PRIMARY)master_frame();else secondary_frame();
}
/* An overlay tool (the CURVES window) has the mouse: the presentation sees none. */
static bool blocked;
void lab_input_block_mouse(bool block){blocked=block;}
Vector2 lab_input_mouse(void){
    if(blocked)return (Vector2){-100000,-100000};
    if(!in.shared)return lab_display_mouse();
    return in.here?in.position:(Vector2){-10000,-10000};
}
Vector2 lab_input_delta(void){if(blocked)return (Vector2){0,0};return in.shared?in.delta:lab_display_delta();}
float lab_input_wheel(void){if(blocked)return 0;return in.shared?in.wheel:GetMouseWheelMove();}
static unsigned bit(int button){return button==MOUSE_BUTTON_LEFT?1u:button==MOUSE_BUTTON_RIGHT?2u:button==MOUSE_BUTTON_MIDDLE?4u:0;}
bool lab_input_button_pressed(int button){if(blocked)return false;return in.shared?(in.pressed&bit(button))!=0:IsMouseButtonPressed(button);}
bool lab_input_button_down(int button){if(blocked)return false;return in.shared?(in.down&bit(button))!=0:IsMouseButtonDown(button);}
bool lab_input_button_released(int button){if(blocked)return false;return in.shared?(in.released&bit(button))!=0:IsMouseButtonReleased(button);}
static bool keys_blocked;
void lab_input_block_keys(bool block){keys_blocked=block;}
/* Keys the link does not carry (Esc among them) are always this display's own keyboard. */
bool lab_input_key_pressed(int key){
    if(keys_blocked)return false;
    int index=key_index(key);
    if(!in.shared||index<0)return IsKeyPressed(key);
    return in.key_pressed[index];
}
bool lab_input_key_down(int key){
    if(keys_blocked)return false;
    int index=key_index(key);
    if(!in.shared||index<0)return IsKeyDown(key);
    return in.key_down[index];
}
void lab_input_draw_cursor(void){
    if(!in.shared||!in.here)return;
    float s=in.height/768.f,x=in.position.x,y=in.position.y;
    /* Classic arrow, dark outline first so it reads on both light and dark scenes. */
    const Vector2 shape[7]={{0,0},{0,17},{4,13},{7,20},{10,19},{7,12},{12,12}};
    Vector2 p[7];for(int i=0;i<7;i++)p[i]=(Vector2){x+shape[i].x*s,y+shape[i].y*s};
    Color fill={236,250,240,255},edge={2,10,6,255};
    DrawTriangle(p[0],p[1],p[2],fill);DrawTriangle(p[0],p[2],p[6],fill);DrawTriangle(p[2],p[5],p[6],fill);
    DrawTriangle(p[2],p[3],p[4],fill);DrawTriangle(p[2],p[4],p[5],fill);
    for(int i=0;i<7;i++)DrawLineEx(p[i],p[(i+1)%7],fmaxf(1.5f,1.5f*s),edge);
}

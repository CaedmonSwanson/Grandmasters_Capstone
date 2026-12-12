/* Embedded inspection uses the same native copper, net picking and schematic
 * renderer as make pcb. It owns no window and does not control show playback. */
#include "secondary_pcb.h"
#include "../pcb/pcb.h"
#include "../schematic/schematic.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>
#ifdef __linux__
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

static const Color bg={3,11,8,255},panel={9,24,16,255},edge={30,64,44,255};
static const Color ink={217,237,222,255},muted={113,155,128,255},mint={119,239,166,255},amber={244,195,112,255};
static Font body,mono;
static PcbEntry entries[PCB_MAX_BOARDS];
static PcbBoard board;
static PcbView view;
static RenderTexture2D target;
static int count,current=-1,selected_component=-1,solo_layer;
static bool schematic,dragging,drag_moved,ready;
static Vector2 pointer,drag_start;
static Rectangle area;
static char error[160];
static float test_orbit; /* measurement: degrees of yaw added every frame */
static struct { bool valid; int board,w,h; bool missing; PcbView view; } drawn; /* what the 3D target holds */

static Rectangle viewport(int width,int height){return(Rectangle){226,151,width-244,height-249};}
static Rectangle project_rect(int index){return(Rectangle){12,119+index*32,198,29};}
static Rectangle layer_rect(int rank){return(Rectangle){16,329+rank*32,190,28};}
static Rectangle tab_rect(int width,bool sch){return(Rectangle){width-(sch?163:264),77,sch?145:93,29};}
static Rectangle tool_rect(int width,int id){return(Rectangle){width-563+id*109,115,101,28};}
static Rectangle toggle_rect(int id){return(Rectangle){18,522+id*27,188,25};}
static bool hit(Rectangle r,bool click){return click&&CheckCollisionPointRec(pointer,r);}
static void text(Font font,const char*s,float x,float y,float size,Color color){DrawTextEx(font,s,(Vector2){x,y},size,.2f,color);}
static void clip(Font font,const char*s,float x,float y,float size,float width,Color color){
    char out[512];snprintf(out,sizeof(out),"%s",s);size_t n=strlen(out),original=n;
    while(n&&MeasureTextEx(font,out,size,.2f).x>width)out[--n]=0;
    if(n<original&&n>3){out[n-3]='.';out[n-2]='.';out[n-1]='.';}
    text(font,out,x,y,size,color);
}
static void button(Rectangle r,const char*name,bool active,bool enabled){
    bool over=enabled&&CheckCollisionPointRec(pointer,r);
    DrawRectangleRec(r,active?(Color){23,58,37,255}:over?(Color){17,40,27,255}:panel);
    DrawRectangleLinesEx(r,1,active?mint:edge);
    Vector2 size=MeasureTextEx(mono,name,15,.2f);
    text(mono,name,r.x+(r.width-size.x)*.5f,r.y+(r.height-15)*.5f-1,15,enabled?(active?mint:ink):muted);
}
static void fit(void){pcb_view_fit(&view,&board,area);}
static uint32_t all_layers(void){return (1u<<board.copper_count)-1;}
static void choose_layer(int layer){
    solo_layer=layer;view.visible=layer?1u<<(layer-1):all_layers();
    view.selected_net=-1;selected_component=-1;
}
static void reset(void){
    pcb_view_reset(&view,&board);view.substrate=false;view.grid=false;choose_layer(0);fit();
    dragging=drag_moved=false;
}
/* secondary.pcb_preload (original 0; same pixels): opening the explorer read
 * and tessellated its board in that frame, ~320 ms on the Pi 3B+ for the RF
 * board (about a second for the chessboard). With this knob a low-priority
 * thread reads every board and builds its meshes
 * (pcb_load + pcb_prepare: no OpenGL), the RF board first; opening one then only
 * uploads its meshes (pcb_upload_prepared): the same meshes pcb_upload makes.
 * A board left for another goes back with its GPU copy freed and its vertices
 * kept (about 60 MB of memory for all five boards; one board on the GPU at a
 * time, as before). A board not ready yet loads as before. The thread starts
 * the first time the light tree view is shown (secondary_main.c), or when the
 * explorer is first opened: started with the program it slowed a heavy first
 * view (the RF view: more missed refreshes in its first seconds, even with the
 * thread at SCHED_IDLE: memory, not cores). */
enum { STORE_PENDING, STORE_READY, STORE_FAILED, STORE_TAKEN };
static PcbBoard stored[PCB_MAX_BOARDS];
static atomic_int store_state[PCB_MAX_BOARDS];
static atomic_bool stop_preload;
static atomic_int preparing=-1; /* the board the thread is reading now */
static pthread_t preloader;
static bool preloading,from_store; /* from_store: board came from stored[current] */
static void *preload(void *unused){
    (void)unused;
#ifdef __linux__
    /* Only on a core nothing else wants (SCHED_IDLE), so a program started in a
     * busy view (the RF view's helpers) is not slowed; nice 10 if refused. */
    struct sched_param idle={0};
    if(pthread_setschedparam(pthread_self(),SCHED_IDLE,&idle)!=0)setpriority(PRIO_PROCESS,(id_t)syscall(SYS_gettid),10);
#endif
    for(int pass=0;pass<2;pass++)for(int i=0;i<count;i++){
        if((strcmp(entries[i].id,"rfid")==0)!=(pass==0))continue;
        if(atomic_load(&stop_preload))break;
        atomic_store(&preparing,i);
        PcbBoard b;
        if(pcb_load(&b,&entries[i])){pcb_prepare(&b);stored[i]=b;atomic_store(&store_state[i],STORE_READY);}
        else{pcb_unload(&b);atomic_store(&store_state[i],STORE_FAILED);}
    }
    atomic_store(&preparing,-1);
    return NULL;
}
/* The GPU copy of a board's meshes, freed as raylib's UnloadMesh frees it, the
 * vertices kept (the vertex buffers 0..6; 7 and 8 exist only for skinning). */
static void release_gpu(PcbBoard *b){
    for(int l=0;l<b->layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(b->layers[l].uploaded[g]){
        Mesh *m=&b->layers[l].mesh[g];rlUnloadVertexArray(m->vaoId);
        if(m->vboId){for(int k=0;k<7;k++)rlUnloadVertexBuffer(m->vboId[k]);free(m->vboId);m->vboId=NULL;}
        m->vaoId=0;b->layers[l].uploaded[g]=false;
    }
}
static void release_board(void){
    if(from_store&&current>=0&&current<count){
        release_gpu(&board);stored[current]=board;atomic_store(&store_state[current],STORE_READY);memset(&board,0,sizeof(board));
    }else pcb_unload(&board);
    from_store=false;
}
static bool take_board(int index){
    if(!preloading)return false;
    /* Being read right now (the explorer opened just after start-up): the rest
     * of that read is shorter than a read of its own. */
    for(int waited=0;waited<3000&&atomic_load(&preparing)==index&&atomic_load(&store_state[index])==STORE_PENDING;waited++){
        struct timespec ms={0,1000000};nanosleep(&ms,NULL);
    }
    if(atomic_load(&store_state[index])!=STORE_READY)return false;
    board=stored[index];memset(&stored[index],0,sizeof(stored[index]));atomic_store(&store_state[index],STORE_TAKEN);
    pcb_upload_prepared(&board);from_store=true;return true;
}
void secondary_pcb_preload_start(void){
    if(!ready||preloading||lab_quality("secondary.pcb_preload",0)<=.5f)return;
    for(int i=0;i<PCB_MAX_BOARDS;i++)atomic_store(&store_state[i],STORE_PENDING);
    atomic_store(&stop_preload,false);from_store=false;
    int first=0;for(int i=0;i<count;i++)if(!strcmp(entries[i].id,"rfid")){first=i;break;}
    atomic_store(&preparing,first); /* the thread's first board, so an open right now waits for it */
    preloading=pthread_create(&preloader,NULL,preload,NULL)==0;
    if(!preloading)atomic_store(&preparing,-1);
}
static bool select_board(int index){
    if(index<0||index>=count)return false;
    secondary_pcb_preload_start();
    release_board();drawn.valid=false;
    if(!take_board(index)){
        if(!pcb_load(&board,&entries[index])){snprintf(error,sizeof(error),"Unable to load the native PCB geometry.");current=-1;return false;}
        pcb_upload(&board);
    }
    current=index;error[0]=0;reset();
    if(schematic)sch_open(board.id);
    return true;
}
bool secondary_pcb_init(Font body_font,Font mono_font){
    body=body_font;mono=mono_font;area=viewport(1024,768);
    count=pcb_catalog("visual_lab/assets/boards",entries,PCB_MAX_BOARDS);
    ready=count>0;if(!ready)snprintf(error,sizeof(error),"No PCB assets. Run make pcb_assets.");
    return ready;
}
bool secondary_pcb_open(const char *board_id){
    if(!ready)return false;
    int index=current>=0?current:0;
    if(board_id&&*board_id)for(int i=0;i<count;i++)if(!strcmp(entries[i].id,board_id)){index=i;break;}
    schematic=false;
    if(current!=index||!board.valid)return select_board(index);
    reset();return true;
}
static bool missing_layer(void){return solo_layer>board.copper_count;}
static void outline_only(void){
    Color c={30,57,41,255};
    for(int i=0;i<board.outline_count;i++){
        Vector2 a=board.outline[i],b=board.outline[(i+1)%board.outline_count];
        DrawLine3D((Vector3){a.x,a.y,0},(Vector3){b.x,b.y,0},c);
    }
}
/* secondary.pcb_cache (original 0): the 3D view is redrawn only when something
 * it shows has changed: the board, the camera, a visibility switch, the
 * selected net. Nothing in it moves by itself (pcb/render.c reads no clock), so
 * an unchanged view would draw the very same pixels again. While the user
 * orbits it is redrawn every frame. */
static void prepare_target(void){
    int w=(int)area.width,h=(int)area.height;
    if(w<1||h<1)return;
    if(!target.id||target.texture.width!=w||target.texture.height!=h){
        if(target.id)UnloadRenderTexture(target);
        target=LoadRenderTexture(w,h);SetTextureFilter(target.texture,TEXTURE_FILTER_BILINEAR);drawn.valid=false;
    }
    if(lab_quality("secondary.pcb_cache",0)>.5f&&drawn.valid&&drawn.board==current&&drawn.w==w&&drawn.h==h&&
       drawn.missing==missing_layer()&&pcb_view_same(&drawn.view,&view))return;
    drawn.valid=true;drawn.board=current;drawn.w=w;drawn.h=h;drawn.missing=missing_layer();drawn.view=view;
    BeginTextureMode(target);ClearBackground(bg);BeginMode3D(pcb_camera(&view,area.width/area.height));
    if(missing_layer())outline_only();
    else{pcb_scene(&board,&view,mono);pcb_labels(&board,&view,mono);pcb_highlight(&board,&view);}
    EndMode3D();EndTextureMode();
}
void secondary_pcb_update(int width,int height,Vector2 mouse,Vector2 delta,bool click){
    pointer=mouse;Rectangle next=viewport(width,height);
    bool resized=next.width!=area.width||next.height!=area.height;area=next;
    if(!ready)return;
    for(int i=0;i<count;i++)if(hit(project_rect(i),click)&&i!=current)select_board(i);
    if(!board.valid)return;
    if(resized)fit();
    if(hit(tab_rect(width,false),click))schematic=false;
    if(hit(tab_rect(width,true),click)){schematic=true;sch_open(board.id);}
    if(IsKeyPressed(KEY_TAB)){schematic=!schematic;if(schematic)sch_open(board.id);}
    if(schematic){sch_input(area);sch_prepare(area,mono);return;}
    for(int layer=0;layer<=4;layer++)if(hit(layer_rect(layer),click))choose_layer(layer);
    for(int layer=1;layer<=4;layer++)if(IsKeyPressed(KEY_ONE+layer-1))choose_layer(layer);
    if(IsKeyPressed(KEY_E)||IsKeyPressed(KEY_ZERO))choose_layer(0);
    if(IsKeyPressed(KEY_R))reset();
    if(IsKeyPressed(KEY_F)||hit(tool_rect(width,3),click))fit();
    if(hit(tool_rect(width,0),click)){view.yaw=view.tilt=0;fit();}
    if(hit(tool_rect(width,1),click)){view.yaw=-25;view.tilt=50;fit();}
    if(IsKeyPressed(KEY_X)||hit(tool_rect(width,2),click)){
        view.separation=view.separation>.01f?0:8;
        if(view.separation>0){view.yaw=-25;view.tilt=50;}fit();
    }
    if(hit(tool_rect(width,4),click)){view.selected_net=-1;selected_component=-1;}
    if(IsKeyPressed(KEY_P)||hit(toggle_rect(0),click))view.pours=!view.pours;
    if(hit(toggle_rect(1),click))view.pads=!view.pads;
    if(IsKeyPressed(KEY_S)||hit(toggle_rect(2),click))view.labels=!view.labels;
    if(IsKeyPressed(KEY_D)||hit(toggle_rect(3),click))view.holes=!view.holes;
    if(IsKeyPressed(KEY_G))view.grid=!view.grid;
    bool in_view=CheckCollisionPointRec(pointer,area);
    bool shift=IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT);
    if(in_view&&click){dragging=true;drag_moved=false;drag_start=pointer;}
    if(dragging&&IsMouseButtonDown(MOUSE_BUTTON_LEFT)){
        if(Vector2Distance(pointer,drag_start)>3)drag_moved=true;
        if(drag_moved){
            if(shift)pcb_view_pan(&view,area,delta);else pcb_view_orbit(&view,delta);
            view.orbiting=true;
        }
    }
    if(dragging&&IsMouseButtonReleased(MOUSE_BUTTON_LEFT)){
        if(!drag_moved&&in_view&&!missing_layer()){
            view.selected_net=pcb_pick_screen(&board,&view,area,pointer,5);
            Vector2 p=pcb_pointer(&view,area,pointer);selected_component=pcb_pick_component(&board,p,view.span/area.height*15);
        }
        dragging=drag_moved=false;view.orbiting=false;
    }
    if(test_orbit){view.yaw+=test_orbit;view.orbiting=true;}
    if(in_view){
        float wheel=GetMouseWheelMove();
        if(wheel)pcb_view_zoom(&view,area,pointer,wheel);
    }
    prepare_target();
}
static void toggle(int id,const char*name,bool on){
    Rectangle r=toggle_rect(id);
    DrawRectangle((int)r.x,(int)r.y+4,14,14,on?(Color){31,84,49,255}:bg);
    DrawRectangleLines((int)r.x,(int)r.y+4,14,14,on?mint:edge);
    if(on){DrawLineEx((Vector2){r.x+3,r.y+11},(Vector2){r.x+6,r.y+14},1.5f,mint);DrawLineEx((Vector2){r.x+6,r.y+14},(Vector2){r.x+11,r.y+7},1.5f,mint);}
    text(body,name,r.x+24,r.y+1,16,on?ink:muted);
}
void secondary_pcb_draw(int width,int height){
    DrawRectangle(0,64,width,height-64,bg);
    DrawRectangle(0,64,216,height-64,panel);DrawLine(216,64,216,height,edge);
    text(mono,"NATIVE DESIGN",18,78,17,mint);text(mono,"PROJECTS",18,101,13,muted);
    for(int i=0;i<count;i++){
        Rectangle r=project_rect(i);bool selected=i==current,over=CheckCollisionPointRec(pointer,r);
        if(selected||over)DrawRectangleRec(r,selected?(Color){23,54,36,255}:(Color){17,36,26,255});
        DrawCircle((int)r.x+10,(int)r.y+14,2.5f,selected?mint:muted);
        clip(body,entries[i].name,r.x+23,r.y+5,16,r.width-30,selected?mint:ink);
    }
    if(!ready||!board.valid){text(body,error,240,170,20,amber);return;}
    DrawLine(18,298,198,298,edge);text(mono,"COPPER LAYERS",18,309,14,muted);
    for(int layer=0;layer<=4;layer++){
        Rectangle r=layer_rect(layer);bool exists=layer<=board.copper_count;
        const char*name=layer?TextFormat("L%d  %s",layer,exists?(layer==1?"TOP":layer==board.copper_count?"BOTTOM":"INNER"):"NOT PRESENT"):"ALL   /   E";
        button(r,name,solo_layer==layer,!schematic);
        if(layer&&exists){int rank=0;for(int l=0;l<board.layer_count;l++)if(board.layers[l].copper&&++rank==layer){DrawRectangle((int)r.x+5,(int)r.y+8,3,12,board.layers[l].color);break;}}
    }
    text(mono,"VISIBILITY",18,503,14,muted);
    toggle(0,"Copper pours  P",view.pours);toggle(1,"Pads + vias",view.pads);
    toggle(2,"Silk + labels  S",view.labels);toggle(3,"Drill holes  D",view.holes);
    DrawLine(18,height-126,198,height-126,edge);
    text(body,TextFormat("%d components",board.component_count),18,height-113,16,ink);
    text(body,TextFormat("%d nets / %d layers",board.net_count,board.copper_count),18,height-88,16,muted);
    text(mono,TextFormat("%.1f x %.1f mm",board.x1-board.x0,board.y1-board.y0),18,height-61,14,mint);
    text(body,TextFormat("Stack %.3f mm",board.thickness),18,height-35,15,muted);
    clip(body,board.name,area.x,78,23,width-528,ink);
    text(mono,".PcbDoc / .SchDoc",area.x,108,12,muted);
    button(tab_rect(width,false),"PCB",!schematic,true);button(tab_rect(width,true),"SCHEMATIC",schematic,true);
    const char*tools[]={"TOP","3D","EXPLODE","FIT","CLEAR"};
    for(int i=0;i<5;i++)button(tool_rect(width,i),tools[i],i==0?fabsf(view.tilt)<.01f:i==1?fabsf(view.tilt)>.01f:i==2?view.separation>.01f:false,!schematic);
    if(schematic)sch_draw(area,mono);
    else{
        if(target.id)DrawTexturePro(target.texture,(Rectangle){0,0,target.texture.width,-target.texture.height},area,(Vector2){0,0},0,WHITE);
        DrawRectangleLinesEx(area,1,edge);
        if(missing_layer()){
            text(mono,TextFormat("L%d is not present",solo_layer),area.x+20,area.y+18,18,muted);
            text(body,TextFormat("This PCB contains %d copper layers.",board.copper_count),area.x+20,area.y+46,17,muted);
        }else{
            float mmpp=view.span/area.height,wanted=mmpp*90,scale=powf(10,floorf(log10f(fmaxf(wanted,.001f))));
            if(wanted/scale>=5)scale*=5;else if(wanted/scale>=2)scale*=2;
            float length=scale/mmpp,x=area.x+18,y=area.y+area.height-20;
            DrawRectangle((int)x-7,(int)y-26,(int)length+67,38,Fade(bg,.94f));
            DrawLineEx((Vector2){x,y},(Vector2){x+length,y},1.5f,muted);
            DrawLine((int)x,(int)y-4,(int)x,(int)y+4,muted);DrawLine((int)(x+length),(int)y-4,(int)(x+length),(int)y+4,muted);
            text(mono,TextFormat("%g mm",scale),x,y-22,13,muted);
            if(view.separation>.01f)text(mono,"EXPLODED / display gap 8mm",area.x+16,area.y+14,14,amber);
        }
    }
    float foot=height-84;DrawLine((int)area.x,(int)foot-7,width-18,(int)foot-7,edge);
    if(!schematic){
        const char*status=missing_layer()?"NO COPPER":solo_layer?TextFormat("LAYER %d",solo_layer):"ALL COPPER";
        text(mono,status,area.x,foot,15,mint);
        if(view.selected_net>=0)clip(mono,TextFormat("NET  %s",pcb_net_name(&board,view.selected_net)),area.x+145,foot,15,area.width-150,amber);
        else if(selected_component>=0){PcbComponent*c=&board.components[selected_component];clip(mono,TextFormat("%s / %s",c->designator,c->footprint),area.x+145,foot,15,area.width-150,amber);}
        else if(CheckCollisionPointRec(pointer,area)){Vector2 p=pcb_pointer(&view,area,pointer);text(mono,TextFormat("X %.2f   Y %.2f mm",p.x+board.origin_x,p.y+board.origin_y),area.x+145,foot,15,muted);}
        text(body,"Drag orbit / Shift-drag pan / Wheel zoom / Click copper for net",area.x,foot+28,16,muted);
        text(body,"E all / 1-4 layers / X explode / F fit / R reset / Tab schematic",area.x,foot+53,16,muted);
    }else{
        text(mono,"NATIVE SCHEMATIC VECTORS",area.x,foot,16,mint);
        text(body,"Drag pan / Wheel zoom / [ ] sheet / F fit / Tab PCB",area.x,foot+30,17,muted);
    }
}
bool secondary_pcb_schematic_shown(void){return schematic;}
void secondary_pcb_test(bool show_schematic,float orbit){
    test_orbit=orbit;
    if(show_schematic&&board.valid){schematic=true;sch_open(board.id);}
}
void secondary_pcb_close(void){
    if(target.id)UnloadRenderTexture(target);memset(&target,0,sizeof(target));drawn.valid=false;
    if(preloading){
        atomic_store(&stop_preload,true);pthread_join(preloader,NULL);preloading=false;
        for(int i=0;i<PCB_MAX_BOARDS;i++){if(atomic_load(&store_state[i])==STORE_READY)pcb_unload(&stored[i]);atomic_store(&store_state[i],STORE_PENDING);}
    }
    pcb_unload(&board);from_store=false;sch_close();ready=false;current=-1;count=0;dragging=drag_moved=false;
}

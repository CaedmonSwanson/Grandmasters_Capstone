/* Native PCB assembly tour. Wiring and packet framing are presentation
 * hypotheses, while copper/layers and the final board payload are real assets.
 *
 * The SYSTEM phase of the show: the chessboard's RFID array, the control board, the input board, the
 * power board, the Pi 5 with its VGA adapter and the CRT, joined by their cables, toured board by board
 * over 122 s (system_timeline.h). The talk shows the same scene in its SYSTEM slides with options of
 * its own (system_scene_talk, CONTRACT.md 5.16): the scene's panel, strip and labels left out where the
 * slide's overlay draws, labels at least 22 px, the adapter seated and every data link lit at any time,
 * a camera of the page's own; and it asks where a world point or a part lands on the canvas for its
 * call-outs, and whether the last picture showed anything that moves by itself (system_scene_still).
 * With no options set (the old show, the old play mode) the picture is exactly the show's. */
#include "system_scene.h"
#include "full_board.h"
#include "crt_model.h"
#include "camera_control.h"
#include "vga_signal.h"
#include "acquisition_model.h"
#include "static_geometry.h"
#include "postfx.h"
#include "../pcb/pcb.h"
#include "../quality.h"
#include "sensor_live.h" /* board3d lane: the live control board */
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define CABLE_POINTS LAB_ROUTE_SAMPLES
#define MAX_CABLES 32
static PcbBoard boards[4];
static PcbLayer boards_far[4][PCB_MAX_LAYERS]; /* the same copper with few triangles, for a board drawn small */
static PcbLayer boards_mid[4][PCB_MAX_LAYERS]; /* and at a middle detail (pcb.mid_px) */
static PcbLayer boards_trim[4][PCB_MAX_LAYERS]; /* far detail with fewer triangles (pcb.far_trim) */
static PcbLayer boards_merged[4][PCB_MAX_LAYERS]; /* and with pour corners merged on a 0.5 mm grid (pcb.overview_px) */
static bool boards_far_ready,boards_mid_ready,boards_trim_ready,boards_merged_ready;
static Material material;
static Model vga_socket_model;
static Vector3 *vga_socket_edges;static int vga_socket_edge_count;
static Font body,mono;
static bool ready;
static const Color mint={113,245,171,255},ink={218,240,224,255},muted={100,145,119,255},gold={255,192,96,255},cyan={100,223,238,255};
typedef enum { CABLE_FFC,CABLE_RJ45,CABLE_POWER,CABLE_USB,CABLE_VGA,CABLE_DC } CableKind;
/* The talk's options (system_scene_talk; all zero: the show's own picture) and what the last draw saw,
 * for system_scene_project and system_scene_part. */
static SystemTalk talk_options;
static Camera3D drawn_camera;static Rectangle drawn_area;static double drawn_time;static bool drawn;
/* The last draw showed something that moves by itself, whatever the show's clock does (system_scene_still):
 * the input board's copper and parts (its live layer), its tags or its KitProg3 lead (wall clock and the
 * board's own events), the adapter's LEDs or nets (the frame's VGA samples), the input board's panel. */
static bool drawn_moving;
typedef struct {Vector3 point[CABLE_POINTS],waypoint[LAB_ROUTE_WAYPOINTS],label_at;float length[CABLE_POINTS];int count,waypoint_count,from,to,lanes,chain;bool power,placed_label;CableKind kind;const char *label;} Cable;
static Cable cables[MAX_CABLES];static int cable_count;
/* World-space bounds for the view test: boards and DAC parts without the
 * adapter's seating lift, each cable with room for its connectors. */
static BoundingBox board_box[4],dac_box,cable_box[MAX_CABLES];
/* Each cable's fixed geometry, recorded at full opacity when the routes are
 * (re)built: body = ribbon faces and edges, or the round lead with its
 * ferrites; lanes = the 24 conductors, or the three stripes (not for the VGA
 * lead, whose stripes change colour); ends = both connectors. */
typedef struct { LabStatic body,lanes,ends; } CableBaked;
static CableBaked cable_baked[MAX_CABLES];
static LabStatic splice_baked;
static bool cables_baked,cables_changed;
static int cables_recorded; /* cables whose sets exist; all of them before any is used */
/* Settings are read once a frame in system_scene_draw, never per object. */
static struct { bool barrel_split,static_boards,static_cables,static_parts,flat,far_trim,no_depth,link_uart,chained_ffc,ffc_pinout,crt_sizes; float lod_px,mid_px,ghost_cell,overview_px,barrel_lines_px,glass_mips_px,overview_fade; int skip; } tune;
/* system.link_uart (original 0; deck_hw.md 2.7): the link between the chessboard control board and the
 * input board is a UART at 115200 baud on the RJ45 (control_board_fw/source/cb_link.h,
 * chessboard_play/docs/packet.md), which the show first called SPI. system_timeline.h and the cable
 * hold the true words; the show's first words stay here for the original preset. */
static const char *link_words(const char *uart,const char *spi){return tune.link_uart?uart:spi;}
static Vector3 socket_low,socket_high;
typedef struct {int net;PcbLayer layers[PCB_MAX_LAYERS];} NetMesh;
static NetMesh *dac_net_meshes;static int dac_net_count;
static int cable_hero=-1;
static bool cables_chained; /* the system.chained_ffc the routes were built with */
static bool cables_pinout;  /* the system.ffc_pinout the lanes were recorded with */
static char ffc_board[64];  /* this frame's position (the snapshot's final_board): which squares hold a tag */
static bool ffc_board_set;
/* system.ffc_pinout (original 0): the ribbon's 24 lanes in the colours of their signals, pin 1 first, as
 * the team's Connector Pinout.xlsx (2026-12-06) gives them for the 24-pin FFC (Molex 502244-2430 on the
 * RFID boards' J600/J601, the same nets on the RFID schematic's Connector IO sheet), and the lanes lit as
 * the scan uses them, from the same model and pace as the SCAN scene (full_board_chain_reads): S0/S1
 * written over I2C lights SDA and SCL; the field commands and the WUPA exchange go over SPI and light
 * SCLK, MOSI, MISO and the addressed board's chip select. IRQ stays dark: the firmware polls the reader
 * (CHAIN_IRQ_ENABLE 0 in its app_config.h). Before, the first six lanes were gold and the rest mint, and
 * a marker ran along the ribbon. */
enum { FFC_GND,FFC_5V,FFC_3V3,FFC_12V,FFC_SDA,FFC_SCL,FFC_IRQ,FFC_CS,FFC_MISO,FFC_SCLK,FFC_MOSI };
static const unsigned char ffc_pin[24]={FFC_GND,FFC_5V,FFC_5V,FFC_5V,FFC_GND,FFC_3V3,FFC_3V3,FFC_GND,FFC_SDA,FFC_SCL,FFC_GND,FFC_IRQ,
    FFC_CS,FFC_CS,FFC_CS,FFC_CS,FFC_GND,FFC_MISO,FFC_GND,FFC_SCLK,FFC_GND,FFC_MOSI,FFC_GND,FFC_12V};
static Color ffc_pin_colour(int pin){
    switch(ffc_pin[pin]){
    case FFC_GND:return(Color){110,150,255,255};                                 /* ground: the blue of sensor_live.c's GND */
    case FFC_5V:case FFC_3V3:case FFC_12V:return(Color){255,207,104,255};        /* the rails: the scene's gold */
    case FFC_SDA:case FFC_SCL:return(Color){80,215,255,255};                     /* I2C: cyan */
    case FFC_IRQ:return(Color){190,140,255,255};
    case FFC_CS:return(Color){113,248,174,255};                                  /* the chip selects: mint */
    default:return(Color){255,165,55,255};                                       /* SPI: amber */
    }
}
static int focus_selection=-1;
static float focus_blend;
typedef enum { FOCUS_AUTOMATIC,FOCUS_ENTER,FOCUS_RETURN,FOCUS_HOLD } FocusMode;
static FocusMode focus_mode;
static Camera3D focus_origin,focus_last_base;
static float focus_return_scale=1;
static bool focus_origin_pending,focus_last_valid,focus_was_paused;
void system_scene_focus_from(Camera3D current){
    focus_origin=focus_last_base=current;focus_last_valid=true;
    focus_mode=FOCUS_ENTER;focus_origin_pending=true;focus_was_paused=true;
}
void system_scene_set_focus(int selection,float blend){
    if(selection<0||selection>=SYS_COUNT+16){
        focus_selection=-1;focus_blend=0;focus_mode=FOCUS_AUTOMATIC;
        focus_origin_pending=false;focus_last_valid=false;return;
    }
    if(selection!=focus_selection&&!focus_origin_pending){focus_mode=FOCUS_AUTOMATIC;focus_last_valid=false;}
    focus_selection=selection;focus_blend=fmaxf(0,fminf(1,blend));focus_origin_pending=false;
}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
/* system.real_layout (original 0; the user, 2026-12-07): the boards where they stand on the built table, seen
 * from above with White at the bottom (-Y) and the a-file on the left (-X), as full_board.c lays the squares.
 * The control board is centred beyond Black's side, its four ribbon ports (J200) towards the h-file; the power
 * board is to its left, clear of the squares; down the left side towards White stand the Pi 5 and the Pi 3B+;
 * the input board is level with White's side, left of the a-file, its digits and buttons towards White. The
 * CRTs stand behind Black's side: the main one behind the power board, the second one further left. The Pi 3B+,
 * its adapter and the second CRT are drawn in this layout only. Read once a frame (system_scene_draw); the
 * fixed geometry is recorded again when it changes (relayout). The original: system_timeline.h's places. */
static bool real_layout;
static const Vector3 real_nodes[SYS_COUNT]={{0,0,0},{0,345,15},{-320,-170,25},{-320,345,10},{-320,140,40},
    {-336.212f,173.136f,52.6f},{-360,700,0}};   /* the adapter on the Pi 5 as before: Pi + (-16.212, 33.136, 12.6) */
static const Vector3 real_pi3={-320,-40,40},real_crt2={-820,700,0};
/* system.crt_sizes (original 0; the user, 2026-12-09: "one is a 19 inch (main), the other is a 14 inch, make sure the
 * display shows this, also if you can put a placeholder image on the 2nd crt, do so, left crt is the 2nd one"). In
 * the real layout the second CRT is the main one's model at 14/19 of its size (the visible tube's diagonal, and the
 * whole cabinet with it); the main CRT keeps its size. The second stays on the left: its right side where it was
 * (x = -620, 60 mm from the main one's, the two VGA leads between them), its front in line with the main one's
 * (y = 456.9), so its foot is at (-620 - 200 s, 456.9 + 243.1 s) for s = 14/19; its VGA lead ends on its back, as
 * low as the smaller cabinet has it. Its glass shows second_glass, a picture of the second display as it really
 * looks (SECOND_GLASS). At 0: the main CRT's size at real_crt2, its glass dark. tune.crt_sizes is this frame's
 * value (system_scene_draw), cables_sized the one the routes were built with. */
#define SECOND_CRT_SCALE (14.f/19.f)
#define SECOND_GLASS "visual_lab/assets/hardware/crt/second_display.png"
static const Vector3 sized_crt2={-767.37f,636.02f,0};
static bool cables_sized;
static Texture2D second_glass;   /* SECOND_GLASS flipped once, top at v = 1 as crt_model_draw wants; id 0: the glass dark */
static Vector3 second_crt_foot(bool sized){return sized?sized_crt2:real_crt2;}
static float second_crt_scale(bool sized){return sized?SECOND_CRT_SCALE:1;}
static Vector3 node_position(int i){
    if(real_layout)return real_nodes[i];
    const LabSystemNode*n=&lab_system_nodes[i];return v3(n->x,n->y,n->z);
}
/* The Pi 3B+ and its adapter: the Pi 5 and its adapter moved by this much (the same way round). */
static Vector3 pi3_offset(void){return Vector3Subtract(real_pi3,real_nodes[SYS_PI]);}
Vector3 system_scene_dac_point(Vector3 local){return Vector3Add(node_position(SYS_DAC),v3(-local.y,local.x,local.z));}
Vector3 system_scene_gpio_pin(int pin){
    pin=pin<1?1:pin>40?40:pin;
    return Vector3Add(node_position(SYS_PI),v3(-34.5f+((pin-1)/2)*2.54f,23.23f+((pin-1)%2)*2.54f,12.6f));
}
/* Quarter turns of a board's copper about Z as it is placed: the adapter always 1 (on the Pi's header); in
 * the real layout the power board 3 (its RJ45 towards the control board, its barrel jacks out to the left),
 * the control board 0 (its J200 ports towards the h-file); in the show's layout the control board 2. */
static int board_quarter(int id){
    if(id==SYS_DAC)return 1;
    if(real_layout)return id==SYS_POWER?3:0;
    return id==SYS_CHESS?2:0;
}
static Vector3 board_vector(int id,Vector3 p){
    switch(board_quarter(id)){case 1:return v3(-p.y,p.x,p.z);case 2:return v3(-p.x,-p.y,p.z);case 3:return v3(p.y,-p.x,p.z);default:return p;}
}
static Matrix board_turn(int id){
    int q=board_quarter(id);return q==1?MatrixRotateZ(PI/2):q==2?MatrixRotateZ(PI):q==3?MatrixRotateZ(-PI/2):MatrixIdentity();
}
static Vector3 board_point(int id,Vector3 p){return Vector3Add(node_position(id),board_vector(id,p));}
/* The adapter seats on the Pi 5 at 60-63 s; the talk may show it seated at any time (adapter_seated). */
static float adapter_visibility(double t){
    if(talk_options.adapter_seated)return 1;
    if(t<60)return 0;if(t>=63)return 1;
    /* Reveal in five increasing pulses while the female socket seats. */
    float q=(float)((t-60)/3),pulse=fmodf((float)(t-60)*5.f/3,1.f);
    return pulse<.52f?.16f+.84f*q:0;
}
static float adapter_lift(double t){return talk_options.adapter_seated?0:8*(1-(float)lab_system_ease((t-60)/3));}
static float clamp01(float x){return fmaxf(0,fminf(1,x));}
static float ease(float x){return(float)lab_system_ease(x);}
static void txt(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.5f,c);}
static Color opacity(Color c,float a){c.a=(unsigned char)(255*clamp01(a));return c;}
/* Port frames are independent of cable paths. Edge-mounted connectors face
 * out of the native PCB; rotating the controller rotates copper, bodies and
 * mating directions together. The KitProg USB exits toward the top edge. */
static Vector3 component_point(int index,const char *designator,int instance,float height){
    const PcbBoard*b=&boards[index];
    for(int i=0;i<b->component_count;i++)if(!strcmp(b->components[i].designator,designator)&&instance--==0){
        const PcbComponent*c=&b->components[i];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC;
        return board_point(id,v3(c->x,c->y,height));
    }
    return node_position(index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC);
}
static Vector3 component_normal(int index,const char *designator,int instance){
    const PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC;
    for(int i=0;i<b->component_count;i++)if(!strcmp(b->components[i].designator,designator)&&instance--==0){
        const PcbComponent*c=&b->components[i];
        Vector3 d=fabsf(c->x)>fabsf(c->y)?v3(c->x<0?-1:1,0,0):v3(0,c->y<0?-1:1,0);
        return board_vector(id,d);
    }
    return v3(0,1,0);
}
static Vector3 port_point(int index,const char *designator,int instance,float height,float mouth){
    return Vector3Add(component_point(index,designator,instance,height),Vector3Scale(component_normal(index,designator,instance),mouth));
}
static void route_sample(Cable*k,Vector3 p){
    if(k->count&&Vector3Distance(k->point[k->count-1],p)<.0001f)return;
    if(k->count>=CABLE_POINTS)return;
    k->length[k->count]=k->count?k->length[k->count-1]+Vector3Distance(k->point[k->count-1],p):0;
    k->point[k->count++]=p;
}
static void add_cable(int from,int to,const Vector3*route,int count,CableKind kind,int chain,const char*label){
    if(cable_count>=MAX_CABLES||count<2)return;Cable*k=&cables[cable_count++];memset(k,0,sizeof(*k));
    k->from=from;k->to=to;k->kind=kind;k->chain=chain;k->lanes=kind==CABLE_FFC?24:kind==CABLE_RJ45||kind==CABLE_POWER?8:kind==CABLE_USB?4:kind==CABLE_VGA?15:2;
    k->power=kind==CABLE_POWER||kind==CABLE_DC;k->label=label;
    for(int i=0;i<count&&k->waypoint_count<LAB_ROUTE_WAYPOINTS;i++){
        if(k->waypoint_count&&Vector3Distance(k->waypoint[k->waypoint_count-1],route[i])<.001f)continue;
        k->waypoint[k->waypoint_count++]=route[i];
    }
    /* Straight axis-aligned trunks with tangent-continuous quarter-circle
     * elbows. Bend radii are clamped to keep neighboring bends disjoint. */
    route_sample(k,k->waypoint[0]);
    for(int i=1;i<k->waypoint_count-1;i++){
        Vector3 p=k->waypoint[i],incoming=Vector3Subtract(p,k->waypoint[i-1]),outgoing=Vector3Subtract(k->waypoint[i+1],p);
        float before=Vector3Length(incoming),after=Vector3Length(outgoing);Vector3 u=Vector3Normalize(incoming),v=Vector3Normalize(outgoing);
        if(fabsf(Vector3DotProduct(u,v))>.99f){route_sample(k,p);continue;}
        float r=fminf(kind==CABLE_FFC?7:kind==CABLE_VGA?22:13,fminf(before,after)*.28f);
        Vector3 entry=Vector3Subtract(p,Vector3Scale(u,r)),center=Vector3Add(entry,Vector3Scale(v,r));
        route_sample(k,entry);
        for(int step=1;step<=8;step++){
            float angle=step*PI/16;
            route_sample(k,Vector3Add(center,Vector3Add(Vector3Scale(u,r*sinf(angle)),Vector3Scale(v,-r*cosf(angle)))));
        }
    }
    route_sample(k,k->waypoint[k->waypoint_count-1]);
    Vector3 low=k->point[0],high=k->point[0];
    for(int i=1;i<k->count;i++){low=Vector3Min(low,k->point[i]);high=Vector3Max(high,k->point[i]);}
    /* The longest plug (HD15 hood and strain relief) reaches 43 mm along the lead and 17 mm sideways. */
    cable_box[cable_count-1]=(BoundingBox){Vector3Subtract(low,v3(26,26,26)),Vector3Add(high,v3(26,26,26))};
}
#define ROUTE(from,to,kind,chain,label,...) do {Vector3 path[]={__VA_ARGS__};add_cable(from,to,path,(int)(sizeof(path)/sizeof(path[0])),kind,chain,label);} while(0)
/* system.chained_ffc (original 0): the ribbons as the built chessboard has them. A chain is a column
 * of four boards (chessboard_play/source/app/board_map.c: chain A0 = files a-b ... A3 = files g-h,
 * its boards along the ranks), and a short 24-way FFC joins each board to the next one across the
 * 10 mm gap. One longer ribbon runs from the chain's J200 port on the control board (J200_A0 ...
 * J200_A3 in the PCB) to the chain's board at the far edge. The ribbons plug into the boards' two
 * edge connectors as the boards are mounted (local -Y and +Y), whatever turn the copper takes for
 * the hero square. The ports run A3 to A0 toward the array's far side (+Y), so the four heads come
 * round that side, nested, and no two ribbons cross. Same count and order as the old routes. */
static void chained_ffc_routes(void){
    for(int chain=0;chain<4;chain++){
        for(int slot=0;slot<3;slot++){
            Vector3 a=Vector3Add(full_board_module_center(slot*4+chain),v3(0,42.75f,2));
            Vector3 d=Vector3Add(full_board_module_center((slot+1)*4+chain),v3(0,-42.75f,2));
            ROUTE(SYS_RFID,SYS_RFID,CABLE_FFC,chain,"24-PIN FFC / SPI + POWER",a,d);
        }
        /* Chain A3, nearest the ports, takes the inside lane; each next chain one ribbon (16 mm) further out. */
        int out=3-chain;float far_y=232+16.f*out,lane=250+16.f*out;
        Vector3 a=Vector3Add(full_board_module_center(12+chain),v3(0,42.75f,2)),d=port_point(0,"J200",3-chain,2,2);
        int head=cable_count;
        ROUTE(SYS_RFID,SYS_CHESS,CABLE_FFC,chain,"24-PIN FFC / SPI + POWER",a,v3(a.x,far_y,a.z),v3(lane,far_y,a.z),v3(lane,far_y,d.z),v3(lane,d.y,d.z),d);
        /* Its chain's label on the run beside the array, 70 mm from the next one: the four never overlap. */
        if(cable_count>head){cables[head].label_at=v3(lane,190-70.f*chain,d.z);cables[head].placed_label=true;}
    }
}
/* The cables of the real layout (system.real_layout). The ribbons chain the boards as built (as
 * chained_ffc_routes); each chain's head ribbon leaves its board towards Black, runs in the gap between the
 * squares and the control board, rises in a lane east of the board and enters its J200 port from the h-file
 * side. Chain A0 (the a-b files) takes the highest run and the innermost lane, A3 the lowest and the
 * outermost, so no two cross. Power: one input to the control board (the power board's J602 to J302 of the
 * rail J300-J303, which carries 12 V, 5 V, 3.3 V and ground on all four), and from the rail (J301) one RJ45 to
 * the input board's J100, which powers it. The UART link: the control board's J400 to the input board's J302.
 * The input board's KitProg3 USB to the Pi 5; Ethernet between the Pis; each Pi's adapter to its CRT; the
 * 12 V input of the power board and each Pi's USB power lead end free. Long leads run higher than the boards. */
static void real_layout_routes(void){
    for(int chain=0;chain<4;chain++){
        for(int slot=0;slot<3;slot++){
            Vector3 a=Vector3Add(full_board_module_center(slot*4+chain),v3(0,42.75f,2));
            Vector3 d=Vector3Add(full_board_module_center((slot+1)*4+chain),v3(0,-42.75f,2));
            ROUTE(SYS_RFID,SYS_RFID,CABLE_FFC,chain,"24-PIN FFC / SPI + POWER",a,d);
        }
        float run=232+16.f*(3-chain),lane=72+16.f*chain;
        Vector3 a=Vector3Add(full_board_module_center(12+chain),v3(0,42.75f,2)),d=port_point(0,"J200",3-chain,2,2);
        int head=cable_count;
        ROUTE(SYS_RFID,SYS_CHESS,CABLE_FFC,chain,"24-PIN FFC / SPI + POWER",a,v3(a.x,run,a.z),v3(lane,run,a.z),v3(lane,run,d.z),v3(lane,d.y,d.z),d);
        if(cable_count>head){cables[head].label_at=v3((a.x+lane)*.5f,run,d.z);cables[head].placed_label=true;}
    }
    Vector3 a=port_point(0,"J400",0,7,10),d=port_point(1,"J302",0,7,10);
    ROUTE(SYS_CHESS,SYS_SENSOR,CABLE_RJ45,-1,"RJ45 / UART 115200",a,v3(a.x,420,a.z),v3(-410,420,a.z),v3(-410,d.y,a.z),v3(-410,d.y,d.z),d);
    a=Vector3Add(component_point(1,"U305",0,4),v3(0,10,0));d=Vector3Add(node_position(SYS_PI),v3(46,.5f,5.5f));
    ROUTE(SYS_SENSOR,SYS_PI,CABLE_USB,-1,"KITPROG3 / USB-UART",a,v3(a.x,-100,a.z),v3(a.x,-100,76),v3(-240,-100,76),v3(-240,d.y,76),v3(-240,d.y,d.z),d);
    a=Vector3Add(node_position(SYS_PI),v3(46.5f,-18.5f,8.6f));d=Vector3Add(real_pi3,v3(46.5f,-17.75f,8.6f));
    ROUTE(SYS_PI,SYS_PI,CABLE_RJ45,-1,"ETHERNET / TO THE PI 3B+",a,v3(-248,a.y,a.z),v3(-248,d.y,d.z),d);
    a=system_scene_dac_point(v3(26.320096f,-3.815536f,6.3f));d=Vector3Add(node_position(SYS_CRT),v3(0,165,105));
    ROUTE(SYS_DAC,SYS_CRT,CABLE_VGA,-1,"VGA / RGB + HS + VS",a,v3(a.x,262,a.z),v3(-590,262,a.z),v3(-590,262,d.z),v3(-590,975,d.z),v3(d.x,975,d.z),d);
    /* The second CRT's lead: up the lane between the two CRTs, behind the second one, into its back (system.crt_sizes:
     * the smaller cabinet's back, 165 x 14/19 mm behind its foot and 105 x 14/19 mm up, and the run behind it at
     * y 850, 35 mm behind the cabinet as the main CRT's lead runs 32 mm behind the main one; 990 before). */
    float s2=second_crt_scale(cables_sized),behind=cables_sized?850:990;
    a=Vector3Add(system_scene_dac_point(v3(26.320096f,-3.815536f,6.3f)),pi3_offset());d=Vector3Add(second_crt_foot(cables_sized),v3(0,165*s2,105*s2));
    ROUTE(SYS_DAC,SYS_CRT,CABLE_VGA,-1,"VGA / RGB + HS + VS",a,v3(a.x,78,a.z),v3(-606,78,a.z),v3(-606,78,d.z),v3(-606,behind,d.z),v3(d.x,behind,d.z),d);
    a=port_point(2,"J602",0,7,10);d=port_point(0,"J302",0,7,10);
    ROUTE(SYS_POWER,SYS_CHESS,CABLE_POWER,-1,"POWER RJ45 / 12V 5V 3V3 GND",a,v3(-160,a.y,a.z),v3(-160,a.y,d.z),v3(-160,d.y,d.z),d);
    a=port_point(0,"J301",0,7,10);d=port_point(1,"J100",0,7,10);
    ROUTE(SYS_CHESS,SYS_SENSOR,CABLE_POWER,-1,"POWER RJ45 / TO THE INPUT BOARD",a,v3(-232,a.y,a.z),v3(-232,d.y,a.z),v3(-232,d.y,d.z),d);
    a=port_point(2,"J400",0,4,10);
    ROUTE(SYS_POWER,SYS_POWER,CABLE_DC,-1,"12V EXTERNAL INPUT",a,v3(-520,a.y,a.z));
    a=Vector3Add(node_position(SYS_PI),v3(-31.3f,-30.5f,3.6f));
    ROUTE(SYS_PI,SYS_PI,CABLE_DC,-1,"USB-C / DC INPUT",a,v3(a.x,92,a.z),v3(-450,92,a.z),v3(-450,92,4),v3(-500,92,4));
    a=Vector3Add(real_pi3,v3(-31.9f,-29.5f,3));
    ROUTE(SYS_PI,SYS_PI,CABLE_DC,-1,"MICRO-USB / DC INPUT",a,v3(a.x,-88,a.z),v3(-450,-88,a.z),v3(-450,-88,4),v3(-500,-88,4));
}
static void build_cables(const LabSnapshot*s){
    cable_count=0;cable_hero=s->move_to;cables_changed=true;
    cables_chained=lab_quality("system.chained_ffc",0)>=.5f;cables_pinout=lab_quality("system.ffc_pinout",0)>=.5f;
    cables_sized=lab_quality("system.crt_sizes",0)>=.5f;
    if(real_layout){real_layout_routes();return;}
    if(cables_chained)chained_ffc_routes();
    else for(int row=0;row<4;row++)for(int col=0;col<4;col++){
        int module=row*4+col;
        Vector3 top=full_board_native_point(s,module,v3(0,42.75f,2)),bottom=full_board_native_point(s,module,v3(0,-42.75f,2));
        bool horizontal=fabsf(top.x-bottom.x)>fabsf(top.y-bottom.y);
        bool top_right=horizontal?top.x>bottom.x:top.y>bottom.y;
        Vector3 a=top_right?top:bottom,normal=horizontal?v3(1,0,0):v3(0,1,0);
        Vector3 d=col<3?full_board_native_point(s,module+1,v3(0,top_right?-42.75f:42.75f,2)):port_point(0,"J200",row,2,2);
        Vector3 lead=Vector3Add(a,Vector3Scale(normal,horizontal?9:17));
        if(col<3&&horizontal){
            ROUTE(SYS_RFID,SYS_RFID,CABLE_FFC,row,"24-PIN FFC / SPI + POWER",a,d);
        }else if(col<3){
            /* Alternate PCB orientations use the gap between columns, not
             * a diagonal across antenna copper. */
            float x=(a.x+d.x)*.5f;
            ROUTE(SYS_RFID,SYS_RFID,CABLE_FFC,row,"24-PIN FFC / SPI + POWER",a,lead,v3(x,lead.y,lead.z),v3(x,d.y-17,d.z),v3(d.x,d.y-17,d.z),d);
        }else{
            float lane=265+row*22;
            ROUTE(SYS_RFID,SYS_CHESS,CABLE_FFC,row,"24-PIN FFC / SPI + POWER",a,lead,v3(lane,lead.y,lead.z),v3(lane,lead.y,d.z),v3(lane,d.y,d.z),d);
        }
    }
    Vector3 a=port_point(0,"J400",0,7,10),d=port_point(1,"J302",0,7,10);
    ROUTE(SYS_CHESS,SYS_SENSOR,CABLE_RJ45,-1,"RJ45 / UART 115200",a,v3(a.x,-85,a.z),v3(550,-85,a.z),v3(550,-85,d.z),v3(550,d.y,d.z),d);
    /* Bridge plug leaves in +Y, clears the sensor perimeter, then approaches
     * the Pi's USB-A opening exactly along -X. Nothing cuts across copper. */
    a=Vector3Add(component_point(1,"U305",0,4),v3(0,10,0));d=Vector3Add(node_position(SYS_PI),v3(46,.5f,5.5f));
    ROUTE(SYS_SENSOR,SYS_PI,CABLE_USB,-1,"KITPROG3 / USB-UART",a,v3(a.x,235,a.z),v3(a.x,235,76),v3(1005,235,76),v3(1005,d.y,76),v3(1005,d.y,d.z),d);
    a=system_scene_dac_point(v3(26.320096f,-3.815536f,6.3f));d=v3(1450,315,105);
    ROUTE(SYS_DAC,SYS_CRT,CABLE_VGA,-1,"VGA / RGB + HS + VS",a,v3(a.x,285,a.z),v3(1110,285,a.z),v3(1110,405,a.z),v3(1110,405,d.z),v3(d.x,405,d.z),d);
    a=port_point(2,"J602",0,7,10);Vector3 split=v3(535,-105,-35);
    ROUTE(SYS_POWER,SYS_POWER,CABLE_POWER,-1,"12V / 5V / 3V3 / GND",a,v3(a.x,-145,a.z),v3(a.x,-145,split.z),v3(split.x,-145,split.z),split);
    d=port_point(0,"J301",0,7,10);
    ROUTE(SYS_POWER,SYS_CHESS,CABLE_POWER,-1,"POWER RJ45 / COMMON RETURN",split,v3(535,-55,split.z),v3(535,-55,d.z),v3(535,d.y,d.z),d);
    d=port_point(1,"J100",0,7,10);
    ROUTE(SYS_POWER,SYS_SENSOR,CABLE_POWER,-1,"POWER RJ45 / COMMON RETURN",split,v3(755,split.y,split.z),v3(755,split.y,d.z),v3(755,d.y,d.z),d);
    a=Vector3Add(node_position(SYS_PI),v3(-31.3f,-30.5f,3.6f));d=v3(1000,-110,4);
    ROUTE(SYS_PI,SYS_PI,CABLE_DC,-1,"USB-C / DC INPUT",a,v3(a.x,-45,a.z),v3(a.x,-45,d.z),v3(d.x,-45,d.z),d);
    a=port_point(2,"J400",0,4,10);d=v3(450,-350,a.z);
    ROUTE(SYS_POWER,SYS_POWER,CABLE_DC,-1,"12V EXTERNAL INPUT",a,v3(a.x,d.y,a.z),d);
}
#undef ROUTE
static int cable_index(const Cable*k,float t){
    float distance=clamp01(t)*k->length[k->count-1];int i=0;
    while(i<k->count-2&&k->length[i+1]<distance)i++;
    return i;
}
static Vector3 cable_at(const Cable*k,float t){
    int i=cable_index(k,t);float d=clamp01(t)*k->length[k->count-1];
    return Vector3Lerp(k->point[i],k->point[i+1],(d-k->length[i])/fmaxf(.001f,k->length[i+1]-k->length[i]));
}
static Vector3 cable_side(const Cable*k,int i){
    Vector3 d=Vector3Subtract(k->point[i<k->count-1?i+1:i],k->point[i>0?i-1:i]);
    Vector3 side=Vector3CrossProduct(d,v3(0,0,1));return Vector3LengthSqr(side)>.001f?Vector3Normalize(side):v3(1,0,0);
}
static void glow_segment(Vector3 a,Vector3 b,Color c,float alpha){
    DrawLine3D(a,b,opacity(c,alpha));
    Vector3 cross=Vector3CrossProduct(Vector3Subtract(b,a),v3(0,0,1));
    Vector3 offset=Vector3Scale(Vector3LengthSqr(cross)>.0001f?Vector3Normalize(cross):v3(1,0,0),.20f);
    DrawLine3D(Vector3Add(a,offset),Vector3Add(b,offset),opacity(c,alpha*.28f));
    DrawLine3D(Vector3Subtract(a,offset),Vector3Subtract(b,offset),opacity(c,alpha*.28f));
}
static void oriented_box(Vector3 p,Vector3 forward,float width,float length,float height,Color edge,float alpha){
    forward=Vector3Normalize(forward);Vector3 right=Vector3CrossProduct(forward,v3(0,0,1));
    if(Vector3LengthSqr(right)<.001f)right=v3(1,0,0);else right=Vector3Normalize(right);
    Vector3 up=Vector3Normalize(Vector3CrossProduct(right,forward)),corner[8];
    for(int i=0;i<8;i++)corner[i]=Vector3Add(p,Vector3Add(Vector3Add(Vector3Scale(right,(i&1?1:-1)*width*.5f),Vector3Scale(forward,(i&2?1:-1)*length*.5f)),Vector3Scale(up,(i&4?1:-1)*height*.5f)));
    const int face[6][4]={{0,1,3,2},{4,6,7,5},{0,4,5,1},{2,3,7,6},{0,2,6,4},{1,5,7,3}};
    for(int i=0;i<6;i++){DrawTriangle3D(corner[face[i][0]],corner[face[i][1]],corner[face[i][2]],opacity((Color){12,23,20,255},alpha*.82f));DrawTriangle3D(corner[face[i][0]],corner[face[i][2]],corner[face[i][3]],opacity((Color){12,23,20,255},alpha*.82f));}
    for(int i=0;i<8;i++)for(int axis=1;axis<=4;axis*=2)if(!(i&axis))DrawLine3D(corner[i],corner[i|axis],opacity(edge,alpha*.78f));
}
static void vga_plug(Vector3 p,Vector3 f,float alpha){
    /* A molded HD15 cable hood with tapered shoulder, metal mating shell,
     * UNC4-40 thumb screws and a ribbed strain relief. Mating bolt pitch is
     *24.99mm; the mating face follows the native female connector normal. */
    Vector3 side=Vector3Normalize(Vector3CrossProduct(f,v3(0,0,1))),up=v3(0,0,1),ring[4][8];
    const float widths[]={31.4f,34,22,11},heights[]={12.8f,15,12,9},along[]={.3f,7,27,34};
    const Vector2 profile[8]={{-.8f,-1},{.8f,-1},{1,-.65f},{1,.65f},{.8f,1},{-.8f,1},{-1,.65f},{-1,-.65f}};
    for(int j=0;j<4;j++)for(int i=0;i<8;i++){
        ring[j][i]=Vector3Add(p,Vector3Add(Vector3Scale(f,along[j]),Vector3Add(Vector3Scale(side,profile[i].x*widths[j]*.5f),Vector3Scale(up,profile[i].y*heights[j]*.5f))));
    }
    for(int j=0;j<4;j++)for(int i=0;i<8;i++){
        int n=(i+1)%8;DrawLine3D(ring[j][i],ring[j][n],opacity(j?mint:ink,alpha*(j?.7f:.95f)));
        if(j){
            DrawTriangle3D(ring[j-1][i],ring[j-1][n],ring[j][i],opacity((Color){10,25,18,255},alpha*.65f));
            DrawTriangle3D(ring[j-1][n],ring[j][n],ring[j][i],opacity((Color){10,25,18,255},alpha*.65f));
            DrawLine3D(ring[j-1][i],ring[j][i],opacity(mint,alpha*.7f));
        }
    }
    for(int sign=-1;sign<=1;sign+=2){
        Vector3 bolt=Vector3Add(p,Vector3Scale(side,sign*12.495f));
        DrawCylinderEx(bolt,Vector3Add(bolt,Vector3Scale(f,24)),1.1f,1.1f,10,opacity(ink,alpha*.78f));
        Vector3 head=Vector3Add(bolt,Vector3Scale(f,23)),end=Vector3Add(bolt,Vector3Scale(f,31));
        DrawCylinderEx(head,end,2.5f,2.5f,12,opacity((Color){20,38,29,255},alpha));DrawCylinderWiresEx(head,end,2.5f,2.5f,12,opacity(ink,alpha*.8f));
        for(int notch=0;notch<4;notch++){Vector3 q=Vector3Add(head,Vector3Scale(f,notch*2));DrawCylinderWiresEx(q,Vector3Add(q,Vector3Scale(f,.2f)),2.6f,2.6f,12,opacity(mint,alpha*.45f));}
    }
    for(int i=0;i<5;i++)oriented_box(Vector3Add(p,Vector3Scale(f,35+i*1.8f)),f,10.6f,.6f,9,mint,alpha*.65f);
}
static void cable_connector(const Cable*k,int end,float alpha){
    Vector3 p=k->point[end?k->count-1:0];if(Vector3Distance(p,v3(535,-105,-35))<1)return;Vector3 next=k->point[end?k->count-2:1];
    Vector3 f=Vector3Normalize(Vector3Subtract(next,p));Color hue=k->power?gold:k->kind==CABLE_USB?cyan:mint;
    if(k->kind==CABLE_FFC){
        oriented_box(p,f,15,4,1.8f,hue,alpha);oriented_box(Vector3Add(p,Vector3Scale(f,3)),f,12.6f,3.8f,.3f,ink,alpha*.8f);
    }else if(k->kind==CABLE_RJ45||k->kind==CABLE_POWER){
        oriented_box(Vector3Add(p,Vector3Scale(f,4)),f,11.7f,15,8.2f,ink,alpha);
        oriented_box(Vector3Add(p,Vector3Scale(f,15)),f,12.5f,10,9.1f,hue,alpha);
        Vector3 latch=Vector3Add(Vector3Add(p,Vector3Scale(f,5)),v3(0,0,5));DrawLine3D(latch,Vector3Add(latch,Vector3Scale(f,8)),opacity(ink,alpha));
        for(int i=0;i<4;i++)oriented_box(Vector3Add(p,Vector3Scale(f,12+i*1.8f)),f,12.8f,.6f,9.4f,hue,alpha*.45f);
    }else if(k->kind==CABLE_VGA){
        vga_plug(p,f,alpha);
    }else if(k->kind==CABLE_USB){
        oriented_box(Vector3Add(p,Vector3Scale(f,5)),f,end?12:8,12,end?4.5f:3.5f,ink,alpha);
        oriented_box(Vector3Add(p,Vector3Scale(f,16)),f,end?14:10,14,6,cyan,alpha);
    }else oriented_box(Vector3Add(p,Vector3Scale(f,7)),f,9,14,5,hue,alpha);
}
static bool cable_active(const Cable*k,int stage){
    if(k->power)return stage==SYS_POWER||(k->from==SYS_PI&&stage==SYS_PI);
    return k->from==stage||k->to==stage||(stage==SYS_RFID&&k->from==SYS_RFID);
}
static float cable_radius(const Cable*k){return k->kind==CABLE_VGA?4.1f:k->kind==CABLE_USB?2.2f:k->kind==CABLE_DC?2.8f:3.0f;}
/* Recording repeats draw_cables' geometry at opacity 1; keep the two in step.
 * A few cables per call: recording all 24 at once would hold one frame for a
 * tenth of a second. Until the last one is done the immediate path draws. */
static void bake_cables(int most){
    if(cables_changed){
        for(int n=0;n<MAX_CABLES;n++){lab_static_unload(&cable_baked[n].body);lab_static_unload(&cable_baked[n].lanes);lab_static_unload(&cable_baked[n].ends);}
        lab_static_unload(&splice_baked);cables_recorded=0;cables_baked=false;cables_changed=false;
    }
    if(cables_baked||!cable_count||cables_recorded>cable_count)return;
    for(;most>0&&cables_recorded<cable_count;most--){
        int n=cables_recorded++;
        const Cable*k=&cables[n];Color color=k->power?gold:k->kind==CABLE_USB?cyan:mint;float radius=cable_radius(k);
        lab_static_begin();
        if(k->kind==CABLE_FFC)for(int i=0;i<k->count-1;i++){
            Vector3 sa=cable_side(k,i),sb=cable_side(k,i+1);
            Vector3 p=Vector3Add(k->point[i],Vector3Scale(sa,6.4f)),q=Vector3Subtract(k->point[i],Vector3Scale(sa,6.4f));
            Vector3 r=Vector3Add(k->point[i+1],Vector3Scale(sb,6.4f)),u=Vector3Subtract(k->point[i+1],Vector3Scale(sb,6.4f));
            DrawTriangle3D(p,q,r,opacity((Color){159,193,172,255},.14f));DrawTriangle3D(q,u,r,opacity((Color){159,193,172,255},.14f));
            DrawLine3D(p,r,opacity(ink,.58f));DrawLine3D(q,u,opacity(ink,.58f));
            if(i%40==39)lab_static_collect();
        }else{
            for(int i=0;i<k->count-1;i++)DrawCylinderEx(k->point[i],k->point[i+1],radius,radius,8,opacity((Color){15,28,23,255},.88f));
            if(k->kind==CABLE_VGA)for(int end=0;end<2;end++){
                Vector3 endp=k->point[end?k->count-1:0],f=Vector3Normalize(Vector3Subtract(k->point[end?k->count-2:1],endp));Vector3 p=Vector3Add(endp,Vector3Scale(f,47)),q=Vector3Add(endp,Vector3Scale(f,64));
                DrawCylinderEx(p,q,7,7,12,opacity((Color){25,43,35,255},1));DrawCylinderWiresEx(p,q,7,7,12,opacity(mint,.4f));
            }
        }
        cable_baked[n].body=lab_static_end();
        lab_static_begin();
        if(k->kind==CABLE_FFC)for(int i=0;i<k->count-1;i++){
            Vector3 sa=cable_side(k,i),sb=cable_side(k,i+1);
            for(int lane=0;lane<24;lane++){
                float off=(lane-11.5f)*.5f;
                DrawLine3D(Vector3Add(k->point[i],Vector3Scale(sa,off)),Vector3Add(k->point[i+1],Vector3Scale(sb,off)),cables_pinout?ffc_pin_colour(lane):lane<6?gold:mint);
            }
        }else if(k->kind!=CABLE_VGA)for(int i=0;i<k->count-1;i++)for(int side=0;side<3;side++){
            float theta=side*2*PI/3;Vector3 off=Vector3Add(Vector3Scale(cable_side(k,i),cosf(theta)*radius),v3(0,0,sinf(theta)*radius));
            DrawLine3D(Vector3Add(k->point[i],off),Vector3Add(k->point[i+1],off),color);
        }
        cable_baked[n].lanes=lab_static_end();
        lab_static_begin();cable_connector(k,0,1);lab_static_collect();cable_connector(k,1,1);cable_baked[n].ends=lab_static_end();
    }
    if(cables_recorded<cable_count)return;
    lab_static_begin();oriented_box(v3(535,-105,-35),v3(0,1,0),25,22,12,gold,.8f);splice_baked=lab_static_end();
    cables_baked=splice_baked.vao!=0;
    for(int n=0;n<cable_count;n++)if(!cable_baked[n].body.vao||!cable_baked[n].ends.vao||(cables[n].kind!=CABLE_VGA&&!cable_baked[n].lanes.vao))cables_baked=false;
    if(!cables_baked)cables_recorded=cable_count+1; /* a recording failed: stay with the immediate path until the routes change */
}
/* The lanes the scan uses now on ribbon k (system.ffc_pinout): its chain's read at this SYSTEM moment's
 * board time, at the SCAN scene's pace (scan.board_ms_per_s; none when that knob is 0), lit as
 * full_board_read_activity says. */
static void ffc_signals(const Cable*k,double t,float a){
    float ms_per_s=full_board_board_ms_per_s();
    if(!ffc_board_set||k->chain<0||k->chain>3||ms_per_s<=0)return;
    FullBoardRead reads[4];full_board_chain_reads(ffc_board,t*ms_per_s,reads);
    const FullBoardRead*r=&reads[k->chain];if(r->read<0)return;   /* the pause between sweeps */
    float spi,i2c;full_board_read_activity(r,&spi,&i2c);
    if(spi<=0&&i2c<=0)return;
    for(int pin=0;pin<24;pin++){
        int f=ffc_pin[pin];
        float lit=f==FFC_SDA||f==FFC_SCL?i2c:f==FFC_MISO||f==FFC_SCLK||f==FFC_MOSI||(f==FFC_CS&&pin-12==r->read/4)?spi:0;   /* CS0 is pin 13 */
        if(lit<=0)continue;
        Color c=opacity(ffc_pin_colour(pin),a*lit);float off=(pin-11.5f)*.5f;
        for(int i=0;i<k->count-1;i++)
            glow_segment(Vector3Add(Vector3Add(k->point[i],Vector3Scale(cable_side(k,i),off)),v3(0,0,.3f)),
                         Vector3Add(Vector3Add(k->point[i+1],Vector3Scale(cable_side(k,i+1),off)),v3(0,0,.3f)),c,1);
    }
}
static void cable_marker(const Cable*k,int n,double t,float a){
    /* These markers identify transaction direction, not a physical wave
     * speed. Power leads retain a steady rail indication. */
    float u=(float)fmod(t*.29+n*.071,1.0);bool response=k->kind!=CABLE_VGA&&((int)(t*1.4)&1)!=0;if(response)u=1-u;
    int i=cable_index(k,u);Vector3 off=k->kind==CABLE_FFC?v3(0,0,.4f):Vector3Scale(cable_side(k,i),k->kind==CABLE_VGA?4.4f:3.2f);
    glow_segment(Vector3Add(cable_at(k,fmaxf(0,u-.05f)),off),Vector3Add(cable_at(k,u),off),response?cyan:gold,a*.95f);
}
static void draw_cable_baked(int n,double t,float a,bool active,bool marker,Color color){
    const Cable*k=&cables[n];const CableBaked*g=&cable_baked[n];Matrix same=MatrixIdentity();
    /* Depth writing as draw_cables asks for it: off for ribbons, markers and connectors, on for round leads. */
    if(k->kind==CABLE_FFC){
        rlDisableDepthMask();
        lab_static_draw(&g->body,same,WHITE,a,LAB_STATIC_TRIANGLES);
        lab_static_draw(&g->lanes,same,WHITE,a*(active?.44f:.22f),LAB_STATIC_LINES);
        lab_static_draw(&g->body,same,WHITE,a,LAB_STATIC_LINES);
    }else{
        float radius=cable_radius(k);
        rlEnableDepthMask();
        lab_static_draw(&g->body,same,WHITE,a,LAB_STATIC_TRIANGLES);
        if(k->kind==CABLE_VGA){
            for(int i=0;i<k->count-1;i++)for(int side=0;side<3;side++){
                float theta=side*2*PI/3;Vector3 off=Vector3Add(Vector3Scale(cable_side(k,i),cosf(theta)*radius),v3(0,0,sinf(theta)*radius));
                Color stripe=color;if(vga_signal_segment(t)==3)stripe=side==0?(Color){255,80,90,255}:side==1?(Color){90,255,140,255}:(Color){100,165,255,255};
                DrawLine3D(Vector3Add(k->point[i],off),Vector3Add(k->point[i+1],off),opacity(stripe,a*(active?.64f:.27f)));
            }
            rlDrawRenderBatchActive();
        }else lab_static_draw(&g->lanes,same,WHITE,a*(active?.64f:.27f),LAB_STATIC_LINES);
        lab_static_draw(&g->body,same,WHITE,a,LAB_STATIC_LINES);
    }
    rlDisableDepthMask();
    if(marker&&!k->power){cable_marker(k,n,t,a);rlDrawRenderBatchActive();}
    if(cables_pinout&&k->kind==CABLE_FFC){ffc_signals(k,t,a);rlDrawRenderBatchActive();}
    lab_static_draw(&g->ends,same,WHITE,a,LAB_STATIC_ALL);
    rlEnableDepthMask();
}
static void draw_cables(double t,float visibility,int stage){
    if(visibility<=0)return;rlDisableBackfaceCulling();
    bool baked=tune.static_cables&&cables_baked;
    /* Until every set is recorded (a few frames after a seek into this phase)
     * the immediate path draws, flushed at each depth-mask change so that each
     * part gets the depth state the recorded sets use: no change of look when
     * they take over. With system.static_cables at 0 the original path is kept
     * as it was, accidents of raylib's batch included (optlog/pcb.txt, 11). */
    bool exact=tune.static_cables&&!baked;
    for(int n=0;n<cable_count;n++){
        /* talk_options.all_links: every data cable lit, with its markers, whatever the stage */
        const Cable*k=&cables[n];bool active=cable_active(k,stage)||(talk_options.all_links&&!k->power);Color color=k->power?gold:k->kind==CABLE_USB?cyan:mint;
        if(k->kind==CABLE_VGA&&vga_signal_channel(t)>=0)color=vga_signal_color(t);
        float a=visibility*(k->from==SYS_DAC?adapter_visibility(t):1);if(a<=0)continue;
        if(!lab_view_box(cable_box[n].min,cable_box[n].max))continue;
        if(k->kind==CABLE_USB)drawn_moving=true; /* its UART traffic and its marker follow the live board */
        /* board3d lane: no modeled packets in the control board's stage; its KitProg3 lead shows the real UART instead while the board is live */
        bool marker=active&&!(stage==SYS_SENSOR&&(k->from==SYS_SENSOR||k->to==SYS_SENSOR))&&!(k->kind==CABLE_USB&&sensor_live_power()>0);
        if(cables_pinout&&k->kind==CABLE_FFC)marker=false;   /* system.ffc_pinout: the scan's own signals instead */
        if(baked){draw_cable_baked(n,t,a,active,marker,color);continue;}
        if(exact)rlDrawRenderBatchActive();
        if(k->kind==CABLE_FFC){
            rlDisableDepthMask();
            for(int i=0;i<k->count-1;i++){
                Vector3 sa=cable_side(k,i),sb=cable_side(k,i+1);
                Vector3 p=Vector3Add(k->point[i],Vector3Scale(sa,6.4f)),q=Vector3Subtract(k->point[i],Vector3Scale(sa,6.4f));
                Vector3 r=Vector3Add(k->point[i+1],Vector3Scale(sb,6.4f)),u=Vector3Subtract(k->point[i+1],Vector3Scale(sb,6.4f));
                DrawTriangle3D(p,q,r,opacity((Color){159,193,172,255},a*.14f));DrawTriangle3D(q,u,r,opacity((Color){159,193,172,255},a*.14f));
                for(int lane=0;lane<24;lane++){
                    float off=(lane-11.5f)*.5f;Color copper=cables_pinout?ffc_pin_colour(lane):lane<6?gold:mint;
                    DrawLine3D(Vector3Add(k->point[i],Vector3Scale(sa,off)),Vector3Add(k->point[i+1],Vector3Scale(sb,off)),opacity(copper,a*(active?.44f:.22f)));
                }
                DrawLine3D(p,r,opacity(ink,a*.58f));DrawLine3D(q,u,opacity(ink,a*.58f));
            }
            if(exact)rlDrawRenderBatchActive();
            rlEnableDepthMask();
        }else{
            float radius=k->kind==CABLE_VGA?4.1f:k->kind==CABLE_USB?2.2f:k->kind==CABLE_DC?2.8f:3.0f;
            for(int i=0;i<k->count-1;i++){
                DrawCylinderEx(k->point[i],k->point[i+1],radius,radius,8,opacity((Color){15,28,23,255},a*.88f));
                for(int side=0;side<3;side++){
                    float theta=side*2*PI/3;Vector3 off=Vector3Add(Vector3Scale(cable_side(k,i),cosf(theta)*radius),v3(0,0,sinf(theta)*radius));
                    Color stripe=color;if(k->kind==CABLE_VGA&&vga_signal_segment(t)==3)stripe=side==0?(Color){255,80,90,255}:side==1?(Color){90,255,140,255}:(Color){100,165,255,255};
                    DrawLine3D(Vector3Add(k->point[i],off),Vector3Add(k->point[i+1],off),opacity(stripe,a*(active?.64f:.27f)));
                }
            }
            if(k->kind==CABLE_VGA){ /* Ferrite suppressors visible on the real lead. */
                for(int end=0;end<2;end++){
                    Vector3 endp=k->point[end?k->count-1:0],f=Vector3Normalize(Vector3Subtract(k->point[end?k->count-2:1],endp));Vector3 p=Vector3Add(endp,Vector3Scale(f,47)),q=Vector3Add(endp,Vector3Scale(f,64));
                    DrawCylinderEx(p,q,7,7,12,opacity((Color){25,43,35,255},a));DrawCylinderWiresEx(p,q,7,7,12,opacity(mint,a*.4f));
                }
            }
        }
        if(exact)rlDrawRenderBatchActive();
        rlDisableDepthMask();
        /* These markers identify transaction direction, not a physical wave
         * speed. Power leads retain a steady rail indication. */
        if(marker&&!k->power){
            float u=(float)fmod(t*.29+n*.071,1.0);bool response=k->kind!=CABLE_VGA&&((int)(t*1.4)&1)!=0;if(response)u=1-u;
            int i=cable_index(k,u);Vector3 off=k->kind==CABLE_FFC?v3(0,0,.4f):Vector3Scale(cable_side(k,i),k->kind==CABLE_VGA?4.4f:3.2f);
            glow_segment(Vector3Add(cable_at(k,fmaxf(0,u-.05f)),off),Vector3Add(cable_at(k,u),off),response?cyan:gold,a*.95f);
        }
        if(cables_pinout&&k->kind==CABLE_FFC)ffc_signals(k,t,a);
        cable_connector(k,0,a);cable_connector(k,1,a);
        if(exact)rlDrawRenderBatchActive();
        rlEnableDepthMask();
    }
    /* board3d lane: the control board's UART on its USB lead, as it happens (lines up to the Pi, commands down) */
    for(int n=0;n<cable_count;n++){
        const Cable*k=&cables[n];if(k->kind!=CABLE_USB||!lab_view_box(cable_box[n].min,cable_box[n].max))continue;
        float along[16];int up[16];int count=sensor_live_cable(along,up,16);
        rlDisableDepthMask();
        for(int i=0;i<count;i++){
            int at=cable_index(k,along[i]);Vector3 off=Vector3Scale(cable_side(k,at),2.6f);Color c=up[i]?(Color){190,140,255,255}:(Color){120,230,255,255};
            float back=up[i]?-.035f:.035f;
            glow_segment(Vector3Add(cable_at(k,fmaxf(0,fminf(1,along[i]+back))),off),Vector3Add(cable_at(k,along[i]),off),c,visibility*.95f);
            glow_segment(Vector3Subtract(cable_at(k,fmaxf(0,fminf(1,along[i]+back))),off),Vector3Subtract(cable_at(k,along[i]),off),c,visibility*.95f);
        }
        rlDrawRenderBatchActive();rlEnableDepthMask();
    }
    /* A visible distribution splice, not a fictitious second power output (none in the real layout). */
    if(!real_layout&&lab_view_box(v3(518,-121,-45),v3(552,-89,-25))){
        if(baked)lab_static_draw(&splice_baked,MatrixIdentity(),WHITE,visibility,LAB_STATIC_ALL);
        else oriented_box(v3(535,-105,-35),v3(0,1,0),25,22,12,gold,visibility*.8f);
    }
    rlDrawRenderBatchActive();rlEnableBackfaceCulling();
}
static void edge_polygon(const PcbBoard*b,int id,float opacity_value,float lift){
    Color c=opacity(mint,opacity_value);
    for(int i=0;i<b->outline_count;i++){
        Vector2 p=b->outline[i],q=b->outline[(i+1)%b->outline_count];
        glow_segment(board_point(id,v3(p.x,p.y,.4f+lift)),board_point(id,v3(q.x,q.y,.4f+lift)),c,opacity_value);
    }
}
static float copper_z(const PcbBoard*b,int index,bool exploded){
    int rank=0;for(int i=0;i<index;i++)rank+=b->layers[i].copper;
    return exploded?(b->copper_count-1-2*rank)*1.2f:b->layers[index].z;
}
static void build_dac_net_meshes(void){
    const PcbBoard*b=&boards[3];dac_net_count=b->net_count;dac_net_meshes=calloc((size_t)dac_net_count,sizeof(*dac_net_meshes));
    if(!dac_net_meshes){dac_net_count=0;return;}
    for(int n=0;n<dac_net_count;n++){
        PcbBoard filtered={0};filtered.layer_count=b->layer_count;filtered.copper_count=b->copper_count;
        for(int l=0;l<b->layer_count;l++){
            filtered.layers[l]=b->layers[l];memset(filtered.layers[l].mesh,0,sizeof(filtered.layers[l].mesh));memset(filtered.layers[l].uploaded,0,sizeof(filtered.layers[l].uploaded));
        }
        filtered.items=malloc((size_t)b->count*sizeof(*filtered.items));if(!filtered.items)continue;
        for(int i=0;i<b->count;i++)if(b->items[i].net==b->nets[n].id&&b->items[i].kind!=PCB_HOLE)filtered.items[filtered.count++]=b->items[i];
        pcb_upload(&filtered);dac_net_meshes[n].net=b->nets[n].id;
        memcpy(dac_net_meshes[n].layers,filtered.layers,sizeof(filtered.layers));free(filtered.items);
    }
}
enum { BARREL_FACES=1,BARREL_LINES=2,BARREL_BOTH=3 };
static void plated_barrel(Vector3 a,Vector3 b,float hole,float outer,Color c,float alpha,int parts){
    /* Native drill diameter with a visible annular shell. These are hollow
     * plated walls, not filled pins. Layer ends come from the imported span.
     * Faces and lines can be asked for separately: alternating them barrel by
     * barrel costs the batch a GL draw call at every change (20 a barrel). */
    float ri=fmaxf(.055f,hole*.5f),ro=fmaxf(ri+.035f,fminf(outer*.5f,ri+.085f));
    const int steps=10;
    for(int i=0;i<steps;i++){
        float u=i*2*PI/steps,v=(i+1)*2*PI/steps;
        Vector3 p=Vector3Add(a,v3(cosf(u)*ro,sinf(u)*ro,0)),q=Vector3Add(a,v3(cosf(v)*ro,sinf(v)*ro,0));
        Vector3 r=Vector3Add(b,v3(cosf(u)*ro,sinf(u)*ro,0)),s=Vector3Add(b,v3(cosf(v)*ro,sinf(v)*ro,0));
        if(parts&BARREL_FACES){DrawTriangle3D(p,q,r,opacity(c,alpha*.48f));DrawTriangle3D(q,s,r,opacity(c,alpha*.48f));}
        if(parts&BARREL_LINES){
            if(i%2==0)DrawLine3D(p,r,opacity(c,alpha*.62f));
            DrawLine3D(p,q,opacity(c,alpha));DrawLine3D(r,s,opacity(c,alpha));
        }
    }
}
static void board_barrels(int index,float lift,float alpha,const LabSnapshot*s,bool filter,int parts){
    const PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC,done=0;
    for(int i=0;i<b->count;i++){
        const PcbPrimitive*q=&b->items[i];if(q->kind!=PCB_VIA_SHAPE&&!(q->kind==PCB_PAD_SHAPE&&q->hole>0))continue;
        if(filter&&!vga_signal_net_active(pcb_net_name(b,q->net),&s->vga))continue;
        int start=pcb_layer_index(b,q->layer),end=pcb_layer_index(b,q->end_layer);
        if(q->kind==PCB_PAD_SHAPE){start=pcb_layer_index(b,1);end=pcb_layer_index(b,32);}
        if(start<0||end<0)continue;
        Vector3 a=board_point(id,v3(q->x,q->y,copper_z(b,start,true)+lift)),d=board_point(id,v3(q->x,q->y,copper_z(b,end,true)+lift));
        plated_barrel(a,d,q->hole,q->kind==PCB_PAD_SHAPE?fminf(q->sx,q->sy):q->width,gold,alpha,parts);
        if(++done%8==0)lab_static_collect(); /* only acts while a set is being recorded */
    }
}
static void native_connectors(int index,float alpha){
    const PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:SYS_POWER;
    for(int i=0;i<b->component_count;i++){
        const PcbComponent*c=&b->components[i];bool rj=strstr(c->footprint,"RJHSE")!=NULL,ffc=strstr(c->footprint,"502244")!=NULL;
        if(!rj&&!ffc)continue;
        Vector3 p=board_point(id,v3(c->x,c->y,rj?7:2));
        Vector3 local=fabsf(c->x)>fabsf(c->y)?v3(c->x<0?-1:1,0,0):v3(0,c->y<0?-1:1,0);Vector3 dir=board_vector(id,local);
        oriented_box(p,dir,rj?16:15,rj?20:4,rj?13:2,rj?ink:gold,alpha*.72f);
        if(rj){
            Vector3 side=Vector3Normalize(Vector3CrossProduct(dir,v3(0,0,1)));
            for(int pin=0;pin<8;pin++){
                Vector3 at=Vector3Add(Vector3Add(p,Vector3Scale(dir,10.1f)),Vector3Scale(side,(pin-3.5f)*1.02f));at.z-=2;
                DrawLine3D(at,Vector3Add(at,v3(0,0,3.2f)),opacity(gold,alpha*.65f));
            }
        }
    }
}
/* A board's fixed immediate geometry, recorded once at full opacity: the
 * outline in board coordinates (drawn once per exploded layer in the layer's
 * colour), every plated barrel at its exploded height, the glowing edge and
 * the connector shells. Opacity, the adapter's lift and the layer colour are
 * applied when drawing. */
typedef struct { LabStatic outline,barrels,edge,connectors,barrel_lines; } BoardBaked;
static BoardBaked board_baked[4];
static void bake_boards(void){
    for(int index=0;index<4;index++){
        const PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC;BoardBaked*k=&board_baked[index];
        lab_static_begin();
        for(int i=0;i<b->outline_count;i++){Vector2 a=b->outline[i],d=b->outline[(i+1)%b->outline_count];DrawLine3D(v3(a.x,a.y,0),v3(d.x,d.y,0),WHITE);}
        k->outline=lab_static_end();
        lab_static_begin();board_barrels(index,0,1,NULL,false,BARREL_BOTH);k->barrels=lab_static_end();
        /* Each barrel as one line along its axis, for boards drawn so small that a barrel is under a pixel across (system.barrel_lines_px). */
        lab_static_begin();
        for(int i=0;i<b->count;i++){
            const PcbPrimitive*q=&b->items[i];if(q->kind!=PCB_VIA_SHAPE&&!(q->kind==PCB_PAD_SHAPE&&q->hole>0))continue;
            int start=pcb_layer_index(b,q->layer),end=pcb_layer_index(b,q->end_layer);
            if(q->kind==PCB_PAD_SHAPE){start=pcb_layer_index(b,1);end=pcb_layer_index(b,32);}
            if(start<0||end<0)continue;
            DrawLine3D(board_point(id,v3(q->x,q->y,copper_z(b,start,true))),board_point(id,v3(q->x,q->y,copper_z(b,end,true))),gold);
        }
        k->barrel_lines=lab_static_end();
        lab_static_begin();edge_polygon(b,id,1,0);k->edge=lab_static_end();
        if(index<3){lab_static_begin();native_connectors(index,1);k->connectors=lab_static_end();}
    }
}
static void native_pcb(int index,int stage,int layer,float visibility,double t,const LabSnapshot*s){
    PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC;
    Vector3 p=node_position(id);bool active=stage==id,explode=!active||layer==0;
    float lift=id==SYS_DAC?adapter_lift(t):0;
    if(id==SYS_DAC)visibility*=adapter_visibility(t);
    if(visibility<=0)return;
    if(!lab_view_box(board_box[index].min,Vector3Add(board_box[index].max,v3(0,0,lift))))return;
    bool filter=id==SYS_DAC&&s->vga.inspect_active;
    if(id==SYS_SENSOR||filter)drawn_moving=true; /* the live board's layer; the adapter's nets lit by the VGA samples */
    /* Below pcb.lod_px pixels per millimetre the round caps, via holes and pad corners are smaller than a pixel. */
    static LabDetail board_small[4],board_mid[4],board_tiny[4]; /* detail state per board (lab_view_small) */
    float scale=lab_view_pixels_per_mm(p);
    bool small=boards_far_ready&&lab_view_small(&board_small[index],scale,tune.lod_px);
    /* pcb.overview_px_fade: while the frozen SCAN picture fades out (first 2 s), boards use the merged copper from this scale. */
    float overview=tune.overview_fade>0&&t<2?tune.overview_fade:tune.overview_px;
    bool tiny=small&&boards_merged_ready&&lab_view_small(&board_tiny[index],scale,overview);
    bool middle=!small&&boards_mid_ready&&lab_view_small(&board_mid[index],scale,tune.mid_px);
    const BoardBaked*baked=tune.static_boards&&board_baked[index].barrels.vao&&board_baked[index].outline.vao&&board_baked[index].edge.vao&&(index==3||board_baked[index].connectors.vao)?&board_baked[index]:NULL;
    Matrix outline_at[PCB_MAX_LAYERS];Color outline_color[PCB_MAX_LAYERS];int outlines=0;
    rlDisableBackfaceCulling();rlDisableDepthMask();
    Material drawn=material;if(tune.flat)drawn.shader=lab_flat_shader(false); /* pcb.flat_shader: same colours, no texture fetch */
    float power=index==1?sensor_live_power():0; /* board3d lane: the control board's planes (V3P3 top, GND bottom) while it is live */
    /* pcb.copper_no_depth: nothing in this scene writes depth before the boards' copper (see full_board.c). */
    if(tune.no_depth){rlDrawRenderBatchActive();rlDisableDepthTest();}
    int rank=0;
    for(int l=0;l<b->layer_count;l++){
        PcbLayer*part=&b->layers[l];if(!part->copper)continue;rank++;
        if(active&&layer&&rank!=layer)continue;
        float z=copper_z(b,l,explode)+lift;
        Matrix transform=board_turn(id);transform.m12=p.x;transform.m13=p.y;transform.m14=p.z+z;
        if(tune.no_depth){rlDrawRenderBatchActive();rlDisableDepthTest();}
        bool lean=tune.flat&&lab_flat_mesh_begin(); /* the flat shader's meshes without DrawMesh's per-call material work */
        for(int n=-1;n<(filter?dac_net_count:0);n++){
            if(filter&&n<0)continue;
            if(n>=0&&!vga_signal_net_active(pcb_net_name(b,dac_net_meshes[n].net),&s->vga))continue;
            const PcbLayer*source=n>=0?&dac_net_meshes[n].layers[l]:small?(tiny?&boards_merged[index][l]:tune.far_trim&&boards_trim_ready?&boards_trim[index][l]:&boards_far[index][l]):middle?&boards_mid[index][l]:part;
            for(int g=0;g<PCB_GROUPS;g++){
                if(g==PCB_BASE||g==PCB_DRILL||g==PCB_SILK||!source->uploaded[g])continue;
                if((tune.skip&16384)&&g==PCB_POUR)continue;   /* measurement only: board pours */
                if((tune.skip&32768)&&g!=PCB_POUR)continue;   /* measurement only: board tracks, pads, vias */
                Color c=part->color;float a=g==PCB_POUR?(active&&layer?.30f:.10f):(active?.94f:.48f);
                if(power>0&&g==PCB_POUR){ /* board3d lane: no extra pixels, the planes' own colour */
                    Color warm=part->raw_id==1?(Color){255,186,80,255}:(Color){120,160,255,255};
                    c=(Color){(unsigned char)(c.r+(warm.r-c.r)*.5f),(unsigned char)(c.g+(warm.g-c.g)*.5f),(unsigned char)(c.b+(warm.b-c.b)*.5f),255};a*=1.15f+.9f*power;
                }
                if(filter){
                    const char*net=pcb_net_name(b,dac_net_meshes[n].net);int ch=vga_signal_channel(t);
                    if(ch<0){if(net[0]=='L')net++;ch=net[0]=='R'||!strcmp(net,"V_RED")?0:(net[0]=='G'&&strcmp(net,"GND"))||!strcmp(net,"V_GREEN")?1:net[0]=='B'||!strcmp(net,"V_BLUE")?2:-1;}
                    c=ch==0?(Color){255,79,82,255}:ch==1?(Color){95,255,137,255}:ch==2?(Color){99,169,255,255}:mint;a=g==PCB_POUR?.18f:1;
                }
                material.maps[MATERIAL_MAP_DIFFUSE].color=opacity(c,visibility*a);
                if(lean)lab_flat_mesh(&source->mesh[g],transform,material.maps[MATERIAL_MAP_DIFFUSE].color);else DrawMesh(source->mesh[g],drawn,transform);
            }
        }
        if(lean)lab_flat_mesh_end();
        if(tune.no_depth){rlDrawRenderBatchActive();rlEnableDepthTest();} /* outlines keep their depth test */
        if(index==1&&!filter)sensor_live_draw_layer(part->raw_id,transform,visibility); /* board3d lane: the live board's signals and currents */
        if(explode&&!filter){
            if(baked){outline_at[outlines]=transform;outline_color[outlines++]=opacity(part->color,1);}
            else for(int k=0;k<b->outline_count;k++){Vector2 a=b->outline[k],d=b->outline[(k+1)%b->outline_count];DrawLine3D(board_point(id,v3(a.x,a.y,z)),board_point(id,v3(d.x,d.y,z)),opacity(part->color,visibility*(active?.30f:.15f)));}
        }
    }
    /* board3d lane: the control board's parts layer (displays, LEDs, dial, buttons, the chips an event reaches) */
    if(index==1&&scale>1.2f){int top=pcb_layer_index(b,1);if(top>=0)sensor_live_draw_parts(p,copper_z(b,top,explode)+lift,visibility,!active||layer<=1);}
    float edge=(active&&layer>b->copper_count?.12f:active?.95f:.52f)*visibility;
    Matrix raised=MatrixTranslate(0,0,lift);
    /* Same order as the immediate path: layer outlines, barrels, edge, connectors. */
    for(int i=0;i<outlines;i++)lab_static_draw(&baked->outline,outline_at[i],outline_color[i],visibility*(active?.30f:.15f),LAB_STATIC_LINES);
    if(explode){
        float barrel_alpha=visibility*(active?.75f:.28f);
        static LabDetail board_thin[4];
        if(((int)lab_quality("debug.skip_parts",0))&4096){} /* measurement only: board barrels */
        else if(baked&&!filter&&baked->barrel_lines.vao&&lab_view_small(&board_thin[index],scale,tune.barrel_lines_px)){
            /* Under a pixel across, a barrel's five wall lines (.62 of its alpha) land on the same pixels and its
             * faces and rims are a fraction of one: one line carrying five blends of the wall lines' alpha. */
            float wall=.62f*barrel_alpha;lab_static_draw(&baked->barrel_lines,raised,WHITE,1-powf(1-fminf(wall,1),5),LAB_STATIC_LINES);
        }
        else if(baked&&!filter)lab_static_draw(&baked->barrels,raised,WHITE,barrel_alpha,LAB_STATIC_ALL);
        else{
            /* Split: every barrel's faces, then every barrel's lines (two passes). */
            bool split=tune.barrel_split;
            for(int pass=split?BARREL_FACES:BARREL_BOTH;pass<=(split?BARREL_LINES:BARREL_BOTH);pass++)board_barrels(index,lift,visibility*(active?.75f:.28f),s,filter,pass);
        }
    }
    if(baked)lab_static_draw(&baked->edge,raised,WHITE,edge,LAB_STATIC_LINES);
    else edge_polygon(b,id,edge,lift);
    if(index<3&&(!active||layer==0||layer==1)){
        if(baked)lab_static_draw(&baked->connectors,MatrixIdentity(),WHITE,visibility,LAB_STATIC_ALL);
        else native_connectors(index,visibility);
    }
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}
static void loop_xy(Vector3 p,float w,float h,Color c){
    Vector3 a=v3(p.x-w/2,p.y-h/2,p.z),b=v3(p.x+w/2,p.y-h/2,p.z),d=v3(p.x+w/2,p.y+h/2,p.z),e=v3(p.x-w/2,p.y+h/2,p.z);
    DrawLine3D(a,b,c);DrawLine3D(b,d,c);DrawLine3D(d,e,c);DrawLine3D(e,a,c);
}
static void component_box(Vector3 center,Vector3 size,Color color,float alpha){
    DrawCubeV(center,size,opacity(color,.045f*alpha));
    DrawCubeWiresV(center,size,opacity(color,.82f*alpha));
}
/* The Pi's parts: the body follows the stage intensity, the header pins only
 * the overall opacity, and the pulsing indicator is the only moving part. */
enum { PI_BODY=1,PI_PINS=2,PI_LIVE=4 };
static LabStatic pi_body,pi_pins;
static void pi_geometry(double t,float alpha,float intensity,bool active,int parts){
    /* Package/connector layout follows the official Pi 5 mechanical drawing.
     * This is a visual reference model; it is not a fabrication CAD export. */
    Vector3 p=node_position(SYS_PI);
    Color c=opacity(mint,intensity);
    if(parts&PI_BODY){
    loop_xy(p,85,56,c);loop_xy(Vector3Add(p,v3(0,0,1.6f)),85,56,c);
    for(int ix=0;ix<2;ix++)for(int iy=0;iy<2;iy++){
        Vector3 center=Vector3Add(p,v3(ix?19:-39,iy?24.5f:-24.5f,1.7f));
        for(int j=0;j<24;j++){
            float a=j*2*PI/24,b=(j+1)*2*PI/24;
            DrawLine3D(Vector3Add(center,v3(1.35f*cosf(a),1.35f*sinf(a),0)),Vector3Add(center,v3(1.35f*cosf(b),1.35f*sinf(b),0)),c);
        }
    }
    const Vector3 chips[]={{-9.5f,10.5f,2.8f},{-10,-5.5f,2.7f},{15.5f,6.5f,2.8f},{-30.5f,14,2.5f},{-16,-20,2.3f}};
    const Vector3 sizes[]={{14.5f,14.5f,2.4f},{17,12,2.2f},{12,12,2.4f},{10,12,1.8f},{7,4,1.4f}};
    for(int i=0;i<5;i++){
        Vector3 chip=Vector3Add(p,chips[i]);component_box(chip,sizes[i],mint,intensity);
        if(i<3)for(int side=0;side<4;side++)for(int lead=0;lead<8;lead++){
            float along=(lead-3.5f)*1.4f;Vector3 a=side<2?v3((side?1:-1)*sizes[i].x*.5f,along,0):v3(along,(side==3?1:-1)*sizes[i].y*.5f,0);
            Vector3 b=Vector3Scale(a,1.12f);DrawLine3D(Vector3Add(chip,a),Vector3Add(chip,b),opacity(mint,.35f*intensity));
        }
    }
    /* Pi 5: two USB stacks and Ethernet on +X; USB-C and two micro-HDMI
     * sockets on -Y, two MIPI FFC connectors, PCIe FFC, and power button. */
    const Vector3 ports[]={{36,19,9},{36,.5f,9},{36,-18.5f,8.6f},{-31.3f,-27,3.6f},{-16.7f,-27,3.1f},{-3.3f,-27,3.1f},{7,-14,2.7f},{14.2f,-14,2.7f},{-40.8f,2,2.7f},{-42,-11,2.4f}};
    const Vector3 portsize[]={{19,14,14.8f},{19,14,14.8f},{21,16,13.8f},{9,7,3.8f},{7.5f,6,2.8f},{7.5f,6,2.8f},{2.3f,17,2.2f},{2.3f,17,2.2f},{2.2f,13,2.2f},{2.4f,4,1.6f}};
    for(int i=0;i<10;i++){
        Vector3 center=Vector3Add(p,ports[i]);component_box(center,portsize[i],mint,intensity);
        if(i<2)for(int slot=0;slot<2;slot++){
            Vector3 mouth=Vector3Add(center,v3(portsize[i].x*.5f+.03f,0,(slot?1:-1)*3.5f));
            DrawCubeWiresV(mouth,v3(.1f,11,3.6f),opacity(cyan,.65f*intensity));
        }
    }
    Vector3 header=Vector3Add(p,v3(-10.37f,24.5f,3.2f));
    component_box(header,v3(51,5.4f,3.2f),mint,intensity);
    }
    if(parts&PI_PINS){
    for(int pin=1;pin<=40;pin++){
        Vector3 top=system_scene_gpio_pin(pin),base=top;base.z=p.z+4.8f;
        DrawCylinderEx(base,top,.28f,.28f,4,opacity(gold,alpha*.78f));
        DrawCubeWiresV(Vector3Add(base,v3(0,0,-1.5f)),v3(.75f,.75f,2),opacity(gold,alpha*.5f));
    }
    DrawSphere(Vector3Add(system_scene_gpio_pin(1),v3(-1.5f,-1.6f,0)),.7f,opacity(gold,alpha));
    }
    if(active&&(parts&PI_LIVE)){
        float pulse=.5f+.5f*(.5f+.5f*sinf((float)t*8));
        DrawSphere(Vector3Add(p,v3(-39,-16,2)),.65f,opacity(mint,pulse));
        for(int i=0;i<4;i++)loop_xy(Vector3Add(p,v3(-9.5f,10.5f,4.2f+i*.22f)),16+i*2,16+i*2,opacity(cyan,(1-i*.2f)*.28f));
    }
}
/* The Pi 3B+ of the second display (real layout only), drawn as the Pi 5 above: the board, its holes and
 * header where the Pi 5 has them, its ports and chips after the Raspberry Pi 3 Model B+ mechanical drawing
 * (85 x 56 mm; holes 58 x 49 mm apart; two USB stacks and the Ethernet jack on +X; micro-USB power, HDMI and
 * the audio jack on -Y at 10.6, 32 and 53.5 mm from the left edge); the chips are placed approximately. */
static LabStatic pi3_body;
static void pi3_geometry(void){
    Vector3 p=real_pi3;Color c=mint;
    loop_xy(p,85,56,c);loop_xy(Vector3Add(p,v3(0,0,1.6f)),85,56,c);
    for(int ix=0;ix<2;ix++)for(int iy=0;iy<2;iy++){
        Vector3 center=Vector3Add(p,v3(ix?19:-39,iy?24.5f:-24.5f,1.7f));
        for(int j=0;j<24;j++){
            float a=j*2*PI/24,b=(j+1)*2*PI/24;
            DrawLine3D(Vector3Add(center,v3(1.35f*cosf(a),1.35f*sinf(a),0)),Vector3Add(center,v3(1.35f*cosf(b),1.35f*sinf(b),0)),c);
        }
    }
    /* BCM2837B0 under its heat spreader, the LAN7515 USB/Ethernet chip, the wireless module's shield */
    const Vector3 chips[]={{-14,4,2.8f},{17,-1,2.2f},{-33,10,2.4f}};
    const Vector3 sizes[]={{14,14,1.8f},{9,9,1.2f},{10,12,1.6f}};
    for(int i=0;i<3;i++)component_box(Vector3Add(p,chips[i]),sizes[i],mint,1);
    /* two USB stacks and Ethernet on +X; micro-USB, HDMI, audio on -Y; the camera and display FFC connectors */
    const Vector3 ports[]={{36,19,9},{36,1,9},{36,-17.75f,8.25f},{-31.9f,-26,2.9f},{-10.5f,-23,4.9f},{11,-21.5f,4.6f},{2.5f,-16,4.4f},{-41,0,4.4f}};
    const Vector3 portsize[]={{17.5f,13.1f,15.6f},{17.5f,13.1f,15.6f},{21,16,13.5f},{7.6f,5.6f,2.6f},{15,11.5f,6.5f},{7,12.5f,6},{2.5f,22,5.5f},{2.5f,22,5.5f}};
    for(int i=0;i<8;i++){
        Vector3 center=Vector3Add(p,ports[i]);component_box(center,portsize[i],mint,1);
        if(i<2)for(int slot=0;slot<2;slot++){
            Vector3 mouth=Vector3Add(center,v3(portsize[i].x*.5f+.03f,0,(slot?1:-1)*3.5f));
            DrawCubeWiresV(mouth,v3(.1f,11,3.6f),opacity(cyan,.65f));
        }
    }
    component_box(Vector3Add(p,v3(-10.37f,24.5f,3.2f)),v3(51,5.4f,3.2f),mint,1);
    for(int pin=1;pin<=40;pin++){
        Vector3 top=Vector3Add(system_scene_gpio_pin(pin),Vector3Subtract(real_pi3,node_position(SYS_PI))),base=top;base.z=p.z+4.8f;
        DrawCylinderEx(base,top,.28f,.28f,4,opacity(gold,.78f));
    }
}
static void pi3_proxy(float alpha,bool active){
    Vector3 p=real_pi3;
    if(!lab_view_box(Vector3Add(p,v3(-52,-36,-3)),Vector3Add(p,v3(52,36,20))))return;
    rlDisableDepthMask();
    if(pi3_body.vao)lab_static_draw(&pi3_body,MatrixIdentity(),WHITE,alpha*(active?.95f:.46f),LAB_STATIC_ALL);
    else pi3_geometry();
    rlDrawRenderBatchActive();rlEnableDepthMask();
}
static void pi_proxy(double t,float alpha,bool active){
    Vector3 p=node_position(SYS_PI);float intensity=alpha*(active?.95f:.46f);
    if(real_layout)pi3_proxy(alpha,active);
    if(!lab_view_box(Vector3Add(p,v3(-52,-36,-3)),Vector3Add(p,v3(52,36,20))))return;
    rlDisableDepthMask();
    if(tune.static_parts&&pi_body.vao&&pi_pins.vao){
        lab_static_draw(&pi_body,MatrixIdentity(),WHITE,intensity,LAB_STATIC_ALL);
        lab_static_draw(&pi_pins,MatrixIdentity(),WHITE,alpha,LAB_STATIC_ALL);
        pi_geometry(t,alpha,intensity,active,PI_LIVE);
    }else pi_geometry(t,alpha,intensity,active,PI_BODY|PI_PINS|PI_LIVE);
    rlDrawRenderBatchActive();rlEnableDepthMask();
}
/* The adapter's parts. Only the LED bodies and their glow follow the signal;
 * the rest is fixed apart from opacity and the seating lift. */
enum { DAC_SOCKET=1,DAC_MODEL=2,DAC_EDGES=4,DAC_LED_BODY=8,DAC_LED_TERMINALS=16,DAC_LED_GLOW=32,DAC_RESISTORS=64,DAC_ALL=127 };
static LabStatic dac_socket,dac_edges,dac_small,led_body,led_glow[3];
static Color led_hue(int channel){return channel==0?(Color){255,60,70,255}:channel==1?(Color){68,255,117,255}:(Color){74,142,255,255};}
static float led_duty(const LabSnapshot*s,const VgaLed*led){
    float duty=s->vga.valid?s->vga.duty[led->channel][led->bit]:0;
    if(s->vga.inspect_active)duty=vga_signal_led_on(led->channel,led->bit,&s->vga)?1:0;
    return duty;
}
static void led_lens(Vector3 center,Color hue,float glow){
    Vector3 lens=Vector3Add(center,v3(0,0,.42f));
    DrawSphere(lens,.58f,opacity(hue,glow*.95f));
    DrawSphere(lens,1.6f,opacity(hue,glow*.16f));
    DrawSphere(Vector3Add(lens,v3(0,0,.18f)),.30f,opacity((Color){255,250,234,255},glow));
}
/* The HD15 connector model (167,636 triangles, drawn at 2.6 % opacity) with
 * its corners merged on a grid of system.ghost_cell_mm millimetres: each
 * cell's corners become their mean and triangles that collapse are left out
 * (0.2 mm: 40,138 triangles). Coincident surfaces are kept, so stacked walls
 * still add up. Drawn with DrawModelEx's own transform and colour arithmetic. */
static Mesh ghost;static float ghost_built;
static bool ghost_mesh(float cell){
    if(ghost_built==cell)return ghost.vertexCount>0;
    if(ghost.vertexCount){UnloadMesh(ghost);memset(&ghost,0,sizeof(ghost));}
    ghost_built=cell;
    if(!vga_socket_model.meshCount)return false;
    int total=0;for(int m=0;m<vga_socket_model.meshCount;m++)total+=vga_socket_model.meshes[m].vertexCount;
    int capacity=1;while(capacity<2*total)capacity<<=1;
    long long *keys=malloc((size_t)capacity*sizeof(*keys));int *slot=malloc((size_t)capacity*sizeof(int)),*id=malloc((size_t)total*sizeof(int));
    double *sum=calloc((size_t)total*4,sizeof(double));
    if(!keys||!slot||!id||!sum){free(keys);free(slot);free(id);free(sum);return false;}
    for(int i=0;i<capacity;i++)slot[i]=-1;
    int clusters=0,n=0;
    for(int m=0;m<vga_socket_model.meshCount;m++){
        const Mesh*mesh=&vga_socket_model.meshes[m];
        for(int v=0;v<mesh->vertexCount;v++,n++){
            const float*p=mesh->indices?NULL:&mesh->vertices[3*v];if(!p){free(keys);free(slot);free(id);free(sum);return false;}
            long long ix=(long long)floorf(p[0]/cell)+(1<<20),iy=(long long)floorf(p[1]/cell)+(1<<20),iz=(long long)floorf(p[2]/cell)+(1<<20);
            long long key=(ix<<42)|(iy<<21)|iz;unsigned long long h=(unsigned long long)key*0x9E3779B97F4A7C15ull;int at=(int)(h>>40)&(capacity-1);
            while(slot[at]>=0&&keys[at]!=key)at=(at+1)&(capacity-1);
            if(slot[at]<0){slot[at]=clusters++;keys[at]=key;}
            int c=slot[at];id[n]=c;sum[4*c]+=p[0];sum[4*c+1]+=p[1];sum[4*c+2]+=p[2];sum[4*c+3]+=1;
        }
    }
    bool fits=clusters<=65535;
    float*vertices=fits?malloc((size_t)clusters*3*sizeof(float)):NULL;unsigned short*indices=fits?malloc((size_t)total*sizeof(unsigned short)):NULL;
    int kept=0;
    if(vertices&&indices){
        for(int c=0;c<clusters;c++)for(int k=0;k<3;k++)vertices[3*c+k]=(float)(sum[4*c+k]/sum[4*c+3]);
        for(int t=0;t+2<total;t+=3){
            int a=id[t],b=id[t+1],c=id[t+2];if(a==b||b==c||a==c)continue;
            indices[3*kept]=(unsigned short)a;indices[3*kept+1]=(unsigned short)b;indices[3*kept+2]=(unsigned short)c;kept++;
        }
    }
    free(keys);free(slot);free(id);free(sum);
    if(!kept){free(vertices);free(indices);return false;}
    ghost.vertexCount=clusters;ghost.triangleCount=kept;ghost.vertices=vertices;ghost.indices=indices;
    ghost.texcoords=calloc((size_t)clusters*2,sizeof(float));
    UploadMesh(&ghost,false);
    printf("Connector model: %d triangles on a %.2f mm grid (system.ghost_cell_mm), %d corners\n",kept,cell,clusters);
    return true;
}
static void ghost_draw(Vector3 position,Color tint){
    /* DrawModelEx(model,position,{0,0,1},180,{1,1,1},tint), one mesh. */
    Matrix transform=MatrixMultiply(vga_socket_model.transform,MatrixMultiply(MatrixMultiply(MatrixScale(1,1,1),MatrixRotate((Vector3){0,0,1},180*DEG2RAD)),MatrixTranslate(position.x,position.y,position.z)));
    Material*m=&vga_socket_model.materials[vga_socket_model.meshMaterial[0]];Color base=m->maps[MATERIAL_MAP_DIFFUSE].color;
    m->maps[MATERIAL_MAP_DIFFUSE].color=(Color){(unsigned char)(((int)base.r*(int)tint.r)/255),(unsigned char)(((int)base.g*(int)tint.g)/255),(unsigned char)(((int)base.b*(int)tint.b)/255),(unsigned char)(((int)base.a*(int)tint.a)/255)};
    Material drawn=*m;if(tune.flat)drawn.shader=lab_flat_shader(false);
    DrawMesh(ghost,drawn,transform);
    m->maps[MATERIAL_MAP_DIFFUSE].color=base;
}
static void dac_geometry(const LabSnapshot*s,float alpha,float lift,int layer,int parts){
    /* Female housing meets all forty native plated pads; no inter-board wire. */
    Vector3 middle=system_scene_dac_point(v3(-8.636f,-5.842f,lift-2.1f));
    if(parts&DAC_SOCKET){
    component_box(middle,v3(51,5.4f,3.4f),mint,alpha);
    for(int pin=1;pin<=40;pin++){
        Vector3 top=system_scene_gpio_pin(pin);top.z+=lift;
        DrawCubeWiresV(Vector3Add(top,v3(0,0,-1.3f)),v3(1.35f,1.35f,2.6f),opacity(gold,.52f*alpha));
    }
    }
    /* Actual C62 STEP, extracted from Models/3 in binary_dac.PcbDoc.
     * Native model placement is +90degZ and +6.3mmZ; the DAC mount adds
     * another +90deg. MODEL.2D origin differs slightly from pad origin. */
    Vector3 connector=system_scene_dac_point(v3(12.145096f,-3.815536f,6.3f+lift));
    if((parts&DAC_MODEL)&&vga_socket_model.meshCount){
        if(tune.ghost_cell>0&&ghost_mesh(tune.ghost_cell))ghost_draw(connector,opacity(mint,alpha*.026f));
        else DrawModelEx(vga_socket_model,connector,v3(0,0,1),180,v3(1,1,1),opacity(mint,alpha*.026f));
    }
    if(parts&DAC_EDGES)for(int i=0;i<vga_socket_edge_count;i+=2){
        Vector3 a=vga_socket_edges[i],b=vga_socket_edges[i+1];
        a=Vector3Add(connector,v3(-a.x,-a.y,a.z));b=Vector3Add(connector,v3(-b.x,-b.y,b.z));
        DrawLine3D(a,b,opacity(ink,alpha*.45f));
        if(i%8000==7998)lab_static_collect(); /* only acts while a set is being recorded */
    }
    if(layer==2)return;
    if(parts&(DAC_LED_BODY|DAC_LED_TERMINALS|DAC_LED_GLOW))for(int i=0;i<18;i++){
        const VgaLed*led=&vga_leds[i];Vector3 center=system_scene_dac_point(v3(led->x,led->y,.60f+lift));
        Color hue=led_hue(led->channel);
        float duty=parts&(DAC_LED_BODY|DAC_LED_GLOW)?led_duty(s,led):0;
        /* Display-only exposure response makes the small die readable against
         * copper. Scope values retain the original linear electrical duty. */
        float emission=sqrtf(clamp01(duty));
        /* 0603 body: 1.6 x 0.8 x 0.75mm. Its two terminals remain visible.
         * Per-frame luminance is the sampled GPIO duty, not fake slow PWM. */
        if(parts&DAC_LED_BODY){
            DrawCubeV(center,v3(1.6f,.8f,.75f),opacity(hue,alpha*(.035f+.6f*emission)));
            DrawCubeWiresV(center,v3(1.6f,.8f,.75f),opacity(hue,alpha*(.16f+.84f*emission)));
        }
        if(parts&DAC_LED_TERMINALS)for(int end=0;end<2;end++)DrawCubeWiresV(Vector3Add(center,v3(end?.64f:-.64f,0,-.12f)),v3(.32f,.9f,.45f),opacity(ink,.5f*alpha));
        if((parts&DAC_LED_GLOW)&&duty>.001f)led_lens(center,hue,alpha*emission);
    }
    /* Tiny native 0402 DAC resistors and 0603 LED-limiting resistors. */
    const PcbBoard*b=&boards[3];
    if(parts&DAC_RESISTORS)for(int i=0;i<b->component_count;i++){
        const PcbComponent*c=&b->components[i];
        if(!strstr(c->footprint,"RESC"))continue;
        bool small=strstr(c->footprint,"1005")!=NULL;
        Vector3 at=system_scene_dac_point(v3(c->x,c->y,(small?.42f:.52f)+lift));
        DrawCubeWiresV(at,small?v3(.5f,1,.4f):v3(.9f,1.6f,.55f),opacity(ink,alpha*.4f));
    }
}
static void bake_parts(void){
    if(real_layout){lab_static_begin();pi3_geometry();pi3_body=lab_static_end();}
    lab_static_begin();pi_geometry(0,1,1,false,PI_BODY);pi_body=lab_static_end();
    lab_static_begin();pi_geometry(0,1,1,false,PI_PINS);pi_pins=lab_static_end();
    lab_static_begin();dac_geometry(NULL,1,0,2,DAC_SOCKET);dac_socket=lab_static_end();
    lab_static_begin();dac_geometry(NULL,1,0,2,DAC_EDGES);dac_edges=lab_static_end();
    lab_static_begin();dac_geometry(NULL,1,0,0,DAC_LED_TERMINALS|DAC_RESISTORS);dac_small=lab_static_end();
    /* One LED body in white around the origin, tinted and placed per LED; one lit lens per colour. */
    lab_static_begin();DrawCubeV(v3(0,0,0),v3(1.6f,.8f,.75f),WHITE);DrawCubeWiresV(v3(0,0,0),v3(1.6f,.8f,.75f),WHITE);led_body=lab_static_end();
    for(int channel=0;channel<3;channel++){lab_static_begin();led_lens(v3(0,0,0),led_hue(channel),1);led_glow[channel]=lab_static_end();}
}
/* The Pi 3B+'s adapter (real layout only): the same board seated on its header, its copper at the exploded
 * heights, its edge, socket, resistors and HD15; its LEDs stay dark (the samples are the Pi 5's). */
static void second_adapter(float alpha,float lift){
    Vector3 off=pi3_offset();off.z+=lift;
    Vector3 p=Vector3Add(node_position(SYS_DAC),off);
    if(alpha<=0||!lab_view_box(Vector3Subtract(p,v3(45,45,10)),Vector3Add(p,v3(45,45,30))))return;
    const PcbBoard*b=&boards[3];Matrix shift=MatrixTranslate(off.x,off.y,off.z);
    static LabDetail small_state;
    bool small=boards_far_ready&&lab_view_small(&small_state,lab_view_pixels_per_mm(p),tune.lod_px);
    rlDisableBackfaceCulling();rlDisableDepthMask();
    Material drawn=material;if(tune.flat)drawn.shader=lab_flat_shader(false);
    for(int l=0;l<b->layer_count;l++){
        const PcbLayer*part=&b->layers[l];if(!part->copper)continue;
        Matrix transform=board_turn(SYS_DAC);transform.m12=p.x;transform.m13=p.y;transform.m14=p.z+copper_z(b,l,true);
        const PcbLayer*source=small?&boards_far[3][l]:part;
        for(int g=0;g<PCB_GROUPS;g++){
            if(g==PCB_BASE||g==PCB_DRILL||g==PCB_SILK||!source->uploaded[g])continue;
            material.maps[MATERIAL_MAP_DIFFUSE].color=opacity(part->color,alpha*(g==PCB_POUR?.10f:.48f));
            DrawMesh(source->mesh[g],drawn,transform);
        }
    }
    if(board_baked[3].edge.vao)lab_static_draw(&board_baked[3].edge,shift,WHITE,.52f*alpha,LAB_STATIC_LINES);
    Vector3 connector=Vector3Add(system_scene_dac_point(v3(12.145096f,-3.815536f,6.3f)),off);
    if(vga_socket_model.meshCount&&!((int)lab_quality("debug.skip_parts",0)&2048)){
        if(tune.ghost_cell>0&&ghost_mesh(tune.ghost_cell))ghost_draw(connector,opacity(mint,alpha*.026f));
        else DrawModelEx(vga_socket_model,connector,v3(0,0,1),180,v3(1,1,1),opacity(mint,alpha*.026f));
    }
    if(dac_socket.vao&&dac_edges.vao&&dac_small.vao){
        lab_static_draw(&dac_socket,shift,WHITE,alpha,LAB_STATIC_ALL);
        lab_static_draw(&dac_edges,shift,WHITE,alpha,LAB_STATIC_LINES);
        lab_static_draw(&dac_small,shift,WHITE,alpha,LAB_STATIC_LINES);
    }
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}
static void dac_components(const LabSnapshot*s,double t,float alpha,int layer){
    if(real_layout)second_adapter(alpha*adapter_visibility(t),adapter_lift(t));
    alpha*=adapter_visibility(t);if(alpha<=0||layer>2)return;
    float lift=adapter_lift(t);
    if(!lab_view_box(dac_box.min,Vector3Add(dac_box.max,v3(0,0,lift))))return;
    if(s->vga.valid||s->vga.inspect_active)drawn_moving=true; /* its LEDs follow the VGA samples */
    rlDisableDepthMask();
    bool baked=tune.static_parts&&dac_socket.vao&&dac_edges.vao&&dac_small.vao&&led_body.vao&&led_glow[0].vao&&led_glow[1].vao&&led_glow[2].vao;
    if(!baked)dac_geometry(s,alpha,lift,layer,DAC_ALL);
    else{
        /* The socket model first: it always reached the screen before the batched parts. */
        Matrix raised=MatrixTranslate(0,0,lift);
        if(!((int)lab_quality("debug.skip_parts",0)&2048))dac_geometry(s,alpha,lift,2,DAC_MODEL); /* 2048: measurement only */
        lab_static_draw(&dac_socket,raised,WHITE,alpha,LAB_STATIC_ALL);
        lab_static_draw(&dac_edges,raised,WHITE,alpha,LAB_STATIC_LINES);
        if(layer!=2){
            for(int i=0;i<18;i++){
                const VgaLed*led=&vga_leds[i];Vector3 center=system_scene_dac_point(v3(led->x,led->y,.60f+lift));
                float duty=led_duty(s,led),emission=sqrtf(clamp01(duty));Matrix at=MatrixTranslate(center.x,center.y,center.z);
                lab_static_draw(&led_body,at,led_hue(led->channel),alpha*(.035f+.6f*emission),LAB_STATIC_TRIANGLES);
                lab_static_draw(&led_body,at,led_hue(led->channel),alpha*(.16f+.84f*emission),LAB_STATIC_LINES);
                if(duty>.001f)lab_static_draw(&led_glow[led->channel],at,WHITE,alpha*emission,LAB_STATIC_TRIANGLES);
            }
            lab_static_draw(&dac_small,raised,WHITE,alpha,LAB_STATIC_LINES);
        }
    }
    rlDrawRenderBatchActive();rlEnableDepthMask();
}
static Camera3D orbit_camera(Vector3 target,float distance,float azimuth,float elevation,float fov){
    return(Camera3D){.position=Vector3Add(target,v3(distance*cosf(elevation)*cosf(azimuth),distance*cosf(elevation)*sinf(azimuth),distance*sinf(elevation))),.target=target,.up={0,0,1},.fovy=fov,.projection=CAMERA_PERSPECTIVE};
}
static Camera3D blend_camera(Camera3D a,Camera3D b,float t){
    return(Camera3D){.position=Vector3Lerp(a.position,b.position,t),.target=Vector3Lerp(a.target,b.target,t),.up=Vector3Normalize(Vector3Lerp(a.up,b.up,t)),.fovy=a.fovy+(b.fovy-a.fovy)*t,.projection=CAMERA_PERSPECTIVE};
}
static Camera3D blend_focus_camera(Camera3D a,Camera3D b,float t){
    if(t<=0)return a;if(t>=1)return b;
    /* Interpolate a view direction and positive distance around the moving
     * target. Linear eye interpolation can pass through the target when a
     * visitor selects another board from the opposite side of the assembly. */
    Vector3 da=Vector3Subtract(a.position,a.target),db=Vector3Subtract(b.position,b.target);
    float ra=fmaxf(.01f,Vector3Length(da)),rb=fmaxf(.01f,Vector3Length(db));
    float aa=atan2f(da.y,da.x),ab=atan2f(db.y,db.x);
    float delta=remainderf(ab-aa,2*PI),az=aa+delta*t;
    float ea=asinf(Clamp(da.z/ra,-1,1)),eb=asinf(Clamp(db.z/rb,-1,1)),el=ea+(eb-ea)*t;
    float radius=expf(logf(ra)+(logf(rb)-logf(ra))*t);
    Camera3D c=blend_camera(a,b,t);
    c.position=Vector3Add(c.target,v3(radius*cosf(el)*cosf(az),radius*cosf(el)*sinf(az),radius*sinf(el)));
    return c;
}
static Camera3D board_camera(int stage,double t,const LabSnapshot*s){
    Vector3 p=node_position(stage);float distance=210,elevation=1.02f;
    if(stage==SYS_SENSOR){ /* board3d lane: nearer (the digits and traces read on the CRT), a sweep from left to right across the
                            * board's front through the whole stage, which plays slower (system.sensor_time_scale) */
        float elapsed=(float)(t-lab_system_stage_begin(stage));
        return orbit_camera(Vector3Add(p,v3(0,-10,2)),lab_quality("system.sensor_camera_mm",185),-2.10f+elapsed*(1.06f/14),.98f,42);
    }
    if(stage==SYS_RFID){int module=(s->move_to/16)*4+(s->move_to%8)/2;p=full_board_module_center(module);distance=255;elevation=1.12f;}
    if(stage==SYS_DAC){float close=ease((float)(t-66)/2);p=Vector3Lerp(Vector3Lerp(node_position(SYS_PI),p,.42f),p,close);distance=181*(1-close+close/1.3f);elevation=1.10f;}
    if(stage==SYS_PI){distance=185;elevation=.76f;}
    p.z+=3;
    float elapsed=(float)(t-lab_system_stage_begin(stage));
    float az=-1.84f+elapsed*(stage==SYS_DAC?.018f:.040f);
    return orbit_camera(p,distance,az,elevation,42);
}
/* The CRT seen square on, from this far in front of its glass; at crt_fill_distance the glass fills
 * the canvas's height (the end of the show's fly-in). */
static Camera3D crt_front(float distance){
    CrtScreen screen=crt_model_screen(node_position(SYS_CRT),1,0);
    return(Camera3D){.position=Vector3Add(screen.center,Vector3Scale(screen.normal,distance)),.target=screen.center,.up=screen.up,.fovy=42,.projection=CAMERA_PERSPECTIVE};
}
static float crt_fill_distance(void){
    CrtScreen screen=crt_model_screen(node_position(SYS_CRT),1,0);
    float fov=42;
    return screen.height*.5f/tanf(fov*DEG2RAD*.5f);
}
/* The talk's three fixed views (system_scene.h): the overview of 4-8 s, and the CRT from 850 mm and
 * filling the canvas. They need nothing loaded. The real layout's overview frames it from White's side. */
Camera3D system_scene_pose(int pose){
    if(pose==SYSTEM_POSE_CRT_FRONT)return crt_front(850);
    if(pose==SYSTEM_POSE_CRT_FILL)return crt_front(crt_fill_distance());
    /* The real layout's overview: from White's side with a longer lens (the board less skewed), every board and
     * both CRTs in the lower right, the upper left left free for the title's and the finale's words. */
    if(real_layout)return orbit_camera(v3(-420,535,300),3400,-PI/2,.95f,34);
    return orbit_camera(v3(720,15,105),2300,-1.78f,.81f,45);
}
Camera3D system_scene_pose_blend(Camera3D a,Camera3D b,float t){return blend_focus_camera(a,b,t);}
Camera3D system_scene_camera(const LabSnapshot*s,int w,int h,float ox,float oy,float zoom){
    (void)w;(void)h;double t=lab_system_clamp(s->phase_time,0,LAB_SYSTEM_SECONDS);
    Camera3D c;
    Camera3D overview=system_scene_pose(SYSTEM_POSE_OVERVIEW);
    if(t<4)c=blend_camera(full_board_end_camera(1600,1030,0,0,1,s),overview,ease((float)t/3.5f));
    else if(t<8)c=overview;
    else if(t<110){
        int stage=lab_system_stage(t);double begin=lab_system_stage_begin(stage);
        c=board_camera(stage,t,s);
        if(t<begin+2)c=blend_camera(stage==SYS_CHESS?overview:board_camera(stage-1,begin,s),c,ease((float)(t-begin)/2));
    }else{
        float finish_distance=crt_fill_distance();
        double enter=lab_system_ease((t-113)/7.5);
        float distance=850+(finish_distance-850)*(float)enter;
        Camera3D front=crt_front(distance);
        // Front approach settles before the final optical zoom; no roll remains
        // at the instant the frozen render fills the entire4:3canvas.
        c=t<113?blend_camera(board_camera(SYS_DAC,110,s),front,ease((float)(t-110)/3)):front;
    }
    if(talk_options.camera_on)c=talk_options.camera; /* a talk page's own camera; the hand's orbit below still applies */
    if(focus_selection>=0){
        /* A resume can interrupt entry before it reaches the selected board.
         * Return from that actual intermediate pose, not from full focus. */
        if(focus_mode==FOCUS_ENTER&&!s->paused&&focus_last_valid){
            focus_origin=focus_last_base;focus_return_scale=fmaxf(focus_blend,.000001f);focus_mode=FOCUS_RETURN;
        }else if(focus_mode!=FOCUS_ENTER&&s->paused&&!focus_was_paused&&focus_last_valid){
            /* Pausing a return freezes its current base pose. Manual orbit
             * and pan are still applied below/by the shared camera control. */
            focus_origin=focus_last_base;focus_mode=FOCUS_HOLD;
        }else if(focus_mode==FOCUS_HOLD&&!s->paused){
            focus_return_scale=fmaxf(focus_blend,.000001f);focus_mode=FOCUS_RETURN;
        }
        Camera3D selected=system_scene_focus_camera(s,focus_selection,0,0,1);
        if(focus_mode==FOCUS_ENTER)c=blend_focus_camera(focus_origin,selected,focus_blend);
        else if(focus_mode==FOCUS_RETURN)c=blend_focus_camera(c,focus_origin,Clamp(focus_blend/focus_return_scale,0,1));
        else if(focus_mode==FOCUS_HOLD)c=focus_origin;
        else c=blend_focus_camera(c,selected,focus_blend);
        focus_last_base=c;focus_last_valid=true;focus_was_paused=s->paused;
        if(focus_mode==FOCUS_ENTER&&focus_blend>=1)focus_mode=FOCUS_AUTOMATIC;
    }
    Vector3 d=Vector3Subtract(c.position,c.target);float length=Vector3Length(d);
    float az=atan2f(d.y,d.x)+ox,el=asinf(d.z/fmaxf(length,.01f));el=Clamp(el+oy,-1.4f,1.48f);
    if(fabsf(ox)+fabsf(oy)+fabsf(zoom-1)>.00001f)c.position=Vector3Add(c.target,v3(length*zoom*cosf(el)*cosf(az),length*zoom*cosf(el)*sinf(az),length*zoom*sinf(el)));
    return c;
}
const char *system_scene_selection_name(int selection){
    if(selection>=SYS_COUNT&&selection<SYS_COUNT+16)return TextFormat("RFID / CHAIN %d / BOARD %d",(selection-SYS_COUNT)/4+1,(selection-SYS_COUNT)%4+1);
    return selection>=0&&selection<SYS_COUNT?lab_system_nodes[selection].name:"SYSTEM OVERVIEW";
}
static BoundingBox assembly_bounds(int id){
    Vector3 p;float sx=112,sy=112,lo=-7,hi=23;
    if(id>=SYS_COUNT){p=full_board_module_center(id-SYS_COUNT);sx=106;sy=106;hi=49;}
    else{
        p=node_position(id);
        if(id==SYS_RFID){sx=445;sy=445;hi=55;}
        else if(id==SYS_PI){sx=96;sy=68;lo=-4;hi=21;}
        else if(id==SYS_DAC){sx=87;sy=64;lo=-5;hi=18;}
        else if(id==SYS_CRT){sx=480;sy=480;lo=-8;hi=440;}
    }
    return(BoundingBox){Vector3Add(p,v3(-sx/2,-sy/2,lo)),Vector3Add(p,v3(sx/2,sy/2,hi))};
}
Camera3D system_scene_focus_camera(const LabSnapshot*s,int id,float ox,float oy,float zoom){
    if(id<0||id>=SYS_COUNT+16)id=SYS_RFID;
    Camera3D c;
    if(id>=SYS_COUNT){Vector3 p=full_board_module_center(id-SYS_COUNT);p.z+=10;c=orbit_camera(p,235,-1.65f,.86f,42);}
    else if(id==SYS_RFID)c=orbit_camera(v3(0,0,15),800,-1.65f,.85f,42);
    else if(id==SYS_CRT){CrtScreen screen=crt_model_screen(node_position(SYS_CRT),1,0);c=(Camera3D){Vector3Add(screen.center,Vector3Scale(screen.normal,850)),screen.center,screen.up,42,CAMERA_PERSPECTIVE};}
    else c=board_camera(id,lab_system_stage_begin(id)+5,s);
    Vector3 d=Vector3Subtract(c.position,c.target);float r=Vector3Length(d),az=atan2f(d.y,d.x)+ox,el=Clamp(asinf(d.z/r)+oy,-1.4f,1.48f);r*=zoom;
    c.position=Vector3Add(c.target,v3(r*cosf(el)*cosf(az),r*cosf(el)*sinf(az),r*sinf(el)));return c;
}
static Rectangle system_viewport(double t,int w,int h){
    float reveal=ease((float)t/4);Rectangle start=full_board_end_viewport(w,1030);start.y+=96;
    return(Rectangle){start.x*(1-reveal),start.y*(1-reveal),start.width+(w-start.width)*reveal,start.height+(h-start.height)*reveal};
}
static RenderTexture2D gather_grid,gather_rows;static Shader gather;static int gather_mode=-1;static bool gather_tried;
/* A mipmapped copy of the frozen tree picture. The CRT glass shows that picture
 * about 7x minified in the overview, where sampling the full-size texture costs
 * 3.6 % of the GPU's frame (DRM, 104-113 s). Used only while the glass is under
 * system.glass_mips_px pixels wide; the fly-in and the final frame keep the
 * original texture. */
static RenderTexture2D glass_mips;static bool glass_ready;
void system_scene_glass_picture(Texture2D picture){
    glass_ready=false;
    if(lab_quality("system.glass_mips_px",0)<=0||!picture.id)return;
    if(!glass_mips.id||glass_mips.texture.width!=picture.width||glass_mips.texture.height!=picture.height){
        if(glass_mips.id)UnloadRenderTexture(glass_mips);glass_mips=lab_color_target(picture.width,picture.height);
    }
    if(!glass_mips.id)return;
    BeginTextureMode(glass_mips);rlDisableColorBlend();
    DrawTexturePro(picture,(Rectangle){0,0,(float)picture.width,-(float)picture.height},(Rectangle){0,0,(float)picture.width,(float)picture.height},(Vector2){0,0},0,WHITE);
    rlDrawRenderBatchActive();rlEnableColorBlend();EndTextureMode();
    GenTextureMipmaps(&glass_mips.texture);SetTextureFilter(glass_mips.texture,TEXTURE_FILTER_TRILINEAR);glass_ready=true;
}
bool system_scene_scope_gather(RenderTexture2D source,Image *grid,Image *rows){
    if(source.texture.width!=1600||source.texture.height!=1200)return false;
    if(!gather_tried){
        gather_tried=true;
        gather=LoadShaderFromMemory(NULL,
            "#version 330\n"
            "uniform sampler2D texture0;uniform int mode;out vec4 finalColor;\n"
            "void main(){ivec2 o=ivec2(gl_FragCoord.xy);int h=textureSize(texture0,0).y;\n"
            /* image row y is texture row h-1-y */
            "ivec2 at=mode==0?ivec2(3+6*o.x,h-1-(3+6*o.y)):ivec2(o.x,h-1-(o.y<15?40+80*o.y:600));\n"
            "finalColor=texelFetch(texture0,at,0);}\n");
        if(gather.id==rlGetShaderIdDefault())gather.id=0;else gather_mode=GetShaderLocation(gather,"mode");
        gather_grid=lab_color_target(267,200);gather_rows=lab_color_target(1600,16);
    }
    if(!gather.id||!gather_grid.id||!gather_rows.id||gather_mode<0)return false;
    RenderTexture2D *target[2]={&gather_grid,&gather_rows};
    for(int mode=0;mode<2;mode++){
        BeginTextureMode(*target[mode]);rlDisableColorBlend();BeginShaderMode(gather);
        SetShaderValue(gather,gather_mode,&mode,SHADER_UNIFORM_INT);
        DrawTexturePro(source.texture,(Rectangle){0,0,(float)source.texture.width,(float)source.texture.height},
            (Rectangle){0,0,(float)target[mode]->texture.width,(float)target[mode]->texture.height},(Vector2){0,0},0,WHITE);
        rlDrawRenderBatchActive();EndShaderMode();rlEnableColorBlend();EndTextureMode();
    }
    *grid=LoadImageFromTexture(gather_grid.texture);*rows=LoadImageFromTexture(gather_rows.texture);
    if(!grid->data||!rows->data||grid->format!=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8||rows->format!=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8){
        if(grid->data)UnloadImage(*grid);if(rows->data)UnloadImage(*rows);*grid=*rows=(Image){0};return false;
    }
    return true;
}
void system_scene_led_overlay(const LabSnapshot*s,int w,int h,float ox,float oy,float zoom){
    if(!s||s->phase!=LAB_PHASE_SYSTEM||!s->vga.valid||!s->vga.inspect_active||!s->vga.scan_active)return;
    double t=s->phase_time;int channel=vga_signal_channel(t);
    if(lab_system_stage(t)!=SYS_DAC)return;
    int visual_stage=focus_selection>=0&&focus_blend>.01f?(focus_selection>=SYS_COUNT?SYS_RFID:focus_selection):SYS_DAC;
    if(visual_stage!=SYS_DAC&&visual_stage!=SYS_PI)return;
    int layer=visual_stage==SYS_DAC?lab_system_visible_layer(s):0;
    if(layer>=2||adapter_visibility(t)<=0)return;
    Rectangle area=system_viewport(t,w,h);
    Camera3D camera=lab_camera_apply(system_scene_camera(s,w,h,ox,oy,zoom));
    for(int i=0;i<18;i++){
        const VgaLed*led=&vga_leds[i];
        if((channel>=0&&led->channel!=channel)||!vga_signal_led_on(led->channel,led->bit,&s->vga))continue;
        Vector3 p=system_scene_dac_point(v3(led->x,led->y,1.02f+adapter_lift(t)));
        if(camera.position.z<=p.z||Vector3DotProduct(Vector3Subtract(p,camera.position),Vector3Subtract(camera.target,camera.position))<=0)continue;
        Vector2 at=GetWorldToScreenEx(p,camera,(int)area.width,(int)area.height);at.x+=area.x;at.y+=area.y;
        /* Keep emissions behind the UI. The native lens is about1.6mm wide;
         * the soft halo represents exposure bloom, not an enlarged package. */
        if(at.x<24||at.x>w-24||at.y<190||at.y>h-215)continue;
        Vector3 edge=system_scene_dac_point(v3(led->x+.8f,led->y,1.02f+adapter_lift(t)));
        Vector2 q=GetWorldToScreenEx(edge,camera,(int)area.width,(int)area.height);q.x+=area.x;q.y+=area.y;
        float radius=Clamp(Vector2Distance(at,q)*3.2f,6,12);
        Color hue=led->channel==0?(Color){255,62,76,255}:led->channel==1?(Color){78,255,137,255}:(Color){95,167,255,255};
        DrawCircleGradient((int)at.x,(int)at.y,radius,opacity(hue,.38f),opacity(hue,0));
        DrawCircleV(at,fmaxf(2.4f,radius*.31f),opacity(hue,.96f));
        DrawCircleV(at,1.9f,(Color){255,253,242,255});
    }
}
static bool pcb_contains(const PcbBoard*b,Vector2 p){
    if(!b->valid||b->outline_count<3)return fabsf(p.x)<=50&&fabsf(p.y)<=50;
    bool inside=false;
    for(int i=0,j=b->outline_count-1;i<b->outline_count;j=i++){
        Vector2 a=b->outline[i],c=b->outline[j];
        if((a.y>p.y)!=(c.y>p.y)&&p.x<(c.x-a.x)*(p.y-a.y)/(c.y-a.y)+a.x)inside=!inside;
    }
    return inside;
}
static bool board_ray_hit(Ray ray,int id,float*distance){
    if(fabsf(ray.direction.z)<.000001f)return false;
    Vector3 center=id>=SYS_COUNT?full_board_module_center(id-SYS_COUNT):node_position(id);
    float t=(center.z-ray.position.z)/ray.direction.z;if(t<0)return false;
    Vector3 p=Vector3Subtract(Vector3Add(ray.position,Vector3Scale(ray.direction,t)),center);
    bool hit=false;
    if(id>=SYS_COUNT)hit=fabsf(p.x)<=50&&fabsf(p.y)<=50;
    else if(id==SYS_PI)hit=fabsf(p.x)<=42.5f&&fabsf(p.y)<=28;
    else{
        int index=id==SYS_CHESS?0:id==SYS_SENSOR?1:id==SYS_POWER?2:3;
        int q=board_quarter(id);   /* board_vector undone */
        Vector2 local=q==1?(Vector2){p.y,-p.x}:q==2?(Vector2){-p.x,-p.y}:q==3?(Vector2){-p.y,p.x}:(Vector2){p.x,p.y};
        hit=id==SYS_DAC&&!boards[index].valid?fabsf(local.x)<=20.32f&&fabsf(local.y)<=34.036f:pcb_contains(&boards[index],local);
    }
    if(hit)*distance=t;return hit;
}
int system_scene_pick(const LabSnapshot*s,int w,int h,float ox,float oy,float zoom,Vector2 pointer){
    if(!s||s->phase_time<.3)return-1;
    Rectangle area=system_viewport(s->phase_time,w,h);Camera3D camera=lab_camera_apply(system_scene_camera(s,w,h,ox,oy,zoom));
    Ray ray=GetScreenToWorldRayEx((Vector2){pointer.x-area.x,pointer.y-area.y},camera,(int)area.width,(int)area.height);
    int result=-1;float distance=1e20f;
    for(int id=1;id<SYS_COUNT+16;id++){
        if(id==SYS_DAC&&adapter_visibility(s->phase_time)<=0)continue;
        float d=0;bool hit;
        if(id==SYS_CRT){RayCollision h=GetRayCollisionBox(ray,assembly_bounds(id));hit=h.hit;d=h.distance;}
        else hit=board_ray_hit(ray,id,&d);
        if(hit&&d<distance){distance=d;result=id;}
    }
    return result;
}
static bool visible_label(Vector3 p,Camera3D c,Rectangle area,Vector2 *screen){
    if(Vector3DotProduct(Vector3Subtract(p,c.position),Vector3Subtract(c.target,c.position))<=0)return false;
    *screen=GetWorldToScreenEx(p,c,(int)area.width,(int)area.height);screen->x+=area.x;screen->y+=area.y;
    return screen->x>25&&screen->x<area.x+area.width-150&&screen->y>185&&screen->y<area.y+area.height-100;
}
/* The scene's own labels. The talk may leave each kind out (SYSTEM_HIDE_*) and draw the rest at least
 * talk_options.min_text_px; with no options every label is the show's, pixel for pixel. */
static void annotations(const LabSnapshot*s,double t,Camera3D camera,Rectangle area,float fade){
    int stage=lab_system_stage(t);Vector2 screen;
    unsigned hide=talk_options.hide;float least=talk_options.min_text_px;
    // Sparse anchored names during the reveal establish the whole assembly.
    if(t<8&&!(hide&SYSTEM_HIDE_NAMES)){
        float px=fmaxf(18,least);
        for(int i=0;i<SYS_COUNT;i++)if(visible_label(Vector3Add(node_position(i),v3(0,0,i==SYS_CRT?420:35)),camera,area,&screen)){
            const char*name=lab_system_nodes[i].name;Vector2 size=MeasureTextEx(mono,name,px,.5);
            DrawRectangle((int)screen.x-7,(int)screen.y-5,(int)size.x+14,(int)px+10,opacity(BLACK,fade*.88f));txt(mono,name,screen.x,screen.y,px,opacity(i==SYS_POWER?gold:mint,fade));
        }
    }
    if(!(hide&SYSTEM_HIDE_PINS)&&(stage==SYS_PI||(stage==SYS_DAC&&t<68))){
        const int pins[]={1,40};
        for(int i=0;i<2;i++){
            Vector3 point=system_scene_gpio_pin(pins[i]);point.z+=3;
            if(visible_label(point,camera,area,&screen)){
                const char*name=i?"40 / GPIO21 / R5":"1 / 3V3";
                if(least<=15){ /* the show's picture: 15 px in a fixed box */
                    Vector2 anchor=screen;screen.x+=i?12:-175;screen.y+=i?-35:20;
                    DrawLineEx(anchor,(Vector2){screen.x+(i?0:158),screen.y+10},1,opacity(gold,.6f*fade));
                    DrawRectangle((int)screen.x-5,(int)screen.y-3,175,26,opacity(BLACK,.9f*fade));
                    txt(mono,name,screen.x,screen.y,15,opacity(gold,fade));
                }else{ /* larger: the box measured around the text, placed as the fixed one (pin 1 below left, pin 40 above right) */
                    Vector2 size=MeasureTextEx(mono,name,least,.5f);float w=size.x+10,h=least+11;
                    Rectangle box=i?(Rectangle){screen.x+7,screen.y-12-h,w,h}:(Rectangle){screen.x-5-w,screen.y+17,w,h};
                    DrawLineEx(screen,(Vector2){i?box.x+5:box.x+w-12,box.y+h*.5f},1,opacity(gold,.6f*fade));
                    DrawRectangleRec(box,opacity(BLACK,.9f*fade));
                    txt(mono,name,box.x+5,box.y+3,least,opacity(gold,fade));
                }
            }
        }
    }
    /* board3d lane: the control board's events, at the parts they reached, while the board is near */
    if(!(hide&SYSTEM_HIDE_TAGS)&&lab_view_pixels_per_mm(node_position(SYS_SENSOR))>3){
        sensor_live_tags(camera,area,node_position(SYS_SENSOR),1.2f,mono,fade,fmaxf(17,least));
        Rectangle tag;if(sensor_live_tag_rects(&tag,1))drawn_moving=true;
    }
    if(hide&SYSTEM_HIDE_CABLE_LABELS)return;
    /* Expected acquisition events are shared with the secondary diagnostics;
     * real replay records can replace them without changing cable rendering. */
    AcqSnapshot acquisition;acq_snapshot(s->final_board,fmod(t,15.0),&acquisition);
    int labels=0;float px=fmaxf(18,least);
    for(int n=0;n<cable_count&&labels<4;n++){
        const Cable*k=&cables[n];if(!cable_active(k,stage))continue;
        if(k->kind==CABLE_FFC&&k->to!=SYS_CHESS)continue;
        float u=.32f+.12f*(n%3);Vector3 p=k->placed_label?k->label_at:cable_at(k,u);p.z+=10;
        if(visible_label(p,camera,area,&screen)){
            char text[180];
            if(k->chain>=0)acq_format_event(&acquisition.chain[k->chain],text,sizeof(text));
            else snprintf(text,sizeof(text),"%s",k->kind==CABLE_RJ45?link_words(k->label,"RJ45 / SPI"):k->label);
            Vector2 size=MeasureTextEx(mono,text,px,.5f);
            DrawRectangle((int)screen.x-6,(int)screen.y-4,(int)size.x+12,(int)px+11,opacity(BLACK,fade*.9f));
            txt(mono,text,screen.x,screen.y,px,opacity(k->power?gold:cyan,fade*.96f));labels++;
        }
    }
}
Rectangle system_scene_layer_rect(int layer){return(Rectangle){137+layer*72,146,62,32};}
/* board3d lane: the control board's stage keeps all its copper in view (its signals run on both layers); keys 1-4 still isolate */
static int shown_layer(const LabSnapshot*s,int stage){return stage==SYS_SENSOR&&s->manual_layer<0?0:lab_system_visible_layer(s);}
/* The scene's panel (stage, role, copper layers), its strip and its route dots; a talk slide that hides
 * them (SYSTEM_HIDE_HUD) draws its own in their place. */
static void hud(const LabSnapshot*s,int w,int h,double t,float fade){
    if(fade<=0||(talk_options.hide&SYSTEM_HIDE_HUD))return;
    int stage=focus_selection>=0&&focus_blend>.01f?(focus_selection>=SYS_COUNT?SYS_RFID:focus_selection):lab_system_stage(t),layer=shown_layer(s,stage);const LabSystemNode*n=&lab_system_nodes[stage];
    DrawRectangle(20,19,780,144,opacity(BLACK,.82f*fade));
    txt(mono,"ECE453 / SIGNAL PATH",32,27,21,opacity(mint,fade));
    txt(body,focus_selection>=0&&focus_blend>.01f?system_scene_selection_name(focus_selection):n->name,31,61,34,opacity(ink,fade));
    const char*role=n->role;
    if(stage==SYS_DAC)role=t<63?"40-pin socket / seating the adapter":t<68?"Native copper / two-layer inspection":t<83?"RED / raster inspection":t<93?"GREEN / raster inspection":t<103?"BLUE / raster inspection":"RGB / raster inspection";
    if(stage==SYS_SENSOR)role="PSoC 6 / dial, buttons, four displays / live over its KitProg3 UART";
    txt(body,role,32,107,23,opacity(muted,fade));
    if(n->copper_layers){
        txt(mono,"COPPER",32,153,18,opacity(muted,fade));
        for(int i=0;i<=4;i++){
            Rectangle r=system_scene_layer_rect(i);Color color=i==layer?mint:muted;
            DrawRectangleRec(r,opacity(BLACK,fade*.82f));DrawRectangleLinesEx(r,i==layer?2:1,opacity(color,fade*(i==layer?1:.4f)));
            txt(mono,i?TextFormat("L%d",i):"ALL",r.x+10,r.y+5,18,opacity(color,fade));
        }
        if(layer>n->copper_layers)txt(mono,"LAYER NOT PRESENT",515,153,18,opacity(muted,fade));
    }else if(stage==SYS_PI)txt(mono,"PI 5 LAYOUT / 85 x 56 mm / 40 GPIO CONTACTS",32,151,18,opacity(gold,fade));
    else txt(mono,"CRT FORM PROXY / FROZEN TREE FRAME",32,151,18,opacity(muted,fade));
    // One low, spacious strip supplies connection facts without covering copper.
    Rectangle strip={24,h-190,w-48,88};DrawRectangleRec(strip,opacity((Color){3,10,7,255},fade*.94f));DrawRectangleLinesEx(strip,1,opacity((Color){40,78,54,255},fade));
    if(stage==SYS_SENSOR){ /* board3d lane: the real board's status, nothing modeled */
        drawn_moving=true;
        char title[64],line[120],counts[160];int level;sensor_live_status(title,sizeof(title),line,sizeof(line),counts,sizeof(counts),&level);
        Color state=level==2?mint:level==1?gold:(Color){255,110,110,255};
        if(level==2){float beat=.55f+.45f*cosf((float)GetTime()*PI*2);DrawCircle(46,h-161,6,opacity(state,fade*beat));}
        else DrawCircleLines(46,h-161,6,opacity(state,fade));
        txt(mono,title,62,h-173,24,opacity(state,fade));
        txt(mono,counts,43,h-135,17,opacity(muted,fade));
        txt(body,line,w-760,h-135,21,opacity(level==2?ink:muted,fade));
        txt(mono,"CONTROL BOARD / LIVE SIGNALS, SLOWED TO BE SEEN",w-760,h-172,20,opacity(cyan,fade));
    }else{
    const char*bus=stage==SYS_PI?"USB-A DATA / UART BRIDGE":stage==SYS_CHESS?link_words(n->bus,"4 SPI BANKS / RJ45 SPI UPLINK"):stage==SYS_SENSOR?link_words(n->bus,"RJ45 SPI > MCU > UART > USB"):n->bus;
    txt(mono,bus,43,h-173,24,opacity(stage==SYS_POWER?gold:mint,fade));
    const char*activity=stage==SYS_POWER?"12V IN  |  5V  |  3V3":stage==SYS_DAC?"RGB666 / 18 BITS / 189 MHz":stage==SYS_SENSOR?"UART > PSoC > UART > USB":stage==SYS_PI?"USB-UART / BOARD STATE":"4 CHAINS / 16 SCAN BATCHES";
    txt(mono,activity,w-610,h-172,23,opacity(stage==SYS_POWER?gold:cyan,fade));
    txt(body,stage==SYS_POWER?"Buck / LDO / rail distribution":stage==SYS_DAC?"1600 x 1200 / 70 Hz / source-frame sampling":"Click a PCB to open its animation",w-610,h-135,21,opacity(muted,fade));
    }
    // Thin route progress makes the current hardware stop unambiguous.
    float x=40,spacing=(w-80)/6.f;
    for(int i=0;i<SYS_COUNT;i++){
        float px=x+i*spacing;DrawCircle((int)px,h-210,i==stage?5:3,opacity(i==stage?mint:muted,fade));
        if(i<SYS_COUNT-1)DrawLine((int)px+9,h-210,(int)(px+spacing)-9,h-210,opacity(muted,fade*.33f));
    }
}
int system_scene_routes(const LabSnapshot*s,LabCableRoute*out,int capacity){
    if(!s||!out||capacity<1)return 0;
    PcbEntry entries[PCB_MAX_BOARDS];int n=pcb_catalog("visual_lab/assets/boards",entries,PCB_MAX_BOARDS);
    const char*ids[]={"chessboard","sensor","power","dac"};bool loaded[4]={0};
    for(int j=0;j<4;j++)if(!boards[j].valid){
        for(int i=0;i<n;i++)if(!strcmp(entries[i].id,ids[j])){loaded[j]=pcb_load(&boards[j],&entries[i]);break;}
        if(!boards[j].valid){for(int k=0;k<4;k++)if(loaded[k])pcb_unload(&boards[k]);return 0;}
    }
    build_cables(s);int count=cable_count<capacity?cable_count:capacity;
    for(int i=0;i<count;i++){
        const Cable*k=&cables[i];LabCableRoute*r=&out[i];memset(r,0,sizeof(*r));
        r->count=k->count;r->waypoint_count=k->waypoint_count;r->from=k->from;r->to=k->to;r->label=k->label;
        memcpy(r->point,k->point,(size_t)k->count*sizeof(Vector3));memcpy(r->waypoint,k->waypoint,(size_t)k->waypoint_count*sizeof(Vector3));
    }
    for(int i=0;i<4;i++)if(loaded[i])pcb_unload(&boards[i]);
    if(!ready){cable_count=0;cable_hero=-1;}return count;
}
static void load_vga_socket(void){
    const char*mesh="visual_lab/assets/hardware/vga/618015330923.obj";
    if(FileExists(mesh))vga_socket_model=LoadModel(mesh);
    FILE*f=fopen("visual_lab/assets/hardware/vga/618015330923.edges","r");if(!f)return;
    int capacity=16384;vga_socket_edges=malloc((size_t)capacity*sizeof(Vector3));if(!vga_socket_edges){fclose(f);return;}
    Vector3 a,b;
    while(fscanf(f,"%f %f %f %f %f %f",&a.x,&a.y,&a.z,&b.x,&b.y,&b.z)==6){
        if(vga_socket_edge_count+2>capacity){capacity*=2;Vector3*next=realloc(vga_socket_edges,(size_t)capacity*sizeof(Vector3));if(!next)break;vga_socket_edges=next;}
        vga_socket_edges[vga_socket_edge_count++]=a;vga_socket_edges[vga_socket_edge_count++]=b;
        socket_low=Vector3Min(socket_low,Vector3Min(a,b));socket_high=Vector3Max(socket_high,Vector3Max(a,b));
    }
    fclose(f);
}
static void build_bounds(void){
    for(int index=0;index<4;index++){
        const PcbBoard*b=&boards[index];int id=index==0?SYS_CHESS:index==1?SYS_SENSOR:index==2?SYS_POWER:SYS_DAC;
        Vector3 low=board_point(id,v3(b->x0,b->y0,0)),high=low;
        for(int i=1;i<4;i++){Vector3 corner=board_point(id,v3(i&1?b->x1:b->x0,i&2?b->y1:b->y0,0));low=Vector3Min(low,corner);high=Vector3Max(high,corner);}
        /* Edge connectors overhang the outline; RJ45 shells stand 14 mm above it. */
        board_box[index]=(BoundingBox){Vector3Subtract(low,v3(15,15,8)),Vector3Add(high,v3(15,15,20))};
    }
    /* DAC parts: the board, the forty socket contacts and the HD15 body. */
    Vector3 low=Vector3Subtract(board_box[3].min,v3(0,0,4)),high=board_box[3].max;
    for(int pin=1;pin<=40;pin+=39){Vector3 p=system_scene_gpio_pin(pin);low=Vector3Min(low,Vector3Subtract(p,v3(4,4,4)));high=Vector3Max(high,Vector3Add(p,v3(4,4,4)));}
    Vector3 connector=system_scene_dac_point(v3(12.145096f,-3.815536f,6.3f));
    if(vga_socket_model.meshCount){BoundingBox box=GetModelBoundingBox(vga_socket_model);socket_low=Vector3Min(socket_low,box.min);socket_high=Vector3Max(socket_high,box.max);}
    low=Vector3Min(low,Vector3Add(connector,v3(-socket_high.x-2,-socket_high.y-2,socket_low.z-2)));
    high=Vector3Max(high,Vector3Add(connector,v3(-socket_low.x+2,-socket_low.y+2,socket_high.z+2)));
    dac_box=(BoundingBox){low,high};
}
bool system_scene_init(Font body_font,Font mono_font){
    body=body_font;mono=mono_font;PcbEntry entries[PCB_MAX_BOARDS];int count=pcb_catalog("visual_lab/assets/boards",entries,PCB_MAX_BOARDS);
    const char*ids[]={"chessboard","sensor","power","dac"};
    for(int j=0;j<4;j++){
        bool found=false;for(int i=0;i<count;i++)if(!strcmp(entries[i].id,ids[j])){found=pcb_load(&boards[j],&entries[i]);if(found)pcb_upload(&boards[j]);break;}
        if(!found){fprintf(stderr,"System tour missing native PCB: %s\n",ids[j]);system_scene_close();return false;}
        printf("System PCB: %s / %d copper layers / %d source primitives\n",ids[j],boards[j].copper_count,boards[j].count);
    }
    for(int j=0;j<4;j++){
        /* A shallow copy shares the primitives; only its meshes are new. */
        PcbBoard copy=boards[j];
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far(&copy);memcpy(boards_far[j],copy.layers,sizeof(boards_far[j]));
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_mid(&copy);memcpy(boards_mid[j],copy.layers,sizeof(boards_mid[j]));
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far_trimmed(&copy);memcpy(boards_trim[j],copy.layers,sizeof(boards_trim[j]));
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far_merged(&copy,.5f);memcpy(boards_merged[j],copy.layers,sizeof(boards_merged[j]));
    }
    boards_far_ready=boards_mid_ready=boards_trim_ready=boards_merged_ready=true;
    material=LoadMaterialDefault();if(!crt_model_init()){system_scene_close();return false;}
    real_layout=lab_quality("system.real_layout",0)>=.5f;
    /* The second CRT's picture (system.crt_sizes), loaded whatever the knob says so that turning it on costs no frame:
     * flipped once (crt_model_draw samples the top of the glass at v = 1, as in a render texture), with mipmaps for
     * the overview, where the glass is drawn a seventh of the picture's size. */
    if(FileExists(SECOND_GLASS)){
        Image picture=LoadImage(SECOND_GLASS);
        if(picture.data){
            ImageFlipVertical(&picture);second_glass=LoadTextureFromImage(picture);UnloadImage(picture);
            if(second_glass.id){GenTextureMipmaps(&second_glass);SetTextureFilter(second_glass,TEXTURE_FILTER_TRILINEAR);}
        }
    }
    if(!second_glass.id)fprintf(stderr,"System tour: no picture for the second CRT's glass (%s); it stays dark\n",SECOND_GLASS);
    build_dac_net_meshes();load_vga_socket();build_bounds();bake_boards();bake_parts();cable_hero=-1;ready=true;
    if(!sensor_live_init(&boards[1]))fprintf(stderr,"System tour: the control board's live layer is unavailable\n"); /* board3d lane */
    /* The merged connector model is made here, not at its first frame (a 30 ms hitch when the adapter appears). */
    float cell=lab_quality("system.ghost_cell_mm",0);if(cell>0)ghost_mesh(cell);
    return true;
}
/* system.real_layout changed (a reload of quality.conf, or the original preset toggled): the fixed geometry
 * recorded in world places is recorded again where the boards now stand, and the cables are routed again. */
static void relayout(bool real){
    real_layout=real;
    for(int i=0;i<4;i++){lab_static_unload(&board_baked[i].outline);lab_static_unload(&board_baked[i].barrels);lab_static_unload(&board_baked[i].edge);lab_static_unload(&board_baked[i].connectors);lab_static_unload(&board_baked[i].barrel_lines);}
    lab_static_unload(&pi_body);lab_static_unload(&pi_pins);lab_static_unload(&pi3_body);lab_static_unload(&dac_socket);lab_static_unload(&dac_edges);lab_static_unload(&dac_small);
    lab_static_unload(&led_body);for(int i=0;i<3;i++)lab_static_unload(&led_glow[i]);
    build_bounds();bake_boards();bake_parts();cable_count=0;cable_hero=-1;
}
void system_scene_draw(const LabSnapshot*s,int w,int h,float ox,float oy,float zoom,Texture2D frozen_tree){
    if(!ready||!s)return;double t=lab_system_clamp(s->phase_time,0,LAB_SYSTEM_SECONDS);int stage=lab_system_stage(t),layer;
    if((lab_quality("system.real_layout",0)>=.5f)!=real_layout)relayout(!real_layout);
    sensor_live_update(&s->live_board,GetTime()); /* board3d lane: wall-clock time, whatever the show's clock does */
    drawn_moving=false;
    lab_probe_begin(); /* measurement only (debug.scene_probe) */
    ClearBackground(BLACK);float fade=(float)lab_system_hud_alpha(t);
    tune.barrel_split=lab_quality("system.barrel_split",0)>=.5f;tune.lod_px=lab_quality("pcb.lod_px",0);tune.mid_px=lab_quality("pcb.mid_px",0);tune.far_trim=lab_quality("pcb.far_trim",0)>=.5f;
    tune.ghost_cell=lab_quality("system.ghost_cell_mm",0);tune.overview_px=lab_quality("pcb.overview_px",0);tune.barrel_lines_px=lab_quality("system.barrel_lines_px",0);tune.glass_mips_px=lab_quality("system.glass_mips_px",0);tune.overview_fade=lab_quality("pcb.overview_px_fade",0);tune.skip=(int)lab_quality("debug.skip_parts",0);tune.no_depth=lab_quality("pcb.copper_no_depth",0)>=.5f;
    tune.static_boards=lab_quality("system.static_boards",0)>=.5f;tune.static_cables=lab_quality("system.static_cables",0)>=.5f;
    tune.static_parts=lab_quality("system.static_parts",0)>=.5f;tune.link_uart=lab_quality("system.link_uart",0)>=.5f;
    tune.chained_ffc=lab_quality("system.chained_ffc",0)>=.5f;tune.ffc_pinout=lab_quality("system.ffc_pinout",0)>=.5f;
    tune.crt_sizes=lab_quality("system.crt_sizes",0)>=.5f;
    tune.flat=lab_quality("pcb.flat_shader",0)>=.5f;lab_static_flat(tune.flat);
    Rectangle area=system_viewport(t,w,h);
    if(cable_hero!=s->move_to||!cable_count||cables_chained!=tune.chained_ffc||cables_pinout!=tune.ffc_pinout||cables_sized!=tune.crt_sizes)build_cables(s);
    memcpy(ffc_board,s->final_board,sizeof ffc_board);ffc_board_set=true;
    int visual_stage=focus_selection>=0&&focus_blend>.01f?(focus_selection>=SYS_COUNT?SYS_RFID:focus_selection):stage;
    layer=shown_layer(s,visual_stage);
    Camera3D camera=lab_camera_apply(system_scene_camera(s,w,h,ox,oy,zoom));
    drawn_camera=camera;drawn_area=area;drawn_time=t;drawn=true; /* for the talk's call-outs */
    rlDrawRenderBatchActive();rlViewport((int)area.x,(int)(h-area.y-area.height),(int)area.width,(int)area.height);
    BeginMode3D(camera);rlSetMatrixProjection(MatrixPerspective(camera.fovy*DEG2RAD,area.width/area.height,1,10000));
    lab_view_begin(area.height);
    if(tune.static_cables)bake_cables(s->paused?MAX_CABLES:2); /* at once when paused: a still must not wait for it */
    /* debug.skip_world: measurement only. An empty world shows what the frame costs without this scene. */
    if(lab_quality("debug.skip_world",0)<.5f){
        /* debug.skip_parts, measurement only: 32 boards, 64 Pi and DAC parts, 128 cables, 256 CRT, 2048 the DAC's connector model
         * (1..16 and 512, 1024: see full_board.c and chess_models.c). */
        int skip=(int)lab_quality("debug.skip_parts",0);
        lab_probe_mark(0);
        /* pcb.overview_px_fade (original 0): during the cross-fade out of SCAN (the first 2 s, under the frozen
         * SCAN picture) the array uses the merged copper from this scale instead of pcb.overview_px. */
        full_board_overview_override(tune.overview_fade>0&&t<2?tune.overview_fade:0);
        full_board_world(s,LAB_SCAN_SECONDS,visual_stage==SYS_RFID?layer:0,1,true);
        full_board_overview_override(0);
        float devices=ease((float)(t-.25)/3.5f);
        if(!(skip&32))for(int i=0;i<4;i++)native_pcb(i,visual_stage,layer,devices,t,s);
        lab_probe_mark(4);
        if(!(skip&64)){pi_proxy(t,devices,stage==SYS_PI||stage==SYS_DAC);dac_components(s,t,devices,visual_stage==SYS_DAC?layer:0);}
        if(!(skip&128))draw_cables(t,devices,visual_stage);
        lab_probe_mark(5);
        Texture2D glass=frozen_tree;
        if(glass_ready&&tune.glass_mips_px>0){
            CrtScreen screen=crt_model_screen(node_position(SYS_CRT),1,0);
            if(lab_view_pixels_per_mm(screen.center)*screen.width<tune.glass_mips_px)glass=glass_mips.texture;
        }
        if(!(skip&256))crt_model_draw(node_position(SYS_CRT),1,0,(skip&8192)?(Texture2D){0}:glass,devices,t); /* 8192: measurement only, no glass picture */
        /* the second CRT: system.crt_sizes, 14 in against the main one's 19, its glass showing the second display; at 0 the main one's size, its glass dark */
        if(!(skip&256)&&real_layout)crt_model_draw(second_crt_foot(tune.crt_sizes),second_crt_scale(tune.crt_sizes),0,
                                                   tune.crt_sizes&&!(skip&8192)?second_glass:(Texture2D){0},devices,t);
        lab_probe_mark(6);
    }
    EndMode3D();rlViewport(0,0,w,h);
    annotations(s,t,camera,area,fade);hud(s,w,h,t,fade);
    lab_probe_mark(7);lab_probe_end(LAB_PHASE_SYSTEM,s->phase_time);
}
void system_scene_prepare(const LabSnapshot*s){
    if(!ready||!s||lab_quality("system.static_cables",0)<.5f)return;
    if(cable_hero!=s->move_to||!cable_count)build_cables(s);
    bake_cables(1);
}
void system_scene_close(void){
    if(vga_socket_model.meshCount)UnloadModel(vga_socket_model);memset(&vga_socket_model,0,sizeof(vga_socket_model));
    if(ghost.vertexCount)UnloadMesh(ghost);memset(&ghost,0,sizeof(ghost));ghost_built=0;
    if(gather_grid.id)UnloadRenderTexture(gather_grid);if(gather_rows.id)UnloadRenderTexture(gather_rows);gather_grid=gather_rows=(RenderTexture2D){0};
    if(gather.id)UnloadShader(gather);gather=(Shader){0};gather_tried=false;
    if(glass_mips.id)UnloadRenderTexture(glass_mips);glass_mips=(RenderTexture2D){0};glass_ready=false;
    if(second_glass.id)UnloadTexture(second_glass);second_glass=(Texture2D){0};
    free(vga_socket_edges);vga_socket_edges=NULL;vga_socket_edge_count=0;
    for(int n=0;n<dac_net_count;n++)for(int l=0;l<boards[3].layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(dac_net_meshes[n].layers[l].uploaded[g])UnloadMesh(dac_net_meshes[n].layers[l].mesh[g]);
    free(dac_net_meshes);dac_net_meshes=NULL;dac_net_count=0;
    if(boards_far_ready)for(int i=0;i<4;i++)for(int l=0;l<boards[i].layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(boards_far[i][l].uploaded[g])UnloadMesh(boards_far[i][l].mesh[g]);
    if(boards_mid_ready)for(int i=0;i<4;i++)for(int l=0;l<boards[i].layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(boards_mid[i][l].uploaded[g])UnloadMesh(boards_mid[i][l].mesh[g]);
    if(boards_trim_ready)for(int i=0;i<4;i++)for(int l=0;l<boards[i].layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(boards_trim[i][l].uploaded[g])UnloadMesh(boards_trim[i][l].mesh[g]);
    if(boards_merged_ready)for(int i=0;i<4;i++)for(int l=0;l<boards[i].layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(boards_merged[i][l].uploaded[g])UnloadMesh(boards_merged[i][l].mesh[g]);
    boards_far_ready=boards_mid_ready=boards_trim_ready=boards_merged_ready=false;
    for(int n=0;n<MAX_CABLES;n++){lab_static_unload(&cable_baked[n].body);lab_static_unload(&cable_baked[n].lanes);lab_static_unload(&cable_baked[n].ends);}
    lab_static_unload(&splice_baked);cables_baked=false;
    lab_static_unload(&pi_body);lab_static_unload(&pi_pins);lab_static_unload(&pi3_body);lab_static_unload(&dac_socket);lab_static_unload(&dac_edges);lab_static_unload(&dac_small);
    lab_static_unload(&led_body);for(int i=0;i<3;i++)lab_static_unload(&led_glow[i]);
    for(int i=0;i<4;i++){lab_static_unload(&board_baked[i].outline);lab_static_unload(&board_baked[i].barrels);lab_static_unload(&board_baked[i].edge);lab_static_unload(&board_baked[i].connectors);lab_static_unload(&board_baked[i].barrel_lines);}
    for(int i=0;i<4;i++)if(boards[i].valid)pcb_unload(&boards[i]);
    if(material.maps){UnloadMaterial(material);memset(&material,0,sizeof(material));}
    crt_model_close();ready=false;cable_count=0;drawn=false;
    sensor_live_close(); /* board3d lane */
}
/* ---- the talk (system_scene.h; CONTRACT.md 5.16, deck_hw.md 2.3) ----
 * The options act where the picture is made: the panel and labels (hud, annotations), the adapter
 * (adapter_visibility, adapter_lift), the cables (draw_cables) and the camera (system_scene_camera).
 * system_scene_board lets the PCB window and the talk's pages use the boards this scene loaded. */
void system_scene_talk(const SystemTalk *options){
    if(options)talk_options=*options;else memset(&talk_options,0,sizeof(talk_options));
}
/* Whether the last draw showed only what the show's clock moves (drawn_moving above): drawn again at
 * the same moment, with the same camera, options and snapshot, the scene gives the same picture. */
bool system_scene_still(void){return drawn&&!drawn_moving;}
/* Where a world point (millimetres) lands on the canvas in the last drawn frame: its camera, and its
 * viewport, which grows to the whole canvas over the first 4 s. False before a draw and behind the
 * camera; a point off the canvas still gets its coordinates. */
bool system_scene_project(Vector3 world_mm,Vector2 *canvas){
    if(!drawn||!canvas)return false;
    if(Vector3DotProduct(Vector3Subtract(world_mm,drawn_camera.position),Vector3Subtract(drawn_camera.target,drawn_camera.position))<=0)return false;
    Vector2 at=GetWorldToScreenEx(world_mm,drawn_camera,(int)drawn_area.width,(int)drawn_area.height);
    *canvas=(Vector2){drawn_area.x+at.x,drawn_area.y+at.y};
    return true;
}
/* A part of one of the tour's boards (stage SYS_CHESS, SYS_SENSOR, SYS_POWER or SYS_DAC) by its
 * designator, the instance-th of that name from 0, height_mm above the board; on the adapter, as
 * high as the last frame drew it. False before the boards are loaded or for a part that is not there. */
bool system_scene_part(int stage,const char *designator,int instance,float height_mm,Vector3 *world_mm){
    int index=stage==SYS_CHESS?0:stage==SYS_SENSOR?1:stage==SYS_POWER?2:stage==SYS_DAC?3:-1;
    if(index<0||!designator||!world_mm||instance<0||!boards[index].valid)return false;
    const PcbBoard*b=&boards[index];
    for(int i=0;i<b->component_count;i++)if(!strcmp(b->components[i].designator,designator)&&instance--==0){
        float lift=stage==SYS_DAC&&drawn?adapter_lift(drawn_time):0;
        *world_mm=board_point(stage,v3(b->components[i].x,b->components[i].y,height_mm+lift));
        return true;
    }
    return false;
}
Vector3 system_scene_node(int id){return node_position(id<0?0:id>=SYS_COUNT?SYS_COUNT-1:id);}
bool system_scene_second_display(Vector3 *pi,Vector3 *crt_foot){
    if(!real_layout)return false;
    if(pi)*pi=real_pi3;if(crt_foot)*crt_foot=second_crt_foot(tune.crt_sizes);
    return true;
}
bool system_scene_second_crt(CrtScreen *glass,float *scale){
    if(!real_layout)return false;
    if(glass)*glass=crt_model_screen(second_crt_foot(tune.crt_sizes),second_crt_scale(tune.crt_sizes),0);
    if(scale)*scale=second_crt_scale(tune.crt_sizes);
    return true;
}
bool system_scene_board(int index,int detail,PcbBoard *out){
    if(index<0||index>3||!boards[index].valid)return false;
    *out=boards[index];
    if(detail==1&&boards_mid_ready)memcpy(out->layers,boards_mid[index],sizeof(boards_mid[index]));
    return true;
}

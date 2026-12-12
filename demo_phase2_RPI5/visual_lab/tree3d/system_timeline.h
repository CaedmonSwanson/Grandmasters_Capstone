/* system_timeline.h - the SYSTEM phase's script, shared by both displays: the seven stops of the tour
 * (their names, roles, link words, places and copper layers), the stage and copper layer shown at each
 * second of its 122 s, and the board-state frame both displays draw. The link between the chessboard
 * control board and the input board is a UART on the RJ45 (deck_hw.md 2.7); system_scene.c keeps the
 * show's first words, SPI, for the knob system.link_uart's original preset. */
#ifndef LAB_SYSTEM_TIMELINE_H
#define LAB_SYSTEM_TIMELINE_H
#include <math.h>
#include "presentation.h"
#include "system_packet.h"

enum { SYS_RFID, SYS_CHESS, SYS_SENSOR, SYS_POWER, SYS_PI, SYS_DAC, SYS_CRT, SYS_COUNT };
typedef struct {
    const char *name,*role,*bus;
    float x,y,z;
    int copper_layers;
} LabSystemNode;
/* Physical millimetres for imported PCBs; assembly placement and cabling are
 * presentation assumptions. Power is a branch, not a serial payload hop. */
static const LabSystemNode lab_system_nodes[SYS_COUNT]={
    {"RFID ARRAY","Four chains / four readers in parallel","24-PIN FFC / SPI + SELECT + POWER",0,0,0,4},
    {"CHESSBOARD CONTROL","Four native J200 chain ports / PSoC collection","4 SPI BANKS / RJ45 UART UPLINK",420,0,15,4},
    {"SENSOR CONTROL","PSoC 6 / inputs / KitProg3 UART bridge","RJ45 UART > MCU > UART > USB",650,130,25,2},
    {"POWER SUPPLY","Converter rails / parallel distribution","12V INPUT / 5V / 3V3 / RETURN",520,-230,10,2},
    {"RASPBERRY PI 5","KitProg3 USB-UART into chess search","USB-A DATA / SEPARATE USB-C POWER",900,80,40,0},
    {"GPIO VGA DAC","40 GPIO contacts / direct plug-in","R[5:0] G[5:0] B[5:0]",883.788f,113.136f,52.6f,2},
    {"CRT DISPLAY","RGB raster output","RGB / H-SYNC / V-SYNC",1450,150,0,0}
};
static inline double lab_system_clamp(double x,double a,double b){return x<a?a:x>b?b:x;}
static inline double lab_system_ease(double t){t=lab_system_clamp(t,0,1);return t*t*t*(10+t*(-15+6*t));}
static inline int lab_system_stage(double t){
    return t<8?SYS_RFID:t<22?SYS_CHESS:t<36?SYS_SENSOR:t<52?SYS_POWER:t<60?SYS_PI:t<110?SYS_DAC:SYS_CRT;
}
static inline double lab_system_stage_begin(int stage){
    const double start[SYS_COUNT]={0,8,22,36,52,60,110};return start[stage<0?0:stage>=SYS_COUNT?SYS_COUNT-1:stage];
}
static inline double lab_system_stage_end(int stage){
    const double end[SYS_COUNT]={8,22,36,52,60,110,122};return end[stage<0?0:stage>=SYS_COUNT?SYS_COUNT-1:stage];
}
static inline int lab_system_layer(double t){
    if(t>=12&&t<20)return 1+(int)((t-12)/2);
    if(t>=26&&t<30)return 1+(int)((t-26)/2);
    if(t>=40&&t<44)return 1+(int)((t-40)/2);
    if(t>=64&&t<68)return 1+(int)((t-64)/2);
    return 0;
}
static inline double lab_system_hud_alpha(double t){
    return lab_system_ease((t-1.5)/2.0)*(1-lab_system_ease((t-114)/4));
}
static inline int lab_system_visible_layer(const LabSnapshot *s){
    return s->manual_layer>=0?s->manual_layer:lab_system_layer(s->phase_time);
}
/* Both displays use the same checked-board demonstration frame. Header and
 * framing are illustrative, not a claim about the team's future protocol. */
static inline unsigned lab_system_packet_byte(const LabSnapshot *s,unsigned offset){
    uint8_t frame[LAB_DEMO_FRAME_BYTES];
    lab_demo_frame(s,lab_system_stage(s->phase_time),frame);
    return frame[offset%LAB_DEMO_FRAME_BYTES];
}
#endif

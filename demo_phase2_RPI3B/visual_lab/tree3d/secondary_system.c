/* secondary_system.c - the second display's pictures for the SYSTEM phase of the show.
 *
 * The time the Pi 5 sends picks the stage (system_timeline.h) and the stage picks the picture: the
 * chessboard's control board (its four chains' scan and an RFID transaction, from the acquisition
 * model or a recording), the input board (drawn live by secondary_sensor.c; the old modeled screen with
 * secondary.sensor_modeled), the power supply (an ideal model of its buck converter and regulator with
 * their waveforms, or a recorded rail trace) and the host's receive pipeline. All share one header:
 * the title, a subtitle, a status and the phase's progress rule.
 *
 * The power screen ends with two amber BOM REVIEW lines from an earlier design review. They state a
 * figure nobody has checked against the built board (the feedback divider's target voltage), so they
 * stand behind secondary.power_review_banner (original 1, they are drawn): the Pi 3B+'s quality.conf
 * turns them off for the talk (deck_hw.md 2.9; OPEN.md B2 #21 asks the user).
 */
#include "secondary_system.h"
#include "secondary_sensor.h"
#include "system_timeline.h"
#include "system_packet.h"
#include "circuit_model.h"
#include "acquisition_model.h"
#include "fast_lines.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Font body,mono;
static double displayed_system_time;
static const Color mint={112,246,170,255},ink={223,241,228,255},muted={125,162,139,255};
static const Color edge={31,67,47,255},amber={255,190,91,255},cyan={107,219,241,255},rose={241,122,133,255};
static void code(const char*s,float x,float y,float size,Color c){DrawTextEx(mono,s,(Vector2){x,y},size,.2f,c);}
static void text(const char*s,float x,float y,float size,Color c){DrawTextEx(body,s,(Vector2){x,y},size,.2f,c);}
static void fit(const char*s,float x,float y,float maxw,float size,Color c){float w=MeasureTextEx(mono,s,size,.2f).x;if(w>maxw)size*=maxw/w;code(s,x,y,size,c);}
static void panel(Rectangle r,const char *title,Color c){DrawRectangleRec(r,(Color){3,11,7,255});DrawRectangleLinesEx(r,1,edge);code(title,r.x+14,r.y+11,21,c);}
static void wire(float x1,float y1,float x2,float y2,Color c){DrawLineEx((Vector2){x1,y1},(Vector2){x2,y2},2,c);DrawTriangle((Vector2){x2,y2},(Vector2){x2-7,y2-5},(Vector2){x2-7,y2+5},c);}
static float clamp(float x,float a,float b){return fmaxf(a,fminf(b,x));}
static void metric(const char*name,const char*value,float x,float y,Color c){code(name,x,y,17,muted);code(value,x,y+24,27,c);}
static Rectangle axes(Rectangle r,int rows,int cols){
    fast_lines_begin();
    for(int i=0;i<=rows;i++){float y=r.y+r.height*i/rows;fast_line((Vector2){r.x,y},(Vector2){r.x+r.width,y},1,Fade(edge,.8f));}
    for(int i=0;i<=cols;i++){float x=r.x+r.width*i/cols;fast_line((Vector2){x,r.y},(Vector2){x,r.y+r.height},1,Fade(edge,.8f));}
    fast_lines_end();
    return r;
}
static void footer(const char*left,const char*right){DrawLine(20,734,1004,734,edge);fit(left,20,740,720,16,muted);fit(right,770,740,234,16,mint);}
static void header(const LabSnapshot*s,const char*title,const char*subtitle,const char*status,Color accent){
    (void)s;
    /* Keep long MCU/source names in independent columns with a 32px gutter. */
    float subtitle_size=21,subtitle_width=MeasureTextEx(body,subtitle,subtitle_size,.2f).x;
    if(subtitle_width>548)subtitle_size*=548/subtitle_width;
    ClearBackground(BLACK);code(title,20,15,25,mint);text(subtitle,20,51,subtitle_size,ink);
    fit(status,600,54,402,18,accent);DrawRectangle(20,85,984,3,edge);
    DrawRectangle(20,85,(int)(984*clamp((float)(displayed_system_time/LAB_SYSTEM_SECONDS),0,1)),3,mint);
}
static void power_schematic(double stage_t){
    const CircuitPowerDesign*d=circuit_power_design();
    panel((Rectangle){20,103,984,130},"NATIVE POWER PATH",amber);
    code("V_USR",36,153,20,amber);code("12V",36,181,25,ink);
    wire(119,180,160,180,amber);
    DrawRectangleLinesEx((Rectangle){163,149,221,65},2,amber);code("U300 / TPS543820",176,157,18,ink);code("BUCK   2.2 MHz",176,184,20,amber);
    wire(384,180,418,180,amber);
    for(int k=0;k<4;k++)DrawCircleLines(426+k*12,180,6,amber);
    code("L300  1uH",417,144,17,muted);wire(470,180,510,180,amber);
    code("5V",521,160,28,amber);code("88uF",516,196,18,muted);
    wire(574,180,616,180,mint);
    DrawRectangleLinesEx((Rectangle){619,149,235,65},2,mint);code("U200 / TLV1117LV33",629,157,18,ink);code("LINEAR REGULATOR",629,184,18,mint);
    wire(854,180,897,180,mint);code("3.3V",902,160,27,mint);code("20uF",902,196,18,muted);
    float px=130+(float)fmod(stage_t*.27,1)*760;DrawCircle((int)px,180,3,ink);
    (void)d;
}
static void draw_power(const LabSnapshot*s){
    double local=s->phase_time-lab_system_stage_begin(SYS_POWER);
    double duration=lab_system_stage_end(SYS_POWER)-lab_system_stage_begin(SYS_POWER);
    double progress=lab_system_clamp(local/duration,0,1);
    const CircuitPowerDesign*d=circuit_power_design();CircuitSwitchSample sample=circuit_switch_sample(local*.3e-6,.8);
    bool recorded=circuit_power_trace_count()>0;
    const char *input_error=circuit_power_trace_error();
    header(s,"POWER SUPPLY","TPS543820 buck / TLV1117LV33 LDO",*input_error?"TRACE REJECTED / PRIOR SOURCE RETAINED":recorded?"CSV RAILS + IDEAL SWITCH MODEL":"ANALYTICAL / 5V TARGET",*input_error?rose:recorded?cyan:amber);
    power_schematic(local);
    panel((Rectangle){20,245,612,225},"BUCK SWITCH + INDUCTOR",amber);
    code("12V",35,291,17,amber);code("SW",35,321,18,muted);code("0V",46,354,17,muted);
    code("1.6A",35,384,16,cyan);code("iL",35,406,18,muted);code("0A",46,433,16,muted);
    Rectangle p=axes((Rectangle){103,296,510,72},2,5),q=axes((Rectangle){103,389,510,53},2,5);
    Vector2 prev={0};fast_lines_begin();
    for(int i=0;i<=900;i++){double time=i/900.0*2e-6+local*.04e-6;CircuitSwitchSample z=circuit_switch_sample(time,.8);Vector2 a={p.x+p.width*i/900,p.y+p.height*(1-z.switch_v/12)};if(i){fast_line(prev,(Vector2){a.x,prev.y},1.7f,amber);fast_line((Vector2){a.x,prev.y},a,1.7f,amber);}prev=a;}
    for(int i=0;i<=600;i++){CircuitSwitchSample z=circuit_switch_sample(i/600.0*2e-6+local*.04e-6,.8);Vector2 a={q.x+q.width*i/600,q.y+q.height*(1-z.inductor_a/1.6)};if(i)fast_line(prev,a,2,cyan);prev=a;}
    fast_lines_end();
    code("0",103,446,16,muted);code("1.0",340,446,16,muted);code("2.0 us",547,446,16,muted);
    fit(TextFormat("D %.1f%%  /  ripple %.3f A pp",sample.duty*100,sample.inductor_pp_a),291,257,325,18,ink);
    panel((Rectangle){648,245,356,225},"5V RIPPLE / IDEAL",mint);
    Rectangle r=axes((Rectangle){697,302,289,111},4,4);double lo=1e9,hi=-1e9;
    fast_lines_begin();
    for(int i=0;i<=600;i++){CircuitSwitchSample z=circuit_switch_sample(i/600.0*1e-6+local*.04e-6,.8);double mv=(z.output_v-5)*1000;lo=fmin(lo,mv);hi=fmax(hi,mv);Vector2 a={r.x+r.width*i/600,r.y+r.height*(.5f-(float)mv/10)};if(i)fast_line(prev,a,2,mint);prev=a;}
    fast_lines_end();
    code("+5",659,296,16,muted);code("mV",657,330,16,muted);code("-5",659,398,16,muted);
    code("0",697,420,16,muted);code("1.0 us",919,420,16,muted);code(TextFormat("%.2f mV pp",hi-lo),757,445,18,ink);
    panel((Rectangle){20,483,612,177},recorded?"RECORDED RAIL RESPONSE":"SOFT-START / TARGET ENVELOPE",mint);
    double span=recorded?fmax(1e-6,circuit_power_trace_duration()):.003;
    Rectangle a=axes((Rectangle){78,528,377,94},2,3);
    double min_v=0,max_v=5.5;
    if(recorded)for(int i=0;i<=420;i++){CircuitPowerObservation z=circuit_power_observe(i/420.0*span);min_v=fmin(min_v,fmin(z.v5_v,z.v3_v));max_v=fmax(max_v,fmax(z.v5_v,z.v3_v));}
    if(recorded){if(min_v<0)min_v*=1.05;max_v*=1.05;}
    fast_lines_begin();
    for(int lane=0;lane<2;lane++)for(int i=0;i<=420;i++){
        double t=i/420.0*span;CircuitPowerObservation z=recorded?circuit_power_observe(t):circuit_power_envelope(t);
        double v=lane?z.v3_v:z.v5_v;Vector2 pt={a.x+a.width*i/420,a.y+a.height*(1-(float)((v-min_v)/(max_v-min_v)))};
        if(i)fast_line(prev,pt,2,lane?mint:amber);prev=pt;
    }
    float cx=a.x+a.width*(float)progress;fast_line((Vector2){cx,a.y},(Vector2){cx,a.y+a.height},1.5f,Fade(ink,.8f));
    fast_lines_end();
    CircuitPowerObservation obs=recorded?circuit_power_observe(progress*span):circuit_power_envelope(progress*span);
    code(TextFormat("%.1fV",max_v),24,523,16,amber);code(TextFormat("%.1fV",min_v),24,613,16,muted);code("0",78,631,17,muted);code(TextFormat("%.2f ms",span*1000),368,631,17,muted);
    code(TextFormat("%.2f V",obs.v5_v),474,534,27,amber);code(TextFormat("%.2f V",obs.v3_v),474,575,27,mint);code(recorded?TextFormat("t %.2f ms",progress*span*1000):"2ms START",474,626,17,muted);
    panel((Rectangle){648,483,356,177},"LOAD / ENERGY",cyan);
    code("0.4A load step / 10us",665,526,19,ink);
    code(TextFormat("C droop  %.1f mV",circuit_capacitor_droop_v(.4,10e-6)*1000),665,556,22,cyan);
    code("before feedback responds",665,586,17,muted);
    code(TextFormat("LDO heat %.2f W @0.3A",circuit_ldo_heat_w(5,3.3,.3)),665,621,19,amber);
    if(lab_quality("secondary.power_review_banner",1)>.5f){ /* original 1: an unchecked figure (above) */
        DrawRectangle(20,674,984,50,(Color){37,23,9,255});
        code(TextFormat("BOM REVIEW  R301 10k / R303 90k: divider target %.3fV, rail named 5V",circuit_exported_feedback_v()),32,682,18,amber);
        code("C312 22uF across FB; confirm value. Graphs assume intended 5V design.",32,705,17,ink);
    }
    footer(*input_error?input_error:recorded?"CSV rails / ideal switching model":"Model: 12V input / 0.8A load / 5mOhm ESR","");
    (void)d;
}
static void request_bytes(const AcqEvent*e,char*out,size_t capacity){
    size_t used=0;out[0]=0;for(int i=0;i<e->tx_len&&i<8;i++){int n=snprintf(out+used,capacity-used,"%s%02X",i?" ":"",e->tx[i]);if(n<0||(size_t)n>=capacity-used)break;used+=(size_t)n;}
    if(!e->tx_len)snprintf(out,capacity,"%s",e->operation==ACQ_MUX?"RF MUX SELECT":"FIELD / IRQ WAIT");
}
static void spi_trace(Rectangle r,const AcqEvent*event,double local){
    panel(r,event->tx_len?"ST25R100 / LAST RF TRANSMIT":"ST25R100 / REQA FIFO EXAMPLE",cyan);
    uint8_t bytes[ACQ_BYTES+1];size_t n=acq_spi_fifo_tx(event,bytes,sizeof(bytes));
    if(n<2){bytes[0]=0x5f;bytes[1]=0x26;n=2;}
    size_t total=n;if(n>5)n=5;
    fit(TextFormat("MODE 1 / 1MHz scenario / %zu of %zu bytes",n,total),r.x+15,r.y+46,r.width-30,20,muted);
    const char*names[3]={"/CS","SCLK","MOSI"};Color colors[3]={muted,mint,cyan};float left=r.x+79,width=r.width-96;int bits=(int)n*8;
    for(int lane=0;lane<3;lane++){
        float y=r.y+99+lane*55;code(names[lane],r.x+14,y-4,19,colors[lane]);DrawLineEx((Vector2){left,y+22},(Vector2){left+width,y+22},1,edge);
        Vector2 prev={left,y};
        /* Mode 1: data changes on rising SCLK, is sampled on falling SCLK. */
        fast_lines_begin();
        for(int k=0;k<=bits*2;k++){int bit=k>0?(k-1)/2:0;if(bit>=bits)bit=bits-1;int high=lane==0?0:lane==1?k%2:k==0?0:((bytes[bit/8]>>(7-bit%8))&1);Vector2 pt={left+width*k/(bits*2),y+(high?0:22)};if(k){fast_line(prev,(Vector2){pt.x,prev.y},1.6f,colors[lane]);fast_line((Vector2){pt.x,prev.y},pt,1.6f,colors[lane]);}prev=pt;}
        fast_lines_end();
    }
    for(size_t b=0;b<n;b++){float x=left+width*(float)b/n;DrawLineEx((Vector2){x,r.y+89},(Vector2){x,r.y+238},1,Fade(edge,.9f));code(TextFormat("%02X",bytes[b]),x+width/(float)n*.25f,r.y+249,23,b?ink:amber);}
    code("5F FIFO write / 6A transmit",r.x+15,r.y+r.height-30,19,muted);
    code(TextFormat("%zu us",n*8),r.x+r.width-80,r.y+r.height-30,19,cyan);
    float cursor=left+width*(float)fmod(local*.3,1);DrawLineEx((Vector2){cursor,r.y+90},(Vector2){cursor,r.y+239},1,Fade(ink,.65f));
}
static void draw_controller(const LabSnapshot*s,int stage){
    double begin=lab_system_stage_begin(stage),dur=lab_system_stage_end(stage)-begin;
    double elapsed=lab_system_clamp((s->phase_time-begin)/dur*15,0,15);AcqSnapshot a;acq_snapshot(s->final_board,elapsed,&a);
    header(s,"CONTROL / FOUR-CHAIN INVENTORY","CY8C624AAZI-S2D44 / 4 SPI banks",a.replay_rejected?a.source:a.modeled?"MODELED TRANSACTION REPLAY":"RECORDED FIRMWARE TRANSACTIONS",a.replay_rejected?rose:a.modeled?amber:cyan);
    panel((Rectangle){20,103,984,274},"SCHEDULER / ONE ANTENNA PER CHAIN",mint);
    fit(TextFormat("%02d / 64 complete   |   %.3f ms physical",a.completed,a.time_us/1000.),555,116,434,19,ink);
    for(int chain=0;chain<4;chain++){
        float y=159+chain*49;AcqEvent*e=&a.chain[chain];Color c=e->status==ACQ_TIMEOUT?muted:e->status==ACQ_CRC_ERROR?rose:mint;
        code(TextFormat("A%d",chain),37,y+6,23,c);
        for(int batch=0;batch<16;batch++){
            int sq=acq_square_for_batch(batch,chain);bool complete=(a.revealed>>sq)&1;bool active=batch==e->board*4+e->antenna;   /* each chain's own read (paced, they drift apart) */
            Rectangle cell={87+batch*32.5f,y,28,32};DrawRectangleRec(cell,Fade(c,complete?.23f:active?.13f:.025f));DrawRectangleLinesEx(cell,active?2:1,active?c:edge);
            if(complete)code(a.pieces[sq]==' '?".":TextFormat("%c",a.pieces[sq]),cell.x+8,cell.y+5,18,c);
        }
        fit(TextFormat("B%d / ANT%d  %c%d",e->board+1,e->antenna+1,'a'+e->square%8,1+e->square/8),624,y+1,211,18,ink);
        fit(acq_operation_name(e->operation),624,y+24,211,17,c);
        fit(acq_status_name(e->status),846,y+8,142,18,c);
    }
    AcqEvent selected=a.chain[0];
    if(!selected.tx_len){for(int k=1;k<=24;k++){AcqSnapshot earlier;acq_snapshot(s->final_board,fmax(0,elapsed-k*.012),&earlier);if(earlier.chain[0].tx_len){selected=earlier.chain[0];break;}}}
    spi_trace((Rectangle){20,391,590,334},&selected,s->phase_time);
    panel((Rectangle){626,391,378,334},"UID / ENROLLMENT",cyan);
    char bytes[96];request_bytes(&selected,bytes,sizeof(bytes));
    code("RF PAYLOAD",642,443,19,muted);fit(bytes,642,474,346,23,cyan);
    code("TAG UID",642,535,19,muted);
    const AcqEvent *tag=&a.chain[0];for(int i=0;i<4;i++)if(a.chain[i].uid_len){tag=&a.chain[i];break;}
    char uid[48]={0};size_t at=0;for(int i=0;i<tag->uid_len&&i<7;i++)at+=(size_t)snprintf(uid+at,sizeof(uid)-at,"%s%02X",i?" ":"",tag->uid[i]);
    fit(tag->uid_len?uid:"WAITING FOR ANTICOLLISION",642,566,346,23,ink);
    code("ENROLLED PIECE",642,628,19,muted);
    fit(TextFormat("%c%d  ->  %c",'a'+tag->square%8,tag->square/8+1,tag->piece==' '?'_':tag->piece),642,661,346,27,mint);
    if(a.replay_rejected){
        char reason[96];snprintf(reason,sizeof(reason),"Replay rejected: %.64s%s",a.replay_error,strlen(a.replay_error)>64?"...":"");
        footer(reason,"PRIOR SOURCE RETAINED");
    }
}
static void serial_wave(Rectangle r,const uint8_t*wire_bytes,size_t n,double local){
    panel(r,"SCB5 -> KITPROG3 / UART 8N1",cyan);
    int byte=(int)(local*.6)%((int)n);uint8_t b=wire_bytes[byte];
    code(TextFormat("byte %02d/%zu   0x%02X   115200 baud scenario",byte+1,n,b),r.x+16,r.y+43,20,ink);
    Rectangle p=axes((Rectangle){r.x+65,r.y+91,r.width-86,75},2,10);Vector2 prev={0};
    for(int bit=0;bit<10;bit++){
        int high=circuit_uart_level(b,bit);float x=p.x+p.width*bit/10,y=p.y+(high?0:p.height);
        if(bit)DrawLineEx(prev,(Vector2){x,y},2,cyan);DrawLineEx((Vector2){x,y},(Vector2){x+p.width/10,y},2,cyan);prev=(Vector2){x+p.width/10,y};
        const char*name=bit==0?"START":bit==9?"STOP":TextFormat("D%d",bit-1);fit(name,x+3,p.y+p.height+12,p.width/10-6,17,bit==0?amber:muted);
        if(bit>0&&bit<9)code(TextFormat("%d",high),x+p.width/20-5,p.y+29,19,ink);
    }
    code("3.3V",r.x+12,p.y-7,16,muted);code("0V",r.x+24,p.y+p.height-12,16,muted);
    code("0",p.x,r.y+r.height-26,17,muted);code("43.40",p.x+p.width*.45f,r.y+r.height-26,17,muted);code("86.81 us",p.x+p.width-98,r.y+r.height-26,17,muted);
}
static void digit(int value,float x,float y){
    static const int mask[10]={0x3f,6,0x5b,0x4f,0x66,0x6d,0x7d,7,0x7f,0x6f};int m=mask[value%10];
    const float v[7][4]={{4,0,24,0},{26,3,26,23},{26,29,26,49},{4,52,24,52},{2,29,2,49},{2,3,2,23},{4,26,24,26}};
    for(int i=0;i<7;i++)DrawLineEx((Vector2){x+v[i][0],y+v[i][1]},(Vector2){x+v[i][2],y+v[i][3]},3,Fade(mint,(m>>i)&1?.95f:.1f));
}
/* The SYS_SENSOR screen before the live control board (a modeled serial frame and an
 * example display). secondary.sensor_modeled = 1 brings it back for comparison; the
 * show draws the live board (secondary_sensor.c). */
static void draw_sensor(const LabSnapshot*s){
    double local=s->phase_time-lab_system_stage_begin(SYS_SENSOR);
    uint8_t frame[LAB_STATE_FRAME_BYTES],wire_bytes[LAB_STATE_WIRE_MAX];lab_state_frame(s,1,frame);size_t n=lab_state_cobs(frame,wire_bytes);
    header(s,"SENSOR / CONTROL AND HOST BRIDGE","SPI receive > framed serial output","MODELED / PROPOSED HOST FRAMING",amber);
    const char *name[4]={"SCB2 / SPI","U300 / PSoC6","SCB5 / UART","U305 / KitProg3"};
    const char *role[4]={"J302 receives state","validate + commit","P5.1 TX / P5.0 RX","USB CDC -> Pi"};
    for(int i=0;i<4;i++){Rectangle r={20+i*250.f,105,234,112};panel(r,name[i],i==3?cyan:mint);fit(role[i],r.x+14,r.y+52,206,18,ink);if(i<3)code(i==0?"MOSI MISO SCLK SS":i==1?"64 cells / atomic":"8 bits / N / 1",r.x+14,r.y+82,17,muted);if(i<3)wire(r.x+r.width,160,r.x+250,160,mint);}
    serial_wave((Rectangle){20,233,984,247},wire_bytes,n,local);
    panel((Rectangle){20,494,485,230},"PROPOSED BOARD SNAPSHOT",mint);
    metric("CELLS","64",36,536,mint);metric("FRAME",TextFormat("%zu bytes",n),168,536,cyan);metric("CRC16",TextFormat("%02X%02X",frame[74],frame[75]),356,536,amber);
    code("BOARD_STATE / version 1",36,607,23,ink);
    code("COBS / CRC16-CCITT-FALSE",36,648,21,mint);
    code("66 payload bytes / 64 cells + move",36,690,19,muted);
    panel((Rectangle){521,494,483,230},"SCB6 / I2C PERIPHERALS",cyan);
    code("U700       buttons / encoder",537,538,20,ink);
    code("U800..803  four VDMR10C0 digits",537,570,20,ink);
    code("TCA9534A   0x38..3F / straps",537,602,19,cyan);
    code("REG00 input / REG01 output",537,633,18,muted);
    code("REG03 direction: 1 = input",537,659,18,muted);
    code("TAS5441    audio amplifier",537,691,19,ink);
    for(int i=0;i<4;i++)digit(i==2?6:i==3?4:0,840+i*34.f,656);
}
static void draw_host(const LabSnapshot*s,int stage){
    uint8_t frame[LAB_STATE_FRAME_BYTES],bytes[LAB_STATE_WIRE_MAX];lab_state_frame(s,1,frame);size_t n=lab_state_cobs(frame,bytes);
    char decoded[64];int from=0,to=0;int valid=lab_state_decode(bytes,n,decoded,&from,&to);
    header(s,stage==SYS_CRT?"HOST / VGA OUTPUT":"HOST / BOARD STATE","Position / search input","MODELED TRANSPORT",cyan);
    panel((Rectangle){20,104,984,112},"ATOMIC RECEIVE PIPELINE",mint);
    const char*steps[4]={"COBS DECODE","CRC16 CHECK","CELL VALIDATE","BOARD COMMIT"};
    for(int i=0;i<4;i++){float x=38+i*242;code(steps[i],x,154,21,i==3?mint:cyan);if(i<3)wire(x+189,165,x+223,165,muted);}
    panel((Rectangle){20,231,618,337},"BOARD PAYLOAD / 64 CELLS",cyan);
    for(int row=0;row<4;row++)for(int col=0;col<16;col++){
        int k=row*16+col;float x=36+col*36,y=294+row*47;bool active=(int)(s->phase_time*10)%64==k;
        if(active)DrawRectangle((int)x-3,(int)y-4,31,30,Fade(mint,.17f));
        code(TextFormat("%02X",frame[8+k]),x,y,22,frame[8+k]?ink:muted);
    }
    code("P1 N2 B3 R4 Q5 K6 / dark +8",36,523,21,mint);
    panel((Rectangle){654,231,350,337},"VALIDATION",mint);
    metric("DECODE",valid?"PASS":"FAIL",671,278,valid?mint:rose);
    metric("UART FRAME",TextFormat("%zu bytes",n),671,378,cyan);
    code(TextFormat("%.3f ms @115200",n*10.0/115200*1000),671,459,23,ink);
    fit(from<0?"MOVE: HOST DIFF PENDING":TextFormat("MOVE %c%d -> %c%d",'a'+from%8,from/8+1,'a'+to%8,to/8+1),671,521,315,23,amber);
    panel((Rectangle){20,582,984,142},"SEARCH",mint);
    metric("DEPTH",TextFormat("%d",s->stats.completed_depth),37,628,mint);
    metric("VISITED",TextFormat("%llu",(unsigned long long)s->stats.nodes_visited),283,628,ink);
    metric("TT HITS",TextFormat("%llu",(unsigned long long)s->stats.tt_hits),530,628,cyan);
    metric("EVALUATION",TextFormat("%+.2f",s->score_cp/100.f),781,628,amber);
}
void secondary_system_init(Font bf,Font mf){
    body=bf;mono=mf;const char*path=getenv("LAB_POWER_TRACE");
    secondary_sensor_init(bf,mf);
    if(path&&*path&&!circuit_power_load_csv(path))fprintf(stderr,"Power trace rejected: %s\n",path);
}
void secondary_system_draw(const LabSnapshot*s,int width,int height){
    (void)width;(void)height;displayed_system_time=s->phase_time;
    /* Pausing changes only playback rate. Primary navigation seeks the shared
     * timeline, so this display must never substitute an inspection midpoint. */
    int stage=lab_system_stage(s->phase_time);
    if(stage==SYS_POWER)draw_power(s);
    else if(stage==SYS_CHESS||stage==SYS_RFID)draw_controller(s,stage);
    else if(stage==SYS_SENSOR){
        /* secondary.sensor_modeled (default 0): 1 = the old modeled screen instead of the live board */
        if(lab_quality("secondary.sensor_modeled",0)>.5f)draw_sensor(s);
        else secondary_sensor_draw(s,width,height);
    }
    else draw_host(s,stage);
}

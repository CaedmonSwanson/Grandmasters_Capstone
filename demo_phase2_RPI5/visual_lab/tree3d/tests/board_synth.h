#ifndef LAB_BOARD_SYNTH_H
#define LAB_BOARD_SYNTH_H
/* TEST ONLY. A stand-in for the control board's firmware (visual_lab/board_io/
 * PROTOCOL.txt) and for the primary's bookkeeping of what it reads
 * (presentation.h, LabBoardIO), for the secondary's offline tests:
 * sensor_history_test.c, secondary_render_test.c and sensor_synth_rec.c.
 * It is never linked into a display program: the show only ever draws what the
 * real board sent. Times: tau = seconds since the stand-in started; the board's
 * clock is board_base_us + tau (32 bits, wraps); the primary's clock is
 * host_base + tau. A line reaches the primary after the UART has sent it
 * (10 bits a byte at 115200 baud, one line after the other) and ~1 ms of USB, and
 * the primary reads the port once a frame (70 a second, board_link_poll): every
 * line read in one frame carries that frame's time. */
#include "../presentation.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SYN_PENDING 4096
typedef struct {
    double tau,board_base_us,host_base,uart_free;
    int value; uint8_t seg[4],leds,buttons,ab,found; uint32_t writes,errors;
    int powered,port,playing; double power_tau;
    double next_hb,next_probe,last_line_tau;
    LabBoardEvent made[SYN_PENDING]; double made_tau[SYN_PENDING]; int nmade;      /* made by the board, not yet sent */
    struct { int value; uint8_t leds,buttons,ab; uint32_t writes; } now;            /* the board as its sent lines say, for @HB */
    LabBoardEvent pending[SYN_PENDING]; double arrive[SYN_PENDING]; int npending; /* sent, not yet read by the primary */
    LabBoardIO io;   /* the primary's view, as a STATE would carry it */
    uint32_t seq;
} BoardSynth;

static const uint8_t syn_digit[10]={0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};

static inline uint32_t syn_board_us(const BoardSynth *s,double tau){
    double us=s->board_base_us+tau*1e6;us-=4294967296.0*(double)(uint64_t)(us/4294967296.0);return (uint32_t)us;
}
/* One board line made at board time tau (a scenario may make lines ahead of time:
 * they go out in the order of their times, see syn_uart). */
static inline LabBoardEvent *syn_line(BoardSynth *s,double tau,int kind,const char *raw){
    if(s->nmade>=SYN_PENDING||!s->powered||tau<s->power_tau)return NULL;
    LabBoardEvent *e=&s->made[s->nmade];memset(e,0,sizeof(*e));
    e->kind=(uint8_t)kind;e->board_us=syn_board_us(s,tau);
    snprintf(e->raw,sizeof(e->raw),"%s",raw);
    s->made_tau[s->nmade++]=tau;
    return e;
}
/* The UART: every line made by tau leaves in the order the board made it (a heartbeat
 * every 0.5 s among them, saying what the lines before it said); the primary reads it
 * at its next frame after the bytes and ~1 ms of USB. */
static inline void syn_send(BoardSynth *s,const LabBoardEvent *e,double t){
    double start=t>s->uart_free?t:s->uart_free,done=start+(strlen(e->raw)+1)*10.0/115200;
    s->uart_free=done;
    if(s->npending<SYN_PENDING){s->pending[s->npending]=*e;s->arrive[s->npending++]=ceil((done+.001)*70-1e-9)/70;}
    switch(e->kind){
    case LAB_BEV_ENC:s->now.ab=e->a;break;
    case LAB_BEV_DETENT:case LAB_BEV_DIGITS:case LAB_BEV_HELLO:s->now.value=e->value;break;
    case LAB_BEV_BUTTON:s->now.buttons=(uint8_t)(e->b?s->now.buttons|1u<<e->a:s->now.buttons&~(1u<<e->a));break;
    case LAB_BEV_LEDS:s->now.leds=e->a;break;
    case LAB_BEV_I2C:s->now.writes++;break;
    default:break;
    }
}
static inline void syn_uart(BoardSynth *s,double tau){
    for(;;){
        int best=-1;
        for(int i=0;i<s->nmade;i++)if(s->made_tau[i]<=tau&&(best<0||s->made_tau[i]<s->made_tau[best]))best=i;
        if(s->powered&&s->next_hb<=tau&&(best<0||s->next_hb<s->made_tau[best])){
            double t=s->next_hb;s->next_hb+=.5;
            LabBoardEvent e;memset(&e,0,sizeof(e));e.kind=LAB_BEV_HEARTBEAT;e.board_us=syn_board_us(s,t);
            e.value=s->now.value;e.a=s->now.leds;e.b=s->now.buttons;e.c=s->now.ab;
            snprintf(e.raw,sizeof(e.raw),"@HB %u %d %02X %02X %d %u %u",e.board_us,e.value,e.a,e.b,e.c,s->now.writes,s->errors);
            syn_send(s,&e,t);continue;
        }
        if(best<0)break;
        double t=s->made_tau[best];LabBoardEvent e=s->made[best];
        memmove(&s->made[best],&s->made[best+1],sizeof(s->made[0])*(size_t)(s->nmade-best-1));
        memmove(&s->made_tau[best],&s->made_tau[best+1],sizeof(s->made_tau[0])*(size_t)(s->nmade-best-1));
        s->nmade--;
        syn_send(s,&e,t);
    }
}
static inline void syn_segments(int value,uint8_t seg[4]){
    int d[4]={value/1000%10,value/100%10,value/10%10,value%10};
    for(int i=0;i<4;i++)seg[i]=syn_digit[d[i]];
}
static inline double syn_i2c(BoardSynth *s,double tau,int address,int reg,int data){
    char raw[64];int us=290+(int)(s->writes*7%23);
    snprintf(raw,sizeof(raw),"@I2C %u %02X W %02X %02X A %d",syn_board_us(s,tau),address,reg,data,us);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_I2C,raw);
    if(e){e->a=(uint8_t)address;e->b=2;e->c=1;e->data[0]=(uint8_t)reg;e->data[1]=(uint8_t)data;e->duration_us=(uint16_t)us;}
    s->writes++;return tau+us*1e-6+25e-6;
}
static inline uint8_t syn_led_port(uint8_t leds){return (uint8_t)((leds&1?0x80:0)|(leds&2?0x40:0)|(leds&4?0x20:0));}
static inline double syn_leds(BoardSynth *s,double tau,uint8_t leds){
    tau=syn_i2c(s,tau,0x20,0x01,syn_led_port(leds));s->leds=leds;
    char raw[64];snprintf(raw,sizeof(raw),"@LED %u %02X",syn_board_us(s,tau),leds);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_LEDS,raw);if(e)e->a=leds;
    return tau+40e-6;
}
static inline double syn_show(BoardSynth *s,double tau,int value,bool all){
    uint8_t seg[4];syn_segments(value,seg);
    for(int i=0;i<4;i++)if(all||seg[i]!=s->seg[i])tau=syn_i2c(s,tau,0x24+i,0x01,(uint8_t)~seg[i]);
    memcpy(s->seg,seg,4);s->value=value;
    char raw[64];snprintf(raw,sizeof(raw),"@DIG %u %d %02X %02X %02X %02X",syn_board_us(s,tau),value,seg[0],seg[1],seg[2],seg[3]);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_DIGITS,raw);
    if(e){e->value=value;memcpy(e->data,seg,4);}
    return tau+40e-6;
}
static inline void syn_hello(BoardSynth *s,double tau){
    char raw[64];snprintf(raw,sizeof(raw),"@HELLO ece453-ctl 1 %02X %d",s->found,s->now.value);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_HELLO,raw);if(e){e->a=s->found;e->value=s->now.value;}
}
/* The board's supply comes on: it boots, says hello and configures its expanders. */
static inline void syn_power_on(BoardSynth *s,double tau,int value){
    s->powered=1;s->power_tau=tau;s->leds=0;s->buttons=0;s->ab=3;s->found=0xF1;s->value=value;s->next_hb=tau+.5;
    s->now.value=value;s->now.leds=0;s->now.buttons=0;s->now.ab=3;
    syn_hello(s,tau);tau+=2e-3;
    tau=syn_i2c(s,tau,0x20,0x03,0x1F);tau=syn_i2c(s,tau,0x20,0x01,0x00);
    for(int i=0;i<4;i++)tau=syn_i2c(s,tau,0x24+i,0x03,0x00);
    memset(s->seg,0,4);tau=syn_show(s,tau,value,true);
    char raw[64];snprintf(raw,sizeof(raw),"@LED %u 00",syn_board_us(s,tau));syn_line(s,tau,LAB_BEV_LEDS,raw);
}
/* One detent of the dial: four quadrature edges, the step, the digit writes, the number. */
static inline double syn_turn(BoardSynth *s,double tau,int dir,double period){
    static const uint8_t cw[4]={1,0,2,3},ccw[4]={2,0,1,3};
    char raw[64];
    for(int k=0;k<4;k++){
        tau+=period/4;s->ab=dir>0?cw[k]:ccw[k];
        snprintf(raw,sizeof(raw),"@ENC %u %d",syn_board_us(s,tau),s->ab);
        LabBoardEvent *e=syn_line(s,tau,LAB_BEV_ENC,raw);if(e)e->a=s->ab;
    }
    int value=(s->value+(dir>0?1:9999))%10000;tau+=30e-6;
    snprintf(raw,sizeof(raw),"@DET %u %+d %d",syn_board_us(s,tau),dir>0?1:-1,value);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_DETENT,raw);if(e){e->a=dir>0?1:2;e->value=value;}
    return syn_show(s,tau+20e-6,value,false);
}
static inline double syn_button(BoardSynth *s,double tau,int which,int down){
    static const char *names[3]={"DIAL","S400","S900"};
    char raw[64];snprintf(raw,sizeof(raw),"@BTN %u %s %d",syn_board_us(s,tau),names[which],down);
    LabBoardEvent *e=syn_line(s,tau,LAB_BEV_BUTTON,raw);if(e){e->a=(uint8_t)which;e->b=(uint8_t)down;}
    s->buttons=(uint8_t)(down?s->buttons|1u<<which:s->buttons&~(1u<<which));
    tau+=30e-6;
    if(which==LAB_BOARD_BTN_S400)tau=syn_leds(s,tau,(uint8_t)(down?s->leds|1:s->leds&~1));
    if(which==LAB_BOARD_BTN_S900)tau=syn_leds(s,tau,(uint8_t)(down?s->leds|2:s->leds&~2));
    return tau;
}
/* A command the primary sends to the board (it appears among the events at once). */
static inline void syn_deliver(BoardSynth *s,LabBoardEvent *e,double arrive_tau);
static inline void syn_sent(BoardSynth *s,double tau,const char *text){
    LabBoardEvent e;memset(&e,0,sizeof(e));e.kind=LAB_BEV_SENT;snprintf(e.raw,sizeof(e.raw),"%s",text);
    syn_deliver(s,&e,tau);
}
/* The dial's push: the primary plays or pauses the show and tells the board (D510). */
static inline double syn_dial_press(BoardSynth *s,double tau){
    tau=syn_button(s,tau,LAB_BOARD_BTN_DIAL,1);
    s->playing=!s->playing;
    double answer=tau+.012;
    return answer; /* the caller sends P at "answer" (the primary's reaction), then syn_play */
}
static inline double syn_play(BoardSynth *s,double tau){
    syn_sent(s,tau,s->playing?"P 1":"P 0");
    return syn_leds(s,tau+.003,(uint8_t)(s->playing?s->leds|4:s->leds&~4));
}
/* The primary's reader: a line arrives, it is counted, its state kept, the event numbered. */
static inline void syn_deliver(BoardSynth *s,LabBoardEvent *e,double arrive_tau){
    LabBoardIO *io=&s->io;
    e->seq=++s->seq;e->host_seconds=s->host_base+arrive_tau;
    if(e->kind!=LAB_BEV_SENT){
        io->lines++;io->last_seconds=e->host_seconds;s->last_line_tau=arrive_tau;
        switch(e->kind){
        case LAB_BEV_HELLO:snprintf(io->firmware,sizeof(io->firmware),"ece453-ctl 1");io->expanders=e->a;io->value=e->value;break;
        case LAB_BEV_HEARTBEAT:io->value=e->value;io->leds=e->a;io->buttons=e->b;io->enc_ab=e->c;
                               sscanf(e->raw,"@HB %*u %*d %*x %*x %*d %u %u",&io->i2c_writes,&io->i2c_errors);break;
        case LAB_BEV_ENC:io->enc_ab=e->a;break;
        case LAB_BEV_DETENT:io->value=e->value;break;
        case LAB_BEV_BUTTON:io->buttons=(uint8_t)(e->b?io->buttons|1u<<e->a:io->buttons&~(1u<<e->a));break;
        case LAB_BEV_LEDS:io->leds=e->a;break;
        case LAB_BEV_DIGITS:io->value=e->value;memcpy(io->segments,e->data,4);break;
        default:break;
        }
    }
    if(io->count==LAB_BOARD_EVENTS){memmove(io->events,io->events+1,sizeof(io->events[0])*(LAB_BOARD_EVENTS-1));io->count--;}
    io->events[io->count++]=*e;
}
/* Run the board and the primary up to tau: heartbeats, deliveries, probes, status. */
static inline void syn_at(BoardSynth *s,double tau){
    syn_uart(s,tau);
    int done=0;
    while(done<s->npending&&s->arrive[done]<=tau){if(s->port)syn_deliver(s,&s->pending[done],s->arrive[done]);done++;}
    if(done){memmove(s->pending,s->pending+done,sizeof(s->pending[0])*(size_t)(s->npending-done));
             memmove(s->arrive,s->arrive+done,sizeof(s->arrive[0])*(size_t)(s->npending-done));s->npending-=done;}
    s->tau=tau;
    LabBoardIO *io=&s->io;
    io->status=!s->port?LAB_BOARD_ABSENT:s->io.lines&&tau-s->last_line_tau<2?LAB_BOARD_LIVE:LAB_BOARD_PORT;
    if(s->port&&io->status==LAB_BOARD_PORT&&tau>=s->next_probe){syn_sent(s,tau,"?");s->next_probe=tau+2;if(s->powered)syn_hello(s,tau+.004);}
}
static inline void syn_init(BoardSynth *s,double board_base_us,double host_base){
    memset(s,0,sizeof(*s));s->board_base_us=board_base_us;s->host_base=host_base;s->io.value=-1;s->ab=3;
}
static inline void syn_open_port(BoardSynth *s,const char *name){
    s->port=1;snprintf(s->io.port,sizeof(s->io.port),"%s",name);s->next_probe=s->tau;
}
/* A new primary process: its clock and its numbering start again; it opens the port anew. */
static inline void syn_restart_primary(BoardSynth *s,double tau){
    LabBoardIO fresh;memset(&fresh,0,sizeof(fresh));fresh.value=-1;
    snprintf(fresh.port,sizeof(fresh.port),"%s",s->io.port);s->io=fresh;s->seq=0;
    s->host_base=-tau+.8; /* GetTime of the new process: 0.8 s at this moment */
    s->next_probe=tau;s->last_line_tau=-100;
}

/* The link and this display around the stand-in: the primary publishes a STATE 30 times
 * a second (while the link is up), this display runs 60 frames a second and hands the
 * newest STATE's board section to the history, as secondary_main.c does. Its clock is
 * tau + local_offset. */
#include "../sensor_history.h"
typedef struct {
    BoardSynth syn; SensorHistory *h; LabBoardIO state;
    double frame,next_state,local_offset; uint64_t session; int link_up,have_state;
} SynRun;
static inline void synrun_init(SynRun *r,SensorHistory *h,double board_base_us,double host_base,double local_offset){
    memset(r,0,sizeof(*r));syn_init(&r->syn,board_base_us,host_base);r->h=h;r->local_offset=local_offset;
    r->session=0x1111;r->link_up=1;sensor_history_reset(h);
}
static inline double synrun_now(const SynRun *r){return r->frame+r->local_offset;}
static inline void synrun_until(SynRun *r,double tau){
    while(r->frame+1e-9<tau){
        r->frame+=1/60.0;syn_at(&r->syn,r->frame);
        if(r->frame+1e-9>=r->next_state){r->next_state+=1/30.0;if(r->link_up){r->state=r->syn.io;r->have_state=1;}}
        if(r->have_state)sensor_history_ingest(r->h,&r->state,r->session,synrun_now(r));
    }
}
#endif

/* TEST ONLY: a link recording (visual_lab/link/link_replay.c's file format) of a master
 * holding the show in the control board stage (system phase, SYS_SENSOR, paused) while
 * the test-only board stand-in (board_synth.h) is used: for timing the real secondary
 * program's control board screen on the Pi 3B+ without the Pi 5 or the board.
 *
 *   build/sensor_synth_rec OUT.e453rec [--seconds 70] [--load busy|idle]
 *     busy: the dial turning all the time (ten detents a second, direction changing),
 *           SW400 held for a second every 7 s, SW900 pressed every 5 s, the dial's push
 *           every 11 s: the screen's heaviest case (about 100 board lines a second)
 *     idle: heartbeats only
 *   then on the Pi 3B+: build/link_replay serve --in OUT.e453rec --port 45360 --once
 *   and the secondary with --master 127.0.0.1 --port 45360 (LAB_FRAME_TIMING=1).
 * STATE goes out 30 times a second, as the master sends it. Never part of the show. */
#include "board_synth.h"
#include "../../link/link_proto.h"
#include "../../link/link_wire.h"
#include <stdlib.h>

static bool record(FILE *f,uint64_t at_us,uint16_t type,const uint8_t *payload,uint32_t length){
    uint8_t header[16];LinkWriter w;lw_init(&w,header,sizeof(header));
    lw_u64(&w,at_us);lw_u16(&w,type);lw_u16(&w,0);lw_u32(&w,length);
    return fwrite(header,1,16,f)==16&&fwrite(payload,1,length,f)==length;
}
int main(int argc,char **argv){
    if(argc<2){fprintf(stderr,"usage: %s OUT.e453rec [--seconds N] [--load busy|idle]\n",argv[0]);return 2;}
    double seconds=70;bool busy=true;
    for(int i=2;i+1<argc;i+=2){
        if(!strcmp(argv[i],"--seconds"))seconds=atof(argv[i+1]);
        else if(!strcmp(argv[i],"--load"))busy=strcmp(argv[i+1],"idle")!=0;
        else{fprintf(stderr,"unknown option %s\n",argv[i]);return 2;}
    }
    FILE *f=fopen(argv[1],"wb");if(!f){fprintf(stderr,"cannot write %s\n",argv[1]);return 1;}
    fwrite("E453REC1",1,8,f);
    static BoardSynth syn;syn_init(&syn,4294967296.0-40e6,5000); /* the board's clock wraps 40 s in */
    syn_open_port(&syn,"/dev/ttyACM0");syn_power_on(&syn,.2,4321);syn.playing=1;
    static LabSnapshot s;memset(&s,0,sizeof(s));
    s.version=LAB_SNAPSHOT_VERSION;s.phase=LAB_PHASE_SYSTEM;s.paused=1;s.playback_rate=0;s.manual_layer=-1;s.inspected_board=-1;
    s.tree_duration=LAB_TREE_SECONDS;s.phase_time=29;s.time=LAB_TREE_SECONDS+LAB_RFID_SECONDS+LAB_SCAN_SECONDS+s.phase_time;
    memset(s.root_board,' ',64);memcpy(s.board,s.root_board,64);memcpy(s.final_board,s.root_board,64);
    snprintf(s.live_status,sizeof(s.live_status),"control board timing (test-only stand-in)");
    LinkStateMeta meta;memset(&meta,0,sizeof(meta));meta.session=1;meta.epoch=1;
    meta.rfid_seconds=LAB_RFID_SECONDS;meta.scan_seconds=LAB_SCAN_SECONDS;meta.system_seconds=LAB_SYSTEM_SECONDS;
    static uint8_t buffer[LINK_STATE_MAX_BYTES];
    double next_turn=1.0,next_s400=3.0,next_s900=2.0,next_dial=6.0,s400_up=-1;int dir=1,turns=0;bool p_sent=false;
    unsigned states=0;size_t biggest=0;
    for(int frame=1;frame/60.0<=seconds;frame++){
        double tau=frame/60.0;
        if(!p_sent&&tau>=.5){syn_at(&syn,tau);syn_play(&syn,tau);p_sent=true;}
        if(busy){
            if(tau>=next_turn){syn_turn(&syn,tau,dir,.06);next_turn+=.1;if(++turns%30==0)dir=-dir;}
            if(tau>=next_s900){syn_button(&syn,tau,LAB_BOARD_BTN_S900,1);syn_button(&syn,tau+.18,LAB_BOARD_BTN_S900,0);next_s900+=5;}
            if(tau>=next_s400){syn_button(&syn,tau,LAB_BOARD_BTN_S400,1);s400_up=tau+1;next_s400+=7;}
            if(s400_up>0&&tau>=s400_up){syn_button(&syn,tau,LAB_BOARD_BTN_S400,0);s400_up=-1;}
            if(tau>=next_dial){double t=syn_dial_press(&syn,tau);syn_at(&syn,t);syn_play(&syn,t);syn_button(&syn,tau+.2,LAB_BOARD_BTN_DIAL,0);next_dial+=11;}
        }
        syn_at(&syn,tau);
        if(frame%2==0){ /* 30 STATEs a second */
            s.live_board=syn.io;meta.seq=++states;meta.master_us=(uint64_t)(tau*1e6);
            size_t n=link_encode_state(&meta,&s,buffer,sizeof(buffer));
            if(!n){fprintf(stderr,"STATE too large\n");return 1;}
            if(n>biggest)biggest=n;
            if(!record(f,(uint64_t)(tau*1e6),LINK_MSG_STATE,buffer,(uint32_t)n)){fprintf(stderr,"write failed\n");return 1;}
        }
    }
    if(fclose(f)){fprintf(stderr,"write failed\n");return 1;}
    printf("%s: %.0f s, %u STATEs (largest %zu bytes), %u board events (%s; TEST-ONLY data)\n",argv[1],seconds,states,biggest,syn.seq,busy?"busy":"idle");
    return 0;
}

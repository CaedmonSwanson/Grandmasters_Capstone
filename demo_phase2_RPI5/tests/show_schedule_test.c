/* Headless checks of the show's schedule (visual_lab/tree3d/show.c, master
 * side) and its timeline arithmetic. No window, no GPU, no ffmpeg.
 * Build and run with: make check_show */
#include "../visual_lab/tree3d/show.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures,checks;
#define CHECK(condition,...) do{checks++;if(!(condition)){failures++;printf("FAIL %s:%d: ",__FILE__,__LINE__);printf(__VA_ARGS__);printf("\n");}}while(0)
#define VIDEO 499.134

int main(void){
    LabShowConfig c;lab_show_config_defaults(&c,true);
    CHECK(c.loops==2&&c.title_seconds==8&&c.black_seconds==1&&c.cut_seconds==260&&c.prefetch_seconds>=3,"defaults: 2 loops, 1 s black, 8 s title, cut at 260 s, prefetch at least 3 s ahead");
    CHECK(strstr(c.video,"phase2_media/capstone_1600x1200.mp4")&&!strcmp(c.decoder,"software"),"primary default file and decoder (%s, %s)",c.video,c.decoder);
    LabShowConfig s3;lab_show_config_defaults(&s3,false);
    CHECK(strstr(s3.video,"capstone_1024x768.mp4")&&!strcmp(s3.decoder,"v4l2m2m"),"secondary default file and decoder (%s, %s)",s3.video,s3.decoder);

    /* The sequence: 2 loops, part 1, 2 loops, part 2, 2 loops, part 1 ... */
    LabShowMaster m;lab_show_master_init(&m,&c,true,false);
    int order[6]={0};uint64_t now=1000000;
    for(int i=0;i<6;i++){
        CHECK(!lab_show_master_due(&m),"not due before the first loop of a pair");
        CHECK(!lab_show_master_loop_done(&m),"the first loop of a pair ends without an interlude");
        CHECK(lab_show_master_due(&m),"the end of the second loop is flagged ahead (no prefetch at the end of SYSTEM)");
        CHECK(lab_show_master_loop_done(&m),"the second loop of a pair starts the interlude");
        lab_show_master_begin(&m,now,VIDEO);order[i]=m.state.segment;
        CHECK(lab_show_master_active(&m)&&!lab_show_master_due(&m)&&!lab_show_master_loop_done(&m),"no loop counted while an interlude plays");
        lab_show_master_end(&m);now+=600000000;
    }
    CHECK(order[0]==1&&order[1]==2&&order[2]==1&&order[3]==2&&order[4]==1&&order[5]==2,"parts alternate 1,2,1,2 (%d %d %d %d %d %d)",order[0],order[1],order[2],order[3],order[4],order[5]);

    /* Part 1: 0 to 4:20 exactly; part 2: 4:20 to the end; titles. */
    lab_show_master_init(&m,&c,true,false);lab_show_master_begin(&m,now,VIDEO);LinkShow p1=m.state;lab_show_master_end(&m);
    lab_show_master_begin(&m,now,VIDEO);LinkShow p2=m.state;
    CHECK(p1.video_start==0&&p1.video_end==260&&p2.video_start==260&&fabs(p2.video_end-VIDEO)<1e-9,"parts are 0-260 and 260-end");
    CHECK(!strcmp(p1.title,"Color Test 1/2")&&!strcmp(p2.title,"Color Test 2/2"),"titles (%s / %s)",p1.title,p2.title);
    CHECK(!strcmp(p1.line1,"Really just an excuse to finally edit some of this footage")&&!strcmp(p1.line2,"Shoutout Thomas Scoles for always being down for these epics"),"title lines");
    CHECK(p1.epoch!=p2.epoch,"every interlude has its own epoch");
    /* 260 s is frame 7800 at 30 fps: part 1's last frame is 7799, part 2's first 7800. */
    CHECK((long)floor(lab_show_video_time(&p1,p1.black_seconds+p1.title_seconds+259.99)*30+1e-3)==7799,"part 1 ends on frame 7799");
    CHECK((long)floor(lab_show_video_time(&p2,p2.black_seconds+p2.title_seconds)*30+1e-3)==7800,"part 2 starts on frame 7800");

    /* Stages and the interlude clock. */
    CHECK(lab_show_stage(&p1,.5)==LAB_SHOW_BLACK&&lab_show_stage(&p1,1.0)==LAB_SHOW_TITLE&&lab_show_stage(&p1,8.99)==LAB_SHOW_TITLE,"black for 1 s, then the title");
    CHECK(lab_show_stage(&p1,9.0)==LAB_SHOW_VIDEO&&lab_show_stage(&p1,268.99)==LAB_SHOW_VIDEO&&lab_show_stage(&p1,269.0)==LAB_SHOW_DONE,"video 9-269 s, then done");
    CHECK(fabs(lab_show_length(&p1)-269)<1e-9&&fabs(lab_show_length(&p2)-(9+VIDEO-260))<1e-9,"lengths");
    LinkShow none={0};CHECK(lab_show_stage(&none,5)==LAB_SHOW_NONE,"no interlude: nothing to draw");
    uint64_t t0=p2.base_us;
    CHECK(fabs(lab_show_master_time(&m,t0+3500000)-3.5)<1e-9,"interlude time follows the master clock");
    lab_show_master_pause(&m,true,t0+4000000);
    CHECK(lab_show_master_paused(&m)&&fabs(lab_show_master_time(&m,t0+90000000)-4.0)<1e-9,"pause holds the time");
    lab_show_master_pause(&m,false,t0+90000000);
    CHECK(!lab_show_master_paused(&m)&&fabs(lab_show_master_time(&m,t0+91000000)-5.0)<1e-9,"resume continues from there");
    lab_show_master_skip(&m,t0+91000000);
    CHECK(fabs(lab_show_master_time(&m,t0+91000000)-9.0)<1e-9,"skip from the title goes to the video's start");
    lab_show_master_skip(&m,t0+92000000);
    CHECK(fabs(lab_show_master_time(&m,t0+92000000)-lab_show_length(&m.state))<1e-9,"skip in the video goes to the end");

    /* Seeking from the time bar. */
    lab_show_master_init(&m,&c,true,false);lab_show_master_begin(&m,now,VIDEO);
    uint64_t b0=m.state.base_us;uint32_t e0=m.state.epoch;int seg=m.state.segment;
    lab_show_master_seek(&m,100,b0+2000000);
    CHECK(m.state.epoch!=e0&&m.state.epoch!=0,"a seek starts a new epoch (every display restarts its decoder there)");
    CHECK(fabs(lab_show_master_time(&m,b0+2000000)-100)<1e-9&&lab_show_master_seeking(&m)&&!lab_show_master_paused(&m),"playing: the clock waits at the target, not paused");
    lab_show_master_buffered(&m,false,b0+2500000);
    CHECK(lab_show_master_seeking(&m)&&fabs(lab_show_master_time(&m,b0+2500000)-100)<1e-9,"...until this display shows the frame");
    lab_show_master_buffered(&m,true,b0+2600000);
    CHECK(!lab_show_master_seeking(&m)&&fabs(lab_show_master_time(&m,b0+3600000)-101)<1e-9,"then it plays on from the target");
    lab_show_master_seek(&m,20,b0+4000000);
    CHECK(fabs(lab_show_master_time(&m,b0+4000000)-20)<1e-9,"backwards too");
    lab_show_master_buffered(&m,false,b0+8000000);
    CHECK(!lab_show_master_seeking(&m)&&fabs(lab_show_master_time(&m,b0+9000000)-21)<1e-9,"a decoder that never gets there does not hold the show: on after 4 s");
    lab_show_master_seek(&m,-5,b0+10000000);lab_show_master_buffered(&m,true,b0+10000000);
    CHECK(lab_show_master_time(&m,b0+10000000)==0,"before the start: the start");
    lab_show_master_seek(&m,1e9,b0+11000000);lab_show_master_buffered(&m,true,b0+11000000);
    double last=lab_show_length(&m.state)-.25;
    CHECK(fabs(lab_show_master_time(&m,b0+11000000)-last)<1e-9&&lab_show_stage(&m.state,last)==LAB_SHOW_VIDEO,"past the end: just before it (a seek never ends the interlude)");
    uint32_t e1=m.state.epoch;lab_show_master_seek(&m,NAN,b0+11000000);
    CHECK(m.state.epoch==e1,"not a number: ignored");
    lab_show_master_pause(&m,true,b0+12000000);lab_show_master_seek(&m,50,b0+13000000);lab_show_master_buffered(&m,true,b0+13100000);
    CHECK(lab_show_master_paused(&m)&&!lab_show_master_seeking(&m)&&fabs(lab_show_master_time(&m,b0+30000000)-50)<1e-9,"paused: stays paused at the target");
    lab_show_master_pause(&m,false,b0+31000000);lab_show_master_seek(&m,60,b0+32000000);lab_show_master_pause(&m,true,b0+32100000);
    lab_show_master_buffered(&m,true,b0+32200000);
    CHECK(lab_show_master_paused(&m)&&fabs(lab_show_master_time(&m,b0+40000000)-60)<1e-9,"pausing while a seek waits keeps it paused");
    LinkShow q=m.state;q.rate=0;
    CHECK(fabs(lab_show_restart_from(&q,9+100.02,2,30)-100.0)<1e-9,"paused: a decoder starts at the frame due now (%.4f)",lab_show_restart_from(&q,9+100.02,2,30));
    q.rate=1;CHECK(fabs(lab_show_restart_from(&q,9+100,2,30)-102)<1e-9,"playing: join_seconds ahead");
    CHECK(lab_show_restart_from(&q,3,2,30)==q.video_start,"during the title: from the part's start");
    lab_show_master_end(&m);
    CHECK(!lab_show_master_active(&m)&&!lab_show_master_seeking(&m)&&m.next_segment!=seg,"back to the animation early: the next interlude plays the other part");
    CHECK(!lab_show_master_loop_done(&m)&&lab_show_master_loop_done(&m),"...after two more loops");

    /* No file: the title alone. Disabled: never due. */
    lab_show_master_init(&m,&c,true,false);lab_show_master_begin(&m,now,0);
    CHECK(m.state.video_start==m.state.video_end&&lab_show_stage(&m.state,9.5)==LAB_SHOW_DONE,"without a video the interlude is black and the title");
    lab_show_master_init(&m,&c,false,false);
    CHECK(!lab_show_master_due(&m)&&!lab_show_master_loop_done(&m)&&!lab_show_master_loop_done(&m),"without --show nothing happens");
    printf("%s: %d checks, %d failures\n",failures?"FAILED":"PASSED",checks,failures);
    return failures?1:0;
}

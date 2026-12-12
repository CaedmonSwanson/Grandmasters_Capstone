#define _POSIX_C_SOURCE 200809L
#include "../secondary_system.h"
#include "../secondary_sensor.h"
#include "../system_timeline.h"
#include "../system_packet.h"
#include "../../quality.h"
#include "board_synth.h" /* TEST ONLY: the control board stand-in */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 1024, HEIGHT = 768 };

/* Render real secondary views, not an approximation of their stage-selection
 * logic. The old bug lived inside the renderer and escaped snapshot/IPC tests.
 * Every frame is driven only by the fixture's phase_time; no wall clock.
 *
 * board2d lane: the SYS_SENSOR stage is the live control board. Its scenarios are
 * driven by the test-only stand-in in board_synth.h (a board as PROTOCOL.txt
 * describes it, the primary's bookkeeping, the link at 30 STATEs a second, this
 * display at 60 frames a second), so each capture is what the screen shows after
 * that history:
 *   no_board, port_silent, board_lost, live_idle, dial_burst, s400_held, dial_press,
 *   seq_gap, primary_restart
 *   build/secondary_render_check --captures DIR   also saves DIR/sensor_<name>.png
 * Checks: no lit digit where the board never reported one (nothing invented), lit
 * digits where it did, every scenario its own picture, the same picture twice, and
 * the same picture through fast_lines as through raylib's own calls. */
static Color *render(RenderTexture2D target,const LabSnapshot *snapshot){
    BeginTextureMode(target);
    secondary_system_draw(snapshot,WIDTH,HEIGHT);
    EndTextureMode();
    Image image=LoadImageFromTexture(target.texture);
    Color *pixels=LoadImageColors(image);
    UnloadImage(image);
    return pixels;
}

static size_t different_pixels(const Color *a,const Color *b){
    size_t changed=0;
    for(size_t i=0;i<(size_t)WIDTH*HEIGHT;i++)
        changed+=memcmp(a+i,b+i,sizeof(Color))!=0;
    return changed;
}

static LabSnapshot fixture(void){
    LabSnapshot s={.version=LAB_SNAPSHOT_VERSION,.phase=LAB_PHASE_SYSTEM,
        .playback_rate=1,.manual_layer=-1,.inspected_board=-1,
        .move_from=12,.move_to=28,.score_cp=37};
    memset(s.root_board,' ',sizeof(s.root_board));
    s.root_board[4]='K';s.root_board[60]='k';
    s.root_board[12]='P';s.root_board[52]='p';
    s.root_board[0]='R';s.root_board[63]='r';
    memcpy(s.final_board,s.root_board,sizeof(s.final_board));
    s.final_board[12]=' ';s.final_board[28]='P';
    memcpy(s.board,s.final_board,sizeof(s.board));
    s.stats=(LabSearchStats){.available=1,.completed_depth=8,
        .nodes_visited=1234567,.tt_hits=234567};
    return s;
}

/* The display program's fonts (secondary_main.c load_font), for captures that look
 * like the CRT; raylib's own font where they are missing. */
static Font load_font(bool code){
    const char *paths_code[]={"visual_lab/assets/fonts/JetBrainsMono-Regular.ttf","/System/Library/Fonts/Monaco.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",NULL};
    const char *paths_text[]={"/System/Library/Fonts/Supplemental/Arial.ttf","visual_lab/assets/fonts/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",NULL};
    const char **paths=code?paths_code:paths_text;
    for(int i=0;paths[i];i++)if(FileExists(paths[i])){
        Font f=LoadFontEx(paths[i],48,NULL,0);
        if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);return f;}
    }
    return GetFontDefault();
}

/* ---- the control board scenarios (TEST ONLY data, from board_synth.h) ---- */
typedef struct { const char *name; double at; } Scenario;
static const Scenario scenarios[]={
    {"no_board",12},{"port_silent",9},{"board_lost",16},{"live_idle",15},{"dial_burst",13.6},
    {"s400_held",12.2},{"dial_press",11.5},{"seq_gap",14},{"primary_restart",14.5}};
enum { SCENARIOS=sizeof(scenarios)/sizeof(scenarios[0]) };
/* The board comes up; the primary hears its HELLO and says the show is playing ("P 1": D510 on). */
static void live_board(SynRun *r){
    syn_open_port(&r->syn,"/dev/ttyACM0");syn_power_on(&r->syn,.3,1234);
    r->syn.playing=1;synrun_until(r,.45);syn_play(&r->syn,.45);
}
static void play(int which,SynRun *r){
    SensorHistory *h=secondary_sensor_history();
    /* this display's clock: the primary's - 4000 s, with the board's clock 3 s from wrapping */
    synrun_init(r,h,4294967296.0-3e6,4100,100);
    switch(which){
    case 0:break; /* no port on the Pi 5: no board section at all */
    case 1:syn_open_port(&r->syn,"/dev/ttyACM0");break; /* the port exists, the board never answers */
    case 2:live_board(r);synrun_until(r,4);
           for(int k=0;k<6;k++)syn_turn(&r->syn,4.2+k*.09,1,.07);
           synrun_until(r,7);r->syn.powered=0;break; /* its supply goes off at 7 s */
    case 3:live_board(r);break;
    case 4:live_board(r);synrun_until(r,10);
           {double t=10.2;for(int k=0;k<14;k++)t=syn_turn(&r->syn,t+.02,1,.05);
            t+=.6;for(int k=0;k<5;k++)t=syn_turn(&r->syn,t+.05,-1,.09);}
           break;
    case 5:live_board(r);synrun_until(r,9.5);
           syn_button(&r->syn,9.6,LAB_BOARD_BTN_S900,1);syn_button(&r->syn,9.95,LAB_BOARD_BTN_S900,0);
           syn_button(&r->syn,10.8,LAB_BOARD_BTN_S400,1);break; /* SW400 still held at the capture */
    case 6:live_board(r);synrun_until(r,10); /* the dial's push pauses the show: "P 0", D510 off */
           {double t=syn_dial_press(&r->syn,10.1);synrun_until(r,t);syn_play(&r->syn,t);
            syn_button(&r->syn,10.32,LAB_BOARD_BTN_DIAL,0);}
           break;
    case 7:live_board(r);synrun_until(r,8);
           r->link_up=0; /* the cable is out for 2 s while the dial turns */
           {double t=8.1;for(int k=0;k<10;k++)t=syn_turn(&r->syn,t+.03,1,.06);}
           synrun_until(r,10);r->link_up=1;
           {double t=10.4;for(int k=0;k<4;k++)t=syn_turn(&r->syn,t+.05,1,.06);}
           break;
    case 8:live_board(r);synrun_until(r,8);
           {double t=8.1;for(int k=0;k<6;k++)t=syn_turn(&r->syn,t+.03,-1,.06);}
           synrun_until(r,9.5);syn_restart_primary(&r->syn,9.5);r->session=0x5555; /* a new primary process */
           synrun_until(r,12);{double t=12.1;for(int k=0;k<3;k++)t=syn_turn(&r->syn,t+.05,1,.06);}
           break;
    }
    synrun_until(r,scenarios[which].at);
}
static size_t count_colour(const Color *p,Color c){
    size_t n=0;for(size_t i=0;i<(size_t)WIDTH*HEIGHT;i++)n+=p[i].r==c.r&&p[i].g==c.g&&p[i].b==c.b;return n;
}
static bool save(const Color *pixels,const char *dir,const char *name){
    char path[1024];snprintf(path,sizeof(path),"%s/sensor_%s.png",dir,name);
    size_t bytes=(size_t)WIDTH*HEIGHT*sizeof(Color);void *copy=malloc(bytes);if(!copy)return false;memcpy(copy,pixels,bytes);
    Image im={.data=copy,.width=WIDTH,.height=HEIGHT,.mipmaps=1,.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    ImageFlipVertical(&im); /* a render texture reads back bottom row first */
    bool ok=ExportImage(im,path);UnloadImage(im);if(ok)printf("  %s\n",path);return ok;
}
static int sensor_scenarios(RenderTexture2D target,const char *captures){
    int failures=0;
    LabSnapshot s=fixture();s.phase_time=29;s.time=LAB_TREE_SECONDS+LAB_RFID_SECONDS+LAB_SCAN_SECONDS+s.phase_time;
    static SynRun run;
    Color *pictures[SCENARIOS]={0};
    const Color lit={255,72,50,255}; /* a lit segment (secondary_sensor.c seg_on) */
    for(int i=0;i<SCENARIOS;i++){
        play(i,&run);s.live_board=run.state;
        Color *p=render(target,&s);if(!p){fputs("FAIL: GPU readback unavailable\n",stderr);return failures+1;}
        size_t lit_pixels=count_colour(p,lit);
        bool reported=run.state.lines>0&&(run.state.segments[0]|run.state.segments[1]|run.state.segments[2]|run.state.segments[3]);
        if(!reported&&lit_pixels){fprintf(stderr,"FAIL: %s shows %zu lit digit pixels the board never reported\n",scenarios[i].name,lit_pixels);failures++;}
        if(reported&&lit_pixels<500){fprintf(stderr,"FAIL: %s does not show the digits the board reported (%zu)\n",scenarios[i].name,lit_pixels);failures++;}
        Color *again=render(target,&s);
        if(again&&different_pixels(p,again)){fprintf(stderr,"FAIL: %s is not the same picture twice\n",scenarios[i].name);failures++;}
        if(again)UnloadImageColors(again);
        for(int k=0;k<i;k++)if(pictures[k]&&!different_pixels(pictures[k],p)){fprintf(stderr,"FAIL: %s looks exactly like %s\n",scenarios[i].name,scenarios[k].name);failures++;}
        if(captures&&!save(p,captures,scenarios[i].name)){fprintf(stderr,"FAIL: capture %s not saved\n",scenarios[i].name);failures++;}
        pictures[i]=p;
    }
    /* fast_lines must give raylib's own pixels: the busiest scenario both ways
     * (main turns secondary.fast_lines on; the original preset turns it off). */
    play(4,&run);s.live_board=run.state;
    bool fast=lab_quality("secondary.fast_lines",0)>.5f;
    Color *one=render(target,&s);lab_quality_toggle_original();
    bool raylib_path=lab_quality("secondary.fast_lines",0)<=.5f;
    Color *two=render(target,&s);lab_quality_toggle_original();
    size_t changed=one&&two?different_pixels(one,two):(size_t)WIDTH*HEIGHT;
    printf("Sensor view: fast_lines %s vs raylib's own calls: %zu pixels differ\n",fast&&raylib_path?"on":"(not exercised)",changed);
    if(changed){fprintf(stderr,"FAIL: fast_lines changes %zu pixels of the sensor view\n",changed);failures++;}
    if(one)UnloadImageColors(one);
    if(two)UnloadImageColors(two);
    for(int i=0;i<SCENARIOS;i++)if(pictures[i])UnloadImageColors(pictures[i]);
    return failures;
}

int main(int argc,char **argv){
    const char *captures=NULL;
    for(int i=1;i<argc;i++)if(!strcmp(argv[i],"--captures")&&i+1<argc)captures=argv[++i];
    /* A user's measured/replay inputs must not change this bounded fixture. */
    unsetenv("LAB_POWER_TRACE");
    unsetenv("LAB_ACQUISITION_REPLAY");
    setenv("LAB_QUALITY","secondary.fast_lines=1",0); /* the Pi 3B+'s drawing path (config/quality.conf there) */
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN|FLAG_WINDOW_UNFOCUSED);
    InitWindow(32,32,"Secondary render regression (hidden)");
    if(!IsWindowReady()){
        fputs("FAIL: hidden OpenGL context could not initialize\n",stderr);
        return 1;
    }
    RenderTexture2D target=LoadRenderTexture(WIDTH,HEIGHT);
    if(!IsRenderTextureValid(target)){
        fputs("FAIL: secondary render target unavailable\n",stderr);
        CloseWindow();return 1;
    }
    Font body=load_font(false),mono=load_font(true);
    secondary_system_init(body,mono);
    LabSnapshot s=fixture();
    uint8_t frame[LAB_STATE_FRAME_BYTES],wire[LAB_STATE_WIRE_MAX];
    char decoded[64];int from=-1,to=-1;
    lab_state_frame(&s,1,frame);
    size_t count=lab_state_cobs(frame,wire);
    int failures=0;
    if(!lab_state_decode(wire,count,decoded,&from,&to)||
        memcmp(decoded,s.final_board,64)||from!=12||to!=28){
        fputs("FAIL: invalid checked-position fixture\n",stderr);failures++;
    }
    const struct {const char *name;double time;int inspection;} cases[]={
        {"controller",15,SYS_POWER},
        {"sensor",29,SYS_CHESS},
        {"power",44,SYS_PI},
        {"host",56,SYS_SENSOR}
    };
    Color *first_view=NULL;
    for(size_t stage=0;stage<sizeof(cases)/sizeof(cases[0]);stage++){
        s.phase_time=cases[stage].time;s.time=LAB_TREE_SECONDS+LAB_RFID_SECONDS+LAB_SCAN_SECONDS+s.phase_time;
        s.paused=0;s.playback_rate=1;s.inspected_board=-1;
        Color *expected=render(target,&s);
        if(!expected){fputs("FAIL: GPU readback unavailable\n",stderr);failures++;break;}
        size_t visible=0;
        for(size_t i=0;i<(size_t)WIDTH*HEIGHT;i++)
            visible+=expected[i].r>25||expected[i].g>25||expected[i].b>25;
        if(visible<1000){fprintf(stderr,"FAIL: %s rendered blank\n",cases[stage].name);failures++;}
        if(stage&&first_view&&!different_pixels(first_view,expected)){
            fprintf(stderr,"FAIL: %s did not select its own view\n",cases[stage].name);failures++;
        }
        /* Pause, stale inspection during pause, resume with stale inspection,
         * and a legacy individual antenna-board ID must all preserve pixels. */
        const int paused[]={1,1,0,1};
        const int inspected[]={-1,cases[stage].inspection,cases[stage].inspection,SYS_COUNT+3};
        for(int variant=0;variant<4;variant++){
            s.paused=paused[variant];s.playback_rate=s.paused?0:1;s.inspected_board=inspected[variant];
            Color *actual=render(target,&s);
            size_t changed=actual?different_pixels(expected,actual):(size_t)WIDTH*HEIGHT;
            if(changed){
                fprintf(stderr,"FAIL: %s pause=%d inspection=%d changed %zu RGBA pixels\n",
                    cases[stage].name,s.paused,s.inspected_board,changed);failures++;
            }
            if(actual)UnloadImageColors(actual);
        }
        if(!stage)first_view=expected;else UnloadImageColors(expected);
    }
    if(first_view)UnloadImageColors(first_view);
    if(captures)printf("Sensor view captures (test-only board data):\n");
    failures+=sensor_scenarios(target,captures);
    UnloadRenderTexture(target);CloseWindow();
    if(failures)return 1;
    puts("Secondary rendering: controller/sensor/power/host stay pixel-identical across pause/resume and stale inspection IDs; "
         "the live sensor view's scenarios draw only what the board reported PASS (hidden GPU window)");
    return 0;
}

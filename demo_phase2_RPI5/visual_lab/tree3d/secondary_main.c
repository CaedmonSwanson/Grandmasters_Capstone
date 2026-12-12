// ECE453 phase 2 / secondary display (1024x768), the Raspberry Pi 3B+ program.
// It owns no game, engine or timeline. It connects to the Pi 5 master over
// Ethernet, receives semantic presentation state, runs a master-synchronised
// playback clock between messages, and draws the companion views locally.
// Nothing here is a video stream: boards, counters, timing and sampled scope
// scanlines arrive; every pixel is rendered on this device.
//
// Which picture it draws is second_view.c's rule. In the talk (phase2_primary
// --talk) the Pi 5 names it in the snapshot's SECOND section: the visitor's game
// (secondary_player.c), the old companion of a window slide, or a page slide's
// companion (visual_lab/talk/companion.h), with the slide's clock from the link.
// This display's own keys and mouse then do nothing, a lost link brings the game
// back under MAIN COMPUTER NOT ANSWERING, a take-over that holds the visitor's
// clock says so over the old view (paused_panel), the talk without a game shows
// the no-game card, and the game's return after a take-over puts up GAME RESUMED
// (second_resume.c). The presenter's override (the user's rule of 2026-12-06: T
// on the main screen, on until T again) shows every slide's own view here; a
// slide with none gets the presentation card (presentation_card), which also
// stands under the video's take-over until the video's first frame is decoded. The old show (--show) and play mode
// (--play) send no SECOND section and keep their pictures; --play shows the game
// in its own layout when secondary.player_native is on (the Pi 3B+'s quality.conf).
// LAB_SECOND_SHOTS=DIR saves the picture after every change, for tests.
//
// Fitted to the Pi 3B+ (lane second-warm): with secondary.warm_views on, every
// view is drawn once off screen before the first frame, so the first take-over
// never waits for a shader, a font or a texture (warm_views); the RFID view keeps
// the Pi 5's last field section while the slide holds (secondary_rfid.h); with
// secondary.player_skip_idle on, the visitor's view is not drawn again while its
// picture would not change (the canvas keeps it); the scope's VGA model is told
// which adapter board the Pi 5 drives (vga_signal_set_board); and in the talk the
// scope says it waits for its sample instead of showing empty traces (scope_waiting).
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "../display.h"
#include "../quality.h"
#include "show.h"
#include "presentation.h"
#include "navigation.h"
#include "profile.h"
#include "secondary_board.h"
#include "../play/play_screen.h" /* play mode: the play screen, scaled to this display */
#include "secondary_inspect.h" /* inspect lane */
#include "secondary_rfid.h"
#include "rfid_slice.h"
#include "secondary_system.h"
#include "secondary_sensor.h" /* board2d lane: the live control board */
#include "secondary_pcb.h"
#include "secondary_player.h" /* the talk: the visitor's game in its own layout */
#include "second_view.h"
#include "second_resume.h"
#include "../talk/companion.h"
#include "../talk/talk_kit.h" /* the talk's look: the no-game card, the presentation card */
#include "../talk/talk_deck.h" /* the presentation card: a slide's section and title by its id */
#include "../talk/talk_text.h"
#include "vga_signal.h"
#include "circuit_model.h"
#include "acquisition_model.h"
#include "../link/link.h"
#include "../link/link_vga.h"
#include "../link/lab_input.h"
#include "../output_control.h"
#include "../link/lab_paths.h"
#include "system_timeline.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CW 1024
#define CH 768
#define VIDEO_HOLD_SECONDS 3.0   /* the longest the visitor's view waits for the video's first frame */
static const Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255};
static const Color bg={4,13,11,255};

/* Same choices and order as the primary, so both CRTs show identical type. */
static Font load_font(bool code){
    const char *paths_code[]={"visual_lab/assets/fonts/JetBrainsMono-Regular.ttf","/System/Library/Fonts/Monaco.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",NULL};
    const char *paths_text[]={"/System/Library/Fonts/Supplemental/Arial.ttf","visual_lab/assets/fonts/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",NULL};
    const char **paths=code?paths_code:paths_text;
    /* LAB_FONT_BODY (tests on the Mac: the Pis' Liberation Sans in place of Arial) is tried first, as the primary does. */
    const char *chosen=code?NULL:getenv("LAB_FONT_BODY");
    if(chosen&&*chosen&&FileExists(chosen)){Font f=LoadFontEx(chosen,48,NULL,0);if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);printf("Font (body): %s\n",chosen);return f;}}
    for(int i=0;paths[i];i++)if(FileExists(paths[i])){
        Font f=LoadFontEx(paths[i],48,NULL,0);
        if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);printf("Font (%s): %s\n",code?"code":"body",paths[i]);return f;}
    }
    printf("Font (%s): built-in fallback; text layout will differ\n",code?"code":"body");
    return GetFontDefault();
}
static void loading_overlay(const LabSnapshot *s,int w,Font body_font,Font code_font){
    if(!s->search_waiting)return;
    float y=w>1100?210:95;
    DrawRectangle(20,(int)y,w-40,100,(Color){3,14,9,246});
    DrawRectangleLinesEx((Rectangle){20,y,w-40,100},1,(Color){94,152,112,255});
    float angle=(float)GetTime()*2.8f;
    DrawCircleLines(49,(int)y+32,11,(Color){39,75,51,255});
    if(s->search_waiting==2)DrawTextEx(code_font,"!",(Vector2){43,y+19},25,.2f,gold);
    else DrawCircleV((Vector2){49+11*cosf(angle),y+32+11*sinf(angle)},3,mint);
    DrawTextEx(code_font,s->live_status,(Vector2){73,y+16},w>1100?25:19,.2f,ink);
    DrawTextEx(body_font,s->search_waiting==2?"Search stopped / restart after resolving the error":"Timeline waiting / engine running in background",(Vector2){73,y+59},w>1100?23:19,.2f,muted);
}
static const char *inspection_board(const LabSnapshot *s){
    if(s->phase!=LAB_PHASE_SYSTEM)return "rfid";
    int stage=lab_system_stage(s->phase_time);
    return stage==SYS_CHESS?"chessboard":stage==SYS_SENSOR?"sensor":stage==SYS_POWER?"power":stage>=SYS_PI?"dac":"rfid";
}
static void companion_button(Font f,Rectangle r,const char *title,Vector2 mouse){
    DrawRectangleRec(r,CheckCollisionPointRec(mouse,r)?(Color){27,65,42,255}:(Color){11,32,21,255});
    DrawRectangleLinesEx(r,1,(Color){76,156,105,255});
    Vector2 size=MeasureTextEx(f,title,18,.3f);DrawTextEx(f,title,(Vector2){r.x+(r.width-size.x)/2,r.y+8},18,.3f,mint);
}
static bool show_vga_scope(const LabSnapshot *s){return lab_companion_view(s)==LAB_COMPANION_SCOPE;}
/* secondary.depthless_canvas (original 0; read at start-up): the canvas never
 * needs depth, nothing in it is depth-tested (the explorer's 3D view has its
 * own target). raylib's LoadRenderTexture always attaches a depth buffer and
 * every ClearBackground clears it, which on the Pi 3B+'s tile-based VC4 adds a
 * full-screen depth write to memory each frame. A colour-only target holds
 * exactly the same picture. */
static RenderTexture2D load_canvas(int width,int height){
    RenderTexture2D t={0};
    if(lab_quality("secondary.depthless_canvas",0)<=.5f)return LoadRenderTexture(width,height);
    t.id=rlLoadFramebuffer();
    if(t.id){
        rlEnableFramebuffer(t.id);
        t.texture=(Texture2D){rlLoadTexture(NULL,width,height,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,1),width,height,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        rlFramebufferAttach(t.id,t.texture.id,RL_ATTACHMENT_COLOR_CHANNEL0,RL_ATTACHMENT_TEXTURE2D,0);
        bool complete=t.texture.id&&rlFramebufferComplete(t.id);rlDisableFramebuffer();
        if(complete)return t;
        if(t.texture.id)rlUnloadTexture(t.texture.id);
        rlUnloadFramebuffer(t.id);
    }
    printf("Canvas: colour-only target unavailable; using one with a depth buffer.\n");
    return LoadRenderTexture(width,height);
}
/* LAB_CAPTURE_AFTER=S (measurement): --capture / --window-capture wait until states have
 * been drawn for S seconds (board2d lane: a capture after a stretch of live data). */
static bool capture_due(bool have,double now){
    static double first=-1,after=-1;
    if(after<0){const char *e=getenv("LAB_CAPTURE_AFTER");after=e&&atof(e)>0?atof(e):0;}
    if(have&&first<0)first=now;
    return first>=0&&now-first>=after;
}
static bool save_canvas(RenderTexture2D target,const char *path){
    Image im=LoadImageFromTexture(target.texture);ImageFlipVertical(&im);bool ok=ExportImage(im,path);UnloadImage(im);return ok;
}

/* Before the first state arrives there is nothing to show but the link itself. */
static void link_screen(const LinkInfo *info,Font body,Font code){
    ClearBackground(bg);
    DrawTextEx(code,"ECE453 / SECONDARY DISPLAY",(Vector2){24,20},24,.3f,mint);
    DrawTextEx(body,"Board, instruments and PCB explorer",(Vector2){24,54},19,.2f,muted);
    float y=250;DrawRectangle(20,(int)y,CW-40,150,(Color){3,14,9,246});DrawRectangleLinesEx((Rectangle){20,y,CW-40,150},1,(Color){94,152,112,255});
    bool refused=info->phase==LINK_REJECTED;float angle=(float)GetTime()*2.8f;
    /* A refusal for the network (link_net.c master_refuse: the reason names the Ethernet cable) is not
     * a build mismatch: the master takes a display only over the cable (link.conf allow). */
    bool cable=refused&&strstr(info->reason,"Ethernet cable")!=NULL;
    DrawCircleLines(49,(int)y+36,11,(Color){39,75,51,255});
    if(refused)DrawTextEx(code,"!",(Vector2){43,y+23},25,.2f,gold);
    else DrawCircleV((Vector2){49+11*cosf(angle),y+36+11*sinf(angle)},3,mint);
    float size=21;Vector2 measured=MeasureTextEx(code,info->text,size,.2f);if(measured.x>CW-120)size*=(CW-120)/measured.x;
    DrawTextEx(code,info->text,(Vector2){73,y+22},size,.2f,refused?gold:ink);
    DrawTextEx(body,cable?"The Pi 5 takes this display only over the Ethernet cable. Retrying every 5 seconds."
                   :refused?"Both devices must run builds from the same source. Retrying every 5 seconds."
                           :info->phase==LINK_UP?"Connected. Waiting for the first presentation state.":"The primary display (Pi 5) owns the show. This display joins as soon as it answers.",
               (Vector2){73,y+66},19,.2f,muted);
    DrawTextEx(code,TextFormat("connections %u   drops %u   protocol %d.%d",info->connects,info->drops,LINK_PROTO_MAJOR,LINK_PROTO_MINOR),(Vector2){73,y+106},16,.2f,muted);
}
/* A lost link freezes the last state on screen; say so instead of looking alive. */
static void stale_banner(const LinkInfo *info,double age,Font code){
    DrawRectangle(20,70,CW-40,40,(Color){37,23,9,244});DrawRectangleLinesEx((Rectangle){20,70,CW-40,40},1,gold);
    const char *text=TextFormat("LINK LOST %.0fs / %s",age,info->text);
    float size=18;Vector2 measured=MeasureTextEx(code,text,size,.2f);if(measured.x>CW-70)size*=(CW-70)/measured.x;
    DrawTextEx(code,text,(Vector2){34,80},size,.2f,gold);
}
/* Recorded inputs owned by the master (an acquisition recording, a measured
 * rail trace) feed this device's own model code through the existing loaders. */
static void apply_blob(const LinkBlob *blob,const char *cache){
    char path[1200];const char *name=strrchr(blob->name,'/');name=name?name+1:blob->name;
    snprintf(path,sizeof(path),"%s/%s",cache,name[0]?name:"recording");
    FILE *f=fopen(path,"wb");
    if(!f||fwrite(blob->data,1,blob->size,f)!=blob->size){if(f)fclose(f);fprintf(stderr,"Could not store %s from the master\n",blob->name);return;}
    fclose(f);
    if(blob->kind==LINK_BLOB_ACQ_REPLAY){
        char error[192]="";bool ok=acq_load_replay(path,error,sizeof(error));
        printf("Acquisition recording from master: %s (%u bytes) %s%s\n",blob->name,blob->size,ok?"loaded":"rejected: ",ok?"":error);
    }else if(blob->kind==LINK_BLOB_POWER_TRACE){
        bool ok=circuit_power_load_csv(path);
        printf("Power trace from master: %s (%u bytes) %s\n",blob->name,blob->size,ok?"loaded":"rejected");
    }else printf("Ignoring unknown recording kind %u from master\n",blob->kind);
    fflush(stdout);
}
/* ---- Frame work measurement (LAB_FRAME_TIMING; measurement only) ----------
 * LAB_FRAME_TIMING=1    per view: the render thread's CPU time for each frame
 *                       (its own CPU clock, so waiting is not counted), the GPU
 *                       time (the GPU is drained with glFinish after the canvas
 *                       pass and again after the present), "busy" = wall time
 *                       from the start of the frame until the GPU is idle, and
 *                       refreshes missed. Draining serialises CPU and GPU, so
 *                       busy is about CPU + GPU: an upper bound for either.
 * LAB_FRAME_TIMING=cpu  CPU time and missed refreshes only, nothing drained:
 *                       the frame rate exactly as shown.
 * A line per view every 5 s and a summary at exit, on stdout (the launcher log).
 * The first frame of a view counts as "switch", not as that view. */
enum { VIEW_LINK,VIEW_SEARCH,VIEW_RFID,VIEW_SCAN,VIEW_CONTROL,VIEW_SENSOR,VIEW_POWER,VIEW_HOST,VIEW_SCOPE,
       VIEW_PCB,VIEW_SCHEMATIC,VIEW_PLAYER,VIEW_PAGE,VIEW_SWITCH,VIEW_COUNT };
static const char *const view_names[VIEW_COUNT]={"link","search","rfid","scan","sys_control","sys_sensor","sys_power",
    "sys_host","scope","pcb","schematic","player","page","switch"};
enum { TIMING_OFF,TIMING_CPU,TIMING_FULL };
enum { M_CPU,M_GPU,M_BUSY,M_COUNT };
#define TIMING_BINS 500 /* 0.1 ms bins up to 50 ms; the last one also holds everything longer */
typedef struct { unsigned frames,missed; unsigned hist[M_COUNT][TIMING_BINS]; double sum[M_COUNT]; float max[M_COUNT]; } ViewTiming;
static struct { int mode; double period,window_start,last_begin; int last_view; ViewTiming window[VIEW_COUNT],total[VIEW_COUNT]; } timing;
/* LAB_FRAME_TIMING: render-thread CPU at points of the frame, for the slow-frame lines. */
enum { P_BLOBS,P_VGA,P_UPDATE,P_DRAW,P_PRESENT,P_COUNT };
static double probe[P_COUNT],probe_begin,probe_phase_time;static int probe_phase;
static double thread_cpu_seconds(void);
#define PROBE(i) do{if(timing.mode)probe[i]=thread_cpu_seconds();}while(0)
static double thread_cpu_seconds(void){
    struct timespec t;
    if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))return 0;
    return (double)t.tv_sec+t.tv_nsec*1e-9;
}
/* The view a frame is counted under: the player's game and a page companion by name, the rest as before. */
static int frame_view(const SecondChoice *choice,bool explorer,bool have,const LabSnapshot *s){
    if(choice->show==SECOND_SHOW_PLAYER)return VIEW_PLAYER;
    if(choice->show==SECOND_SHOW_PAGE||choice->show==SECOND_SHOW_CARD)return VIEW_PAGE;
    if(explorer)return secondary_pcb_schematic_shown()?VIEW_SCHEMATIC:VIEW_PCB;
    if(!have)return VIEW_LINK;
    if(s->phase==LAB_PHASE_RFID)return VIEW_RFID;
    if(lab_companion_view(s)==LAB_COMPANION_SCOPE)return VIEW_SCOPE;
    if(s->phase==LAB_PHASE_SYSTEM){
        int stage=lab_system_stage(s->phase_time);
        return stage==SYS_POWER?VIEW_POWER:stage==SYS_CHESS||stage==SYS_RFID?VIEW_CONTROL:stage==SYS_SENSOR?VIEW_SENSOR:VIEW_HOST;
    }
    return s->phase==LAB_PHASE_SCAN?VIEW_SCAN:VIEW_SEARCH;
}
static void timing_start(int refresh_hz){
    const char *mode=getenv("LAB_FRAME_TIMING");
    memset(&timing,0,sizeof(timing));timing.last_view=-1;timing.period=1.0/(refresh_hz>0?refresh_hz:60);
    timing.mode=!mode||!*mode||!strcmp(mode,"0")?TIMING_OFF:!strcmp(mode,"cpu")?TIMING_CPU:TIMING_FULL;
    if(timing.mode)printf("Frame timing: %s (LAB_FRAME_TIMING), refresh %.2f ms\n",
        timing.mode==TIMING_FULL?"CPU, GPU drained after each pass":"CPU only, nothing drained",timing.period*1000);
}
static void timing_add(ViewTiming *v,const float value[M_COUNT],unsigned missed){
    v->frames++;v->missed+=missed;
    for(int m=0;m<M_COUNT;m++){
        int bin=(int)(value[m]*10);if(bin<0)bin=0;if(bin>=TIMING_BINS)bin=TIMING_BINS-1;
        v->hist[m][bin]++;v->sum[m]+=value[m];if(value[m]>v->max[m])v->max[m]=value[m];
    }
}
static float timing_percentile(const ViewTiming *v,int m,double p){
    unsigned want=(unsigned)ceil(p*v->frames),seen=0;
    for(int bin=0;bin<TIMING_BINS;bin++){seen+=v->hist[m][bin];if(seen>=want&&seen)return (bin+1)/10.f;}
    return v->max[m];
}
static void timing_print(const char *label,const ViewTiming *views){
    for(int i=0;i<VIEW_COUNT;i++){
        const ViewTiming *v=&views[i];if(!v->frames)continue;
        printf("TIMING %-6s %-11s frames %5u missed %4u | cpu ms mean %5.2f p95 %5.1f p99 %5.1f max %6.2f",label,view_names[i],v->frames,v->missed,
            v->sum[M_CPU]/v->frames,timing_percentile(v,M_CPU,.95),timing_percentile(v,M_CPU,.99),v->max[M_CPU]);
        if(timing.mode==TIMING_FULL)printf(" | gpu %5.2f p95 %5.1f max %6.2f | busy %5.2f p95 %5.1f p99 %5.1f max %6.2f",
            v->sum[M_GPU]/v->frames,timing_percentile(v,M_GPU,.95),v->max[M_GPU],
            v->sum[M_BUSY]/v->frames,timing_percentile(v,M_BUSY,.95),timing_percentile(v,M_BUSY,.99),v->max[M_BUSY]);
        printf("\n");
    }
    fflush(stdout);
}
/* begin: wall time at the top of the frame; cpu: the frame's thread CPU seconds. */
static void timing_frame(int view,double begin,double cpu,double gpu,double busy){
    if(!timing.mode)return;
    unsigned missed=0;
    if(timing.last_begin>0){
        double interval=begin-timing.last_begin;
        if(interval>1.5*timing.period)missed=(unsigned)(interval/timing.period+.5)-1;
    }
    timing.last_begin=begin;
    if(!timing.window_start)timing.window_start=begin;
    /* One line per slow frame (render-thread CPU over 15 ms), where it went. */
    if(cpu>.015&&probe[P_PRESENT]>=probe[P_DRAW]&&probe[P_DRAW]>=probe[P_UPDATE]){
        printf("SLOW FRAME %s: cpu %.1f ms = blobs %.1f, vga %.1f, update %.1f, draw %.1f, present %.1f (phase %d, t %.2f s)\n",
            view_names[view],cpu*1000,(probe[P_BLOBS]-probe_begin)*1000,(probe[P_VGA]-probe[P_BLOBS])*1000,(probe[P_UPDATE]-probe[P_VGA])*1000,
            (probe[P_DRAW]-probe[P_UPDATE])*1000,(probe[P_PRESENT]-probe[P_DRAW])*1000,probe_phase,probe_phase_time);
        fflush(stdout);
    }
    int bucket=view!=timing.last_view&&timing.last_view>=0?VIEW_SWITCH:view;timing.last_view=view;
    const float value[M_COUNT]={(float)(cpu*1000),(float)(gpu*1000),(float)(busy*1000)};
    /* The missed refreshes belong to the frame that took too long: the previous one. */
    timing_add(&timing.window[bucket],value,0);timing_add(&timing.total[bucket],value,0);
    static int previous_bucket=-1;
    if(missed&&previous_bucket>=0){timing.window[previous_bucket].missed+=missed;timing.total[previous_bucket].missed+=missed;}
    previous_bucket=bucket;
    if(begin-timing.window_start>=5){timing_print("5s",timing.window);memset(timing.window,0,sizeof(timing.window));timing.window_start=begin;}
}
static void timing_finish(void){if(timing.mode){printf("TIMING summary of the whole run:\n");timing_print("total",timing.total);}}

/* ---- What this display shows (second_view.c) and how it says so --------------------------- */
static SecondChoice choose_view(bool test,bool interlude,bool explorer,bool have,const LinkFrame *frame,const LabSnapshot *s){
    SecondInputs in={.test=test,.interlude=interlude,.explorer=explorer,.have=have,.stale=frame->stale,
        .second_view=s->second.view,.play_mode=s->play_mode,.companion_known=companion_find(s->second.companion)!=NULL,
        .presenting=s->second.companion==TALK_COMPANION_NONE,
        .player_native=lab_quality("secondary.player_native",0)>.5f}; /* original 0: --play keeps the scaled screen */
    return second_view_choose(&in);
}
/* STATUS.view: what the Pi 5 hears this display draws (LINK_SHOWN_*). */
static uint8_t link_shown(SecondShow show){
    switch(show){
    case SECOND_SHOW_PLAYER:return LINK_SHOWN_PLAYER;
    case SECOND_SHOW_TIMELINE:return LINK_SHOWN_TIMELINE;
    case SECOND_SHOW_PAGE:case SECOND_SHOW_CARD:return LINK_SHOWN_PAGE; /* the card is the talk's own page here */
    case SECOND_SHOW_INTERLUDE:return LINK_SHOWN_INTERLUDE;
    case SECOND_SHOW_TEST:return LINK_SHOWN_TEST;
    case SECOND_SHOW_EXPLORER:return LINK_SHOWN_EXPLORER;
    default:return LINK_SHOWN_LINK;
    }
}
/* The statistics' view= word (tools/crt.py; platform.md 2.5.4). */
static const char *show_word(SecondShow show){
    static const char *const words[]={"link","test","interlude","explorer","player","timeline","page","card"};
    return (int)show>=0&&(int)show<(int)(sizeof(words)/sizeof(words[0]))?words[show]:"link";
}

/* The talk without a game: the Pi 5 sends no PLAY section (play_mode 0: the talk runs no game, as
 * before the game lanes). The player's view would draw an empty game with made-up states (boards
 * "off", "0 s a move", a last move on a1), so this card says plainly what is known, in the
 * companions' house style, to the person reading it: no game yet; or, with the link down, the player
 * view's own notice. The footer gives the main screen's place in the talk ("slide 3 of 26", from the
 * SECOND section; the slide's internal id is an engineer's word and stays off the CRT), and only while
 * the link is up: offline, the last place it heard of would be stale. Drawn through the kit only. */
static void no_game_card(const LabSnapshot *s,bool offline,double age,const char *link_text){
    const TalkKit *k=kit();
    CompanionContext c={.width=CW,.height=CH,.state=s};
    ClearBackground(k->bg);
    companion_header(&c,"ECE453 / PLAY THE BOT","Your game on the chessboard against the bot");
    kit_begin(0,0);
    /* The panel fits its lines and sits in the middle between the header's rule (y 88) and the footer's (712). */
    float height=offline?264:210;
    const Rectangle panel={112,floorf(400-height/2),800,height};
    kit_panel(panel);
    kit_rule(panel.x+20,panel.x+panel.width-20,panel.y+48,k->rule);
    if(offline){
        kit_text(k->mono,TextFormat("NO DATA FOR %.0f s",age>0?age:0.0),panel.x+20,panel.y+14,KIT_NOTE,k->gold);
        kit_text_fit(k->body,"MAIN COMPUTER NOT ANSWERING",panel.x+40,panel.y+86,KIT_HEAD,KIT_BODY,panel.width-80,k->gold);
        kit_text(k->body,"This screen comes back by itself.",panel.x+40,panel.y+150,KIT_BODY,k->ink);
        if(link_text&&*link_text)kit_text_fit(k->mono,link_text,panel.x+40,panel.y+206,KIT_NOTE,18,panel.width-80,k->muted);
    }else{
        kit_text(k->mono,"NO GAME",panel.x+20,panel.y+14,KIT_NOTE,k->mint);
        kit_text(k->body,"No game yet.",panel.x+40,panel.y+86,KIT_HEAD,k->ink);
        kit_text_fit(k->body,"A game against the bot appears here when one starts.",panel.x+40,panel.y+150,
                     KIT_BODY,22,panel.width-80,k->muted);
    }
    if(!offline&&s->second.slides>0){
        kit_rule(20,CW-20,712,k->rule);
        kit_label("MAIN SCREEN",20,726,k->muted);
        kit_label(TextFormat("slide %d of %d",(int)s->second.slide+1,(int)s->second.slides),172,726,k->ink);
    }
    kit_end();
}

/* A take-over on a window slide while the talk holds the visitor's game clock: the same words the
 * companions' header says (CONTRACT.md 5.12, companion.c), so a visitor who finds the game gone knows
 * it waits. The old views have no house header, so the line sits on a kit panel at the top right, a
 * place none of them draws on (their status words lie at y 63, the RFID view's clock at the top
 * centre): mono 18 gold, the panel's right edge on the header's x 1004. */
#define PAUSED_LINE "YOUR GAME IS PAUSED. IT WILL COME BACK."
#define PAUSED_PANEL_W 510   /* at least as wide as with the first, longer words: it covers the RFID view's clock */
static void paused_panel(const LabSnapshot *s){
    if(!s->play_mode||s->play.held==PLAY_HELD_NO)return;
    const TalkKit *k=kit();
    float width=kit_measure(k->mono,PAUSED_LINE,18).x,panel_w=fmaxf(ceilf(width+24),PAUSED_PANEL_W);
    Rectangle panel={floorf(CW-20-panel_w),6,panel_w,34};
    kit_begin(0,0);
    kit_panel(panel);
    kit_text(k->mono,PAUSED_LINE,floorf(panel.x+panel.width-12-width),panel.y+8,18,k->gold);
    kit_end();
}

/* The presentation card (the user's rule, 2026-12-06): the presenter's override is on while the main
 * screen shows a slide with no view of its own here (the Pi 5 names PAGE with companion 0), or the video
 * slide before its first frame is up on this CRT. It never shows the game. In the companions' house
 * style it says where the talk is, from what the link carries: the section and a plain line that the
 * main screen is presenting in the header, the slide's title and subtitle from the deck (talk_deck.c,
 * the row found by the slide's id, which itself stays off the CRT) in a panel, the deck as a strip, one
 * tick a slide, past ones filled, this one lit in mint, and the slide's number of the total as the main
 * screen's counter has it. The
 * house header says the visitor's game is paused while the talk holds its clock. Drawn through the kit
 * only; a slide this build's deck does not know keeps the number and the line. */
static void presentation_card(const LabSnapshot *s){
    const TalkKit *k=kit();
    char id[sizeof(s->second.slide_id)+1];
    memcpy(id,s->second.slide_id,sizeof(s->second.slide_id));id[sizeof(s->second.slide_id)]=0;
    const TalkDeck *all=talk_deck_all(),*deck=talk_deck();
    int at=talk_deck_find(all,id);
    const TalkSlide *row=at>=0?&all->slide[at]:NULL;
    const char *section=row&&row->section>=0&&row->section<TALK_SECTIONS?all->section[row->section].name:"";
    int number=(int)s->second.slide+1,total=(int)s->second.slides;
    /* the header: the main screen's section line ("ECE453 / 2 RFID BOARDS"; the opening and the
     * conclusion: the project's name) and the plain line */
    char head[96];
    if(row&&section&&section[0])snprintf(head,sizeof(head),"ECE453 / %d %s",row->section,section);
    else snprintf(head,sizeof(head),"%s",talk_text_or("project_name","ECE453 / CHESS SYSTEM"));
    CompanionContext c={.width=CW,.height=CH,.state=s};
    ClearBackground(k->bg);
    companion_header(&c,head,"The main screen is presenting this part of the talk.");
    kit_begin(0,0);
    /* the panel, as the no-game card's: the slide's title, and its subtitle where it has one; with the
     * strip and its line 72 px under it, the block sits in the middle of the room under the header's
     * rule (y 88 to 768) */
    const char *title=row&&row->title?row->title:"",*subtitle=row&&row->subtitle?row->subtitle:"";
    const float panel_h=subtitle[0]?252:196;
    const Rectangle panel={112,floorf(428-(panel_h+158)/2),800,panel_h};
    kit_panel(panel);
    kit_text(k->mono,"NOW ON THE MAIN SCREEN",panel.x+20,panel.y+14,KIT_NOTE,k->mint);
    kit_rule(panel.x+20,panel.x+panel.width-20,panel.y+48,k->rule);
    if(title[0])kit_text_fit(k->body,title,panel.x+40,panel.y+80,KIT_TITLE,KIT_HEAD,panel.width-80,k->ink);
    else kit_text(k->body,TextFormat("Slide %d",number),panel.x+40,panel.y+80,KIT_TITLE,k->ink);   /* a slide this deck lacks */
    if(subtitle[0])kit_text_fit(k->body,subtitle,panel.x+40,panel.y+170,KIT_BODY,22,panel.width-80,k->muted);
    /* the strip: the main screen's deck, one tick a slide in blocks by section, when both decks agree */
    if(total>0&&total==deck->count&&number>=1&&number<=total){
        const float left=112,width=800,top=panel.y+panel.height+72,height=28,gap=2,block_gap=8;
        int blocks=1;
        for(int i=1;i<total;i++)if(deck->slide[i].section!=deck->slide[i-1].section)blocks++;
        float tick=(width-(blocks-1)*block_gap-(total-blocks)*gap)/total,x=left;
        for(int i=0;i<total;i++){
            if(i>0)x+=deck->slide[i].section!=deck->slide[i-1].section?block_gap:gap;
            Rectangle r={roundf(x),top,roundf(x+tick)-roundf(x),height};
            if(i==number-1)DrawRectangleRec((Rectangle){r.x,r.y-3,r.width,r.height+6},k->mint);
            else if(i<number-1)DrawRectangleRec(r,k->rule);
            else DrawRectangleLinesEx(r,1,k->rule);
            x+=tick;
        }
        char line[48];snprintf(line,sizeof(line),"SLIDE %d OF %d",number,total);
        kit_text_centered(k->mono,line,CW/2.0f,top+height+28,30,k->ink);
    }
    kit_end();
}

/* The old companion of the time a snapshot names: the show's, and a window slide's take-over in the
 * talk. The RFID view is drawn by the caller (it needs the field's reference first). */
static void timeline_view(const LabSnapshot *s,Font body,Font code){
    if(show_vga_scope(s))vga_signal_draw_scope(s,CW,CH,body,code);
    else if(s->phase==LAB_PHASE_SYSTEM)secondary_system_draw(s,CW,CH);
    else if(secondary_inspect_active(s))secondary_inspect_draw(s,CW,CH); /* inspect lane: a node selected on the primary */
    else secondary_board_draw(s,CW,CH);
}

/* The scope in the talk before any sample of the Pi 5's picture has come: vga_adapter's first window
 * publishes SYSTEM 103 s at rate 0 and no sample (deck_hw.md 2.10), and the empty scope would read
 * 0.000 V at PIXEL 0000,0000 on every line. The scope's own header and footer stay; over its traces
 * the kit's waiting card says what it waits for (idle: seconds since the card came up). */
static void scope_waiting(const LabSnapshot *s,double idle,Font body,Font code){
    vga_signal_draw_scope(s,CW,CH,body,code);
    const TalkKit *k=kit();
    const Rectangle panel={20,92,CW-40,608};   /* y 92 to 700: the cursor's line, the traces, their time axis */
    kit_begin(0,0);
    kit_panel(panel);
    /* The words and the bar as one block in the panel's middle: kit_warming puts its line 38 px above
     * the centre it is given and its bar 10 px below; the two lines of text follow at 48 and 90 px. */
    const float centre=panel.y+panel.height/2-40,cx=panel.x+panel.width/2;
    kit_warming((Rectangle){panel.x,centre-panel.height/2,panel.width,panel.height},"WAITING FOR A SAMPLE",idle);
    kit_text_centered(k->body,"The scope draws the three colour lines and their 18 GPIO bits",cx,centre+48,KIT_BODY,k->muted);
    kit_text_centered(k->body,"from a sample of the Pi 5's picture on the main CRT.",cx,centre+90,KIT_BODY,k->muted);
    kit_end();
}

/* ---- The warm-up (secondary.warm_views, original 0; second.md 2.5) ---------------------------
 * Every picture this display can be asked for is drawn once into the canvas before the first frame,
 * so that a take-over never waits for a shader to compile, a texture or a font to load or a helper
 * thread to start (on the Pi 3B+ the RFID view's first frame took 17 to 31 ms, once 116 ms after a
 * restart, while its shaders compiled: maps/secondary.md 4). The window keeps "Loading secondary
 * display..." meanwhile and the first frame draws over the canvas. The pictures come from the scenes
 * below: warm-up data that is never shown. Afterwards every view is as it was: the player's view
 * forgets what it drew (secondary_player_reset), the RFID view started no field model and kept no
 * section (rfid_secondary_warm), the inspector restarts at the first real selection (its path
 * differs), and the other views keep nothing between frames. One log line names each picture with its
 * time, the old views by the timing names LAB_FRAME_TIMING uses; companions_warm (companion.c) names
 * each companion with its time on a line of its own. */
static void warm_board(uint8_t board[64]){   /* the start position, as PlayView's piece bytes */
    static const uint8_t back[8]={4,2,3,5,6,3,2,4};   /* R N B Q K B N R; | 8 is Black */
    memset(board,0,64);
    for(int f=0;f<8;f++){board[f]=back[f];board[8+f]=1;board[48+f]=1|8;board[56+f]=(uint8_t)(back[f]|8);}
}
static void warm_cells(char cells[64]){      /* the same, as the snapshot's ASCII cells, a1 first */
    memcpy(cells,"RNBQKBNRPPPPPPPP",16);memset(cells+16,' ',32);memcpy(cells+48,"pppppppprnbqkbnr",16);
}
/* The visitor's game in three states that between them use every part of the view (the link down and
 * GAME RESUMED are drawn from them). */
enum { WARM_SETUP, WARM_THINKING, WARM_OVER, WARM_PLAYER_SCENES };
static void warm_play(PlayView *v,int scene){
    memset(v,0,sizeof *v);
    v->options=(PlayOptions){PLAY_WHITE,30,10,0, 0};
    warm_board(v->board);
    v->sensed=~0ull;v->last_from=v->last_to=-1;
    v->timed=1;v->clock=1800;v->input_board=v->chessboard_online=1;v->squares_sensed=64;
    snprintf(v->title,sizeof v->title,"WARM-UP");
    snprintf(v->detail,sizeof v->detail,"Drawn once off screen at start-up, never shown.");
    snprintf(v->bot_name,sizeof v->bot_name,"WARM-UP");
    snprintf(v->bot_function,sizeof v->bot_function,"secondary_main.c (warm-up)");
    v->bot_depth_cap=10;v->eval_source=PLAY_EVAL_STATIC;
    if(scene==WARM_SETUP){v->phase=PLAY_SETUP;v->can_start=1;return;}
    /* a game: moves made, LEDs lit, a piece taken, a search under way or done */
    v->game_id=1;v->move_count=3;v->last_from=28;v->last_to=35;   /* 1. e4 d5 2. exd5 */
    v->board[12]=0;v->board[51]=0;v->board[35]=1;
    v->taken[PLAY_WHITE][0]=1|8;
    snprintf(v->moves,sizeof v->moves,"1. e4 d5 2. exd5");
    v->red=(1ull<<51)|(1ull<<35);v->green=(1ull<<6)|(1ull<<21);v->wrong=1ull<<62;
    v->eval_source=PLAY_EVAL_SEARCH;v->eval_cp=35;v->eval_depth=6;
    v->bot_depth=6;v->bot_nodes=120000;v->bot_tt_hits=9000;v->bot_nps=100000;v->bot_used=1.2;
    snprintf(v->bot_line,sizeof v->bot_line,"Qxd5 Nc3 Qa5 d4 Nf6 Nf3");
    if(scene==WARM_THINKING){v->phase=PLAY_BOT_THINKING;v->side_to_move=PLAY_BLACK;v->bot_left=6.5;v->bot_working=7;return;}
    v->phase=PLAY_OVER;v->result=PLAY_RESULT_PLAYER;v->in_check=1;v->side_to_move=PLAY_BLACK;
}
/* The old companions: the time each is drawn at (second.md 2.5's list) and, in the tree phase, the
 * inspector (1: a node, 2: a final position with its evaluation). */
static const struct { int phase; double time; int inspect; } warm_timeline[]={
    {LAB_PHASE_TREE,20,0},{LAB_PHASE_SCAN,12,0},{LAB_PHASE_TREE,20,1},{LAB_PHASE_TREE,20,2},
    {LAB_PHASE_SYSTEM,15,0},{LAB_PHASE_SYSTEM,29,0},{LAB_PHASE_SYSTEM,44,0},{LAB_PHASE_SYSTEM,56,0},
    {LAB_PHASE_SYSTEM,70,0},{LAB_PHASE_SYSTEM,86,0},{LAB_PHASE_SYSTEM,96,0},{LAB_PHASE_SYSTEM,105,0}};
static void warm_snapshot(LabSnapshot *s,int phase,double time,int inspect){
    memset(s,0,sizeof *s);
    s->version=LAB_SNAPSHOT_VERSION;s->phase=phase;s->phase_time=time;
    s->manual_layer=-1;s->inspected_board=-1;s->tree_duration=LAB_TREE_SECONDS;
    warm_cells(s->root_board);warm_cells(s->board);warm_cells(s->final_board);
    for(int i=0;i<11;i++)warm_cells(s->pv_board[i]);
    s->move_from=s->move_to=-1;
    if(inspect){
        LabInspect *v=&s->inspect;
        v->active=1;v->eval_view=inspect==2;v->kind=inspect==2?LAB_INSPECT_LEAF:LAB_INSPECT_SEARCHED;
        v->move_from=v->move_to=-1;v->score=40000;
        warm_cells(v->board);
        snprintf(v->path,sizeof v->path,"(warm-up)");   /* no real selection has it: the first one restarts the view */
        snprintf(v->headline,sizeof v->headline,"Drawn once off screen at start-up, never shown.");
    }
}
/* What warm_views' log calls a picture of the old views: the timing name (frame_view), the scope's colour. */
static const char *warm_name(const LabSnapshot *s){
    if(secondary_inspect_active(s))return s->inspect.eval_view?"inspector evaluation":"inspector";
    if(show_vga_scope(s)){
        static const char *const colour[4]={"scope red","scope green","scope blue","scope rgb"};
        int segment=vga_signal_segment(s->phase_time);return segment>=0&&segment<4?colour[segment]:"scope";
    }
    if(s->phase==LAB_PHASE_RFID)return "rfid";
    if(s->phase==LAB_PHASE_SYSTEM){int stage=lab_system_stage(s->phase_time);
        return stage==SYS_POWER?"sys_power":stage==SYS_CHESS||stage==SYS_RFID?"sys_control":stage==SYS_SENSOR?"sys_sensor":"sys_host";}
    return s->phase==LAB_PHASE_SCAN?"scan":"search";
}
typedef struct { char line[1200]; size_t used; int count; double began; } WarmLog;
/* Ends one warm picture: the GPU really did it (glFinish), its time goes on the log line. */
static void warm_done(WarmLog *log,const char *name,double began){
    EndTextureMode();lab_display_finish();
    int n=snprintf(log->line+log->used,sizeof(log->line)-log->used,"%s%s %.1f",log->count?", ":"",name,(GetTime()-began)*1000);
    if(n>0&&(size_t)n<sizeof(log->line)-log->used)log->used+=(size_t)n;
    log->count++;
}
static void warm_views(RenderTexture2D target,Font body,Font code){
    static PlayView play;static LabSnapshot s;
    WarmLog log={.began=GetTime()};
    static const char *const scene_names[WARM_PLAYER_SCENES]={"player setup","player thinking","player over"};
    /* the visitor's game: three states, the link down, GAME RESUMED; then the talk without a game */
    for(int scene=0;scene<WARM_PLAYER_SCENES;scene++){
        double began=GetTime();warm_play(&play,scene);
        BeginTextureMode(target);secondary_player_draw(&play,began,&(SecondaryPlayerLink){.talk=true});
        warm_done(&log,scene_names[scene],began);
    }
    double began=GetTime();warm_play(&play,WARM_SETUP);
    BeginTextureMode(target);
    secondary_player_draw(&play,began,&(SecondaryPlayerLink){.talk=true,.offline=true,.offline_seconds=3,.link_text="warm-up"});
    warm_done(&log,"player offline",began);
    began=GetTime();warm_play(&play,WARM_THINKING);
    secondary_player_resumed(&play,began,true);               /* the card, open, with its clock line */
    BeginTextureMode(target);secondary_player_draw(&play,began+1.0,&(SecondaryPlayerLink){.talk=true});
    warm_done(&log,"player resumed",began);
    secondary_player_reset();                                  /* the first real frame starts afresh */
    warm_snapshot(&s,LAB_PHASE_TREE,0,0);
    began=GetTime();BeginTextureMode(target);no_game_card(&s,false,0,"");warm_done(&log,"no game",began);
    began=GetTime();BeginTextureMode(target);no_game_card(&s,true,3,"warm-up");warm_done(&log,"no game offline",began);
    snprintf(s.second.slide_id,sizeof(s.second.slide_id),"%s",talk_deck()->count>0?talk_deck()->slide[0].id:"");
    s.second.slide=0;s.second.slides=talk_deck()->count;
    began=GetTime();BeginTextureMode(target);presentation_card(&s);warm_done(&log,"presentation card",began);
    /* the old companions of the window slides, the RFID field among them */
    for(size_t i=0;i<sizeof(warm_timeline)/sizeof(warm_timeline[0]);i++){
        warm_snapshot(&s,warm_timeline[i].phase,warm_timeline[i].time,warm_timeline[i].inspect);
        began=GetTime();BeginTextureMode(target);ClearBackground(bg);timeline_view(&s,body,code);
        warm_done(&log,warm_name(&s),began);
    }
    warm_snapshot(&s,LAB_PHASE_SYSTEM,103,0);   /* the talk's scope before its first sample (no telemetry) */
    began=GetTime();BeginTextureMode(target);scope_waiting(&s,0,body,code);warm_done(&log,"scope waiting",began);
    warm_snapshot(&s,LAB_PHASE_RFID,8,0);
    began=GetTime();BeginTextureMode(target);ClearBackground(bg);rfid_secondary_warm(CW,CH);warm_done(&log,warm_name(&s),began);
    /* the page companions, at t 0 and at their held frame (their own log line) */
    began=GetTime();companions_warm(target,body,code);
    int n=snprintf(log.line+log.used,sizeof(log.line)-log.used,", companions %.1f",(GetTime()-began)*1000);
    if(n>0&&(size_t)n<sizeof(log.line)-log.used)log.used+=(size_t)n;
    printf("Second display warmed: %d pictures and the companions in %.1f ms (%s ms)\n",log.count,(GetTime()-log.began)*1000,log.line);
}

/* ---- The scope's adapter board (CONTRACT.md 5.16; deck_hw.md 2.10) -------------------------
 * The scope on this CRT shows the Pi 5's VGA output, so its model is told the board the Pi 5 drives:
 * at start (-1, not known yet) and whenever the Pi 5 names another (at each link-up, after SWAP
 * BOARDS). vga_signal.c acts on it behind vga.model_follows_board (lane hw-scene). */
static void follow_peer_board(void){
    static int told=-2;
    int board=lab_output_peer_board();
    if(board==told)return;
    vga_signal_set_board(board);
    if(board>=0)printf("VGA model: the Pi 5 drives the %s board (vga_signal_set_board)\n",lab_board_name(board));
    told=board;
}

/* ---- LAB_SECOND_SHOTS=DIR (tests; platform.md 3.2) -------------------------------------------
 * The canvas as the CRT shows it, S seconds after every change of what the Pi 5 asks for (the
 * SECOND section's view, companion, slide or epoch) or of what this display shows (its view, the
 * link going quiet), for each S of LAB_SECOND_SHOT_TIMES (default 0.5; up to eight, commas):
 * DIR/second_NNN_<slide id>_<view>_tS.png. NNN counts the changes from 001 on; <view> is player,
 * offline (the game under the notice), timeline, test, interlude, explorer or a page companion's
 * name. A change before a shot is due takes its place, so a picture always shows what its name
 * says. Before the first STATE only a refusal by the master is saved (the link screen says why:
 * second_NNN_none_refused_tS.png); the link screen while connecting is not. */
#define SHOT_TIMES_MAX 8
static struct {
    bool on;char dir[1024];
    double times[SHOT_TIMES_MAX];int time_count;
    int change,next;           /* NNN of the newest change; which of its times comes next */
    double changed_at;
    bool seen_any,seen_offline,seen_refused;SecondShow seen_show;LabSecond seen;
    char slide[24],view[32];   /* the names of the newest change */
} shots;
static void shots_init(const char *start_directory){
    const char *dir=getenv("LAB_SECOND_SHOTS");
    if(!dir||!*dir)return;
    if(dir[0]!='/'&&start_directory[0])snprintf(shots.dir,sizeof(shots.dir),"%s/%s",start_directory,dir);
    else snprintf(shots.dir,sizeof(shots.dir),"%s",dir);
    mkdir(shots.dir,0755);
    const char *list=getenv("LAB_SECOND_SHOT_TIMES");
    char copy[256];snprintf(copy,sizeof(copy),"%s",list&&*list?list:"0.5");
    for(char *save=NULL,*item=strtok_r(copy,",",&save);item&&shots.time_count<SHOT_TIMES_MAX;item=strtok_r(NULL,",",&save)){
        double t=atof(item);if(!isfinite(t)||t<0)continue;
        int at=shots.time_count++;while(at>0&&shots.times[at-1]>t){shots.times[at]=shots.times[at-1];at--;}shots.times[at]=t; /* in order */
    }
    shots.on=shots.time_count>0;
    printf("Second shots: %s, %d picture%s after every change\n",shots.dir,shots.time_count,shots.time_count==1?"":"s");
}
/* Slide ids are plain words already; anything else becomes '-' so the name stays one file name. */
static void shot_name(char *out,size_t size,const char *text){
    size_t n=0;
    for(const char *c=text;*c&&n+1<size;c++,n++)
        out[n]=(char)((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='_'||*c=='-'||*c=='.'?*c:'-');
    out[n]=0;
    if(!n)snprintf(out,size,"none");
}
/* A new change: its number, when it happened, and the two names. */
static void shots_change(const char *slide,const char *view,double now){
    shots.change++;shots.next=0;shots.changed_at=now;
    shot_name(shots.slide,sizeof(shots.slide),slide);
    shot_name(shots.view,sizeof(shots.view),view);
}
static void shots_watch(const LabSnapshot *s,const SecondChoice *c,bool have,bool refused,double now){
    if(!shots.on)return;
    if(!have){
        if(refused&&!shots.seen_refused){shots.seen_refused=true;shots.seen_any=true;shots_change("","refused",now);}
        return;
    }
    shots.seen_refused=false;
    const LabSecond *g=&s->second;
    bool changed=!shots.seen_any||g->view!=shots.seen.view||g->companion!=shots.seen.companion||g->epoch!=shots.seen.epoch||
        strncmp(g->slide_id,shots.seen.slide_id,sizeof(g->slide_id))||c->show!=shots.seen_show||c->offline!=shots.seen_offline;
    if(!changed)return;
    shots.seen=*g;shots.seen_show=c->show;shots.seen_offline=c->offline;shots.seen_any=true;
    char id[sizeof(g->slide_id)+1];memcpy(id,g->slide_id,sizeof(g->slide_id));id[sizeof(g->slide_id)]=0;
    const char *name=talk_companion_name(g->companion);
    shots_change(id,c->show==SECOND_SHOW_PAGE&&name?name:c->show==SECOND_SHOW_PLAYER&&c->offline?"offline":show_word(c->show),now);
}
static bool shots_due(double now){return shots.on&&shots.seen_any&&shots.next<shots.time_count&&now-shots.changed_at>=shots.times[shots.next];}
/* The canvas as the CRT gets it: the last pass blends it over black, so each colour is multiplied
 * by its own alpha (display.c multiply_by_alpha); the file is opaque. */
static bool save_shown(RenderTexture2D target,const char *path){
    Image im=LoadImageFromTexture(target.texture);ImageFlipVertical(&im);
    if(im.format!=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)ImageFormat(&im,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    unsigned char *p=im.data;
    for(int i=0;p&&i<im.width*im.height;i++,p+=4){for(int k=0;k<3;k++)p[k]=(unsigned char)((p[k]*p[3]+127)/255);p[3]=255;}
    lab_display_window_picture(&im); /* this Mac's window: its last pass (a swap's stand-in), as shown */
    bool ok=im.data&&ExportImage(im,path);UnloadImage(im);return ok;
}
/* A shot reads the canvas back and writes a PNG: a stall of its own, so the log says how long it took
 * (a measurement run with LAB_FRAME_TIMING sees it as a slow frame). */
static void shots_take(RenderTexture2D target){
    char path[1400];
    snprintf(path,sizeof(path),"%s/second_%03d_%s_%s_t%g.png",shots.dir,shots.change,shots.slide,shots.view,shots.times[shots.next]);
    double began=GetTime();
    if(save_shown(target,path))printf("Second shot: %s (%.0f ms)\n",path,(GetTime()-began)*1000);
    else fprintf(stderr,"Second shot failed: %s\n",path);
    shots.next++;
}

static void help(void){
    printf("ECE453 / secondary display (1024x768) for the Pi 5 master\n"
           "  --master HOST          master address; default: found by its UDP beacon\n"
           "  --port N               TCP/UDP port, default %d\n"
           "  --link-config FILE     link settings, default config/link.conf\n"
           "  --pcb-viewer BOARD     open the PCB explorer (rfid|chessboard|sensor|power|dac) and pause\n"
           "  --capture PNG          save the 1024x768 canvas once a state is drawn, then exit\n"
           "  --window-capture PNG   the same moment, but what the window receives (also when drawn straight into it)\n"
           "  --frames N / --seconds N  close after a bounded run\n"
           "  --fps N                frame-rate cap (default CRT_RENDER_FPS or 60)\n"
           "  --pcb-tab schematic    measurement: the explorer opened by --pcb-viewer shows the schematic\n"
           "  --pcb-orbit DEG        measurement: the explorer's board turns DEG degrees every frame\n"
           "  LAB_FRAME_TIMING=1|cpu per-view CPU/GPU time of each frame (see secondary_main.c)\n"
           "  LAB_SECOND_SHOTS=DIR  tests: the picture as the CRT shows it, 0.5 s after every change of view\n"
           "                        or slide: DIR/second_NNN_<slide>_<view>_t0.5.png (LAB_SECOND_SHOT_TIMES=0.5,3)\n"
           "In the talk (phase2_primary --talk) the Pi 5 decides what this display shows: the visitor's game\n"
           "or the slide's companion; this display's keys and mouse do nothing then, nor in play mode.\n"
           "In the show: Space pause; Tab next phase; arrows scrub; R restart: all act on the master.\n"
           "PCB VIEWER pauses the show and opens the board/schematic explorer; RESUME closes it.\n",LINK_DEFAULT_PORT);
}
int main(int argc,char **argv){
    const char *capture=NULL,*window_capture=NULL,*viewer_start=NULL,*master=NULL,*link_config_path="config/link.conf",*viewer_tab=NULL;
    int port=0,frames_limit=0,target_fps=0;double seconds=0;float viewer_orbit=0;
    setvbuf(stdout,NULL,_IOLBF,0);
    char start_directory[1024]="";if(!getcwd(start_directory,sizeof(start_directory)))start_directory[0]=0;
    if(!lab_paths_enter_project(argv[0]))return 1;
    lab_platform_apply_cpus("LAB_RENDER_CPUS");
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--help")){help();return 0;}
        if(i+1>=argc){fprintf(stderr,"Missing option value: %s\n",argv[i]);return 2;}
        const char *key=argv[i],*value=argv[++i];
        if(!strcmp(key,"--master"))master=value;
        else if(!strcmp(key,"--port"))port=atoi(value);
        else if(!strcmp(key,"--link-config"))link_config_path=value;
        else if(!strcmp(key,"--pcb-viewer"))viewer_start=value;
        else if(!strcmp(key,"--capture"))capture=value;
        else if(!strcmp(key,"--window-capture"))window_capture=value;
        else if(!strcmp(key,"--frames"))frames_limit=atoi(value);
        else if(!strcmp(key,"--seconds"))seconds=atof(value);
        else if(!strcmp(key,"--fps"))target_fps=atoi(value);
        else if(!strcmp(key,"--pcb-tab"))viewer_tab=value;
        else if(!strcmp(key,"--pcb-orbit"))viewer_orbit=(float)atof(value);
        else{fprintf(stderr,"Unknown option: %s\n",key);return 2;}
    }
    if(port<0||port>65535||frames_limit<0||!isfinite(seconds)||seconds<0||target_fps<0||target_fps>240||!isfinite(viewer_orbit)){fprintf(stderr,"Invalid options.\n");return 2;}
    static char capture_path[2048];
    if(capture&&capture[0]!='/'&&start_directory[0]){snprintf(capture_path,sizeof(capture_path),"%s/%s",start_directory,capture);capture=capture_path;}
    static char window_capture_path[2048];
    if(window_capture&&window_capture[0]!='/'&&start_directory[0]){snprintf(window_capture_path,sizeof(window_capture_path),"%s/%s",start_directory,window_capture);window_capture=window_capture_path;}
    if(!target_fps){const char *fps=getenv("CRT_RENDER_FPS");target_fps=fps&&atoi(fps)>0?atoi(fps):60;}

    LinkConfig config;link_config_defaults(&config,LINK_ROLE_SECONDARY);
    if(!link_config_load(&config,link_config_path))printf("Link: no %s, using defaults\n",link_config_path);
    if(master)snprintf(config.master_host,sizeof(config.master_host),"%s",master);
    if(port)config.port=port;
    config.refresh_hz=(float)target_fps;

    if(!lab_display_open("ECE453 / Secondary - board and instruments",CW,CH))return 1;
    /* Esc must never quit this display's show (raylib's default; the launcher would then stop the
     * service): a keyboard plugged in here uses it to end a color test. */
    SetExitKey(KEY_NULL);
    lab_display_place(2);SetTargetFPS(lab_display_paced()?0:target_fps);lab_input_init(LINK_ROLE_SECONDARY,CW,CH);
    lab_output_init(LINK_ROLE_SECONDARY); /* the adapter board (make swap_vga) and the curves the Pi 5 sends */
    follow_peer_board(); /* the scope's VGA model: the Pi 5's board, not known until the link is up */
    /* Connect while the instruments initialise; the master sees READY afterwards. */
    if(!link_secondary_start(&config)){fprintf(stderr,"Link could not start.\n");CloseWindow();return 1;}
    BeginDrawing();ClearBackground(bg);DrawText("Loading secondary display...",30,80,24,mint);EndDrawing();
    Font body=load_font(false),code=load_font(true);
    play_screen_init(body,code);
    if(!secondary_board_init(body,code)||!rfid_secondary_init(body,code)){
        fprintf(stderr,"Secondary view could not be initialized.\n");link_secondary_stop();CloseWindow();return 1;
    }
    secondary_system_init(body,code);bool explorer_ready=secondary_pcb_init(body,code);
    secondary_inspect_init(body,code); /* inspect lane */
    /* The talk: the visitor's game, and the slides' companions with the kit and the talk's words.
     * Both paint their atlases through framebuffers, so they come before any target is bound. */
    if(!secondary_player_init(body,code))fprintf(stderr,"Player view: no piece atlas; the visitor's game would be blank.\n");
    companions_init(body,code);
    shots_init(start_directory);
    timing_start(target_fps);
    char cache[1024];snprintf(cache,sizeof(cache),"/tmp/ece453-secondary-%d",(int)getpid());mkdir(cache,0700);
    RenderTexture2D target=load_canvas(CW,CH);SetTextureFilter(target.texture,TEXTURE_FILTER_BILINEAR);
    /* The master's interlude (title card and video) from this display's own
     * copy of the video; settings: show_* in config/link.conf. */
    LabShowConfig show_config;lab_show_config_defaults(&show_config,false);lab_show_config_load(&show_config,link_config_path);
    LabShowView *show=lab_show_view_create(&show_config,CW,CH,"secondary");
    lab_display_direct_ready(); /* its one-time probes now, not in the first interlude frame */
    if(lab_quality("secondary.warm_views",0)>.5f)warm_views(target,body,code); /* original 0: the first use of each view at its take-over */
    static LabSnapshot state;
    bool explorer=false,viewer_pending=viewer_start&&explorer_ready,captured=false,was_connected=false;
    uint32_t explorer_generation=0,explorer_navigation=0;
    int frames=0,drawn_states=0;lab_profile_start("secondary");
    double started=GetTime(),previous=started,report_at=started,worst=0,busy=0;int report_frames=0;
    const Rectangle open_button={824,12,180,34},back_button={20,12,150,36},resume_button={828,12,176,36};
    /* The talk's state between frames: GAME RESUMED (second_resume.c), when the page companion on
     * screen came up (its idle clock), and the view STATUS last reported to the Pi 5. */
    SecondResume resume;second_resume_reset(&resume);
    bool page_on=false;int32_t page_id=0;uint32_t page_epoch=0;double page_since=started;
    LinkStatus last_status={0};uint8_t reported_view=LINK_SHOWN_LINK;
    /* secondary.player_skip_idle: whether the canvas still holds the visitor's view as last drawn, and
     * the canvas passes it saved (all told, and since the last statistics note). */
    bool canvas_holds_player=false;unsigned skipped_total=0,skipped_note=0;
    /* The talk's scope before its first sample: since when its waiting card is up. */
    bool scope_was_waiting=false;double scope_wait_since=started;
    /* The video's take-over: since when the Pi 5 has asked for it (the visitor's view waits for its first frame). */
    bool interlude_on=false,interlude_waits=false;double interlude_since=started;
    /* raylib reports every texture and vertex array it frees at INFO level; while the show runs
     * those lines went to launcher.log on the SD card from the render thread (up to ~180 a second
     * on the Pi 3B+), a write that can stall a frame. Start-up has been reported by now: from here
     * on only warnings and errors. LAB_RAYLIB_LOG=info keeps everything. */
    {const char *keep=getenv("LAB_RAYLIB_LOG");if(!keep||strcmp(keep,"info"))SetTraceLogLevel(LOG_WARNING);}
    while(!WindowShouldClose()){
        double begin=GetTime(),dt=fmin(begin-previous,.1),cpu_begin=timing.mode?thread_cpu_seconds():0;previous=begin;probe_begin=cpu_begin;
        lab_display_update();lab_input_begin_frame();lab_output_frame(GetTime());
        follow_peer_board(); /* the Pi 5's adapter board, named at each link-up and after SWAP BOARDS */
        LinkFrame frame=link_secondary_frame(dt,&state);LinkInfo info;link_secondary_info(&info);
        /* A color test from the Pi 5's TESTS tab (output_control.h): it alone is shown until it ends. */
        double test_elapsed=0;const LabTest *test=lab_output_test(&test_elapsed);
        LinkBlob blob;while(link_secondary_take_blob(&blob)){apply_blob(&blob,cache);free(blob.data);}
        PROBE(P_BLOBS);
        static RfidSlice streamed;if(link_secondary_take_rfid_slice(&streamed))rfid_secondary_set_slice(&streamed);
        rfid_secondary_set_linked(frame.connected);
        if(frame.connected!=was_connected){printf("Link: %s\n",info.text);was_connected=frame.connected;}
        bool have=frame.have_state&&state.version==LAB_SNAPSHOT_VERSION,live=have&&frame.connected;
        if(have)secondary_sensor_ingest(&state.live_board,info.session,begin); /* board2d lane: every frame, every phase */
        int show_stage=lab_show_view_update(show,&frame.show,frame.master_us);
        if(show_stage!=LAB_SHOW_NONE)explorer=false; /* the interlude covers everything */
        /* What to show (second_view.c). In the talk the Pi 5 names it: no explorer, no local input. */
        SecondChoice choice=choose_view(test!=NULL,show_stage!=LAB_SHOW_NONE,explorer,have,&frame,&state);
        if(choice.talk){explorer=false;viewer_pending=false;}
        /* The scope's samples, where the scope can be drawn (in the talk: only on the timeline's view). */
        if(have&&show_vga_scope(&state)&&!state.search_waiting&&(!choice.talk||choice.show==SECOND_SHOW_TIMELINE)){
            const LinkVgaCapture *sampled=link_secondary_vga(frame.vga_capture);
            if(sampled)link_vga_telemetry(sampled,state.phase_time,&state.vga);
        }
        PROBE(P_VGA);
        if(have&&viewer_pending&&live){
            explorer=secondary_pcb_open(viewer_start);viewer_pending=false;
            if(explorer)secondary_pcb_test(viewer_tab&&!strcmp(viewer_tab,"schematic"),viewer_orbit);
            explorer_generation=state.resume_generation;explorer_navigation=state.navigation_generation;
            if(explorer)link_secondary_command(LINK_CMD_INSPECT,0);
        }
        if(explorer&&have&&(state.resume_generation!=explorer_generation||state.navigation_generation!=explorer_navigation)){
            explorer=false;printf("Secondary: PCB explorer closed on presentation resume or navigation.\n");
        }
        Vector2 mouse=lab_display_mouse();bool click=IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        if(!choice.local_input){
            /* The talk and play mode: a keyboard or mouse at this CRT does nothing (second_view.h). */
        }else if(test){
            /* Only Esc during a test: it ends the test on both CRTs (this one at once, the Pi 5 is told). */
            if(IsKeyPressed(KEY_ESCAPE)){lab_output_request_test_end();test=lab_output_test(&test_elapsed);}
        }else if(explorer){
            if(IsKeyPressed(KEY_SPACE)||(click&&CheckCollisionPointRec(mouse,resume_button))){link_secondary_command(LINK_CMD_RESUME,0);explorer=false;}
            else if(click&&CheckCollisionPointRec(mouse,back_button))explorer=false;
            else secondary_pcb_update(CW,CH,mouse,lab_display_delta(),click);
        }else if(show_stage!=LAB_SHOW_NONE){
            /* The master pauses or skips the interlude; it is the same on both CRTs. */
            if(IsKeyPressed(KEY_SPACE))link_secondary_command(LINK_CMD_SET_PAUSED,frame.show.rate>0);
            if(IsKeyPressed(KEY_TAB))link_secondary_command(LINK_CMD_NEXT_PHASE,state.phase);
        }else if(have){
            /* Each request names the state it was issued against, so a repeat or a
             * late arrival cannot toggle twice or skip a phase on the master. */
            if(IsKeyPressed(KEY_SPACE))link_secondary_command(LINK_CMD_SET_PAUSED,!state.paused);
            if(IsKeyPressed(KEY_TAB))link_secondary_command(LINK_CMD_NEXT_PHASE,state.phase);
            if(IsKeyPressed(KEY_R))link_secondary_command(LINK_CMD_RESET,0);
            if(IsKeyPressed(KEY_LEFT))link_secondary_command(LINK_CMD_STEP,-1);
            if(IsKeyPressed(KEY_RIGHT))link_secondary_command(LINK_CMD_STEP,1);
            /* (not over the inspector's evaluation, whose stage tabs sit there: the show is paused for it anyway) */
            if(click&&CheckCollisionPointRec(mouse,open_button)&&explorer_ready&&!(secondary_inspect_active(&state)&&state.inspect.eval_view)){
                explorer=secondary_pcb_open(inspection_board(&state));explorer_generation=state.resume_generation;explorer_navigation=state.navigation_generation;
                if(explorer){link_secondary_command(LINK_CMD_INSPECT,0);secondary_pcb_update(CW,CH,mouse,(Vector2){0},false);}
            }
        }
        /* The old loops' keys may have opened or closed the explorer or ended a test. */
        choice=choose_view(test!=NULL,show_stage!=LAB_SHOW_NONE,explorer,have,&frame,&state);
        /* The video's take-over (the override on the video slide): what the Pi 5 names under the video
         * stays on this CRT until the decoder has its first frame up, then the video replaces it from one
         * frame to the next, with no black between (the decoder's start took 0.15 s on this Mac and about
         * 1 s on the Pi 3B+, lane loop-c's record). Under the override that is the presentation card,
         * never the game (an older Pi 5 named the game). At most VIDEO_HOLD_SECONDS: a decoder that never
         * starts cannot keep it up for good. lab_show_view_update has already fed the decoder this frame. */
        if(choice.talk&&choice.show==SECOND_SHOW_INTERLUDE){
            if(!interlude_on){interlude_since=begin;interlude_waits=true;}
            interlude_on=true;
            bool first_frame=lab_show_view_ready(show,&frame.show);
            if(!first_frame&&begin-interlude_since<VIDEO_HOLD_SECONDS)
                choice.show=choose_view(test!=NULL,false,explorer,have,&frame,&state).show;
            else if(interlude_waits){   /* the switch: how long the named view stayed up (D1 measures it on the Pi 3B+) */
                interlude_waits=false;
                printf("Second display: the video's first frame %s %.0f ms after the take-over; the named view stayed up until then\n",
                       first_frame?"came":"did not come in",(begin-interlude_since)*1000);
            }
        }else interlude_on=false;
        /* GAME RESUMED when the visitor's game comes back after a take-over, the video or a colour test. */
        {   SecondResumeInput in={.talk=choice.talk,.player=choice.show==SECOND_SHOW_PLAYER,.offline=choice.offline,
                                  .held=have&&state.play_mode&&state.play.held!=PLAY_HELD_NO,.now=begin};
            bool clock_was_held=false;
            if(second_resume_update(&resume,&in,&clock_was_held)){
                secondary_player_resumed(&state.play,begin,clock_was_held); /* the card shows only in a game (secondary_player.c) */
                if(state.play.phase>=PLAY_YOUR_TURN&&state.play.phase<=PLAY_PUT_BACK)
                    printf("Second display: GAME RESUMED%s\n",clock_was_held?" (the clock was stopped meanwhile)":"");
            }
        }
        /* A page companion's idle clock starts again with each companion and each new epoch. */
        if(choice.show==SECOND_SHOW_PAGE&&(!page_on||page_id!=state.second.companion||page_epoch!=state.second.epoch)){
            page_since=begin;page_id=state.second.companion;page_epoch=state.second.epoch;
        }
        page_on=choice.show==SECOND_SHOW_PAGE;
        /* secondary.sensor_talk_type (the talk's default 1; 0: today's sizes): input_live's old view with no
         * text under 18 px for visitors a few metres away. The old show never sets it. */
        secondary_sensor_set_talk(choice.talk&&lab_quality("secondary.sensor_talk_type",1)>.5f);
        bool scope_waits=choice.show==SECOND_SHOW_TIMELINE&&choice.talk&&show_vga_scope(&state)&&!state.vga.valid;
        if(scope_waits&&!scope_was_waiting)scope_wait_since=begin;
        scope_was_waiting=scope_waits;
        shots_watch(&state,&choice,have,info.phase==LINK_REJECTED,begin);
        bool shot_due=shots_due(begin);
        int view=frame_view(&choice,explorer,have,&state);
        /* secondary.pcb_preload: the explorer's boards are prepared while the light tree view is up, and
         * only where its PCB VIEWER button is (the old show): the talk and play mode never open it. */
        if(view==VIEW_SEARCH&&choice.show==SECOND_SHOW_TIMELINE&&choice.local_input&&explorer_ready)secondary_pcb_preload_start();
        lab_quality_poll(begin);
        /* secondary.color_clear (original 0): the window's depth buffer is never
         * used either, so the copy to the window clears only its colour. */
        lab_display_set_present_options((lab_quality("secondary.color_clear",0)>.5f?LAB_PRESENT_COLOR_CLEAR:0)|(timing.mode==TIMING_FULL?LAB_PRESENT_TIMED:0)|
            (lab_quality("secondary.test_no_blit",0)>.5f?LAB_PRESENT_TEST_NO_BLIT:0)); /* test_no_blit: measurement only, a black frame */
        /* secondary.canvas_point (original 0): the canvas is copied to the window 1:1, where
         * bilinear filtering samples exactly one texel; point sampling reads the same value. */
        {   static int filter=-1;int want=lab_quality("secondary.canvas_point",0)>.5f?TEXTURE_FILTER_POINT:TEXTURE_FILTER_BILINEAR;
            if(want!=filter){SetTextureFilter(target.texture,want);filter=want;}}
        bool direct=false,player_canvas=false;const char *shot=NULL;
        /* A capture waits for a drawn state and, where the scope is drawn, for its samples. */
        bool scope_drawn=choice.show==SECOND_SHOW_TIMELINE&&show_vga_scope(&state);
        bool sample_ready=have&&!state.search_waiting&&(!scope_drawn||state.vga.valid);
        lab_display_hide_pointer(test!=NULL||!choice.local_input);
        if(choice.show==SECOND_SHOW_TEST){
            /* The test alone, into the canvas (1:1 with the CRT's pixels): no presentation, no
             * interlude, no cursor, no pointer. The board's table without curves is in place. */
            BeginTextureMode(target);lab_test_draw(test,test_elapsed,CW,CH);EndTextureMode();
        }else if(choice.show==SECOND_SHOW_INTERLUDE){
            /* The interlude: straight into the window when the display allows (one
             * full-screen pass fewer), else into the target. */
            const char *show_shot=lab_show_view_capture(show,&frame.show,show_stage,frame.master_us);
            direct=!show_shot&&!shot_due&&lab_quality("show.direct_window",1)>.5f&&lab_display_direct_ready();
            if(direct)lab_display_begin_direct(BLACK);else{BeginTextureMode(target);ClearBackground(BLACK);}
            lab_show_view_draw(show,&frame.show,show_stage,CW,CH);if(!show_shot&&choice.local_input)lab_input_draw_cursor();
            if(direct)rlDrawRenderBatchActive();else EndTextureMode();
            if(show_shot&&!save_canvas(target,show_shot))fprintf(stderr,"Show capture failed: %s\n",show_shot);
        }else{
        /* secondary.direct_window (original 0): the frame is drawn straight into
         * the window instead of into the canvas texture that is then copied to
         * it, one full-screen pass fewer. Only where the display keeps the
         * canvas arithmetic (lab_display_direct_ready), and never for a frame
         * saved as a capture. Can move a line that lies exactly between two pixel
         * rows to the neighbouring row. */
        direct=!(capture&&!captured)&&!shot_due&&!(have&&secondary_inspect_capture_due(&state))&&lab_quality("secondary.direct_window",0)>.5f&&lab_display_direct_ready();
        PROBE(P_UPDATE);probe_phase=have?(int)state.phase:-1;probe_phase_time=have?state.phase_time:0;
        /* The visitor's view in its own layout (not play mode's scaled screen, not the talk's no-game card). */
        SecondaryPlayerLink player_link={.talk=choice.talk,.offline=choice.offline,.offline_seconds=frame.state_age,.link_text=info.text};
        bool native_player=choice.show==SECOND_SHOW_PLAYER&&!choice.scaled_play&&!(choice.talk&&!state.play_mode);
        /* secondary.player_skip_idle (original 0; second.md 2.6), the fall-back if that view costs the
         * Pi 3B+ too much: while its picture would not change (secondary_player_dirty: the same game as
         * far as the picture shows it, the same link, no motion; the two slow pulses then step at 10 Hz)
         * the frame skips the canvas pass and shows the canvas, which still holds that picture. Only where
         * it does: the last canvas pass drew this view, and this frame is not drawn into the window. */
        bool skip=native_player&&!direct&&canvas_holds_player&&lab_quality("secondary.player_skip_idle",0)>.5f&&
                  !secondary_player_dirty(&state.play,begin,&player_link);
        if(skip){skipped_total++;skipped_note++;}
        else{ /* the canvas pass */
        if(direct)lab_display_begin_direct(bg);else{BeginTextureMode(target);ClearBackground(bg);}
        switch(choice.show){
        case SECOND_SHOW_EXPLORER:
            secondary_pcb_draw(CW,CH);DrawRectangle(0,0,CW,64,(Color){4,15,9,255});
            companion_button(code,back_button,"RETURN",mouse);companion_button(code,resume_button,"RESUME",mouse);
            DrawTextEx(code,"PCB EXPLORER / PAUSED",(Vector2){260,21},22,.3f,mint);
            break;
        case SECOND_SHOW_PLAYER:
            if(choice.scaled_play){ /* play mode, knob off: the primary's play screen (made for 1600 x 1200), scaled */
                BeginMode2D((Camera2D){.zoom=(float)CW/1600});play_screen_draw(&state.play,1600,1200,(Vector2){-1,-1},GetTime());EndMode2D();
            }else if(choice.talk&&!state.play_mode)no_game_card(&state,choice.offline,frame.state_age,info.text);
            else secondary_player_draw(&state.play,begin,&player_link);
            break;
        case SECOND_SHOW_PAGE:{
            /* The slide's companion, on the slide's clock as the link carries it (companion.h). */
            const Companion *companion=companion_find(state.second.companion);
            CompanionContext context={.t=link_second_time(&state.second,frame.master_us),.rate=state.second.rate,.idle=begin-page_since,
                .epoch=state.second.epoch,.width=CW,.height=CH,.body=body,.mono=code,.state=&state,.warm=false};
            if(companion&&companion->draw)companion->draw(&context);
            break;
        }
        case SECOND_SHOW_CARD:  /* the override over a slide with no view of its own here */
            presentation_card(&state);
            break;
        case SECOND_SHOW_TIMELINE:
            if(state.phase==LAB_PHASE_RFID){
                rfid_secondary_set_delta_reference(state.rfid_delta_reference);
                rfid_secondary_draw((float)state.phase_time,CW,CH,state.playback_rate);
            }else if(scope_waits)scope_waiting(&state,begin-scope_wait_since,body,code); /* the talk: no sample yet */
            else timeline_view(&state,body,code);
            if(choice.talk)paused_panel(&state); /* the visitor's clock held by this take-over */
            loading_overlay(&state,CW,body,code);
            if(choice.local_input&&!(secondary_inspect_active(&state)&&state.inspect.eval_view))companion_button(code,open_button,"PCB VIEWER",mouse);
            break;
        default: /* SECOND_SHOW_LINK: nothing received yet (a test and the interlude are drawn above) */
            link_screen(&info,body,code);
            break;
        }
        /* A lost link: the old LINK LOST banner, but not over the native player view, which says it itself. */
        if(choice.offline&&!(choice.show==SECOND_SHOW_PLAYER&&!choice.scaled_play))stale_banner(&info,frame.state_age,code);
        if(choice.local_input)lab_input_draw_cursor();
        if(direct)rlDrawRenderBatchActive();else EndTextureMode();
        if(!direct&&have&&choice.show==SECOND_SHOW_TIMELINE)secondary_inspect_capture(target,&state); /* inspect lane: LAB_INSPECT_CAPTURES (measurement) */
        } /* the canvas pass */
        player_canvas=native_player&&!direct; /* drawn into the canvas now, or kept there */
        PROBE(P_DRAW);
        shot=window_capture&&!captured&&have&&drawn_states+1>=4&&sample_ready&&capture_due(have,begin)?window_capture:NULL;
        }
        double submitted=GetTime(),gpu=0;
        if(timing.mode==TIMING_FULL){lab_display_finish();double drained=GetTime();gpu=drained-submitted;submitted=drained;}
        bool shot_saved=direct?lab_display_present_direct(shot):lab_display_present(target,shot);
        canvas_holds_player=player_canvas;
        PROBE(P_PRESENT);
        frames++;
        if(timing.mode==TIMING_FULL)gpu+=lab_display_blit_done()-submitted; /* the present pass: one quad, so nearly all GPU */
        if(frames==1)link_secondary_set_ready(true);
        if(have)drawn_states++;
        if(shot){captured=shot_saved;if(!captured){fprintf(stderr,"Window capture failed: %s\n",shot);break;}}
        if(capture&&!captured&&drawn_states>=4&&sample_ready&&capture_due(have,begin)){captured=save_canvas(target,capture);if(!captured){fprintf(stderr,"Capture failed: %s\n",capture);break;}}
        if(shot_due)shots_take(target); /* drawn into the canvas: a due shot never takes the direct path */
        if(lab_profile_note_due()){ /* context for tools/crt.py, once a second */
            char extra[400];lab_show_view_note(show,extra,sizeof(extra));
            char slide[32]="-",id[sizeof(state.second.slide_id)+1];
            memcpy(id,state.second.slide_id,sizeof(state.second.slide_id));id[sizeof(state.second.slide_id)]=0;
            if(choice.talk&&id[0])shot_name(slide,sizeof(slide),id);
            const char *companion=choice.show==SECOND_SHOW_PAGE?talk_companion_name(state.second.companion):NULL;
            char skipped[40]=""; /* secondary.player_skip_idle: canvas passes skipped since the last note */
            if(lab_quality("secondary.player_skip_idle",0)>.5f)snprintf(skipped,sizeof(skipped)," skipped=%u",skipped_note);
            skipped_note=0;
            lab_profile_note("refresh=%d size=%dx%d paused=%d link=%s peer=%s rtt_ms=%.2f state_age_ms=%.0f explorer=%d view=%s companion=%s slide=%s%s%s",
                target_fps,CW,CH,(int)(have&&state.paused),info.phase==LINK_UP?"up":"down",info.phase==LINK_UP&&info.peer_host[0]?info.peer_host:"-",
                info.phase==LINK_UP?info.rtt_ms:0,have?frame.state_age*1000:0,(int)explorer,show_word(choice.show),companion?companion:"none",slide,skipped,extra);
        }
        int shown_phase=choice.show==SECOND_SHOW_PLAYER?LAB_PROFILE_PLAYER:choice.show==SECOND_SHOW_PAGE||choice.show==SECOND_SHOW_CARD?LAB_PROFILE_PAGE:
            show_stage==LAB_SHOW_VIDEO||show_stage==LAB_SHOW_DONE?LAB_PROFILE_VIDEO:show_stage!=LAB_SHOW_NONE?LAB_PROFILE_TITLE:have?state.phase:0;
        double end=GetTime();lab_profile_frame(shown_phase,submitted-begin,end-begin);
        if(timing.mode)timing_frame(view,begin,thread_cpu_seconds()-cpu_begin,gpu,timing.mode==TIMING_FULL?lab_display_blit_done()-begin:0);
        busy+=end-begin;if(end-begin>worst)worst=end-begin;report_frames++;
        uint8_t shown=link_shown(choice.show);
        if(end-report_at>=1.0){
            LinkStatus status={.fps=(float)(report_frames/(end-report_at)),.frame_ms=(float)(busy/report_frames*1000),.worst_ms=(float)(worst*1000),
                .state_age_ms=(uint32_t)(frame.state_age*1000),.rss_kb=lab_platform_rss_kb(),.frames=(uint32_t)frames,.resyncs=info.drops,
                .phase=have?state.phase:-1,.explorer=explorer,.ready=1,.view=shown};
            link_secondary_report(&status);last_status=status;reported_view=shown;report_at=end;report_frames=0;busy=worst=0;
        }else if(shown!=reported_view){
            /* A new view is told to the Pi 5 at once, with the last whole second's figures. */
            LinkStatus status=last_status;
            status.view=shown;status.phase=have?state.phase:-1;status.explorer=explorer;status.ready=1;status.frames=(uint32_t)frames;
            status.state_age_ms=(uint32_t)(frame.state_age*1000);status.resyncs=info.drops;
            link_secondary_report(&status);reported_view=shown;
        }
        if(captured&&!frames_limit&&!seconds)break;
        if((frames_limit&&frames>=frames_limit&&(!(capture||window_capture)||captured))||(seconds>0&&end-started>=seconds))break;
    }
    printf("Secondary closed: %d frames, %d with presentation state",frames,drawn_states);
    if(skipped_total)printf("; the visitor's view skipped %u canvas passes (secondary.player_skip_idle)",skipped_total);
    printf(".\n");
    lab_output_flush(); /* curves the master sent in the last second */
    timing_finish();lab_profile_finish();lab_show_view_destroy(show);link_secondary_stop();
    companions_close();secondary_player_close();
    secondary_pcb_close();rfid_secondary_close();secondary_board_close();UnloadRenderTexture(target);
    if(body.texture.id!=GetFontDefault().texture.id)UnloadFont(body);if(code.texture.id!=GetFontDefault().texture.id)UnloadFont(code);
    CloseWindow();return (capture||window_capture)&&!captured?1:0;
}

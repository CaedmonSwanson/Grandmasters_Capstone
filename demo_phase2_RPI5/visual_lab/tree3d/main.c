// ECE453 visual studies: real search geometry and illustrative near-field RFID.
// Search runs in a separate worker; handwritten bot algorithms remain unchanged.
// Raspberry Pi 5 master: owns the game, the timeline and the primary 1600x1200
// display, and publishes presentation state to the Pi 3B+ secondary over Ethernet.
//
// One program, three loops, chosen at start: the show (the default, in main()), play
// mode (--play, visual_lab/play/play_loop.inc) and the talk (--talk, talk_loop.inc).
// They share this file's scenes, targets and helpers. Each phase's picture is drawn in
// parts (the scene and the canvas pass opened, the show's own header and footer, the
// pass closed), so the talk puts its own GUI over the very same scenes.
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "../display.h"
#include "../quality.h"
#include "../output_control.h"
#include "curves_ui.h"
#include "tree_ui.h"
#include "code_view.h" /* v3: the CODE window (the software behind the scene) */
#include "rfid.h"
#include "rfid_physics.h"
#include "rfid_slice.h"
#include "presentation.h"
#include "../link/link.h"
#include "../link/link_vga.h"
#include "../link/lab_input.h"
#include "../link/lab_paths.h"
#include "../board_io/board_link.h" /* board3d lane: the control board's USB-UART */
#include "profile.h"
#include "search_context.h"
#include "full_board.h"
#include "system_scene.h"
#include "postfx.h"
#include "camera_control.h"
#include "vga_signal.h"
#include "navigation.h"
#include "trace_data.h"
#include "live_view.h"
#include "show.h"
#include <unistd.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <limits.h>

#define CW 1600
#define CH 1200
#define SH 1030
#define SCENE_Y 96
#define TREE_SECONDS tree_seconds
#define RFID_SECONDS RFP_ANIMATION_SECONDS
#define PLAYLIST_SECONDS (TREE_SECONDS + LAB_RFID_SECONDS + LAB_SCAN_SECONDS + LAB_SYSTEM_SECONDS)
#define MAX_NODES LAB_TRACE_MAX_NODES

typedef LabCameraOffset ViewOffset;
static Trace trace;
static bool live_enabled=true,live_waiting,live_failed;
static double tree_seconds=LAB_TREE_SECONDS;
static unsigned live_turn;
static int live_loaded_depth,live_seed_depth=6,live_admitted_depth=6;
static bool live_finish_requested;
static char live_wait_reason[160];
static Font font, mono;
static Color ink={203,235,219,255}, muted={104,148,127,255}, mint={108,247,172,255}, gold={255,209,115,255}, cyan={104,220,238,255};
static Color bg={4,13,11,255};
static int shown_edges;
static bool have_trace;
static char link_note[96];
static float sat(float x){ return fmaxf(0,fminf(1,x)); }
static float mixf(float a,float b,float t){ return a+(b-a)*t; }
static float smooth(float t){ t=sat(t); return t*t*(3-2*t); }
static Color alpha(Color c,float a){ c.a=(unsigned char)(255*sat(a)); return c; }
static float font_size(Font f,float size){return f.texture.id==mono.texture.id ? size*1.38f : size;}
static Vector2 measure(Font f,const char*s,float size){return MeasureTextEx(f,s,font_size(f,size),.5f);}
static void text(Font f,const char *s,float x,float y,float size,Color c){ DrawTextEx(f,s,(Vector2){x,y},font_size(f,size),.5f,c); }
static Vector3 v3(float x,float y,float z){ return (Vector3){x,y,z}; }
static void line(Vector3 a,Vector3 b,Color c){ DrawLine3D(a,b,c); }
static int load_trace(const char* path){
    FILE *f=fopen(path,"r");
    if(!f){ fprintf(stderr,"Cannot open real search snapshot: %s\n",path); return 0; }
    int capacity=1000000;
    trace.nodes=calloc((size_t)capacity+1,sizeof(Node));
    if(!trace.nodes){ fclose(f); return 0; }
    char buf[2048];
    while(fgets(buf,sizeof(buf),f)){
        if(buf[0]=='#')continue;
        int id; Node n={0};
        if(sscanf(buf,"%d %d %d %d %d %d %d %d %19s",&id,&n.parent,&n.ply,&n.iteration,&n.status,&n.flags,&n.score,&n.best,n.san)!=9)continue;
        if(id<1 || id>MAX_NODES || n.parent<0 || n.parent>=id || n.iteration<1 || n.iteration>64 || n.ply<0 || n.ply>64){ fprintf(stderr,"Invalid trace record %d\n",id); fclose(f); return 0; }
        if(id>capacity){ capacity=MAX_NODES; Node* q=realloc(trace.nodes,((size_t)capacity+1)*sizeof(Node)); if(!q){fclose(f);return 0;} trace.nodes=q; }
        if(id!=trace.count+1){ fprintf(stderr,"Trace IDs must be contiguous\n");fclose(f);return 0; }
        trace.nodes[id]=n; trace.count=id;
        if(n.ply>trace.max_ply)trace.max_ply=n.ply;
        if(n.iteration>trace.iterations)trace.iterations=n.iteration;
        if(!n.parent)trace.roots[n.iteration]=id;
    }
    fclose(f);
    if(trace.count==0)return 0;
    // Reverse pass builds ordered child lists and exact subtree counts.
    for(int id=trace.count;id>=1;id--){
        Node *n=&trace.nodes[id]; n->size++;
        if(n->parent){ Node *p=&trace.nodes[n->parent]; p->size+=n->size; n->next=p->first; p->first=id; }
    }
    trace.deepest=trace.iterations;
    fprintf(stdout,"Real snapshot: %d nodes, %d iterations, %d plies.\n",trace.count,trace.iterations,trace.max_ply);
    return 1;
}
static Camera3D offset_camera(Camera3D c,ViewOffset control){
    if(fabsf(control.orbit_x)+fabsf(control.orbit_y)>.001f){
        Vector3 d=Vector3Subtract(c.position,c.target);
        d=Vector3RotateByAxisAngle(d,v3(0,1,0),control.orbit_x);
        Vector3 right=Vector3Normalize(Vector3CrossProduct(Vector3Subtract(c.target,c.position),c.up));
        d=Vector3RotateByAxisAngle(d,right,control.orbit_y);
        c.position=Vector3Add(c.target,d);
    }
    c.position=Vector3Add(c.target,Vector3Scale(Vector3Subtract(c.position,c.target),control.zoom));
    return lab_camera_apply(c);
}
#include "tree_geometry.inc"
#include "tree_show.inc" /* l2-show: the segments after the flight (final position, fly-by, replay) */
#include "tree_explore.inc" /* l2-camera: the tree phase's free camera (wheel at the pointer, keys, F, Home) */
#include "tree_inspect.inc" /* inspect lane: hover, click-select, the second display's inspector */
/* The recorded fixture (--recorded; the talk without a stored search): the saved search, its layout
 * and its board context. */
static bool fixture_load(const char *path){
    have_trace=load_trace(path);
    return have_trace&&tree_layout()&&search_context_load(path);
}

static RenderTexture2D scene,canvas,opening,scan_end,system_frame,color_frame;
static bool portal_ready,mature_portal_capture;
static bool portal_continue; /* scenes_a, tree.portal_slices: draw_scene clears only depth (see portal_build_step) */
/* Frame-pipeline settings: the "pipeline." names of visual_lab/quality.h, read
 * at start and again whenever config/quality.conf or the X key changes them.
 * Each comment gives the original behaviour, which is also the value used
 * when a name has no setting. */
static struct {
    unsigned generation;
    bool depthless;      /* 0: every render target carries a depth buffer */
    bool discard_depth;  /* 0: depth buffers are written back to memory after every pass */
    bool vga_cache;      /* 0: the scope's whole-picture statistics are recomputed every frame */
    double max_step;     /* 50 ms: the most show time one frame may advance */
    bool direct_window;  /* 0: the canvas pass is drawn into a texture that is then copied to the window */
    bool scene_in_canvas;/* 0: the 3D scene has a target of its own, copied into the canvas every frame */
    bool test_no_scene,test_no_canvas,pass_timing; /* measurement only, never set in the settings file */
} tune={.max_step=.05};
/* Set by the main loop for the one draw whose canvas nothing reads back; the
 * frozen pictures and the scope's sample always need the canvas texture. */
static bool direct_allowed,direct_frame;
/* pipeline.scene_in_canvas, this frame: the scene is drawn straight into its
 * rectangle of the canvas (one full-screen target and copy fewer). */
static bool scene_in_canvas;
static RenderTexture2D make_target(int w,int h,bool depth){
    RenderTexture2D target=depth?LoadRenderTexture(w,h):lab_color_target(w,h);
    SetTextureFilter(target.texture,TEXTURE_FILTER_BILINEAR);return target;
}
/* Where a frame's time goes (pipeline.pass_timing=1): the GPU is drained at
 * every pass boundary, so each pass is charged its own CPU and GPU work. That
 * slows the frame; it is a measurement, not a way to run the show. */
enum {PASS_SCENE,PASS_GLOW,PASS_CANVAS,PASS_MONO,PASS_BLIT,PASS_SWAP,PASS_OTHER,PASS_COUNT};
static const char *const pass_names[PASS_COUNT]={"scene","glow","canvas","mono","blit","swap","other"};
static double pass_total[4][PASS_COUNT],pass_recent[PASS_COUNT],pass_mark;static unsigned pass_frames[4],pass_recent_frames;static int pass_phase;
static void pass_until(int pass,double now){pass_recent[pass]+=now-pass_mark;pass_total[pass_phase][pass]+=now-pass_mark;pass_mark=now;}
static void pass_done(int pass){if(tune.pass_timing){lab_display_finish();pass_until(pass,GetTime());}}
static float ui_opacity=1;
/* The CURVES tool (curves_ui.h): the real mouse this frame (the presentation's may be
 * hidden while the tool has it), the header's visibility, and the window's own target. */
static Vector2 curves_mouse;static float header_opacity=1;static bool curves_press_in_ui;
static RenderTexture2D curves_overlay;
/* Esc does one thing a frame: an open CURVES window closes; in the interlude it is BACK
 * TO ANIMATION; in the animation the first press asks and a second within 4 s quits the
 * show (the launcher then stops the service, so it stays off until make start). */
static bool escape_taken,quit_requested;static double quit_asked_until=-1;
static bool play_mode; /* --play: a person plays the bot on the real chessboard (visual_lab/play/play_loop.inc) */
static bool talk_mode; /* --talk: the final software (talk_loop.inc) */
static Texture2D talk_glass; /* --talk: the picture on the SYSTEM scene's CRT glass in place of the opening (the finale: the frame shown just before it, talk_loop.inc); id 0: the opening */
static bool escape_pressed(void){if(escape_taken||!IsKeyPressed(KEY_ESCAPE))return false;escape_taken=true;return true;}
/* The CURVES button left of the right half, which its window covers when open. */
static const Rectangle header_curves_button={700,28,92,42};
/* The TREE DETAIL panel's button (tree_ui.h), left of CURVES; in the tree phase only. */
static const Rectangle header_detail_button={596,28,96,42};
/* The CODE window's button (code_view.h), left of DETAIL; in every phase. */
static const Rectangle header_code_button={510,28,80,42};
static const Rectangle tree_button={830,28,105,42},rf_button={945,28,105,42},scan_button={1060,28,105,42},system_button={1175,28,105,42},pause_button={1290,28,130,42},reset_button={1430,28,134,42};
static void loading_overlay(const LabSnapshot*s,int w,Font body_font,Font code_font){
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
static void draw_scene(double time,ViewOffset control,const LabSnapshot *state){
    lab_camera_set_offset(control);rfid_set_layer(state->manual_layer);
    if(scene_in_canvas)lab_display_begin_region(canvas,0,SCENE_Y,CW,SH);else BeginTextureMode(scene);
    if(portal_continue)glClear(GL_DEPTH_BUFFER_BIT); /* scenes_a: the portal canvas already holds the tree's edge slices */
    else ClearBackground(state->phase==LAB_PHASE_SCAN?BLACK:bg);
    if((live_enabled&&state->search_waiting&&state->phase!=LAB_PHASE_TREE)||tune.test_no_scene){}
    else if(state->phase==LAB_PHASE_SCAN)full_board_draw(state,CW,SH,control.orbit_x,control.orbit_y,control.zoom);
    else if(time>=TREE_SECONDS)rfid_scene((float)(time-TREE_SECONDS),CW,SH,control.orbit_x,control.orbit_y,control.zoom);
    else if(have_trace&&mature_portal_capture)tree_scene_recorded(0,time,CW,SH,control,true);
    else if(have_trace&&tree_show_scene(time,CW,SH,control,state)){} /* l2-show: a segment after the flight */
    else if(have_trace)tree_scene(0,time,CW,SH,control);
    if(scene_in_canvas){lab_display_end_region(canvas);return;} /* the canvas pass goes on in the same target */
    if(tune.discard_depth)lab_display_discard_depth();
    EndTextureMode();
}
/* A horizontal line of the canvas pass. It lies exactly between two rows, and
 * drawn straight into the window the driver may light the other one than it
 * does in a texture; there the line is aimed at the centre of the texture's row. */
static void hairline(int x1,int x2,int y,Color c){
    if(!direct_frame){DrawLine(x1,y,x2,y,c);return;}
    float row=y+lab_display_texture_line_row()+.5f;
    DrawLineV((Vector2){(float)x1,row},(Vector2){(float)x2,row},c);
}
static void draw_button(Rectangle r,const char*label,bool active,Vector2 mouse){
    bool over=CheckCollisionPointRec(mouse,r);
    DrawRectangleRec(r,Fade(active?(Color){24,65,45,255}:over?(Color){19,42,32,255}:(Color){9,25,19,255},ui_opacity));
    DrawRectangleLinesEx(r,1,Fade(active?mint:(Color){33,66,49,255},ui_opacity));
    Vector2 size=measure(mono,label,15);text(mono,label,r.x+(r.width-size.x)/2,r.y+(r.height-size.y)/2,15,Fade(active?mint:ink,ui_opacity));
}
static Font load_font(bool code){
    const char* paths_code[]={"visual_lab/assets/fonts/JetBrainsMono-Regular.ttf","/System/Library/Fonts/Monaco.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",NULL};
    /* Liberation Sans is metric-compatible with Arial and is bundled, so the
     * body text keeps its tuned layout on a Pi instead of falling to DejaVu. */
    const char* paths_text[]={"/System/Library/Fonts/Supplemental/Arial.ttf","visual_lab/assets/fonts/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",NULL};
    const char**paths=code?paths_code:paths_text;
    /* LAB_FONT_BODY (tests on the Mac: the Pis' Liberation Sans in place of Arial) is tried first. */
    const char *chosen=code?NULL:getenv("LAB_FONT_BODY");
    if(chosen&&*chosen&&FileExists(chosen)){Font f=LoadFontEx(chosen,48,NULL,0);if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);printf("Font (%s): %s\n","body",chosen);return f;}}
    for(int i=0;paths[i];i++)if(FileExists(paths[i])){Font f=LoadFontEx(paths[i],48,NULL,0);if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);printf("Font (%s): %s\n",code?"code":"body",paths[i]);return f;}}
    printf("Font (%s): built-in fallback; text layout will differ\n",code?"code":"body");
    return GetFontDefault();
}
static void help(void){
    printf("ECE453 / Pi 5 master display (primary 1600x1200); the Pi 3B+ runs phase2_secondary\n"
         "  make run\n"
         "  --at SECONDS           pause on the current turn's presentation timeline\n"
         "                         search4s/depth + PV retracing, RFID64, scan23, system122\n"
         "                         only depth6 startup waits; deeper depths are optional\n"
         "  --recorded             use the saved 224-second fixture instead of a live game\n"
         "  --play                 a person plays the bot on the real chessboard (no show)\n"
         "  --talk                 the final software: the talk in its GUI, a visitor's game on the second CRT\n"
         "                         (--talk-slide ID, --talk-at SECONDS paused, --talk-fresh, --talk-auto,\n"
         "                         --talk-session DIR, --talk-fast; LAB_TALK_SCRIPT drives it for tests)\n"
         "  --talk-list            the talk's slides, one tab-separated line each; no window\n"
         "  --talk-validate        check the talk's deck, pages and companions; no window\n"
         "  --stockfish PATH       override the Stockfish executable\n"
         "  --search-ms N          real engine budget, default40000, max40000\n"
         "  --search-depth N       real engine depth limit, default10, max10\n"
         "  --start SECONDS        play immediately from a selected time\n"
         "  --capture PNG          save primary 1600x1200 canvas\n"
         "  --window-capture PNG   capture actual primary window framebuffer\n"
         "  --frames N / --seconds N  close after a bounded run\n"
         "  --once                 run one presentation turn\n"
         "  --layer 0..4           inspect all copper or one layer, paused\n"
         "  --speed FACTOR         accelerate playback\n"
         "  --fps N                frame-rate cap (default CRT_RENDER_FPS or 60)\n"
         "  --auto-restart SECONDS start a new game if the engine worker stays failed this long (unattended use)\n"
         "  --single               no network link (debugging)\n"
         "  --show                 the show: after every 2 loops a title card and a part of the\n"
         "                         video on both CRTs (settings: show_* in config/link.conf);\n"
         "                         ignored for measurement runs (--recorded, --start, --seconds...)\n"
         "  --show-now             begin with an interlude (testing); --show-part 1|2, --show-at SECONDS\n"
         "                         (the first interlude starts that far in); --show-loops N;\n"
         "                         --show-force runs the schedule even in a measurement run\n"
         "                         \"touch /tmp/ece453-video-now\" starts one at once in a --show run\n"
         "  --link-config FILE     link settings, default config/link.conf\n"
         "  --port N               TCP/UDP port for the secondary display\n"
         "  --pointer MODE         native (own mouse per display) or shared (one mouse, both CRTs)\n"
         "  --secondary-side SIDE  left|right|above|below: where the other CRT stands\n"
         "  --calibrate            show mapped mouse crosshair\n"
         "  --open-detail-panel    start with the TREE DETAIL panel open (its sliders; config/tree.conf)\n"
         "  --validate             check hierarchy and board replay without windows\n"
         "  --trace FILE           saved search TSV with matching.context.tsv\n"
         "Space pause; Tab next phase; arrows scrub; R restart (either display).\n"
         "RFID: C cloud, F field lines. Drag orbit; Shift+drag pan; scroll zoom.\n"
         "Tree: scroll zooms toward the pointer (no limit until the whole tree fits); W A S D pan;\n"
         "Q/E (or -/+, PageDown/PageUp) zoom; Shift faster; F whole tree; Home or B back to the\n"
         "animation's camera. LAB_CAMERA_SCRIPT scripts these for captures (tree_explore.inc).\n"
         "E/0 all copper;1..4 isolate. Resume restores the camera over3seconds.\n"
         "Click a PCB to seek its animation; both displays follow that same time.\n"
         "Control board: LAB_BOARD_PORT=PATH names its serial port (Linux: the KitProg3's\n"
         "/dev/serial/by-id/...if02 by default; none on a Mac); its dial's push switch is Space.\n");
}
static double wrap_time(double t){t=fmod(t,PLAYLIST_SECONDS);return t<0?t+PLAYLIST_SECONDS:t;}
static int phase_at(double t);
static double phase_start(int phase);
/* v3: the scene key of the CODE window's manifest for this moment of the presentation */
static const char *code_scene(double t){
    int p=phase_at(t);
    if(p==LAB_PHASE_TREE)return "tree";
    if(p==LAB_PHASE_RFID)return "rfid";
    if(p==LAB_PHASE_SCAN)return "scan";
    static const char *const keys[SYS_COUNT]={"sys.rfid","sys.chess","sys.sensor","sys.power","sys.pi","sys.dac","sys.crt"};
    int s=lab_system_stage(t-phase_start(LAB_PHASE_SYSTEM));return keys[s<0?0:s>=SYS_COUNT?SYS_COUNT-1:s];
}
static int phase_at(double t){return t<TREE_SECONDS?LAB_PHASE_TREE:t<TREE_SECONDS+RFID_SECONDS?LAB_PHASE_RFID:t<TREE_SECONDS+RFID_SECONDS+LAB_SCAN_SECONDS?LAB_PHASE_SCAN:LAB_PHASE_SYSTEM;}
static double phase_start(int phase){return phase==0?0:phase==1?TREE_SECONDS:phase==2?TREE_SECONDS+RFID_SECONDS:TREE_SECONDS+RFID_SECONDS+LAB_SCAN_SECONDS;}
static double phase_duration(int phase){return phase==0?TREE_SECONDS:phase==1?RFID_SECONDS:phase==2?LAB_SCAN_SECONDS:LAB_SYSTEM_SECONDS;}
static const char *phase_name(int phase){return phase==0?"SEARCH":phase==1?"RFID":phase==2?"BOARD":"SYSTEM";}
/* board3d lane: the control board's stage (SYS_SENSOR) plays slower, system.sensor_time_scale
 * (original 1): show seconds per wall second there. The secondary follows by playback_rate. */
static double show_rate(double t){
    if(phase_at(t)!=LAB_PHASE_SYSTEM||lab_system_stage(t-phase_start(LAB_PHASE_SYSTEM))!=SYS_SENSOR)return 1;
    double scale=lab_quality("system.sensor_time_scale",1);return scale>=.05&&scale<=4?scale:1;
}
static double show_advance(double t,double wall){ /* wall seconds at speed 1 -> the show time reached */
    double edges[2]={phase_start(LAB_PHASE_SYSTEM)+lab_system_stage_begin(SYS_SENSOR),phase_start(LAB_PHASE_SYSTEM)+lab_system_stage_end(SYS_SENSOR)};
    for(int i=0;i<2;i++)if(t<edges[i]){double rate=show_rate(t),need=(edges[i]-t)/rate;if(wall<=need)return t+wall*rate;t=edges[i];wall-=need;}
    return t+wall*show_rate(t);
}
static LabSnapshot snapshot_at(double t,bool paused,double speed){
    LabSnapshot s={.version=LAB_SNAPSHOT_VERSION,.phase=phase_at(t),.time=t,.paused=paused,.playback_rate=paused||live_waiting?0:speed*show_rate(t),.manual_layer=-1,.inspected_board=-1};
    s.phase_time=t-phase_start(s.phase);s.scan_index=s.phase==LAB_PHASE_SCAN?lab_scan_count(s.phase_time):s.phase==LAB_PHASE_SYSTEM?64:0;
    double tree_time=s.phase==LAB_PHASE_TREE?t:TREE_SECONDS;
    double focus_time=s.phase==LAB_PHASE_TREE?t:0;
    TreeFocus focus=have_trace?tree_focus((float)focus_time):(TreeFocus){0};
    if(live_enabled){
        TreeClock replay=tree_clock(tree_time);
        /* The admitted endpoint belongs to its last depth, even if deeper
         * completed previews already exist in the worker snapshot. */
        double counters_time=fmin(replay.base_time,replay.iteration*4.0-1e-6);
        float focus_ply=focus.ply;int pv_iteration=focus.iteration;
        tree_show_snapshot(tree_time,&counters_time,&focus_ply,&pv_iteration); /* l2-show: the replay shows the depth replayed */
        search_context_fill_live(&s,counters_time,focus_ply,pv_iteration);
    }
    else search_context_fill(&s,tree_time,focus.ply);
    s.tree_duration=TREE_SECONDS;s.search_waiting=live_waiting?(live_failed?2:1):0;
    if(live_waiting)snprintf(s.live_status,sizeof(s.live_status),"%s",live_wait_reason);
    if(s.phase>=LAB_PHASE_SCAN){acq_snapshot(s.final_board,s.phase==LAB_PHASE_SCAN?s.phase_time-5:15,&s.acquisition);s.scan_index=s.acquisition.completed;}return s;
}
static bool save_canvas(RenderTexture2D target,const char *path){
    Image im=LoadImageFromTexture(target.texture);ImageFlipVertical(&im);bool ok=ExportImage(im,path);UnloadImage(im);return ok;
}
/* Optional native-frame QA capture; no screen-recording permission required.
 * Both display processes inherit the output folder from the launcher. */
static void capture_series(RenderTexture2D target,const LabSnapshot*s,bool secondary){
    static const double recorded_times[]={.03,.35,.7,1.1,1.6,2.1,7,14.8,15.2,16.2,19,23,27,31,38,47,52,60,68,78,79.5,82,86,91.8,97,100.5,104,108,117,131,146,158,164,168,170.3,171,173,176,180,184.5,186,190,194,197,201,204.5,209,213,219,222.5,223.8};
    static const double live_times[]={.03,1,4.1,5,6.1,8.1,10.1,12.1,14.1,16.1,18.1,20.1,24.1,28.1,29,30.1,32.1,36.1,38.1,39.8,40.2,44,54,70,85,103,105,110,117,125,129,133,142,156,171,183,189,193,195.3,201,205,211,219,226,234,238,244,248.8};
    static int next,turn=-1;static double prior_time;static bool initialized;const char*dir=getenv("LAB_CAPTURE_DIR");
    if(!dir||!*dir||s->search_waiting)return;
    const double *times=s->live_game?live_times:recorded_times;
    int count=s->live_game?(int)(sizeof(live_times)/sizeof(*live_times)):(int)(sizeof(recorded_times)/sizeof(*recorded_times));
    const char *step_value=getenv("LAB_CAPTURE_STEP");double step=step_value?atof(step_value):0;
    bool stepped=isfinite(step)&&step>=.1;
    if(turn!=s->game_turn||s->time<prior_time-1){initialized=false;next=0;turn=s->game_turn;}
    prior_time=s->time;
    if(!initialized){if(stepped)next=(int)floor(s->time/step);else while(next<count&&times[next]<s->time-.25)next++;initialized=true;}
    if(stepped?s->time<next*step:(next>=count||s->time<times[next]))return;
    char path[1024];
    if(s->live_game)snprintf(path,sizeof(path),"%s/%s_turn%03d_%06.2f.png",dir,secondary?"secondary":"primary",s->game_turn,s->time);
    else snprintf(path,sizeof(path),"%s/%s_%06.2f.png",dir,secondary?"secondary":"primary",s->time);
    if(!save_canvas(target,path))fprintf(stderr,"QA capture failed: %s\n",path);
    else{
        char manifest[1024];snprintf(manifest,sizeof(manifest),"%s/%s.tsv",dir,secondary?"secondary":"primary");FILE*f=fopen(manifest,"a");
        if(f){fprintf(f,"%s\t%d\t%.5f\t%d\t%d\t%d\t%d\t%s\t%s\t%u\t%u\t%u\n",path,s->game_turn,s->time,s->phase,s->iteration,s->move_from,s->move_to,s->own_move_san,s->detected_san,s->vga.current_physical[0],s->vga.current_physical[1],s->vga.current_physical[2]);fclose(f);}
    }
    if(stepped)next=(int)floor(s->time/step)+1;else while(next<count&&s->time>=times[next])next++;
}
static Rectangle layer_rect(int phase,int layer){
    if(phase==LAB_PHASE_SYSTEM)return system_scene_layer_rect(layer);
    if(phase==LAB_PHASE_RFID)return(Rectangle){121+layer*83,SCENE_Y+55,70,37};
    return(Rectangle){1070+layer*96,SCENE_Y+8,86,34};
}
/* The footer's COLOR TEST 1 / 2: the interlude (title card and that part of the video) now,
 * without waiting for the end of two loops; the animation goes on where it was afterwards. */
static const Rectangle footer_test1={966,1168,190,27},footer_test2={1162,1168,190,27};
static LabShowView *show_view; /* the interlude's picture (NULL without --show) */
static void draw_timeline(double timeline,const LabSnapshot *state,Vector2 mouse){
    int phase=state->phase;bool paused=state->paused;
    DrawRectangle(0,1126,CW,74,(Color){5,18,13,255});
    hairline(32,CW-32,1126,(Color){36,73,53,255});
    float cursor=40+(CW-80)*(float)(timeline/PLAYLIST_SECONDS);
    DrawRectangle(40,1155,CW-80,4,(Color){33,58,43,255});DrawRectangle(40,1155,(int)(cursor-40),4,phase==0?mint:cyan);
    for(int i=0;i<4;i++){
        float marker=40+(CW-80)*(float)(phase_start(i)/PLAYLIST_SECONDS);
        text(mono,TextFormat("%s / %.0fs",phase_name(i),phase_duration(i)),marker+5,1131,i==0?10:12,phase==i?mint:muted);
        if(i)DrawLine((int)marker,1149,(int)marker,1164,(Color){96,129,109,255});
    }
    tree_show_timeline(40,CW-80,PLAYLIST_SECONDS,timeline); /* l2-show: the segments' marks in the tree phase */
    DrawCircle((int)cursor,1157,5,cyan);
    text(mono,TextFormat("%s %05.1f / %.0fs",state->search_waiting==2?"ERROR":state->search_waiting?"WAITING":paused?"PAUSED":"PLAYING",timeline,PLAYLIST_SECONDS),40,1176,11,paused?gold:mint);
    if(phase==LAB_PHASE_TREE)text(mono,tree_explore_hint((link_note[0]?715.f:show_view?955.f:1350.f)-340),330,1176,11,muted); /* l2-camera */
    else text(mono,"DRAG orbit  SHIFT+DRAG pan  E/1-4 layer",330,1176,11,muted);
    if(link_note[0])text(mono,link_note,715,1176,11,gold);
    if(show_view)for(int part=1;part<=2;part++){ /* straight to that part of the video */
        Rectangle r=part==1?footer_test1:footer_test2;bool over=CheckCollisionPointRec(mouse,r);
        DrawRectangleRec(r,over?(Color){24,65,45,255}:(Color){11,34,23,255});DrawRectangleLinesEx(r,1,over?mint:(Color){33,66,49,255});
        const char *label=part==1?"COLOR TEST 1":"COLOR TEST 2";Vector2 size=measure(mono,label,12);
        text(mono,label,r.x+(r.width-size.x)/2,r.y+(r.height-size.y)/2,12,mint);
    }
    Rectangle toggle={1360,1168,204,27};
    DrawRectangleRec(toggle,CheckCollisionPointRec(mouse,toggle)?(Color){24,65,45,255}:(Color){11,34,23,255});
    text(mono,paused?"SPACE / RESUME":"SPACE / PAUSE",1372,1174,12,mint);
}
/* The picture of the tree, RFID and board-scan phases, in three parts, so that the talk
 * (talk_loop.inc) can draw its own header, footer and pages over a scene in place of the
 * show's. The show calls all three, in order (draw_regular).
 *   regular_begin   the scene, then the canvas pass opened with the scene in it. False:
 *                   no canvas pass (pipeline.test_no_canvas); then nothing more is drawn.
 *   regular_chrome  the show's own header, buttons and footer, and what it lays over the
 *                   scene: SCAN's layer buttons, the DETAIL panel, the tree inspector's
 *                   marks, the loading card and --calibrate's crosshair.
 *   regular_end     closes the pass. */
static bool regular_begin(double timeline,ViewOffset control,LabSnapshot *state){
    direct_frame=direct_allowed&&!tune.test_no_canvas&&lab_display_direct_ready();
    scene_in_canvas=tune.scene_in_canvas&&!tune.test_no_canvas&&!direct_frame;
    rfid_set_playback(state->playback_rate);draw_scene(timeline,control,state);pass_done(PASS_SCENE);
    if(state->phase==LAB_PHASE_RFID)state->rfid_delta_reference=rfid_delta_reference();
    if(tune.test_no_canvas)return false;
    if(direct_frame)lab_display_begin_direct(bg);
    else if(scene_in_canvas)lab_display_blend_under((Rectangle){0,SCENE_Y,CW,SH},bg); /* as the scene's own target blended over bg */
    else{BeginTextureMode(canvas);ClearBackground(bg);}
    if(!scene_in_canvas)DrawTexturePro(scene.texture,(Rectangle){0,0,CW,-SH},(Rectangle){0,SCENE_Y,CW,SH},(Vector2){0,0},0,WHITE);
    return true;
}
/* The board scan's copper layer buttons (ALL, L1 to L4) under the header's right end; the talk
 * draws them on its SCAN slides too. */
static void scan_layer_buttons(const LabSnapshot *state){
    for(int layer=0;layer<=4;layer++){
        Rectangle r=layer_rect(LAB_PHASE_SCAN,layer);bool selected=state->manual_layer<0?layer==0:state->manual_layer==layer;
        DrawRectangleRec(r,selected?(Color){24,65,45,255}:(Color){9,25,19,255});
        DrawRectangleLinesEx(r,1,selected?mint:(Color){36,73,53,255});
        text(mono,layer?TextFormat("L%d",layer):"ALL",r.x+18,r.y+7,14,selected?mint:muted);
    }
}
static void regular_chrome(double timeline,const LabSnapshot *state,Vector2 mouse,bool calibrate){
    int phase=state->phase;bool paused=state->paused;
    DrawRectangle(0,0,CW,SCENE_Y,(Color){5,18,13,255});hairline(32,CW-32,SCENE_Y-1,(Color){36,73,53,255});
    text(mono,"ECE453 / CHESS SYSTEM",36,14,15,mint);
    text(font,phase==0?tree_show_title(timeline):phase==1?rfid_title():"Board scan",35,47,27,ink);
    draw_button(tree_button,"TREE",phase==0,mouse);draw_button(rf_button,"RFID",phase==1,mouse);draw_button(scan_button,"BOARD",phase==2,mouse);draw_button(system_button,"LINKS",phase==3,mouse);
    draw_button(pause_button,paused?"RESUME":"PAUSE",paused,mouse);draw_button(reset_button,"RESET",false,mouse);
    curves_ui_draw_button(curves_mouse,ui_opacity);header_opacity=1;
    code_view_draw_button(curves_mouse,1,false); /* v3 */
    if(phase==LAB_PHASE_TREE)tree_ui_draw_button(curves_mouse,mature_portal_capture); /* idle in the frozen pictures */
    if(phase==LAB_PHASE_SCAN)scan_layer_buttons(state);
    draw_timeline(timeline,state,mouse);
    if(phase==LAB_PHASE_TREE&&!mature_portal_capture)tree_ui_draw_panel(curves_mouse); /* never in the frozen pictures */
    if(phase==LAB_PHASE_TREE&&!mature_portal_capture)inspect_draw_overlay(); /* inspect lane: tooltip, selection */
    loading_overlay(state,CW,font,mono);
    if(calibrate){DrawLine((int)mouse.x-18,(int)mouse.y,(int)mouse.x+18,(int)mouse.y,MAGENTA);DrawLine((int)mouse.x,(int)mouse.y-18,(int)mouse.x,(int)mouse.y+18,MAGENTA);text(mono,TextFormat("POINTER %.1f / %.1f",mouse.x,mouse.y),40,1090,13,MAGENTA);}
}
static void regular_end(void){
    if(direct_frame)rlDrawRenderBatchActive();
    else{if(scene_in_canvas&&tune.discard_depth)lab_display_discard_depth();EndTextureMode();}
    pass_done(PASS_CANVAS);scene_in_canvas=false;
}
static void draw_regular(double timeline,ViewOffset control,LabSnapshot *state,Vector2 mouse,bool calibrate){
    if(!regular_begin(timeline,control,state))return;
    regular_chrome(timeline,state,mouse,calibrate);
    regular_end();
}
static void canvas_image(Texture2D t,float opacity){
    DrawTexturePro(t,(Rectangle){0,0,t.width,-t.height},(Rectangle){0,0,CW,CH},(Vector2){0,0},0,Fade(WHITE,opacity));
}
/* scenes_b, pipeline.mono_in_canvas: set by the frame's mono path in main() for one draw_presentation. */
static bool mono_canvas;static Color mono_colour;
/* The SYSTEM phase's picture in the same three parts as draw_regular's.
 *   system_begin   the scene and its glow, then the canvas pass opened (in the scope's
 *                  channel colour while mono_canvas is set) with the two cross-fades in
 *                  it: from the SCAN-end picture over the first 2 s, into the opening
 *                  picture over the last 1.5 s (neither while the camera or the layer is
 *                  moved by hand). False: no canvas pass (pipeline.test_no_canvas).
 *   system_chrome  the show's fading header, its footer and the loading card.
 *   system_end     closes the pass. */
static bool system_begin(ViewOffset control,const LabSnapshot *state){
    direct_frame=false; /* this pass is always drawn into the canvas, never straight into the window */
    lab_camera_set_offset(control);
    BeginTextureMode(system_frame);ClearBackground(BLACK);
    if(!state->search_waiting&&!tune.test_no_scene)system_scene_draw(state,CW,CH,control.orbit_x,control.orbit_y,control.zoom,talk_glass.id?talk_glass:opening.texture);
    if(tune.discard_depth)lab_display_discard_depth();
    EndTextureMode();pass_done(PASS_SCENE);
    if(tune.test_no_canvas)return false;
    lab_glow_mono(mono_canvas?&mono_colour:NULL); /* pipeline.mono_in_canvas: the composite writes the channel picture */
    lab_glow_present(system_frame,canvas,.32f*(1-smooth((float)((state->phase_time-(LAB_SYSTEM_SECONDS-7))/5))));pass_done(PASS_GLOW);
    BeginTextureMode(canvas);
    if(mono_canvas)lab_mono_ui_begin(mono_colour); /* ...and the 2D drawing below goes into it in the channel colour */
    bool inspecting=Vector3Length(control.world_pan)+fabsf(control.pan_x)+fabsf(control.pan_y)+fabsf(control.orbit_x)+fabsf(control.orbit_y)+fabsf(control.zoom-1)>.00001f||state->manual_layer>=0;
    if(state->phase_time<2&&!inspecting)canvas_image(scan_end.texture,1-smooth((float)(state->phase_time/2)));
    float end_blend=inspecting?0:smooth((float)((state->phase_time-(LAB_SYSTEM_SECONDS-1.5))/1.5));
    if(end_blend>0)canvas_image(opening.texture,end_blend);
    return true;
}
static void system_chrome(double timeline,const LabSnapshot *state,Vector2 mouse){
    ui_opacity=(1-smooth((float)((state->phase_time-(LAB_SYSTEM_SECONDS-9))/4)))*smooth((float)(state->phase_time/2));
    if(state->paused)ui_opacity=1;
    if(ui_opacity>.001f){
        DrawRectangle(692,16,886,66,Fade(BLACK,.85f*ui_opacity)); /* from 692: the CURVES button too */
        draw_button(tree_button,"TREE",false,mouse);draw_button(rf_button,"RFID",false,mouse);
        draw_button(scan_button,"BOARD",false,mouse);draw_button(system_button,"LINKS",true,mouse);
        draw_button(pause_button,state->paused?"RESUME":"PAUSE",state->paused,mouse);draw_button(reset_button,"RESET",false,mouse);
        curves_ui_draw_button(curves_mouse,ui_opacity);
        code_view_draw_button(curves_mouse,ui_opacity,true); /* v3: with its own dark backing, left of the one above */
    }
    header_opacity=ui_opacity;
    ui_opacity=1;draw_timeline(timeline,state,mouse);loading_overlay(state,CW,font,mono);
}
static void system_end(void){
    if(mono_canvas)lab_mono_ui_end();
    if(tune.discard_depth&&canvas.depth.id)lab_display_discard_depth(); /* the canvas has depth for the scene route; this pass never needs it stored */
    EndTextureMode();pass_done(PASS_CANVAS);
}
static void draw_presentation(double timeline,ViewOffset control,LabSnapshot *state,Vector2 mouse,bool calibrate){
    if(state->phase!=LAB_PHASE_SYSTEM){
        draw_regular(timeline,control,state,mouse,calibrate);
        return;
    }
    if(!system_begin(control,state))return;
    system_chrome(timeline,state,mouse);
    system_end();
}
/* LAB_SLOW_FRAME_MS=N (measurement only): one log line for every frame interval
 * over N ms, naming the extra render-thread work of that frame and the one
 * before it (portal picture steps, geometry installs). */
static char frame_events[2][120];
static void frame_event(const char *what){
    size_t n=strlen(frame_events[1]);
    if(n+1<sizeof(frame_events[1]))snprintf(frame_events[1]+n,sizeof(frame_events[1])-n,"%s%s",n?",":"",what);
}
static void build_portal_frames(void){
    frame_event("portal-whole");
    ViewOffset control={.zoom=1};Vector2 pointer={-1000,-1000};
    /* debug.scene_probe (measurement only, scenes_b): the parts' wall times, the GPU drained after each. */
    bool timed=lab_quality("debug.scene_probe",0)>.5f;double mark=timed?(lab_display_finish(),GetTime()):0,part[4]={0};
    LabSnapshot first=snapshot_at(0,false,1);mature_portal_capture=true;draw_regular(0,control,&first,pointer,false);mature_portal_capture=false;
    BeginTextureMode(opening);ClearBackground(BLACK);canvas_image(canvas.texture,1);EndTextureMode();
    if(timed){lab_display_finish();part[0]=GetTime()-mark;mark+=part[0];}
    system_scene_glass_picture(opening.texture); /* scenes_b: a mipmapped copy for the small CRT glass (system.glass_mips_px) */
    if(timed){lab_display_finish();part[1]=GetTime()-mark;mark+=part[1];}
    double end_time=phase_start(LAB_PHASE_SYSTEM)-.0001;
    LabSnapshot last=snapshot_at(end_time,false,1);draw_regular(end_time,control,&last,pointer,false);
    if(timed){lab_display_finish();part[2]=GetTime()-mark;mark+=part[2];}
    BeginTextureMode(scan_end);ClearBackground(BLACK);canvas_image(canvas.texture,1);EndTextureMode();
    if(timed){lab_display_finish();part[3]=GetTime()-mark;printf("PORTAL wall %.3f: tree picture %.1f ms, glass %.1f ms, SCAN end %.1f ms, copy %.1f ms\n",GetTime(),1000*part[0],1000*part[1],1000*part[2],1000*part[3]);fflush(stdout);}
    portal_ready=true;
}
/* scenes_a, tree.portal_slices (0 = the pictures in one frame, as
 * build_portal_frames): the frozen pictures of a live turn are built one part
 * a frame. The mature tree picture's edges go into a canvas of their own,
 * this many edges and prune points a frame (every layer in drawing order, so
 * the picture is the same as drawn at once); then the rest of that picture
 * and its copy into the opening target, then the glass picture, then the
 * SCAN-end picture. The steps belong to one trace and admitted depth; a new
 * one starts them again. The SCAN phase waits for portal_ready as before. */
static RenderTexture2D portal_canvas;
static struct { int step; long from; const Node *nodes; int count,depth; unsigned turn; } portal_job={.step=-1};
static bool portal_build_step(void){
    long per=(long)lab_quality("tree.portal_slices",0);
    if(per<=0||!tune.scene_in_canvas||tune.test_no_canvas||!tree_portal_sliceable()){build_portal_frames();portal_job.step=-1;return true;}
    if(portal_job.step<0||portal_job.nodes!=trace.nodes||portal_job.count!=trace.count||portal_job.depth!=live_admitted_depth||portal_job.turn!=live_turn){
        portal_job.step=0;portal_job.from=0;portal_job.nodes=trace.nodes;portal_job.count=trace.count;portal_job.depth=live_admitted_depth;portal_job.turn=live_turn;
    }
    if(!portal_canvas.id)portal_canvas=make_target(CW,CH,true);
    bool timed=lab_quality("debug.scene_probe",0)>.5f;double mark=timed?(lab_display_finish(),GetTime()):0;int step=portal_job.step;
    {char what[24];snprintf(what,sizeof(what),"portal%d",step);frame_event(what);}
    ViewOffset control={.zoom=1};Vector2 pointer={-1000,-1000};
    if(portal_job.step==0){ /* a slice of the tree picture's edges, in the scene's rectangle of the portal canvas */
        lab_camera_set_offset(control);
        lab_display_begin_region(portal_canvas,0,SCENE_Y,CW,SH);
        if(portal_job.from==0)ClearBackground(bg);
        tree_portal_slice.on=true;tree_portal_slice.rest=false;tree_portal_slice.from=portal_job.from;tree_portal_slice.to=portal_job.from+per;
        tree_scene_recorded(0,0,CW,SH,control,true);
        long total=tree_portal_slice.at;tree_portal_slice.on=false;
        lab_display_end_region(portal_canvas);EndTextureMode();
        portal_job.from+=per;if(portal_job.from>=total)portal_job.step=1;
    }else if(portal_job.step==1){ /* the rest of the picture, as draw_regular draws it, then the opening target */
        RenderTexture2D saved=canvas;canvas=portal_canvas;
        tree_portal_slice.on=true;tree_portal_slice.rest=true;tree_portal_slice.from=LONG_MAX;tree_portal_slice.to=LONG_MAX;
        portal_continue=true;mature_portal_capture=true;
        LabSnapshot first=snapshot_at(0,false,1);draw_regular(0,control,&first,pointer,false);
        mature_portal_capture=false;portal_continue=false;tree_portal_slice.on=false;canvas=saved;
        BeginTextureMode(opening);ClearBackground(BLACK);canvas_image(portal_canvas.texture,1);EndTextureMode();
        portal_job.step=2;
    }else if(portal_job.step==2){
        system_scene_glass_picture(opening.texture);portal_job.step=3;
    }else{
        double end_time=phase_start(LAB_PHASE_SYSTEM)-.0001;
        LabSnapshot last=snapshot_at(end_time,false,1);draw_regular(end_time,control,&last,pointer,false);
        BeginTextureMode(scan_end);ClearBackground(BLACK);canvas_image(canvas.texture,1);EndTextureMode();
        portal_job.step=-1;portal_ready=true;
        /* LAB_PORTAL_VERIFY=prefix (measurement only): each turn's sliced pictures, then the
         * one-frame build's of the same moment, saved as prefix_N_{sliced,whole}_{opening,scan_end}.png. */
        const char *verify=getenv("LAB_PORTAL_VERIFY");
        if(verify&&*verify){
            static int built;char path[1024];
            for(int whole=0;whole<2;whole++){
                if(whole)build_portal_frames();
                snprintf(path,sizeof(path),"%s_%d_%s_opening.png",verify,built,whole?"whole":"sliced");save_canvas(opening,path);
                snprintf(path,sizeof(path),"%s_%d_%s_scan_end.png",verify,built,whole?"whole":"sliced");save_canvas(scan_end,path);
            }
            printf("Portal verify %d saved\n",built++);fflush(stdout);
        }
    }
    if(timed){lab_display_finish();printf("PORTAL step %d: %.1f ms\n",step,1000*(GetTime()-mark));fflush(stdout);}
    return portal_ready;
}
/* The same picture in a target with or without a depth buffer. */
static void retarget(RenderTexture2D *target,bool depth,bool keep){
    RenderTexture2D next=make_target(target->texture.width,target->texture.height,depth);
    if(keep){BeginTextureMode(next);ClearBackground(BLACK);rlDisableColorBlend();canvas_image(target->texture,1);rlDrawRenderBatchActive();rlEnableColorBlend();EndTextureMode();}
    UnloadRenderTexture(*target);*target=next;
}
static void tune_refresh(void){
    if(tune.generation==lab_quality_generation())return;
    tune.generation=lab_quality_generation();
    bool depthless=lab_quality("pipeline.depthless_targets",0)>.5f;
    tune.discard_depth=lab_quality("pipeline.discard_depth",0)>.5f;
    tune.vga_cache=lab_quality("pipeline.vga_stats_cache",0)>.5f;
    tune.direct_window=lab_quality("pipeline.direct_window",0)>.5f;
    tune.scene_in_canvas=lab_quality("pipeline.scene_in_canvas",0)>.5f;
    tune.max_step=fmax(.05,lab_quality("pipeline.max_step_ms",50)/1000.0);
    tune.test_no_scene=lab_quality("pipeline.test_no_scene",0)>.5f;
    tune.test_no_canvas=lab_quality("pipeline.test_no_canvas",0)>.5f;
    bool timing=lab_quality("pipeline.pass_timing",0)>.5f;
    if(timing&&!tune.pass_timing)pass_mark=GetTime();
    tune.pass_timing=timing;
    lab_display_set_present_options((tune.discard_depth?LAB_PRESENT_COLOR_CLEAR:0)|(tune.pass_timing?LAB_PRESENT_TIMED:0)|
        (lab_quality("pipeline.test_no_blit",0)>.5f?LAB_PRESENT_TEST_NO_BLIT:0)|(lab_quality("pipeline.test_no_swap",0)>.5f?LAB_PRESENT_TEST_NO_SWAP:0));
    if(canvas.id&&depthless!=tune.depthless){ /* only the 2D targets: the scenes need their depth buffers */
        retarget(&color_frame,!depthless,false);retarget(&opening,!depthless,true);retarget(&scan_end,!depthless,true);
    }
    /* The canvas needs a depth buffer when the scene is drawn into it. */
    if(canvas.id&&(canvas.depth.id!=0)!=(!depthless||tune.scene_in_canvas))retarget(&canvas,!depthless||tune.scene_in_canvas,false);
    tune.depthless=depthless;
}
/* A frame may advance the show by at most 50 ms, so that a stall slows the
 * show instead of skipping part of it. With pipeline.max_step_ms above 50 a
 * phase that is steadily slow keeps real time instead: the limit follows 1.5
 * times the recent frame interval, up to that setting. One long frame among
 * short ones is still held to 50 ms. Runs bounded by --seconds or --frames are
 * measurements and keep the fixed 50 ms, so that a benchmark started at a
 * given second always covers the same part of the show. */
static bool fixed_step;
static double step_limit(double interval){
    static double recent;
    double limit=fixed_step?.05:fmax(.05,fmin(1.5*recent,tune.max_step));
    recent+=(fmin(interval,1)-recent)*.1;
    return limit;
}
/* Live geometry reaches the GPU a part at a time (TreeUpload), never in one
 * frame: a deeper depth of this turn, and the next turn's startup depth, which
 * is searched, imported and laid out in the background before the cut into it
 * (live_view_prefetch) so that the new tree moves from its first frame. */
#define LIVE_UPLOAD_BYTES (2u<<20) /* a frame's share: 0.5-1.5 ms on the Pi 5 (4 MB took 1.0-2.9 ms) */
static struct { TreeUpload upload; Trace trace; unsigned turn; int depth; } live_stage;
static struct { TreeUpload upload; Trace trace; LabLiveState state; unsigned turn; int depth; bool uploaded; } live_next;
static double live_prefetch_lead=6; /* seconds before the cut the next turn is requested (show_prefetch_seconds) */
static volatile int live_building; /* the loader thread is laying out a trace (LAB_SLOW_FRAME_MS) */
static void *live_build(const Trace *t){live_building=1;void *b=tree_build(t,true);live_building=0;return b;}
static void live_build_release(void *built){tree_build_free(built);}
static void live_stage_drop(void){tree_upload_discard(&live_stage.upload);free(live_stage.trace.nodes);memset(&live_stage,0,sizeof(live_stage));}
static void live_next_drop(void){tree_upload_discard(&live_next.upload);free(live_next.trace.nodes);memset(&live_next,0,sizeof(live_next));}
/* Once a frame: take the prepared next turn when the loader has it and send
 * a part of it to the GPU. */
static void live_next_poll(void){
    if(!live_enabled)return;
    if(!live_next.trace.nodes){
        void *built=NULL;
        if(!live_view_take_prefetch(&live_next.trace,&built,&live_next.state,&live_next.turn,&live_next.depth))return;
        live_next.upload=(TreeUpload){.build=built};
        printf("Next turn %u ready in the background: depth %d / %d recorded nodes / %.1f MB to upload%s\n",live_next.turn+1,live_next.depth,live_next.trace.count,
            tree_upload_total(&live_next.upload)/1048576.0,built?"":" (not laid out)");fflush(stdout);
    }
    if(live_next.upload.build&&!live_next.uploaded)live_next.uploaded=tree_upload_step(&live_next.upload,LIVE_UPLOAD_BYTES);
}
static bool live_search_finished(const LabLiveState *s){
    return s&&(s->search_finished||s->phase==LAB_LIVE_OPPONENT||s->phase==LAB_LIVE_READY||s->phase==LAB_LIVE_TERMINAL);
}
static int live_required_seed(const LabLiveState *s){
    int required=live_seed_depth;
    if(s&&s->maximum_depth&&required>(int)s->maximum_depth)required=s->maximum_depth;
    if(live_search_finished(s)&&s->completed_depth&&required>(int)s->completed_depth)required=s->completed_depth;
    return required;
}
static void live_request_finish(unsigned depth){
    if(!live_enabled||live_finish_requested)return;
    if(live_view_finish_turn(live_turn,depth)){
        live_finish_requested=true;
        printf("Live commit request: turn %u / %s %u\n",live_turn+1,depth?"completed depth":"latest completed depth",depth);fflush(stdout);
    }
}
static void live_refresh(double *timeline){
    if(!live_enabled)return;
    double old_duration=TREE_SECONDS;
    bool after_tree=*timeline>=old_duration;
    live_view_poll();const LabLiveState *current=live_view_state();
    bool current_turn=current&&current->magic==LAB_LIVE_MAGIC&&current->turn==live_turn;
    if(current_turn)search_context_update_live(current);
    Trace next={0};unsigned turn=0;int depth=0;void *built=NULL;
    if(live_view_take_built(&next,&built,&turn,&depth)){
        /* A newer depth replaces one that is still on its way to the GPU. */
        if(turn==live_turn){live_stage_drop();live_stage.upload=(TreeUpload){.build=built};live_stage.trace=next;live_stage.turn=turn;live_stage.depth=depth;}
        else{free(next.nodes);tree_build_free(built);}
    }
    /* Laid out on the loader thread; here only a few megabytes a frame are
     * uploaded, and the finished geometry replaces the drawn one between frames.
     * Without a build (it failed) the trace is laid out here, as it always was. */
    if(live_stage.trace.nodes&&(!live_stage.upload.build||tree_upload_step(&live_stage.upload,LIVE_UPLOAD_BYTES))){
        bool need_seed=!have_trace||live_loaded_depth<live_required_seed(current_turn?current:NULL);
        if(live_stage.turn==live_turn&&(!live_finish_requested||need_seed||live_stage.depth<=live_admitted_depth)){
            free(trace.nodes);trace=live_stage.trace;live_stage.trace=(Trace){0};
            {char what[24];snprintf(what,sizeof(what),"install-d%d",live_stage.depth);frame_event(what);}
            if(live_stage.upload.build)tree_upload_install(&live_stage.upload);else tree_free();
            tree_configure(true,TREE_SECONDS);
            have_trace=tree_uploaded||tree_upload();live_loaded_depth=have_trace?live_stage.depth:0;portal_ready=false;
            printf("Live tree: turn %u / depth %d / %d recorded nodes\n",live_stage.turn+1,live_stage.depth,trace.count);fflush(stdout);
        }
        live_stage_drop();
    }
    int admitted=live_admitted_depth;
    if(!live_finish_requested){
        admitted=live_required_seed(current_turn?current:NULL);
        if(live_loaded_depth>admitted)admitted=live_loaded_depth;
    }else if(current_turn&&live_search_finished(current)&&
             live_loaded_depth>=live_required_seed(current)&&live_loaded_depth<admitted)admitted=live_loaded_depth;
    /* Leaving the tree freezes its replay, even if a latest-result commit
     * selected a deeper completed move than the geometry already on screen.
     * Those are distinct facts: the played result and the exhibited trace. */
    if(admitted!=live_admitted_depth)portal_ready=false;
    live_admitted_depth=admitted;tree_set_replay_limit(admitted);
    tree_seconds=tree_show_total();tree_configure(true,TREE_SECONDS);
    /* Adding a ready depth or learning the committed result cannot move a
     * paused RFID/system inspection to another phase or another local time. */
    if(after_tree)*timeline+=TREE_SECONDS-old_duration;
    else if(*timeline>=TREE_SECONDS)*timeline=fmax(0,TREE_SECONDS-.0001);
    if(have_trace&&!portal_ready&&current_turn&&
       (current->phase==LAB_LIVE_READY||current->phase==LAB_LIVE_TERMINAL)&&live_loaded_depth>=live_required_seed(current)){
        bool waiting=live_waiting;live_waiting=false;portal_build_step();live_waiting=waiting;
    }
}
static bool live_needs_data(double time){
    if(!live_enabled)return false;
    live_failed=false;
    const char *error=live_view_error();const LabLiveState*s=live_view_state();
    if(error&&*error){live_failed=true;snprintf(live_wait_reason,sizeof(live_wait_reason),"%.159s",error);return true;}
    if(!s||s->magic!=LAB_LIVE_MAGIC||s->turn!=live_turn){snprintf(live_wait_reason,sizeof(live_wait_reason),"Starting turn %u / White to move",live_turn+1);return true;}
    if(s->phase==LAB_LIVE_ERROR){live_failed=true;snprintf(live_wait_reason,sizeof(live_wait_reason),"%.159s",s->error);return true;}
    int seed=live_required_seed(s);
    if(!have_trace||live_loaded_depth<seed){
        snprintf(live_wait_reason,sizeof(live_wait_reason),s->completed_depth>=(unsigned)seed?"Preparing depth %d replay":"Starting search / depth %d",seed);return true;
    }
    /* There is no deeper-iteration gate. The current admitted horizon ends
     * the search unless another completed trace was ready in time. */
    /* The field demonstration does not use the resulting game position, so
     * it can play while the brief commit / Stockfish reply runs behind it. */
    if(time>=TREE_SECONDS+RFID_SECONDS){
        if(s->phase!=LAB_LIVE_READY&&s->phase!=LAB_LIVE_TERMINAL){
            snprintf(live_wait_reason,sizeof(live_wait_reason),"%s",s->phase==LAB_LIVE_OPPONENT?"Stockfish 2000 reply":"Committing completed move");return true;
        }
        if(!portal_ready){snprintf(live_wait_reason,sizeof(live_wait_reason),"Preparing turn %u replay",live_turn+1);return true;}
    }
    live_wait_reason[0]=0;return false;
}
static void live_next_turn_timed(const char*stockfish,int depth,int milliseconds);
/* The cut's own cost goes to the log: it is paid inside one frame. */
static void live_next_turn(const char*stockfish,int depth,int milliseconds){
    double started=GetTime();live_next_turn_timed(stockfish,depth,milliseconds);
    printf("Cut: next turn installed in %.2f ms\n",(GetTime()-started)*1000);fflush(stdout);
}
static void live_next_turn_timed(const char*stockfish,int depth,int milliseconds){
    const LabLiveState*state=live_view_state();LabLiveState placeholder={0};
    if(state)placeholder=*state;
    bool new_game=placeholder.phase==LAB_LIVE_TERMINAL;
    live_stage_drop(); /* a deeper depth of the turn that ends */
    bool prepared=false;
    if(new_game){live_next_drop();live_view_close();live_view_start(stockfish,depth,milliseconds);live_turn=0;search_context_begin_live();}
    else{
        live_turn++;
        /* The next turn was searched, laid out and uploaded before this cut:
         * it replaces the old tree now and the new one plays from this frame. */
        prepared=live_next.trace.nodes&&live_next.turn==live_turn;
        /* Normally complete well before the cut; whatever is left goes now. */
        if(prepared&&live_next.upload.build&&!live_next.uploaded)live_next.uploaded=tree_upload_step(&live_next.upload,SIZE_MAX);
        if(prepared)placeholder=live_next.state;
        else{
            placeholder.turn=live_turn;placeholder.phase=LAB_LIVE_STARTING;placeholder.completed_depth=placeholder.working_depth=placeholder.committed_depth=placeholder.search_finished=0;
            memcpy(placeholder.root_board,placeholder.final_board,64);memcpy(placeholder.after_our_board,placeholder.final_board,64);
            memset(placeholder.iteration,0,sizeof(placeholder.iteration));placeholder.own_from=placeholder.own_to=placeholder.reply_from=placeholder.reply_to=-1;
            placeholder.own_san[0]=placeholder.reply_san[0]=0;
        }
        search_context_update_live(&placeholder);
        live_view_request_turn(live_turn);
    }
    if(prepared){
        free(trace.nodes);trace=live_next.trace;live_next.trace=(Trace){0};
        if(live_next.upload.build&&live_next.uploaded)tree_upload_install(&live_next.upload);else tree_free();
        have_trace=tree_uploaded||tree_upload();live_loaded_depth=have_trace?live_next.depth:0;portal_ready=false;
        printf("Live tree: turn %u / depth %d / %d recorded nodes (prepared before the cut)\n",live_turn+1,live_loaded_depth,trace.count);fflush(stdout);
    }else{tree_free();free(trace.nodes);memset(&trace,0,sizeof(trace));have_trace=false;portal_ready=false;live_loaded_depth=0;}
    live_next_drop();
    live_finish_requested=false;live_admitted_depth=live_seed_depth;
    tree_set_replay_limit(live_admitted_depth);tree_seconds=tree_show_total();tree_configure(true,TREE_SECONDS);live_waiting=!have_trace;
    snprintf(live_wait_reason,sizeof(live_wait_reason),"Starting turn %u / White to move",live_turn+1);
}
/* The next turn's search starts this long before the cut into it. Only from a
 * finished turn (READY); a finished game starts a new game at the cut. */
static void live_prefetch_due(double seconds_to_cut){
    if(!live_enabled||live_waiting||seconds_to_cut>live_prefetch_lead)return;
    const LabLiveState *s=live_view_state();
    if(!s||s->magic!=LAB_LIVE_MAGIC||s->turn!=live_turn||s->phase!=LAB_LIVE_READY)return;
    static unsigned asked=UINT32_MAX;
    if(live_view_prefetch(live_turn+1)&&asked!=live_turn+1){
        asked=live_turn+1;printf("Next turn %u: search started %.1f s before the cut\n",live_turn+2,seconds_to_cut);fflush(stdout);
    }
}
/* The scope's whole-picture figures (duty, mean, peak, middle scan line) only
 * change when the picture is sampled again, so they are taken once per sample.
 * Every frame then needs just the 15 scan lines the raster cursor walks, and
 * vga_signal_sample_raster reads those identically from a 15-row copy. */
static Image raster_rows;static VgaTelemetry raster_stats;
static bool raster_gathered; /* raster_rows/raster_stats came from the GPU gather: the sampled image is only the 15 rows */
static void raster_forget(void){if(raster_rows.data)UnloadImage(raster_rows);raster_rows=(Image){0};raster_gathered=false;}
static void raster_prepare(Image source){
    raster_forget();
    if(!source.data||source.format!=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8||source.width!=VGA_H_ACTIVE||source.height!=VGA_V_ACTIVE)return;
    size_t row_bytes=(size_t)source.width*4;
    raster_rows=(Image){.data=MemAlloc((unsigned)(row_bytes*15)),.width=source.width,.height=15,.mipmaps=1,.format=source.format};
    if(!raster_rows.data){raster_rows=(Image){0};return;}
    for(int row=0;row<15;row++)memcpy((unsigned char*)raster_rows.data+row*row_bytes,(unsigned char*)source.data+(size_t)(row*80+40)*row_bytes,row_bytes);
    vga_signal_sample_image(source,&raster_stats);
}
/* The same from the pixels system_scene_scope_gather took on the GPU (system.scope_gather):
 * the statistics from the 267 x 200 grid vga_signal_sample_image reads, its scanline from
 * the middle row (the 16th row of rows), and the 15 raster rows. Same values as above. */
static void raster_prepare_gathered(Image grid,Image rows){
    raster_forget();
    if(!grid.data||!rows.data||rows.width!=VGA_H_ACTIVE||rows.height!=16)return;
    size_t row_bytes=(size_t)rows.width*4;
    raster_rows=(Image){.data=MemAlloc((unsigned)(row_bytes*15)),.width=rows.width,.height=15,.mipmaps=1,.format=rows.format};
    if(!raster_rows.data){raster_rows=(Image){0};return;}
    memcpy(raster_rows.data,rows.data,row_bytes*15);
    vga_signal_sample_image(grid,&raster_stats);
    for(int i=0;i<VGA_SCOPE_SAMPLES;i++){
        int x=(int)(((double)i+.5)*VGA_H_ACTIVE/VGA_SCOPE_SAMPLES);if(x>=VGA_H_ACTIVE)x=VGA_H_ACTIVE-1;
        Color p=((Color*)rows.data)[15*rows.width+x];raster_stats.scanline[0][i]=p.r>>2;raster_stats.scanline[1][i]=p.g>>2;raster_stats.scanline[2][i]=p.b>>2;
    }
    raster_gathered=true;
}
static void raster_sample(Image source,double system_time,VgaTelemetry *out){
    /* A gathered sample keeps its cached whole-frame figures even if pipeline.vga_stats_cache is switched
     * off before the next sample (X key, config reload): its source is only the 15 rows, and the cached
     * figures are what the full frame gives, as the uncached path would recompute them. */
    if((!tune.vga_cache&&!raster_gathered)||!raster_rows.data){vga_signal_sample_raster(source,system_time,out);return;}
    vga_signal_sample_raster(raster_rows,system_time,out);
    memcpy(out->scanline,raster_stats.scanline,sizeof(out->scanline));memcpy(out->duty,raster_stats.duty,sizeof(out->duty));
    memcpy(out->mean_volts,raster_stats.mean_volts,sizeof(out->mean_volts));memcpy(out->peak_volts,raster_stats.peak_volts,sizeof(out->peak_volts));
}
static bool show_vga_scope(const LabSnapshot*s){
    return lab_companion_view(s)==LAB_COMPANION_SCOPE;
}
/* The scope's raster inspection (SYSTEM 68-110 s): the picture is sampled once per colour
 * segment, and again whenever the navigation generation moves (a seek, a jump); every frame
 * then reads this frame's scan position from that sample. The sample is kept here, not in a
 * loop, so that the show and the talk both draw SYSTEM frames with the scope. */
typedef struct {
    VgaTelemetry telemetry;      /* this frame's scope figures; all zero while no scope is shown */
    int sampled_segment;         /* the colour segment the sample was taken in; -1: none */
    uint32_t sampled_generation; /* the navigation generation it was taken at */
    uint32_t capture_id;         /* the link's id of the sample the secondary rebuilds its scope from; 0: none */
    Image source;                /* the sampled picture (only its 15 raster rows with system.scope_gather) */
    bool fresh;                  /* sampled this frame: the secondary is sent the new sample */
    unsigned samples;            /* samples taken so far (the talk logs each one) */
} RasterView;
static RasterView raster_view={.sampled_segment=-1};
static LinkVgaCapture raster_capture; /* what the secondary is sent of the sample */
/* Once a frame, before the frame is drawn: whether the scope is shown (the return value), its
 * channel (0 red, 1 green, 2 blue; -1 all three, or no scope) and colour segment (0 to 3; -1 no
 * scope), and its figures in state->vga. A new sample draws the frame once through
 * draw(state, with), with the scope's own marks off (the scope samples what the CRT shows), and
 * reads it back. navigation: a new value forces a new sample (the show passes its navigation
 * generation; the talk the slide's entry, so a loop's wrap keeps the sample, ruling 62).
 * single: no link, so nothing is sent. */
static bool raster_update(LabSnapshot *state,uint32_t navigation,bool single,void (*draw)(LabSnapshot *state,void *with),void *with,int *channel,int *segment){
    state->vga=raster_view.telemetry;
    bool scope_active=show_vga_scope(state)&&!live_waiting;
    *channel=scope_active?vga_signal_channel(state->phase_time):-1;
    *segment=scope_active?vga_signal_segment(state->phase_time):-1;
    if(scope_active){
        if(*segment!=raster_view.sampled_segment||raster_view.sampled_generation!=navigation||!raster_view.source.data){
            if(raster_view.source.data)UnloadImage(raster_view.source);
            state->vga.inspect_active=0;draw(state,with);
            RenderTexture2D source=canvas;
            if(*channel>=0){lab_color_present(canvas,color_frame,vga_signal_color(state->phase_time));source=color_frame;}
            Image grid,rows; /* system.scope_gather (scenes_b): read back only the pixels the raster model uses */
            if(tune.vga_cache&&lab_quality("system.scope_gather",0)>.5f&&system_scene_scope_gather(source,&grid,&rows)){
                raster_prepare_gathered(grid,rows);UnloadImage(grid);UnloadImage(rows);raster_view.source=ImageCopy(raster_rows); /* the 15 rows: all link_vga_from_image reads */
            }else{raster_view.source=LoadImageFromTexture(source.texture);ImageFlipVertical(&raster_view.source);raster_prepare(raster_view.source);}
            raster_view.sampled_segment=*segment;raster_view.sampled_generation=navigation;raster_view.fresh=true;raster_view.samples++;
        }
        raster_sample(raster_view.source,state->phase_time,&raster_view.telemetry);state->vga=raster_view.telemetry;
        /* The companion scope rebuilds this telemetry from the sampled scanlines. */
        if(raster_view.fresh&&!single){link_vga_from_image(raster_view.source,*segment,&raster_view.telemetry,&raster_capture);raster_view.capture_id=link_master_vga_capture(&raster_capture);}
        raster_view.fresh=false;
    }else{raster_view.telemetry=(VgaTelemetry){0};state->vga=raster_view.telemetry;raster_view.sampled_segment=-1;raster_view.capture_id=0;if(raster_view.source.data){UnloadImage(raster_view.source);raster_view.source=(Image){0};raster_forget();}}
    return scope_active;
}
/* The sample's memory, at the end of a run; the next raster_update samples afresh. */
static void raster_close(void){
    if(raster_view.source.data)UnloadImage(raster_view.source);
    raster_forget();
    raster_view=(RasterView){.sampled_segment=-1};
}
/* The show loop's draw for raster_update: its whole frame, as draw_presentation draws it with
 * the loop's own time, camera, pointer and --calibrate. */
typedef struct { double timeline; ViewOffset control; Vector2 mouse; bool calibrate; } ShowPicture;
static void show_picture(LabSnapshot *state,void *with){
    const ShowPicture *p=with;
    draw_presentation(p->timeline,p->control,state,p->mouse,p->calibrate);
}
/* Context for tools/crt.py, once a second (extra: more key=value text). */
static void profile_note(int target_fps,bool single,double timeline,bool paused,int waiting,const char *extra){
    LinkInfo crt_info;link_master_info(&crt_info);bool crt_up=!single&&crt_info.phase==LINK_UP;
    lab_profile_note("refresh=%d size=%dx%d time=%.2f total=%.1f tree=%.1f paused=%d waiting=%d link=%s peer=%s peer_size=%dx%d peer_refresh=%.0f peer_fps=%.1f peer_frame_ms=%.1f peer_worst_ms=%.1f peer_rss_mib=%.1f peer_age_ms=%u rtt_ms=%.2f quality=%s%s",
        target_fps,CW,CH,timeline,(double)PLAYLIST_SECONDS,(double)TREE_SECONDS,(int)paused,waiting,crt_up?"up":"down",crt_up&&crt_info.peer_host[0]?crt_info.peer_host:"-",
        crt_up?crt_info.peer_w:0,crt_up?crt_info.peer_h:0,crt_up?crt_info.peer_hz:0,crt_up?crt_info.peer.fps:0,crt_up?crt_info.peer.frame_ms:0,
        crt_up?crt_info.peer.worst_ms:0,crt_up?crt_info.peer.rss_kb/1024.0:0,crt_up?crt_info.peer.state_age_ms:0u,crt_up?crt_info.rtt_ms:0,
        lab_quality_is_original()?"original":"tuned",extra);
}
/* The CURVES window (or its button while curves are active) for the final pass, which
 * shows it above the picture without the curves (lab_display_set_overlay). Where this
 * display applies no tables (a desktop window) it is simply drawn onto the frame.
 * over (the talk's cards; NULL in the old loops): drawn into the open window's picture
 * after the window, in canvas coordinates moved to its corner, so that what it draws
 * lies above the window on the CRT too. */
static void curves_overlay_prepare(bool header_visible,RenderTexture2D frame,void (*over)(void)){
    static unsigned drawn_key;static bool drawn;
    Rectangle r=curves_ui_overlay_rect(header_visible);
    if(r.width<=0||!curves_overlay.id){lab_display_set_overlay((Texture2D){0},(Rectangle){0});drawn=false;return;}
    /* The button alone (window closed, some curve active) changes only when it is hovered or
     * moved: its picture is kept between frames. Clearing and redrawing the 800x1126 target
     * every frame was one more GPU job, about 1-1.5 ms a frame on the Pi 5. */
    unsigned key=curves_ui_overlay_key(curves_mouse);
    if(!(key&&drawn&&key==drawn_key)){
        BeginTextureMode(curves_overlay);ClearBackground(BLACK);curves_ui_draw_overlay(curves_mouse);
        if(over&&curves_ui_open()){rlPushMatrix();rlTranslatef(-r.x,-r.y,0);over();rlPopMatrix();}
        EndTextureMode();
    }
    drawn=true;drawn_key=key;
    if(lab_display_output_managed()){lab_display_set_overlay(curves_overlay.texture,r);return;}
    lab_display_set_overlay((Texture2D){0},(Rectangle){0});
    if(!frame.id)return;
    BeginTextureMode(frame);
    DrawTexturePro(curves_overlay.texture,(Rectangle){0,(float)curves_overlay.texture.height-r.height,r.width,-r.height},r,(Vector2){0,0},0,WHITE); /* the top-left part of a bottom-up target */
    EndTextureMode();
}
/* The 3D adapter lights its LEDs for the board this display drives (vga_signal_set_board, acting
 * behind vga.model_follows_board): told at start and again whenever that board changes, which SWAP
 * BOARDS in the COLOR window (DECISIONS 5.5: on every slide) or make swap_vga can do at any moment.
 * The Pi 3B+ follows the board the Pi 5 names the same way (secondary_main.c, follow_peer_board). */
static void follow_own_board(void){
    static int told=-2;
    int board=lab_output_board();
    if(board==told)return;
    vga_signal_set_board(board);told=board;
}
/* One frame of a colour test from the CURVES window's COLOR TESTS page, for the show and the
 * talk: only the test, drawn into the canvas (black on the frame that ends it, test NULL), with
 * no CURVES window over it, put on the CRT. Returns the time the frame was handed to the display. */
static double colour_test_present(const LabTest *test,double elapsed){
    BeginTextureMode(canvas);if(test)lab_test_draw(test,elapsed,CW,CH);else ClearBackground(BLACK);EndTextureMode();
    lab_display_set_overlay((Texture2D){0},(Rectangle){0});
    double submitted=GetTime();lab_display_present(canvas,NULL);
    return submitted;
}
/* The interlude between loops (--show, show.h): the master's schedule and this
 * display's picture. show_wrap_after: it started at the end of a loop, so
 * when it ends the presentation cuts into the next turn's tree. */
static LabShowMaster show_master;static bool show_wrap_after;
static bool board_dial; /* board3d lane: the control board's dial was pressed this frame: Space */
static bool test_shown; /* a colour test was drawn last frame (main loop) */
#define SHOW_TRIGGER "/tmp/ece453-video-now"
static double show_first_at; /* testing (--show-at): the first interlude starts this far in */
static void show_begin(bool wrap_after){
    show_wrap_after=wrap_after;lab_show_master_begin(&show_master,link_now_us(),lab_show_view_video_seconds(show_view));
    show_master.state.base_seconds=show_first_at;show_first_at=0;
}
/* The interlude's time bar on the primary, in the place and style of the
 * presentation's footer: the whole interlude (black, title, this part of the
 * video) with a cursor. Click or drag the track to seek (on release, so a drag
 * restarts the decoders once); COLOR TEST 1 / 2 (the other part now, or this
 * one again from its start), CURVES (the colour window, while the video plays),
 * PAUSE, and BACK TO ANIMATION. Keys: Left/Right -10/+10 s, Space pause, Tab
 * next stage, Esc (or B or Backspace) back to the animation. */
static const Rectangle show_track={40,1130,CW-80,34},show_test1={736,1166,170,30},show_test2={914,1166,170,30},
    show_curves_button={1092,1166,110,30},show_pause_button={1210,1166,110,30},show_back_button={1328,1166,236,30};
static bool show_scrubbing;static double show_scrub_to;
static bool show_cut_early;  /* the interlude was ended from the bar or a key (BACK TO ANIMATION) */
static bool show_input_used; /* ...and that frame's input was the interlude's: the animation starts a frame later */
static double show_track_seconds(float x,double length){double f=(x-40)/(double)(CW-80);return (f<0?0:f>1?1:f)*length;}
static void show_clock(char *out,size_t size,double seconds){int s=(int)floor(fmax(0,seconds)+1e-6);snprintf(out,size,"%d:%02d",s/60,s%60);}
static void draw_show_bar(const LinkShow *s,double t,bool paused,bool seeking,Vector2 mouse){
    double length=lab_show_length(s);if(length<=0)return;
    double shown=show_scrubbing?show_scrub_to:t;int stage=lab_show_stage(s,shown);
    bool video=stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE;
    float x0=40,w=CW-80,cursor=x0+w*(float)fmin(1,shown/length);
    DrawRectangle(0,1126,CW,74,(Color){5,18,13,255});DrawRectangle(32,1126,CW-64,1,(Color){36,73,53,255});
    DrawRectangle((int)x0,1155,(int)w,4,(Color){33,58,43,255});DrawRectangle((int)x0,1155,(int)(cursor-x0),4,video?cyan:mint);
    float title_x=x0+w*(float)(s->black_seconds/length),video_x=x0+w*(float)((s->black_seconds+s->title_seconds)/length);
    DrawLine((int)title_x,1149,(int)title_x,1164,(Color){96,129,109,255});DrawLine((int)video_x,1149,(int)video_x,1164,(Color){96,129,109,255});
    char label[128],a[16],b[16];
    snprintf(label,sizeof(label),"TITLE / %.0fs",s->title_seconds);text(mono,label,title_x+5,1131,12,stage==LAB_SHOW_TITLE?mint:muted);
    float after=title_x+5+measure(mono,label,12).x+14;
    show_clock(a,sizeof(a),s->video_start);show_clock(b,sizeof(b),s->video_end);
    snprintf(label,sizeof(label),"VIDEO %s-%s / PART %d OF %d",a,b,s->segment,s->segments);text(mono,label,fmaxf(video_x+5,after),1131,12,video?mint:muted);
    if(link_note[0])text(mono,link_note,1180,1131,11,gold);
    if(CheckCollisionPointRec(mouse,show_track)&&!show_scrubbing){ /* where a click would go */
        double at=show_track_seconds(mouse.x,length);int hover=lab_show_stage(s,at);
        if(hover==LAB_SHOW_VIDEO||hover==LAB_SHOW_DONE)show_clock(a,sizeof(a),lab_show_video_time(s,at)-s->video_start);else snprintf(a,sizeof(a),"TITLE");
        DrawLine((int)mouse.x,1149,(int)mouse.x,1164,ink);text(mono,a,mouse.x+6,1131,12,ink);
    }
    DrawCircle((int)cursor,1157,5,cyan);
    const char *state=seeking?"SEEKING":paused?"PAUSED":"PLAYING";
    if(video){show_clock(a,sizeof(a),lab_show_video_time(s,shown)-s->video_start);show_clock(b,sizeof(b),s->video_end-s->video_start);snprintf(label,sizeof(label),"%s  VIDEO %s / %s",state,a,b);}
    else if(stage==LAB_SHOW_TITLE){show_clock(a,sizeof(a),shown-s->black_seconds);show_clock(b,sizeof(b),s->title_seconds);snprintf(label,sizeof(label),"%s  TITLE %s / %s",state,a,b);}
    else snprintf(label,sizeof(label),"%s",state);
    text(mono,label,40,1176,11,paused||seeking?gold:mint);
    text(mono,"DRAG seek  ARROWS 10 S  ESC back",330,1176,11,muted);
    draw_button(show_test1,"COLOR TEST 1",s->segment==1,mouse);draw_button(show_test2,"COLOR TEST 2",s->segment==2,mouse);
    curves_ui_draw_button(curves_mouse,1);
    draw_button(show_pause_button,paused?"RESUME":"PAUSE",paused,mouse);draw_button(show_back_button,"BACK TO ANIMATION",false,mouse);
}
/* One interlude frame: input, schedule, picture (straight into the window when
 * the display allows, else through the canvas), and the state the secondary
 * follows. Returns the stage drawn, or LAB_SHOW_NONE when it has just ended. */
static int show_frame(uint64_t now_us,const LabSnapshot *hold,bool single,double *submitted){
    LabSnapshot view={.paused=lab_show_master_paused(&show_master),.phase=hold->phase};
    unsigned commands=single?0:link_master_commands(&view);
    Vector2 mouse=lab_display_mouse();bool click=IsMouseButtonPressed(MOUSE_BUTTON_LEFT),used=false;
    double length=lab_show_length(&show_master.state),at=lab_show_master_time(&show_master,now_us);
    if(IsKeyPressed(KEY_SPACE)||code_view_space()||board_dial||(commands&LAB_CMD_PAUSE)||(click&&CheckCollisionPointRec(mouse,show_pause_button))){
        lab_show_master_pause(&show_master,!lab_show_master_paused(&show_master),now_us);used=true;
    }
    if(commands&LAB_CMD_RESUME)lab_show_master_pause(&show_master,false,now_us);
    if(IsKeyPressed(KEY_TAB)||(commands&LAB_CMD_NEXT)){lab_show_master_skip(&show_master,now_us);used=true;}
    if(IsKeyPressed(KEY_LEFT)){lab_show_master_seek(&show_master,at-10,now_us);used=true;}
    if(IsKeyPressed(KEY_RIGHT)){lab_show_master_seek(&show_master,at+10,now_us);used=true;}
    int part=click&&CheckCollisionPointRec(mouse,show_test1)?1:click&&CheckCollisionPointRec(mouse,show_test2)?2:0;
    if(part&&part==show_master.state.segment){lab_show_master_seek(&show_master,0,now_us);used=true;} /* this part again from its start */
    else if(part){ /* the other part now: a new interlude, which still cuts into the next turn if this one would have */
        printf("Show: COLOR TEST %d from the bar\n",part);fflush(stdout);
        bool wrap=show_wrap_after;lab_show_master_end(&show_master);show_master.next_segment=part;show_begin(wrap);
        if(!single)link_master_show(&show_master.state);
        length=lab_show_length(&show_master.state);at=0;used=true;
    }
    if(click&&CheckCollisionPointRec(mouse,show_track)){show_scrubbing=true;used=true;}
    if(show_scrubbing){
        show_scrub_to=show_track_seconds(mouse.x,length);
        if(!IsMouseButtonDown(MOUSE_BUTTON_LEFT)){lab_show_master_seek(&show_master,show_scrub_to,now_us);show_scrubbing=false;used=true;}
    }
    /* Backspace is the CURVES window's (it removes the selected point) while that window is open. */
    bool back=escape_pressed()||IsKeyPressed(KEY_B)||(!curves_ui_open()&&IsKeyPressed(KEY_BACKSPACE))||(click&&CheckCollisionPointRec(mouse,show_back_button));
    /* A seek while playing holds the clock until this display shows the target frame. */
    lab_show_master_buffered(&show_master,lab_show_view_ready(show_view,&show_master.state),now_us);
    double left=lab_show_length(&show_master.state)-lab_show_master_time(&show_master,now_us);
    if(show_wrap_after)live_prefetch_due(left); /* the next turn is ready when the video ends */
    bool ending=back||left<=0;
    if(ending&&!back&&!used){ /* the natural end */
        lab_show_master_end(&show_master);if(!single)link_master_show(&show_master.state);
        lab_show_view_update(show_view,&show_master.state,now_us);return LAB_SHOW_NONE;
    }
    if(!single){link_master_show(&show_master.state);link_master_publish(hold,0,-1);}
    int stage=lab_show_view_update(show_view,&show_master.state,now_us);
    const char *shot=lab_show_view_capture(show_view,&show_master.state,stage,now_us);
    bool direct=!shot&&lab_quality("show.direct_window",1)>.5f&&lab_display_direct_ready();
    if(direct)lab_display_begin_direct(BLACK);else{BeginTextureMode(canvas);ClearBackground(BLACK);}
    lab_show_view_draw(show_view,&show_master.state,stage,CW,CH);
    code_view_set_scene(stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE?"video":"title"); /* v3 */
    if(!shot&&!ending)code_view_draw(curves_mouse);
    if(!shot&&!ending)draw_show_bar(&show_master.state,lab_show_master_time(&show_master,now_us),lab_show_master_paused(&show_master),lab_show_master_seeking(&show_master),mouse);
    if(direct)rlDrawRenderBatchActive();else EndTextureMode();
    if(shot&&!save_canvas(canvas,shot))fprintf(stderr,"Show capture failed: %s\n",shot);
    *submitted=GetTime();
    curves_overlay_prepare(!shot&&!ending,direct?(RenderTexture2D){0}:canvas,NULL); /* the bar's CURVES button, or the window */
    if(direct)lab_display_present_direct(NULL);else lab_display_present(canvas,NULL);
    /* Ended by a key or the bar: that frame was the interlude's last. raylib reads input
     * only when a frame is shown, so the animation's first frame comes next and does not
     * see the same key or click again (Tab would otherwise also skip the tree). */
    if(ending){
        if(back){printf("Show: back to the animation at %.2f s of the interlude\n",lab_show_master_time(&show_master,now_us));fflush(stdout);}
        lab_show_master_end(&show_master);if(!single)link_master_show(&show_master.state);
        lab_show_view_update(show_view,&show_master.state,now_us);
        show_cut_early=back;show_input_used=true;show_scrubbing=false;return LAB_SHOW_NONE;
    }
    return stage;
}
/* Frame times around each cut into a new turn's search tree (the wrap at the
 * end of SYSTEM, or the end of an interlude video): evidence that the cut
 * plays at once. Three seconds after a cut one line goes to the log:
 *   CUT into turn N: worst frame before/after, frames over 30 ms, frames that
 *   waited for the engine, and how long the tree took to start moving.
 * LAB_CUT_DETAIL=1 also lists every frame interval from 3 s before to 3 s after. */
#define CUT_FRAMES 1024
static struct {
    double at[CUT_FRAMES];float ms[CUT_FRAMES],work[CUT_FRAMES];double time[CUT_FRAMES];
    unsigned char waiting[CUT_FRAMES],phase[CUT_FRAMES];
    unsigned count;double cut_at;unsigned turn;bool pending;
} cutlog;
static void cutlog_frame(double at,double interval,double work,bool waiting,int phase,double timeline){
    unsigned i=cutlog.count++%CUT_FRAMES;
    cutlog.at[i]=at;cutlog.ms[i]=(float)(interval*1000);cutlog.work[i]=(float)(work*1000);cutlog.waiting[i]=waiting;cutlog.phase[i]=(unsigned char)phase;cutlog.time[i]=timeline;
}
static void slowlog_frame(double interval,double work,int phase,double timeline){
    static double limit=-1;if(limit<0){const char *e=getenv("LAB_SLOW_FRAME_MS");limit=e&&*e?atof(e)/1000:0;}
    static double previous_work;
    if(limit>0&&interval>limit){
        printf("Slow frame: %.1f ms since the previous frame (its work %.1f ms; this frame's %.1f ms), phase %d at %.2f s; previous frame: %s; this frame: %s\n",
               interval*1000,previous_work*1000,work*1000,phase,timeline,frame_events[0][0]?frame_events[0]:"-",frame_events[1][0]?frame_events[1]:"-");
        fflush(stdout);
    }
    previous_work=work;
    memcpy(frame_events[0],frame_events[1],sizeof(frame_events[0]));frame_events[1][0]=0;
    if(live_building)frame_event("loader-building");
}
static void cutlog_mark(double at,unsigned turn){cutlog.cut_at=at;cutlog.turn=turn;cutlog.pending=true;}
static void cutlog_report(double now){
    if(!cutlog.pending||now<cutlog.cut_at+3)return;
    cutlog.pending=false;
    float worst_before=0,worst_after=0;int over=0,waiting=0,frames=0;double moving=-1;
    unsigned n=cutlog.count<CUT_FRAMES?cutlog.count:CUT_FRAMES;
    const char *detail=getenv("LAB_CUT_DETAIL");bool list=detail&&*detail&&*detail!='0';
    if(list)printf("CUT DETAIL turn %u (ms from the cut: interval since the previous frame / time until this frame was handed to the display, ms; w = waiting for the engine):",cutlog.turn+1);
    for(unsigned k=0;k<n;k++){
        unsigned i=(cutlog.count-n+k)%CUT_FRAMES;double d=cutlog.at[i]-cutlog.cut_at;
        if(d<-3||d>3)continue;
        frames++;
        if(d<0){if(cutlog.ms[i]>worst_before)worst_before=cutlog.ms[i];}
        else{
            if(cutlog.ms[i]>worst_after)worst_after=cutlog.ms[i];
            if(cutlog.waiting[i])waiting++;
            if(moving<0&&!cutlog.waiting[i]&&cutlog.phase[i]==LAB_PHASE_TREE&&cutlog.time[i]>0)moving=d;
        }
        if(cutlog.ms[i]>30)over++;
        if(list)printf(" %+.0f:%.1f/%.1f%s",d*1000,cutlog.ms[i],cutlog.work[i],cutlog.waiting[i]?"w":"");
    }
    if(list)printf("\n");
    printf("CUT into turn %u: %d frames within 3 s; worst frame %.1f ms before, %.1f ms after; %d over 30 ms; "
           "%d waited for the engine; tree moving %.0f ms after the cut\n",
           cutlog.turn+1,frames,worst_before,worst_after,over,waiting,moving<0?-1:moving*1000);
    fflush(stdout);
}
/* scenes_b, system.prewarm: at start, live game or recorded, SYSTEM frames drawn off-screen at the moments
 * where its parts first appear (the cross-fade, the devices from 0.25 s, each stage, the CRT and the end), so
 * that the driver's first-draw work (shader variants, first use of targets and meshes: 13 ms when the Pi and
 * DAC first appear) and the cable recordings (all at once, as for a still) happen here and not in the show.
 * Every target it touches is redrawn before it is shown or read. A live game is still waiting for its search
 * here; the frames are drawn as not waiting (as build_portal_frames does) so the scene is included.
 * main() calls it for the show and play mode; the talk in its own warm-up, once its tree is loaded. */
static void system_prewarm(void){
    static const double moments[]={.01,4,15,28,42,56,66,80,105,112,118,121.5};
    bool waiting=live_waiting;live_waiting=false;ViewOffset warm={.zoom=1};Vector2 away={-1000,-1000};
    for(int i=0;i<(int)(sizeof(moments)/sizeof(*moments));i++){
        double at=phase_start(LAB_PHASE_SYSTEM)+moments[i];LabSnapshot sys=snapshot_at(at,true,1);draw_presentation(at,warm,&sys,away,false);
    }
    /* A live game builds its portal pictures only when its first search is ready, inside the running show:
     * the SCAN-end picture's first draw and the glass picture's first mipmap chain (28 ms) are made here. */
    if(!have_trace){
        double end_time=phase_start(LAB_PHASE_SYSTEM)-.0001;LabSnapshot last=snapshot_at(end_time,true,1);draw_regular(end_time,warm,&last,away,false);
        system_scene_glass_picture(opening.texture); /* the cleared (black) opening, replaced at the first portal build */
    }
    live_waiting=waiting;
}
#include "../play/play_loop.inc" /* --play */
#include "talk_loop.inc" /* --talk */
int main(int argc,char **argv){
    const char *trace_path="visual_lab/assets/search_trace.tsv",*capture=NULL,*window_capture=NULL;
    const char *stockfish_path=NULL,*link_config_path="config/link.conf",*pointer_mode=NULL,*secondary_side=NULL;
    int search_ms=40000,search_depth=10,link_port=0,target_fps=0;double auto_restart=0,failed_since=-1;
    setvbuf(stdout,NULL,_IOLBF,0);
    /* Assets, the worker and Stockfish are addressed relative to the project root. */
    char start_directory[1024]="";if(!getcwd(start_directory,sizeof(start_directory)))start_directory[0]=0;
    if(!lab_paths_enter_project(argv[0]))return 1;
    /* --talk-list and --talk-validate: the talk's deck alone, no window, no trace, and nothing else on stdout */
    for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--talk-list"))return talk_print_list();if(!strcmp(argv[i],"--talk-validate"))return talk_validate_deck();}
    lab_quality_init(NULL);
    lab_platform_apply_cpus("LAB_RENDER_CPUS");
    double at=-1,seconds=0,speed=1;int frames=0,initial_layer=-1;bool validate=false,calibrate=false,at_given=false,start_playing=false,single=false,once=false;
    bool show_on=false,show_now=false,show_force=false,show_part_given=false;int show_part=1,show_loops=0;double show_at=0;
    bool open_detail=false;
    bool talk_fresh=false,talk_auto=false,talk_fast=false,recorded=false;const char *talk_session=NULL,*talk_slide=NULL;double talk_at=-1;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--help")){help();return 0;}
        if(!strcmp(argv[i],"--open-detail-panel")){open_detail=true;continue;}
        if(!strcmp(argv[i],"--validate")){validate=true;continue;}
        if(!strcmp(argv[i],"--calibrate")){calibrate=true;continue;}
        if(!strcmp(argv[i],"--single")){single=true;continue;}
        if(!strcmp(argv[i],"--once")){once=true;continue;}
        if(!strcmp(argv[i],"--show")){show_on=true;continue;}
        if(!strcmp(argv[i],"--show-now")){show_on=show_now=true;continue;}
        if(!strcmp(argv[i],"--show-force")){show_on=show_force=true;continue;}
        if(!strcmp(argv[i],"--recorded")){live_enabled=false;recorded=true;continue;}
        if(!strcmp(argv[i],"--play")){play_mode=live_enabled=true;continue;}
        if(!strcmp(argv[i],"--live")){live_enabled=true;continue;}
        if(!strcmp(argv[i],"--talk")){talk_mode=true;continue;}
        if(!strcmp(argv[i],"--talk-fresh")){talk_fresh=true;continue;}
        if(!strcmp(argv[i],"--talk-auto")){talk_auto=true;continue;}
        if(!strcmp(argv[i],"--talk-fast")){talk_fast=true;continue;} /* a restart comes back without the warm-up (talk_loop.inc) */
        if(i+1>=argc){fprintf(stderr,"Missing option value: %s\n",argv[i]);return 2;}
        const char *key=argv[i],*value=argv[++i];
        if(!strcmp(key,"--trace")){trace_path=value;live_enabled=false;recorded=true;}
        else if(!strcmp(key,"--stockfish"))stockfish_path=value;
        else if(!strcmp(key,"--search-ms"))search_ms=atoi(value);
        else if(!strcmp(key,"--search-depth"))search_depth=atoi(value);
        else if(!strcmp(key,"--capture"))capture=value;
        else if(!strcmp(key,"--window-capture"))window_capture=value;
        else if(!strcmp(key,"--link-config"))link_config_path=value;
        else if(!strcmp(key,"--port"))link_port=atoi(value);
        else if(!strcmp(key,"--pointer"))pointer_mode=value;
        else if(!strcmp(key,"--secondary-side"))secondary_side=value;
        else if(!strcmp(key,"--fps"))target_fps=atoi(value);
        else if(!strcmp(key,"--auto-restart"))auto_restart=atof(value);
        else if(!strcmp(key,"--layer"))initial_layer=atoi(value);
        else if(!strcmp(key,"--at")||!strcmp(key,"--start")){at=atof(value);at_given=true;start_playing=!strcmp(key,"--start");}
        else if(!strcmp(key,"--frames"))frames=atoi(value);
        else if(!strcmp(key,"--seconds"))seconds=atof(value);
        else if(!strcmp(key,"--speed"))speed=atof(value);
        else if(!strcmp(key,"--show-part")){show_part=atoi(value)==2?2:1;show_part_given=true;}
        else if(!strcmp(key,"--show-at"))show_at=atof(value);
        else if(!strcmp(key,"--show-loops"))show_loops=atoi(value);
        else if(!strcmp(key,"--talk-session"))talk_session=value;
        else if(!strcmp(key,"--talk-slide"))talk_slide=value;
        else if(!strcmp(key,"--talk-at")){talk_at=atof(value);if(!isfinite(talk_at)||talk_at<0){fprintf(stderr,"Invalid --talk-at: %s\n",value);return 2;}}
        else{fprintf(stderr,"Unknown option: %s\n",key);return 2;}
    }
    tree_ui_load(getenv("LAB_TREE_CONF")); /* config/tree.conf (or LAB_TREE_CONF): the tree's level of detail, before any tree is laid out or drawn */
    if(validate)live_enabled=false;
    if(play_mode)show_on=false;
    if(talk_mode){ /* the talk runs on its own clock and data (talk_loop.inc); its tree: the stored search, else the fixture (below) */
        if(at_given||show_on||show_part_given||show_loops>0||show_at>0||play_mode)printf("Talk: --at, --start, --show* and --play are ignored in the talk\n");
        show_on=false;play_mode=false;live_enabled=false;
    }
    /* Measurement runs (tools/bench.sh) and captures behave exactly as without --show. */
    if(show_on&&!show_now&&!show_force&&(!live_enabled||frames||seconds>0||at_given||capture||window_capture||once||validate)){
        printf("Show: interlude off for this measurement or development run\n");show_on=false;
    }
    /* Output files named on the command line are relative to where the user ran it. */
    static char capture_path[2048],window_capture_path[2048];
    if(capture&&capture[0]!='/'&&start_directory[0]){snprintf(capture_path,sizeof(capture_path),"%s/%s",start_directory,capture);capture=capture_path;}
    if(window_capture&&window_capture[0]!='/'&&start_directory[0]){snprintf(window_capture_path,sizeof(window_capture_path),"%s/%s",start_directory,window_capture);window_capture=window_capture_path;}
    live_seed_depth=search_depth<6?search_depth:6;live_admitted_depth=live_seed_depth;
    tree_set_replay_limit(live_admitted_depth);tree_configure(live_enabled,live_enabled?40:15);
    tree_seconds=tree_show_total();
    if(!isfinite(at)||!isfinite(seconds)||!isfinite(speed)||speed<=0||seconds<0||frames<0||search_ms<1||search_ms>40000||search_depth<1||search_depth>10||initial_layer< -1||initial_layer>4||(at_given&&(at<0||at>PLAYLIST_SECONDS))||target_fps<0||target_fps>240||link_port<0||link_port>65535||
       (pointer_mode&&strcmp(pointer_mode,"native")&&strcmp(pointer_mode,"shared"))||
       (secondary_side&&strcmp(secondary_side,"left")&&strcmp(secondary_side,"right")&&strcmp(secondary_side,"above")&&strcmp(secondary_side,"below"))){
        fprintf(stderr,"Invalid options; --at/--start must be 0..%.0f, --pointer native|shared, --secondary-side left|right|above|below.\n",PLAYLIST_SECONDS);return 2;
    }
    if(at_given)at=fmin(at,PLAYLIST_SECONDS-.001);
    if(live_enabled)search_context_begin_live();
    else if(talk_mode&&!validate&&talk_session_found(talk_session,recorded)){live_enabled=true;search_context_begin_live();} /* the talk reads it once its window is up */
    else if(!fixture_load(trace_path)){
        fprintf(stderr,"Could not build recorded search and board context.\n");tree_free();free(trace.nodes);return 1;
    }
    if(validate){
        bool valid=tree_validate_density()&&search_context_validate();
        printf("%s %d recorded candidates; %d actual plies.\n",valid?"Validated":"Invalid",trace.count,trace.max_ply);
        tree_free();free(trace.nodes);return valid?0:1;
    }
    if(!lab_display_open("ECE453 / Primary - search, RFID and full board",CW,CH)){tree_free();free(trace.nodes);return 1;}
    SetExitKey(KEY_NULL); /* on the CRT Esc must never quit the show (the service would restart it); in the interlude it is BACK TO ANIMATION */
    if(!target_fps){const char *fps=getenv("CRT_RENDER_FPS");target_fps=fps&&atoi(fps)>0?atoi(fps):60;}
    lab_display_place(1);lab_display_set_logical_size(CW,CH);lab_display_set_calibration(calibrate);SetTargetFPS(lab_display_paced()?0:target_fps);
    lab_input_init(LINK_ROLE_PRIMARY,CW,CH);
    lab_output_init(LINK_ROLE_PRIMARY); /* the adapter board (make swap_vga) and the output curves */
    follow_own_board(); /* the 3D adapter's LEDs follow the board fitted (vga.model_follows_board), at start and after a swap */
    if(talk_mode)atexit(live_view_close); /* the talk starts no live view: its stored search is read from disk (talk_tree_load) */
    if(live_enabled&&!talk_mode){
        atexit(live_view_close);
        live_view_set_builder(live_build,live_build_release);
        if(!play_mode){ /* play mode starts a search for each of the bot's moves instead */
            live_view_start(stockfish_path,search_depth,search_ms);live_waiting=true;
            snprintf(live_wait_reason,sizeof(live_wait_reason),"Starting game / White to move");
            printf("Live game session: %s\n",live_view_session());fflush(stdout);
        }
    }
    font=load_font(false);mono=load_font(true);
    curves_ui_init(font,mono);curves_overlay=LoadRenderTexture(CURVES_UI_MAX_W,CURVES_UI_MAX_H);SetTextureFilter(curves_overlay.texture,TEXTURE_FILTER_POINT);
    tree_ui_init(font,mono);if(open_detail)tree_ui_set_open(true);
    code_view_init(mono); /* v3: visual_lab/software/manifest.tsv; LAB_CODE_VIEW=1 opens it */
    inspect_init(trace_path,live_enabled); /* inspect lane */
    LabShowConfig show_config;lab_show_config_defaults(&show_config,true);
    if(live_enabled){lab_show_config_load(&show_config,link_config_path);live_prefetch_lead=show_config.prefetch_seconds;}
    if(show_loops>0)show_config.loops=show_loops;
    lab_show_master_init(&show_master,&show_config,show_on,!show_now&&!show_force&&!show_part_given&&show_loops<=0&&show_at<=0);show_first_at=show_at;
    if(show_part_given)show_master.next_segment=show_part;
    if(show_on)show_view=lab_show_view_create(&show_config,CW,CH,"primary");
    if(talk_mode)talk_loading_begin(talk_fresh,talk_fast); /* the talk's loading card (talk_loop.inc), through the CRT's own encoding */
    else{BeginDrawing();ClearBackground(bg);DrawText("Loading PCB geometry...",36,90,26,mint);EndDrawing();}
    if((have_trace&&!tree_upload())||!rfid_init(font,mono)||!full_board_init(font,mono)||!system_scene_init(font,mono)||!lab_glow_init(CW,CH)){
        fprintf(stderr,"Could not load scene geometry.\n");full_board_close();rfid_close();tree_free();CloseWindow();free(trace.nodes);return 1;
    }
    tune_refresh();
    canvas=make_target(CW,CH,!tune.depthless||tune.scene_in_canvas);scene=make_target(CW,SH,true);
    opening=make_target(CW,CH,!tune.depthless);scan_end=make_target(CW,CH,!tune.depthless);system_frame=make_target(CW,CH,true);color_frame=make_target(CW,CH,!tune.depthless);
    if(tune.direct_window)lab_display_direct_ready(); /* its one-time probes now, not in the first frame that may use it */
    if(live_enabled&&!talk_mode)tree_pool_warm(); /* for a live game's re-uploads; the talk uploads its tree once */
    /* LAB_PORTAL_DUMP=prefix (measurement only, scenes_a): with tree.portal_slices set the
     * start-up pictures are built step by step as a live turn builds them, and both are saved
     * as prefix_opening.png and prefix_scan_end.png, to compare with the one-frame build. */
    const char *portal_dump=getenv("LAB_PORTAL_DUMP");
    if(have_trace&&portal_dump&&*portal_dump&&lab_quality("tree.portal_slices",0)>0){int steps=0;while(!portal_build_step()&&steps<100000)steps++;printf("Portal built in %d steps\n",steps+1);}
    else if(have_trace&&!talk_mode)build_portal_frames(); /* the talk builds them once its own tree is loaded (talk_loop.inc) */
    else{BeginTextureMode(opening);ClearBackground(BLACK);EndTextureMode();BeginTextureMode(scan_end);ClearBackground(BLACK);EndTextureMode();}
    if(have_trace&&portal_dump&&*portal_dump){char path[1024];snprintf(path,sizeof(path),"%s_opening.png",portal_dump);save_canvas(opening,path);snprintf(path,sizeof(path),"%s_scan_end.png",portal_dump);save_canvas(scan_end,path);}
    if(!talk_mode&&lab_quality("system.prewarm",0)>.5f)system_prewarm(); /* the talk warms it after its tree is loaded */
    if(talk_mode)talk_loading_done(TALK_LOAD_SCENES,NULL);
    ViewOffset control={.zoom=1},return_from={.zoom=1};double timeline=at_given?at:0,return_elapsed=-1;
    int manual_layer=initial_layer;uint32_t resume_generation=0,navigation_generation=0;
    bool paused=(at_given&&!start_playing)||initial_layer>=0,captured=false,window_captured=false,dragging=false,drag_candidate=false,scrubbing=false;
    Vector2 drag_start={0};int frame=0,last_section=-1;unsigned loops=0;
    /* The secondary is its own device: start listening and carry on. It can
     * join, leave and rejoin at any time and is resynchronised each time. */
    bool link_was_up=false;
    static RfidSlice companion_slice;
    if(!single&&!rfid_slice_init())fprintf(stderr,"Companion RF section unavailable; the secondary will compute its own.\n");
    if(!single){
        LinkConfig link_config;link_config_defaults(&link_config,LINK_ROLE_PRIMARY);
        if(!link_config_load(&link_config,link_config_path))printf("Link: no %s, using defaults\n",link_config_path);
        if(link_port)link_config.port=link_port;
        if(pointer_mode)link_config.pointer_mode=!strcmp(pointer_mode,"shared")?LINK_POINTER_SHARED:LINK_POINTER_NATIVE;
        if(secondary_side)link_config.layout=!strcmp(secondary_side,"right")?LINK_LAYOUT_SECONDARY_RIGHT:!strcmp(secondary_side,"above")?LINK_LAYOUT_SECONDARY_ABOVE:
            !strcmp(secondary_side,"below")?LINK_LAYOUT_SECONDARY_BELOW:LINK_LAYOUT_SECONDARY_LEFT;
        link_config.refresh_hz=(float)target_fps;
        /* Recorded inputs the companion's own models read travel with the link. */
        const char *recordings[2][2]={{"LAB_ACQUISITION_REPLAY",NULL},{"LAB_POWER_TRACE",NULL}};
        for(int i=0;i<2;i++){
            const char *path=getenv(recordings[i][0]);size_t size=0;void *data=path&&*path?lab_read_file(path,LINK_BLOB_MAX_BYTES,&size):NULL;
            if(data){const char *name=strrchr(path,'/');link_master_blob(i==0?LINK_BLOB_ACQ_REPLAY:LINK_BLOB_POWER_TRACE,name?name+1:path,data,size);free(data);}
            else if(path&&*path)fprintf(stderr,"%s=%s could not be read for the secondary display\n",recordings[i][0],path);
        }
        if(!link_master_start(&link_config))fprintf(stderr,"Link could not start; continuing without the secondary display.\n");
    }
    if(show_now){ /* the file's length decides the parts: give the probe a moment */
        for(int i=0;i<300&&!lab_show_view_video_seconds(show_view);i++)WaitTime(.01);
        show_begin(false);
    }
    double started=GetTime(),previous=started,advanced=0,quality_note_until=0,frame_previous=started,show_trigger_checked=0;lab_profile_start("primary");pass_mark=started;
    fixed_step=frames>0||seconds>0;
    const Rectangle scrub={40,1130,CW-80,36},footer_pause={1360,1168,204,27};
    /* raylib reports every texture and vertex array it frees at INFO level; while the show runs
     * those lines went to launcher.log on the SD card from the render thread (up to ~180 a second
     * on the Pi 3B+), a write that can stall a frame. Start-up has been reported by now: from here
     * on only warnings and errors. LAB_RAYLIB_LOG=info keeps everything. */
    {const char *keep=getenv("LAB_RAYLIB_LOG");if(!keep||strcmp(keep,"info"))SetTraceLogLevel(LOG_WARNING);}
    int talk_status=0;
    if(talk_mode){
        TalkArgs talk_args={.single=single,.fresh=talk_fresh,.automatic=talk_auto,.fast=talk_fast,.recorded=recorded,.frames=frames,.target_fps=target_fps,
                            .seconds=seconds,.at=talk_at,.capture=capture,.session=talk_session,.slide=talk_slide,.trace=trace_path,
                            .link_config=link_config_path};
        talk_status=talk_loop(&talk_args);
    }
    else if(play_mode)play_loop(single);
    else while(!WindowShouldClose()&&!quit_requested){
        double frame_start=GetTime();lab_display_update();lab_input_begin_frame();
        /* board3d lane: the control board, once a frame (non-blocking); the show's paused state goes back to it */
        board_link_poll(frame_start);board_dial=board_link_take_dial_press();
        board_link_set_paused(lab_show_master_active(&show_master)?lab_show_master_paused(&show_master):paused,frame_start);
        { /* A colour test from the CURVES window's COLOR TESTS page holds both CRTs: only the
           * test is drawn, through the board's encoding with no curves (output_control.c),
           * without the window or the pointer, until Esc or a right-click here (or Esc on the
           * Pi 3B+). The presentation and any interlude wait under it; afterwards the
           * animation goes on where it was (an interlude ends, as BACK TO ANIMATION). */
            double test_elapsed=0;const LabTest *test=lab_output_test(&test_elapsed);
            if(!test&&test_shown){lab_display_hide_pointer(false);test_shown=false;previous=frame_previous=GetTime();}
            if(test){
                lab_input_block_keys(false);lab_input_block_mouse(false);
                if(!test_shown){ /* its first frame */
                    char what[96];lab_test_describe(test,0,what,sizeof(what));
                    printf("Test: %s on %s; Esc ends it\n",what,single?"this CRT":"both CRTs");fflush(stdout);
                    if(lab_show_master_active(&show_master)){
                        uint64_t now_us=link_now_us();lab_show_master_end(&show_master);if(!single)link_master_show(&show_master.state);
                        lab_show_view_update(show_view,&show_master.state,now_us);show_scrubbing=false;
                        if(show_wrap_after){ /* as BACK TO ANIMATION: the cut into the next turn (or this turn again if it is not ready) */
                            timeline=0;navigation_generation++;
                            bool prepared=live_next.trace.nodes&&live_next.turn==live_turn+1;
                            if(live_enabled&&!prepared){printf("Show: next turn not ready yet; turn %u plays again\n",live_turn+1);fflush(stdout);}
                            else if(live_enabled){live_next_turn(stockfish_path,search_depth,search_ms);cutlog_mark(frame_start,live_turn);}
                            show_wrap_after=false;
                        }
                    }
                    lab_display_hide_pointer(true);test_shown=true;
                }
                lab_output_frame(GetTime()); /* the Pi 3B+ may end it */
                bool end=IsKeyPressed(KEY_ESCAPE)||IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
                test=lab_output_test(&test_elapsed);
                LabSnapshot hold=snapshot_at(timeline,paused,speed);hold.playback_rate=0;hold.manual_layer=manual_layer;hold.live_board=*board_link_state();
                hold.navigation_generation=navigation_generation;hold.resume_generation=resume_generation;
                if(!single)link_master_publish(&hold,0,-1); /* the link carries on under the test */
                /* A frame is shown even on the one that ends it: raylib reads input only when a
                 * frame is shown, so the animation's first frame does not see the same Esc again. */
                double submitted=colour_test_present(test,test_elapsed);frame++;
                if(end&&test){lab_output_set_test(NULL);printf("Test: ended by %s\n",IsKeyPressed(KEY_ESCAPE)?"Esc":"a right-click");fflush(stdout);}
                if(lab_profile_note_due())profile_note(target_fps,single,timeline,paused,0," test=1");
                lab_profile_frame(LAB_PROFILE_TITLE,submitted-frame_start,GetTime()-frame_start);
                previous=frame_previous=GetTime(); /* the animation (and the frame logs) do not count the test's time */
                continue;
            }
        }
        { /* the CURVES tool first: on frames it has the mouse the presentation sees none
           * (a press that began in the presentation stays the presentation's), and while one
           * of its number boxes has the keyboard the presentation sees no keys */
            lab_input_block_keys(false);
            /* Esc closes the CURVES window, else the DETAIL panel, before anything else */
            escape_taken=IsKeyPressed(KEY_ESCAPE)&&(curves_ui_escape()||code_view_escape()||tree_ui_escape()||inspect_escape()); /* v3: the CODE window after CURVES */ /* inspect lane: Esc clears a selection */
            lab_input_block_mouse(false);curves_mouse=lab_display_mouse();
            curves_ui_set_button(lab_show_master_active(&show_master)?show_curves_button:header_curves_button,true);
            bool owned=curves_ui_update(curves_mouse);
            /* v3: the CODE window (over the scene and the DETAIL panel, under CURVES) */
            code_view_set_button(header_code_button,!lab_show_master_active(&show_master)&&header_opacity>.5f);
            owned=code_view_update(curves_mouse,owned)||owned;
            /* the TREE DETAIL panel (tree_ui.h): the tree phase only; left of the CURVES window, never under it */
            tree_ui_set_button(header_detail_button,!lab_show_master_active(&show_master)&&phase_at(timeline)==LAB_PHASE_TREE);
            owned=tree_ui_update(curves_mouse,owned)||owned;
            if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)||IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))curves_press_in_ui=owned;
            bool held=IsMouseButtonDown(MOUSE_BUTTON_LEFT)||IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
            /* The release of a drag that began in the presentation is the presentation's, even over a tool. */
            bool released=IsMouseButtonReleased(MOUSE_BUTTON_LEFT)||IsMouseButtonReleased(MOUSE_BUTTON_RIGHT);
            lab_input_block_mouse(owned&&(curves_press_in_ui||(!held&&!released)));
            lab_input_block_keys(curves_ui_wants_keys()||code_view_wants_keys());
        }
       double now=GetTime(),dt=fmin(now-previous,step_limit(now-previous));previous=now;
        lab_quality_poll(now);lab_output_frame(now);follow_own_board();
        /* X: the whole picture as it was before optimization, or tuned. */
        if(IsKeyPressed(KEY_X)){lab_quality_toggle_original();quality_note_until=now+3;}
        tune_refresh();pass_done(PASS_OTHER);
        if(!single){
            LinkInfo link_info;link_master_info(&link_info);bool up=link_info.phase==LINK_UP;
            if(up)link_note[0]=0;else snprintf(link_note,sizeof(link_note),"SECONDARY DISPLAY OFFLINE");
            if(up!=link_was_up){printf("Link: %s\n",link_info.text);link_was_up=up;}
        }
        /* Uploads or OS stalls slow the presentation instead of skipping a
         * visible part of the continuous half-second-per-edge camera route. */
        live_refresh(&timeline);live_next_poll();
        if(show_on&&!lab_show_master_active(&show_master)&&now-show_trigger_checked>=1){
            show_trigger_checked=now;
            if(!unlink(SHOW_TRIGGER)){printf("Show: %s found, interlude now\n",SHOW_TRIGGER);show_begin(false);}
        }
        if(lab_show_master_active(&show_master)){
            /* The presentation holds on its last frame under the interlude. */
            LabSnapshot hold={0};double submitted=GetTime();
            if(!single){
                hold=snapshot_at(timeline,paused,speed);hold.playback_rate=0;hold.manual_layer=manual_layer;hold.live_board=*board_link_state();
                hold.navigation_generation=navigation_generation;hold.resume_generation=resume_generation;
            }
            int stage=show_frame(link_now_us(),&hold,single,&submitted);
            if(stage!=LAB_SHOW_NONE){
                int shown_phase=stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE?LAB_PROFILE_VIDEO:LAB_PROFILE_TITLE;frame++;
                if(lab_profile_note_due()){char extra[400];lab_show_view_note(show_view,extra,sizeof(extra));profile_note(target_fps,single,timeline,lab_show_master_paused(&show_master),0,extra);}
                lab_profile_frame(shown_phase,submitted-frame_start,GetTime()-frame_start);
                cutlog_frame(frame_start,frame_start-frame_previous,submitted-frame_start,false,shown_phase,timeline);slowlog_frame(frame_start-frame_previous,submitted-frame_start,shown_phase,timeline);frame_previous=frame_start;cutlog_report(frame_start);
                if((frames&&frame>=frames)||(seconds>0&&GetTime()-started>=seconds))break;
                continue;
            }
            bool early=show_cut_early,input_used=show_input_used;show_cut_early=show_input_used=false;
            if(show_wrap_after){ /* the cut into the next turn's tree, prepared during the video */
                timeline=0;navigation_generation++;
                /* BACK TO ANIMATION before the next turn is ready (it is searched near the
                 * video's end): this turn plays again at once, and the game goes on at the
                 * next natural wrap instead of the tree waiting for the engine. */
                bool prepared=live_next.trace.nodes&&live_next.turn==live_turn+1;
                if(live_enabled&&early&&!prepared){printf("Show: next turn not ready yet; turn %u plays again\n",live_turn+1);fflush(stdout);}
                else if(live_enabled){live_next_turn(stockfish_path,search_depth,search_ms);cutlog_mark(frame_start,live_turn);}
            }
            if(input_used)continue; /* the interlude's last frame was shown with this frame's input */
        }else if(show_view)lab_show_view_update(show_view,&show_master.state,0); /* stops a finished part's decoder a second later */
        bool was_paused=paused;
        if(!paused&&!live_waiting){
            /* l2-show: the search ends with the flight (the segments after it present the finished search) */
            double flight_end=tree_total_duration();
            bool leaving_tree=live_enabled&&timeline<flight_end&&timeline+dt*speed>=flight_end;
            if(leaving_tree)live_request_finish((unsigned)live_admitted_depth);
            double before=timeline;timeline=show_advance(timeline,dt*speed);advanced+=timeline-before; /* board3d lane: slow in SYS_SENSOR */
            if(timeline>=PLAYLIST_SECONDS){
                loops++;
                printf("Completed %.0f-second playlist loop %u\n",PLAYLIST_SECONDS,loops);
                if(once)break;
                /* The interlude plays here: the presentation stays on the CRT it flew
                 * into and cuts into the next turn when the video ends. */
                if(lab_show_master_loop_done(&show_master)){timeline=PLAYLIST_SECONDS-1e-4;show_begin(true);}
                else{
                    timeline=fmod(timeline,PLAYLIST_SECONDS);navigation_generation++;
                    if(live_enabled){timeline=0;live_next_turn(stockfish_path,search_depth,search_ms);cutlog_mark(frame_start,live_turn);}
                }
            }
        }
        Vector2 mouse=lab_display_mouse();bool click=IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        tree_explore_script(now,&timeline,&paused,&control,&navigation_generation,have_trace&&!live_waiting); /* l2-camera: LAB_CAMERA_SCRIPT only */
        if(escape_pressed()){
            if(now<quit_asked_until){quit_requested=true;printf("Quit: Esc pressed twice; the show stops (make start runs it again)\n");fflush(stdout);}
            else quit_asked_until=now+4;
        }
        int phase=phase_at(timeline);LabSnapshot command_view={.paused=paused,.phase=phase};
        unsigned commands=single?0:link_master_commands(&command_view);
        bool resume_request=(commands&LAB_CMD_RESUME)!=0;
        if(IsKeyPressed(KEY_SPACE)||code_view_space()||board_dial||(commands&LAB_CMD_PAUSE)||(click&&(CheckCollisionPointRec(mouse,pause_button)||CheckCollisionPointRec(mouse,footer_pause))))paused=!paused;
        if(commands&LAB_CMD_INSPECT)paused=true;
        if(resume_request)paused=false;
        bool jump=false,seek=false;
        if(IsKeyPressed(KEY_TAB)||(commands&LAB_CMD_NEXT)){timeline=phase_start((phase+1)%4);jump=true;}
        if(click&&CheckCollisionPointRec(mouse,tree_button)){timeline=0;jump=true;}
        if(click&&CheckCollisionPointRec(mouse,rf_button)){timeline=TREE_SECONDS;jump=true;}
        if(click&&CheckCollisionPointRec(mouse,scan_button)){timeline=TREE_SECONDS+RFID_SECONDS;jump=true;}
        if(click&&CheckCollisionPointRec(mouse,system_button)){timeline=phase_start(LAB_PHASE_SYSTEM);jump=true;}
        if(IsKeyPressed(KEY_R)||(commands&LAB_CMD_RESET)||(click&&CheckCollisionPointRec(mouse,reset_button))){timeline=0;jump=true;resume_generation++;}
        if(jump){control=(ViewOffset){.zoom=1};manual_layer=-1;return_elapsed=-1;system_scene_set_focus(-1,0);seek=true;drag_candidate=dragging=false;inspect_clear();}
        if(IsKeyPressed(KEY_RIGHT)||(commands&LAB_CMD_FORWARD)){timeline+=1;paused=true;seek=true;}
        if(IsKeyPressed(KEY_LEFT)||(commands&LAB_CMD_BACK)){timeline-=1;paused=true;seek=true;}
        if(click&&CheckCollisionPointRec(mouse,scrub)){scrubbing=true;paused=true;}
        for(int part=1;show_view&&part<=2;part++)if(click&&CheckCollisionPointRec(mouse,part==1?footer_test1:footer_test2)){
            printf("Show: COLOR TEST %d from the footer\n",part);fflush(stdout);
            show_master.next_segment=part;show_begin(false); /* the interlude from the next frame */
        }
        if(scrubbing&&IsMouseButtonDown(MOUSE_BUTTON_LEFT)){double target=sat((mouse.x-40)/(CW-80))*(PLAYLIST_SECONDS-.001);seek|=target!=timeline;timeline=target;}
        if(seek)navigation_generation++;
        timeline=wrap_time(timeline);phase=phase_at(timeline);
        if(last_section>=0&&phase!=last_section){
            control=(ViewOffset){.zoom=1};manual_layer=-1;return_elapsed=-1;
            system_scene_set_focus(-1,0);
        }
        /* The free camera's offset is in the warped units of the view it was made in: each segment of the
         * tree phase (the flight, FINAL, FLY-BY, REPLAY: their own cameras and warps, tree_show.inc) starts
         * from its own camera, also when Left/Right or the scrubber step across a boundary. */
        {static int last_segment=-1;int segment=phase==LAB_PHASE_TREE&&have_trace?tree_show_at(timeline).segment:-1;
         if(segment!=last_segment){if(last_segment>=0&&segment>=0){control=(ViewOffset){.zoom=1};return_elapsed=-1;}last_segment=segment;}}
        bool layer_hit=false;
        if(phase!=LAB_PHASE_TREE){
            int chosen=-1;
            if(IsKeyPressed(KEY_E)||IsKeyPressed(KEY_ZERO))chosen=0;
            for(int i=0;i<5;i++){
                if(i&&IsKeyPressed(KEY_ONE+i-1))chosen=i;
                if(click&&CheckCollisionPointRec(mouse,layer_rect(phase,i))){chosen=i;layer_hit=true;}
            }
            if(chosen>=0){manual_layer=chosen;paused=true;}
        }
        Vector2 scene_mouse={mouse.x,mouse.y-(phase==LAB_PHASE_SYSTEM?0:SCENE_Y)};
        if(phase==LAB_PHASE_RFID)rfid_interact(scene_mouse,click);
        bool in_scene=scene_mouse.x>=0&&scene_mouse.x<CW&&mouse.y<1126&&scene_mouse.y>=0;
        bool orbit_area=in_scene&&!layer_hit&&scene_mouse.y>(phase==LAB_PHASE_SYSTEM?185:phase==LAB_PHASE_SCAN?55:0)&&(phase!=LAB_PHASE_RFID||(scene_mouse.x<1080&&scene_mouse.y>100&&scene_mouse.y<944));
        if(orbit_area&&!scrubbing){
            if(click){drag_candidate=true;drag_start=mouse;}
            if(drag_candidate&&IsMouseButtonDown(MOUSE_BUTTON_LEFT)&&Vector2Distance(mouse,drag_start)>5){dragging=true;paused=true;}
            if(dragging&&IsMouseButtonDown(MOUSE_BUTTON_LEFT)){
                Vector2 d=lab_display_delta();bool shift=IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT);
                if(shift){float span=phase==LAB_PHASE_SYSTEM?CH:phase==LAB_PHASE_RFID?860:phase==LAB_PHASE_SCAN?SH-210:SH;lab_camera_pan(&control,-d.x/span,d.y/span);}
                else{control.orbit_x+=d.x*.0025f;control.orbit_y=Clamp(control.orbit_y+d.y*.0025f,-1.2f,1.2f);}
            }
            float wheel=phase==LAB_PHASE_TREE?0:GetMouseWheelMove();if(wheel){control.zoom=Clamp(control.zoom*powf(.90f,wheel),.15f,4);paused=true;}
        }
        /* l2-camera: the tree's wheel (toward the pointer, no fixed limit) and keys (tree_explore.inc) */
        if(phase==LAB_PHASE_TREE&&have_trace&&tree_explore_input(timeline,dt,&control,scene_mouse,orbit_area&&!scrubbing,paused))paused=true;
        if(IsMouseButtonReleased(MOUSE_BUTTON_LEFT)){
            bool shift=IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT);
            if(drag_candidate&&!dragging&&orbit_area&&!shift&&(phase==LAB_PHASE_SYSTEM||phase==LAB_PHASE_SCAN)){
                LabSnapshot pick=snapshot_at(timeline,paused,speed);pick.manual_layer=manual_layer;
                int selected=-1;
                if(phase==LAB_PHASE_SYSTEM)selected=system_scene_pick(&pick,CW,CH,control.orbit_x,control.orbit_y,control.zoom,mouse);
                else{int module=full_board_pick(&pick,CW,SH,control.orbit_x,control.orbit_y,control.zoom,scene_mouse);if(module>=0)selected=SYS_COUNT+module;}
                if(lab_select_board_at(selected,TREE_SECONDS,&timeline,&paused,&navigation_generation)){
                    control=(ViewOffset){.zoom=1};manual_layer=-1;return_elapsed=-1;system_scene_set_focus(-1,0);phase=phase_at(timeline);
                }
            }
            /* inspect lane: a click (no drag) on the tree selects the node or line under the pointer and pauses */
            if(drag_candidate&&!dragging&&orbit_area&&!shift&&phase==LAB_PHASE_TREE&&inspect_click())paused=true;
            dragging=false;drag_candidate=false;scrubbing=false;
        }
        if((was_paused&&!paused)||resume_request){return_from=control;return_elapsed=0;manual_layer=-1;resume_generation++;inspect_clear();} /* inspect lane: resuming clears the selection */
        else if(!paused&&return_elapsed>=0){return_elapsed+=dt;control=phase==LAB_PHASE_TREE?tree_explore_return(return_from,return_elapsed,3):lab_camera_return(return_from,return_elapsed);if(return_elapsed>=3)return_elapsed=-1;}
        if(paused)return_elapsed=-1;
        if(live_enabled&&timeline>=tree_total_duration())live_request_finish(0); /* l2-show: past the flight, not past the tree phase */
        live_waiting=live_needs_data(timeline);
        /* Not when this loop ends in an interlude (or one has just begun): then the
         * next turn is prepared near the end of the video instead. */
        if(!once&&phase==LAB_PHASE_SYSTEM&&!lab_show_master_due(&show_master)&&!lab_show_master_active(&show_master))
            live_prefetch_due((PLAYLIST_SECONDS-timeline)/speed); /* wall seconds */
        /* Unattended operation: a worker or Stockfish failure otherwise leaves the
         * error banner up forever. After the grace period, begin a fresh game. */
        if(live_enabled&&live_failed&&auto_restart>0){
            if(failed_since<0)failed_since=now;
            else if(now-failed_since>=auto_restart){
                printf("Live game error persisted %.0f s (%s); starting a new game.\n",auto_restart,live_wait_reason);fflush(stdout);
                live_stage_drop();live_next_drop();
                live_view_close();live_view_start(stockfish_path,search_depth,search_ms);live_turn=0;search_context_begin_live();
                tree_free();free(trace.nodes);memset(&trace,0,sizeof(trace));have_trace=false;portal_ready=false;live_loaded_depth=0;
                live_finish_requested=false;live_admitted_depth=live_seed_depth;
                tree_set_replay_limit(live_admitted_depth);tree_seconds=tree_show_total();tree_configure(true,TREE_SECONDS);
                timeline=0;navigation_generation++;live_waiting=true;live_failed=false;failed_since=-1;
                snprintf(live_wait_reason,sizeof(live_wait_reason),"Restarting game / White to move");
            }
        }else failed_since=-1;
        if(phase!=last_section){printf("Phase: %s / %.0f seconds / show %.2fs\n",phase_name(phase),phase_duration(phase),timeline);fflush(stdout);last_section=phase;}
        inspect_update(phase,mouse,in_scene&&!dragging&&!scrubbing,&paused); /* inspect lane: this frame's pointer, the script */
        LabSnapshot state=snapshot_at(timeline,paused,speed);state.live_board=*board_link_state(); /* board3d lane */
        state.manual_layer=manual_layer;state.inspected_board=-1;state.navigation_generation=navigation_generation;state.resume_generation=resume_generation;
        /* the scope's raster sample, drawn (when due) with this frame's own values */
        ShowPicture picture={timeline,control,mouse,calibrate};int channel,segment;
        bool scope_active=raster_update(&state,navigation_generation,single,show_picture,&picture,&channel,&segment);
        /* Straight into the window when nothing wants this frame's canvas as a texture. */
        direct_allowed=tune.direct_window&&!capture&&!calibrate&&!tune.test_no_canvas&&!scope_active&&!state.search_waiting&&!getenv("LAB_CAPTURE_DIR")&&!tree_explore_capture_due();
        /* scenes_b, pipeline.mono_in_canvas (original 0): the raster inspection's channel picture is made by
         * draw_presentation's canvas pass itself, not by lab_color_present's full-screen pass; the LED overlay
         * and the cursor then go into the canvas. (The scope's sample above keeps the original path.) */
        mono_canvas=channel>=0&&!tune.test_no_canvas&&lab_quality("pipeline.mono_in_canvas",0)>.5f&&lab_glow_can_mono();
        if(mono_canvas)mono_colour=vga_signal_color(state.phase_time);
        pass_phase=phase;draw_presentation(timeline,control,&state,mouse,calibrate);direct_allowed=false;
        RenderTexture2D displayed=canvas;
        if(channel>=0&&!mono_canvas){lab_color_present(canvas,color_frame,vga_signal_color(state.phase_time));displayed=color_frame;pass_done(PASS_MONO);}
        mono_canvas=false;
        if(tune.test_no_canvas)displayed=phase==LAB_PHASE_SYSTEM?system_frame:scene;
        if(scope_active){BeginTextureMode(displayed);system_scene_led_overlay(&state,CW,CH,control.orbit_x,control.orbit_y,control.zoom);vga_signal_draw_cursor(&raster_view.telemetry,channel,mono);EndTextureMode();}
        /* v3: the CODE window over the presentation (and in its captures) */
        code_view_set_scene(code_scene(timeline));
        if(code_view_is_open()){if(!direct_frame)BeginTextureMode(displayed);code_view_draw(curves_mouse);if(!direct_frame)EndTextureMode();}
        capture_series(displayed,&state,false);
        if(tree_explore_after_frame(displayed))quit_requested=true; /* l2-camera: LAB_CAMERA_SCRIPT's captures and end */
        inspect_frame_end(&state,displayed); /* inspect lane: the selection travels to the second display */
        if(!single)link_master_publish(&state,scope_active?raster_view.capture_id:0,segment);
        /* The companion's field section is the costly part of its RFID view;
         * compute it here and ship the samples so the Pi 3B+ only draws them. */
        if(!single&&link_was_up&&state.phase==LAB_PHASE_RFID&&!live_waiting&&rfid_slice_ready()){
            rfid_slice_compute((float)state.phase_time,state.playback_rate,&companion_slice);
            link_master_rfid_slice(&companion_slice);
        }
        if(now<quality_note_until){ /* drawn last, after everything that samples or records the picture */
            const char *note=lab_quality_is_original()?"X / ORIGINAL PICTURE (before optimization)":"X / TUNED PICTURE";
            if(!direct_frame)BeginTextureMode(displayed);
            DrawRectangle(30,1070,(int)measure(mono,note,15).x+28,38,(Color){3,14,9,240});DrawRectangleLinesEx((Rectangle){30,1070,measure(mono,note,15).x+28,38},1,gold);
            text(mono,note,44,1079,15,gold);if(!direct_frame)EndTextureMode();
        }
        if(now<quit_asked_until&&!quit_requested){ /* the first Esc in the animation: ask */
            const char *ask="PRESS ESC AGAIN TO QUIT THE SHOW",*more="within 4 seconds. It then stays off until make start (or a reboot).";
            Vector2 ma=measure(mono,ask,24),mb=measure(mono,more,13);
            float w=fmaxf(ma.x,mb.x)+72,h=ma.y+mb.y+58,x=(CW-w)/2,y=CH*.40f;
            if(!direct_frame)BeginTextureMode(displayed);
            DrawRectangle((int)x,(int)y,(int)w,(int)h,(Color){3,14,9,245});DrawRectangleLinesEx((Rectangle){x,y,w,h},2,gold);
            text(mono,ask,(CW-ma.x)/2,y+22,24,gold);text(mono,more,(CW-mb.x)/2,y+34+ma.y,13,(Color){203,235,219,255});
            if(!direct_frame)EndTextureMode();
        }
        if(lab_input_shared()&&lab_input_pointer_here()){if(!direct_frame)BeginTextureMode(displayed);lab_input_draw_cursor();if(!direct_frame)EndTextureMode();}
        double submitted=GetTime();
        bool due=frame+1>=(frames?frames:4)&&!live_waiting;
        const char *window_shot=window_capture&&!window_captured&&due?window_capture:NULL;
        curves_overlay_prepare(header_opacity>.99f,direct_frame?(RenderTexture2D){0}:displayed,NULL);
        bool presented=direct_frame?lab_display_present_direct(window_shot):lab_display_present(displayed,window_shot);
        if(tune.pass_timing){pass_until(PASS_BLIT,lab_display_blit_done());pass_until(PASS_SWAP,GetTime());pass_frames[phase]++;pass_recent_frames++;}
        if(window_capture&&due){window_captured=presented;if(!presented){fprintf(stderr,"Window capture failed: %s\n",window_capture);break;}}
        frame++;
        if(capture&&!captured&&due){captured=save_canvas(displayed,capture);if(!captured){fprintf(stderr,"Capture failed: %s\n",capture);break;}}
        if(lab_profile_note_due()){ /* context for tools/crt.py, once a second */
            char passes[200]="";
            if(tune.pass_timing&&pass_recent_frames){ /* milliseconds a frame over the last second */
                int used=0;
                for(int i=0;i<PASS_COUNT&&used<(int)sizeof(passes)-24;i++){used+=snprintf(passes+used,sizeof(passes)-(size_t)used," p_%s=%.2f",pass_names[i],1000*pass_recent[i]/pass_recent_frames);pass_recent[i]=0;}
                pass_recent_frames=0;
            }
            profile_note(target_fps,single,timeline,paused,state.search_waiting,passes);
        }
        lab_profile_frame(phase,submitted-frame_start,GetTime()-frame_start);
        cutlog_frame(frame_start,frame_start-frame_previous,submitted-frame_start,live_waiting,phase,timeline);slowlog_frame(frame_start-frame_previous,submitted-frame_start,phase,timeline);frame_previous=frame_start;cutlog_report(frame_start);
        if((frames&&frame>=frames&&!live_waiting)||(seconds>0&&GetTime()-started>=seconds))break;
        if((capture||window_capture)&&(!capture||captured)&&(!window_capture||window_captured)&&!live_waiting&&frame>=4&&!frames&&!seconds&&!once)break;
    }
    if(!talk_mode){printf("Playback closed: %d frames, %.2f show seconds advanced, %u completed loops.\n",frame,advanced,loops);lab_profile_finish();}
    tree_ui_flush(); /* a slider moved in the last second */
    lab_output_flush(); /* and a curve edited in it */
    for(int i=0;i<4;i++)if(pass_frames[i]){
        printf("PASSES %s frames=%u ms/frame:",phase_name(i),pass_frames[i]);
        for(int k=0;k<PASS_COUNT;k++)printf(" %s=%.2f",pass_names[k],1000*pass_total[i][k]/pass_frames[i]);
        printf("\n");
    }
    lab_quality_log();
    if(!single)link_master_stop();
    board_link_close();
    lab_show_view_destroy(show_view);
    raster_close();
    if(live_enabled)live_view_close();
    UnloadRenderTexture(scene);UnloadRenderTexture(canvas);UnloadRenderTexture(opening);UnloadRenderTexture(scan_end);UnloadRenderTexture(system_frame);UnloadRenderTexture(color_frame);lab_glow_close();system_scene_close();full_board_close();rfid_close();tree_free();
    if(font.texture.id!=GetFontDefault().texture.id)UnloadFont(font);if(mono.texture.id!=GetFontDefault().texture.id)UnloadFont(mono);
    CloseWindow();free(trace.nodes);return talk_mode?talk_status:(((capture&&!captured)||(window_capture&&!window_captured))?1:0);
}

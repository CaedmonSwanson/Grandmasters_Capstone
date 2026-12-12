/*
 * display.c - the window or the CRT a program draws on, and the last pass that shows the canvas
 * (display.h). Every program here draws a canvas of fixed size (1600 x 1200 on the Pi 5,
 * 1024 x 768 on the Pi 3B+) into a render texture. This file opens what it is shown on: a
 * borderless window covering the CRT under X, the whole display in the direct-to-display _drm
 * programs, or a resizable window on this Mac (never shown with LAB_HIDDEN_WINDOW=1). It maps the
 * pointer from window pixels to canvas pixels, and presents the canvas: 1:1 on a CRT, through the
 * adapter board's colour encoding where the program must apply it itself, letterboxed on a Mac.
 *
 * It also keeps what needs the real window and GL state: the output tables and curves (the Pi 5's
 * final pass, the Mac window's pass), a region of a target drawn as a target of its own, the
 * pointer drawn direct to display, the measurements (LAB_FRAME_BUSY, page flips), and the pointer
 * of the talk's test script (lab_display_script_mouse). It is compiled without the input redirect:
 * it reads raylib's and GLFW's own input. The Mac demo recorder requests its own native-size copy
 * of the displayed picture here, before desktop scaling. Finished GPU readbacks go into a
 * time-stamped frame queue. The captured main display also gets the pointer.
 */
#include "display.h"
#include "dac_encode.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#include <fcntl.h>
#include <mach/mach_time.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#else
#include <GL/gl.h>
#endif
#ifndef GL_FRAMEBUFFER_SRGB
#define GL_FRAMEBUFFER_SRGB 0x8DB9
#endif
#ifndef GL_RED_BITS
#define GL_RED_BITS 0x0D52
#define GL_GREEN_BITS 0x0D53
#define GL_BLUE_BITS 0x0D54
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_DEPTH
#define GL_DEPTH 0x1801
#define GL_STENCIL 0x1802
#endif

#if defined(LAB_DISPLAY_DRM)
/* Direct to display (make builds the _drm programs with LAB_DISPLAY_DRM): raylib's
 * DRM platform, patched by tools/patch_raylib_drm.py, owns the display
 * controller and shows each frame with a page flip. There is no window
 * system, no compositor and no X: the program's last pass is what the CRT's
 * adapter board receives, so this file applies the board's colour encoding
 * itself (packing on the Pi 5, the controller's colour table on the Pi 3B+). */
#include <xf86drm.h>
#include <xf86drmMode.h>
typedef void (*LabGlProc)(void);
extern LabGlProc eglGetProcAddress(const char *name);
int LabDrmFd(void);
unsigned int LabDrmCrtc(void);
void LabDrmFlipStats(unsigned long long *flips,unsigned long long *missed);
#else
#define GLFW_INCLUDE_NONE
#include "external/glfw/include/GLFW/glfw3.h"
#if defined(__linux__)
#define GLFW_EXPOSE_NATIVE_X11
// Xlib's Font typedef conflicts with raylib's Font structure.
#define Font X11Font
#include "external/glfw/include/GLFW/glfw3native.h"
#undef Font
#include <X11/Xatom.h>
#endif
#endif

static struct {
#if !defined(LAB_DISPLAY_DRM)
    GLFWwindow *window;
#endif
    bool open;
    LabDisplayMap map;
    int role;
    Vector2 raw_mouse,mouse,delta;
    bool first,calibrate;
    // CRT output: a fixed borderless window covering one physical display.
    bool crt;
    Shader dac_shader;
    bool dac_reverse,dac_repack;
    unsigned present_options;
    double blit_done;
    // Direct to display only: the pointer is drawn by this program (no window system draws one).
    double pointer_seen;
    bool pointer_hidden;    // lab_display_hide_pointer: a color test holds exact levels on every pixel
    bool lut_checked;
    // LAB_FRAME_BUSY=1 (measurement): each frame waits for the GPU before it is shown, and the
    // time from lab_display_update to that point (CPU work plus GPU work) is averaged.
    bool measure_busy;
    double frame_begin,busy_sum;unsigned busy_frames;
    // lab_display_script_mouse: the talk's test script owns the pointer (canvas pixels).
    bool script_mouse,script_placed;
    Vector2 script_at,script_last;
} display;

static int crt_setting(const char *name,int fallback){
    const char *text=getenv(name);
    return text&&*text?atoi(text):fallback;
}
bool lab_display_is_crt(void){return display.crt;}
#if defined(LAB_DISPLAY_DRM)
bool lab_display_paced(void){return true;}
#else
bool lab_display_paced(void){return false;}
#endif

#if defined(__linux__) && !defined(LAB_DISPLAY_DRM)
/* The Pi 5 desktop compositor packs the whole DPI output into the PCB's GPIO
 * carrier and advertises it on the live compositor selection owner. When it
 * is running, applications must render ordinary RGB (demo/pi5/desktop). */
static bool desktop_dac_encoder(void){
    Display *x=glfwGetX11Display();
    if(!x)return false;
    char name[64];snprintf(name,sizeof(name),"_NET_WM_CM_S%d",DefaultScreen(x));
    Window owner=XGetSelectionOwner(x,XInternAtom(x,name,False));
    if(!owner)return false;
    Atom marker=XInternAtom(x,"_ECE453_PACKED_RGB666",True);
    if(!marker)return false;
    Atom type;int format;unsigned long count,remaining;unsigned char *data=NULL;
    bool active=XGetWindowProperty(x,owner,marker,0,1,False,XA_CARDINAL,&type,&format,&count,&remaining,&data)==Success&&
        type==XA_CARDINAL&&format==32&&count==1&&data&&*(unsigned long*)data==1;
    if(data)XFree(data);
    return active;
}
static void cover_x11_monitor(void){
    if(getenv("WAYLAND_DISPLAY"))return;
    Display *x=glfwGetX11Display();Window window=glfwGetX11Window(display.window);
    if(!x||!window)return;
    Atom bypass=XInternAtom(x,"_NET_WM_BYPASS_COMPOSITOR",False);
    // The desktop encoder must also own presentation of fullscreen windows.
    unsigned long preference=desktop_dac_encoder()?2:1;
    XChangeProperty(x,window,bypass,XA_CARDINAL,32,PropModeReplace,(unsigned char*)&preference,1);
    XEvent event={0};
    event.xclient.type=ClientMessage;event.xclient.window=window;
    event.xclient.message_type=XInternAtom(x,"_NET_WM_STATE",False);event.xclient.format=32;
    event.xclient.data.l[0]=1; // Add fullscreen after positioning on the CRT.
    event.xclient.data.l[1]=XInternAtom(x,"_NET_WM_STATE_FULLSCREEN",False);
    event.xclient.data.l[3]=1;
    // This requests panel-free window geometry; it never changes video modes.
    XSendEvent(x,DefaultRootWindow(x),False,SubstructureRedirectMask|SubstructureNotifyMask,&event);
    XFlush(x);
}
#endif

/* The final encoding (visual_lab/dac_encode.h): on the X desktop only a
 * fallback (display.ini dac_correction = shader, or no desktop encoder); direct
 * to display it is how the Pi 5's board gets its packed RGB666. */
static bool load_dac_shader(void){
    bool gl21=rlGetVersion()==RL_OPENGL_21;
    char source[2048];
    /* The Pi 5's mode (packing with alpha, no reversal) has a version of its own;
     * LAB_PACK_VERSION (measurement) picks one: 0 float reference, 1 integer, 2 Pi 5. */
    int version=LAB_DAC_FLOAT;
    if(!gl21&&display.dac_repack&&!display.dac_reverse&&crt_setting("CRT_PACK_ALPHA",0))version=LAB_DAC_PI5;
    if(!gl21&&getenv("LAB_PACK_VERSION"))version=crt_setting("LAB_PACK_VERSION",version);
    lab_dac_shader_source_ex(source,sizeof(source),gl21,version);
    TraceLog(LOG_INFO,"DISPLAY: final pass version %s",version==LAB_DAC_PI5?"Pi 5 (built-in mode)":version==LAB_DAC_INTEGER?"integer":"float reference");
    display.dac_shader=LoadShaderFromMemory(NULL,source);
    if(!IsShaderValid(display.dac_shader)||display.dac_shader.id==rlGetShaderIdDefault())return false;
    float reverse=display.dac_reverse?1.0f:0.0f,repack=display.dac_repack?1.0f:0.0f;
    SetShaderValue(display.dac_shader,GetShaderLocation(display.dac_shader,"reverseBits"),&reverse,SHADER_UNIFORM_FLOAT);
    SetShaderValue(display.dac_shader,GetShaderLocation(display.dac_shader,"repackBits"),&repack,SHADER_UNIFORM_FLOAT);
    /* The ordinary path blends the canvas over black, which multiplies colour by
     * the canvas alpha before the desktop compositor packs it. CRT_PACK_ALPHA=1
     * makes this path show that same picture (set when the compositor is bypassed,
     * and always direct to display; tests/colour_check.c proves the bytes equal). */
    float alpha=crt_setting("CRT_PACK_ALPHA",0)?1.0f:0.0f;
    SetShaderValue(display.dac_shader,GetShaderLocation(display.dac_shader,"packAlpha"),&alpha,SHADER_UNIFORM_FLOAT);
    return true;
}
/* The pixel format the CRT needs: refuse to run with colours that would be wrong. */
static bool check_dac_carrier(void){
    if(display.dac_repack){
        GLint red=0,green=0,blue=0;
        glGetIntegerv(GL_RED_BITS,&red);glGetIntegerv(GL_GREEN_BITS,&green);glGetIntegerv(GL_BLUE_BITS,&blue);
        (void)glGetError(); // a core-profile context rejects this legacy query and leaves the values at 0
        TraceLog(LOG_INFO,"DISPLAY: DAC carrier framebuffer %d/%d/%d bits (0 = not reported), resistor reversal %s",red,green,blue,display.dac_reverse?"on":"off");
        if(red>0&&(red<8||green<8||blue<8)){TraceLog(LOG_ERROR,"DAC carrier requires at least 8 bits per framebuffer channel.");return false;}
    }
    if((display.dac_reverse||display.dac_repack)&&!load_dac_shader()){
        TraceLog(LOG_ERROR,"Could not initialize DAC bit encoding; refusing incorrect colors.");return false;
    }
    return true;
}

/* ---- output tables (lab_display_set_output): board bit order and output curves ----
 * The Pi 5 final pass looks each channel's 8-bit value up in a 256 x 6 RGBA8
 * texture: rows 0-2 hold the tables with curves, rows 3-5 without, each texel
 * already the channel's share of the three RGB888 carrier bytes (red: R>>4 and
 * (R&15)<<4; green: G>>2 and (G&3)<<6; blue: B), so the three looked-up texels
 * add up to the packed bytes. The CURVES window (overlay) uses rows 3-5. */
static struct {
    bool have,fast,dirty;
    unsigned char codes[3][256],plain[3][256];
    Shader lut_shader;bool lut_tried,lut_ok;Texture2D lut;
    int loc_lut,loc_overlay,loc_rect,loc_scale,loc_canvas;
    Shader reverse_shader;bool reverse_tried; /* if the table pass ever fails its check: bit reversal, no curves */
    bool board_reversed;                      /* plain[] is the reversed board (for that fallback) */
    Texture2D overlay;Rectangle overlay_rect;
    bool gamma_pending;double gamma_at;int gamma_logs;
} out;
static const char *const lut_shader_source=
    "#version 330\n"
    "in vec2 fragTexCoord;\n"
    "out vec4 finalColor;\n"
    "uniform sampler2D texture0;\n"
    "uniform sampler2D lutTex;\n"
    "uniform sampler2D overlayTex;\n"
    "uniform vec4 overlayRect;\n"
    "uniform vec2 overlayScale;\n"
    "uniform vec2 canvasSize;\n"
    "void main(){\n"
    "  vec2 p = vec2(fragTexCoord.x*canvasSize.x, (1.0 - fragTexCoord.y)*canvasSize.y) - overlayRect.xy;\n"
    "  bool inside = p.x >= 0.0 && p.y >= 0.0 && p.x < overlayRect.z && p.y < overlayRect.w;\n"
    "  vec4 c = inside ? texture(overlayTex, vec2(p.x*overlayScale.x, 1.0 - p.y*overlayScale.y)) : texture(texture0, fragTexCoord);\n"
    "  vec4 q = floor(clamp(c, 0.0, 1.0)*255.0 + 0.5);\n"
    "  vec3 v = floor((q.rgb*q.a*257.0 + 32768.0)*(1.0/65536.0));\n"
    "  float row = inside ? 3.0 : 0.0;\n"
    "  vec3 u = (v + 0.5)*(1.0/256.0);\n"
    "  vec3 s = texture(lutTex, vec2(u.r, (row + 0.5)*(1.0/6.0))).rgb + texture(lutTex, vec2(u.g, (row + 1.5)*(1.0/6.0))).rgb\n"
    "         + texture(lutTex, vec2(u.b, (row + 2.5)*(1.0/6.0))).rgb;\n"
    "  finalColor = vec4(floor(s*255.0 + 0.5)*(1.0/255.0), 1.0);\n"
    "}\n";
static void pack_codes(unsigned r,unsigned g,unsigned b,unsigned char outb[3]){
    unsigned w=(r<<12)|(g<<6)|b;outb[0]=(unsigned char)(w>>16);outb[1]=(unsigned char)(w>>8);outb[2]=(unsigned char)w;
}
static void lut_texels(unsigned char *texels){
    for(int set=0;set<2;set++){
        const unsigned char (*t)[256]=set?out.plain:out.codes;
        for(int v=0;v<256;v++){
            unsigned char *r=texels+((set*3+0)*256+v)*4,*g=texels+((set*3+1)*256+v)*4,*b=texels+((set*3+2)*256+v)*4;
            unsigned R=t[0][v]&63,G=t[1][v]&63,B=t[2][v]&63;
            r[0]=(unsigned char)(R>>4);r[1]=(unsigned char)((R&15)<<4);r[2]=0;r[3]=255;
            g[0]=0;g[1]=(unsigned char)(G>>2);g[2]=(unsigned char)((G&3)<<6);g[3]=255;
            b[0]=0;b[1]=0;b[2]=(unsigned char)B;b[3]=255;
        }
    }
}
static void lut_bind(float cw,float ch){
    SetShaderValueTexture(out.lut_shader,out.loc_lut,out.lut);
    bool overlay=out.overlay_rect.width>0&&out.overlay.id;
    SetShaderValueTexture(out.lut_shader,out.loc_overlay,overlay?out.overlay:out.lut);
    float rect[4]={out.overlay_rect.x,out.overlay_rect.y,overlay?out.overlay_rect.width:0,overlay?out.overlay_rect.height:0};
    float scale[2]={overlay?1.0f/out.overlay.width:1,overlay?1.0f/out.overlay.height:1},canvas[2]={cw,ch};
    SetShaderValue(out.lut_shader,out.loc_rect,rect,SHADER_UNIFORM_VEC4);
    SetShaderValue(out.lut_shader,out.loc_scale,scale,SHADER_UNIFORM_VEC2);
    SetShaderValue(out.lut_shader,out.loc_canvas,canvas,SHADER_UNIFORM_VEC2);
}
/* The table pass must give exactly the bytes the CPU expects: a 256-pixel strip
 * (each channel takes every value once) is drawn through it and read back. */
static bool lut_verify(void){
    Image strip=GenImageColor(256,1,BLACK);
    for(int v=0;v<256;v++)((Color*)strip.data)[v]=(Color){(unsigned char)v,(unsigned char)((v+85)&255),(unsigned char)((v+170)&255),255};
    Texture2D source=LoadTextureFromImage(strip);UnloadImage(strip);
    SetTextureFilter(source,TEXTURE_FILTER_POINT);
    RenderTexture2D target=LoadRenderTexture(256,1);
    bool ok=source.id&&target.id;int bad=0,first=-1;
    for(int pass=0;ok&&pass<2;pass++){ /* pass 1: the left half as the overlay (rows without curves) */
        Rectangle keep=out.overlay_rect;Texture2D keep_tex=out.overlay;
        out.overlay_rect=pass?(Rectangle){0,0,128,1}:(Rectangle){0};out.overlay=pass?source:(Texture2D){0};
        BeginTextureMode(target);ClearBackground(BLACK);rlDisableColorBlend();
        BeginShaderMode(out.lut_shader);lut_bind(256,1);
        DrawTexturePro(source,(Rectangle){0,0,256,1},(Rectangle){0,0,256,1},(Vector2){0,0},0,WHITE);
        EndShaderMode();rlEnableColorBlend();EndTextureMode();
        out.overlay_rect=keep;out.overlay=keep_tex;
        Image got=LoadImageFromTexture(target.texture);
        for(int x=0;x<256&&got.data;x++){
            unsigned char want[3];bool plain=pass&&x<128;const unsigned char (*t)[256]=plain?out.plain:out.codes;
            pack_codes(t[0][x]&63,t[1][(x+85)&255]&63,t[2][(x+170)&255]&63,want);
            Color c=((Color*)got.data)[x]; /* one row: no flip needed */
            if(c.r!=want[0]||c.g!=want[1]||c.b!=want[2]){bad++;if(first<0)first=x;}
        }
        if(!got.data)ok=false;
        UnloadImage(got);
    }
    UnloadRenderTexture(target);UnloadTexture(source);
    if(bad)TraceLog(LOG_ERROR,"DISPLAY: output table pass gave %d wrong pixels (first at %d)",bad,first);
    return ok&&!bad;
}
static void lut_upload(void){
    unsigned char *texels=malloc(256*6*4);if(!texels)return;
    lut_texels(texels);
    if(!out.lut.id){
        Image image={.data=texels,.width=256,.height=6,.mipmaps=1,.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        out.lut=LoadTextureFromImage(image);SetTextureFilter(out.lut,TEXTURE_FILTER_POINT);SetTextureWrap(out.lut,TEXTURE_WRAP_CLAMP);
    }else UpdateTexture(out.lut,texels);
    free(texels);
}
static void lut_prepare(void){
    if(!out.lut_tried){
        out.lut_tried=true;
        if(rlGetVersion()==RL_OPENGL_21){TraceLog(LOG_WARNING,"DISPLAY: output tables need GLSL 3.30 here");return;}
        out.lut_shader=LoadShaderFromMemory(NULL,lut_shader_source);
        if(!IsShaderValid(out.lut_shader)||out.lut_shader.id==rlGetShaderIdDefault()){TraceLog(LOG_ERROR,"DISPLAY: output table pass did not compile");return;}
        out.loc_lut=GetShaderLocation(out.lut_shader,"lutTex");out.loc_overlay=GetShaderLocation(out.lut_shader,"overlayTex");
        out.loc_rect=GetShaderLocation(out.lut_shader,"overlayRect");out.loc_scale=GetShaderLocation(out.lut_shader,"overlayScale");
        out.loc_canvas=GetShaderLocation(out.lut_shader,"canvasSize");
        lut_upload();
        out.lut_ok=out.lut.id&&lut_verify();
        TraceLog(out.lut_ok?LOG_INFO:LOG_ERROR,"DISPLAY: output table pass %s",out.lut_ok?"checked on the GPU: exact":"FAILED its check; curves are off");
        out.dirty=false;return;
    }
    if(out.dirty&&out.lut_ok){lut_upload();out.dirty=false;}
}
/* Only if the table pass is unusable: the board's bit reversal by arithmetic (no curves). */
static bool reverse_fallback(void){
    if(!out.reverse_tried){
        out.reverse_tried=true;char source[2048];
        lab_dac_shader_source_ex(source,sizeof(source),rlGetVersion()==RL_OPENGL_21,LAB_DAC_FLOAT);
        out.reverse_shader=LoadShaderFromMemory(NULL,source);
        if(IsShaderValid(out.reverse_shader)&&out.reverse_shader.id!=rlGetShaderIdDefault()){
            float one=1,repack=display.dac_repack?1.0f:0.0f,alpha=crt_setting("CRT_PACK_ALPHA",0)?1.0f:0.0f;
            SetShaderValue(out.reverse_shader,GetShaderLocation(out.reverse_shader,"reverseBits"),&one,SHADER_UNIFORM_FLOAT);
            SetShaderValue(out.reverse_shader,GetShaderLocation(out.reverse_shader,"repackBits"),&repack,SHADER_UNIFORM_FLOAT);
            SetShaderValue(out.reverse_shader,GetShaderLocation(out.reverse_shader,"packAlpha"),&alpha,SHADER_UNIFORM_FLOAT);
        }else out.reverse_shader=(Shader){0};
    }
    return out.reverse_shader.id!=0;
}
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
/* ---- a window on this Mac: the output curves on an ordinary monitor ----------
 * (lab_display_set_window_output). There is no adapter board, so there is no bit
 * order: one 256 x 1 table holds each channel's 8-bit value after the curves (or,
 * during a colour test, each level drawn as L<<2 shown as L*255/63), and the copy
 * of the canvas into the window looks it up: the same single pass as the plain
 * copy, used only while some curve or a test is active. The CURVES window
 * (lab_display_set_overlay) is shown above the picture without the curves, as the
 * Pi 5's final pass shows it. */
static struct {
    bool on,test,dirty,tried,ok;
    unsigned char values[3][256];
    Shader shader;Texture2D lut;
    int loc_lut,loc_overlay,loc_rect,loc_scale,loc_canvas;
} win;
/* GLSL 3.30 (this project's raylib) or 1.20 (the Pi 3B+ project built on the Mac uses OpenGL 2.1). */
static const char *const window_shader_330="#version 330\nin vec2 fragTexCoord;\nout vec4 finalColor;\n";
static const char *const window_shader_120="#version 120\nvarying vec2 fragTexCoord;\n#define texture texture2D\n#define finalColor gl_FragColor\n";
static const char *const window_shader_body=
    "uniform sampler2D texture0;\n"
    "uniform sampler2D lutTex;\n"
    "uniform sampler2D overlayTex;\n"
    "uniform vec4 overlayRect;\n"
    "uniform vec2 overlayScale;\n"
    "uniform vec2 canvasSize;\n"
    "void main(){\n"
    "  vec2 p = vec2(fragTexCoord.x*canvasSize.x, (1.0 - fragTexCoord.y)*canvasSize.y) - overlayRect.xy;\n"
    "  if(p.x >= 0.0 && p.y >= 0.0 && p.x < overlayRect.z && p.y < overlayRect.w){\n"
    "    vec4 o = texture(overlayTex, vec2(p.x*overlayScale.x, 1.0 - p.y*overlayScale.y));\n"
    "    finalColor = vec4(o.rgb*o.a, 1.0); return;\n"
    "  }\n"
    "  vec4 c = texture(texture0, fragTexCoord);\n"
    "  vec3 u = (floor(clamp(c.rgb*c.a, 0.0, 1.0)*255.0 + 0.5) + 0.5)*(1.0/256.0);\n" /* the canvas over black, as the plain copy shows it */
    "  finalColor = vec4(texture(lutTex, vec2(u.r, 0.5)).r, texture(lutTex, vec2(u.g, 0.5)).g, texture(lutTex, vec2(u.b, 0.5)).b, 1.0);\n"
    "}\n";
static bool window_curves_ready(void){
    if(!win.on||display.crt)return false;
    if(!win.tried){
        win.tried=true;
        static char source[2048];
        snprintf(source,sizeof(source),"%s%s",rlGetVersion()==RL_OPENGL_21?window_shader_120:window_shader_330,window_shader_body);
        win.shader=LoadShaderFromMemory(NULL,source);
        win.ok=IsShaderValid(win.shader)&&win.shader.id!=rlGetShaderIdDefault();
        if(win.ok){
            win.loc_lut=GetShaderLocation(win.shader,"lutTex");win.loc_overlay=GetShaderLocation(win.shader,"overlayTex");
            win.loc_rect=GetShaderLocation(win.shader,"overlayRect");win.loc_scale=GetShaderLocation(win.shader,"overlayScale");
            win.loc_canvas=GetShaderLocation(win.shader,"canvasSize");
            Image image=GenImageColor(256,1,BLACK);
            win.lut=LoadTextureFromImage(image);UnloadImage(image);
            win.ok=win.lut.id!=0;
            if(win.ok){SetTextureFilter(win.lut,TEXTURE_FILTER_POINT);SetTextureWrap(win.lut,TEXTURE_WRAP_CLAMP);}
        }
        printf("Display: window curves pass %s\n",win.ok?"ready (the curves are applied to this window)":"FAILED to compile; the curves are not applied");fflush(stdout);
        win.dirty=true;
    }
    if(win.ok&&win.dirty){
        unsigned char texels[256*4];
        for(int v=0;v<256;v++){texels[v*4]=win.values[0][v];texels[v*4+1]=win.values[1][v];texels[v*4+2]=win.values[2][v];texels[v*4+3]=255;}
        UpdateTexture(win.lut,texels);win.dirty=false;
    }
    return win.ok;
}
#endif
void lab_display_set_window_output(const unsigned char values[3][256],bool active,bool test){
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
    bool same=win.on==active&&win.test==test&&!memcmp(win.values,values,sizeof(win.values));
    if(same)return;
    if(active!=win.on||test!=win.test){
        printf("Display: this window now shows %s\n",!active?"the plain picture (no curves, no test)":test?"a color test (levels L shown as L*255/63)":"the picture through its table (the output curves, or a swap's stand-in)");
        fflush(stdout);
    }
    memcpy(win.values,values,sizeof(win.values));win.on=active;win.test=test;win.dirty=true;
#else
    (void)values;(void)active;(void)test;
#endif
}
bool lab_display_window_picture(Image *image){
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
    if(!win.on||win.test||display.crt||!image||!image->data||image->format!=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)return false;
    /* as the pass: the canvas over black, then the table, but not under the CURVES window (lab_display_set_overlay) */
    Rectangle o=out.overlay.id?out.overlay_rect:(Rectangle){0};
    unsigned char *p=image->data;
    for(int y=0;y<image->height;y++)for(int x=0;x<image->width;x++,p+=4){
        if(o.width>0&&x>=o.x&&y>=o.y&&x<o.x+o.width&&y<o.y+o.height)continue;
        for(int ch=0;ch<3;ch++)p[ch]=win.values[ch][(p[ch]*p[3]+127)/255];
        p[3]=255;
    }
    return true;
#else
    (void)image;return false;
#endif
}
bool lab_display_output_managed(void){
#if defined(LAB_DISPLAY_DRM)
    return display.dac_repack||(getenv("CRT_KMS_LUT")&&*getenv("CRT_KMS_LUT"));
#elif defined(__APPLE__)
    /* While the curves are applied the window's last pass shows the CURVES window without them. */
    return win.on&&!display.crt&&!(win.tried&&!win.ok);
#else
    return false;
#endif
}
void lab_display_hide_pointer(bool hidden){display.pointer_hidden=hidden;}
void lab_display_set_overlay(Texture2D texture,Rectangle rect){out.overlay=texture;out.overlay_rect=rect.width>0&&texture.id?rect:(Rectangle){0};}
static bool codes_reversed(const unsigned char plain[3][256]){return plain[0][4]==32;} /* value 4 = level 1: reversed is 32 */

#if defined(LAB_DISPLAY_DRM)
/* The display controller's colour table, as platform/dac_gamma.py gave the X
 * server (and X the kernel; read back with platform/kms.py on
 * 2026-11-15: the same 256 entries). CRT_KMS_LUT=reverse6: each channel's six
 * bits reversed (Pi 3B+ board with reversed resistors); identity: a straight
 * ramp; unset: the table is left as it is. */
static int reverse6(int n){int r=0;for(int b=0;b<6;b++)if(n&(1<<b))r|=1<<(5-b);return r;}
static int kms_lut(bool apply){
    const char *want=getenv("CRT_KMS_LUT");
    if(display.dac_repack||!want||!*want)return 1; /* the Pi 5 encodes in its final pass; unset: not managed */
    bool reverse=!strcmp(want,"reverse6");
    if(!reverse&&strcmp(want,"identity")){TraceLog(LOG_ERROR,"DISPLAY: CRT_KMS_LUT must be reverse6 or identity, not %s",want);return 0;}
    /* The launcher's choice is the start; output_control.c's tables (board and curves) replace it. */
    bool plain_identity=true;
    if(out.have)for(int c=0;c<3;c++)for(int v=0;v<256;v++)if(out.codes[c][v]!=(v>>2))plain_identity=false;
    int fd=LabDrmFd();unsigned crtc=LabDrmCrtc();
    drmModeCrtc *info=crtc?drmModeGetCrtc(fd,crtc):NULL;int size=info?info->gamma_size:0;if(info)drmModeFreeCrtc(info);
    if(size<=0){
        if(out.have?!plain_identity:reverse){TraceLog(LOG_ERROR,"DISPLAY: CRTC %u has no colour table for the board's encoding; refusing incorrect colors.",crtc);return 0;}
        TraceLog(LOG_INFO,"DISPLAY: CRTC %u has no colour table (nothing to reset)",crtc);return 1;
    }
    uint16_t *table=calloc((size_t)size*6,sizeof(uint16_t));if(!table)return 0;
    uint16_t *set[3]={table,table+size,table+2*size},*got[3]={table+3*size,table+4*size,table+5*size};
    for(int c=0;c<3;c++)for(int i=0;i<size;i++){
        int v=i*256/size;
        if(out.have)set[c][i]=plain_identity?(uint16_t)lrint(i*65535.0/(size-1)):(uint16_t)((out.codes[c][v]&63)<<2)*257;
        else set[c][i]=reverse?(uint16_t)((reverse6(i*64/size)<<2)*257):(uint16_t)lrint(i*65535.0/(size-1));
    }
    double began=GetTime();
    if(apply&&drmModeCrtcSetGamma(fd,crtc,(uint32_t)size,set[0],set[1],set[2])!=0){
        TraceLog(LOG_ERROR,"DISPLAY: could not load the colour table into CRTC %u",crtc);free(table);return 0;
    }
    double took=GetTime()-began;
    bool same=drmModeCrtcGetGamma(fd,crtc,(uint32_t)size,got[0],got[1],got[2])==0;
    for(int c=0;c<3&&same;c++)same=!memcmp(got[c],set[c],size*sizeof(uint16_t));
    if(out.gamma_logs<12||!same){
        out.gamma_logs++;
        TraceLog(same?LOG_WARNING:LOG_ERROR,"DISPLAY: CRTC %u colour table (%s), %d entries: %s%s",crtc,out.have?(plain_identity?"identity":"board/curves tables"):want,size,
            same?"in place (read back)":"NOT in place",apply?TextFormat(", loaded in %.1f ms",took*1000):"");
    }
    free(table);return same?1:-1;
}
/* Tables that changed reach the controller at most ~8 times a second (a load can wait for a flip). */
static void kms_lut_pending(void){
    if(!out.gamma_pending||display.dac_repack)return;
    double now=GetTime();if(now-out.gamma_at<.12)return;
    out.gamma_pending=false;out.gamma_at=now;
    if(kms_lut(true)!=1)TraceLog(LOG_ERROR,"DISPLAY: the new colour table did not load");
}
static bool open_drm(const char *title,int cw,int ch){
    display.crt=true;display.open=true;
    InitWindow(crt_setting("CRT_WIDTH",cw),crt_setting("CRT_HEIGHT",ch),title);
    if(!IsWindowReady())return false;
    display.dac_reverse=crt_setting("CRT_REVERSE_DAC_BITS",0)!=0;
    display.dac_repack=crt_setting("CRT_REPACK_RGB888",0)!=0;
    TraceLog(LOG_INFO,"DISPLAY: direct to display (DRM/KMS), %dx%d, refresh %d Hz; encoding: %s%s",GetScreenWidth(),GetScreenHeight(),
        GetMonitorRefreshRate(0),display.dac_repack?"RGB666 packed into RGB888 by the final pass":"none in the program",
        display.dac_reverse?", bits reversed by shader":"");
    if(kms_lut(true)!=1||!check_dac_carrier()){CloseWindow();return false;}
    PollInputEvents();
    // Page flips pace the frames; raylib's own limiter would fight them (lab_display_paced).
    SetTargetFPS(0);lab_display_update();return true;
}
/* After the first page flip: the mode set must not have replaced the table. */
static void check_lut_after_first_frame(void){
    if(display.lut_checked)return;
    display.lut_checked=true;
    /* New tables (config/vga.conf, curves) are about to be loaded and read back anyway: comparing
     * them now with the launcher's table still in place only logged a false "NOT in place". */
    if(out.gamma_pending)return;
    if(kms_lut(false)==-1&&kms_lut(true)!=1)TraceLog(LOG_ERROR,"DISPLAY: colour table lost after the mode set and could not be restored");
}
#else
/* Launched by platform/launcher.py on a Pi: CRT_FULLSCREEN=1 plus the CRT's
 * position and size in the X11 desktop. The window is exactly the CRT mode,
 * so the canvas is presented 1:1 with no scaling. */
static bool open_crt(const char *title,int cw,int ch){
    display.crt=true;
    SetConfigFlags(FLAG_VSYNC_HINT|FLAG_WINDOW_UNDECORATED|FLAG_WINDOW_TOPMOST|FLAG_WINDOW_ALWAYS_RUN);
    InitWindow(crt_setting("CRT_WIDTH",cw),crt_setting("CRT_HEIGHT",ch),title);
    if(!IsWindowReady())return false;
    display.window=glfwGetCurrentContext();display.open=display.window!=NULL;
    if(!display.window){TraceLog(LOG_ERROR,"No GLFW window context for visual display");CloseWindow();return false;}
    for(int i=0;i<GetMonitorCount();i++){
        Vector2 p=GetMonitorPosition(i);
        TraceLog(LOG_INFO,"DISPLAY: monitor %d %s %dx%d at %.0f,%.0f",i,GetMonitorName(i),GetMonitorWidth(i),GetMonitorHeight(i),p.x,p.y);
    }
    Vector2 origin=GetMonitorPosition(0);
    // A borderless output-sized window avoids changing any video mode through GLFW.
    SetWindowPosition(crt_setting("CRT_X",(int)origin.x),crt_setting("CRT_Y",(int)origin.y));
#if defined(__linux__)
    cover_x11_monitor();
    XWindowAttributes attributes;
    if(glfwGetX11Display()&&XGetWindowAttributes(glfwGetX11Display(),glfwGetX11Window(display.window),&attributes))
        TraceLog(LOG_INFO,"DISPLAY: X11 window depth %d (at 32 a compositor blends the window with the desktop by its alpha)",attributes.depth);
#endif
    display.dac_reverse=crt_setting("CRT_REVERSE_DAC_BITS",0)!=0;
    display.dac_repack=crt_setting("CRT_REPACK_RGB888",0)!=0;
#if defined(__linux__)
    if(!crt_setting("CRT_FORCE_APP_ENCODING",0)&&desktop_dac_encoder()){
        TraceLog(LOG_INFO,"DISPLAY: DAC mapping supplied by desktop compositor; rendering ordinary RGB.");
        display.dac_reverse=display.dac_repack=false;
    }
#endif
    if(!check_dac_carrier()){CloseWindow();return false;}
    PollInputEvents();
    SetTargetFPS(crt_setting("CRT_RENDER_FPS",60));lab_display_update();return true;
}
#endif

void lab_display_set_output(const unsigned char codes[3][256],const unsigned char plain[3][256],bool fast){
    bool same=out.have&&out.fast==fast&&!memcmp(out.codes,codes,sizeof(out.codes))&&!memcmp(out.plain,plain,sizeof(out.plain));
    if(same)return;
    memcpy(out.codes,codes,sizeof(out.codes));memcpy(out.plain,plain,sizeof(out.plain));
    out.fast=fast;out.have=true;out.dirty=true;out.board_reversed=codes_reversed(plain);
#if defined(LAB_DISPLAY_DRM)
    if(!display.dac_repack)out.gamma_pending=true;
#endif
}

LabDisplayMap lab_display_mapping(int cw,int ch,int lw,int lh,int ww,int wh,int fw,int fh){
    LabDisplayMap m={.canvas_width=cw,.canvas_height=ch,.logical_width=lw,.logical_height=lh,
        .window_width=ww,.window_height=wh,.framebuffer_width=fw,.framebuffer_height=fh};
    if(cw<=0||ch<=0||lw<=0||lh<=0||ww<=0||wh<=0||fw<=0||fh<=0)return m;
    float scale=fminf((float)fw/cw,(float)fh/ch);
    m.destination=(Rectangle){(fw-cw*scale)*.5f,(fh-ch*scale)*.5f,cw*scale,ch*scale};
    return m;
}
Vector2 lab_display_window_to_logical(const LabDisplayMap *m,Vector2 p){
    if(m->window_width<=0||m->window_height<=0||m->destination.width<=0||m->destination.height<=0)return(Vector2){0,0};
    float x=p.x*m->framebuffer_width/m->window_width,y=p.y*m->framebuffer_height/m->window_height;
    return(Vector2){(x-m->destination.x)*m->logical_width/m->destination.width,(y-m->destination.y)*m->logical_height/m->destination.height};
}
Vector2 lab_display_logical_to_window(const LabDisplayMap *m,Vector2 p){
    if(m->logical_width<=0||m->logical_height<=0||m->framebuffer_width<=0||m->framebuffer_height<=0)return(Vector2){0,0};
    return(Vector2){(m->destination.x+p.x*m->destination.width/m->logical_width)*m->window_width/m->framebuffer_width,
        (m->destination.y+p.y*m->destination.height/m->logical_height)*m->window_height/m->framebuffer_height};
}
static void print_geometry(void){
    const LabDisplayMap *m=&display.map;
    TraceLog(LOG_INFO,"DISPLAY MAP: canvas %dx%d; UI %dx%d; GLFW content %dx%d; framebuffer %dx%d; destination %.2f %.2f %.2f %.2f; raylib screen %dx%d render %dx%d",
        m->canvas_width,m->canvas_height,m->logical_width,m->logical_height,m->window_width,m->window_height,
        m->framebuffer_width,m->framebuffer_height,m->destination.x,m->destination.y,m->destination.width,m->destination.height,
        GetScreenWidth(),GetScreenHeight(),GetRenderWidth(),GetRenderHeight());
}
bool lab_display_open(const char *title,int cw,int ch){
    memset(&display,0,sizeof(display));display.first=true;display.pointer_seen=-100;
    display.measure_busy=crt_setting("LAB_FRAME_BUSY",0)!=0;
    display.map.canvas_width=display.map.logical_width=cw;display.map.canvas_height=display.map.logical_height=ch;
#if defined(LAB_DISPLAY_DRM)
    return open_drm(title,cw,ch);
#else
    if(crt_setting("CRT_FULLSCREEN",0))return open_crt(title,cw,ch);
    /* LAB_HIDDEN_WINDOW=1: the window is never shown and takes no focus (measurement and captures
     * while someone uses this Mac: --capture saves the canvas, which renders the same). */
    unsigned hidden=crt_setting("LAB_HIDDEN_WINDOW",0)?FLAG_WINDOW_HIDDEN:0;
    SetConfigFlags(FLAG_WINDOW_RESIZABLE|FLAG_WINDOW_HIGHDPI|FLAG_MSAA_4X_HINT|FLAG_VSYNC_HINT|FLAG_WINDOW_ALWAYS_RUN|hidden);
    // Never ask macOS for a 1600x1200 content window on a smaller desktop.
    // The native render texture remains 1600x1200 independently.
    InitWindow(960,720,title);if(!IsWindowReady())return false;
    display.window=glfwGetCurrentContext(); // GetWindowHandle is NSWindow* on macOS, not GLFWwindow*.
    if(!display.window){TraceLog(LOG_ERROR,"No GLFW window context for visual display");CloseWindow();return false;}
    display.open=true;
    int monitors_count=0;GLFWmonitor **monitors=glfwGetMonitors(&monitors_count);
    int index=GetCurrentMonitor();GLFWmonitor *monitor=(index>=0&&index<monitors_count)?monitors[index]:glfwGetPrimaryMonitor();
    int wx=0,wy=0,work_w=1280,work_h=900;
    if(monitor)glfwGetMonitorWorkarea(monitor,&wx,&wy,&work_w,&work_h);
    int left=0,top=0,right=0,bottom=0;glfwGetWindowFrameSize(display.window,&left,&top,&right,&bottom);
    float aspect=(float)cw/ch;
    int max_w=work_w-left-right-48,max_h=work_h-top-bottom-48;
    int height=(int)fminf(800,fmaxf(240,max_h));int width=(int)floorf(height*aspect);
    if(width>max_w){width=(int)fmaxf(320,max_w);height=(int)floorf(width/aspect);}
    // Integer 4:3 dimensions eliminate roundoff letterbox bars for these prototypes.
    if(cw*3==ch*4){height=(height/3)*3;width=height/3*4;}
    glfwSetWindowAspectRatio(display.window,cw,ch);
    glfwSetWindowSizeLimits(display.window,320,240,GLFW_DONT_CARE,GLFW_DONT_CARE);
    glfwSetWindowSize(display.window,width,height);
    glfwSetWindowPos(display.window,wx+(work_w-width)/2,wy+top+(work_h-top-bottom-height)/2);
    // Allow the native size events to settle before our first geometry sample.
    PollInputEvents();
    SetTargetFPS(60);lab_display_update();return true;
#endif
}
void lab_display_place(int role){
    display.role=role;
#if defined(LAB_DISPLAY_DRM)
    /* The program has the whole display. */
#else
    if(!display.window||role==0||display.crt)return; /* a CRT window already covers its output */
    GLFWmonitor *monitor=glfwGetPrimaryMonitor();
    int x=0,y=0,w=1440,h=900;
    if(monitor)glfwGetMonitorWorkarea(monitor,&x,&y,&w,&h);
    int left=0,top=0,right=0,bottom=0;
    glfwGetWindowFrameSize(display.window,&left,&top,&right,&bottom);
    int height=(int)fminf(role==1?800:570,h-top-bottom-40);
    height=(height/3)*3;
    int width=height/3*4;
    if(width>w-32){width=((w-32)/4)*4;height=width/4*3;}
    /* LAB_WINDOW_LAYOUT=pair (make start on this Mac, platform/mac_show.py): both windows
     * at once, side by side without overlapping, the primary as large as that allows
     * and the secondary at the same proportion as above (570/800); and a secondary that
     * restarts does not take the keyboard from the primary. */
    const char *layout=getenv("LAB_WINDOW_LAYOUT");bool pair=layout&&!strcmp(layout,"pair");
    bool recorder=layout&&!strcmp(layout,"recorder");
    if(recorder){y+=154;h-=154;} /* room for the recorder controls above both previews */
    if(pair||recorder){
        const int gap=12;const float ratio=570.0f/800.0f;
        float room=(float)(w-3*gap-2*(left+right));
        int primary=(int)fminf(fminf(800,h-top-bottom-40),room*.75f/(1+ratio));
        height=role==1?primary:(int)(primary*ratio);
        height=(height/3)*3;width=height/3*4;
    }
    glfwSetWindowSize(display.window,width,height);
    glfwSetWindowPos(display.window,role==1?x+w-width-right-((pair||recorder)?12:0):x+left+12,
                     y+top+(h-top-bottom-height)/2);
    int actual_x,actual_y;glfwGetWindowPos(display.window,&actual_x,&actual_y);
    TraceLog(LOG_INFO,"DISPLAY PLACEMENT: %s content %d,%d %dx%d; desktop work area %d,%d %dx%d%s",
        role==1?"primary right":"secondary left",actual_x,actual_y,width,height,x,y,w,h,recorder?" (recorder)":pair?" (pair)":"");
    if(role==2&&!pair&&!recorder&&!crt_setting("LAB_HIDDEN_WINDOW",0))glfwFocusWindow(display.window); /* a hidden window takes no focus */
    PollInputEvents();display.first=true;lab_display_update();
#endif
}
void lab_display_set_logical_size(int width,int height){
    if(width<=0||height<=0)return;display.map.logical_width=width;display.map.logical_height=height;
    display.first=true;lab_display_update();
}
void lab_display_update(void){
    if(!display.open)return;
    display.frame_begin=GetTime();
    int ww=0,wh=0,fw=0,fh=0;Vector2 raw;
#if defined(LAB_DISPLAY_DRM)
    ww=GetScreenWidth();wh=GetScreenHeight();fw=GetRenderWidth();fh=GetRenderHeight();raw=GetMousePosition();
    if(!display.first&&(raw.x!=display.raw_mouse.x||raw.y!=display.raw_mouse.y||IsMouseButtonDown(MOUSE_BUTTON_LEFT)||
       IsMouseButtonDown(MOUSE_BUTTON_RIGHT)||GetMouseWheelMove()!=0))display.pointer_seen=GetTime();
    { /* While /dev/shm/ece453-input-trace exists (looked for once a second), every change of the
       * mouse buttons as the program sees them, and Esc, go to the log with the pointer. */
        static double looked=-10;static bool tracing;static int shown=-1;
        if(display.frame_begin-looked>=1){looked=display.frame_begin;tracing=access("/dev/shm/ece453-input-trace",F_OK)==0;if(!tracing)shown=-1;}
        if(tracing){
            int buttons=(IsMouseButtonDown(MOUSE_BUTTON_LEFT)?1:0)|(IsMouseButtonDown(MOUSE_BUTTON_RIGHT)?2:0);
            if(buttons!=shown){printf("INPUT TRACE %.3f buttons=%d at %.0f,%.0f\n",display.frame_begin,buttons,raw.x,raw.y);fflush(stdout);shown=buttons;}
            if(IsKeyPressed(KEY_ESCAPE)){printf("INPUT TRACE %.3f Esc\n",display.frame_begin);fflush(stdout);}
        }
    }
#else
    glfwGetWindowSize(display.window,&ww,&wh);glfwGetFramebufferSize(display.window,&fw,&fh);
    double mx=0,my=0;glfwGetCursorPos(display.window,&mx,&my);raw=(Vector2){(float)mx,(float)my};
#endif
    LabDisplayMap old=display.map;
    display.map=lab_display_mapping(old.canvas_width,old.canvas_height,old.logical_width,old.logical_height,ww,wh,fw,fh);
    bool changed=ww!=old.window_width||wh!=old.window_height||fw!=old.framebuffer_width||fh!=old.framebuffer_height;
    display.mouse=lab_display_window_to_logical(&display.map,raw);
    if(display.first||changed)display.delta=(Vector2){0,0};
    else{
        Vector2 before=lab_display_window_to_logical(&display.map,display.raw_mouse);
        display.delta=Vector2Subtract(display.mouse,before);
    }
    display.raw_mouse=raw;if(display.first||changed)print_geometry();display.first=false;
    if(display.script_mouse){ /* the script's pointer replaces the real one; its first frame does not jump */
        display.delta=display.script_placed?Vector2Subtract(display.script_at,display.script_last):(Vector2){0,0};
        display.mouse=display.script_at;display.script_last=display.script_at;display.script_placed=true;
    }else display.script_placed=false;
}
void lab_display_script_mouse(bool on,Vector2 at){display.script_mouse=on;display.script_at=at;}
Vector2 lab_display_mouse(void){return display.mouse;}
Vector2 lab_display_delta(void){return display.delta;}
int lab_display_logical_width(void){return display.map.logical_width;}
int lab_display_logical_height(void){return display.map.logical_height;}
const LabDisplayMap *lab_display_state(void){return &display.map;}
void lab_display_set_calibration(bool enabled){display.calibrate=enabled;}
void lab_display_set_present_options(unsigned options){display.present_options=options;}
double lab_display_blit_done(void){return display.blit_done;}
void lab_display_finish(void){rlDrawRenderBatchActive();glFinish();}
bool lab_display_flip_stats(unsigned long long *flips,unsigned long long *missed){
#if defined(LAB_DISPLAY_DRM)
    LabDrmFlipStats(flips,missed);return true;
#else
    if(flips)*flips=0;if(missed)*missed=0;return false;
#endif
}
/* A depth buffer that is cleared at the start of every pass never needs to
 * reach memory. On a tile-based GPU (the Pi 5) saying so removes one
 * full-size write per pass; where the driver lacks the call this does nothing. */
void lab_display_discard_depth(void){
    static void (*invalidate)(unsigned target,int count,const unsigned *attachments);static bool looked;
#if defined(LAB_DISPLAY_DRM)
    if(!looked){invalidate=(void(*)(unsigned,int,const unsigned*))eglGetProcAddress("glInvalidateFramebuffer");looked=true;}
#else
    if(!looked){invalidate=(void(*)(unsigned,int,const unsigned*))glfwGetProcAddress("glInvalidateFramebuffer");looked=true;}
#endif
    if(!invalidate)return;
    static const unsigned target_buffers[2]={GL_DEPTH_ATTACHMENT,GL_STENCIL_ATTACHMENT},window_buffers[2]={GL_DEPTH,GL_STENCIL};
    rlDrawRenderBatchActive(); /* the pass's own draws still need the buffer */
    invalidate(GL_FRAMEBUFFER,2,rlGetActiveFramebuffer()?target_buffers:window_buffers);
}

/* ---- a rectangle of a target drawn as a target of its own (display_redirect.h) ----
 * GL counts viewport and scissor rows from the bottom of the bound target, so
 * while the region's target is bound both are shifted by the region's origin,
 * and reading them back (glGetIntegerv) shifts them back: code that saves the
 * viewport, draws into a target of its own and restores the viewport keeps
 * working. Nothing changes while no region is open or another target is bound. */
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_SCISSOR_BOX
#define GL_SCISSOR_BOX 0x0C10
#endif
static struct {unsigned framebuffer;int x,y;} region;
static bool in_region(void){
    if(!region.framebuffer)return false;
    GLint bound=0;glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&bound);return (unsigned)bound==region.framebuffer;
}
void lab_region_viewport(int x,int y,int width,int height){
    if(in_region()){x+=region.x;y+=region.y;}
    rlViewport(x,y,width,height);
}
void lab_region_scissor(int x,int y,int width,int height){
    if(in_region()){x+=region.x;y+=region.y;}
    rlScissor(x,y,width,height);
}
void lab_region_begin_scissor(int x,int y,int width,int height){
    if(!in_region()){BeginScissorMode(x,y,width,height);return;}
    rlDrawRenderBatchActive();rlEnableScissorTest(); /* raylib's own rule for a target: rows from the bottom */
    lab_region_scissor(x,rlGetFramebufferHeight()-(y+height),width,height);
}
void lab_region_get_integerv(unsigned int name,int *values){
    glGetIntegerv(name,values);
    if((name==GL_VIEWPORT||name==GL_SCISSOR_BOX)&&in_region()){values[0]-=region.x;values[1]-=region.y;}
}
void lab_display_begin_region(RenderTexture2D target,int x,int y,int w,int h){
    RenderTexture2D part=target;part.texture.width=w;part.texture.height=h;
    BeginTextureMode(part); /* binding, 2D coordinates, rlgl's framebuffer size and the 3D aspect of a w x h target */
    region.framebuffer=target.id;region.x=x;region.y=target.texture.height-y-h;
    lab_region_viewport(0,0,w,h);
}
void lab_display_end_region(RenderTexture2D target){
    rlDrawRenderBatchActive();region.framebuffer=0;
    BeginTextureMode(target); /* the whole target again: the same GPU job continues */
}
void lab_display_blend_under(Rectangle area,Color colour){
    rlDrawRenderBatchActive();rlSetBlendFactors(RL_ONE_MINUS_DST_ALPHA,RL_DST_ALPHA,RL_FUNC_ADD);rlSetBlendMode(RL_BLEND_CUSTOM);
    DrawRectangleRec(area,colour);
    rlDrawRenderBatchActive();rlSetBlendMode(RL_BLEND_ALPHA);
}

static void calibration_overlay(void){
    const LabDisplayMap *m=&display.map;float dpi=(float)m->framebuffer_width/m->window_width;
    Vector2 native={display.raw_mouse.x*m->framebuffer_width/m->window_width,display.raw_mouse.y*m->framebuffer_height/m->window_height};
    Vector2 mapped={m->destination.x+display.mouse.x*m->destination.width/m->logical_width,m->destination.y+display.mouse.y*m->destination.height/m->logical_height};
    Color yellow={255,215,100,255},cyan={64,231,212,255};
    DrawRectangleLinesEx(m->destination,fmaxf(1,dpi),cyan);
    float arm=9*dpi;DrawLineEx((Vector2){native.x-arm,native.y},(Vector2){native.x+arm,native.y},dpi,yellow);
    DrawLineEx((Vector2){native.x,native.y-arm},(Vector2){native.x,native.y+arm},dpi,yellow);
    DrawCircleLines((int)mapped.x,(int)mapped.y,6*dpi,cyan);
    const char *message=TextFormat("POINTER UI %.1f, %.1f | WINDOW %dx%d | PIXELS %dx%d | CANVAS %dx%d",
        display.mouse.x,display.mouse.y,m->window_width,m->window_height,m->framebuffer_width,m->framebuffer_height,m->canvas_width,m->canvas_height);
    int font=(int)(12*dpi);int text_w=MeasureText(message,font);
    DrawRectangle((int)m->destination.x+10*dpi,(int)(m->destination.y+m->destination.height)-34*dpi,text_w+18*dpi,24*dpi,(Color){0,0,0,230});
    DrawText(message,(int)m->destination.x+18*dpi,(int)(m->destination.y+m->destination.height)-29*dpi,font,yellow);
}
static void window_projection(void){
    const LabDisplayMap *m=&display.map;
    rlDrawRenderBatchActive();rlDisableFramebuffer();rlDisableScissorTest();rlDisableDepthTest();
    rlViewport(0,0,m->framebuffer_width,m->framebuffer_height);
    rlSetFramebufferWidth(m->framebuffer_width);rlSetFramebufferHeight(m->framebuffer_height);
    rlMatrixMode(RL_PROJECTION);rlLoadIdentity();rlOrtho(0,m->framebuffer_width,m->framebuffer_height,0,0,1);
    rlMatrixMode(RL_MODELVIEW);rlLoadIdentity();
}
#if defined(LAB_DISPLAY_DRM) || defined(__APPLE__)
static void draw_arrow(Vector2 tip,float scale,Color fill,Color edge){
    const Vector2 shape[7]={{0,0},{0,17},{4,13},{7,20},{10,19},{7,12},{12,12}};
    Vector2 p[7];
    for(int i=0;i<7;i++)p[i]=(Vector2){tip.x+shape[i].x*scale,tip.y+shape[i].y*scale};
    DrawTriangle(p[0],p[1],p[2],fill);DrawTriangle(p[0],p[2],p[6],fill);DrawTriangle(p[2],p[5],p[6],fill);
    DrawTriangle(p[2],p[3],p[4],fill);DrawTriangle(p[2],p[4],p[5],fill);
    for(int i=0;i<7;i++)DrawLineEx(p[i],p[(i+1)%7],fmaxf(1.5f,1.5f*scale),edge);
}
#endif
/* Direct to display nothing else draws a mouse pointer: an arrow at the
 * pointer while the mouse is in use, gone 3 s after it stops. It is drawn
 * last, into the frame being shown only, so captures and the picture the
 * scope samples never contain it. On the Pi 5 the frame already holds packed
 * bus bytes at this point, so the arrow's two flat colours are drawn encoded
 * (opaque, so blending leaves them exact: the same bytes as drawing them
 * before the encoding). */
static void draw_pointer(bool encoded){
#if defined(LAB_DISPLAY_DRM)
    /* a script owns the pointer (lab_display_script_mouse): the device's pointer acts on nothing */
    if(display.pointer_hidden||display.script_mouse||GetTime()-display.pointer_seen>3.0||display.calibrate)return;
    const LabDisplayMap *m=&display.map;
    float s=m->framebuffer_height/768.f,x=display.raw_mouse.x*m->framebuffer_width/m->window_width,y=display.raw_mouse.y*m->framebuffer_height/m->window_height;
    unsigned char fill_rgb[3]={236,250,240},edge_rgb[3]={2,10,6};
    if(encoded&&out.have&&display.dac_repack){ /* the board's encoding without curves */
        unsigned char a[3],b[3];
        pack_codes(out.plain[0][fill_rgb[0]]&63,out.plain[1][fill_rgb[1]]&63,out.plain[2][fill_rgb[2]]&63,a);
        pack_codes(out.plain[0][edge_rgb[0]]&63,out.plain[1][edge_rgb[1]]&63,out.plain[2][edge_rgb[2]]&63,b);
        memcpy(fill_rgb,a,3);memcpy(edge_rgb,b,3);
    }else if(encoded){unsigned char a[3],b[3];lab_dac_encode_rgb(fill_rgb,a,display.dac_reverse,display.dac_repack);
        lab_dac_encode_rgb(edge_rgb,b,display.dac_reverse,display.dac_repack);memcpy(fill_rgb,a,3);memcpy(edge_rgb,b,3);}
    Color fill={fill_rgb[0],fill_rgb[1],fill_rgb[2],255},edge={edge_rgb[0],edge_rgb[1],edge_rgb[2],255};
    draw_arrow((Vector2){x,y},s,fill,edge);
    rlDrawRenderBatchActive();
#else
    (void)encoded;
#endif
}
double lab_display_take_busy_ms(void){
    if(!display.measure_busy)return -1;
    double mean=display.busy_frames?1000*display.busy_sum/display.busy_frames:0;
    display.busy_sum=0;display.busy_frames=0;return mean;
}
/* Shows the frame (EndDrawing); direct to display also the one-time check of the colour table. */
static void show_frame(void){
    if(display.measure_busy&&display.frame_begin>0){
        lab_display_finish();display.busy_sum+=GetTime()-display.frame_begin;display.busy_frames++;
    }
    EndDrawing();
#if defined(LAB_DISPLAY_DRM)
    check_lut_after_first_frame();kms_lut_pending();
#endif
}
/* What blending the canvas over black does to it: colour times its own alpha. */
static void multiply_by_alpha(void){
    rlDrawRenderBatchActive();rlSetBlendFactors(RL_ZERO,RL_DST_ALPHA,RL_FUNC_ADD);rlSetBlendMode(RL_BLEND_CUSTOM);
    DrawRectangle(0,0,display.map.framebuffer_width,display.map.framebuffer_height,WHITE);
    rlDrawRenderBatchActive();rlSetBlendMode(RL_BLEND_ALPHA);
}
/* The window can stand in for the canvas only if it keeps alpha as a render
 * texture does; whether it does depends on the visual the driver gave us, so
 * it is tried once: white at half alpha, times its alpha, must read back 128. */
static bool window_keeps_alpha(void){
    static int known=-1;
    if(known>=0)return known!=0;
    window_projection();rlClearColor(255,255,255,128);glClear(GL_COLOR_BUFFER_BIT);multiply_by_alpha();
    unsigned char pixel[4]={0};glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
    known=pixel[0]>=126&&pixel[0]<=130;
    TraceLog(LOG_INFO,"DISPLAY: window alpha check read %d (128: the canvas pass may be drawn straight into the window)",pixel[0]);
    return known!=0;
}
/* GL leaves open which of two rows a horizontal line lying exactly between
 * them lights, and a driver may decide differently for a texture and for the
 * window. This reports what a render texture does (0: the row starting at the
 * coordinate, -1: the row above), so that the direct pass can aim such a line
 * at the centre of the row the canvas texture would have lit. */
int lab_display_texture_line_row(void){
    static int known=1;
    if(known<=0)return known;
    RenderTexture2D probe=LoadRenderTexture(16,16);
    BeginTextureMode(probe);ClearBackground(BLACK);DrawLine(0,8,16,8,WHITE);EndTextureMode();
    unsigned char above[4]={0};
    rlEnableFramebuffer(probe.id);glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,above);rlDisableFramebuffer(); /* GL row 8 is canvas row 7 */
    UnloadRenderTexture(probe);
    known=above[0]>127?-1:0;
    TraceLog(LOG_INFO,"DISPLAY: a line between two rows of a texture lights the %s one",known?"upper":"lower");
    return known;
}
bool lab_display_direct_ready(void){
    const LabDisplayMap *m=&display.map;
    if(!display.crt||display.dac_reverse||display.dac_repack||display.calibrate||
       m->framebuffer_width!=m->canvas_width||m->framebuffer_height!=m->canvas_height)return false;
    lab_display_texture_line_row(); /* probed here, not in the middle of the pass that asks for it */
    return window_keeps_alpha();
}
void lab_display_begin_direct(Color clear){
    window_projection();rlClearColor(clear.r,clear.g,clear.b,clear.a);
#if defined(LAB_DISPLAY_DRM)
    /* Direct to display the shown frame's depth buffer is dropped at every page flip, so
     * clearing it too costs nothing on these tile-based GPUs, while leaving it uncleared
     * makes the GPU load it from memory first (X kept it, hence colour only there). */
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
#else
    glClear(GL_COLOR_BUFFER_BIT);
#endif
}
static bool capture_window(const char *capture){
    const LabDisplayMap *m=&display.map;
    rlDrawRenderBatchActive();
    unsigned char *pixels=rlReadScreenPixels(m->framebuffer_width,m->framebuffer_height);
    Image image={.data=pixels,.width=m->framebuffer_width,.height=m->framebuffer_height,.mipmaps=1,.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    bool saved=pixels&&ExportImage(image,capture);if(pixels)UnloadImage(image);
    if(saved)TraceLog(LOG_INFO,"WINDOW CAPTURE: actual default backbuffer %dx%d before swap%s -> %s",m->framebuffer_width,m->framebuffer_height,
        display.dac_repack?" (the packed RGB666 bus bytes the board receives)":"",capture);
    return saved;
}
bool lab_display_present_direct(const char *capture){
    rlDrawRenderBatchActive();BeginDrawing();window_projection();multiply_by_alpha();
    bool saved=capture?capture_window(capture):true;
    draw_pointer(false);
    if(display.present_options&LAB_PRESENT_TIMED){lab_display_finish();display.blit_done=GetTime();}
    show_frame();return saved;
}
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
/* The Mac's visible picture, including the color table and its overlay. The recorder
 * uses this same pass at 1:1 before the window draws it at its own scale. */
static void draw_mac_canvas(Texture2D canvas,Rectangle destination){
    bool curves=window_curves_ready();
    Texture2D overlay=out.overlay;Rectangle r=out.overlay_rect;
    bool overlay_on=r.width>0&&overlay.id;
    if(curves){
        rlDrawRenderBatchActive();
        if(win.test)SetTextureFilter(canvas,TEXTURE_FILTER_POINT);
        if(overlay_on)SetTextureFilter(overlay,TEXTURE_FILTER_BILINEAR);
        BeginShaderMode(win.shader);
        SetShaderValueTexture(win.shader,win.loc_lut,win.lut);
        SetShaderValueTexture(win.shader,win.loc_overlay,overlay_on?overlay:win.lut);
        float rect[4]={r.x,r.y,overlay_on?r.width:0,overlay_on?r.height:0};
        float scale[2]={overlay_on?1.0f/overlay.width:1,overlay_on?1.0f/overlay.height:1};
        float size[2]={(float)canvas.width,(float)canvas.height};
        SetShaderValue(win.shader,win.loc_rect,rect,SHADER_UNIFORM_VEC4);
        SetShaderValue(win.shader,win.loc_scale,scale,SHADER_UNIFORM_VEC2);
        SetShaderValue(win.shader,win.loc_canvas,size,SHADER_UNIFORM_VEC2);
        rlDisableColorBlend();
    }
    if(!(display.present_options&LAB_PRESENT_TEST_NO_BLIT))
        DrawTexturePro(canvas,(Rectangle){0,0,(float)canvas.width,-(float)canvas.height},destination,(Vector2){0,0},0,WHITE);
    if(curves){
        EndShaderMode();rlEnableColorBlend();
        if(win.test)SetTextureFilter(canvas,TEXTURE_FILTER_BILINEAR);
        if(overlay_on)SetTextureFilter(overlay,TEXTURE_FILTER_POINT);
    }else if(overlay_on&&!display.crt&&canvas.width>0){
        float scale=destination.width/canvas.width;
        DrawTexturePro(overlay,(Rectangle){0,(float)overlay.height-r.height,r.width,-r.height},
            (Rectangle){destination.x+r.x*scale,destination.y+r.y*scale,r.width*scale,r.height*scale},
            (Vector2){0,0},0,WHITE);
    }
}

/* FrameSource.swift opens the same frame queue. Never hold its lock while
 * submitting or waiting for GPU work. The request number tags frames across
 * display switches, including any readbacks already in flight. */
enum { RECORDER_SLOTS=12, RECORDER_READBACKS=3 };
typedef struct {
    uint64_t published;
    uint32_t request,ready;
    unsigned char slots[];
} RecorderQueue;
typedef struct {
    uint64_t host_time;
    unsigned char bgra[];
} RecorderFrame;
typedef struct {
    GLuint buffer;
    GLsync fence;
    uint32_t request;
    uint64_t host_time;
} RecorderRead;

static struct {
    bool checked,ready;
    int fd;
    size_t bytes;
    RecorderQueue *queue;
    RenderTexture2D target;
    RecorderRead reads[RECORDER_READBACKS];
    unsigned oldest,pending;
    unsigned char *sync_pixels; /* The older OpenGL 2.1 build has no sync objects. */
    Vector2 clicked_at;
    double click_end;
} recorder;

static void recorder_open(int width,int height){
    recorder.checked=true;
    const char *path=getenv("LAB_RECORDER_FRAME");
    if(!path||!*path)return;
    int fd=open(path,O_RDWR|O_CLOEXEC);
    if(fd<0)return;
    size_t bytes=(size_t)width*height*4;
    size_t length=sizeof(RecorderQueue)+RECORDER_SLOTS*(sizeof(RecorderFrame)+bytes);
    struct stat info;
    if(fstat(fd,&info)||info.st_size!=(off_t)length){close(fd);return;}
    void *mapped=mmap(NULL,length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(mapped==MAP_FAILED){close(fd);return;}
    recorder.fd=fd;
    recorder.queue=mapped;
    recorder.bytes=bytes;
    recorder.target=LoadRenderTexture(width,height);
    if(rlGetVersion()==RL_OPENGL_21)recorder.sync_pixels=malloc(bytes);
    else for(int i=0;i<RECORDER_READBACKS;i++){
        glGenBuffers(1,&recorder.reads[i].buffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,recorder.reads[i].buffer);
        glBufferData(GL_PIXEL_PACK_BUFFER,(GLsizeiptr)bytes,NULL,GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
}

static bool recorder_publish(const void *pixels,uint32_t request,uint64_t host_time){
    if(flock(recorder.fd,LOCK_EX|LOCK_NB))return false;
    RecorderQueue *queue=recorder.queue;
    if(request==queue->request){
        size_t index=(size_t)(queue->published%RECORDER_SLOTS);
        size_t stride=sizeof(RecorderFrame)+recorder.bytes;
        RecorderFrame *frame=(RecorderFrame *)(queue->slots+index*stride);
        memcpy(frame->bgra,pixels,recorder.bytes);
        frame->host_time=host_time;
        queue->published++;
    }
    flock(recorder.fd,LOCK_UN);
    return true;
}

/* Completed reads are copied in presentation order. A busy consumer can
 * delay a copy without blocking the renderer or overwriting an in-flight read. */
static void recorder_finish_reads(uint32_t request){
    while(recorder.pending){
        RecorderRead *read=&recorder.reads[recorder.oldest];
        GLenum status=glClientWaitSync(read->fence,0,0);
        if(status==GL_TIMEOUT_EXPIRED)break;
        if(status!=GL_WAIT_FAILED&&request&&request==read->request){
            glBindBuffer(GL_PIXEL_PACK_BUFFER,read->buffer);
            void *pixels=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,(GLsizeiptr)recorder.bytes,GL_MAP_READ_BIT);
            bool published=!pixels||recorder_publish(pixels,request,read->host_time);
            if(pixels)glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
            if(!published)break;
        }
        glDeleteSync(read->fence);
        recorder.oldest=(recorder.oldest+1)%RECORDER_READBACKS;
        recorder.pending--;
    }
}

static void recorder_pointer(int width,int height){
    const LabDisplayMap *m=&display.map;
    if(display.role!=1||display.pointer_hidden||(!display.script_mouse&&!glfwGetWindowAttrib(display.window,GLFW_HOVERED)))return;
    if(m->logical_width<=0||m->logical_height<=0)return;
    Vector2 tip={display.mouse.x*width/m->logical_width,display.mouse.y*height/m->logical_height};
    if(tip.x<0||tip.y<0||tip.x>=width||tip.y>=height)return;
    double now=GetTime();
    if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)||IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)){
        recorder.clicked_at=tip;
        recorder.click_end=now+.22;
    }
    if(now<recorder.click_end){
        float fade=(float)((recorder.click_end-now)/.22);
        DrawRing(recorder.clicked_at,10,16,0,360,24,(Color){7,19,14,(unsigned char)(200*fade)});
        DrawRing(recorder.clicked_at,11,15,0,360,24,(Color){154,255,198,(unsigned char)(255*fade)});
    }
    draw_arrow(tip,1.35f,(Color){248,252,250,255},(Color){8,15,12,255});
}

static void record_frame(RenderTexture2D canvas){
    uint64_t host_time=mach_absolute_time();
    int width=display.map.canvas_width,height=display.map.canvas_height;
    if(!recorder.checked)recorder_open(width,height);
    if(!recorder.queue||!recorder.target.id)return;
    if(!recorder.ready){
        if(flock(recorder.fd,LOCK_EX|LOCK_NB))return;
        recorder.queue->ready=1;
        recorder.ready=true;
        flock(recorder.fd,LOCK_UN);
    }
    if(flock(recorder.fd,LOCK_SH|LOCK_NB))return;
    uint32_t request=recorder.queue->request;
    flock(recorder.fd,LOCK_UN);
    recorder_finish_reads(request);
    if(!request||recorder.pending==RECORDER_READBACKS)return;
    RecorderRead *read=&recorder.reads[(recorder.oldest+recorder.pending)%RECORDER_READBACKS];
    if(!read->buffer&&!recorder.sync_pixels)return;

    BeginTextureMode(recorder.target);
    ClearBackground(BLACK);
    draw_mac_canvas(canvas.texture,(Rectangle){0,0,(float)width,(float)height});
    recorder_pointer(width,height);
    rlDrawRenderBatchActive();
    glBindBuffer(GL_PIXEL_PACK_BUFFER,read->buffer);
    glReadPixels(0,0,width,height,GL_BGRA,GL_UNSIGNED_INT_8_8_8_8_REV,recorder.sync_pixels);
    if(read->buffer){
        read->fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        read->request=request;
        read->host_time=host_time;
        if(read->fence)recorder.pending++;
    }else recorder_publish(recorder.sync_pixels,request,host_time);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    EndTextureMode();
}
#endif

bool lab_display_present(RenderTexture2D canvas,const char *capture){
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
    if(!display.crt)record_frame(canvas);
#endif
    const LabDisplayMap *m=&display.map;
    if(m->framebuffer_width<=0||m->framebuffer_height<=0){BeginDrawing();show_frame();return false;}
    BeginDrawing();
    // EndTextureMode and BeginDrawing restore raylib's cached projection and
    // screenScale. Replace both using the actual native framebuffer dimensions.
    rlDrawRenderBatchActive();rlDisableFramebuffer();rlDisableScissorTest();rlDisableDepthTest();
    rlViewport(0,0,m->framebuffer_width,m->framebuffer_height);
    rlSetFramebufferWidth(m->framebuffer_width);rlSetFramebufferHeight(m->framebuffer_height);
    rlMatrixMode(RL_PROJECTION);rlLoadIdentity();rlOrtho(0,m->framebuffer_width,m->framebuffer_height,0,0,1);
    rlMatrixMode(RL_MODELVIEW);rlLoadIdentity();
    // Nothing drawn to the window is depth-tested; clearing depth as well makes
    // a tile-based GPU write the window's whole depth buffer back every frame.
    if(display.present_options&LAB_PRESENT_COLOR_CLEAR){rlClearColor(0,0,0,255);glClear(GL_COLOR_BUFFER_BIT);}
    else ClearBackground(BLACK);
    bool encode=display.dac_reverse||display.dac_repack;
    if(encode){
        // A one-bit change in a carrier byte can land in a different DAC channel:
        // exact texels, no blending, no dithering, no sRGB conversion.
        rlDrawRenderBatchActive();SetTextureFilter(canvas.texture,TEXTURE_FILTER_POINT);
        /* The built-in Pi 5 pass for the corrected board without curves; the table pass for
         * anything else (curves, the reversed board, the CURVES window above the picture). */
        bool tables=out.have&&display.dac_repack&&(!out.fast||out.overlay_rect.width>0);
        if(tables)lut_prepare();
        if(tables&&out.lut_ok){BeginShaderMode(out.lut_shader);lut_bind((float)canvas.texture.width,(float)canvas.texture.height);}
        else if(tables&&out.board_reversed&&reverse_fallback())BeginShaderMode(out.reverse_shader);
        else BeginShaderMode(display.dac_shader);
        glDisable(GL_DITHER);glDisable(GL_FRAMEBUFFER_SRGB);rlDisableColorBlend();
    }
#if defined(__APPLE__) && !defined(LAB_DISPLAY_DRM)
    if(!encode)draw_mac_canvas(canvas.texture,m->destination);
    else
#endif
    if(!(display.present_options&LAB_PRESENT_TEST_NO_BLIT))
        DrawTexturePro(canvas.texture,(Rectangle){0,0,(float)canvas.texture.width,-(float)canvas.texture.height},m->destination,(Vector2){0,0},0,WHITE);
    if(encode){EndShaderMode();rlEnableColorBlend();SetTextureFilter(canvas.texture,TEXTURE_FILTER_BILINEAR);}
    if(display.calibrate&&!encode)calibration_overlay();
    bool saved=true;
    if(capture)saved=capture_window(capture);
    draw_pointer(encode);
    if(display.present_options&LAB_PRESENT_TIMED){lab_display_finish();display.blit_done=GetTime();}
    // Measurement only: the frame is rendered and finished but never shown, so
    // the X server and the compositor have nothing to do.
    if(display.present_options&LAB_PRESENT_TEST_NO_SWAP){lab_display_finish();PollInputEvents();}
    else show_frame();
    return saved;
}

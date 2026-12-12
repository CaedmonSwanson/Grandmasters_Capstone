// One presentation layer for both existing interfaces; no chess/search changes.
#include "crt_viewport.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#if defined(__linux__)
#define GLFW_INCLUDE_NONE
#include "external/glfw/include/GLFW/glfw3.h"
#define GLFW_EXPOSE_NATIVE_X11
// Xlib's Font typedef conflicts with raylib's Font structure.
#define Font X11Font
#include "external/glfw/include/GLFW/glfw3native.h"
#undef Font
#include <X11/Xatom.h>

static void cover_x11_monitor(void){
    if(getenv("WAYLAND_DISPLAY")) return;
    Display *display = glfwGetX11Display();
    Window window = glfwGetX11Window((GLFWwindow *)GetWindowHandle());
    Atom bypass = XInternAtom(display, "_NET_WM_BYPASS_COMPOSITOR", False);
    unsigned long yes = 1;
    XChangeProperty(display, window, bypass, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&yes, 1);
    XEvent event = {0};
    event.xclient.type = ClientMessage;
    event.xclient.window = window;
    event.xclient.message_type = XInternAtom(display, "_NET_WM_STATE", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = 1; // Add fullscreen after positioning on the CRT.
    event.xclient.data.l[1] = XInternAtom(display, "_NET_WM_STATE_FULLSCREEN", False);
    event.xclient.data.l[3] = 1;
    // This requests panel-free window geometry; it never changes video modes.
    XSendEvent(display, DefaultRootWindow(display), False,
               SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(display);
}
#endif

static RenderTexture2D canvas;
static Rectangle destination;
static int logical_w, logical_h;
static bool integer_scale;
static int capture_frames;
static bool capture_done;
static Shader dac_shader;
static bool reverse_dac_bits;
static bool repack_dac_bits;

static bool load_dac_shader(void){
    // GLSL 1.20 has no bitwise operators. Reverse six integer bits with floats.
    bool gl21 = rlGetVersion() == RL_OPENGL_21;
    char source[2048];
    snprintf(source, sizeof(source),
        "%s\n%s vec2 fragTexCoord;\n%s\n"
        "uniform sampler2D texture0;\n"
        "uniform float reverseBits;\n"
        "uniform float repackBits;\n"
        "float reverse6(float n){\n"
        "  float r = mod(n, 2.0)*32.0;\n"
        "  r += mod(floor(n/2.0), 2.0)*16.0;\n"
        "  r += mod(floor(n/4.0), 2.0)*8.0;\n"
        "  r += mod(floor(n/8.0), 2.0)*4.0;\n"
        "  r += mod(floor(n/16.0), 2.0)*2.0;\n"
        "  return r + mod(floor(n/32.0), 2.0);\n"
        "}\n"
        "void main(){\n"
        "  vec4 c = %s(texture0, fragTexCoord);\n"
        "  vec3 n = floor(floor(c.rgb*255.0 + 0.5)/4.0);\n"
        "  vec3 r = n;\n"
        "  if (reverseBits > 0.5) r = vec3(reverse6(n.r), reverse6(n.g), reverse6(n.b));\n"
        // Leave the two unused bits zero: replicated low bits can change the
        // GPIO code during the actual display output conversion on this Pi.
        "  vec3 encoded = r*4.0;\n"
        // RGB888 carries the PCB's 18 bits on GPIO 4 through 21
        "  if (repackBits > 0.5){\n"
        "    float word = r.b + r.g*64.0 + r.r*4096.0;\n"
        "    encoded = vec3(floor(word/65536.0), mod(floor(word/256.0), 256.0), mod(word, 256.0));\n"
        "  }\n"
        "  %s = vec4(encoded/255.0, repackBits > 0.5 ? 1.0 : c.a);\n"
        "}\n",
        gl21 ? "#version 120" : "#version 330",
        gl21 ? "varying" : "in", gl21 ? "" : "out vec4 finalColor;",
        gl21 ? "texture2D" : "texture", gl21 ? "gl_FragColor" : "finalColor");
    dac_shader = LoadShaderFromMemory(NULL, source);
    if(!IsShaderValid(dac_shader) || dac_shader.id == rlGetShaderIdDefault()) return false;
    float reverse = reverse_dac_bits ? 1.0f : 0.0f;
    float repack = repack_dac_bits ? 1.0f : 0.0f;
    SetShaderValue(dac_shader, GetShaderLocation(dac_shader, "reverseBits"), &reverse, SHADER_UNIFORM_FLOAT);
    SetShaderValue(dac_shader, GetShaderLocation(dac_shader, "repackBits"), &repack, SHADER_UNIFORM_FLOAT);
    return true;
}

static int setting(const char *name, int fallback){
    const char *text = getenv(name);
    return text ? atoi(text) : fallback;
}

bool crt_view_open(int width, int height, const char *title){
    logical_w = width;
    logical_h = height;
    integer_scale = setting("CRT_INTEGER_SCALE", 0) != 0;
    bool borderless = setting("CRT_FULLSCREEN", 0) != 0;
    unsigned flags = FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE;
    if(setting("CRT_HIDDEN", 0)) flags |= FLAG_WINDOW_HIDDEN;
    if(borderless) flags |= FLAG_WINDOW_UNDECORATED | FLAG_WINDOW_TOPMOST;
    SetConfigFlags(flags);
    InitWindow(setting("CRT_WIDTH", width), setting("CRT_HEIGHT", height), title);
    if(!IsWindowReady()) return false;

    int monitor = setting("CRT_MONITOR", 0);
    if(monitor < 0 || monitor >= GetMonitorCount()){
        fprintf(stderr, "CRT monitor index is outside the detected monitor list.\n");
        CloseWindow();
        return false;
    }
    for(int i = 0; i < GetMonitorCount(); i++){
        Vector2 p = GetMonitorPosition(i);
        fprintf(stderr, "Monitor %d: %s, %dx%d at %.0f,%.0f\n", i,
                GetMonitorName(i), GetMonitorWidth(i), GetMonitorHeight(i), p.x, p.y);
    }
    Vector2 position = GetMonitorPosition(monitor);
    int x = setting("CRT_X", (int)position.x);
    int y = setting("CRT_Y", (int)position.y);
    // A borderless output-sized window avoids changing HDMI's mode through GLFW.
    if(borderless || getenv("CRT_X")) SetWindowPosition(x, y);
#if defined(__linux__)
    if(borderless) cover_x11_monitor();
#endif
    canvas = LoadRenderTexture(width, height);
    if(canvas.id == 0){ CloseWindow(); return false; }
    SetTextureFilter(canvas.texture, TEXTURE_FILTER_POINT);
    reverse_dac_bits = setting("CRT_REVERSE_DAC_BITS", 0) != 0;
    repack_dac_bits = setting("CRT_REPACK_RGB888", 0) != 0;
    if(repack_dac_bits) glDisable(GL_DITHER);
    if((reverse_dac_bits || repack_dac_bits) && !load_dac_shader()){
        fprintf(stderr, "Could not initialize DAC bit reversal; refusing incorrect colors.\n");
        UnloadRenderTexture(canvas);
        CloseWindow();
        return false;
    }
    SetTargetFPS(setting("CRT_RENDER_FPS", 60));
    capture_frames = setting("CRT_CAPTURE_FRAMES", 0);
    crt_view_input();
    return true;
}

void crt_view_input(void){
    float scale_x = (float)GetScreenWidth() / logical_w;
    float scale_y = (float)GetScreenHeight() / logical_h;
    float scale = fminf(scale_x, scale_y);
    // Shrinking is allowed; integer enlargement is optional for crisp pixels.
    if(integer_scale && scale >= 1) scale = floorf(scale);
    if(scale <= 0) scale = 1;
    destination = (Rectangle){
        (GetScreenWidth() - logical_w * scale) / 2,
        (GetScreenHeight() - logical_h * scale) / 2,
        logical_w * scale, logical_h * scale
    };
    // Raylib applies (physical mouse + offset) * scale. Existing buttons and
    // board selection now receive original-canvas coordinates automatically.
    SetMouseOffset(-(int)lroundf(destination.x), -(int)lroundf(destination.y));
    SetMouseScale(1 / scale, 1 / scale);
}

void crt_view_begin(void){ BeginTextureMode(canvas); }

void crt_view_end(void){
    EndTextureMode();
    BeginDrawing();
    ClearBackground((Color){0, 0, 0, 255});
    Rectangle source = {0, 0, (float)logical_w, -(float)logical_h};
    if(reverse_dac_bits || repack_dac_bits) BeginShaderMode(dac_shader);
    if(repack_dac_bits) rlDisableColorBlend();
    DrawTexturePro(canvas.texture, source, destination, (Vector2){0, 0}, 0,
                   (Color){255, 255, 255, 255});
    if(reverse_dac_bits || repack_dac_bits) EndShaderMode();
    if(repack_dac_bits) rlEnableColorBlend();
    EndDrawing();
    // Optional finite smoke test: capture a rendered frame and exit cleanly.
    if(capture_frames > 0 && --capture_frames == 0){
        const char *path = getenv("CRT_CAPTURE_PATH");
        Image frame = LoadImageFromScreen();
        ExportImage(frame, path ? path : "crt_capture.png");
        UnloadImage(frame);
        capture_done = true;
    }
}

void crt_view_close(void){
    SetMouseOffset(0, 0);
    SetMouseScale(1, 1);
    UnloadRenderTexture(canvas);
    if(reverse_dac_bits || repack_dac_bits) UnloadShader(dac_shader);
    CloseWindow();
}
int crt_view_width(void){ return logical_w; }
int crt_view_height(void){ return logical_h; }
bool crt_view_should_close(void){ return capture_done || WindowShouldClose(); }

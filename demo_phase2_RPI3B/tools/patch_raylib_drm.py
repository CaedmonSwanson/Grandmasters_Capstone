#!/usr/bin/env python3
"""Patch raylib 5.5's direct-to-display platform (src/platforms/rcore_drm.c).

  patch_raylib_drm.py RAYLIB_SRC_DIR

The Pis show the presentation without the X desktop: the program owns the
display controller (DRM/KMS) and nothing copies or recomposes its frames. Stock
raylib 5.5 can do that only with OpenGL ES 2 and a full mode set every frame.
This patch, marked TAG in the source, changes four things:

1. RAYLIB_DRM_DEVICE names the display device (the Pi 5's DPI is /dev/dri/card1;
   the Pi 3B+'s is /dev/dri/card0). Without it raylib's own search is used.
2. A connected output without a current CRTC (nothing was being shown on it)
   gets the first CRTC its encoder can drive.
3. Desktop OpenGL contexts through EGL: 3.3 core for GRAPHICS_API_OPENGL_33
   (Pi 5, with MESA_GL_VERSION_OVERRIDE=3.3) and the default 2.1 context for
   GRAPHICS_API_OPENGL_21 (Pi 3B+). The presentation's GLSL 330 and 120
   shaders therefore run unchanged.
4. Frames are shown with page flips on the vertical blank, one flip in flight,
   instead of drmModeSetCrtc every frame: steady pacing at the display's
   refresh rate, no tearing, and the next frame can be drawn while the last
   one waits for its vertical blank. Framebuffer objects are made once per
   buffer and kept with it.
5. (ece453-drm-2) The keyboard is grabbed: keys reach only the program, not
   also the text console underneath (as under X, where a typed key never went
   to a login prompt and Ctrl+Alt+Del did not restart the Pi). Three functions
   for the program's display layer: LabDrmFd() and LabDrmCrtc() (the Pi 3B+
   loads its colour table into the CRTC through them) and LabDrmFlipStats()
   (frames shown and refreshes missed, from the vertical-blank counter that
   each page flip reports).
6. (ece453-drm-3) If the display cannot be set (the mode set, or the mode set that
   replaces a failed page flip, is refused: another program such as the boot splash
   or X is the display's DRM master, or the output is gone) the program ends with
   status 1 instead of running on unseen, unpaced and logging every frame; the
   launcher (or systemd) starts it again.
7. (ece453-drm-5, -6) Keyboards and mice. raylib keeps one mouse and one keyboard,
   found once at start. Here every mouse and keyboard is read (a keyboard such as
   the Ducky One 3 has a mouse interface and several key interfaces of its own); a
   device plugged in later is picked up within a second and one unplugged is let go
   of with whatever it held; each mouse keeps its own buttons (a button is down
   while it is down on any mouse); a mouse that also has keys (the Logitech G305's
   receiver) gives its keys too. A held button on such a device auto-repeats
   (value 2 from 0.25 s on): raylib stored that as the button's state, which
   IsMouseButtonDown() (it wants 1) read as released, so every drag ended after a
   quarter second. Repeats are ignored for buttons. After lost events (the evdev
   queue overflowed) the device's buttons and keys are read back as they are.
Idempotent: a source that already carries TAG is left alone; tools/setup_raylib.py
rebuilds from a fresh copy whenever this file changes.
"""
from pathlib import Path
import sys

TAG = 'ece453-drm-6'


def replace_once(text, old, new, what):
    if text.count(old) != 1:
        sys.exit('rcore_drm.c does not look like raylib 5.5 (%s: found %d)' % (what, text.count(old)))
    return text.replace(old, new)


def main():
    src = Path(sys.argv[1] if len(sys.argv) > 1 else 'vendor/raylib/src').resolve()
    path = src / 'platforms' / 'rcore_drm.c'
    text = path.read_text()
    if TAG in text:
        return
    text = replace_once(text,
        '#include <xf86drmMode.h>    // Direct Rendering Manager mode setting (KMS) interface\n',
        '#include <xf86drmMode.h>    // Direct Rendering Manager mode setting (KMS) interface\n'
        '#include <poll.h>           // ' + TAG + ': waiting for page-flip events\n'
        '#include <errno.h>\n'
        '#include <string.h>\n'
        '#ifndef KHRONOS_APIENTRY    // ' + TAG + ': raylib\'s GL loader carries an older Khronos header without it\n'
        '    #define KHRONOS_APIENTRY\n'
        '#endif\n' + INPUT_DECLS, 'includes')
    text = replace_once(text,
        '    uint32_t prevFB;                    // Previous GBM framebufer (during frame swapping)\n',
        '    uint32_t prevFB;                    // Previous GBM framebufer (during frame swapping)\n'
        '    struct gbm_bo *queuedBO;            // ' + TAG + ': buffer whose page flip is pending\n'
        '    int flipPending;                    // ' + TAG + ': a page flip is queued and not yet done\n'
        '    bool modeSet;                       // ' + TAG + ': the CRTC already shows our buffers\n'
        '    unsigned flipSequence;              // ' + TAG + ': vertical-blank count of the last flip\n'
        '    unsigned long long flipsDone, refreshesMissed; // ' + TAG + '\n'
        '    uintptr_t flipToken;                // ' + TAG + ': names the pending flip in its event\n', 'state')

    text = replace_once(text,
        '''    else if (isKeyboard && (platform.keyboardFd == -1))
    {
        deviceKindStr = "keyboard";
        platform.keyboardFd = fd;
    }''',
        '''    else if (isKeyboard) // ''' + TAG + ''': every keyboard (grabbed in LabInputAdd)
    {
        deviceKindStr = "keyboard";
        if (!LabInputAdd(fd, device, false, true)) { close(fd); return; }
    }''', 'every keyboard')
    text = replace_once(text,
        '''        if (platform.mouseFd != -1) close(platform.mouseFd);
        platform.mouseFd = fd;''',
        '''        // ''' + TAG + ''': every mouse, not only the last one found; its keys too, if it has any
        if (!LabInputAdd(fd, device, true, isKeyboard)) { close(fd); return; }''', 'every mouse')
    text = replace_once(text,
        '''    else if (isGamepad && !isMouse && !isKeyboard && platform.gamepadCount < MAX_GAMEPADS)''',
        '''    else if (isGamepad && !isMouse && !isKeyboard && platform.gamepadCount < MAX_GAMEPADS && !labInputRescanning) // ''' + TAG + ''': gamepads only at start''',
        'gamepads at start')
    start = text.index('// Poll and process evdev keyboard events\nstatic void PollKeyboardEvents(void)\n{')
    end = text.index('// Poll gamepad input events\n', start)
    text = text[:start] + INPUT_CODE + text[end:]
    text = replace_once(text,
        '''// Poll mouse input events
static void PollMouseEvents(void)
{
    int fd = platform.mouseFd;
    if (fd == -1) return;''',
        '''// Poll mouse input events (''' + TAG + '''): every mouse, each with its own buttons
static void PollMouseEventsFd(int fd);
static void PollMouseEvents(void)
{
    char held[MAX_MOUSE_BUTTONS] = { 0 };
    for (int i = 0; i < labInputCount; i++)
    {
        LabInputDevice *d = &labInputs[i];
        if (!d->mouse) continue;
        memcpy(platform.currentButtonStateEvdev, d->buttons, sizeof(d->buttons)); // raylib's reading below works on this mouse's own buttons
        labPolling = d;
        PollMouseEventsFd(d->fd);
        labPolling = NULL;
        memcpy(d->buttons, platform.currentButtonStateEvdev, sizeof(d->buttons));
        for (int b = 0; b < MAX_MOUSE_BUTTONS; b++) if (d->buttons[b]) held[b] = 1;
    }
    memcpy(platform.currentButtonStateEvdev, held, sizeof(held));
    double now = GetTime();
    if (now >= labInputNextScan)   // devices plugged in or unplugged since
    {
        labInputNextScan = now + 1.0;
        LabInputRescan();
    }
}
static void PollMouseEventsFd(int fd)
{
    if (fd == -1) return;''', 'every mouse polled')
    text = replace_once(text,
        '''        // Button parsing
        if (event.type == EV_KEY)
        {''',
        '''        // ''' + TAG + ''': events were lost (not read in time): take the buttons (and keys) as they are now
        if ((event.type == EV_SYN) && (event.code == SYN_DROPPED) && labPolling) LabInputResync(labPolling);
        // A keyboard key on a mouse that has keys too (the G305's receiver)
        if ((event.type == EV_KEY) && (event.code >= 1) && (event.code <= 255))
        {
            if (labPolling && labPolling->keyboard) LabKeyEvent(&event);
            continue;
        }
        // A held button auto-repeats (value 2) on a device that also has keys. That is not a new state;
        // stored as one, IsMouseButtonDown() (it wants 1) read it as released and every drag ended.
        if ((event.type == EV_KEY) && (event.value == 2)) continue;

        // Button parsing
        if (event.type == EV_KEY)
        {''', 'button repeats')
    text = replace_once(text,
        '''    // Close the evdev devices
''',
        '''    // Close the evdev devices
    for (int i = 0; i < labInputCount; i++) close(labInputs[i].fd); // ''' + TAG + '''
    labInputCount = 0;
''', 'close inputs')

    start = text.index('// Swap back buffer with front buffer (screen drawing)\nvoid SwapScreenBuffer(void)\n{')
    end = text.index('\n}\n', start) + 3
    text = text[:start] + SWAP + text[end:]

    text = replace_once(text,
        '''#if defined(DEFAULT_GRAPHIC_DEVICE_DRM)
    platform.fd = open(DEFAULT_GRAPHIC_DEVICE_DRM, O_RDWR);
#else''',
        '''    const char *drmDevice = getenv("RAYLIB_DRM_DEVICE"); // ''' + TAG + '''
    if (drmDevice && drmDevice[0])
    {
        platform.fd = open(drmDevice, O_RDWR);
        TRACELOG(LOG_INFO, "DISPLAY: DRM device %s (RAYLIB_DRM_DEVICE)", drmDevice);
    }
    else
    {
#if defined(DEFAULT_GRAPHIC_DEVICE_DRM)
    platform.fd = open(DEFAULT_GRAPHIC_DEVICE_DRM, O_RDWR);
#else''', 'device')
    text = replace_once(text,
        '''        platform.fd = open("/dev/dri/card0", O_RDWR); // VideoCore IV (Raspberry Pi 1-3)
    }
#endif
''',
        '''        platform.fd = open("/dev/dri/card0", O_RDWR); // VideoCore IV (Raspberry Pi 1-3)
    }
#endif
    }
''', 'device end')

    # The CRT is on the DPI output. On the Pi 3B+ the same card also has HDMI: a monitor
    # plugged in there must not take the show off the CRT, so a connected DPI output wins.
    text = replace_once(text,
        '''    for (size_t i = 0; i < res->count_connectors; i++)
    {
        TRACELOG(LOG_TRACE, "DISPLAY: Connector index %i", i);''',
        '''    for (size_t i = 0; (i < res->count_connectors) && !platform.connector; i++) // ''' + TAG + ''': a connected DPI output first
    {
        drmModeConnector *con = drmModeGetConnector(platform.fd, res->connectors[i]);
        if (con && (con->connector_type == DRM_MODE_CONNECTOR_DPI) && (con->connection == DRM_MODE_CONNECTED) && (con->encoder_id || (con->count_encoders > 0))) platform.connector = con;
        else if (con) drmModeFreeConnector(con);
    }

    for (size_t i = 0; (i < res->count_connectors) && !platform.connector; i++)
    {
        TRACELOG(LOG_TRACE, "DISPLAY: Connector index %i", i);''', 'dpi first')
    text = replace_once(text,
        '''        if (((con->connection == DRM_MODE_CONNECTED) || (con->connection == DRM_MODE_UNKNOWNCONNECTION)) && (con->encoder_id))''',
        '''        if (((con->connection == DRM_MODE_CONNECTED) || (con->connection == DRM_MODE_UNKNOWNCONNECTION)) && (con->encoder_id || (con->count_encoders > 0))) // ''' + TAG,
        'connector')
    text = replace_once(text,
        '''    drmModeEncoder *enc = drmModeGetEncoder(platform.fd, platform.connector->encoder_id);''',
        '''    // ''' + TAG + ''': an output nothing is showing on has no current encoder or CRTC yet
    drmModeEncoder *enc = drmModeGetEncoder(platform.fd, platform.connector->encoder_id? platform.connector->encoder_id : platform.connector->encoders[0]);''',
        'encoder')
    text = replace_once(text,
        '''    platform.crtc = drmModeGetCrtc(platform.fd, enc->crtc_id);''',
        '''    uint32_t crtcId = enc->crtc_id;
    for (int i = 0; !crtcId && (i < res->count_crtcs); i++) if (enc->possible_crtcs & (1u << i)) crtcId = res->crtcs[i];
    platform.crtc = drmModeGetCrtc(platform.fd, crtcId);''', 'crtc')

    text = replace_once(text,
        '''        EGL_RENDERABLE_TYPE, (rlGetVersion() == RL_OPENGL_ES_30)? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT,      // Type of context support
''',
        '''#if defined(GRAPHICS_API_OPENGL_33) || defined(GRAPHICS_API_OPENGL_21)
        EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,    // ''' + TAG + ''': desktop OpenGL
#else
        EGL_RENDERABLE_TYPE, (rlGetVersion() == RL_OPENGL_ES_30)? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT,      // Type of context support
#endif
''', 'config')
    text = replace_once(text,
        '''    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE
    };''',
        '''    const EGLint contextAttribs[] = {
#if defined(GRAPHICS_API_OPENGL_21)
        // ''' + TAG + ''': the default desktop context (2.1 on the Pi 3B+). Tested first:
        // rlgl.h also defines GRAPHICS_API_OPENGL_33 for 2.1 builds.
#elif defined(GRAPHICS_API_OPENGL_33)
        EGL_CONTEXT_MAJOR_VERSION, 3,           // ''' + TAG + ''': 3.3 core, as GLFW gives on a desktop
        EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
#else
        EGL_CONTEXT_CLIENT_VERSION, 2,
#endif
        EGL_NONE
    };''', 'context')
    text = replace_once(text,
        '''    eglBindAPI(EGL_OPENGL_ES_API);''',
        '''#if defined(GRAPHICS_API_OPENGL_33) || defined(GRAPHICS_API_OPENGL_21)
    eglBindAPI(EGL_OPENGL_API);                 // ''' + TAG + '''
#else
    eglBindAPI(EGL_OPENGL_ES_API);
#endif''', 'api')

    # Let a queued flip finish before its buffer and the surface are destroyed.
    marker = '''    if (platform.prevBO)
    {
        gbm_surface_release_buffer(platform.gbmSurface, platform.prevBO);
        platform.prevBO = NULL;
    }
'''
    text = replace_once(text, marker, '    LabDrmWaitFlip(); // ' + TAG + '\n' + marker, 'close')
    path.write_text(text)
    print('Patched rcore_drm.c (' + TAG + ').', flush=True)


INPUT_DECLS = '''#include <sys/stat.h>       // ''' + TAG + ''': input devices plugged in and unplugged
// ''' + TAG + ''': keyboards and mice (see patch_raylib_drm.py, item 7). Every one is read; one plugged
// in later is picked up within a second, one unplugged is let go of with whatever it held.
#define LAB_MAX_INPUTS 16
#define LAB_IGNORED 32
typedef struct {
    int fd;
    dev_t rdev;                         // which /dev/input/event node it is
    bool mouse, keyboard;               // a mouse can have keys too
    char buttons[MAX_MOUSE_BUTTONS];    // this mouse's own buttons
    char name[80], path[64];
} LabInputDevice;
static LabInputDevice labInputs[LAB_MAX_INPUTS], *labPolling;
static int labInputCount;
static bool labInputRescanning;
static double labInputNextScan;
static struct { dev_t rdev; ino_t ino; time_t changed; } labIgnored[LAB_IGNORED]; // looked at: not a keyboard or mouse
static unsigned labIgnoredNext;
static bool LabInputAdd(int fd, const char *path, bool mouse, bool keyboard);
static void LabInputResync(LabInputDevice *d);
static void LabKeyEvent(const struct input_event *event);
static void LabInputRescan(void);
'''

INPUT_CODE = '''// ''' + TAG + ''': keyboards and mice ---------------------------------------------------------
static bool LabInputAdd(int fd, const char *path, bool mouse, bool keyboard)
{
    if (labInputCount >= LAB_MAX_INPUTS)
    {
        TRACELOG(LOG_WARNING, "INPUT: more than %d keyboards and mice; %s is not read", LAB_MAX_INPUTS, path);
        return false;
    }
    LabInputDevice *d = &labInputs[labInputCount];
    memset(d, 0, sizeof(*d));
    struct stat st;
    d->fd = fd;
    d->rdev = (fstat(fd, &st) == 0)? st.st_rdev : 0;
    d->mouse = mouse;
    d->keyboard = keyboard;
    snprintf(d->path, sizeof(d->path), "%s", path);
    if (ioctl(fd, EVIOCGNAME(sizeof(d->name) - 1), d->name) < 0) snprintf(d->name, sizeof(d->name), "?");
    // Keys go to this program only, never also to the text console underneath (ece453-drm-2)
    if (keyboard && (ioctl(fd, EVIOCGRAB, 1) != 0)) TRACELOG(LOG_WARNING, "INPUT: keyboard %s could not be grabbed", path);
    labInputCount++;
    if (labInputRescanning)
    {
        printf("INPUT: plugged in: %s \\"%s\\" (%s)\\n", path, d->name, mouse? (keyboard? "mouse with keys" : "mouse") : "keyboard");
        fflush(stdout);
    }
    return true;
}

// Unplugged: let go of it. A key it held is released (all keys: which were its own is not kept);
// its mouse buttons stop counting at the next poll.
static void LabInputRemove(int index)
{
    LabInputDevice *d = &labInputs[index];
    printf("INPUT: unplugged: %s \\"%s\\"\\n", d->path, d->name);
    fflush(stdout);
    close(d->fd);
    if (d->keyboard) for (int k = 0; k < MAX_KEYBOARD_KEYS; k++) CORE.Input.Keyboard.currentKeyState[k] = 0;
    labInputs[index] = labInputs[--labInputCount];
}

// Once a second: devices that are gone are let go of, new ones are opened.
static void LabInputRescan(void)
{
    for (int i = 0; i < labInputCount; )
    {
        struct pollfd p = { .fd = labInputs[i].fd, .events = POLLIN };
        if ((poll(&p, 1, 0) > 0) && (p.revents & (POLLERR | POLLHUP | POLLNVAL))) LabInputRemove(i);
        else i++;
    }
    DIR *directory = opendir(DEFAULT_EVDEV_PATH);
    if (!directory) return;
    struct dirent *entity = NULL;
    labInputRescanning = true;
    while ((entity = readdir(directory)) != NULL)
    {
        if (strncmp(entity->d_name, "event", 5) != 0) continue;
        char path[MAX_FILEPATH_LENGTH] = { 0 };
        snprintf(path, sizeof(path), "%s%s", DEFAULT_EVDEV_PATH, entity->d_name);
        struct stat st;
        if ((stat(path, &st) != 0) || !S_ISCHR(st.st_mode)) continue;
        bool known = false;
        for (int i = 0; (i < labInputCount) && !known; i++) known = (labInputs[i].rdev == st.st_rdev);
        for (int i = 0; (i < LAB_IGNORED) && !known; i++)
            known = (labIgnored[i].rdev == st.st_rdev) && (labIgnored[i].ino == st.st_ino) && (labIgnored[i].changed == st.st_ctime);
        // Not readable yet: udev gives a new device to the input group a moment after it appears
        if (known || (access(path, R_OK) != 0)) continue;
        int before = labInputCount;
        ConfigureEvdevDevice(path);
        if (labInputCount == before)    // a power button, an HDMI remote control, a gamepad: not opened again
        {
            unsigned slot = (labIgnoredNext++)%LAB_IGNORED;
            labIgnored[slot].rdev = st.st_rdev;
            labIgnored[slot].ino = st.st_ino;
            labIgnored[slot].changed = st.st_ctime;
        }
    }
    closedir(directory);
    labInputRescanning = false;
}

// One key event from any keyboard, handled as raylib's own keyboard reading does.
static void LabKeyEvent(const struct input_event *event)
{
#if defined(SUPPORT_SSH_KEYBOARD_RPI)
    platform.eventKeyboardMode = true;      // a real keyboard: keys are no longer read from stdin
#endif
    if ((event->code < 1) || (event->code > 255)) return;
    int keycode = linuxToRaylibMap[event->code];
    if ((keycode <= 0) || (keycode >= MAX_KEYBOARD_KEYS)) return;
    CORE.Input.Keyboard.currentKeyState[keycode] = (event->value >= 1);
    CORE.Input.Keyboard.keyRepeatInFrame[keycode] = (event->value == 2);
    if (event->value == 1)
    {
        if (CORE.Input.Keyboard.keyPressedQueueCount < MAX_CHAR_PRESSED_QUEUE)
            CORE.Input.Keyboard.keyPressedQueue[CORE.Input.Keyboard.keyPressedQueueCount++] = keycode;
        if (CORE.Input.Keyboard.charPressedQueueCount < MAX_CHAR_PRESSED_QUEUE)
            CORE.Input.Keyboard.charPressedQueue[CORE.Input.Keyboard.charPressedQueueCount++] = evkeyToUnicodeLUT[event->code];
    }
}

// Events were lost (the queue overflowed): the device's keys and buttons as they are now.
// While a mouse is read, platform.currentButtonStateEvdev holds that mouse's own buttons.
static void LabInputResync(LabInputDevice *d)
{
    unsigned char bits[KEY_MAX/8 + 1];
    memset(bits, 0, sizeof(bits));
    if (ioctl(d->fd, EVIOCGKEY(sizeof(bits)), bits) < 0) return;
    #define LAB_DOWN(code) ((bits[(code)/8] >> ((code)%8)) & 1)
    if (d->keyboard)
    {
        for (int code = 1; code <= 255; code++)
        {
            int keycode = linuxToRaylibMap[code];
            if ((keycode > 0) && (keycode < MAX_KEYBOARD_KEYS)) CORE.Input.Keyboard.currentKeyState[keycode] = LAB_DOWN(code);
        }
    }
    if (d->mouse && (d == labPolling))
    {
        platform.currentButtonStateEvdev[MOUSE_BUTTON_LEFT] = LAB_DOWN(BTN_LEFT) | LAB_DOWN(BTN_TOUCH);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_RIGHT] = LAB_DOWN(BTN_RIGHT);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_MIDDLE] = LAB_DOWN(BTN_MIDDLE);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_SIDE] = LAB_DOWN(BTN_SIDE);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_EXTRA] = LAB_DOWN(BTN_EXTRA);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_FORWARD] = LAB_DOWN(BTN_FORWARD);
        platform.currentButtonStateEvdev[MOUSE_BUTTON_BACK] = LAB_DOWN(BTN_BACK);
    }
    #undef LAB_DOWN
}

// Poll and process evdev keyboard events: every keyboard (one that is also a mouse is read with the mouse)
static void PollKeyboardEvents(void)
{
    struct input_event event = { 0 };
    for (int i = 0; i < labInputCount; i++)
    {
        LabInputDevice *d = &labInputs[i];
        if (!d->keyboard || d->mouse) continue;
        while (read(d->fd, &event, sizeof(event)) == (int)sizeof(event))
        {
            if ((event.type == EV_SYN) && (event.code == SYN_DROPPED)) LabInputResync(d);
            else if (event.type == EV_KEY) LabKeyEvent(&event);
        }
    }
}

'''

SWAP = '''// ''' + TAG + ''': a framebuffer object is made once per GBM buffer and kept with it.
static void LabDrmDestroyFb(struct gbm_bo *bo, void *data)
{
    uint32_t *fb = (uint32_t *)data;
    if (fb && *fb) drmModeRmFB(gbm_device_get_fd(gbm_bo_get_device(bo)), *fb);
    RL_FREE(fb);
}

static uint32_t LabDrmFbForBo(struct gbm_bo *bo)
{
    uint32_t *fb = (uint32_t *)gbm_bo_get_user_data(bo);
    if (fb) return *fb;
    fb = (uint32_t *)RL_CALLOC(1, sizeof(uint32_t));
    int result = drmModeAddFB(platform.fd, gbm_bo_get_width(bo), gbm_bo_get_height(bo), 24, 32,
        gbm_bo_get_stride(bo), gbm_bo_get_handle(bo).u32, fb);
    if (result != 0) TRACELOG(LOG_ERROR, "DISPLAY: drmModeAddFB() failed with result: %d", result);
    gbm_bo_set_user_data(bo, fb, LabDrmDestroyFb);
    return *fb;
}

static void LabDrmFlipDone(int fd, unsigned int frame, unsigned int sec, unsigned int usec, void *data)
{
    (void)fd; (void)sec; (void)usec;
    // Only the event of the flip queued last ends the wait. A flip given up on after 1 s still
    // reports later; taken for the next flip's event it would end that wait early, and every wait
    // after it one flip too soon (every second flip then refused as busy, a warning each time).
    if ((uintptr_t)data != platform.flipToken) return;
    // Each flip should land on the next vertical blank; a larger step means refreshes showed the old frame again.
    if (platform.flipsDone && (frame - platform.flipSequence > 1) && (frame - platform.flipSequence < 100000)) platform.refreshesMissed += frame - platform.flipSequence - 1;
    platform.flipSequence = frame;
    platform.flipsDone++;
    platform.flipPending = 0;
}

// For the program's display layer (''' + TAG + ''')
int LabDrmFd(void) { return platform.fd; }
unsigned int LabDrmCrtc(void) { return platform.crtc? platform.crtc->crtc_id : 0; }
void LabDrmFlipStats(unsigned long long *flips, unsigned long long *missed)
{
    if (flips) *flips = platform.flipsDone;
    if (missed) *missed = platform.refreshesMissed;
}

// Wait until the page flip queued last frame has happened; the buffer it replaced is then free.
static void LabDrmWaitFlip(void)
{
    drmEventContext events = { 0 };
    events.version = 2;
    events.page_flip_handler = LabDrmFlipDone;
    while (platform.flipPending)
    {
        struct pollfd wait = { .fd = platform.fd, .events = POLLIN };
        int ready = poll(&wait, 1, 1000);
        if ((ready < 0) && (errno == EINTR)) continue;
        if (ready <= 0)
        {
            TRACELOG(LOG_WARNING, "DISPLAY: no page flip event for 1 s; continuing");
            platform.flipPending = 0;
            break;
        }
        if (!(wait.revents & POLLIN))   // the device is gone (POLLERR/POLLHUP): polling again would spin
        {
            TRACELOG(LOG_WARNING, "DISPLAY: display device error (poll 0x%x); not waiting for the page flip", (unsigned)wait.revents);
            platform.flipPending = 0;
            break;
        }
        drmHandleEvent(platform.fd, &events);
    }
    if (platform.queuedBO)
    {
        if (platform.prevBO) gbm_surface_release_buffer(platform.gbmSurface, platform.prevBO);
        platform.prevBO = platform.queuedBO;   // now on screen
        platform.queuedBO = NULL;
    }
}

// The display cannot be set: another program is its DRM master (the boot splash, X) or the output
// is gone. Running on would show nothing, never wait for a vertical blank (a busy loop logging every
// frame) and never end, so nothing would start the program again: end it, and the launcher (or
// systemd) starts it again.
static void LabDrmLostDisplay(const char *call, int error)
{
    TRACELOG(LOG_ERROR, "DISPLAY: %s failed (%s): nothing can be shown; exiting so that the program is started again", call, strerror(error));
    exit(EXIT_FAILURE);
}

// Swap back buffer with front buffer (screen drawing)
// ''' + TAG + ''': the new frame is queued as a page flip for the next vertical blank. At most one
// flip is in flight: if the previous one has not happened yet, this waits for it, which paces the
// program at the display's refresh rate without tearing.
void SwapScreenBuffer(void)
{
    eglSwapBuffers(platform.device, platform.surface);

    if (!platform.gbmSurface || (-1 == platform.fd) || !platform.connector || !platform.crtc) TRACELOG(LOG_ERROR, "DISPLAY: DRM initialization failed to swap");

    struct gbm_bo *bo = gbm_surface_lock_front_buffer(platform.gbmSurface);
    if (!bo)
    {
        TRACELOG(LOG_ERROR, "DISPLAY: Failed GBM to lock front buffer");
        return;
    }
    uint32_t fb = LabDrmFbForBo(bo);

    if (!platform.modeSet)
    {
        int result = drmModeSetCrtc(platform.fd, platform.crtc->crtc_id, fb, 0, 0, &platform.connector->connector_id, 1, &platform.connector->modes[platform.modeIndex]);
        if (result != 0) LabDrmLostDisplay("drmModeSetCrtc()", errno);
        platform.modeSet = true;
        if (platform.prevBO) gbm_surface_release_buffer(platform.gbmSurface, platform.prevBO);
        platform.prevBO = bo;
        return;
    }

    LabDrmWaitFlip();
    platform.flipPending = 1;
    platform.flipToken++;
    if (drmModePageFlip(platform.fd, platform.crtc->crtc_id, fb, DRM_MODE_PAGE_FLIP_EVENT, (void *)platform.flipToken) != 0)
    {
        platform.flipPending = 0;
        TRACELOG(LOG_WARNING, "DISPLAY: drmModePageFlip() failed (%s); setting the CRTC instead", strerror(errno));
        if (drmModeSetCrtc(platform.fd, platform.crtc->crtc_id, fb, 0, 0, &platform.connector->connector_id, 1, &platform.connector->modes[platform.modeIndex]) != 0)
            LabDrmLostDisplay("drmModeSetCrtc() after the failed page flip", errno);
        if (platform.prevBO) gbm_surface_release_buffer(platform.gbmSurface, platform.prevBO);
        platform.prevBO = bo;
        return;
    }
    platform.queuedBO = bo;
}
'''

if __name__ == '__main__':
    main()

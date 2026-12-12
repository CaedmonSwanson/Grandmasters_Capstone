/* A virtual input device (uinput) for testing the show's input without hands.
 *
 *   fake_input repeat            make a mouse that also has keys (like the G305's receiver),
 *                                hold the left button 0.7 s and print what a reader sees
 *   fake_input drag SECONDS DX DY [HOLD_START] [left|right]
 *                                plug a combined mouse+keys device in, wait HOLD_START s
 *                                (default 2.5, time for the show to pick it up), then hold
 *                                the left button and move DX,DY over SECONDS at 1000 Hz,
 *                                release, wait 1 s, unplug
 *   fake_input script "at X Y; click; right; key CODE; wait S"   scripted, one device
 *   fake_input plug [SECONDS]       plug a mouse with keys and a keyboard in for SECONDS (3), touch nothing
 *   fake_input key CODE [WAIT]   plug a keyboard in, wait WAIT s (default 2.5), tap the key
 *                                (Linux code, e.g. 1 = Esc), wait 1 s, unplug
 * Needs root (/dev/uinput). */
#include <linux/uinput.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <poll.h>

static void emit(int fd, int type, int code, int value) {
    struct input_event e; memset(&e, 0, sizeof(e)); e.type = type; e.code = code; e.value = value;
    if (write(fd, &e, sizeof(e)) != sizeof(e)) perror("write");
}
static void sleep_s(double s) { struct timespec t = { (time_t)s, (long)((s - (time_t)s) * 1e9) }; nanosleep(&t, NULL); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static int make_device(const char *name, int mouse, int keys, int repeat) {
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("/dev/uinput"); exit(1); }
    if (mouse) {
        ioctl(fd, UI_SET_EVBIT, EV_REL); ioctl(fd, UI_SET_RELBIT, REL_X); ioctl(fd, UI_SET_RELBIT, REL_Y); ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
        ioctl(fd, UI_SET_EVBIT, EV_KEY);
        ioctl(fd, UI_SET_KEYBIT, BTN_LEFT); ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT); ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    }
    if (keys) { ioctl(fd, UI_SET_EVBIT, EV_KEY); for (int k = 1; k < 128; k++) ioctl(fd, UI_SET_KEYBIT, k); }
    if (repeat) ioctl(fd, UI_SET_EVBIT, EV_REP);
    struct uinput_setup setup; memset(&setup, 0, sizeof(setup));
    setup.id.bustype = BUS_USB; setup.id.vendor = 0x1234; setup.id.product = 0x5678;
    snprintf(setup.name, sizeof(setup.name), "%s", name);
    if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) { perror("uinput create"); exit(1); }
    return fd;
}
static int open_reader(int ufd) {
    char sys[64] = "", path[160];
    if (ioctl(ufd, UI_GET_SYSNAME(sizeof(sys)), sys) < 0) { perror("UI_GET_SYSNAME"); return -1; }
    for (int i = 0; i < 40; i++) {
        for (int n = 0; n < 64; n++) {
            snprintf(path, sizeof(path), "/sys/devices/virtual/input/%s/event%d", sys, n);
            if (access(path, F_OK) == 0) { snprintf(path, sizeof(path), "/dev/input/event%d", n); int fd = open(path, O_RDONLY | O_NONBLOCK); if (fd >= 0) return fd; }
        }
        sleep_s(.05);
    }
    return -1;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: see the top of fake_input.c\n"); return 2; }
    if (!strcmp(argv[1], "repeat")) {
        int ufd = make_device("ece453 fake mouse with keys", 1, 1, 1);
        int rfd = open_reader(ufd); if (rfd < 0) { fprintf(stderr, "no reader\n"); return 1; }
        sleep_s(.3);
        double t0 = now();
        emit(ufd, EV_KEY, BTN_LEFT, 1); emit(ufd, EV_SYN, SYN_REPORT, 0);
        while (now() - t0 < .7) {
            struct input_event e;
            while (read(rfd, &e, sizeof(e)) == sizeof(e))
                if (e.type == EV_KEY) printf("%.3f s  key %d value %d%s\n", now() - t0, e.code, e.value, e.value == 2 ? "   <- autorepeat" : "");
            sleep_s(.005);
        }
        emit(ufd, EV_KEY, BTN_LEFT, 0); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.05);
        struct input_event e; while (read(rfd, &e, sizeof(e)) == sizeof(e)) if (e.type == EV_KEY) printf("%.3f s  key %d value %d\n", now() - t0, e.code, e.value);
        ioctl(ufd, UI_DEV_DESTROY); return 0;
    }
    if (!strcmp(argv[1], "drag") && argc >= 5) {
        double seconds = atof(argv[2]), dx = atof(argv[3]), dy = atof(argv[4]), wait = argc > 5 ? atof(argv[5]) : 2.5;
        int button = argc > 6 && !strcmp(argv[6], "right") ? BTN_RIGHT : BTN_LEFT;
        int ufd = make_device("ece453 fake mouse with keys", 1, 1, 1);
        printf("plugged in; waiting %.1f s\n", wait); fflush(stdout); sleep_s(wait);
        emit(ufd, EV_KEY, button, 1); emit(ufd, EV_SYN, SYN_REPORT, 0);
        int steps = (int)(seconds * 1000); double sx = 0, sy = 0, t0 = now();
        for (int i = 1; i <= steps; i++) {
            double tx = dx * i / steps, ty = dy * i / steps; int mx = (int)(tx - sx), my = (int)(ty - sy);
            if (mx) emit(ufd, EV_REL, REL_X, mx);
            if (my) emit(ufd, EV_REL, REL_Y, my);
            sx += mx; sy += my; emit(ufd, EV_SYN, SYN_REPORT, 0);
            double due = t0 + i * .001; while (now() < due) sleep_s(.0002);
        }
        printf("held and moved %.0f,%.0f over %.2f s; releasing\n", sx, sy, now() - t0); fflush(stdout);
        emit(ufd, EV_KEY, button, 0); emit(ufd, EV_SYN, SYN_REPORT, 0);
        sleep_s(1); ioctl(ufd, UI_DEV_DESTROY); printf("unplugged\n"); return 0;
    }
    if (!strcmp(argv[1], "key") && argc >= 3) {
        int code = atoi(argv[2]); double wait = argc > 3 ? atof(argv[3]) : 2.5;
        int ufd = make_device("ece453 fake keyboard", 0, 1, 1);
        printf("plugged in; waiting %.1f s\n", wait); fflush(stdout); sleep_s(wait);
        emit(ufd, EV_KEY, code, 1); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.08);
        emit(ufd, EV_KEY, code, 0); emit(ufd, EV_SYN, SYN_REPORT, 0);
        printf("tapped key %d\n", code); fflush(stdout);
        sleep_s(1); ioctl(ufd, UI_DEV_DESTROY); printf("unplugged\n"); return 0;
    }
    if (!strcmp(argv[1], "script") && argc >= 3) {
        /* "at X Y" (pointer to canvas X,Y: pushed to the top-left corner first, then moved there),
         * "click", "right", "key CODE" (Linux code, 1 = Esc), "wait SECONDS"; separated by ';' */
        int ufd = make_device("ece453 fake mouse with keys", 1, 1, 1);
        printf("plugged in\n"); fflush(stdout);
        char *copy = strdup(argv[2]);
        for (char *cmd = strtok(copy, ";"); cmd; cmd = strtok(NULL, ";")) {
            while (*cmd == ' ') cmd++;
            double a = 0, b = 0;
            if (sscanf(cmd, "at %lf %lf", &a, &b) == 2) {
                emit(ufd, EV_REL, REL_X, -5000); emit(ufd, EV_REL, REL_Y, -5000); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.03);
                emit(ufd, EV_REL, REL_X, (int)a); emit(ufd, EV_REL, REL_Y, (int)b); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.06);
            } else if (!strncmp(cmd, "click", 5) || !strncmp(cmd, "right", 5)) {
                int button = cmd[0] == 'r' ? BTN_RIGHT : BTN_LEFT;
                emit(ufd, EV_KEY, button, 1); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.08);
                emit(ufd, EV_KEY, button, 0); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.08);
            } else if (sscanf(cmd, "key %lf", &a) == 1) {
                emit(ufd, EV_KEY, (int)a, 1); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.08);
                emit(ufd, EV_KEY, (int)a, 0); emit(ufd, EV_SYN, SYN_REPORT, 0); sleep_s(.08);
            } else if (sscanf(cmd, "wait %lf", &a) == 1) sleep_s(a);
            else { fprintf(stderr, "unknown step: %s\n", cmd); break; }
            printf("  %s\n", cmd); fflush(stdout);
        }
        free(copy);
        ioctl(ufd, UI_DEV_DESTROY); printf("unplugged\n"); return 0;
    }
    if (!strcmp(argv[1], "plug")) {   /* a mouse with keys and a keyboard, plugged in for SECONDS; nothing pressed or moved */
        double seconds = argc > 2 ? atof(argv[2]) : 3;
        int a = make_device("ece453 fake mouse with keys", 1, 1, 1), b = make_device("ece453 fake keyboard", 0, 1, 1);
        printf("plugged in two devices for %.1f s\n", seconds); fflush(stdout); sleep_s(seconds);
        ioctl(a, UI_DEV_DESTROY); ioctl(b, UI_DEV_DESTROY); printf("unplugged\n"); return 0;
    }
    fprintf(stderr, "usage: see the top of fake_input.c\n"); return 2;
}

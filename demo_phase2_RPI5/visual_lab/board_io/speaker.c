/*
 * speaker.c - a few beeps on the input board's speaker. See speaker.h.
 *
 * One helper thread plays the tunes. speaker_play only stores the tune under a lock and wakes the
 * thread. A tune goes out as one "TONE <hz> <ms> <vol>" line a note through the board link the
 * talk already holds (board_link_send_any_thread: the port is never opened a second time); the
 * board's firmware times each note itself. The thread waits each note's length before the next
 * line, and a newer tune cuts the wait short and takes over (its first TONE replaces the tone
 * sounding). A note followed by another sounding note is sent LEGATO_MS longer: the next line
 * replaces it before it ends, so the notes join (the firmware carries the wave's phase on).
 *
 * The thread plays only while board_link_tone_state() is 1: the input board is LIVE and its
 * firmware answered the "TONE OFF" question the link sends after every HELLO (a firmware from
 * before 2026-12-09 ignores TONE and never answers). Otherwise a tune is dropped with a log line.
 * Every change of that state and every tune played is logged ("Speaker: ...").
 */
#if !defined(_GNU_SOURCE) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE /* nanosleep on Linux under -std=c11 */
#endif
#include "speaker.h"
#include "board_link.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LEGATO_MS 30            /* a note followed by another is sent this much longer */
#define WATCH_SECONDS 1.0       /* the thread looks at the board's state this often (for the log) */

typedef struct { int hz, ms; } Note;            /* hz 0: silence */
typedef struct { const char *name; const Note *notes; int count; } Tune;

/* C5 523, E5 659, G5 784, A5 880, C6 1047, E6 1319, G6 1568, C7 2093 Hz (round 2's tunes) */
static const Note new_game[] = {{1047, 90}, {1319, 90}, {1568, 90}, {2093, 220}};
static const Note win[] = {{1047, 110}, {1319, 110}, {1568, 110}, {2093, 220}, {0, 70}, {1568, 110}, {2093, 450}};
static const Note loss[] = {{784, 260}, {659, 260}, {523, 520}};
static const Note draw[] = {{1047, 200}, {0, 90}, {1047, 200}};
static const Note time_up[] = {{880, 140}, {0, 90}, {880, 140}, {0, 90}, {880, 140}, {0, 90}, {523, 500}};
#define TUNE(name, notes) {name, notes, (int)(sizeof notes / sizeof notes[0])}
static const Tune tunes[SPEAKER_TUNES] = {TUNE("new game", new_game), TUNE("win", win), TUNE("loss", loss),
                                          TUNE("draw", draw), TUNE("time up", time_up)};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static struct {
    /* the caller's thread */
    bool running;                       /* the helper thread is up */
    pthread_t thread;
    unsigned requests[SPEAKER_TUNES];
    double scale;                       /* note lengths times this (set before speaker_init) */
    int volume;                         /* TONE's vol, 1-100 */
    /* under the lock */
    int pending;                        /* the tune to play next (-1: none) */
    bool quit;
    unsigned played[SPEAKER_TUNES];     /* tunes whose TONE lines all went out */
    /* the helper thread's */
    int told;                           /* the board state last logged (2: none yet) */
} S = {.scale = 1, .volume = SPEAKER_VOLUME, .pending = -1, .told = 2};

/* Waits up to seconds. True when a newer tune or the end came first. */
static bool wait_cut(double seconds)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    long long add = (long long)(seconds * 1e9);
    until.tv_sec += (time_t)(add / 1000000000);
    until.tv_nsec += (long)(add % 1000000000);
    if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&lock);
    while (!S.quit && S.pending < 0)
        if (pthread_cond_timedwait(&wake, &lock, &until) == ETIMEDOUT) break;
    bool cut = S.quit || S.pending >= 0;
    pthread_mutex_unlock(&lock);
    return cut;
}

/* The board's state in the log, once per change. */
static void tell_state(int state)
{
    if (state == S.told) return;
    if (state == 1) printf("Speaker: the input board answers TONE: beeps on (a game starts, a game ends)\n");
    else if (state == -1)
        printf("Speaker: the input board's firmware does not answer TONE (an image from before 2026-12-09): no beeps "
               "until board_fw/ece453-ctl.hex is flashed (tools/board_flash.sh)\n");
    else if (S.told != 2) printf("Speaker: the input board is not LIVE: no beeps until it answers again\n");
    else printf("Speaker: waiting for the input board (beeps go to it as TONE lines once its firmware answers)\n");
    fflush(stdout);
    S.told = state;
}

/* ---- tunes ---------------------------------------------------------------------------- */
/* The line for note i of a tune: "TONE <hz> <ms> <vol>"; a rest is no line (false). */
static bool note_command(const Tune *tune, int i, int volume, char *out, size_t size)
{
    Note note = tune->notes[i];
    if (note.hz <= 0) return false;
    bool joined = i + 1 < tune->count && tune->notes[i + 1].hz > 0;
    snprintf(out, size, "TONE %d %d %d", note.hz, note.ms + (joined ? LEGATO_MS : 0), volume);
    return true;
}

/* True when every line went out (the tune may still have been cut by a newer one). */
static bool play(const Tune *tune)
{
    char line[SPEAKER_LINE];
    for (int i = 0; i < tune->count; i++) {
        if (note_command(tune, i, S.volume, line, sizeof line) && !board_link_send_any_thread(line)) return false;
        if (wait_cut(tune->notes[i].ms / 1000.0 * S.scale)) return true;   /* the next tune takes over */
    }
    return true;
}

static void *run(void *unused)
{
    (void)unused;
    tell_state(board_link_tone_state());
    for (;;) {
        pthread_mutex_lock(&lock);
        if (!S.quit && S.pending < 0) {
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += (time_t)WATCH_SECONDS;
            pthread_cond_timedwait(&wake, &lock, &until);
        }
        bool quit = S.quit;
        int tune = S.pending;
        S.pending = -1;
        pthread_mutex_unlock(&lock);
        if (quit) break;
        int state = board_link_tone_state();
        tell_state(state);
        if (tune < 0) continue;
        if (state != 1) {
            printf("Speaker: %s tune not played (%s)\n", tunes[tune].name,
                   state < 0 ? "the input board's firmware has no TONE" : "the input board is not LIVE");
            fflush(stdout);
            continue;
        }
        bool sent = play(&tunes[tune]);
        printf("Speaker: %s tune %s\n", tunes[tune].name, sent ? "sent as TONE lines" : "not sent: the board link refused a line");
        fflush(stdout);
        if (sent) {
            pthread_mutex_lock(&lock);
            S.played[tune]++;
            pthread_mutex_unlock(&lock);
        }
    }
    board_link_send_any_thread("TONE OFF");     /* a tune cut by the end stops at once */
    return NULL;
}

/* ---- the calls ------------------------------------------------------------------------ */
void speaker_init(bool enabled)
{
    if (S.running) return;
    if (!enabled) {
        printf("Speaker: off (config/talk.conf speaker = 0)\n");
        fflush(stdout);
        return;
    }
    S.quit = false;
    S.pending = -1;
    S.told = 2;
    board_link_want_tone(true);           /* "TONE OFF" after every HELLO: does the firmware answer? */
    if (pthread_create(&S.thread, NULL, run, NULL)) {
        printf("Speaker: no helper thread; no sounds\n");
        fflush(stdout);
        return;
    }
    S.running = true;
}

void speaker_play(SpeakerTune tune)
{
    if ((int)tune < 0 || tune >= SPEAKER_TUNES) return;
    S.requests[tune]++;
    if (!S.running) return;
    pthread_mutex_lock(&lock);
    S.pending = (int)tune;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

void speaker_close(void)
{
    if (!S.running) return;
    pthread_mutex_lock(&lock);
    S.quit = true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(S.thread, NULL);
    S.running = false;
    board_link_want_tone(false);
}

void speaker_set_volume(int volume) { S.volume = volume < 1 ? 1 : volume > 100 ? 100 : volume; }

unsigned speaker_requests(SpeakerTune tune) { return (int)tune >= 0 && tune < SPEAKER_TUNES ? S.requests[tune] : 0; }

unsigned speaker_played(SpeakerTune tune)
{
    if ((int)tune < 0 || tune >= SPEAKER_TUNES) return 0;
    pthread_mutex_lock(&lock);
    unsigned n = S.played[tune];
    pthread_mutex_unlock(&lock);
    return n;
}

void speaker_set_time_scale(double scale) { S.scale = scale > 0 ? scale : 1; }

int speaker_tune_commands(SpeakerTune tune, char lines[][SPEAKER_LINE], int max)
{
    if ((int)tune < 0 || tune >= SPEAKER_TUNES) return 0;
    int n = 0;
    for (int i = 0; i < tunes[tune].count && n < max; i++)
        if (note_command(&tunes[tune], i, S.volume, lines[n], SPEAKER_LINE)) n++;
    return n;
}

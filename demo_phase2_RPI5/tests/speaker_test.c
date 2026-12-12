/* The speaker (visual_lab/board_io/speaker.c) with the board link (board_link.c), as the talk runs
 * them: this thread polls the link as the frame's thread does, the speaker's helper thread writes
 * TONE lines through it.
 * Part 1: this test is the input board behind a pseudo-terminal: it answers "?" with HELLO, keeps
 * the link LIVE with heartbeats and, as the 2026-12-09 firmware, answers each TONE with @TONE.
 *   - speaker = 0: no TONE line at all, not even the question;
 *   - the question "TONE OFF" after HELLO; once answered, each tune goes out as exactly its TONE
 *     lines, in order, about each note's length apart; a newer tune cuts one playing;
 *     speaker_close sends "TONE OFF";
 *   - a firmware that does not answer: nothing after the question, the tunes are dropped;
 *   - a board that falls silent: the tunes are dropped.
 * Part 2: control_board_fw's pty_board (the firmware's own command parser, ctl_logic.c): every
 * tune's lines reach plat_tone with their numbers and its @TONE answers come back; a game's
 * events in order (a new game, then the win) arrive as the two tunes. make check_speaker. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/board_io/speaker.h"
#include "../visual_lab/board_io/board_link.h"
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

#define MAX_LINES 256
typedef struct {
    char lines[MAX_LINES][48];
    double at[MAX_LINES];
    int count;
    char partial[256];
    size_t n;
} Lines;

static void lines_take(Lines *l, const char *bytes, size_t n, double now)
{
    for (size_t i = 0; i < n; i++) {
        char c = bytes[i];
        if (c == '\r' || c == '\n') {
            l->partial[l->n] = 0;
            if (l->n && l->count < MAX_LINES) {
                l->at[l->count] = now;
                snprintf(l->lines[l->count++], sizeof l->lines[0], "%s", l->partial);
            }
            l->n = 0;
        } else if (l->n + 1 < sizeof l->partial) l->partial[l->n++] = c;
    }
}

/* The lines from index `from` on that start with "TONE". */
static int tone_lines(const Lines *l, int from, const char *out[], int max)
{
    int k = 0;
    for (int i = from; i < l->count && k < max; i++)
        if (!strncmp(l->lines[i], "TONE", 4)) out[k++] = l->lines[i];
    return k;
}

/* ---- part 1: the board, played by this test ---------------------------------------------- */
typedef struct {
    int master;
    char slave[128];
    bool has_tone;                      /* answers TONE with @TONE (the 2026-12-09 firmware) */
    bool silent;                        /* says nothing at all (a board without power) */
    double next_hb;
    Lines got;                          /* what the Pi sent */
} Board;

static bool board_open(Board *b, bool has_tone)
{
    memset(b, 0, sizeof *b);
    b->has_tone = has_tone;
    b->master = posix_openpt(O_RDWR | O_NOCTTY);
    if (b->master < 0 || grantpt(b->master) || unlockpt(b->master) || !ptsname(b->master)) return false;
    snprintf(b->slave, sizeof b->slave, "%s", ptsname(b->master));
    fcntl(b->master, F_SETFL, fcntl(b->master, F_GETFL) | O_NONBLOCK);
    return true;
}

static void board_say(Board *b, const char *text)
{
    if (!b->silent && write(b->master, text, strlen(text)) < 0) printf("(the fake board could not write)\n");
}

static void board_step(Board *b, double now)
{
    char buffer[512];
    ssize_t got;
    while ((got = read(b->master, buffer, sizeof buffer)) > 0) {
        int before = b->got.count;
        lines_take(&b->got, buffer, (size_t)got, now);
        for (int i = before; i < b->got.count; i++) {
            const char *line = b->got.lines[i];
            if (!strcmp(line, "?")) board_say(b, "@HELLO ece453-ctl 2 F1 0\n@CBLINK 0\n");
            int hz = 0, ms = 0, vol = 75;
            if (b->has_tone && !strncmp(line, "TONE ", 5)) {
                char answer[64];
                if (sscanf(line, "TONE %d %d %d", &hz, &ms, &vol) < 2) hz = ms = vol = 0;
                snprintf(answer, sizeof answer, "@TONE 1000 %d %d %d\n", hz, ms, vol);
                board_say(b, answer);
            }
        }
    }
    if (now >= b->next_hb) {
        board_say(b, "@HB 1000 0 00 00 3 0 0\n");
        b->next_hb = now + 0.4;
    }
}

static Board *board;                    /* part 1's, while it runs */
static int pty_out = -1;                /* part 2: pty_board's standard output */
static Lines pty_lines;

/* The frame's thread for a while: the board link polled, the fake board or pty_board served. */
static void run_for(double seconds)
{
    for (double until = now_s() + seconds; now_s() < until;) {
        double now = now_s();
        board_link_poll(now);
        if (board) board_step(board, now);
        if (pty_out >= 0) {
            char buffer[512];
            ssize_t got;
            while ((got = read(pty_out, buffer, sizeof buffer)) > 0) lines_take(&pty_lines, buffer, (size_t)got, now);
        }
        usleep(1000);
    }
}

static bool run_until_state(int state, double seconds)
{
    for (double until = now_s() + seconds; now_s() < until;) {
        run_for(0.02);
        if (board_link_tone_state() == state) return true;
    }
    return false;
}

static double tune_seconds(SpeakerTune t, double scale)
{
    static const int total_ms[SPEAKER_TUNES] = {490, 1180, 1040, 490, 1190};
    return total_ms[t] / 1000.0 * scale;
}

/* The tune's lines arrived after `from`, exactly and in order. */
static void check_tune(const Lines *l, int from, SpeakerTune t, const char *when)
{
    char want[16][SPEAKER_LINE];
    int n = speaker_tune_commands(t, want, 16);
    const char *got[32];
    int k = tone_lines(l, from, got, 32);
    bool same = k == n;
    for (int i = 0; same && i < n; i++) same = !strcmp(got[i], want[i]);
    CHECK(same, "%s: %d TONE lines (%s ...), wanted %d (%s ...)", when, k, k ? got[0] : "-", n, n ? want[0] : "-");
}

static void part_fake_board(void)
{
    Board b;
    if (!board_open(&b, true)) { CHECK(false, "no pseudo-terminal"); return; }
    board = &b;
    setenv("LAB_BOARD_PORT", b.slave, 1);
    board_link_reset();
    speaker_set_time_scale(0.5);

    /* speaker = 0: not even the question */
    speaker_init(false);
    run_for(1.5);
    CHECK(board_link_state()->status == LAB_BOARD_LIVE, "the fake board is LIVE: %d", board_link_state()->status);
    unsigned asked = speaker_requests(SPEAKER_NEW_GAME);
    speaker_play(SPEAKER_NEW_GAME);
    run_for(0.4);
    const char *tones[64];
    CHECK(tone_lines(&b.got, 0, tones, 64) == 0, "speaker = 0: %d TONE lines", tone_lines(&b.got, 0, tones, 64));
    CHECK(speaker_requests(SPEAKER_NEW_GAME) == asked + 1, "speaker = 0: the request still counted");
    CHECK(board_link_tone_state() == 0, "speaker = 0: state %d", board_link_tone_state());

    /* on: the question, its answer, then the tunes */
    speaker_init(true);
    CHECK(run_until_state(1, 1.0), "the board's answer to the question: state %d", board_link_tone_state());
    int k = tone_lines(&b.got, 0, tones, 64);
    CHECK(k == 1 && !strcmp(tones[0], "TONE OFF"), "the question: %d lines, %s", k, k ? tones[0] : "-");
    for (int t = 0; t < SPEAKER_TUNES; t++) {
        int from = b.got.count;
        unsigned played = speaker_played((SpeakerTune)t);
        speaker_play((SpeakerTune)t);
        run_for(tune_seconds((SpeakerTune)t, 0.5) + 0.3);
        char when[48];
        snprintf(when, sizeof when, "tune %d", t);
        check_tune(&b.got, from, (SpeakerTune)t, when);
        CHECK(speaker_played((SpeakerTune)t) == played + 1, "tune %d counted as played", t);
        if (t == SPEAKER_NEW_GAME) {   /* 90, 90, 90 ms apart at half speed: 135 ms first to last */
            int first = -1, last = -1;
            for (int i = from; i < b.got.count; i++)
                if (!strncmp(b.got.lines[i], "TONE", 4)) { if (first < 0) first = i; last = i; }
            double span = first >= 0 ? b.got.at[last] - b.got.at[first] : -1;
            CHECK(span > 0.10 && span < 0.40, "the new game's notes, first to last: %.3f s", span);
        }
    }
    /* a newer tune cuts one playing: the loss's first note, then the new game's four */
    speaker_set_time_scale(1);
    int from = b.got.count;
    speaker_play(SPEAKER_LOSS);
    run_for(0.12);
    speaker_play(SPEAKER_NEW_GAME);
    run_for(0.9);
    k = tone_lines(&b.got, from, tones, 64);
    char want[8][SPEAKER_LINE];
    int n = speaker_tune_commands(SPEAKER_NEW_GAME, want, 8);
    bool cut = k == 1 + n && !strncmp(tones[0], "TONE 784 ", 9);
    for (int i = 0; cut && i < n; i++) cut = !strcmp(tones[1 + i], want[i]);
    CHECK(cut, "a cut tune: %d lines (%s, %s)", k, k > 0 ? tones[0] : "-", k > 1 ? tones[1] : "-");
    /* the end: TONE OFF */
    from = b.got.count;
    speaker_close();
    run_for(0.2);
    k = tone_lines(&b.got, from, tones, 64);
    CHECK(k == 1 && !strcmp(tones[0], "TONE OFF"), "speaker_close: %d lines, %s", k, k ? tones[0] : "-");
    board_link_close();
    close(b.master);

    /* a firmware without TONE: the question, then nothing; the tunes are dropped */
    if (!board_open(&b, false)) { CHECK(false, "no pseudo-terminal"); return; }
    setenv("LAB_BOARD_PORT", b.slave, 1);
    board_link_reset();
    speaker_set_time_scale(0.5);
    speaker_init(true);
    CHECK(run_until_state(-1, 3.5), "an old firmware is told: state %d", board_link_tone_state());
    unsigned played = speaker_played(SPEAKER_WIN);
    speaker_play(SPEAKER_WIN);
    run_for(0.8);
    k = tone_lines(&b.got, 0, tones, 64);
    CHECK(k == 1 && !strcmp(tones[0], "TONE OFF") && speaker_played(SPEAKER_WIN) == played,
          "an old firmware: %d TONE lines (%s)", k, k ? tones[k - 1] : "-");
    speaker_close();
    board_link_close();
    close(b.master);

    /* a board that falls silent: LIVE no more, the tunes dropped */
    if (!board_open(&b, true)) { CHECK(false, "no pseudo-terminal"); return; }
    setenv("LAB_BOARD_PORT", b.slave, 1);
    board_link_reset();
    speaker_init(true);
    CHECK(run_until_state(1, 2.0), "a fresh board answers: state %d", board_link_tone_state());
    b.silent = true;
    CHECK(run_until_state(0, 3.0), "a silent board: state %d", board_link_tone_state());
    from = b.got.count;
    played = speaker_played(SPEAKER_DRAW);
    speaker_play(SPEAKER_DRAW);
    run_for(0.6);
    CHECK(tone_lines(&b.got, from, tones, 64) == 0 && speaker_played(SPEAKER_DRAW) == played,
          "a silent board: %d TONE lines", tone_lines(&b.got, from, tones, 64));
    speaker_close();
    board_link_close();
    close(b.master);
    board = NULL;
}

/* ---- part 2: the firmware's logic (control_board_fw/test/pty_board.c) ---------------------- */
static void part_pty_board(void)
{
    const char *bin = getenv("SPEAKER_PTY_BOARD");
    if (!bin) bin = "../control_board_fw/build/host/pty_board";
    if (access(bin, X_OK)) {
        printf("speaker_test: part 2 skipped: no %s (make -C ../control_board_fw pty-board)\n", bin);
        return;
    }
    char link[256];
    snprintf(link, sizeof link, "%s/ece453-speaker-test-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    int out[2];
    if (pipe(out)) { CHECK(false, "no pipe"); return; }
    pid_t pid = fork();
    if (pid == 0) {
        dup2(out[1], 1);
        close(out[0]);
        execl(bin, bin, "--link", link, (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    pty_out = out[0];
    fcntl(pty_out, F_SETFL, fcntl(pty_out, F_GETFL) | O_NONBLOCK);
    memset(&pty_lines, 0, sizeof pty_lines);
    for (double until = now_s() + 3; now_s() < until && pty_lines.count == 0;) run_for(0.02);   /* its link's path */
    setenv("LAB_BOARD_PORT", link, 1);
    board_link_reset();
    speaker_set_time_scale(0.3);
    unsigned answers = board_link_tone_answers();
    speaker_init(true);
    CHECK(run_until_state(1, 4.0), "pty_board answers TONE: state %d", board_link_tone_state());
    /* a game: it starts, the visitor wins */
    int from = pty_lines.count;
    speaker_play(SPEAKER_NEW_GAME);
    run_for(tune_seconds(SPEAKER_NEW_GAME, 0.3) + 0.3);
    check_tune(&pty_lines, from, SPEAKER_NEW_GAME, "pty_board, a new game");
    from = pty_lines.count;
    speaker_play(SPEAKER_WIN);
    run_for(tune_seconds(SPEAKER_WIN, 0.3) + 0.3);
    check_tune(&pty_lines, from, SPEAKER_WIN, "pty_board, the win");
    char want[16][SPEAKER_LINE];
    unsigned lines = (unsigned)speaker_tune_commands(SPEAKER_NEW_GAME, want, 16) + (unsigned)speaker_tune_commands(SPEAKER_WIN, want, 16);
    CHECK(board_link_tone_answers() - answers == 1 + lines, "pty_board's @TONE answers: %u, wanted %u",
          board_link_tone_answers() - answers, 1 + lines);
    const char *tones[64];
    int k = tone_lines(&pty_lines, 0, tones, 64);
    CHECK(k > 0 && !strcmp(tones[0], "TONE 0 0 0"), "the question reached plat_tone as silence: %s", k ? tones[0] : "-");
    speaker_close();
    run_for(0.2);
    k = tone_lines(&pty_lines, 0, tones, 64);
    CHECK(k > 0 && !strcmp(tones[k - 1], "TONE 0 0 0"), "speaker_close silenced it: %s", k ? tones[k - 1] : "-");
    board_link_close();
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    close(pty_out);
    pty_out = -1;
}

int main(void)
{
    char lines[16][SPEAKER_LINE];
    int n = speaker_tune_commands(SPEAKER_NEW_GAME, lines, 16);
    CHECK(n == 4 && !strcmp(lines[0], "TONE 1047 120 75") && !strcmp(lines[3], "TONE 2093 220 75"),
          "the new game's lines: %d, %s ... %s", n, n ? lines[0] : "-", n > 3 ? lines[3] : "-");
    n = speaker_tune_commands(SPEAKER_DRAW, lines, 16);
    CHECK(n == 2 && !strcmp(lines[0], "TONE 1047 200 75"), "a rest is no line, and ends the legato: %d %s", n, n ? lines[0] : "-");
    part_fake_board();
    part_pty_board();
    printf("speaker_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

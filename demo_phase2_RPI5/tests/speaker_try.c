/* make speaker-try: the speaker's five tunes one after the other on the input board's speaker,
 * through visual_lab/board_io/board_link.c and speaker.c as the talk plays them, to hear them on
 * the Pi 5 (with the talk stopped: while it runs the talk holds the board's port). It polls the
 * board link as the talk's frame does, waits up to 5 s for the board's firmware to answer TONE,
 * then plays each tune. Exit 0: every tune went out; 1: the board never answered TONE (no board,
 * or a firmware from before 2026-12-09: flash board_fw/ece453-ctl.hex). */
#if !defined(_GNU_SOURCE) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE /* usleep */
#endif
#include "../visual_lab/board_io/board_link.h"
#include "../visual_lab/board_io/speaker.h"
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static void poll_for(double seconds)
{
    for (double until = now_s() + seconds; now_s() < until;) {
        board_link_poll(now_s());
        usleep(10000);
    }
}

int main(void)
{
    static const char *const names[SPEAKER_TUNES] = {"new game", "win", "loss", "draw", "time up"};
    speaker_init(true);
    for (double until = now_s() + 5; now_s() < until && board_link_tone_state() != 1;) poll_for(0.05);
    if (board_link_tone_state() != 1) {
        printf("speaker-try: the input board did not answer TONE (state %d): no board, or its firmware is older "
               "than 2026-12-09\n", board_link_tone_state());
        speaker_close();
        board_link_close();
        return 1;
    }
    for (int t = 0; t < SPEAKER_TUNES; t++) {
        printf("speaker-try: %s\n", names[t]);
        fflush(stdout);
        speaker_play((SpeakerTune)t);
        poll_for(2);
    }
    unsigned played = 0;
    for (int t = 0; t < SPEAKER_TUNES; t++) played += speaker_played((SpeakerTune)t);
    speaker_close();
    poll_for(0.1);
    board_link_close();
    printf("speaker-try: %u of %d tunes sent, %u @TONE answers\n", played, SPEAKER_TUNES, board_link_tone_answers());
    return played == SPEAKER_TUNES ? 0 : 1;
}

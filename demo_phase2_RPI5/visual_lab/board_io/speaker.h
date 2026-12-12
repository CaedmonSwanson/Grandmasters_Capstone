#ifndef LAB_SPEAKER_H
#define LAB_SPEAKER_H
/* The speaker on the input board: P9.6 of its PSoC 6 is the CTDAC, AC coupled into the TAS5441
 * amplifier (U600). Since 2026-12-09 the board's firmware (control_board_fw, ece453-ctl) sounds
 * it on "TONE <hz> <ms> <vol>" (protocol 2, PROTOCOL.txt) and answers each with @TONE. Until then
 * this module looked for a separate speaker board on its own KitProg3 port; there is none: the
 * speaker is wired to the input board.
 *
 * A tune is a few TONE lines, a fraction of a second each, written through the board link the
 * talk already holds (board_link_send_any_thread; the port is never opened a second time), from
 * a helper thread, so speaker_play never waits on the frame's thread. Tunes play only while the
 * input board is LIVE and its firmware has answered TONE (board_link_tone_state); otherwise each
 * is dropped with a log line. The state and every tune are logged ("Speaker: ...").
 *
 * No raylib, no graphics: tests/speaker_test.c runs it with the board link against a
 * pseudo-terminal (its own stand-in for the board, then control_board_fw's pty_board). */
#include <stdbool.h>

typedef enum {
    SPEAKER_NEW_GAME,   /* a game starts */
    SPEAKER_WIN,        /* the visitor won */
    SPEAKER_LOSS,       /* the bot won */
    SPEAKER_DRAW,
    SPEAKER_TIME_UP,    /* the visitor's clock ran out */
    SPEAKER_TUNES
} SpeakerTune;

#define SPEAKER_VOLUME 75   /* TONE's vol by default: percent of the amplifier's range (the firmware's default) */

/* Once at the start, after the board link's first poll or before it (the link is polled on the
 * frame's thread as usual). enabled false (config/talk.conf speaker = 0): nothing at all, not
 * even the question to the board. Otherwise the helper thread starts and the board link asks the
 * board "TONE OFF" after every HELLO. */
void speaker_init(bool enabled);
/* Hands a tune to the helper thread and returns: a newer tune replaces one not yet begun and
 * cuts one playing. Without speaker_init it only counts the request. */
void speaker_play(SpeakerTune tune);
/* At the end: "TONE OFF", the thread joined. speaker_init may follow. */
void speaker_close(void);
/* TONE's vol for the tunes, 1-100 (config/talk.conf speaker_volume; SPEAKER_VOLUME otherwise). */
void speaker_set_volume(int volume);

/* ---- tests ---------------------------------------------------------------------------- */
/* How often each tune was asked for since the program started. */
unsigned speaker_requests(SpeakerTune tune);
/* How often each tune's TONE lines all went out to the board. */
unsigned speaker_played(SpeakerTune tune);
/* The notes last this many times their length (tests: short); 1 at the start. */
void speaker_set_time_scale(double scale);
/* The TONE lines of a tune, as the board is sent them ("TONE 1047 120 75", ...; a rest sends
 * nothing). */
#define SPEAKER_LINE 32
int speaker_tune_commands(SpeakerTune tune, char lines[][SPEAKER_LINE], int max);
#endif

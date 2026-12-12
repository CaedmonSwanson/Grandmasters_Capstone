#ifndef LAB_PROFILE_H
#define LAB_PROFILE_H
#include <stdbool.h>
void lab_profile_start(const char *role);
/* phase: LAB_PHASE_* (0..3), the interlude between loops (show.h: title, video), a talk's page
 * slide, or the second display's player view (the talk, CONTRACT.md 5.15). */
enum { LAB_PROFILE_TITLE=4, LAB_PROFILE_VIDEO=5, LAB_PROFILE_PAGE=6, LAB_PROFILE_PLAYER=7, LAB_PROFILE_PHASES=8 };
void lab_profile_frame(int phase,double render_seconds,double frame_seconds);
void lab_profile_finish(void);
/* Live statistics for tools/crt.py: lab_profile_frame() also writes one sample
 * a second to a small file in RAM (see profile.c). A program may add context to
 * each sample as "key=value key=value" text; it only needs to do so when
 * lab_profile_note_due() says the next sample is about to be written. */
bool lab_profile_note_due(void);
void lab_profile_note(const char *format,...);
#endif

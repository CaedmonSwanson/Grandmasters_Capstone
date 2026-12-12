#ifndef LAB_OUTPUT_CONTROL_H
#define LAB_OUTPUT_CONTROL_H
/* Which adapter board this CRT drives (make swap_vga, config/vga.conf) and the
 * output curves (the CURVES window on the Pi 5, config/curves.conf), applied
 * to this display and, over the Ethernet link, to the other one.
 * The tables themselves: visual_lab/output_map.h. */
#include "output_map.h"
#include <stdbool.h>

enum { LAB_OUTPUT_THIS=0, LAB_OUTPUT_PEER=1 };
void lab_output_init(int role);                 /* LINK_ROLE_*; after lab_display_open */
void lab_output_frame(double now);              /* once a frame: swap requests, link messages, saving */
void lab_output_flush(void);                    /* at exit: curves not yet saved (or sent to the other display) now */
int lab_output_board(void);                     /* this display's board, LAB_BOARD_* */
/* The curves of this display, or (Pi 5) the master's copy of the other display's. */
const LabCurves *lab_output_curves(int target);
void lab_output_set_curves(int target,const LabCurves *curves); /* shown at once, saved a moment later */
/* Show a display without its curves (A/B comparison); not saved. */
void lab_output_set_bypass(int target,bool bypass);
bool lab_output_bypass(int target);
bool lab_output_peer_linked(void);              /* the other display is connected now */
const char *lab_output_peer_name(void);         /* its host name, "" when not linked */
/* SWAP BOARDS in the CURVES window: what make swap_vga does. This display takes the
 * other board and, over the link, the other display takes this one's. */
void lab_output_swap_boards(void);
int lab_output_peer_board(void);                /* the other display's board as it last said, or -1 */
/* The talk's video slide: both CRTs shown with their boards swapped (true) or as fitted (false), fitted
 * being each display's board when it started (its config/vga.conf then). In memory only: no vga.conf
 * is written for it. lab_output_force_end ends it: both show their boards as fitted again, and a
 * vga.conf that a swap (SWAP BOARDS, make swap_vga) rewrote says again what it said at start. The
 * master sends both to the other display over the link (again at a link-up). */
void lab_output_force_swap(bool swapped);
void lab_output_force_end(void);
int lab_output_shown_board(void);               /* the board whose encoding this display sends now */
int lab_output_fitted_board(void);              /* the board it had at start */
/* The last swap, whoever asked (the window, make swap_vga here, the other Pi):
 * "none", "applied", "sent" (waiting for the other Pi), "confirmed", "mismatch",
 * "unlinked", "from_peer"; *age: seconds since. */
const char *lab_output_swap_state(double *age);

/* A colour test (test_patterns.h) on both CRTs. While one runs this display shows it
 * through the board's encoding with no curves (bypass or not); the master sends it to
 * the other display over the link (again at every link-up) and ends it there too.
 * NULL or kind LAB_TEST_NONE ends it. Not saved: a restart shows the show again. */
#include "test_patterns.h"
void lab_output_set_test(const LabTest *test);
/* The test this display shows now, or NULL; *elapsed: seconds since it began here. */
const LabTest *lab_output_test(double *elapsed);
/* Secondary: Esc on its own keyboard asks the master to end the test on both. */
void lab_output_request_test_end(void);
#endif

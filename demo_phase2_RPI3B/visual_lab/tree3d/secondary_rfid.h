/* secondary_rfid.h - the second display's RFID view: a slice of the reader's field, with its graphs.
 *
 * The view draws an x/z section of the same field model the Pi 5 shows in 3D. The section is raw field
 * data (rfid_slice.h): while the Pi 5 streams it over the link, this display only uploads and colours it;
 * computing it here costs about 150 ms of the Pi 3B+'s render thread to start and much of every frame
 * after, so the view waits for the master's section whenever it can (rfid_secondary_source below). A held
 * or paused slide sends no new section; the last one then stays on screen, which is the same picture:
 * the same time and the same model. At start-up the program can draw the view once off screen
 * (rfid_secondary_warm, behind secondary.warm_views) so that its shaders are compiled before the first
 * take-over shows it.
 */
#ifndef ECE453_SECONDARY_RFID_H
#define ECE453_SECONDARY_RFID_H
#include "raylib.h"
#include <stdbool.h>
bool rfid_secondary_init(Font body,Font mono);
void rfid_secondary_set_delta_reference(double tesla);
/* Field section computed by the master and received over the link. While these
 * keep arriving the display does not run the field model itself. */
struct RfidSlice;
void rfid_secondary_set_slice(const struct RfidSlice *slice);
void rfid_secondary_set_linked(bool connected_to_master);
void rfid_secondary_draw(float wall_time,int width,int height,double playback);
/* Start-up, off screen (secondary.warm_views): the view drawn once as if linked, so no field model
 * starts, then each of its shader variants on a 2 x 2 quad, so that the first RFID frame of a take-over
 * finds them compiled. The caller binds the target; the view's state is left as it was. */
void rfid_secondary_warm(int width,int height);
void rfid_secondary_close(void);

/* The master is streaming if a section arrived this recently. */
#define RFID_SECONDARY_FRESH_SECONDS .5
/* While linked, a pause in the stream (the master waiting for its engine, or a busy frame) keeps the
 * last section this long before the view starts its own field model. */
#define RFID_SECONDARY_GRACE_SECONDS 5.0
/* Where this frame's field comes from. */
typedef enum {
    RFID_FIELD_STREAMED,  /* the master's newest section */
    RFID_FIELD_HELD,      /* the master holds its time still (playback 0): its last section stays */
    RFID_FIELD_WAIT,      /* a short pause in the stream: the last section, or nothing yet, for a moment */
    RFID_FIELD_LOCAL      /* computed here: no master, or a master silent too long */
} RfidFieldSource;
/* linked: connected to the master. streaming: a section arrived within RFID_SECONDARY_FRESH_SECONDS.
 * have_section: one has arrived since start-up. playback: the master's playback rate, 0 while its slide
 * is held or paused. unfed_seconds: how long no section has arrived. Pure: tests/rfid_hold_test.c. */
static inline RfidFieldSource rfid_secondary_source(bool linked,bool streaming,bool have_section,double playback,double unfed_seconds){
    if(streaming)return RFID_FIELD_STREAMED;
    if(!linked)return RFID_FIELD_LOCAL;
    if(have_section&&!(playback>0))return RFID_FIELD_HELD;
    /* joining mid-phase, the first section is a moment away; a stream that ran gets the grace */
    return unfed_seconds<(have_section?RFID_SECONDARY_GRACE_SECONDS:RFID_SECONDARY_FRESH_SECONDS)?RFID_FIELD_WAIT:RFID_FIELD_LOCAL;
}
#endif

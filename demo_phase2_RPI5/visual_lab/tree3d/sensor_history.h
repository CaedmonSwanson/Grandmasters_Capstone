#ifndef LAB_SENSOR_HISTORY_H
#define LAB_SENSOR_HISTORY_H
/* The secondary's own record of the live control board (presentation.h, LabBoardIO).
 *
 * Every STATE from the primary carries only the board's newest LAB_BOARD_EVENTS
 * events. This keeps the newest SENSOR_HISTORY_CAP of them for as long as the
 * program runs, across STATEs and across the show's phases, each event once (by
 * its sequence number), and it marks what this display could not see:
 *   SENSOR_GAP      events that never reached it (the sequence skipped: the link
 *                   was down, or more events came between two STATEs than one holds)
 *   SENSOR_RESTART  a new primary process (a new link session, or the sequence or
 *                   the primary's clock went back): its sequence starts again
 *   SENSOR_JOINED   the history starts after the primary's first event
 * Nothing is made up: an entry is an event as received, or one of these marks.
 *
 * Clocks. The primary stamps each line with its own clock when it arrives
 * (host_seconds); the board stamps each event with its microsecond counter
 * (board_us, 32 bits, wraps every 71.6 minutes); this display has a third clock.
 * Every entry gets t, the moment on THIS display's clock:
 *   - the primary's clock is mapped through the newest events: offset = the
 *     smallest (arrival here - host_seconds) seen, i.e. the fastest delivery, so
 *     no event is placed after the moment it reached this display. It creeps up
 *     slowly (SENSOR_CLOCK_CREEP) to follow the drift between the two Pis'
 *     crystals, and starts again when the primary restarts. It is learned only
 *     from LIVE states (a line within the last 2 s): events the primary still
 *     holds from a board that went quiet are not "now", and until a LIVE state
 *     has been seen their t is SENSOR_T_UNKNOWN (they are logged, not placed);
 *   - the primary reads the port once a frame and stamps every line it read with
 *     that frame's time (board_link_poll), so several lines share one host_seconds;
 *     board_us says exactly when each edge, write and press happened. Lines read
 *     together are spread back from that moment by the board's clock (when it says
 *     they are less than SENSOR_BURST_SECONDS apart), never after their arrival and
 *     never out of order. Across reads the primary's clock decides: the board's
 *     crystal may drift by a percent or two against the Pis', which matters over
 *     seconds, not within one read. (The screen's burst zoom and the log's spacing
 *     use board_us directly.)
 * Pure C (no raylib, no link code): tests/sensor_history_test.c checks it. */
#include <stdbool.h>
#include <stdint.h>
#include "presentation.h"

#define SENSOR_HISTORY_CAP 4096          /* entries kept (a power of two) */
#define SENSOR_CLOCK_CREEP 0.0005        /* s per s the clock offset may rise (two Pis' crystals: ~0.1 ms/s) */
#define SENSOR_BURST_SECONDS 0.25        /* lines of one read this close on the board's clock take its spacing */
#define SENSOR_T_UNKNOWN (-1e300)        /* t of an entry whose moment is not known */
enum { SENSOR_EVENT=0, SENSOR_JOINED, SENSOR_GAP, SENSOR_RESTART };

typedef struct {
    LabBoardEvent e;   /* the event as received; for a mark: zero, except seq = the first event after it */
    double t;          /* when it happened, on this display's clock (seconds), or SENSOR_T_UNKNOWN */
    double seen;       /* when it reached this display (this display's clock) */
    uint32_t missed;   /* GAP: events missed; JOINED: events the primary had before; RESTART: the new primary's events missed */
    uint8_t mark;      /* SENSOR_* */
} SensorEntry;

typedef struct {
    SensorEntry ring[SENSOR_HISTORY_CAP];
    uint32_t next,count;            /* ring index of the next entry; entries kept */
    uint64_t added;                 /* entries ever added */
    uint32_t last_seq;              /* newest event merged (0: none since the last restart) */
    uint64_t session;               /* the primary's link session (0: not known) */
    double last_host;               /* host_seconds of the newest event merged */
    bool started; double first_now,now; /* this display's clock at the first and at the newest ingest */
    bool have_offset; double offset,offset_at; /* this display's clock - the primary's */
    double last_t;                  /* t of the newest placed entry (t never goes back) */
    double line_host,line_local;    /* LabBoardIO.last_seconds and when it last changed here */
    bool sig_valid; uint32_t sig_seq,sig_count,sig_lines; int32_t sig_status; double sig_host,sig_last; /* the last board section seen */
    /* since this display started */
    uint64_t events,missed;
    uint32_t gaps,restarts,naks;
    uint32_t kinds[LAB_BEV_SENT+1];
    uint32_t presses[3],detents_up,detents_down;
    uint32_t i2c[8];                /* I2C writes to 0x20+n */
    uint32_t generation;            /* +1 whenever an entry is added */
} SensorHistory;

void sensor_history_reset(SensorHistory *h);
/* Once a frame, with the newest STATE's board section. session: the primary's link
 * session (0: unknown); now: this display's clock in seconds. Returns entries added. */
int sensor_history_ingest(SensorHistory *h,const LabBoardIO *b,uint64_t session,double now);
/* Entry i, 0 = the oldest kept, count-1 = the newest. */
static inline const SensorEntry *sensor_history_at(const SensorHistory *h,uint32_t i){
    return &h->ring[(h->next-h->count+i)&(SENSOR_HISTORY_CAP-1)];
}
static inline bool sensor_t_known(double t){return t>-1e299;}
/* Seconds since the primary last received a line from the board (-1: not known). */
double sensor_history_line_age(const SensorHistory *h);
#endif

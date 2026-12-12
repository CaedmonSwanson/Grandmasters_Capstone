#ifndef LAB_LINK_TIMELINE_H
#define LAB_LINK_TIMELINE_H
/* Secondary-side playback: turns occasional authoritative STATE messages into
 * a smooth per-frame LabSnapshot. The master owns the timeline; this only
 * extrapolates it between messages with a master-synchronised clock, slews
 * small errors, and snaps on real discontinuities (seek, reset, new turn).
 * Pure C: no sockets, no raylib. */
#include "link_proto.h"

#define LINK_EXTRAPOLATE_MAX 0.5  /* seconds a state may be extrapolated before the view holds */
#define LINK_SNAP_SECONDS 0.25    /* larger timeline errors are discontinuities, not jitter */
#define LINK_SLEW_GAIN 0.15       /* fraction of the remaining error removed per frame */

typedef struct {
    bool have;              /* at least one state accepted */
    LabSnapshot base;       /* newest authoritative state */
    LinkStateMeta meta;
    bool shown_valid;
    double shown;           /* timeline seconds presented on the last frame */
    double last_error;      /* target - prediction on the last frame, seconds */
    unsigned snaps,accepted,ignored;
} LinkPlayback;

void link_playback_reset(LinkPlayback *p);
/* False for a duplicate, older or out-of-order sequence from the same session. */
bool link_playback_accept(LinkPlayback *p,const LabSnapshot *state,const LinkStateMeta *meta);
/* master_now_us: local estimate of the master's monotonic clock.
 * dt: this display's frame time. Fills *out with the state to render now. */
void link_playback_sample(LinkPlayback *p,uint64_t master_now_us,double dt,LabSnapshot *out);

double link_playback_total(const LabSnapshot *s,const LinkStateMeta *m);
/* Seconds into the interlude at this master clock (both displays use it). */
double link_show_time(const LinkShow *s,uint64_t master_now_us);
/* The talk: the slide's clock at this master clock, for a page companion (both displays use it):
 * base_seconds + max(0, master_now_us - base_us) / 1e6 x rate; base_seconds while rate is not above 0.
 * The second display passes LinkFrame.master_us, the master link_now_us(). */
double link_second_time(const LabSecond *s,uint64_t master_now_us);
int link_playback_phase_at(const LabSnapshot *s,const LinkStateMeta *m,double time);
double link_playback_phase_start(const LabSnapshot *s,const LinkStateMeta *m,int phase);
#endif

/* The second display's clocks. The master sends a STATE about 30 times a second; this turns the
 * newest one into the snapshot to draw at each of the display's own frames: the timeline is
 * extrapolated on the master's clock (estimated from PING/PONG), small errors are slewed away and
 * real jumps (a seek, a new turn) are snapped to (link_playback_*).
 *
 * The interlude and the talk's slide carry their clock as a base and a rate instead, so both
 * displays compute the same time from the same master clock (link_show_time, link_second_time).
 * Pure C: no sockets, no raylib. */
#include "link_timeline.h"
#include <math.h>
#include <string.h>

static double duration(const LabSnapshot *s,const LinkStateMeta *m,int phase){
    return phase==LAB_PHASE_TREE?s->tree_duration:phase==LAB_PHASE_RFID?m->rfid_seconds:phase==LAB_PHASE_SCAN?m->scan_seconds:m->system_seconds;
}
double link_playback_phase_start(const LabSnapshot *s,const LinkStateMeta *m,int phase){
    double start=0;for(int i=0;i<phase&&i<LAB_PHASE_SYSTEM;i++)start+=duration(s,m,i);return start;
}
double link_playback_total(const LabSnapshot *s,const LinkStateMeta *m){
    return link_playback_phase_start(s,m,LAB_PHASE_SYSTEM)+m->system_seconds;
}
int link_playback_phase_at(const LabSnapshot *s,const LinkStateMeta *m,double time){
    for(int phase=LAB_PHASE_TREE;phase<LAB_PHASE_SYSTEM;phase++)if(time<link_playback_phase_start(s,m,phase+1))return phase;
    return LAB_PHASE_SYSTEM;
}
void link_playback_reset(LinkPlayback *p){memset(p,0,sizeof(*p));}
double link_show_time(const LinkShow *s,uint64_t master_now_us){
    double elapsed=((double)master_now_us-(double)s->base_us)/1e6;
    if(!(s->rate>0))return s->base_seconds;
    return s->base_seconds+(elapsed>0?elapsed:0)*s->rate;
}
double link_second_time(const LabSecond *s,uint64_t master_now_us){
    double elapsed=((double)master_now_us-(double)s->base_us)/1e6;
    if(!(s->rate>0))return s->base_seconds;
    return s->base_seconds+(elapsed>0?elapsed:0)*s->rate;
}

bool link_playback_accept(LinkPlayback *p,const LabSnapshot *state,const LinkStateMeta *meta){
    bool same_session=p->have&&meta->session==p->meta.session;
    if(same_session&&(int32_t)(meta->seq-p->meta.seq)<=0){p->ignored++;return false;}
    if(!same_session||meta->epoch!=p->meta.epoch)p->shown_valid=false;
    else if(p->shown_valid){
        /* The live tree can gain or lose a depth while a later phase plays. That
         * moves every later phase on the global axis without moving it locally,
         * so carry the presented position across in (phase, phase-time) terms. */
        int phase=link_playback_phase_at(&p->base,&p->meta,p->shown);
        double local=p->shown-link_playback_phase_start(&p->base,&p->meta,phase);
        double limit=duration(state,meta,phase);
        if(local>limit)local=limit;
        p->shown=link_playback_phase_start(state,meta,phase)+local;
    }
    p->base=*state;p->meta=*meta;p->have=true;p->accepted++;return true;
}

void link_playback_sample(LinkPlayback *p,uint64_t master_now_us,double dt,LabSnapshot *out){
    if(!p->have){memset(out,0,sizeof(*out));return;}
    const LabSnapshot *b=&p->base;const LinkStateMeta *m=&p->meta;
    double rate=b->playback_rate>0?b->playback_rate:0;
    double age=((double)master_now_us-(double)m->master_us)/1e6;
    if(!(age>0))age=0;
    bool held=age>=LINK_EXTRAPOLATE_MAX; /* the master has gone quiet: hold, do not run on */
    if(held)age=LINK_EXTRAPOLATE_MAX;
    /* Only the master wraps the playlist: wrapping starts the next chess turn. */
    double end=link_playback_total(b,m)-1e-4,target=b->time+age*rate;
    if(target>end)target=end;
    if(!p->shown_valid){p->shown=target;p->shown_valid=true;p->last_error=0;p->snaps++;}
    else if(rate<=0){p->last_error=target-p->shown;p->shown=target;} /* paused or waiting: sit exactly on the master's time */
    else{
        if(!(dt>0))dt=0;
        if(dt>.1)dt=.1;
        double predicted=p->shown+dt*rate,error=target-predicted;p->last_error=error;
        if(fabs(error)>LINK_SNAP_SECONDS){p->shown=target;p->snaps++;}
        else{
            double next=predicted+error*LINK_SLEW_GAIN;
            if(next<p->shown)next=p->shown; /* never step backwards while playing */
            if((held||target>=end)&&next>target)next=p->shown>target?p->shown:target;
            p->shown=next;
        }
    }
    if(p->shown>end)p->shown=end;
    if(p->shown<0)p->shown=0;
    *out=*b;out->time=p->shown;out->phase=link_playback_phase_at(b,m,p->shown);
    out->phase_time=p->shown-link_playback_phase_start(b,m,out->phase);
    /* Same derivation as the master's snapshot_at(). A recording on the master
     * (replay or, later, live UART data) is authoritative and is not re-modelled. */
    if(out->phase>=LAB_PHASE_SCAN){
        if(!b->acquisition.recording){
            acq_snapshot(out->final_board,out->phase==LAB_PHASE_SCAN?out->phase_time-5:15,&out->acquisition);
            out->scan_index=out->acquisition.completed;
        }
    }else{memset(&out->acquisition,0,sizeof(out->acquisition));out->scan_index=0;}
    memset(&out->vga,0,sizeof(out->vga));
}

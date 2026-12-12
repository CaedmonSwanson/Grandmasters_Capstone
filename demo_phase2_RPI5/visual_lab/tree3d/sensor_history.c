#include "sensor_history.h"
#include <math.h>
#include <string.h>

void sensor_history_reset(SensorHistory *h){memset(h,0,sizeof(*h));h->last_t=SENSOR_T_UNKNOWN;}

static SensorEntry *push(SensorHistory *h){
    SensorEntry *x=&h->ring[h->next];
    h->next=(h->next+1)&(SENSOR_HISTORY_CAP-1);
    if(h->count<SENSOR_HISTORY_CAP)h->count++;
    h->added++;h->generation++;
    memset(x,0,sizeof(*x));
    return x;
}
/* A sample of (this display's clock - the primary's): an arrival here minus the
 * primary's stamp. The smallest one is the fastest delivery. */
static void offer(SensorHistory *h,double candidate){
    if(!isfinite(candidate))return;
    if(!h->have_offset||candidate<h->offset){h->offset=candidate;h->have_offset=true;}
}
/* When the new events events[first..n-1] happened on this display's clock (see
 * sensor_history.h): each at most its arrival here; lines the primary read in one
 * frame (one host_seconds) spread back from that moment by the board's clock; all
 * in order after what is already placed. */
static void place(SensorHistory *h,const LabBoardEvent *ev,uint32_t first,uint32_t n,double *t){
    if(!h->have_offset){for(uint32_t i=first;i<n;i++)t[i]=SENSOR_T_UNKNOWN;return;}
    int newest=-1; /* the newest board line of the current read */
    for(int i=(int)n-1;i>=(int)first;i--){
        t[i]=ev[i].host_seconds+h->offset;
        if(ev[i].kind==LAB_BEV_SENT)continue; /* a command from the Pi carries no board time */
        if(newest<0||ev[newest].host_seconds!=ev[i].host_seconds){newest=i;continue;}
        double db=(int32_t)(ev[newest].board_us-ev[i].board_us)/1e6;
        if(db>=0&&db<SENSOR_BURST_SECONDS)t[i]=t[newest]-db;
    }
    double at_least=h->last_t;
    for(uint32_t i=first;i<n;i++){if(t[i]<at_least)t[i]=at_least;at_least=t[i];}
    h->last_t=at_least;
}
static void count(SensorHistory *h,const LabBoardEvent *e){
    h->events++;
    if(e->kind<=LAB_BEV_SENT)h->kinds[e->kind]++;
    if(e->kind==LAB_BEV_BUTTON&&e->b&&e->a<3)h->presses[e->a]++;
    if(e->kind==LAB_BEV_DETENT){if(e->a==1)h->detents_up++;else if(e->a==2)h->detents_down++;}
    if(e->kind==LAB_BEV_I2C){if(e->a>=0x20&&e->a<0x28)h->i2c[e->a-0x20]++;if(!e->c)h->naks++;}
}
static void add_mark(SensorHistory *h,int kind,uint32_t missed,uint32_t seq,double t){
    SensorEntry *m=push(h);m->mark=(uint8_t)kind;m->missed=missed;m->e.seq=seq;m->t=t;m->seen=h->now;
    if(kind==SENSOR_GAP){h->gaps++;h->missed+=missed;}
    if(kind==SENSOR_RESTART)h->missed+=missed;
}

int sensor_history_ingest(SensorHistory *h,const LabBoardIO *b,uint64_t session,double now){
    if(!h->started){h->started=true;h->first_now=now;h->offset_at=now;if(!h->added)h->last_t=SENSOR_T_UNKNOWN;}
    if(h->have_offset&&now>h->offset_at)h->offset+=(now-h->offset_at)*SENSOR_CLOCK_CREEP; /* follow drift */
    h->offset_at=now;h->now=now;
    bool live=b->status==LAB_BOARD_LIVE; /* the newest line is at most 2 s old: its stamp says "now" */
    uint32_t n=b->count>LAB_BOARD_EVENTS?LAB_BOARD_EVENTS:b->count;
    while(n&&!b->events[n-1].seq)n--; /* seq 0: no event */
    const LabBoardEvent *newest=n?&b->events[n-1]:NULL;
    /* A new primary process: another link session, or its sequence or clock went back.
     * After a reconnect the link names the new session before the new primary's first
     * STATE replaces the last one of the old: a session change counts once the board
     * section itself has changed. */
    uint32_t sig_seq=newest?newest->seq:0;double sig_host=newest?newest->host_seconds:0;
    bool same=h->sig_valid&&sig_seq==h->sig_seq&&sig_host==h->sig_host&&n==h->sig_count&&
              b->last_seconds==h->sig_last&&b->lines==h->sig_lines&&b->status==h->sig_status;
    h->sig_valid=true;h->sig_seq=sig_seq;h->sig_host=sig_host;h->sig_count=n;h->sig_last=b->last_seconds;h->sig_lines=b->lines;h->sig_status=b->status;
    bool restart=(session&&h->session&&session!=h->session&&!same)||
                 (newest&&h->last_seq&&(newest->seq<h->last_seq||newest->host_seconds<h->last_host-1.0));
    if(session&&(!h->session||!same))h->session=session;
    int added=0,pending=0;uint32_t pending_missed=0;
    if(restart){
        h->restarts++;h->last_seq=0;h->last_host=0;h->have_offset=false;h->line_host=0;
        pending=SENSOR_RESTART;
    }
    if(b->last_seconds>0&&b->last_seconds!=h->line_host){
        h->line_host=b->last_seconds;h->line_local=now;
        if(live)offer(h,now-b->last_seconds);
    }
    uint32_t first=0;
    while(first<n&&(!b->events[first].seq||b->events[first].seq<=h->last_seq))first++;
    if(first>=n){ /* nothing new: a restart is still worth its mark */
        if(pending){add_mark(h,pending,0,0,h->have_offset?(now>h->last_t?now:h->last_t):SENSOR_T_UNKNOWN);added++;}
        return added;
    }
    if(live)offer(h,now-newest->host_seconds);
    double t[LAB_BOARD_EVENTS];place(h,b->events,first,n,t);
    const LabBoardEvent *f=&b->events[first];
    if(pending)pending_missed=f->seq>1?f->seq-1:0;
    else if(!h->events&&!h->last_seq&&f->seq>1){pending=SENSOR_JOINED;pending_missed=f->seq-1;}
    for(uint32_t i=first;i<n;i++){
        const LabBoardEvent *e=&b->events[i];
        if(!e->seq||e->seq<=h->last_seq)continue; /* out of order within one STATE: already have it */
        if(!pending&&h->last_seq&&e->seq>h->last_seq+1){pending=SENSOR_GAP;pending_missed=e->seq-h->last_seq-1;}
        if(pending){add_mark(h,pending,pending_missed,e->seq,t[i]);added++;pending=0;}
        SensorEntry *x=push(h);x->e=*e;x->t=t[i];x->seen=now;added++;
        count(h,e);h->last_seq=e->seq;h->last_host=e->host_seconds;
    }
    return added;
}

double sensor_history_line_age(const SensorHistory *h){
    if(!(h->line_host>0)||!h->have_offset)return -1;
    double age=h->now-(h->line_host+h->offset);
    return age>0?age:0;
}

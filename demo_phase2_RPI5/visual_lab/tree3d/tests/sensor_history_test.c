/* Headless checks of the secondary's control board history (sensor_history.c):
 * every event once, gaps and restarts marked with the right counts, times on this
 * display's clock with the board's own spacing inside bursts, a wrapping board
 * clock, a board that went quiet before this display started, overflow.
 * The board is the test-only stand-in in board_synth.h. Build and run: make check_sensor_history */
#include "board_synth.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures,checks;
#define CHECK(condition,...) do{checks++;if(!(condition)){failures++;printf("FAIL %s:%d: ",__FILE__,__LINE__);printf(__VA_ARGS__);printf("\n");}}while(0)
static SensorHistory history;

static uint32_t marks(const SensorHistory *h,int kind,uint32_t *missed){
    uint32_t n=0,m=0;
    for(uint32_t i=0;i<h->count;i++){const SensorEntry *x=sensor_history_at(h,i);if(x->mark==kind){n++;m+=x->missed;}}
    if(missed)*missed=m;return n;
}
/* Every event of the stand-in's numbering appears at most once, in order. */
static bool unique_in_order(const SensorHistory *h){
    uint32_t last=0;
    for(uint32_t i=0;i<h->count;i++){const SensorEntry *x=sensor_history_at(h,i);
        if(x->mark==SENSOR_RESTART){last=0;continue;}
        if(x->mark)continue;
        if(x->e.seq<=last)return false;last=x->e.seq;}
    return true;
}
static bool times_in_order(const SensorHistory *h){
    double last=-1e300;
    for(uint32_t i=0;i<h->count;i++){const SensorEntry *x=sensor_history_at(h,i);if(!sensor_t_known(x->t))continue;if(x->t<last)return false;last=x->t;}
    return true;
}

static void test_dedupe_and_join(void){
    SynRun r;synrun_init(&r,&history,1e9,500,-300); /* this display's clock = the primary's - 800 s */
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.1,0);
    r.have_state=0;r.link_up=0;synrun_until(&r,8); /* this display starts late: over 24 events have passed */
    r.link_up=1;synrun_until(&r,10);
    uint32_t joined_missed=0;
    CHECK(marks(&history,SENSOR_JOINED,&joined_missed)==1&&joined_missed>0,"a late start is marked JOINED with the primary's earlier events (%u)",joined_missed);
    for(int k=0;k<20;k++)syn_turn(&r.syn,10.1+k*.07,1,.06);
    synrun_until(&r,13);
    CHECK(unique_in_order(&history),"each event once, in order");
    CHECK(history.last_seq==r.syn.seq,"the history holds the newest event (%u of %u)",history.last_seq,r.syn.seq);
    uint32_t gaps=marks(&history,SENSOR_GAP,NULL);
    CHECK(gaps==0&&history.missed==0,"no gap when every STATE arrives (gaps %u, missed %llu)",gaps,(unsigned long long)history.missed);
    CHECK(history.events+joined_missed==r.syn.seq,"events + joined = the primary's count (%llu + %u vs %u)",(unsigned long long)history.events,joined_missed,r.syn.seq);
    CHECK(history.detents_up==20,"20 detents counted (%u)",history.detents_up);
    /* The same STATE again adds nothing. */
    uint64_t before=history.added;sensor_history_ingest(&history,&r.state,r.session,synrun_now(&r));
    CHECK(history.added==before,"a repeated STATE adds nothing");
    CHECK(times_in_order(&history),"times never go back");
}

static void test_gap(void){
    SynRun r;synrun_init(&r,&history,5e8,1000,20);
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.1,100);synrun_until(&r,2);
    uint32_t before_seq=history.last_seq;
    r.link_up=0; /* the cable is out while the dial spins: more than one STATE's worth */
    for(int k=0;k<12;k++)syn_turn(&r.syn,2.1+k*.08,-1,.06);
    synrun_until(&r,4);
    r.link_up=1;synrun_until(&r,5);
    uint32_t missed=0;uint32_t gaps=marks(&history,SENSOR_GAP,&missed);
    CHECK(gaps==1,"one gap marked (%u)",gaps);
    /* The first event after the gap is the oldest the first STATE after it holds. */
    const SensorEntry *gap=NULL;for(uint32_t i=0;i<history.count;i++)if(sensor_history_at(&history,i)->mark==SENSOR_GAP)gap=sensor_history_at(&history,i);
    CHECK(gap&&gap->missed>24&&gap->missed==gap->e.seq-before_seq-1,"the gap counts exactly the events never seen (%u, next seq %u, before %u)",gap?gap->missed:0,gap?gap->e.seq:0,before_seq);
    CHECK(history.events+missed==r.syn.seq,"events + missed = everything the primary numbered (%llu + %u vs %u)",(unsigned long long)history.events,missed,r.syn.seq);
    CHECK(unique_in_order(&history)&&times_in_order(&history),"still once each and in order");
}

static void test_restart(void){
    SynRun r;synrun_init(&r,&history,7e8,2000,-50);
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.1,42);synrun_until(&r,3);
    for(int k=0;k<5;k++)syn_turn(&r.syn,3.1+k*.1,1,.06);
    synrun_until(&r,4);
    uint32_t old_seq=history.last_seq;
    syn_restart_primary(&r.syn,4);r.session=0x2222; /* a new primary process */
    synrun_until(&r,7);
    CHECK(marks(&history,SENSOR_RESTART,NULL)==1&&history.restarts==1,"a new session is one RESTART mark");
    CHECK(history.last_seq==r.syn.seq&&history.last_seq<old_seq+100,"the new numbering is followed (%u, old %u)",history.last_seq,old_seq);
    CHECK(unique_in_order(&history)&&times_in_order(&history),"once each per process, times in order");
    /* The new primary's clock starts near 0: its events still land at this display's now. */
    const SensorEntry *last=sensor_history_at(&history,history.count-1);
    CHECK(sensor_t_known(last->t)&&fabs(last->t-synrun_now(&r))<.6,"after the restart events are placed on this clock (%.3f vs now %.3f)",last->t,synrun_now(&r));
    /* Without session numbers: the sequence going back says the same. */
    SynRun q;synrun_init(&q,&history,7e8,2000,-50);q.session=0;
    syn_open_port(&q.syn,"/dev/ttyACM0");syn_power_on(&q.syn,.1,1);synrun_until(&q,5);
    syn_restart_primary(&q.syn,5);synrun_until(&q,8);
    CHECK(marks(&history,SENSOR_RESTART,NULL)==1,"the sequence going back is a RESTART without session numbers");
}

static void test_clock(void){
    /* The board's clock wraps 1.5 s in; the true offset is known. */
    double board_base=4294967296.0-1.5e6,host_base=123.0,local_offset=-77.0;
    SynRun r;synrun_init(&r,&history,board_base,host_base,local_offset);
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.05,7);synrun_until(&r,1.2);
    /* edges at start + period/4 * k: 1.4975 (before the wrap) and 1.5075 (after) reach the
     * primary in the same frame of its own */
    double start=1.4875,period=.04;syn_turn(&r.syn,start,1,period);
    for(int k=0;k<30;k++)syn_turn(&r.syn,1.6+k*.035,k%5?1:-1,.03); /* and a fast spin */
    synrun_until(&r,4);
    const SensorEntry *prev=NULL;double worst_same=0,worst_across=0,late=0;int same=0,exact=0,wrapped_same=0,edges=0;
    for(uint32_t i=0;i<history.count;i++){const SensorEntry *x=sensor_history_at(&history,i);
        if(x->mark||x->e.kind==LAB_BEV_SENT)continue;
        CHECK(x->t<=x->seen+1e-9,"never placed after it reached this display (#%u)",x->e.seq);
        if(x->e.kind==LAB_BEV_ENC&&++edges<=4){double truth=start+period/4*edges+local_offset;if(x->t-truth>late)late=x->t-truth;
            CHECK(x->t>=truth-1e-9,"never placed before it happened (edge %d: %.6f vs %.6f)",edges,x->t,truth);}
        if(prev){
            double board=(int32_t)(x->e.board_us-prev->e.board_us)/1e6,d=fabs((x->t-prev->t)-board);
            if(x->e.host_seconds==prev->e.host_seconds){same++;exact+=d<2e-6;if(d>worst_same)worst_same=d;if(x->e.board_us<prev->e.board_us&&d<2e-6)wrapped_same++;}
            else if(d>worst_across)worst_across=d;
        }
        prev=x;
    }
    /* Exact unless the clock offset just stepped down (a faster delivery) and the order rule
     * held the oldest line of the read back: a few ms, far below a pixel of the 20 s strip. */
    CHECK(same>20&&exact>=same*9/10&&worst_same<.01,"lines the primary read in one frame keep the board's spacing (%d of %d exact, worst %.1f ms)",exact,same,worst_same*1e3);
    CHECK(wrapped_same>=1,"including across the board clock's wrap (%d)",wrapped_same);
    /* Across reads the primary's stamps decide; a line that waited in the UART behind a burst
     * (the start-up writes: ~35 ms) arrives that much late. About a pixel of the 20 s strip. */
    CHECK(worst_across<.05,"across reads the spacing is off by at most the UART's queue and a primary frame (%.1f ms)",worst_across*1e3);
    CHECK(late>=0&&late<.05,"placed at most a delivery after it happened (%.1f ms)",late*1e3);
    double true_offset=local_offset-host_base;
    CHECK(history.have_offset&&history.offset>=true_offset-1e-9&&history.offset<true_offset+.04,"the clock offset is the fastest delivery (%.4f vs %.4f)",history.offset,true_offset);
    CHECK(times_in_order(&history),"times never go back");
    double age=sensor_history_line_age(&history);
    CHECK(age>=0&&age<.6,"line age with heartbeats (%.3f s)",age);
    r.syn.powered=0;synrun_until(&r,7.5);
    age=sensor_history_line_age(&history);
    CHECK(r.state.status==LAB_BOARD_PORT&&age>3&&age<4,"a quiet board: PORT and the age grows (%.2f s)",age);
}

static void test_quiet_before_start(void){
    /* The board talked, went quiet, and only then this display started: the primary still
     * holds its events, but nothing says how long ago they were. */
    SynRun r;synrun_init(&r,&history,1e8,10,5);
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.1,5);
    r.link_up=0;synrun_until(&r,2);r.syn.powered=0;synrun_until(&r,9);
    r.link_up=1;synrun_until(&r,10);
    CHECK(history.count>0&&r.state.status==LAB_BOARD_PORT,"the held events are logged (%u)",history.count);
    bool any_known=false;for(uint32_t i=0;i<history.count;i++)if(sensor_t_known(sensor_history_at(&history,i)->t)&&!sensor_history_at(&history,i)->mark)any_known=true;
    CHECK(!any_known,"but not placed on the clock: their moment is unknown");
    r.syn.powered=1;syn_power_on(&r.syn,10.2,5);synrun_until(&r,12);
    const SensorEntry *last=sensor_history_at(&history,history.count-1);
    CHECK(sensor_t_known(last->t)&&fabs(last->t-synrun_now(&r))<.6,"once LIVE, new events are placed (%.3f vs %.3f)",last->t,synrun_now(&r));
}

static void test_overflow(void){
    SynRun r;synrun_init(&r,&history,3e9,0,0);
    syn_open_port(&r.syn,"/dev/ttyACM0");syn_power_on(&r.syn,.1,0);
    double t=.5;for(int k=0;k<700;k++){t=syn_turn(&r.syn,t+.01,k%3?1:-1,.02);if(k%20==19)synrun_until(&r,t);}
    synrun_until(&r,t+1);
    CHECK(history.count==SENSOR_HISTORY_CAP&&history.added>SENSOR_HISTORY_CAP,"the ring keeps the newest %d (added %llu)",SENSOR_HISTORY_CAP,(unsigned long long)history.added);
    CHECK(unique_in_order(&history)&&times_in_order(&history),"still once each and in order after wrapping the ring");
    CHECK(sensor_history_at(&history,history.count-1)->e.seq==r.syn.seq,"the newest is last");
    uint32_t missed=0;marks(&history,SENSOR_GAP,&missed);
    CHECK(history.events+missed==r.syn.seq,"nothing lost unmarked under load (%llu + %u vs %u)",(unsigned long long)history.events,missed,r.syn.seq);
}

int main(void){
    test_dedupe_and_join();
    test_gap();
    test_restart();
    test_clock();
    test_quiet_before_start();
    test_overflow();
    printf("%s: %d of %d checks passed\n",failures?"FAIL":"PASS",checks-failures,checks);
    return failures?1:0;
}

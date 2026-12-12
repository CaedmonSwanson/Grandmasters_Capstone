/* Reduced, prescribed-current coupled-loop model. See PHYSICS_NOTES.txt.
 * This is not a PCB full-wave solver or an NTAG transistor/rectifier model. */
#include "rfid_physics.h"
#include <math.h>
#include <string.h>
#include <float.h>
#include <stdio.h>

#define PI 3.1415926535897932384626433832795
#define TAU (2.0*PI)
#define MAX_SEGMENTS 720
#define MAX_EDGES 1800
static RfpParameters p;
static RfidModel protocol;
static bool ready;
static bool timeline_ready;
typedef struct { RfpVec3 mid,dl; unsigned source; } Segment;
static Segment segments[MAX_SEGMENTS];
static int segment_count;
typedef struct { double t,change; } Edge;
static Edge tx_edges[100],switch_edges[MAX_EDGES],gate_edges[400];
static int tx_count,switch_count,gate_count;
static double tx_change_sum[101]; /* tx_change_sum[k]: the changes of tx_edges[0..k) added in order (whole numbers) */
static RfpPhasor off_ph,on_ph;
static RfpComplex delta_direction;
static RfpPreparedFrame cached_frame;
static double cached_time=-DBL_MAX;

static RfpVec3 vec(double x,double y,double z){return(RfpVec3){x,y,z};}
static RfpVec3 add(RfpVec3 a,RfpVec3 b){return vec(a.x+b.x,a.y+b.y,a.z+b.z);}
static RfpVec3 sub(RfpVec3 a,RfpVec3 b){return vec(a.x-b.x,a.y-b.y,a.z-b.z);}
static RfpVec3 scale(RfpVec3 a,double s){return vec(a.x*s,a.y*s,a.z*s);}
static double dot(RfpVec3 a,RfpVec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static RfpVec3 cross(RfpVec3 a,RfpVec3 b){return vec(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x);}
static double norm(RfpVec3 a){return sqrt(dot(a,a));}
static RfpComplex cx(double a,double b){return(RfpComplex){a,b};}
static RfpComplex ca(RfpComplex a,RfpComplex b){return cx(a.re+b.re,a.im+b.im);}
static RfpComplex cs(RfpComplex a,RfpComplex b){return cx(a.re-b.re,a.im-b.im);}
static RfpComplex cm(RfpComplex a,RfpComplex b){return cx(a.re*b.re-a.im*b.im,a.re*b.im+a.im*b.re);}
static RfpComplex ck(RfpComplex a,double b){return cx(a.re*b,a.im*b);}
static RfpComplex cd(RfpComplex a,RfpComplex b){double d=b.re*b.re+b.im*b.im;return cx((a.re*b.re+a.im*b.im)/d,(a.im*b.re-a.re*b.im)/d);}
static double abs2(RfpComplex a){return a.re*a.re+a.im*a.im;}
static double real_at(RfpComplex a,double c,double s){return a.re*c-a.im*s;}
static double clamp(double x,double a,double b){return x<a?a:x>b?b:x;}

static void line(RfpVec3 a,RfpVec3 b,unsigned source,int pieces){
    RfpVec3 dl=scale(sub(b,a),1.0/pieces);
    for(int i=0;i<pieces&&segment_count<MAX_SEGMENTS;i++)segments[segment_count++]=(Segment){add(a,scale(dl,i+.5)),dl,source};
}
static void geometry(void){
    segment_count=0;
    for(int j=0;j<p.reader_turns;j++){
        double r=p.reader_outer_m*.5-j*p.reader_turn_pitch_m;
        RfpVec3 q[]={vec(-r,-r,0),vec(r,-r,0),vec(r,r,0),vec(-r,r,0)};
        for(int k=0;k<4;k++)line(q[k],q[(k+1)%4],0,16);
    }
    for(int j=0;j<p.tag_turns;j++){
        double r=p.tag_outer_radius_m-j*p.tag_turn_pitch_m;
        for(int k=0;k<80;k++){
            double a=TAU*k/80,b=TAU*(k+1)/80;
            line(vec(r*cos(a),r*sin(a),p.tag_height_m),vec(r*cos(b),r*sin(b),p.tag_height_m),1,1);
        }
    }
    double m=0,min_distance=DBL_MAX;
    for(int i=0;i<segment_count;i++)if(segments[i].source==0)
        for(int j=0;j<segment_count;j++)if(segments[j].source==1){
            double r=norm(sub(segments[i].mid,segments[j].mid));
            m+=dot(segments[i].dl,segments[j].dl)/r;
            if(r<min_distance)min_distance=r;
        }
    p.mutual_h=RFP_MU0/(4*PI)*m;
    p.coupling_k=p.mutual_h/sqrt(p.reader_l_h*p.tag_l_h);
    p.coupling_delay_s=min_distance/RFP_C;
}
RfpPhasor rfp_phasor(double resistance){
    double w=TAU*p.carrier_hz,wm=w*p.mutual_h;
    RfpComplex zc=cd(cx(1,0),cx(1/resistance,w*p.tag_c_f));
    RfpComplex z2=ca(cx(p.tag_r_ohm,w*p.tag_l_h),zc);
    RfpComplex z1=cx(p.reader_r_ohm,w*p.reader_l_h-1/(w*p.reader_c_f));
    RfpPhasor r={0};r.reflected_ohm=cd(cx(wm*wm,0),z2);r.input_ohm=ca(z1,r.reflected_ohm);
    r.reader_a=cd(cx(p.source_peak_v,0),r.input_ohm);
    r.tag_a=cd(cm(cx(0,-wm),r.reader_a),z2);
    r.tag_terminal_v=cm(r.tag_a,zc);
    r.input_w=.5*p.source_peak_v*r.reader_a.re;
    r.reader_loss_w=.5*abs2(r.reader_a)*p.reader_r_ohm;
    r.tag_coil_loss_w=.5*abs2(r.tag_a)*p.tag_r_ohm;
    r.tag_load_w=.5*abs2(r.tag_terminal_v)/resistance;
    return r;
}
/* Endpoint-smoothed, causal load-switch edges. Analytical derivative. */
static void edge_value(const Edge *edges,int n,double t,double duration,double *value,double *derivative){
    int lo=0,hi=n;
    while(lo<hi){int mid=(lo+hi)/2;if(edges[mid].t<=t)lo=mid+1;else hi=mid;}
    if(!lo){*value=*derivative=0;return;}
    Edge e=edges[lo-1];double age=t-e.t;
    double previous=e.change>0?0:1;
    if(age>=duration){*value=previous+e.change;*derivative=0;return;}
    double x=clamp(age/duration,0,1);
    *value=previous+e.change*x*x*(3-2*x);
    *derivative=e.change*6*x*(1-x)/duration;
}
/* Critical-damping envelope used for prescribed current turn-on/ringing. */
static void step_response(double t,double *v,double *d){
    if(t<=0){*v=*d=0;return;}
    double x=t/p.startup_tau_s;
    if(x>38){*v=1;*d=0;return;}
    double e=exp(-x);
    /* Avoid subtracting nearly equal doubles during the first picoseconds. */
    if(x<1e-3)*v=x*x*(.5+x*(-1.0/3+x*(.125-x/30)));
    else *v=-expm1(-x)-x*e;
    *d=x*e/p.startup_tau_s;
}
/* Index of the first transmit edge not yet 38 time constants old at t (or not
 * yet reached): step_response is exactly 1, with slope 0, for every edge
 * before it. The edges are in time order, so those form a prefix. */
static int settled_tx_edges(double t){
    int lo=0,hi=tx_count;
    while(lo<hi){int mid=(lo+hi)/2;if(tx_edges[mid].t<=t&&(t-tx_edges[mid].t)/p.startup_tau_s>38)lo=mid+1;else hi=mid;}
    return lo;
}
static void current_envelope(double t,double *v,double *d){
    step_response(t,v,d);
    int i=0;
    /* Settled edges each add exactly their change (+1 or -1) and nothing to the
     * slope. Once the turn-on step itself has settled (exactly 1), the running
     * sum over them is a whole number at every step, so it equals the table's:
     * the same value the loop reaches, without its division per edge. */
    if(*v==1&&*d==0){i=settled_tx_edges(t);*v+=tx_change_sum[i];}
    for(;i<tx_count&&tx_edges[i].t<=t;i++){
        double a,b;step_response(t-tx_edges[i].t,&a,&b);*v+=tx_edges[i].change*a;*d+=tx_edges[i].change*b;
    }
    if(fabs(*v)<1e-14)*v=0;
}
static void circuit_at_switch_computed(double s,RfpPhasor *r,RfpComplex *di1,RfpComplex *di2){
    double w=TAU*p.carrier_hz,wm=w*p.mutual_h;
    double dg=1/p.tag_load_on_ohm-1/p.tag_load_off_ohm;
    double g=1/p.tag_load_off_ohm+s*dg;
    *r=rfp_phasor(1/g);
    RfpComplex zc=cd(cx(1,0),cx(g,w*p.tag_c_f));
    RfpComplex z2=ca(cx(p.tag_r_ohm,w*p.tag_l_h),zc);
    RfpComplex dz2=ck(cm(zc,zc),-dg);
    RfpComplex dzref=ck(cd(dz2,cm(z2,z2)),-wm*wm);
    *di1=ck(cd(cm(r->reader_a,dzref),r->input_ohm),-1);
    *di2=cm(cx(0,-wm),cs(cd(*di1,z2),cd(cm(r->reader_a,dz2),cm(z2,z2))));
}
/* The load switch is exactly 0 or 1 except during its 20 ns edges, and the
 * circuit and the load's phasor are pure functions of it: both are worked out
 * once for 0 and for 1 by the code that otherwise runs every time (the same
 * values), and looked up. Filled by rfp_init; read-only afterwards. */
static struct { bool ready; RfpPhasor circuit[2],load[2]; RfpComplex di1[2],di2[2]; } settled;
static void circuit_at_switch(double s,RfpPhasor *r,RfpComplex *di1,RfpComplex *di2){
    if(settled.ready&&(s==0||s==1)){int k=s==1;*r=settled.circuit[k];*di1=settled.di1[k];*di2=settled.di2[k];return;}
    circuit_at_switch_computed(s,r,di1,di2);
}
/* rfp_phasor of the tag load for switch value s, as rfp_state writes it. */
static double load_for_switch(double s){return 1/(1/p.tag_load_off_ohm+s*(1/p.tag_load_on_ohm-1/p.tag_load_off_ohm));}
static RfpPhasor load_phasor(double s){
    if(settled.ready&&(s==0||s==1))return settled.load[s==1];
    return rfp_phasor(load_for_switch(s));
}
static void settle_switch_tables(void){
    settled.ready=false;
    for(int k=0;k<2;k++){circuit_at_switch_computed(k,&settled.circuit[k],&settled.di1[k],&settled.di2[k]);settled.load[k]=rfp_phasor(load_for_switch(k));}
    settled.ready=true;
}
static void current_pair_phase(double t,double phase_offset,double forced_switch,double *i1,double *i2,double *d1,double *d2,
                         double *r1,double *r2,double *rd1,double *rd2,double *nt,double *ntd){
    *i1=*i2=*d1=*d2=*r1=*r2=*rd1=*rd2=*nt=*ntd=0;
    if(t<=0)return;
    double e,de,et,det,er,der;
    current_envelope(t,&e,&de);
    current_envelope(t-p.coupling_delay_s,&et,&det);
    step_response(t-2*p.coupling_delay_s,&er,&der);
    /* The baseline reader backreaction rises only after a round-trip coupling delay. */
    double s,ds,sr,dsr;edge_value(switch_edges,switch_count,t,p.load_edge_s,&s,&ds);
    edge_value(switch_edges,switch_count,t-p.coupling_delay_s,p.load_edge_s,&sr,&dsr);
    if(forced_switch>=0){s=sr=clamp(forced_switch,0,1);ds=dsr=0;}
    RfpPhasor ph,phr;RfpComplex di1,di2,dir1,dir2;circuit_at_switch(s,&ph,&di1,&di2);
    circuit_at_switch(sr,&phr,&dir1,&dir2);
    RfpComplex bare=cx(p.source_peak_v/p.reader_r_ohm,0);
    RfpComplex baseline=ca(bare,ck(cs(off_ph.reader_a,bare),er));
    RfpComplex dbaseline=ck(cs(off_ph.reader_a,bare),der);
    RfpComplex reader=ca(baseline,cs(phr.reader_a,off_ph.reader_a));
    RfpComplex dreader=ca(dbaseline,ck(dir1,dsr));
    if(forced_switch>=0){reader=ca(bare,ck(cs(phr.reader_a,bare),er));dreader=ck(cs(phr.reader_a,bare),der);}
    double w=TAU*p.carrier_hz,angle=w*t+phase_offset,c=cos(angle),sn=sin(angle);
    *i1=e*real_at(reader,c,sn);
    *d1=de*real_at(reader,c,sn)+e*real_at(ca(dreader,cm(cx(0,w),reader)),c,sn);
    *i2=et*real_at(ph.tag_a,c,sn);
    *d2=det*real_at(ph.tag_a,c,sn)+et*real_at(ca(ck(di2,ds),cm(cx(0,w),ph.tag_a)),c,sn);
    *r1=e*real_at(baseline,c,sn);
    *rd1=de*real_at(baseline,c,sn)+e*real_at(ca(dbaseline,cm(cx(0,w),baseline)),c,sn);
    *r2=et*real_at(off_ph.tag_a,c,sn);
    *rd2=det*real_at(off_ph.tag_a,c,sn)+et*real_at(cm(cx(0,w),off_ph.tag_a),c,sn);
    *nt=e*real_at(bare,c,sn);*ntd=de*real_at(bare,c,sn)+e*real_at(cm(cx(0,w),bare),c,sn);
}
static void current_pair(double t,double *i1,double *i2,double *d1,double *d2,
                         double *r1,double *r2,double *rd1,double *rd2,double *nt,double *ntd){
    current_pair_phase(t,0,-1,i1,i2,d1,d2,r1,r2,rd1,rd2,nt,ntd);
}
RfpState rfp_state(double t){
    RfpState r={0};r.physical_s=t;r.rx_cells=(t-p.rx_start_s)/p.bit_s;
    current_pair(t,&r.reader_a,&r.tag_a,&r.reader_da_dt,&r.tag_da_dt,
                 &r.reader_reference_a,&r.tag_reference_a,&r.reader_reference_da_dt,&r.tag_reference_da_dt,
                 &r.reader_no_tag_a,&r.reader_no_tag_da_dt);
    if(t<=0)return r;
    double ds,dg,e,de;edge_value(switch_edges,switch_count,t,p.load_edge_s,&r.load_switch,&ds);
    edge_value(gate_edges,gate_count,t,p.load_edge_s,&r.load_gate,&dg);
    current_envelope(t,&r.carrier_envelope,&de);
    r.load_ohms=load_for_switch(r.load_switch);
    RfpPhasor ph=load_phasor(r.load_switch);
    double sr,dsr,gr,dgr;edge_value(switch_edges,switch_count,t-p.coupling_delay_s,p.load_edge_s,&sr,&dsr);
    edge_value(gate_edges,gate_count,t-p.coupling_delay_s,p.load_edge_s,&gr,&dgr);
    RfpPhasor phr=load_phasor(sr);
    r.reflected_ohms=phr.reflected_ohm.re;r.reflected_reactance_ohms=phr.reflected_ohm.im;
    double c=cos(TAU*p.carrier_hz*t),s=sin(TAU*p.carrier_hz*t);
    double drive=1;
    {   /* The loop "drive += change" over every edge reached: whole numbers, so 1 + the table's sum. */
        int lo=0,hi=tx_count;
        while(lo<hi){int mid=(lo+hi)/2;if(tx_edges[mid].t<=t)lo=mid+1;else hi=mid;}
        drive+=tx_change_sum[lo];
    }
    r.source_v=p.source_peak_v*drive*(-expm1(-t/20e-9))*c;
    current_envelope(t-p.coupling_delay_s,&e,&de);r.tag_terminal_v=e*real_at(ph.tag_terminal_v,c,s);
    /* Mutual EMF from the driven primary, with causal propagation delay. */
    double a,b,da,db,ar,br,dar,dbr,n,dn;
    current_pair(t-p.coupling_delay_s,&a,&b,&da,&db,&ar,&br,&dar,&dbr,&n,&dn);
    r.tag_emf_v=-p.mutual_h*da;
    RfpComplex delta=cs(phr.reader_a,off_ph.reader_a);
    double projection=delta.re*delta_direction.re+delta.im*delta_direction.im;
    double peak=sqrt(abs2(cs(on_ph.reader_a,off_ph.reader_a)));
    /* Ideal coherent detection along the modulation phasor, then remove the
       half-duty DC component during gated subcarrier bursts. 1 ohm sense. */
    r.receive_v=r.carrier_envelope*(projection-.5*peak*gr);
    r.receive_amplitude_v=peak*2/PI;
    return r;
}
static void frame_edges(void){
    tx_count=switch_count=gate_count=0;
    for(int cell=0;cell<38;cell++){
        int bit=cell==0?0:cell==37?0:protocol.txbits[cell-1];
        int previous=cell<=1?0:protocol.txbits[cell-2];
        bool pause=cell==0||bit||!previous;
        if(pause){
            double start=p.tx_start_s+(cell+(bit?.5:0))*p.bit_s;
            tx_edges[tx_count++]=(Edge){start,-1};tx_edges[tx_count++]=(Edge){start+.25*p.bit_s,1};
            p.last_tx_pause_end_s=start+.25*p.bit_s;
        }
    }
    tx_change_sum[0]=0;for(int i=0;i<tx_count;i++)tx_change_sum[i+1]=tx_change_sum[i]+tx_edges[i].change;
    int last=protocol.txbits[35];
    p.frame_delay_s=(9*128+(last?84:20))/p.carrier_hz;
    p.rx_start_s=p.last_tx_pause_end_s+p.frame_delay_s;
    p.rx_end_s=p.rx_start_s+RFID_RX_CELLS*p.bit_s;
    p.load_front_start_s=p.rx_start_s+p.bit_s;
    p.load_front_end_s=p.load_front_start_s+.2e-9;
    for(int cell=0;cell<163;cell++){
        int bit=cell==0?1:protocol.rxbits[cell-1];
        double begin=p.rx_start_s+(cell+(bit?0:.5))*p.bit_s,end=begin+.5*p.bit_s;
        /* Merge adjacent Manchester active halves, keeping edge lookup binary. */
        if(gate_count&&fabs(gate_edges[gate_count-1].t-begin)<1e-12)gate_count--;
        else gate_edges[gate_count++]=(Edge){begin,1};
        gate_edges[gate_count++]=(Edge){end,-1};
        for(int k=0;k<4;k++){
            double t=begin+k/(double)p.subcarrier_hz;
            switch_edges[switch_count++]=(Edge){t,1};
            switch_edges[switch_count++]=(Edge){t+.5/p.subcarrier_hz,-1};
        }
    }
}
bool rfp_init(const RfidModel *m){
    if(m)protocol=*m;else rfid_model_init(&protocol);
    memset(&p,0,sizeof(p));p.carrier_hz=RFID_CARRIER_HZ;p.subcarrier_hz=RFID_SUBCARRIER_HZ;p.bit_s=128/p.carrier_hz;
    p.reader_l_h=1.0e-6;p.reader_r_ohm=5.0;p.reader_c_f=1/(TAU*TAU*p.carrier_hz*p.carrier_hz*p.reader_l_h);
    p.tag_c_f=50e-12;p.tag_l_h=1/(TAU*TAU*p.carrier_hz*p.carrier_hz*p.tag_c_f);p.tag_r_ohm=4.0;
    p.tag_load_off_ohm=2000;p.tag_load_on_ohm=1200;p.source_peak_v=1.0;
    p.reader_turns=4;p.reader_outer_m=.035;p.reader_turn_pitch_m=.0006;
    p.tag_turns=5;p.tag_outer_radius_m=.0108;p.tag_turn_pitch_m=.0006;p.tag_height_m=.010;
    p.load_edge_s=20e-9;p.tx_start_s=.005;p.tx_end_s=p.tx_start_s+RFID_TX_CELLS*p.bit_s;
    geometry();off_ph=rfp_phasor(p.tag_load_off_ohm);on_ph=rfp_phasor(p.tag_load_on_ohm);
    p.startup_tau_s=2*p.reader_l_h/off_ph.input_ohm.re;
    RfpComplex d=cs(on_ph.reader_a,off_ph.reader_a);delta_direction=ck(d,1/sqrt(abs2(d)));
    frame_edges();settle_switch_tables();cached_time=-DBL_MAX;timeline_ready=false;
    ready=p.coupling_k>0&&p.coupling_k<1&&switch_count<MAX_EDGES;
    return ready;
}
const RfpParameters *rfp_parameters(void){return &p;}
const char *rfp_stage_name(RfpStage s){
    static const char *names[]={"CAUSAL FIELD ARRIVAL","RESONANT RING-UP","ENERGIZE / SELECT OMITTED","READER READ COMMAND","FRAME DELAY / FIELD ON","FIRST THREE DATA BITS","REMAINING REPLY","FRAME COMPLETE","LOAD-EDGE PROPAGATION"};
    return names[(s>=RFP_STARTUP_FRONT&&s<=RFP_LOAD_FRONT)?s:0];
}
/* Display time is an integral of a positive speed, interpolated in log space.
 * Every curve preserves its endpoint rates, so physical time and speed remain
 * continuous across spans even when those rates differ by millions. */
#define TIMELINE_SPANS 15
#define TIME_QUADRATURE 32
typedef struct {
    double wall0,wall1,time0,time1,log0,log1,bump;
    bool stop;
    RfpStage stage;
} TimeSpan;
static TimeSpan timeline[TIMELINE_SPANS];
static double time_nodes[TIME_QUADRATURE],time_weights[TIME_QUADRATURE];
static double time_ease(double u){u=clamp(u,0,1);return u*u*(3-2*u);}
static double span_speed(const TimeSpan *s,double u){
    double e=time_ease(u),b=16*u*u*(1-u)*(1-u);
    double rate=exp(s->log0+(s->log1-s->log0)*e+s->bump*b);
    if(s->stop){double cap=1-u*u;rate*=cap*cap;}
    return rate;
}
static double span_integral(const TimeSpan *s,double u){
    double result=0;
    for(int i=0;i<TIME_QUADRATURE;i++)result+=time_weights[i]*span_speed(s,u*.5*(time_nodes[i]+1));
    return result*u*.5;
}
static void time_quadrature_init(void){
    /* Gauss-Legendre nodes/weights; quadrature integrates speed, not samples of
       physical time, and is also used to solve each exact endpoint integral. */
    for(int i=0;i<TIME_QUADRATURE/2;i++){
        double z=cos(PI*(i+.75)/(TIME_QUADRATURE+.5)),previous,derivative=0;
        do{
            double a=1,b=0;
            for(int j=1;j<=TIME_QUADRATURE;j++){double c=b;b=a;a=((2*j-1)*z*b-(j-1)*c)/j;}
            derivative=TIME_QUADRATURE*(z*a-b)/(z*z-1);previous=z;z-=a/derivative;
        }while(fabs(z-previous)>2e-16);
        double weight=2/((1-z*z)*derivative*derivative);
        time_nodes[i]=-z;time_nodes[TIME_QUADRATURE-1-i]=z;
        time_weights[i]=time_weights[TIME_QUADRATURE-1-i]=weight;
    }
}
static TimeSpan time_span(double w0,double w1,double t0,double t1,double rate0,double rate1,RfpStage stage){
    TimeSpan s={.wall0=w0,.wall1=w1,.time0=t0,.time1=t1,.log0=log(rate0),.log1=log(rate1),.stage=stage};
    return s;
}
static void span_fit_integral(TimeSpan *s){
    /* A smooth log-speed bump vanishes (with its derivative) at both ends.
       Solve its height to hit the prescribed physical event without altering
       either endpoint speed. All interior speeds stay strictly positive. */
    double target=(s->time1-s->time0)/(s->wall1-s->wall0),low=-64,high=64;
    for(int i=0;i<64;i++){
        s->bump=(low+high)*.5;
        if(span_integral(s,1)<target)low=s->bump;else high=s->bump;
    }
    s->bump=(low+high)*.5;
}
static void timeline_init(void){
    if(timeline_ready)return;
    time_quadrature_init();
    double initial=.2e-9/2,cycles=8/p.carrier_hz,low=initial,high=1e-6;
    TimeSpan carrier=time_span(2,3,.2e-9,0,initial,high,RFP_RING_UP);
    for(int i=0;i<64;i++){
        double rate=(low+high)*.5;carrier.log1=log(rate);
        if(.2e-9+span_integral(&carrier,1)+5*rate<cycles)low=rate;else high=rate;
    }
    double carrier_rate=(low+high)*.5;carrier.log1=log(carrier_rate);
    carrier.time1=.2e-9+span_integral(&carrier,1);
    const double rise=4,cruise=1,brake=3;
    TimeSpan *s=timeline;double w_rise=8+rise,w_cruise=w_rise+cruise,command=w_cruise+brake;
    s[0]=time_span(0,2,0,.2e-9,initial,initial,RFP_STARTUP_FRONT);s[1]=carrier;
    s[2]=time_span(3,8,carrier.time1,cycles,carrier_rate,carrier_rate,RFP_RING_UP);
    const double command_rate=100e-6;
    s[3]=time_span(8,w_rise,cycles,0,carrier_rate,1,RFP_ENERGIZE);
    s[4]=time_span(w_rise,w_cruise,0,0,1,1,RFP_ENERGIZE);
    s[5]=time_span(w_cruise,command,0,p.tx_start_s,1,command_rate,RFP_ENERGIZE);
    low=command_rate;high=.1;
    for(int i=0;i<64;i++){
        double peak=(low+high)*.5;s[3].log1=s[5].log0=log(peak);
        double elapsed=rise*span_integral(&s[3],1)+cruise*peak+brake*span_integral(&s[5],1);
        if(cycles+elapsed<p.tx_start_s)low=peak;else high=peak;
    }
    double peak=(low+high)*.5;s[3].log1=s[4].log0=s[4].log1=s[5].log0=log(peak);
    s[3].time1=cycles+rise*span_integral(&s[3],1);s[4].time0=s[3].time1;
    s[4].time1=s[4].time0+cruise*peak;s[5].time0=s[4].time1;
    s[6]=time_span(command,command+4,p.tx_start_s,p.tx_end_s,command_rate,45e-6,RFP_COMMAND);
    s[7]=time_span(command+4,command+7,p.tx_end_s,p.rx_start_s,45e-6,3e-6,RFP_TURNAROUND);
    s[8]=time_span(command+7,command+13,p.rx_start_s,p.load_front_start_s-.5e-9,3e-6,.5e-9/3,RFP_FIRST_BITS);
    s[9]=time_span(command+13,command+16,p.load_front_start_s-.5e-9,p.load_front_start_s,.5e-9/3,.2e-9/5,RFP_FIRST_BITS);
    s[10]=time_span(command+16,command+21,p.load_front_start_s,p.load_front_end_s,.2e-9/5,.2e-9/5,RFP_LOAD_FRONT);
    s[11]=time_span(command+21,command+26,p.load_front_end_s,p.rx_start_s+2*p.bit_s,.2e-9/5,p.bit_s/4,RFP_FIRST_BITS);
    s[12]=time_span(command+26,command+30,p.rx_start_s+2*p.bit_s,p.rx_start_s+3*p.bit_s,p.bit_s/4,p.bit_s/4,RFP_FIRST_BITS);
    s[13]=time_span(command+30,command+34,p.rx_start_s+3*p.bit_s,p.rx_start_s+4*p.bit_s,p.bit_s/4,p.bit_s/4,RFP_FIRST_BITS);
    s[14]=time_span(command+34,RFP_ANIMATION_SECONDS,p.rx_start_s+4*p.bit_s,p.rx_end_s,p.bit_s/4,(p.rx_end_s-p.rx_start_s-4*p.bit_s)/(RFP_ANIMATION_SECONDS-command-34),RFP_REPLY);
    s[14].stop=true;
    for(int j=6;j<TIMELINE_SPANS;j++)span_fit_integral(&s[j]);
    timeline_ready=true;
}
double rfp_load_view_blend(double wall){
    timeline_init();
    const TimeSpan *load=&timeline[10];
    return time_ease((wall-(load->wall0-3))/2)*(1-time_ease((wall-load->wall1)/2));
}
RfpTime rfp_timeline(double wall){
    timeline_init();
    RfpTime r={0};wall=clamp(wall,0,RFP_ANIMATION_SECONDS);r.wall_s=wall;
    const TimeSpan *s=timeline;int k=0;while(k<TIMELINE_SPANS-1&&wall>=s[k].wall1)k++;s+=k;
    double h=s->wall1-s->wall0,u=(wall-s->wall0)/h;
    r.physical_s=s->time0+h*span_integral(s,u);r.physical_rate=span_speed(s,u);r.stage=s->stage;
    if(wall==s->wall0)r.physical_s=s->time0;
    if(wall>=RFP_ANIMATION_SECONDS){r.physical_s=p.rx_end_s;r.physical_rate=0;r.stage=RFP_COMPLETE;}
    r.tx_cells=(r.physical_s-p.tx_start_s)/p.bit_s;r.rx_cells=(r.physical_s-p.rx_start_s)/p.bit_s;
    int coded=(int)floor(r.rx_cells+1e-8)-1;r.complete_coded_bits=(int)clamp(coded,0,162);
    r.complete_bytes=r.complete_coded_bits/9;
    int data=0;for(int j=0;j<r.complete_coded_bits&&j<144;j++)if(j%9<8)data++;
    r.complete_data_bits=data;
    return r;
}
static void segment_coeff(Segment a,RfpVec3 at,RfpVec3 *near,RfpVec3 *radiation,double *delay){
    RfpVec3 r=sub(at,a.mid);double distance=fmax(norm(r),.00015); /* exclude filament singularity */
    *delay=distance/RFP_C;
    RfpVec3 cross_dl=cross(a.dl,r);double f=RFP_MU0/(4*PI);
    *near=scale(cross_dl,f/(distance*distance*distance));
    *radiation=scale(cross_dl,f/(RFP_C*distance*distance));
}
static void finish_field(RfpField *f){
    f->total_t=add(f->reader_t,f->tag_t);f->delta_t=sub(f->total_t,f->reference_t);f->tag_effect_t=sub(f->total_t,f->no_tag_t);
}
RfpField rfp_field(RfpVec3 point,double t){
    RfpField f={0};
    for(int j=0;j<segment_count;j++){
        RfpVec3 n,q;double delay;segment_coeff(segments[j],point,&n,&q,&delay);
        double i1,i2,d1,d2,r1,r2,rd1,rd2,nt,nd;
        current_pair(t-delay,&i1,&i2,&d1,&d2,&r1,&r2,&rd1,&rd2,&nt,&nd);
        if(segments[j].source==0){f.reader_t=add(f.reader_t,add(scale(n,i1),scale(q,d1)));f.reference_t=add(f.reference_t,add(scale(n,r1),scale(q,rd1)));f.no_tag_t=add(f.no_tag_t,add(scale(n,nt),scale(q,nd)));}
        else{f.tag_t=add(f.tag_t,add(scale(n,i2),scale(q,d2)));f.reference_t=add(f.reference_t,add(scale(n,r2),scale(q,rd2)));}
    }
    finish_field(&f);return f;
}
bool rfp_kernel_init(RfpKernel *k,RfpVec3 point){
    memset(k,0,sizeof(*k));double sums[2][RFP_DELAY_BINS][6]={0};
    for(int j=0;j<segment_count;j++){
        RfpVec3 n,q;double delay;segment_coeff(segments[j],point,&n,&q,&delay);
        int bin=(int)ceil(delay/RFP_DELAY_STEP_S);if(bin>=RFP_DELAY_BINS)return false;
        double *s=sums[segments[j].source][bin];s[0]+=n.x;s[1]+=n.y;s[2]+=n.z;s[3]+=q.x;s[4]+=q.y;s[5]+=q.z;
    }
    for(int source=0;source<2;source++)for(int bin=0;bin<RFP_DELAY_BINS;bin++){
        double *s=sums[source][bin];double amount=0;for(int j=0;j<6;j++)amount+=fabs(s[j]);if(!amount)continue;
        if(k->count>=RFP_KERNEL_TERMS)return false;
        RfpKernelTerm *a=&k->term[k->count++];a->source=(uint8_t)source;a->delay=(uint8_t)bin;
        for(int j=0;j<3;j++){a->near[j]=(float)s[j];a->radiation[j]=(float)s[j+3];}
    }
    return true;
}
void rfp_prepare_load_phase(RfpPreparedFrame *f,double t,double phase_offset,double forced_switch){
    f->physical_s=t;
    for(int j=0;j<RFP_DELAY_BINS;j++)current_pair_phase(t-j*RFP_DELAY_STEP_S,phase_offset,forced_switch,
        &f->current[0][j],&f->current[1][j],&f->derivative[0][j],&f->derivative[1][j],
        &f->reference[0][j],&f->reference[1][j],&f->reference_derivative[0][j],&f->reference_derivative[1][j],&f->no_tag[j],&f->no_tag_derivative[j]);
}
void rfp_prepare_phase(RfpPreparedFrame *f,double t,double phase_offset){rfp_prepare_load_phase(f,t,phase_offset,-1);}
void rfp_prepare_frame(RfpPreparedFrame *f,double t){rfp_prepare_phase(f,t,0);}
void rfp_prepare_quadrature(RfpPreparedFrame *f,double t){rfp_prepare_phase(f,t,PI*.5);}
RfpField rfp_kernel_apply(const RfpKernel *k,const RfpPreparedFrame *f){
    RfpField out={0};
    for(int j=0;j<k->count;j++){
        const RfpKernelTerm *a=&k->term[j];int s=a->source,d=a->delay;
        RfpVec3 n=vec(a->near[0],a->near[1],a->near[2]),q=vec(a->radiation[0],a->radiation[1],a->radiation[2]);
        RfpVec3 b=add(scale(n,f->current[s][d]),scale(q,f->derivative[s][d]));
        if(!s){out.reader_t=add(out.reader_t,b);out.no_tag_t=add(out.no_tag_t,add(scale(n,f->no_tag[d]),scale(q,f->no_tag_derivative[d])));}
        else out.tag_t=add(out.tag_t,b);
        out.reference_t=add(out.reference_t,add(scale(n,f->reference[s][d]),scale(q,f->reference_derivative[s][d])));
    }
    finish_field(&out);return out;
}
RfpField rfp_kernel_field(const RfpKernel *k,double t){
    if(t!=cached_time){rfp_prepare_frame(&cached_frame,t);cached_time=t;}
    return rfp_kernel_apply(k,&cached_frame);
}
RfpVec3 rfp_static_loop_field(double radius,double z,int count,double current){
    RfpVec3 total={0};
    for(int j=0;j<count;j++){
        double a=TAU*j/count,b=TAU*(j+1)/count;RfpVec3 start=vec(radius*cos(a),radius*sin(a),0),end=vec(radius*cos(b),radius*sin(b),0);
        Segment s={scale(add(start,end),.5),sub(end,start),0};RfpVec3 n,q;double d;segment_coeff(s,vec(0,0,z),&n,&q,&d);total=add(total,scale(n,current));
    }
    return total;
}

/* ---- Support for the precomputed field (tools/rfid_bake.c) -------------------- */
int rfp_segment_count(void){return segment_count;}
void rfp_segment(int index,RfpVec3 *mid,RfpVec3 *dl,int *source){*mid=segments[index].mid;*dl=segments[index].dl;*source=(int)segments[index].source;}
void rfp_segment_coefficients(RfpVec3 mid,RfpVec3 dl,RfpVec3 at,RfpVec3 *near,RfpVec3 *radiation,double *delay_s){
    Segment s={mid,dl,0};segment_coeff(s,at,near,radiation,delay_s);
}
void rfp_currents(double t,double phase_offset,double forced_switch,RfpCurrents *out){
    double no_tag,no_tag_derivative;
    current_pair_phase(t,phase_offset,forced_switch,&out->current[0],&out->current[1],&out->derivative[0],&out->derivative[1],
        &out->reference[0],&out->reference[1],&out->reference_derivative[0],&out->reference_derivative[1],&no_tag,&no_tag_derivative);
}
static uint64_t fingerprint_text(uint64_t hash,const char *text){
    for(;*text;text++){hash^=(unsigned char)*text;hash*=1099511628211ull;} /* FNV-1a */
    return hash;
}
uint64_t rfp_fingerprint(void){
    char text[160];uint64_t hash=1469598103934665603ull;
    snprintf(text,sizeof(text),"rev%d c%.17g mu%.17g fc%.17g fs%.17g anim%.17g seg%d;",RFP_MODEL_REVISION,RFP_C,RFP_MU0,p.carrier_hz,p.subcarrier_hz,RFP_ANIMATION_SECONDS,segment_count);
    hash=fingerprint_text(hash,text);
    /* Literal inputs: exact in every compiler. */
    const double literal[]={p.reader_l_h,p.reader_r_ohm,p.tag_c_f,p.tag_r_ohm,p.tag_load_off_ohm,p.tag_load_on_ohm,p.source_peak_v,
        p.reader_outer_m,p.reader_turn_pitch_m,p.tag_outer_radius_m,p.tag_turn_pitch_m,p.tag_height_m,p.load_edge_s,p.tx_start_s,
        (double)p.reader_turns,(double)p.tag_turns};
    for(size_t i=0;i<sizeof(literal)/sizeof(*literal);i++){snprintf(text,sizeof(text),"%.17g;",literal[i]);hash=fingerprint_text(hash,text);}
    for(int i=0;i<4;i++){snprintf(text,sizeof(text),"%02x",protocol.tx[i]);hash=fingerprint_text(hash,text);}
    for(int i=0;i<RFID_REPLY_BYTES;i++){snprintf(text,sizeof(text),"%02x",protocol.reply[i]);hash=fingerprint_text(hash,text);}
    for(int i=0;i<36;i++)hash=fingerprint_text(hash,protocol.txbits[i]?"1":"0");
    for(int i=0;i<162;i++)hash=fingerprint_text(hash,protocol.rxbits[i]?"1":"0");
    /* Derived values, rounded: they show a change of geometry, tuning or framing. */
    const double derived[]={p.mutual_h,p.coupling_k,p.startup_tau_s,p.coupling_delay_s,p.rx_start_s,p.rx_end_s,p.load_front_start_s,
        off_ph.reader_a.re,off_ph.reader_a.im,on_ph.tag_a.re,on_ph.tag_a.im};
    for(size_t i=0;i<sizeof(derived)/sizeof(*derived);i++){snprintf(text,sizeof(text),"%.8e;",derived[i]);hash=fingerprint_text(hash,text);}
    /* The nonlinear clock, sampled once a second: every span's design shows here. */
    for(int wall=1;wall<(int)RFP_ANIMATION_SECONDS;wall++){
        RfpTime time=rfp_timeline(wall);snprintf(text,sizeof(text),"%.8e,%.6e,%d;",time.physical_s,time.physical_rate,(int)time.stage);hash=fingerprint_text(hash,text);
    }
    return hash;
}

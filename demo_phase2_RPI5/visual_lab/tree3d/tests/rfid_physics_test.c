#include "rfid_physics.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#define PI 3.14159265358979323846
static double length(RfpVec3 a){return sqrt(a.x*a.x+a.y*a.y+a.z*a.z);}
static RfpVec3 minus(RfpVec3 a,RfpVec3 b){return(RfpVec3){a.x-b.x,a.y-b.y,a.z-b.z};}
static void close_relative(double a,double b,double tol){assert(fabs(a-b)<=tol*fmax(fabs(b),1e-30));}
int main(void){
    RfidModel m;rfid_model_init(&m);assert(rfp_init(&m));const RfpParameters *p=rfp_parameters();
    printf("M %.8f uH, k %.6f, tau %.3f ns, propagation %.3f ps\n",p->mutual_h*1e6,p->coupling_k,p->startup_tau_s*1e9,p->coupling_delay_s*1e12);
    assert(p->mutual_h>0&&p->coupling_k<1);
    RfpPhasor a=rfp_phasor(p->tag_load_off_ohm),b=rfp_phasor(p->tag_load_on_ohm);
    close_relative(a.input_w,a.reader_loss_w+a.tag_coil_loss_w+a.tag_load_w,1e-12);
    close_relative(b.input_w,b.reader_loss_w+b.tag_coil_loss_w+b.tag_load_w,1e-12);
    assert(a.input_w>0&&b.input_w>0&&a.reflected_ohm.re>0&&b.reflected_ohm.re>0);
    assert(hypot(a.reader_a.re-b.reader_a.re,a.reader_a.im-b.reader_a.im)>1e-5);
    assert(a.tag_a.im<0); /* induced secondary phasor opposes increasing primary flux */
    printf("Ireader off %.6f%+.6fj A; on %.6f%+.6fj A; power %.6f W\n",a.reader_a.re,a.reader_a.im,b.reader_a.re,b.reader_a.im,a.input_w);
    double radius=.01,z=.006,current=.2;
    RfpVec3 loop=rfp_static_loop_field(radius,z,4096,current);
    double expected=RFP_MU0*current*radius*radius/(2*pow(radius*radius+z*z,1.5));
    close_relative(loop.z,expected,1e-6);assert(fabs(loop.x)<1e-18&&fabs(loop.y)<1e-18);
    assert(rfp_state(-1).reader_a==0&&rfp_state(0).tag_a==0);
    assert(rfp_state(p->coupling_delay_s*.5).tag_a==0);
    assert(fabs(rfp_state(1e-12).reader_a)<1e-9); /* no visually invented strong turn-on */
    RfpVec3 point={0,0,.05};RfpField dark=rfp_field(point,.05/RFP_C*.5);assert(length(dark.total_t)==0);
    RfpKernel kernel;assert(rfp_kernel_init(&kernel,point));assert(kernel.count>0);
    assert(length(rfp_kernel_field(&kernel,.05/RFP_C*.5).total_t)==0);
    {
        const double command=16,rise=4,cruise=1;
        double load0=command+16,load1=command+21,previous=-1;
        for(int j=0;j<=32000;j++){
            double wall=RFP_ANIMATION_SECONDS*j/32000;
            RfpTime t=rfp_timeline(wall);
            assert(isfinite(t.physical_s)&&isfinite(t.physical_rate)&&t.physical_s>=previous);
            assert(t.physical_rate>0||wall==RFP_ANIMATION_SECONDS);previous=t.physical_s;
            double blend=rfp_load_view_blend(wall);assert(blend>=0&&blend<=1);
            if(t.stage==RFP_LOAD_FRONT)assert(blend==1);
        }
        close_relative(rfp_timeline(2).physical_s,.2e-9,1e-13);
        close_relative(rfp_timeline(8).physical_s,8/p->carrier_hz,1e-13);
        close_relative(rfp_timeline(command).physical_s,p->tx_start_s,1e-13);
        close_relative(rfp_timeline(load0).physical_s,p->load_front_start_s,1e-13);
        close_relative(rfp_timeline(load1).physical_s,p->load_front_end_s,1e-13);
        assert(rfp_timeline(load0).stage==RFP_LOAD_FRONT);
        assert(rfp_timeline(load1-.001).stage==RFP_LOAD_FRONT);
        assert(rfp_timeline(load1).stage==RFP_FIRST_BITS);
        assert(rfp_timeline(command+26).complete_data_bits==1);
        assert(rfp_timeline(command+30).complete_data_bits==2);
        RfpTime third=rfp_timeline(command+34);
        assert(third.complete_data_bits==3&&third.complete_coded_bits==3);close_relative(third.rx_cells,4,1e-10);
        RfpTime finished=rfp_timeline(RFP_ANIMATION_SECONDS);
        assert(finished.complete_data_bits==128&&finished.complete_bytes==18&&finished.stage==RFP_COMPLETE&&finished.physical_rate==0);
        assert(rfp_timeline(-1).physical_s==0&&rfp_timeline(100).physical_s==finished.physical_s);
        /* Printed speed is the derivative of the integrated physical clock.
           Allow double-precision subtraction noise at the picosecond scale. */
        for(int j=1;j<640;j++){
            double wall=j*.1+.037,h=.0001;
            double numerical=(rfp_timeline(wall+h).physical_s-rfp_timeline(wall-h).physical_s)/(2*h);
            double rate=rfp_timeline(wall).physical_rate;
            assert(fabs(numerical-rate)<5e-5*rate+1e-14);
        }
        const double joins[]={2,3,8,8+rise,8+rise+cruise,command,command+4,command+7,command+13,load0,load1,command+26,command+30,command+34};
        for(unsigned j=0;j<sizeof(joins)/sizeof(joins[0]);j++){
            double wall=joins[j],h=1e-7;
            double a=rfp_timeline(wall-h).physical_rate,b=rfp_timeline(wall+h).physical_rate;
            assert(fabs(a-b)<1e-6*fmax(a,b)+1e-18);
            double ta=rfp_timeline(wall-h).physical_s,tb=rfp_timeline(wall+h).physical_s;
            assert(tb>=ta&&tb-ta<3*h*fmax(a,b)+3e-18);
        }
        /* Acceleration is perceptual/logarithmic, not an arithmetic-speed
           smoothstep: the midpoint rate is the geometric interpolation. */
        double a=rfp_timeline(8).physical_rate,b=rfp_timeline(8+rise).physical_rate;
        double middle=rfp_timeline(8+rise*.5).physical_rate;
        close_relative((log(middle)-log(a))/(log(b)-log(a)),.5,1e-12);
        for(double wall=8;wall<8+rise;wall+=1./60){
            double ratio=rfp_timeline(wall+1./60).physical_rate/rfp_timeline(wall).physical_rate;
            assert(ratio>=1-1e-12&&ratio<1.30);
        }
        close_relative(rfp_timeline(8+rise+.2).physical_rate,rfp_timeline(8+rise+cruise-.2).physical_rate,1e-12);
        assert(rfp_load_view_blend(load0-3)==0&&rfp_load_view_blend(load0-2)==.5);
        assert(rfp_load_view_blend(load0-1)==1&&rfp_load_view_blend(load1)==1);
        assert(rfp_load_view_blend(load1+1)==.5&&rfp_load_view_blend(load1+2)==0);
        printf("Timeline: READ %.0fs, load %.0f..%.0fs, third bit %.0fs, done %.0fs\n",command,load0,load1,command+34,RFP_ANIMATION_SECONDS);
    }
    close_relative(p->rx_end_s-p->rx_start_s,164*p->bit_s,1e-12);
    close_relative(p->rx_start_s-p->last_tx_pause_end_s,p->frame_delay_s,1e-12);
    printf("TX %.5f us; last-pause FDT %.5f us; RX %.5f us; integrated log-speed clock\n",(p->tx_end_s-p->tx_start_s)*1e6,p->frame_delay_s*1e6,(p->rx_end_s-p->rx_start_s)*1e6);
    /* Analytic current derivatives match independent central differences away from edge joins. */
    double times[]={1e-8,2e-7,p->tx_start_s+1e-7,p->rx_start_s+10e-9,p->rx_start_s+2.25*p->bit_s};
    for(int j=0;j<5;j++){
        double t=times[j],h=2e-13;RfpState at=rfp_state(t),before=rfp_state(t-h),after=rfp_state(t+h);
        double dr=(after.reader_a-before.reader_a)/(2*h),dt=(after.tag_a-before.tag_a)/(2*h);
        assert(fabs(dr-at.reader_da_dt)<5e-5*fmax(fabs(at.reader_da_dt),1));
        assert(fabs(dt-at.tag_da_dt)<5e-5*fmax(fabs(at.tag_da_dt),1));
    }
    /* Decoder decisions now come from the circuit-derived receive volts. */
    for(int bit=0;bit<162;bit++){
        double e[2]={0};
        for(int half=0;half<2;half++)for(int j=0;j<64;j++){
            double t=p->rx_start_s+(1+bit+half*.5+(j+.5)/128)*p->bit_s;
            double v=rfp_state(t).receive_v;e[half]+=v*v/64;
        }
        assert((e[0]>e[1])==m.rxbits[bit]);
    }
    /* Quantized causal kernel remains close to exact retarded segment integration. */
    double max_error=0;
    for(int i=0;i<12;i++){
        double t=p->rx_start_s+(i+.137)/p->carrier_hz;
        RfpField exact=rfp_field(point,t),fast=rfp_kernel_field(&kernel,t);
        double error=length(minus(exact.total_t,fast.total_t));if(error>max_error)max_error=error;
        assert(error<2e-8);
    }
    printf("Kernel %zu bytes, %u active bins, max absolute B error %.3g T\n",sizeof(RfpKernel),kernel.count,max_error);
    RfpField base=rfp_field(point,p->tx_start_s*.5);assert(length(base.delta_t)<1e-18);
    RfpField mod=rfp_field(point,p->rx_start_s+.2/p->subcarrier_hz);assert(length(mod.delta_t)>1e-12);
    /* First payload edge: load changes locally; reader reaction must wait for
       the return flight and observed field must wait for source-observer flight. */
    double event=p->load_front_start_s;
    assert(m.rxbits[0]==1&&rfp_state(event-1e-12).load_switch==0);
    RfpState local=rfp_state(event+p->coupling_delay_s*.5);
    assert(local.load_switch>0&&local.load_switch<.001);
    assert(fabs(local.reader_a-local.reader_reference_a)<1e-14);
    RfpState returned=rfp_state(event+2*p->coupling_delay_s);
    assert(fabs(returned.reader_a-returned.reader_reference_a)>1e-10);
    RfpVec3 tag_near={0,0,p->tag_height_m+.001};
    assert(length(rfp_field(tag_near,event+1e-12).delta_t)<1e-17);
    assert(length(rfp_field(tag_near,p->load_front_end_s).delta_t)>1e-14);
    /* Quadrature changes carrier phase, never physical envelope/load time. */
    RfpPreparedFrame q0,q1,q2,q3;
    double qt=p->rx_start_s+7e-9;
    rfp_prepare_frame(&q0,qt);rfp_prepare_quadrature(&q1,qt);
    rfp_prepare_phase(&q2,qt,.41);rfp_prepare_phase(&q3,qt,.41+PI*.5);
    double l0=length(rfp_kernel_apply(&kernel,&q0).total_t),l1=length(rfp_kernel_apply(&kernel,&q1).total_t);
    double l2=length(rfp_kernel_apply(&kernel,&q2).total_t),l3=length(rfp_kernel_apply(&kernel,&q3).total_t);
    close_relative(l0*l0+l1*l1,l2*l2+l3*l3,1e-9);
    rfp_prepare_quadrature(&q1,p->rx_start_s-1e-12);
    assert(q1.physical_s==p->rx_start_s-1e-12);
    assert(length(rfp_kernel_apply(&kernel,&q1).delta_t)<1e-18);
    double held_t=p->rx_start_s+.2/p->subcarrier_hz;
    rfp_prepare_phase(&q0,held_t,0);rfp_prepare_load_phase(&q1,held_t,0,1);
    close_relative(q0.current[0][0],q1.current[0][0],1e-12);
    close_relative(q0.current[1][0],q1.current[1][0],1e-12);
    rfp_prepare_load_phase(&q2,held_t,0,0);
    assert(length(rfp_kernel_apply(&kernel,&q2).delta_t)<1e-18);
    rfp_prepare_load_phase(&q3,-1e-9,0,1);
    assert(length(rfp_kernel_apply(&kernel,&q3).total_t)==0);
    /* Representative 40k-sample grid throughput; no graphics context needed. */
    const int count=40000;RfpKernel *grid=malloc(count*sizeof(*grid));assert(grid);clock_t start=clock();int max_terms=0;
    for(int i=0;i<count;i++){
        RfpVec3 at={-.06+.12*(i%40)/39.0,-.06+.12*((i/40)%40)/39.0,-.02+.10*(i/1600)/24.0};
        assert(rfp_kernel_init(&grid[i],at));if(grid[i].count>max_terms)max_terms=grid[i].count;
    }
    double build=(double)(clock()-start)/CLOCKS_PER_SEC;start=clock();RfpPreparedFrame frame;rfp_prepare_frame(&frame,p->rx_start_s+.2/p->subcarrier_hz);double checksum=0;
    for(int j=0;j<10;j++)for(int i=0;i<count;i++)checksum+=rfp_kernel_apply(&grid[i],&frame).total_t.z;
    printf("40k kernels: build %.3fs, apply %.3fms/frame, max %d terms, checksum %.5g\n",build,1000*(double)(clock()-start)/CLOCKS_PER_SEC/10,max_terms,checksum);free(grid);
    puts("Physics: causality, analytic loop, passive power balance, derivatives, 162 bit decisions, timeline, and kernel checks passed.");
}

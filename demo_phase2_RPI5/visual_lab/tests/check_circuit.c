#define _POSIX_C_SOURCE 200809L
#include "../tree3d/circuit_model.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static void fixture(const char *path,const char *contents){FILE *f=fopen(path,"w");assert(f);assert(fputs(contents,f)>=0);assert(fclose(f)==0);}
static void csv_check(void){
    char path[]="/tmp/ece453-power-test-XXXXXX";int fd=mkstemp(path);assert(fd>=0);close(fd);
    const char *bad[]={
        "time_s,vin_v,v5_v,v3_v,i5_a,i3_a\n0,12,5,3.3,.8,.3\n1,nan,5,3.3,.8,.3\n",
        "0,12,5,3.3,.8,.3,EXTRA\n",
        "0,12,5,3.3,.8,.3\n0,12,5,3.3,.8,.3\n",
        "0,12,5,3.3,.8\n",
        "# comment only\n",
        "-1,12,5,3.3,.8,.3\n"
    };
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
        fixture(path,bad[i]);assert(!circuit_power_load_csv(path));
        assert(*circuit_power_trace_error());assert(circuit_power_trace_count()==2);
        assert(fabs(circuit_power_observe(1).v5_v-4.95)<1e-12); /* Atomic source retention. */
    }
    fixture(path,"# bench export\n\n time_s,vin_v,v5_v,v3_v,i5_a,i3_a \n10,12,4.8,3.1,.6,.2\n11,12,4.9,3.2,.8,.3\n12,12,5,3.3,1,.4\n");
    assert(circuit_power_load_csv(path));assert(!*circuit_power_trace_error());
    assert(circuit_power_trace_count()==3&&circuit_power_trace_duration()==2);
    CircuitPowerObservation z=circuit_power_observe(.5);assert(z.recorded&&fabs(z.v5_v-4.85)<1e-12&&fabs(z.i5_a-.7)<1e-12);
    assert(circuit_power_observe(-100).time_s==10&&circuit_power_observe(100).time_s==12);
    unlink(path);assert(!circuit_power_load_csv(path)&&circuit_power_trace_count()==3);
    circuit_power_clear_trace();assert(!circuit_power_trace_count()&&!*circuit_power_trace_error());
    assert(!circuit_power_observe(.01).recorded);
}
int main(void){
    const CircuitPowerDesign*d=circuit_power_design();double vi=0,il=0,ic=0,vo=0,min=1e6,max=-1e6;
    const int n=120000;
    for(int k=0;k<n;k++){CircuitSwitchSample s=circuit_switch_sample((k+.5)/n/d->switching_hz,.8);vi+=s.switch_v;il+=s.inductor_a;ic+=s.capacitor_a;vo+=s.output_v;min=fmin(min,s.inductor_a);max=fmax(max,s.inductor_a);}
    assert(fabs(vi/n-d->target_v)<1e-4); /* Volt-second balance. */
    assert(fabs(il/n-.8)<1e-8&&fabs(ic/n)<1e-8); /* Charge balance. */
    assert(fabs(vo/n-5)<1e-8);
    assert(fabs((max-min)-1.3257575758)<5e-5);
    assert(fabs(circuit_exported_feedback_v()-5.0/9.0)<1e-10);
    assert(fabs(circuit_ldo_heat_w(5,3.3,.3)-.51)<1e-10);
    assert(fabs(circuit_capacitor_droop_v(.4,10e-6)-.04545454545)<1e-9);
    assert(circuit_power_envelope(.002).v5_v==5);
    for(int b=0;b<256;b++){
        assert(circuit_uart_level(b,0)==0&&circuit_uart_level(b,9)==1);
        int reconstructed=0;for(int p=1;p<=8;p++)reconstructed|=circuit_uart_level(b,p)<<(p-1);assert(reconstructed==b);
    }
    circuit_power_clear_trace();
    assert(circuit_power_feed((CircuitPowerObservation){1,12,5,3.3,1,.2,0}));
    assert(!circuit_power_feed((CircuitPowerObservation){1,12,5,3.3,1,.2,0}));
    assert(!circuit_power_feed((CircuitPowerObservation){2,NAN,5,3.3,1,.2,0}));
    assert(circuit_power_feed((CircuitPowerObservation){3,12,4.9,3.2,2,.4,0}));
    CircuitPowerObservation m=circuit_power_observe(1);assert(m.recorded&&fabs(m.v5_v-4.95)<1e-12&&fabs(m.i5_a-1.5)<1e-12);
    csv_check();
    puts("Circuit checks: volt-second / charge balance, ripple, thermal / charge estimates, UART framing, CSV rejection/atomic replacement/interpolation PASS");
    return 0;
}

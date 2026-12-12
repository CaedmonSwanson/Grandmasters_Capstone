#include "circuit_model.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
static const CircuitPowerDesign design={12,5,1e-6,88e-6,.005,2.2e6,.002,3.3,10000,90000};
static CircuitPowerObservation trace[65536];
static size_t trace_count;
static char trace_error[192];
const CircuitPowerDesign *circuit_power_design(void){return &design;}
double circuit_exported_feedback_v(void){return .5*(1+design.top_as_exported_ohm/design.bottom_as_exported_ohm);}
double circuit_ldo_heat_w(double vi,double vo,double i){return fmax(0,vi-vo)*fmax(0,i);}
double circuit_capacitor_droop_v(double di,double t){return di*fmax(0,t)/design.c_f;}
CircuitSwitchSample circuit_switch_sample(double seconds,double load_a){
    CircuitSwitchSample s={0};double p=seconds*design.switching_hz;p-=floor(p);
    s.duty=design.target_v/design.input_v;
    s.inductor_pp_a=design.target_v*(1-s.duty)/(design.l_h*design.switching_hz);
    double charge;
    if(p<s.duty){s.capacitor_a=s.inductor_pp_a*(p/s.duty-.5);charge=s.inductor_pp_a*(p*p/(2*s.duty)-p*.5)/design.switching_hz;}
    else{double q=p-s.duty;s.capacitor_a=s.inductor_pp_a*(.5-q/(1-s.duty));charge=s.inductor_pp_a*(q*.5-q*q/(2*(1-s.duty)))/design.switching_hz;}
    double mean=s.inductor_pp_a*(1-2*s.duty)/(12*design.switching_hz*design.c_f);
    s.switch_v=p<s.duty?design.input_v:0;
    s.inductor_a=load_a+s.capacitor_a;
    s.output_v=design.target_v+charge/design.c_f-mean+design.cap_esr_ohm*s.capacitor_a;
    s.capacitor_ripple_pp_v=s.inductor_pp_a/(8*design.switching_hz*design.c_f);
    s.esr_ripple_pp_v=s.inductor_pp_a*design.cap_esr_ohm;
    return s;
}
CircuitPowerObservation circuit_power_envelope(double seconds){
    /* Ideal target soft-start envelope; LDO dropout shown as a 0.23-V nominal
     * 500-mA reference, not a transient or thermal guarantee. */
    double ramp=fmax(0,fmin(1,seconds/design.softstart_s));
    CircuitPowerObservation s={seconds,design.input_v,design.target_v*ramp,0,.8,.3,false};
    s.v3_v=fmax(0,fmin(design.ldo_v,s.v5_v-.23));return s;
}
void circuit_power_clear_trace(void){trace_count=0;trace_error[0]=0;}
size_t circuit_power_trace_count(void){return trace_count;}
const char *circuit_power_trace_error(void){return trace_error;}
double circuit_power_trace_duration(void){return trace_count?trace[trace_count-1].time_s-trace[0].time_s:0;}
bool circuit_power_feed(CircuitPowerObservation s){
    if(trace_count>=sizeof(trace)/sizeof(*trace)||!isfinite(s.time_s)||s.time_s<0||!isfinite(s.input_v)||!isfinite(s.v5_v)||!isfinite(s.v3_v)||!isfinite(s.i5_a)||!isfinite(s.i3_a)||(trace_count&&s.time_s<=trace[trace_count-1].time_s))return false;
    s.recorded=true;trace[trace_count++]=s;return true;
}
bool circuit_power_load_csv(const char *path){
    trace_error[0]=0;
    if(!path||!*path){snprintf(trace_error,sizeof(trace_error),"Empty CSV path");return false;}
    FILE*f=fopen(path,"r");if(!f){snprintf(trace_error,sizeof(trace_error),"Cannot open power CSV");return false;}
    CircuitPowerObservation *candidate=malloc(sizeof(trace));
    if(!candidate){fclose(f);snprintf(trace_error,sizeof(trace_error),"Power CSV allocation failed");return false;}
    size_t count=0;char line[512];bool valid=true,header_seen=false;int row=0;
    while(fgets(line,sizeof(line),f)){
        row++;char *p=line;while(isspace((unsigned char)*p))p++;
        if(*p=='#'||!*p)continue;
        char *end=p+strlen(p);while(end>p&&isspace((unsigned char)end[-1]))*--end=0;
        if(!count&&!header_seen&&!strcmp(p,"time_s,vin_v,v5_v,v3_v,i5_a,i3_a")){header_seen=true;continue;}
        CircuitPowerObservation s={0};
        int consumed=0,n=sscanf(p,"%lf ,%lf ,%lf ,%lf ,%lf ,%lf %n",&s.time_s,&s.input_v,&s.v5_v,&s.v3_v,&s.i5_a,&s.i3_a,&consumed);
        if(n!=6||p[consumed]||count>=sizeof(trace)/sizeof(*trace)||!isfinite(s.time_s)||s.time_s<0||!isfinite(s.input_v)||!isfinite(s.v5_v)||!isfinite(s.v3_v)||!isfinite(s.i5_a)||!isfinite(s.i3_a)||(count&&s.time_s<=candidate[count-1].time_s)){valid=false;break;}
        s.recorded=true;candidate[count++]=s;
    }
    if(ferror(f))valid=false;fclose(f);
    if(!valid||!count){snprintf(trace_error,sizeof(trace_error),"Power CSV rejected at line %d; prior source retained",row);free(candidate);return false;}
    memcpy(trace,candidate,count*sizeof(*trace));trace_count=count;free(candidate);return true;
}
CircuitPowerObservation circuit_power_observe(double seconds){
    if(!trace_count)return circuit_power_envelope(seconds);
    double t=seconds+trace[0].time_s;if(t<=trace[0].time_s)return trace[0];
    if(t>=trace[trace_count-1].time_s)return trace[trace_count-1];
    size_t lo=0,hi=trace_count-1;while(hi-lo>1){size_t m=(lo+hi)/2;if(trace[m].time_s<=t)lo=m;else hi=m;}
    double a=(t-trace[lo].time_s)/(trace[hi].time_s-trace[lo].time_s);CircuitPowerObservation s=trace[lo];
    s.time_s=t;
#define INTERP(v) s.v=trace[lo].v+(trace[hi].v-trace[lo].v)*a
    INTERP(input_v);INTERP(v5_v);INTERP(v3_v);INTERP(i5_a);INTERP(i3_a);
#undef INTERP
    return s;
}
int circuit_uart_level(unsigned char byte,int p){if(p==0)return 0;if(p>=1&&p<=8)return(byte>>(p-1))&1;return 1;}

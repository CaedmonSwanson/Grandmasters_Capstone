// Physical-model diagnostics. Traces and the DFT use the same sampled voltages
// as the coupled-coil simulation; decoded bits come from the existing model.
// The talk may leave the READER / TAG panel's INSTANTANEOUS block out
// (rfid_diagnostics_show_instantaneous); the show and play mode always draw it.
#include "rfid_diagnostics.h"
#include "fast_lines.h"
#include "../quality.h"
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DIAG_TAU 6.283185307179586476925286766559
#define SPECTRUM_N 1024
#define SPECTRUM_BINS 129
#define TRACE_N 512

static Font body_font, mono_font;
static const Color ink={219,239,226,255}, muted={128,161,143,255};
static const Color mint={112,244,172,255}, cyan={98,220,246,255};
static const Color amber={255,205,115,255}, border={39,72,54,255};
static const Color background={5,18,13,248};

static float clampf(float v,float a,float b){return v<a?a:v>b?b:v;}
static int clampi(int v,int a,int b){return v<a?a:v>b?b:v;}
static Color alpha(Color c,float a){c.a=(unsigned char)(255*clampf(a,0,1));return c;}
/* Text and shapes go through fast_lines.h: inside a fast block (the companion's
 * graphs) in bulk, elsewhere (the primary's panels) straight to raylib. */
static void label(const char *s,float x,float y,float size,Color c){
    fast_text(body_font,s,(Vector2){x,y},size,.25f,c);
}
static void code(const char *s,float x,float y,float size,Color c){
    fast_text(mono_font,s,(Vector2){x,y},size,.15f,c);
}
static void right_code(const char *s,float x,float y,float size,Color c){
    float width=MeasureTextEx(mono_font,s,size,.15f).x;
    code(s,x-width,y,size,c);
}
static void panel(Rectangle r,const char *title,const char *number){
    DrawRectangleRec(r,background);
    DrawRectangleLinesEx(r,1,border);
    DrawRectangle((int)r.x,(int)r.y,3,(int)r.height,mint);
    code(number,r.x+17,r.y+16,18,muted);
    code(title,r.x+51,r.y+13,22,mint);
}
static void rule(float x,float y,float width){DrawLineEx((Vector2){x,y},(Vector2){x+width,y},1,border);}
/* grid() and trace() draw only the companion's graphs (rfid_diagnostics_graphs). */
static void grid(Rectangle r,int columns,int rows){
    fast_lines_begin();
    for(int i=0;i<=columns;i++){
        float x=r.x+r.width*i/columns;
        fast_line((Vector2){x,r.y},(Vector2){x,r.y+r.height},1,alpha(muted,.14f));
    }
    for(int i=0;i<=rows;i++){
        float y=r.y+r.height*i/rows;
        fast_line((Vector2){r.x,y},(Vector2){r.x+r.width,y},1,alpha(muted,i==rows/2?.32f:.14f));
    }
    fast_lines_end();
}
static void trace(Rectangle r,const float *samples,int count,float limit,Color color){
    if(limit<=0)return;
    Vector2 previous={r.x,r.y+r.height*.5f};
    fast_lines_begin();
    for(int i=0;i<count;i++){
        Vector2 point={r.x+r.width*(float)i/(count-1),r.y+r.height*(.5f-.48f*clampf(samples[i]/limit,-1,1))};
        if(i)fast_line(previous,point,1.45f,color);
        previous=point;
    }
    fast_lines_end();
}
static void swatch(float x,float y,Color c,const char *text){
    fast_line((Vector2){x,y+8},(Vector2){x+20,y+8},2,c);
    label(text,x+27,y,18,c);
}

/* The windowed input of rfid_diagnostics_spectrum; false if it has no weight. */
static bool spectrum_window(const float *volts,int count,double weighted[2048],double *weight_sum){
    *weight_sum=0;
    for(int i=0;i<count;i++){
        double weight=.5-.5*cos(DIAG_TAU*i/(count-1));
        weighted[i]=volts[i]*weight;*weight_sum+=weight;
    }
    return *weight_sum>0;
}
static float spectrum_bin(const double *weighted,int count,double weight_sum,int k){
    // Trigonometric recurrence avoids an expensive sin/cos per sample.
    double a=-DIAG_TAU*k/count,cr=cos(a),ci=sin(a),wr=1,wi=0,re=0,im=0;
    for(int i=0;i<count;i++){
        re+=weighted[i]*wr;im+=weighted[i]*wi;
        double next=wr*cr-wi*ci;wi=wr*ci+wi*cr;wr=next;
    }
    double factor=(k==0||(count%2==0&&k==count/2))?1:2;
    double amplitude=factor*hypot(re,im)/weight_sum;
    return (float)(20*log10(fmax(amplitude,1e-9)));
}
bool rfid_diagnostics_spectrum(const float *volts,int count,double sample_rate,float *dbv,int bins){
    if(!volts||!dbv||count<3||count>2048||bins<1||bins>count/2+1||sample_rate<=0)return false;
    double weighted[2048],weight_sum;
    if(!spectrum_window(volts,count,weighted,&weight_sum))return false;
    for(int k=0;k<bins;k++)dbv[k]=spectrum_bin(weighted,count,weight_sum,k);
    return true;
}

/* ---- The graphs' model samples ----------------------------------------------
 * The three graphs evaluate the coupled-coil model (rfp_state) at about 2,200
 * instants a frame, plus a 129-bin DFT: most of a frame on the Pi 3B+'s A53.
 * rfp_state is a pure function of time and each DFT bin a pure function of the
 * samples. So the instants of a frame are listed first; those not already
 * known (a paused view, or the receive window once the reply has ended, needs
 * none) are evaluated by the render thread together with up to three helper
 * threads, and the DFT bins likewise, then the graphs draw from the results.
 * Every value is exactly what the serial loops computed for the same instant.
 * secondary.rfid_helpers (original 0): helper threads (at most cores - 1, 3).
 * secondary.rfid_reuse (original 0): reuse the values of instants already known. */
enum { S_CARRIER=0,S_RECEIVE=S_CARRIER+TRACE_N,S_AMPLITUDE=S_RECEIVE+TRACE_N,S_ENERGY=S_AMPLITUDE+1,
       S_SPECTRUM=S_ENERGY+128,S_COUNT=S_SPECTRUM+SPECTRUM_N };
typedef struct { double source_v,tag_emf_v,receive_v,receive_amplitude_v; } Sample;
static double sample_at[S_COUNT];
static Sample sample[S_COUNT];
static bool sample_known[S_COUNT];
static int todo[S_COUNT],todo_count;
static struct { float volts[SPECTRUM_N],dbv[SPECTRUM_BINS]; double weighted[2048],weight_sum; bool known,valid; } dft;
#define HELPERS_MAX 3
static struct {
    pthread_mutex_t lock; pthread_cond_t go,done;
    void (*job)(int lane,int lanes); unsigned round; int helpers,busy,lanes; bool started;
} pool;
static int wanted_helpers; /* secondary.rfid_helpers this frame */
static bool reuse_known;   /* secondary.rfid_reuse this frame */
static void *helper(void *argument){
    int lane=(int)(intptr_t)argument;unsigned seen=0;
    pthread_mutex_lock(&pool.lock);
    for(;;){
        while(pool.round==seen)pthread_cond_wait(&pool.go,&pool.lock);
        seen=pool.round;void (*job)(int,int)=pool.job;int lanes=pool.lanes;
        pthread_mutex_unlock(&pool.lock);
        if(lane<lanes)job(lane,lanes);
        pthread_mutex_lock(&pool.lock);
        if(--pool.busy==0)pthread_cond_signal(&pool.done);
    }
    return NULL;
}
static void pool_start(void){
    pool.started=true;
    long cores=sysconf(_SC_NPROCESSORS_ONLN);int wanted=cores>1?(int)(cores-1):0;
    if(wanted>HELPERS_MAX)wanted=HELPERS_MAX;
    if(wanted>wanted_helpers)wanted=wanted_helpers;
    if(pthread_mutex_init(&pool.lock,NULL)||pthread_cond_init(&pool.go,NULL)||pthread_cond_init(&pool.done,NULL))return;
    for(int i=0;i<wanted;i++){
        pthread_t thread;
        if(pthread_create(&thread,NULL,helper,(void*)(intptr_t)(i+1)))break;
        pthread_detach(thread);pool.helpers++;
    }
}
/* Runs job(lane,lanes) on every lane, this thread taking lane 0; returns when all are done. */
static void pool_run(void (*job)(int lane,int lanes)){
    if(!pool.started&&wanted_helpers>0)pool_start();
    int helpers=pool.helpers<wanted_helpers?pool.helpers:wanted_helpers;
    if(helpers<=0){job(0,1);return;}
    pthread_mutex_lock(&pool.lock);pool.job=job;pool.lanes=helpers+1;pool.busy=pool.helpers;pool.round++;pthread_cond_broadcast(&pool.go);pthread_mutex_unlock(&pool.lock);
    job(0,helpers+1);
    pthread_mutex_lock(&pool.lock);while(pool.busy)pthread_cond_wait(&pool.done,&pool.lock);pthread_mutex_unlock(&pool.lock);
}
static void sample_job(int lane,int lanes){
    for(int k=lane;k<todo_count;k+=lanes){
        int i=todo[k];RfpState s=rfp_state(sample_at[i]);
        sample[i]=(Sample){s.source_v,s.tag_emf_v,s.receive_v,s.receive_amplitude_v};
    }
}
static void dft_job(int lane,int lanes){
    for(int k=lane;k<SPECTRUM_BINS;k+=lanes)dft.dbv[k]=spectrum_bin(dft.weighted,SPECTRUM_N,dft.weight_sum,k);
}
static void want(int index,double t){
    if(reuse_known&&sample_known[index]&&sample_at[index]==t)return;
    sample_at[index]=t;sample_known[index]=true;todo[todo_count++]=index;
}
static void evaluate_wanted(void){
    if(todo_count>=64)pool_run(sample_job);else sample_job(0,1);
    todo_count=0;
}
/* rfid_diagnostics_spectrum on the newest spectrum samples, its bins in parallel. */
static bool spectrum_of_samples(float *dbv){
    float volts[SPECTRUM_N];
    for(int i=0;i<SPECTRUM_N;i++)volts[i]=(float)sample[S_SPECTRUM+i].receive_v;
    if(!reuse_known||!dft.known||memcmp(volts,dft.volts,sizeof(volts))){
        memcpy(dft.volts,volts,sizeof(volts));dft.known=true;
        dft.valid=spectrum_window(volts,SPECTRUM_N,dft.weighted,&dft.weight_sum);
        if(dft.valid)pool_run(dft_job);
    }
    if(dft.valid)memcpy(dbv,dft.dbv,sizeof(dft.dbv));
    return dft.valid;
}

void rfid_diagnostics_init(Font body,Font mono){body_font=body;mono_font=mono;}

bool rfid_diagnostics_bit_energy(int coded_bit,double energy[2],int *decoded){
    if(coded_bit<0||coded_bit>=162||!energy||!decoded)return false;
    const RfpParameters *p=rfp_parameters();
    if(!p||p->bit_s<=0)return false;
    for(int half=0;half<2;half++){
        double sum=0;
        for(int sample=0;sample<64;sample++){
            double cell=1+coded_bit+half*.5+(sample+.5)/128.;
            RfpState state=rfp_state(p->rx_start_s+cell*p->bit_s);
            double value=state.receive_amplitude_v>0?state.receive_v/state.receive_amplitude_v:0;
            sum+=value*value;
        }
        energy[half]=sum/64;
    }
    *decoded=energy[0]>energy[1];return true;
}

// Remaining panels are deliberately expressed in physical seconds and volts.
// The animation clock is never used as a substitute sample clock.
static void timer_panel(const RfpTime *time){
    Rectangle r={1095,7,480,61};
    DrawRectangleRec(r,(Color){5,20,14,242});DrawRectangleLinesEx(r,1,border);
    double physical=time->physical_s;
    if(physical<1e-6)code(TextFormat("t = %.3f ns",physical*1e9),1110,11,28,ink);
    else if(physical<1e-3)code(TextFormat("t = %.3f us",physical*1e6),1110,11,28,ink);
    else code(TextFormat("t = %.9f ms",physical*1e3),1110,11,28,ink);
    double rate=time->physical_rate;
    const char *unit=rate<1e-9?"ps/s":rate<1e-6?"ns/s":rate<1e-3?"us/s":"ms/s";
    double factor=rate<1e-9?1e12:rate<1e-6?1e9:rate<1e-3?1e6:1e3;
    code(TextFormat("Time scale  %.3f %s",rate*factor,unit),1110,43,19,mint);
}

/* The INSTANTANEOUS block of the READER / TAG panel (the coupling's readings at this instant) is
 * 168 px, from the rule under the protocol line to the rule above RECOVERED BYTES. The talk's slide
 * rfid_board leaves it out while the board plays (rfid_diagnostics_show_instantaneous): everything under it moves up by
 * that much and the panel ends sooner. The show and play mode always draw it. */
#define INSTANTANEOUS_PX 168
static bool instantaneous_shown=true;

static void coupling_panel(const RfpTime *time,const RfidModel *model){
    float cut=instantaneous_shown?0:INSTANTANEOUS_PX;
    Rectangle r={1095,80,480,575-cut};
    panel(r,"READER / TAG","01");
    float x=r.x+18,y=r.y;
    label("ST25R100 reader  /  NTAG215 tag",x,y+46,25,ink);
    code("13.56 MHz / NFC-A / 106 kbit/s",x,y+80,20,muted);
    rule(x,y+111,444);
    if(instantaneous_shown){
        RfpState state=rfp_state(time->physical_s);
        code("INSTANTANEOUS",x,y+125,20,muted);
        code(TextFormat("Ir  %+.2f mA",state.reader_a*1e3),x,y+157,24,mint);
        code(TextFormat("eTag %+.3f V",state.tag_emf_v),x+235,y+157,24,amber);
        code(TextFormat("Zrefl  %.3f %+.3fj ohm",state.reflected_ohms,state.reflected_reactance_ohms),x,y+197,23,ink);
        code(TextFormat("Tag load  %.0f ohm",state.load_ohms),x,y+237,24,cyan);
        right_code(state.load_switch>.5?"SWITCH ON":"SWITCH OFF",r.x+r.width-18,y+241,18,state.load_switch>.5?cyan:muted);
        rule(x,y+279,444);
    }
    y-=cut;
    code("RECOVERED BYTES",x,y+296,22,mint);
    right_code(TextFormat("%03d/128 bits",time->complete_data_bits),r.x+r.width-18,y+298,20,muted);
    int complete=clampi(time->complete_coded_bits,0,162);
    int bytes=clampi(time->complete_bytes,0,18);
    for(int i=0;i<18;i++){
        int row=i/9,col=i%9;
        Rectangle cell={x+col*49,y+333+row*40,44,35};
        bool known=complete>=i*9+8;
        Color color=i>=16?amber:cyan;
        DrawRectangleRec(cell,alpha(color,known?.13f:.025f));
        if(i==clampi(complete/9,0,17)&&complete<162)DrawRectangleLinesEx(cell,1,alpha(color,.65f));
        code(known?TextFormat("%02X",model->recovered[i]):"--",cell.x+8,cell.y+6,22,known?color:alpha(muted,.55f));
    }
    label("16 page bytes",x,y+421,20,muted);
    label("+ CRC_A",x+350,y+421,20,amber);
    int current=clampi(complete/9,0,17),known=clampi(complete-current*9,0,9);
    if(complete==162){current=17;known=9;}
    code(TextFormat("BYTE %02d",current+1),x,y+460,21,muted);
    for(int i=0;i<9;i++){
        float bx=x+158+i*30;
        bool arrived=i<known;
        code(arrived?TextFormat("%d",model->decoded_bits[current*9+i]):"-",bx,y+458,25,i==8?amber:arrived?cyan:muted);
    }
    int checked=0;for(int i=0;i<bytes;i++)if(model->parity_ok[i])checked++;
    code(TextFormat("Odd parity  %02d / 18 passed",checked),x,y+504,21,ink);
    if(bytes==18){
        code(TextFormat("CRC_A %04X / %04X  %s",model->calculated_crc,model->rx_crc,model->crc_ok?"PASS":"FAIL"),x,y+540,22,model->crc_ok?mint:amber);
    }else{
        code("CRC_A  waiting for reply",x,y+540,20,muted);
    }
}
void rfid_diagnostics_show_instantaneous(bool shown){instantaneous_shown=shown;}

static float plot_range(double value){
    double target=fmax(value,1e-12),power=pow(10,floor(log10(target))),base=target/power;
    return (float)((base<=1?1:base<=2?2:base<=5?5:10)*power);
}

// Compact graph layout for the 1024x768 companion display. No sample-rate
// changes: only drawing coordinates move; traces retain physical-second axes.
static void graph_panel(Rectangle r,const char *title){
    fast_rect(r,background);fast_rect_lines(r,1,border);
    fast_rect_int((int)r.x,(int)r.y,3,(int)r.height,mint);
    code(title,r.x+14,r.y+12,19,mint);
}
static void carrier_panel(Rectangle r,const RfpTime *time){
    const RfpParameters *p=rfp_parameters();(void)time; /* its samples were taken by plan_samples */
    graph_panel(r,"DRIVE / INDUCED EMF");
    float source[TRACE_N],emf[TRACE_N];
    double window=8.0/p->carrier_hz,largest=0;
    for(int i=0;i<TRACE_N;i++){
        const Sample *state=&sample[S_CARRIER+i]; /* at time->physical_s-window+window*i/(TRACE_N-1) */
        source[i]=(float)state->source_v;emf[i]=(float)state->tag_emf_v;
        largest=fmax(largest,fmax(fabs(state->source_v),fabs(state->tag_emf_v)));
    }
    RfpPhasor base=rfp_phasor(p->tag_load_off_ohm);
    double induced_peak=DIAG_TAU*p->carrier_hz*p->mutual_h*hypot(base.reader_a.re,base.reader_a.im);
    float range=plot_range(fmax(largest,fmax(p->source_peak_v,induced_peak)));
    Rectangle plot={r.x+52,r.y+64,r.width-68,105};
    grid(plot,8,4);
    code(TextFormat("+%.2g V",range),r.x+12,r.y+40,16,muted);
    code(TextFormat("-%.2g",range),r.x+8,r.y+156,15,muted);
    trace(plot,source,TRACE_N,range,mint);trace(plot,emf,TRACE_N,range,amber);
    code(TextFormat("-%.3f us",window*1e6),plot.x,r.y+176,16,muted);
    right_code("now",plot.x+plot.width,r.y+176,16,muted);
    swatch(r.x+14,r.y+201,mint,"Reader drive");
    swatch(r.x+220,r.y+201,amber,"Tag EMF");
}
static void receive_panel(Rectangle r,const RfpTime *time,const RfidModel *model){
    const RfpParameters *p=rfp_parameters();graph_panel(r,"RECEIVE / BIT ENERGY");
    double window=2*p->bit_s;
    float values[TRACE_N];double largest=0;
    for(int i=0;i<TRACE_N;i++){
        values[i]=(float)(sample[S_RECEIVE+i].receive_v*1000); /* at end-window+window*i/(TRACE_N-1) */
        largest=fmax(largest,fabs(values[i]));
    }
    const Sample *state=&sample[S_AMPLITUDE]; /* at fmax(end,p->rx_start_s) */
    float range=plot_range(fmax(largest,state->receive_amplitude_v*1250));
    if(range<.001f)range=.001f;
    Rectangle plot={r.x+52,r.y+64,r.width-68,79};
    grid(plot,4,4);trace(plot,values,TRACE_N,range,cyan);
    code(TextFormat("+%.2g mV",range),r.x+12,r.y+40,16,muted);
    code(TextFormat("-%.3f us",window*1e6),plot.x,r.y+150,16,muted);
    right_code(time->physical_s>p->rx_end_s?"EOF":"now",plot.x+plot.width,r.y+150,16,muted);
    int completed=clampi(time->complete_coded_bits,0,162);
    double energies[2]={0,0};
    /* rfid_diagnostics_bit_energy of the last completed bit, from its samples */
    if(completed)for(int half=0;half<2;half++){
        double sum=0;
        for(int k=0;k<64;k++){
            const Sample *e=&sample[S_ENERGY+half*64+k];
            double value=e->receive_amplitude_v>0?e->receive_v/e->receive_amplitude_v:0;
            sum+=value*value;
        }
        energies[half]=sum/64;
    }
    float bx=r.x+115,bw=r.width-207,bar_max=.8f;
    for(int half=0;half<2;half++){
        float y=r.y+179+half*25;Color color=half?amber:cyan;
        code(half?"Last half":"First half",r.x+12,y,16,muted);
        fast_rect((Rectangle){bx,y+2,bw,15},alpha(muted,.10f));
        fast_rect((Rectangle){bx,y+2,bw*clampf((float)energies[half]/bar_max,0,1),15},color);
        right_code(TextFormat("%.4f",energies[half]),r.x+r.width-12,y,17,color);
    }
    (void)model;
}
static void spectrum_panel(Rectangle r,const RfpTime *time){
    const RfpParameters *p=rfp_parameters();graph_panel(r,"RECEIVE SPECTRUM / DFT");(void)time;
    double fs=16*p->subcarrier_hz;
    float dbv[SPECTRUM_BINS];
    spectrum_of_samples(dbv); /* samples at end-(SPECTRUM_N-1-i)/fs */
    Rectangle plot={r.x+52,r.y+66,r.width-68,104};
    const float min_db=-120,max_db=0;grid(plot,4,4);
    for(int j=0;j<=4;j++)code(TextFormat("%d",-30*j),r.x+8,plot.y+plot.height*j/4-8,15,muted);
    code("dBV pk",r.x+12,r.y+40,16,muted);
    double max_hz=(SPECTRUM_BINS-1)*fs/SPECTRUM_N;
    float marker=plot.x+plot.width*(float)(p->subcarrier_hz/max_hz);
    fast_line((Vector2){marker,plot.y},(Vector2){marker,plot.y+plot.height},1,alpha(amber,.55f));
    code("847.5 kHz",marker+3,plot.y-22,16,amber);
    Vector2 previous={0};
    fast_lines_begin();
    for(int k=0;k<SPECTRUM_BINS;k++){
        Vector2 point={plot.x+plot.width*k/(SPECTRUM_BINS-1),plot.y+plot.height*(1-clampf((dbv[k]-min_db)/(max_db-min_db),0,1))};
        if(k)fast_line(previous,point,1.5f,cyan);previous=point;
    }
    fast_lines_end();
    code("0",plot.x,plot.y+plot.height+6,16,muted);
    right_code(TextFormat("%.3f MHz",max_hz*1e-6),plot.x+plot.width,plot.y+plot.height+6,16,muted);
    code(dbv[64]<=-120?"Subcarrier < -120 dBV":TextFormat("Subcarrier  %+.1f dBV",dbv[64]),r.x+14,r.y+203,17,cyan);
}
void rfid_diagnostics_draw(const RfpTime *time,const RfidModel *model,int width,int height){
    if(!time||!model)return;(void)width;(void)height;
    timer_panel(time);coupling_panel(time,model);
}
/* Every instant the three graphs read, with the expressions they used to evaluate inline. */
static void plan_samples(const RfpTime *time){
    const RfpParameters *p=rfp_parameters();
    wanted_helpers=(int)lab_quality("secondary.rfid_helpers",0);reuse_known=lab_quality("secondary.rfid_reuse",0)>.5f;
    double window=8.0/p->carrier_hz;
    for(int i=0;i<TRACE_N;i++)want(S_CARRIER+i,time->physical_s-window+window*i/(TRACE_N-1));
    double end=fmin(time->physical_s,p->rx_end_s);window=2*p->bit_s;
    for(int i=0;i<TRACE_N;i++)want(S_RECEIVE+i,end-window+window*i/(TRACE_N-1));
    want(S_AMPLITUDE,fmax(end,p->rx_start_s));
    int completed=clampi(time->complete_coded_bits,0,162),bit=clampi(completed-1,0,161);
    if(completed)for(int half=0;half<2;half++)for(int k=0;k<64;k++){
        double cell=1+bit+half*.5+(k+.5)/128.;
        want(S_ENERGY+half*64+k,p->rx_start_s+cell*p->bit_s);
    }
    double fs=16*p->subcarrier_hz;
    for(int i=0;i<SPECTRUM_N;i++)want(S_SPECTRUM+i,end-(SPECTRUM_N-1-i)/fs);
    evaluate_wanted();
}
static double sampling_seconds;
double rfid_diagnostics_sampling_seconds(void){return sampling_seconds;}
static double thread_seconds(void){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return (double)t.tv_sec+t.tv_nsec*1e-9;}
void rfid_diagnostics_graphs(const RfpTime *time,const RfidModel *model,Rectangle area){
    if(!time||!model)return;
    double begin=thread_seconds();
    plan_samples(time);
    sampling_seconds+=thread_seconds()-begin;
    const float height=(area.height-16)/3;
    fast_lines_begin(); /* the three panels in bulk (fast_lines.h): every call in them goes through it */
    carrier_panel((Rectangle){area.x,area.y,area.width,height},time);
    receive_panel((Rectangle){area.x,area.y+height+8,area.width,height},time,model);
    spectrum_panel((Rectangle){area.x,area.y+2*(height+8),area.width,height},time);
    fast_lines_end();
}

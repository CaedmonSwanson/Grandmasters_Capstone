#include "profile.h"
#include "../display.h"
#include "../link/lab_paths.h"
#include <sys/resource.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
typedef struct {unsigned frames;double wall,cpu,submit;float samples[20000];unsigned count;} PhaseStats;
static PhaseStats phases[LAB_PROFILE_PHASES];
static const char *const phase_names[LAB_PROFILE_PHASES]={"tree","rfid","scan","system","title","video","page","player"};
static double last_cpu;
static const char *role_name;
static double cpu_seconds(void){struct rusage r;getrusage(RUSAGE_SELF,&r);return r.ru_utime.tv_sec+r.ru_utime.tv_usec*1e-6+r.ru_stime.tv_sec+r.ru_stime.tv_usec*1e-6;}
static int compare(const void*a,const void*b){float x=*(const float*)a,y=*(const float*)b;return(x>y)-(x<y);}

/* ---- live statistics for tools/crt.py ---------------------------------------
 * Once a second the newest LIVE_KEEP samples are rewritten to a small file in
 * RAM: /dev/shm/ece453-crt-<role>.stats (/tmp where there is no /dev/shm).
 * LAB_STATS_FILE names another file, or "off" disables this. One line a sample:
 *   unix_time seconds frames mean_ms p95_ms worst_ms render_ms cpu_percent rss_mib phase key=value...
 * The ms figures are the intervals between presented frames, so frames/seconds
 * is what the display really received. Nothing here affects what is drawn.
 * Appended to every line: rcpu_ms=, the CPU time of the thread that renders,
 * per frame (the program's other threads are not in it); direct to display
 * also flips= and missed=, the frames shown and the refreshes that showed an
 * old frame again in that second (from the vertical-blank count of each page
 * flip); at the full refresh rate missed is 0. With LAB_FRAME_BUSY=1 also
 * busy_ms=, CPU and GPU work of a frame until the GPU has finished it. */
#define LIVE_KEEP 120
#define LIVE_FRAMES 512
static struct {
    bool enabled,running;char path[256],temporary[264],note[640];
    double second_start,last_frame,cpu_start,render_sum,thread_cpu_start;
    unsigned long long flips_start,missed_start;
    float interval_ms[LIVE_FRAMES];unsigned frames;
    char lines[LIVE_KEEP][920];unsigned line_count,line_at;
} live;
static double monotonic_seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (double)t.tv_sec+t.tv_nsec*1e-9;}
static double thread_cpu_seconds(void){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return (double)t.tv_sec+t.tv_nsec*1e-9;}
static void live_start(const char *role){
    memset(&live,0,sizeof(live));
    const char *chosen=getenv("LAB_STATS_FILE");
    if(chosen&&!strcmp(chosen,"off"))return;
    if(chosen&&*chosen)snprintf(live.path,sizeof(live.path),"%s",chosen);
    else snprintf(live.path,sizeof(live.path),"%s/ece453-crt-%s.stats",access("/dev/shm",W_OK)==0?"/dev/shm":"/tmp",role);
    snprintf(live.temporary,sizeof(live.temporary),"%s.tmp",live.path);live.enabled=true;
}
static void live_write(double now,int phase,double cpu){
    const char *const *names=phase_names;
    double seconds=now-live.second_start,sum=0,worst=0;unsigned n=live.frames<LIVE_FRAMES?live.frames:LIVE_FRAMES;
    for(unsigned i=0;i<n;i++){sum+=live.interval_ms[i];if(live.interval_ms[i]>worst)worst=live.interval_ms[i];}
    qsort(live.interval_ms,n,sizeof(float),compare);
    double thread_cpu=thread_cpu_seconds();unsigned long long flips=0,missed=0;char extra[96];
    int used=snprintf(extra,sizeof(extra)," rcpu_ms=%.2f",live.frames?1000*(thread_cpu-live.thread_cpu_start)/live.frames:0);
    if(lab_display_flip_stats(&flips,&missed))used+=snprintf(extra+used,sizeof(extra)-(size_t)used," flips=%llu missed=%llu",flips-live.flips_start,missed-live.missed_start);
    double busy=lab_display_take_busy_ms();
    if(busy>=0&&used<(int)sizeof(extra))snprintf(extra+used,sizeof(extra)-(size_t)used," busy_ms=%.2f",busy);
    snprintf(live.lines[live.line_at],sizeof(live.lines[0]),"%lld %.3f %u %.2f %.2f %.2f %.2f %.1f %.1f %s %s%s\n",(long long)time(NULL),seconds,live.frames,
        n?sum/n:0,n?live.interval_ms[(n-1)*95/100]:0,worst,live.frames?1000*live.render_sum/live.frames:0,100*(cpu-live.cpu_start)/seconds,
        lab_platform_rss_kb()/1024.0,phase>=0&&phase<LAB_PROFILE_PHASES?names[phase]:"none",live.note,extra);
    live.line_at=(live.line_at+1)%LIVE_KEEP;if(live.line_count<LIVE_KEEP)live.line_count++;
    FILE *f=fopen(live.temporary,"w");
    if(!f){live.enabled=false;return;} /* nowhere to write: stop trying */
    fprintf(f,"# ece453-crt 1 role=%s pid=%d\n# since-start",role_name,(int)getpid());
    for(int i=0;i<LAB_PROFILE_PHASES;i++)fprintf(f," %s=%u/%.1f",names[i],phases[i].frames,phases[i].wall); /* frames/seconds in each phase */
    fputc('\n',f);
    for(unsigned i=0;i<live.line_count;i++)fputs(live.lines[(live.line_at+LIVE_KEEP-live.line_count+i)%LIVE_KEEP],f);
    if(fclose(f)==0)rename(live.temporary,live.path); /* readers never see a half-written file */
    live.second_start=now;live.frames=0;live.render_sum=0;live.cpu_start=cpu;
    live.thread_cpu_start=thread_cpu;live.flips_start=flips;live.missed_start=missed;
}
static void live_frame(int phase,double render_seconds,double cpu){
    if(!live.enabled)return;
    double now=monotonic_seconds();
    if(!live.running){ /* loading time is not a frame */
        live.running=true;live.second_start=live.last_frame=now;live.cpu_start=cpu;live.thread_cpu_start=thread_cpu_seconds();
        lab_display_flip_stats(&live.flips_start,&live.missed_start);return;
    }
    if(live.frames<LIVE_FRAMES)live.interval_ms[live.frames]=(float)((now-live.last_frame)*1000);
    live.frames++;live.last_frame=now;live.render_sum+=render_seconds;
    if(now-live.second_start>=1.0)live_write(now,phase,cpu);
}
bool lab_profile_note_due(void){return live.enabled&&live.running&&monotonic_seconds()-live.second_start>=1.0;}
void lab_profile_note(const char *format,...){
    va_list args;va_start(args,format);vsnprintf(live.note,sizeof(live.note),format,args);va_end(args);
    for(char *c=live.note;*c;c++)if(*c=='\n'||*c=='\r')*c=' ';
}

void lab_profile_start(const char *role){memset(phases,0,sizeof(phases));role_name=role;last_cpu=cpu_seconds();live_start(role);}
void lab_profile_frame(int phase,double render_seconds,double frame_seconds){
    double cpu=cpu_seconds();if(phase>=0&&phase<LAB_PROFILE_PHASES){PhaseStats*p=&phases[phase];p->frames++;p->wall+=frame_seconds;p->cpu+=cpu-last_cpu;p->submit+=render_seconds;if(p->count<20000)p->samples[p->count++]=(float)(frame_seconds*1000);}last_cpu=cpu;
    live_frame(phase,render_seconds,cpu);
}
void lab_profile_finish(void){
    const char *const *names=phase_names;struct rusage r;getrusage(RUSAGE_SELF,&r);
#ifdef __APPLE__
    double mib=r.ru_maxrss/1048576.0;
#else
    double mib=r.ru_maxrss/1024.0;
#endif
    printf("PROFILE %s peak_RSS=%.1f MiB (whole process high-water mark; GPU allocation not separately measured)\n",role_name,mib);
    for(int i=0;i<LAB_PROFILE_PHASES;i++){PhaseStats*p=&phases[i];if(!p->frames)continue;qsort(p->samples,p->count,sizeof(float),compare);
        printf("PROFILE %s %s frames=%u wall=%.3fs FPS=%.2f CPU=%.1f%%-of-one-core submit_mean=%.3fms frame_p95=%.3fms\n",role_name,names[i],p->frames,p->wall,p->frames/p->wall,100*p->cpu/p->wall,1000*p->submit/p->frames,p->samples[(p->count-1)*95/100]);}
    fflush(stdout);
}

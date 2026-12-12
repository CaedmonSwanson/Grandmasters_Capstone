#include "measure.h"
#include <mach/mach_time.h>
#include <string.h>
#include <assert.h>
#include <inttypes.h>
Metrics metrics;
static uint64_t clock_ticks(void){return mach_absolute_time();}
static double tick_ns;
static uint64_t iter_start,iter_time[NB],iter_q[NB];
int q_enter(void){int d=++metrics.level;assert(d<NB);if(d==0)metrics.tree_peak=0;if(d>metrics.tree_peak)metrics.tree_peak=d;metrics.calls[d]++;metrics.by_iter[metrics.iteration]++;return d;}
int q_exit(int d,int reason,int score){metrics.reasons[reason][d]++;if(d==0)metrics.tree_depth[metrics.tree_peak]++;metrics.level--;return score;}
void iter_mark(int depth,int end){
 if(!end){metrics.iteration=depth;iter_start=clock_ticks();}
 else if(depth){iter_time[depth]+=clock_ticks()-iter_start;iter_q[depth]=metrics.by_iter[depth];}
}
#ifdef PROFILE
extern void *chess_profile_addresses[],*search_profile_addresses[],*piece_tables_profile_addresses[];
extern const char *chess_profile_names[],*search_profile_names[],*piece_tables_profile_names[];
extern int chess_profile_count,search_profile_count,piece_tables_profile_count;
static void *addresses[128];static const char *names[128];
static uint64_t calls[128],self[128],qself[128],depth_self[NB],iter_self[NB],last_tick;
static int map[1024],nfunc,sp,stack[2048],qlevels[2048],active_q=-1;
int profile_generation_depth=-1;
static int qfunction[128],genfunction[128];static int running;
static int lookup(void *fn){unsigned p=((uintptr_t)fn>>2)%1024;while(map[p]){int i=map[p]-1;if(addresses[i]==fn)return i;p=(p+1)%1024;}return -1;}
void __cyg_profile_func_enter(void *fn,void *caller){
 (void)caller;if(!running)return;
 uint64_t t=clock_ticks();
 if(sp){uint64_t dt=t-last_tick;self[stack[sp-1]]+=dt;if(active_q>=0){qself[stack[sp-1]]+=dt;depth_self[active_q]+=dt;iter_self[metrics.iteration]+=dt;}}
 int id=lookup(fn);assert(id>=0&&sp<2048);calls[id]++;
 qlevels[sp]=active_q;if(qfunction[id])active_q++;else if(genfunction[id]&&profile_generation_depth>=0)active_q=profile_generation_depth;
 assert(active_q<NB);stack[sp++]=id;
 last_tick=clock_ticks();
}
void __cyg_profile_func_exit(void *fn,void *caller){
 (void)fn;(void)caller;if(!running)return;
 uint64_t t=clock_ticks(),dt=t-last_tick;assert(sp>0);int id=stack[sp-1];self[id]+=dt;
 if(active_q>=0){qself[id]+=dt;depth_self[active_q]+=dt;iter_self[metrics.iteration]+=dt;}
 active_q=qlevels[--sp];last_tick=clock_ticks();
}
#endif
void prof_init(void){
 mach_timebase_info_data_t tb;mach_timebase_info(&tb);tick_ns=(double)tb.numer/tb.denom;
#ifdef PROFILE
 for(int g=0;g<3;g++){
 int n=g==0?chess_profile_count:g==1?search_profile_count:piece_tables_profile_count;
 for(int j=0;j<n;j++){int i=nfunc++;assert(i<128);addresses[i]=g==0?chess_profile_addresses[j]:g==1?search_profile_addresses[j]:piece_tables_profile_addresses[j];names[i]=g==0?chess_profile_names[j]:g==1?search_profile_names[j]:piece_tables_profile_names[j];
 genfunction[i]=!strcmp(names[i],"generate_legal_moves")||!strcmp(names[i],"generate_q_moves");
 qfunction[i]=!strcmp(names[i],"Quiesce")||!strcmp(names[i],"SEE_Quiesce")||!strcmp(names[i],"Delta_Quiesce");
 unsigned at=((uintptr_t)addresses[i]>>2)%1024;while(map[at])at=(at+1)%1024;map[at]=i+1;}}
#endif
}
void prof_start(void){memset(&metrics,0,sizeof metrics);metrics.level=-1;memset(iter_time,0,sizeof iter_time);memset(iter_q,0,sizeof iter_q);
#ifdef PROFILE
 memset(calls,0,sizeof calls);memset(self,0,sizeof self);memset(qself,0,sizeof qself);memset(depth_self,0,sizeof depth_self);memset(iter_self,0,sizeof iter_self);sp=0;active_q=-1;running=1;last_tick=clock_ticks();
#endif
}
void prof_stop(void){
#ifdef PROFILE
 assert(sp==0);running=0;
#endif
 assert(metrics.level==-1);
}
static void arr(FILE *f,const char *name,uint64_t *a,double factor){fprintf(f,",\"%s\":[",name);for(int i=0;i<NB;i++)fprintf(f,"%s%.3f",i?",":"",a[i]*factor);fprintf(f,"]");}
void metric_dump(FILE *f){
 if(COUNT){arr(f,"q_calls",metrics.calls,1);arr(f,"q_tree_depth",metrics.tree_depth,1);arr(f,"q_checks",metrics.checks,1);arr(f,"q_tried",metrics.tried,1);arr(f,"q_available",metrics.available,1);arr(f,"q_skipped",metrics.skipped,1);arr(f,"q_firstcut",metrics.firstcut,1);arr(f,"q_see_reject",metrics.see_reject,1);arr(f,"iteration_q",metrics.by_iter,1);
 const char *n[]={"q_draw","q_terminal","q_standpat","q_cutoff","q_exhausted","q_timeout"};for(int i=0;i<NR;i++)arr(f,n[i],metrics.reasons[i],1);
 fprintf(f,",\"order_nodes\":%llu,\"order_changed\":%llu,\"see_candidates\":%llu,\"see_negative\":%llu",metrics.order_nodes,metrics.order_changed,metrics.see_candidates,metrics.see_negative);}
 arr(f,"iteration_ns",iter_time,tick_ns);
}
void prof_dump(FILE *f){
#ifdef PROFILE
 fprintf(f,",\"functions\":{");for(int i=0;i<nfunc;i++)fprintf(f,"%s\"%s\":{\"calls\":%llu,\"self_ns\":%.3f,\"q_self_ns\":%.3f}",i?",":"",names[i],calls[i],self[i]*tick_ns,qself[i]*tick_ns);fprintf(f,"}");arr(f,"q_depth_self_ns",depth_self,tick_ns);arr(f,"q_iteration_self_ns",iter_self,tick_ns);
#else
 (void)f;
#endif
}

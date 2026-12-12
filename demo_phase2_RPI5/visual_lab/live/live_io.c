/*
 * live_io.c - reading and writing a search session's files (live_data.h).
 *
 * Every file is replaced whole: written beside the old one, then renamed over it,
 * so a reader sees either the old or the new version, never half of one. The state
 * snapshots are also synced to the disk before the rename; progress.txt, rewritten
 * up to ten times a second while a search runs, is not. Every read checks what it
 * reads (magic, version, size, depths, boards, strings) and leaves the caller's copy
 * unchanged when anything is wrong.
 */
#define _POSIX_C_SOURCE 200809L
#include "live_data.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

static bool write_atomic(const char *path,const void *bytes,size_t size){
    char temp[4096];
    if(snprintf(temp,sizeof(temp),"%s.tmp.XXXXXX",path)>=(int)sizeof(temp))return false;
    int fd=mkstemp(temp);if(fd<0)return false;
    FILE *f=fdopen(fd,"wb");if(!f){close(fd);unlink(temp);return false;}
    bool ok=fwrite(bytes,1,size,f)==size;
    if(fflush(f)||fsync(fd))ok=false;
    if(fclose(f))ok=false;
    if(ok&&rename(temp,path))ok=false;
    if(!ok)unlink(temp);return ok;
}
static bool board_valid(const char board[64]){
    int white=0,black=0;for(int i=0;i<64;i++){if(!board[i]||!strchr(" PNBRQKpnbrqk",board[i]))return false;white+=board[i]=='K';black+=board[i]=='k';}return white==1&&black==1;
}
static bool square_valid(int square){return square>=-1&&square<64;}
/* A version 3 state (LAB_LIVE_DEPTH_V3 depths, a stored search recorded before version 4) is the same
 * header and the same iterations, fewer of them: it is read into the version 4 layout, the depths it
 * never had left empty, and then checked like any other. */
#define V3_BYTES (offsetof(LabLiveState,iteration)+(LAB_LIVE_DEPTH_V3+1)*sizeof(LabLiveIteration))
_Static_assert(sizeof(LabLiveIteration)%_Alignof(LabLiveState)==0,"a version 3 state ends with its last iteration");
static bool read_file(const char *path,LabLiveState *out){
    FILE *f=fopen(path,"rb");if(!f)return false;
    LabLiveState value;memset(&value,0,sizeof(value));
    size_t got=fread(&value,1,sizeof(value),f);bool ok=fgetc(f)==EOF&&!ferror(f);fclose(f);
    if(ok&&got==V3_BYTES&&value.magic==LAB_LIVE_MAGIC&&value.version==3u&&value.bytes==V3_BYTES){
        value.version=LAB_LIVE_VERSION;value.bytes=sizeof(value);    /* widened: depths 11-16 stay empty */
        got=sizeof(value);
    }
    ok=ok&&got==sizeof(value);
    if(!ok||value.magic!=LAB_LIVE_MAGIC||value.version!=LAB_LIVE_VERSION||value.bytes!=sizeof(value)||value.completed_depth>LAB_LIVE_DEPTH||value.maximum_depth<1||value.maximum_depth>LAB_LIVE_DEPTH||value.working_depth>value.maximum_depth||value.completed_depth>value.maximum_depth||value.committed_depth>value.completed_depth||value.phase>LAB_LIVE_ERROR)return false;
    if(value.search_finished>1)return false;
    if(value.phase>=LAB_LIVE_OPPONENT&&value.phase<=LAB_LIVE_TERMINAL&&(!value.committed_depth||!value.search_finished))return false;
    if(!isfinite(value.started_at)||!isfinite(value.updated_at)||!memchr(value.error,0,sizeof(value.error))||!memchr(value.bot_white,0,sizeof(value.bot_white))||!memchr(value.bot_black,0,sizeof(value.bot_black))||!memchr(value.own_san,0,sizeof(value.own_san))||!memchr(value.reply_san,0,sizeof(value.reply_san))||!memchr(value.own_uci,0,sizeof(value.own_uci))||!memchr(value.reply_uci,0,sizeof(value.reply_uci))||!memchr(value.result_text,0,sizeof(value.result_text)))return false;
    if(!square_valid(value.own_from)||!square_valid(value.own_to)||!square_valid(value.reply_from)||!square_valid(value.reply_to)||!board_valid(value.root_board)||!board_valid(value.after_our_board)||!board_valid(value.final_board)||value.result<0||value.result>3)return false;
    for(unsigned d=1;d<=LAB_LIVE_DEPTH;d++){
        const LabLiveIteration *it=&value.iteration[d];
        if((d<=value.completed_depth)!=(it->available==1))return false;
        if(!it->available)continue;
        if(d>value.completed_depth||it->depth!=d||it->pv_length<1||it->pv_length>LAB_LIVE_PV||!it->trace_fingerprint||!it->candidates||it->candidates>LAB_LIVE_GEOMETRY_LIMIT||it->visited>it->candidates||it->skipped>it->candidates)return false;
        if(it->stats.available!=1||it->stats.current_depth!=(int)d||it->stats.completed_depth!=(int)d)return false;
        const double times[]={it->stats.seconds,it->stats.iteration_seconds,it->stats.last_iteration_seconds,it->stats.budget_seconds,it->stats.overrun_seconds};
        for(unsigned k=0;k<sizeof(times)/sizeof(times[0]);k++)if(!isfinite(times[k])||times[k]<0)return false;
        for(int p=0;p<it->pv_length;p++)if(it->pv_from[p]<0||it->pv_from[p]>63||it->pv_to[p]<0||it->pv_to[p]>63||!memchr(it->pv_san[p],0,sizeof(it->pv_san[p]))||!memchr(it->pv_uci[p],0,sizeof(it->pv_uci[p])))return false;
        for(int p=0;p<=it->pv_length;p++)if(!board_valid(it->pv_board[p]))return false;
    }
    *out=value;return true;
}
bool lab_live_read_state(const char *session,LabLiveState *out){char p[4096];return snprintf(p,sizeof(p),"%s/state.bin",session)<(int)sizeof(p)&&read_file(p,out);}
bool lab_live_write_state(const char *session,const LabLiveState *state){char p[4096];return snprintf(p,sizeof(p),"%s/state.bin",session)<(int)sizeof(p)&&write_atomic(p,state,sizeof(*state));}
bool lab_live_request(const char *session,unsigned turn){char p[4096],text[32];int n=snprintf(text,sizeof(text),"%u\n",turn);return snprintf(p,sizeof(p),"%s/request.txt",session)<(int)sizeof(p)&&write_atomic(p,text,(size_t)n);}
bool lab_live_read_request(const char *session,unsigned *turn){
    char p[4096],extra;unsigned value;if(snprintf(p,sizeof(p),"%s/request.txt",session)>=(int)sizeof(p))return false;
    FILE *f=fopen(p,"r");if(!f)return false;int n=fscanf(f,"%u %c",&value,&extra);fclose(f);if(n!=1)return false;*turn=value;return true;
}
bool lab_live_finish(const char *session,unsigned turn,unsigned depth){
    if(depth>LAB_LIVE_DEPTH)return false;
    char path[4096],text[64];int n=snprintf(text,sizeof(text),"%u %u\n",turn,depth);
    return snprintf(path,sizeof(path),"%s/finish.txt",session)<(int)sizeof(path)&&write_atomic(path,text,(size_t)n);
}
bool lab_live_read_finish(const char *session,unsigned *turn,unsigned *depth){
    char path[4096],extra;unsigned t,d;
    if(snprintf(path,sizeof(path),"%s/finish.txt",session)>=(int)sizeof(path))return false;
    FILE *file=fopen(path,"r");if(!file)return false;
    int n=fscanf(file,"%u %u %c",&t,&d,&extra);fclose(file);
    if(n!=2||d>LAB_LIVE_DEPTH)return false;
    *turn=t;*depth=d;return true;
}
bool lab_live_trace_path(char*out,unsigned n,const char*session,unsigned turn,unsigned depth){return snprintf(out,n,"%s/turn-%06u/depth-%02u.tsv",session,turn,depth)<(int)n;}
bool lab_live_turn_state_path(char*out,unsigned n,const char*session,unsigned turn){return snprintf(out,n,"%s/turn-%06u/state.bin",session,turn)<(int)n;}
bool lab_live_read_turn(const char*session,unsigned turn,LabLiveState*out){char p[4096];return lab_live_turn_state_path(p,sizeof(p),session,turn)&&read_file(p,out);}
bool lab_live_write_turn(const char*session,const LabLiveState*state){char p[4096];return lab_live_turn_state_path(p,sizeof(p),session,state->turn)&&write_atomic(p,state,sizeof(*state));}
uint64_t lab_live_fingerprint(const char*path){
    FILE*f=fopen(path,"rb");if(!f)return 0;unsigned char data[32768];size_t n;uint64_t h=UINT64_C(14695981039346656037);
    while((n=fread(data,1,sizeof(data),f)))for(size_t i=0;i<n;i++){h^=data[i];h*=UINT64_C(1099511628211);}
    bool ok=!ferror(f);fclose(f);return ok?h:0;
}
/* progress.txt: one short line, replaced whole by rename (no fsync: it is rewritten
 * up to ten times a second, from inside the search). One writer: the worker. */
bool lab_live_write_progress(const char *session,const LabLiveProgress *p){
    char path[4096],temp[4200],text[96];
    if(snprintf(path,sizeof(path),"%s/progress.txt",session)>=(int)sizeof(path)||snprintf(temp,sizeof(temp),"%s.tmp",path)>=(int)sizeof(temp))return false;
    int n=snprintf(text,sizeof(text),"%llu %.3f %u %u\n",(unsigned long long)p->nodes,p->seconds,(unsigned)p->working_depth,(unsigned)p->completed_depth);
    if(n<=0||n>=(int)sizeof(text))return false;
    FILE *f=fopen(temp,"w");if(!f)return false;
    bool ok=fwrite(text,1,(size_t)n,f)==(size_t)n;if(fclose(f))ok=false;
    if(ok&&rename(temp,path))ok=false;
    if(!ok)unlink(temp);return ok;
}
bool lab_live_read_progress(const char *session,LabLiveProgress *out){
    char path[4096],extra;if(snprintf(path,sizeof(path),"%s/progress.txt",session)>=(int)sizeof(path))return false;
    FILE *f=fopen(path,"r");if(!f)return false;
    unsigned long long nodes;double seconds;unsigned working,completed;
    int n=fscanf(f,"%llu %lf %u %u %c",&nodes,&seconds,&working,&completed,&extra);fclose(f);
    if(n!=4||!isfinite(seconds)||seconds<0||working>LAB_LIVE_DEPTH||completed>LAB_LIVE_DEPTH)return false;
    *out=(LabLiveProgress){.nodes=nodes,.seconds=seconds,.working_depth=working,.completed_depth=completed};return true;
}

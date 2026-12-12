#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "live_view.h"
#include "../quality.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#endif

extern char **environ;
typedef struct {
    pthread_t thread;
    bool thread_started,stop,loading,request_pending,seed_taken,finish_requested;
    unsigned desired_turn,loaded_turn;
    int loaded_depth;
    uint64_t generation,pending_generation;
    pid_t child;
    char session[256],error[256];
    LabLiveState state;
    Trace pending;
    void *pending_built;
    unsigned pending_turn;
    int pending_depth;
    /* The next turn, searched and laid out before the presentation cuts to it
     * (live_view_prefetch). busy: the loader thread is importing it now. */
    bool prefetch_active,prefetch_sent,prefetch_done,prefetch_busy,prefetch_taken,cleanup_pending;
    unsigned cleanup_turn;
    unsigned prefetch_turn;
    int prefetch_depth;
    Trace prefetched;
    void *prefetched_built;
    LabLiveState prefetched_state;
} LiveClient;
static LiveClient client;
static pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake=PTHREAD_COND_INITIALIZER;
static LabLiveState shown;
static char shown_error[256];
static bool shown_loading;
/* Lays out an imported trace on the loader thread (main.c: tree_build). */
static void *(*builder)(const Trace *trace);
static void (*builder_release)(void *built);
void live_view_set_builder(void *(*build)(const Trace *trace),void (*release)(void *built)){builder=build;builder_release=release;}
static void release_built(void *built){if(built&&builder_release)builder_release(built);}
static void *build_geometry(const Trace *trace){return builder&&trace->nodes?builder(trace):NULL;}

/* mutex must be held. The UI can observe newer metadata while the background
 * thread is importing an older geometry snapshot; never publish that older
 * revision back over a commit or Stockfish reply. */
static void accept_state(const LabLiveState *state,uint64_t generation){
    if(client.stop||generation!=client.generation||state->turn!=client.desired_turn||state->revision<client.state.revision)return;
    client.state=*state;
    if(state->phase==LAB_LIVE_ERROR)snprintf(client.error,sizeof(client.error),"%s",state->error[0]?state->error:"Live game worker failed.");
}
static void error_text(char *out,size_t size,const char *message){
    if(out&&size)snprintf(out,size,"%s",message);
}
static void discard(Trace *trace){free(trace->nodes);memset(trace,0,sizeof(*trace));}
static double now_seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static bool canceled(uint64_t generation){
    if(!generation)return false;
    pthread_mutex_lock(&mutex);bool value=client.stop||generation!=client.generation;pthread_mutex_unlock(&mutex);
    return value;
}
/* strtol's base-10 rules (leading white space, an optional sign, digits, a
 * value inside int), by hand: millions of rows per depth on the loader thread. */
static bool parse_int(const char **cursor,int *value){
    const char *at=*cursor;
    while(isspace((unsigned char)*at))at++;
    bool negative=*at=='-';if(*at=='-'||*at=='+')at++;
    if(*at<'0'||*at>'9')return false;
    long long n=0;
    while(*at>='0'&&*at<='9'){n=n*10+(*at-'0');if(n>(long long)INT_MAX+1)return false;at++;}
    if(negative)n=-n;
    if(n<INT_MIN||n>INT_MAX)return false;
    *value=(int)n;*cursor=at;return true;
}
static bool parse_row(const char *line,int values[8],char san[20]){
    const char *at=line;
    for(int i=0;i<8;i++){
        if(!parse_int(&at,&values[i])||!isspace((unsigned char)*at))return false;
    }
    while(isspace((unsigned char)*at))at++;
    size_t length=0;while(at[length]&&!isspace((unsigned char)at[length]))length++;
    if(!length||length>=20)return false;
    memcpy(san,at,length);san[length]=0;at+=length;
    while(isspace((unsigned char)*at))at++;
    return !*at;
}
/* The loader thread keeps the union of depths it parsed last for one turn, so
 * a deeper depth of that turn parses only its own file (millions of rows).
 * Published files are immutable and were checked in full when first read; the
 * cached depths must still match the metadata's record counts and fingerprints. */
static struct { char session[256]; unsigned turn,depth; uint64_t fingerprint[LAB_LIVE_DEPTH+1]; uint32_t candidates[LAB_LIVE_DEPTH+1]; Trace trace; } parsed;
static void parsed_forget(void){free(parsed.trace.nodes);memset(&parsed,0,sizeof(parsed));}
static unsigned parsed_depths(const char *session,const LabLiveState *state){
    if(!parsed.trace.nodes||strcmp(parsed.session,session)||parsed.turn!=state->turn||parsed.depth>=state->completed_depth)return 0;
    for(unsigned d=1;d<=parsed.depth;d++)
        if(parsed.fingerprint[d]!=state->iteration[d].trace_fingerprint||parsed.candidates[d]!=state->iteration[d].candidates)return 0;
    return parsed.depth;
}
static void parsed_keep(const char *session,const LabLiveState *state,const Trace *trace){
    Node *copy=malloc(((size_t)trace->count+1)*sizeof(*copy));
    parsed_forget();if(!copy)return;
    memcpy(copy,trace->nodes,((size_t)trace->count+1)*sizeof(*copy));
    snprintf(parsed.session,sizeof(parsed.session),"%s",session);parsed.turn=state->turn;parsed.depth=state->completed_depth;
    for(unsigned d=1;d<=parsed.depth;d++){parsed.fingerprint[d]=state->iteration[d].trace_fingerprint;parsed.candidates[d]=state->iteration[d].candidates;}
    parsed.trace=*trace;parsed.trace.nodes=copy;
}
static unsigned last_parsed_rows; /* rows read from files by the last load_trace (for the log) */
static bool load_trace(const char *session,const LabLiveState *state,Trace *out,
                       char *error,size_t error_size,uint64_t generation,bool cache){
    Trace result={0};char message[256]={0};last_parsed_rows=0;
    unsigned complete=state->completed_depth;
    if(complete<1||complete>LAB_LIVE_DEPTH){error_text(error,error_size,"No completed iteration is available.");return false;}
    size_t total=0;
    for(unsigned d=1;d<=complete;d++){
        const LabLiveIteration *iteration=&state->iteration[d];
        if(!iteration->available||iteration->depth!=d||!iteration->candidates||!iteration->trace_fingerprint||
           iteration->candidates>LAB_TRACE_MAX_NODES||total>LAB_TRACE_MAX_NODES-iteration->candidates){
            error_text(error,error_size,"Invalid live iteration metadata or geometry limit exceeded.");return false;
        }
        total+=iteration->candidates;
    }
    result.nodes=calloc(total+1,sizeof(*result.nodes));
    if(!result.nodes){error_text(error,error_size,"Cannot allocate live search geometry.");return false;}
    unsigned reused=cache?parsed_depths(session,state):0;int reused_count=0;
    if(reused){
        reused_count=parsed.trace.count;
        memcpy(result.nodes,parsed.trace.nodes,((size_t)reused_count+1)*sizeof(*result.nodes));
        result.count=reused_count;result.max_ply=parsed.trace.max_ply;memcpy(result.roots,parsed.trace.roots,sizeof(result.roots));
    }
    for(unsigned depth=reused+1;depth<=complete;depth++){
        char path[4096];
        if(canceled(generation)){snprintf(message,sizeof(message),"Search import canceled.");goto fail;}
        if(!lab_live_trace_path(path,sizeof(path),session,state->turn,depth)){snprintf(message,sizeof(message),"Live trace path is too long.");goto fail;}
        FILE *file=fopen(path,"rb");
        if(!file){snprintf(message,sizeof(message),"Cannot open turn %u depth %u trace: %s",state->turn,depth,strerror(errno));goto fail;}
        /* The whole file at once (tens of megabytes), then its lines in place:
         * the same rows, limits and fingerprint as reading it line by line. */
        struct stat info;char *data=NULL;size_t size=0;bool valid=fstat(fileno(file),&info)==0&&info.st_size>=0;
        if(valid){size=(size_t)info.st_size;data=malloc(size+1);valid=data&&fread(data,1,size,file)==size&&fgetc(file)==EOF&&!ferror(file);}
        fclose(file);
        int local_count=0,offset=result.count;uint64_t hash=UINT64_C(14695981039346656037);
        if(valid)for(size_t j=0;j<size;j++){hash^=(unsigned char)data[j];hash*=UINT64_C(1099511628211);}
        char *line=data,*end=data?data+size:NULL;
        while(valid&&line<end){
            char *newline=memchr(line,'\n',(size_t)(end-line));
            size_t length=newline?(size_t)(newline-line)+1:(size_t)(end-line);
            if(length>4096||memchr(line,0,length)){valid=false;break;}
            char *row=line;line+=length;
            if(row[0]=='#'||row[0]=='\n'||row[0]=='\r')continue;
            row[length-(newline?1:0)]=0; /* the newline (or the byte after the file) ends the row */
            int v[8];Node node={0};
            if(!parse_row(row,v,node.san)||v[0]!=local_count+1||v[0]>(int)state->iteration[depth].candidates||
               v[1]<0||v[1]>=v[0]||v[2]<0||v[2]>64||v[3]!=(int)depth||v[4]<0||v[4]>4||
               v[5]<0||v[5]>127||v[7]<0||v[7]>(int)state->iteration[depth].candidates||
               ((v[0]==1)!=(v[1]==0))){valid=false;break;}
            node.parent=v[1]?v[1]+offset:0;node.ply=v[2];node.iteration=v[3];node.status=v[4];node.flags=v[5];node.score=v[6];node.best=v[7]?v[7]+offset:0;
            if((node.parent&&node.ply!=result.nodes[node.parent].ply+1)||(!node.parent&&node.ply!=0)){valid=false;break;}
            result.nodes[++result.count]=node;local_count++;
            if(node.ply>result.max_ply)result.max_ply=node.ply;
            if(!(local_count&4095)&&canceled(generation)){valid=false;break;}
        }
        free(data);
        if(!valid||local_count!=(int)state->iteration[depth].candidates||hash!=state->iteration[depth].trace_fingerprint){
            snprintf(message,sizeof(message),"Turn %u depth %u trace failed its structure/fingerprint check.",state->turn,depth);goto fail;
        }
        for(int id=offset+1;id<=result.count;id++){
            const Node *node=&result.nodes[id];
            if(node->best&&(node->best<=id||result.nodes[node->best].parent!=id)){
                snprintf(message,sizeof(message),"Turn %u depth %u has an invalid preferred child.",state->turn,depth);goto fail;
            }
        }
        result.roots[depth]=offset+1;
    }
    /* Iterations are separate trees: only the new depths' nodes need links. */
    for(int id=result.count;id>reused_count;id--){
        Node *node=&result.nodes[id];node->size++;
        if(node->parent){Node *parent=&result.nodes[node->parent];parent->size+=node->size;node->next=parent->first;parent->first=id;}
    }
    result.iterations=result.deepest=(int)complete;
    if(canceled(generation)){snprintf(message,sizeof(message),"Search import canceled.");goto fail;}
    last_parsed_rows=(unsigned)(result.count-reused_count);
    if(cache)parsed_keep(session,state,&result);
    *out=result;error_text(error,error_size,"");return true;
fail:
    discard(&result);error_text(error,error_size,message);return false;
}
bool live_view_load_trace(const char *session,const LabLiveState *state,Trace *out,char *error,size_t size){
    if(!session||!state||!out){error_text(error,size,"Missing live trace input.");return false;}
    return load_trace(session,state,out,error,size,0,false);
}
static void sleep_until_poll(void){
    struct timespec until;clock_gettime(CLOCK_REALTIME,&until);until.tv_nsec+=50000000;
    if(until.tv_nsec>=1000000000){until.tv_sec++;until.tv_nsec-=1000000000;}
    pthread_mutex_lock(&mutex);if(!client.stop&&!client.request_pending)pthread_cond_timedwait(&wake,&mutex,&until);pthread_mutex_unlock(&mutex);
}
static unsigned next_import_depth(const LabLiveState *state,bool seed_taken){
    if(seed_taken)return state->completed_depth;
    unsigned seed=state->maximum_depth<6?state->maximum_depth:6;
    if(state->completed_depth>=seed)return seed;
    /* A completed shorter search is still usable. While the engine is running,
     * avoid repeatedly rebuilding depths 1..5 before the requested seed exists. */
    bool finished=state->search_finished||state->phase==LAB_LIVE_OPPONENT||state->phase==LAB_LIVE_READY||state->phase==LAB_LIVE_TERMINAL;
    return finished?state->completed_depth:0;
}
/* The next turn: ask the worker to start it, then import and lay out its
 * startup depth exactly as the turn's own seed would be, into a separate slot.
 * Nothing the presentation shows changes until live_view_request_turn. */
static void remove_tree(const char *path,int depth);
static void prefetch_step(const LabLiveState *newest){
    pthread_mutex_lock(&mutex);
    bool want=client.prefetch_active&&!client.prefetch_done&&!client.stop;unsigned turn=client.prefetch_turn;
    pthread_mutex_unlock(&mutex);
    if(!want)return;
    LabLiveState state;bool found=newest&&newest->turn==turn;
    if(found)state=*newest;else found=lab_live_read_turn(client.session,turn,&state);
    if(!found){
        pthread_mutex_lock(&mutex);bool send=client.prefetch_active&&client.prefetch_turn==turn&&!client.prefetch_sent;if(send)client.prefetch_sent=true;pthread_mutex_unlock(&mutex);
        if(send){
            if(lab_live_request(client.session,turn)){printf("Live prefetch: turn %u requested\n",turn+1);fflush(stdout);}
            else{printf("Live prefetch: cannot request turn %u: %s\n",turn+1,strerror(errno));fflush(stdout);}
        }
        return;
    }
    if(state.phase==LAB_LIVE_ERROR||state.turn!=turn){
        pthread_mutex_lock(&mutex);if(client.prefetch_turn==turn)client.prefetch_done=true;pthread_mutex_unlock(&mutex);return;
    }
    unsigned depth=next_import_depth(&state,false);
    if(!depth)return; /* the startup depth is not complete yet */
    pthread_mutex_lock(&mutex);
    bool still=client.prefetch_active&&client.prefetch_turn==turn&&!client.prefetch_done&&!client.stop;if(still)client.prefetch_busy=true;
    pthread_mutex_unlock(&mutex);
    if(!still)return;
    LabLiveState import=state;import.completed_depth=depth;
    Trace result={0};char error[256]={0};
    /* Not cancelable by the cut: if the presentation reaches the next turn
     * while this runs, the result is handed over as that turn's seed. */
    double started=now_seconds();
    bool ok=load_trace(client.session,&import,&result,error,sizeof(error),0,true);
    double parsed_at=now_seconds();unsigned rows=last_parsed_rows;
    void *built=ok?build_geometry(&result):NULL,*superseded_built=NULL;Trace superseded={0};
    if(ok)printf("Live import: turn %u depth %u (next turn): %d nodes, %u rows read, parsed in %.0f ms, laid out in %.0f ms\n",turn+1,depth,result.count,rows,(parsed_at-started)*1e3,(now_seconds()-parsed_at)*1e3);
    pthread_mutex_lock(&mutex);
    client.prefetch_busy=false;
    if(client.stop||!client.prefetch_active||client.prefetch_turn!=turn){ /* withdrawn: drop it */ }
    else if(!ok){client.prefetch_done=true;printf("Live prefetch: turn %u depth %u not imported: %s\n",turn+1,depth,error);}
    else if(turn==client.desired_turn){
        /* The cut came first: deliver it as the turn's own startup depth. */
        client.prefetch_done=client.prefetch_taken=true;client.prefetch_depth=(int)depth;
        if(!(client.loaded_turn==turn&&client.loaded_depth>=(int)depth)){
            superseded=client.pending;superseded_built=client.pending_built;client.pending=result;client.pending_built=built;client.pending_turn=turn;
            client.pending_depth=(int)depth;client.pending_generation=client.generation;client.loaded_turn=turn;client.loaded_depth=(int)depth;
            result=(Trace){0};built=NULL;
        }
    }else{
        client.prefetched=result;client.prefetched_built=built;client.prefetched_state=state;client.prefetch_depth=(int)depth;client.prefetch_done=true;
        result=(Trace){0};built=NULL;
        printf("Live prefetch: turn %u depth %u imported and laid out (%d recorded nodes)\n",turn+1,depth,client.prefetched.count);
    }
    fflush(stdout);
    pthread_mutex_unlock(&mutex);
    discard(&superseded);discard(&result);release_built(superseded_built);release_built(built);
}
static void *background(void *unused){
    (void)unused;unsigned attempted_turn=UINT_MAX,attempted_depth=0;uint64_t attempted_generation=0;
#ifdef __linux__
    /* LAB_LOADER_NICE=N (knob, default 0 = off): the loader thread at nice N.
     * Tried at 10 against the single late frames while it lays out a depth
     * (optlog/show.txt, final round): no change, so they are not a matter of
     * CPU time; left off. */
    const char *nice_setting=getenv("LAB_LOADER_NICE");int nice_value=nice_setting&&*nice_setting?atoi(nice_setting):0;
    if(nice_value>0&&setpriority(PRIO_PROCESS,(id_t)syscall(SYS_gettid),nice_value))perror("live view: loader priority");
#endif
    for(;;){
        pthread_mutex_lock(&mutex);
        bool stop=client.stop,request=client.request_pending;unsigned desired=client.desired_turn;uint64_t generation=client.generation;
        client.request_pending=false;pthread_mutex_unlock(&mutex);
        if(stop)break;
        LabLiveState newest={0},state={0};bool have_newest=lab_live_read_state(client.session,&newest);
        bool found=have_newest&&newest.turn==desired;
        if(found)state=newest;else found=lab_live_read_turn(client.session,desired,&state);
        /* A past turn uses immutable cached state. Never rewind the worker's
         * authoritative game when the user revisits an older presentation. */
        if(request&&!found&&(!have_newest||desired>newest.turn)){
            if(!lab_live_request(client.session,desired)){
                pthread_mutex_lock(&mutex);if(generation==client.generation)snprintf(client.error,sizeof(client.error),"Cannot request turn %u: %s",desired,strerror(errno));pthread_mutex_unlock(&mutex);
            }
        }
        if(have_newest&&newest.phase==LAB_LIVE_ERROR){state=newest;found=true;}
        if(found){
            state.error[sizeof(state.error)-1]=0;state.result_text[sizeof(state.result_text)-1]=0;
            state.bot_white[sizeof(state.bot_white)-1]=state.bot_black[sizeof(state.bot_black)-1]=0;
            pthread_mutex_lock(&mutex);
            accept_state(&state,generation);
            unsigned depth=next_import_depth(&state,client.seed_taken);
            bool loaded=client.loaded_turn==desired&&client.loaded_depth>=(int)depth;
            pthread_mutex_unlock(&mutex);
            bool same_attempt=attempted_generation==generation&&attempted_turn==desired&&attempted_depth==depth;
            if(state.turn==desired&&depth&&!loaded&&!same_attempt&&state.phase!=LAB_LIVE_ERROR){
                attempted_generation=generation;attempted_turn=desired;attempted_depth=depth;
                pthread_mutex_lock(&mutex);if(generation==client.generation)client.loading=true;pthread_mutex_unlock(&mutex);
                /* Publish the depth-6 seed before parsing later iterations,
                 * even if the engine has already completed depth 9 or 10. It
                 * cannot be superseded until the presentation takes ownership. */
                LabLiveState import=state;import.completed_depth=depth;
                double started=now_seconds();
                Trace result={0};char error[256]={0};bool ok=load_trace(client.session,&import,&result,error,sizeof(error),generation,true);
                double parsed_at=now_seconds();unsigned rows=last_parsed_rows;
                /* The layout and vertex arrays are built here too, so the render
                 * thread only uploads them. NULL: main.c lays out the trace itself. */
                void *built=ok&&!canceled(generation)?build_geometry(&result):NULL,*superseded_built=NULL;
                if(ok){printf("Live import: turn %u depth %u: %d nodes, %u rows read, parsed in %.0f ms, laid out in %.0f ms\n",desired+1,depth,result.count,rows,(parsed_at-started)*1e3,(now_seconds()-parsed_at)*1e3);fflush(stdout);}
                Trace superseded={0};pthread_mutex_lock(&mutex);
                if(generation==client.generation&&!client.stop){
                    client.loading=false;
                    if(ok){superseded=client.pending;superseded_built=client.pending_built;client.pending=result;client.pending_built=built;
                        client.pending_turn=desired;client.pending_depth=(int)depth;client.pending_generation=generation;
                        client.loaded_turn=desired;client.loaded_depth=(int)depth;client.error[0]=0;result=(Trace){0};built=NULL;}
                    else snprintf(client.error,sizeof(client.error),"%s",error);
                }
                pthread_mutex_unlock(&mutex);discard(&superseded);discard(&result);release_built(superseded_built);release_built(built);
            }
        }
        prefetch_step(have_newest?&newest:NULL);
        pthread_mutex_lock(&mutex);bool cleanup=client.cleanup_pending;unsigned old_turn=client.cleanup_turn;client.cleanup_pending=false;pthread_mutex_unlock(&mutex);
        if(cleanup){char old[600];if(snprintf(old,sizeof(old),"%s/turn-%06u",client.session,old_turn)<(int)sizeof(old))remove_tree(old,1);}
        sleep_until_poll();
    }
    return NULL;
}
/* On a Pi the session lives in RAM (LAB_LIVE_DIR=/dev/shm) and is about 22 MB
 * per turn, so finished turns and closed sessions are removed when
 * LAB_LIVE_CLEANUP=1. Without it nothing is deleted, as on the laptop. */
static bool cleanup_enabled(void){const char *v=getenv("LAB_LIVE_CLEANUP");return v&&*v&&*v!='0';}
/* Last part of a file in the session folder, copied to stdout. */
static void print_log_tail(const char *name){
    char path[640],text[1601];if(snprintf(path,sizeof(path),"%s/%s",client.session,name)>=(int)sizeof(path))return;
    FILE *f=fopen(path,"rb");if(!f)return;
    long size=0;if(!fseek(f,0,SEEK_END))size=ftell(f);
    size_t n=0;if(size>0&&!fseek(f,size>1600?size-1600:0,SEEK_SET))n=fread(text,1,sizeof(text)-1,f);
    fclose(f);text[n]=0;
    if(n)printf("---- %s, last %zu bytes ----\n%s%s",name,n,text,text[n-1]=='\n'?"":"\n");
}
static void remove_tree(const char *path,int depth){
    if(!strstr(path,"/ece453-live-")||depth>3)return; /* never anything but a session */
    DIR *dir=opendir(path);
    if(dir){
        struct dirent *entry;
        while((entry=readdir(dir))){
            if(!strcmp(entry->d_name,".")||!strcmp(entry->d_name,".."))continue;
            char child[600];struct stat st;
            if(snprintf(child,sizeof(child),"%s/%s",path,entry->d_name)>=(int)sizeof(child)||lstat(child,&st))continue;
            if(S_ISDIR(st.st_mode))remove_tree(child,depth+1);else unlink(child);
        }
        closedir(dir);
    }
    rmdir(path);
}
static void child_stop(void){
    pid_t child=client.child;if(child<=0)return;
    kill(-child,SIGTERM);kill(child,SIGTERM);
    int status;struct timespec pause={0,10000000};
    for(int i=0;i<200;i++){
        pid_t done=waitpid(child,&status,WNOHANG);
        if(done==child||(done<0&&errno==ECHILD)){client.child=-1;return;}
        nanosleep(&pause,NULL);
    }
    kill(-child,SIGKILL);kill(child,SIGKILL);while(waitpid(child,&status,0)<0&&errno==EINTR){}
    client.child=-1;
}
/* live.capacity (config/quality.conf; render thread, read when a game's worker
 * starts): geometry records the worker keeps per completed iteration, passed as
 * --capacity and clamped to what the worker accepts. Default and ORIGINAL value:
 * LAB_LIVE_GEOMETRY_DEFAULT. Logged at start and whenever it changes. */
static unsigned live_capacity(void){
    /* The loader holds all of a turn's completed depths at once (LAB_TRACE_MAX_NODES):
     * seven full depths must fit, or a deep turn fails to load and the game restarts. */
    const unsigned most=LAB_TRACE_MAX_NODES/7u<LAB_LIVE_GEOMETRY_LIMIT?LAB_TRACE_MAX_NODES/7u:LAB_LIVE_GEOMETRY_LIMIT;
    float value=lab_quality("live.capacity",(float)LAB_LIVE_GEOMETRY_DEFAULT);
    unsigned capacity=!(value==value)?LAB_LIVE_GEOMETRY_DEFAULT:value<16384?16384u:value>(float)most?most:(unsigned)(value+.5f);
    static unsigned logged;
    if(capacity!=logged){
        printf("Live: recording up to %u geometry records per iteration%s\n",capacity,
               value==value&&value>(float)most?" (live.capacity asked for more than the loader can hold for a whole turn)":"");
        fflush(stdout);logged=capacity;
    }
    return capacity;
}
/* A new session: a fresh folder, the worker (args: its command line, NULL-terminated;
 * args[2] is set to the folder) and the loader thread. */
static bool start_session(char **args,int depth,int time_ms,int most_ms){
    live_view_close();memset(&client,0,sizeof(client));memset(&shown,0,sizeof(shown));shown_error[0]=0;shown_loading=false;
    client.child=-1;client.loaded_turn=UINT_MAX;client.generation=1;client.request_pending=true;
    if(depth<1||depth>LAB_LIVE_DEPTH||time_ms<1||time_ms>most_ms){snprintf(shown_error,sizeof(shown_error),"Invalid live search depth or time budget.");return false;}
    const char *base=getenv("LAB_LIVE_DIR");if(!base||!*base)base="/tmp";
    snprintf(client.session,sizeof(client.session),"%s/ece453-live-XXXXXX",base);
    if(!mkdtemp(client.session)){snprintf(shown_error,sizeof(shown_error),"Cannot create live game session: %s",strerror(errno));return false;}
    shown=(LabLiveState){.magic=LAB_LIVE_MAGIC,.version=LAB_LIVE_VERSION,.bytes=sizeof(LabLiveState),.maximum_depth=(unsigned)depth,.search_ms=(unsigned)time_ms,.opponent_elo=2000,.phase=LAB_LIVE_STARTING,.own_from=-1,.own_to=-1,.reply_from=-1,.reply_to=-1};
    static const char initial_board[65]="RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
    memcpy(shown.root_board,initial_board,64);memcpy(shown.after_our_board,initial_board,64);memcpy(shown.final_board,initial_board,64);
    snprintf(shown.bot_white,sizeof(shown.bot_white),"pc_tb_killer_TT_ID_PV_SEE");snprintf(shown.bot_black,sizeof(shown.bot_black),"Stockfish 2000");client.state=shown;
    char log[512];snprintf(log,sizeof(log),"%s/worker.log",client.session);args[2]=client.session;
    posix_spawn_file_actions_t actions;posix_spawnattr_t attributes;
    posix_spawn_file_actions_init(&actions);posix_spawn_file_actions_addopen(&actions,STDOUT_FILENO,log,O_WRONLY|O_CREAT|O_TRUNC,0600);posix_spawn_file_actions_adddup2(&actions,STDOUT_FILENO,STDERR_FILENO);
    posix_spawnattr_init(&attributes);posix_spawnattr_setflags(&attributes,POSIX_SPAWN_SETPGROUP);posix_spawnattr_setpgroup(&attributes,0);
    int rc=posix_spawn(&client.child,args[0],&actions,&attributes,args,environ);
    posix_spawnattr_destroy(&attributes);posix_spawn_file_actions_destroy(&actions);
    if(rc){client.child=-1;snprintf(shown_error,sizeof(shown_error),"Cannot start live game worker: %s",strerror(rc));return false;}
    rc=pthread_create(&client.thread,NULL,background,NULL);
    if(rc){snprintf(shown_error,sizeof(shown_error),"Cannot start search loader: %s",strerror(rc));child_stop();return false;}
    client.thread_started=true;
    printf("Live game session: %s\n",client.session);fflush(stdout);return true;
}
bool live_view_start(const char *stockfish,int depth,int time_ms){
    char depth_arg[16],time_arg[16],capacity_arg[16];snprintf(depth_arg,sizeof(depth_arg),"%d",depth);snprintf(time_arg,sizeof(time_arg),"%d",time_ms);
    snprintf(capacity_arg,sizeof(capacity_arg),"%u",live_capacity());
    char *args[16]={"build/live_game_worker","--session","","--depth",depth_arg,"--time-ms",time_arg,"--sf-ms","500","--defer-commit","--capacity",capacity_arg,NULL};
    if(stockfish&&*stockfish){args[12]="--stockfish";args[13]=(char*)stockfish;args[14]=NULL;}
    return start_session(args,depth,time_ms,40000);
}
bool live_view_start_search(const char *moves,int depth,int time_ms){
    char depth_arg[16],time_arg[16],capacity_arg[16];snprintf(depth_arg,sizeof(depth_arg),"%d",depth);snprintf(time_arg,sizeof(time_arg),"%d",time_ms);
    snprintf(capacity_arg,sizeof(capacity_arg),"%u",live_capacity());
    char *args[16]={"build/live_game_worker","--session","","--depth",depth_arg,"--time-ms",time_arg,"--capacity",capacity_arg,"--search",(char*)moves,NULL};
    return start_session(args,depth,time_ms,99000);
}
void live_view_poll(void){
    if(!client.thread_started)return;
    pthread_mutex_lock(&mutex);unsigned desired=client.desired_turn;uint64_t generation=client.generation;pthread_mutex_unlock(&mutex);
    /* Only the small atomic metadata snapshot is read here. Multi-megabyte
     * traces stay on the loader thread, so committing a move and receiving
     * Stockfish's reply remain visible during a deeper geometry import. */
    LabLiveState newest;bool found=lab_live_read_state(client.session,&newest);
    if(!found||newest.turn!=desired)found=lab_live_read_turn(client.session,desired,&newest);
    pthread_mutex_lock(&mutex);
    if(found)accept_state(&newest,generation);
    shown=client.state;snprintf(shown_error,sizeof(shown_error),"%s",client.error);shown_loading=client.loading;pthread_mutex_unlock(&mutex);
    if(client.child>0){
        int status;pid_t done=waitpid(client.child,&status,WNOHANG);
        if(done==client.child){
            kill(-client.child,SIGTERM);
            client.child=-1;
            if(shown.phase!=LAB_LIVE_TERMINAL){
                snprintf(shown_error,sizeof(shown_error),WIFEXITED(status)?"Live game worker exited (%d). See worker.log.":"Live game worker stopped by signal %d. See worker.log.",WIFEXITED(status)?WEXITSTATUS(status):WTERMSIG(status));
                /* The session folder may be removed on restart (LAB_LIVE_CLEANUP), so keep the reason in this program's own log. */
                printf("%s\n",shown_error);print_log_tail("worker.log");print_log_tail("stockfish.log");fflush(stdout);
                pthread_mutex_lock(&mutex);snprintf(client.error,sizeof(client.error),"%s",shown_error);client.state.phase=LAB_LIVE_ERROR;client.stop=true;pthread_cond_signal(&wake);pthread_mutex_unlock(&mutex);shown.phase=LAB_LIVE_ERROR;
            }
        }
    }
}
bool live_view_request_turn(unsigned turn){
    if(!client.thread_started)return false;
    pthread_mutex_lock(&mutex);
    if(turn!=client.desired_turn){
        /* Turns are immutable and never revisited once the show moves on. The
         * files are removed on the loader thread: freeing tens of megabytes of
         * RAM-disk pages here would hold up the frame that cuts to the turn. */
        if(cleanup_enabled()&&turn>=2){client.cleanup_turn=turn-2;client.cleanup_pending=true;}
        client.desired_turn=turn;client.generation++;client.request_pending=true;client.loading=false;client.error[0]=0;client.loaded_turn=UINT_MAX;client.loaded_depth=0;client.seed_taken=false;client.finish_requested=false;
        discard(&client.pending);release_built(client.pending_built);client.pending_built=NULL;
        LabLiveState fresh={.magic=LAB_LIVE_MAGIC,.version=LAB_LIVE_VERSION,.bytes=sizeof(LabLiveState),.turn=turn,.phase=LAB_LIVE_STARTING,.maximum_depth=client.state.maximum_depth,.search_ms=client.state.search_ms,.opponent_elo=2000,.own_from=-1,.own_to=-1,.reply_from=-1,.reply_to=-1};
        memcpy(fresh.bot_white,client.state.bot_white,sizeof(fresh.bot_white));memcpy(fresh.bot_black,client.state.bot_black,sizeof(fresh.bot_black));
        memcpy(fresh.root_board,client.state.final_board,64);memcpy(fresh.after_our_board,fresh.root_board,64);memcpy(fresh.final_board,fresh.root_board,64);
        if(client.prefetch_active&&client.prefetch_turn==turn){
            /* The next turn was prepared ahead (live_view_prefetch): its real
             * state is shown at once, and its startup depth is already in the
             * presentation's hands, handed over now, or arriving from the import
             * still running; either way it is not imported a second time. */
            if(client.prefetched_state.magic==LAB_LIVE_MAGIC&&client.prefetched_state.turn==turn)fresh=client.prefetched_state;
            if(client.prefetch_taken){client.loaded_turn=turn;client.loaded_depth=client.prefetch_depth;client.seed_taken=true;}
            else if(client.prefetched.nodes){
                client.pending=client.prefetched;client.pending_built=client.prefetched_built;client.pending_turn=turn;client.pending_depth=client.prefetch_depth;
                client.pending_generation=client.generation;client.loaded_turn=turn;client.loaded_depth=client.prefetch_depth;
                client.prefetched=(Trace){0};client.prefetched_built=NULL;client.prefetch_taken=true;
            }
            if(!client.prefetch_busy)client.prefetch_active=false;
        }else if(client.prefetch_active){
            if(!client.prefetch_busy)client.prefetch_active=false;
            discard(&client.prefetched);release_built(client.prefetched_built);client.prefetched_built=NULL;
        }
        client.state=fresh;
        shown=fresh;shown_error[0]=0;shown_loading=false;pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&mutex);return true;
}
bool live_view_finish_turn(unsigned turn,unsigned depth){
    if(!client.thread_started||depth>LAB_LIVE_DEPTH)return false;
    char session[sizeof(client.session)];uint64_t generation;
    pthread_mutex_lock(&mutex);
    if(client.stop||turn!=client.desired_turn){pthread_mutex_unlock(&mutex);return false;}
    if(client.finish_requested){pthread_mutex_unlock(&mutex);return true;}
    generation=client.generation;memcpy(session,client.session,sizeof(session));
    pthread_mutex_unlock(&mutex);
    /* Deliberately independent of the loader thread: a multi-million-node
     * import must not hold up the small request that stops the engine. */
    bool sent=lab_live_finish(session,turn,depth);int saved_errno=errno;
    pthread_mutex_lock(&mutex);
    if(generation==client.generation){
        if(sent)client.finish_requested=true;
        else snprintf(client.error,sizeof(client.error),"Cannot finish turn %u: %s",turn,strerror(saved_errno));
    }
    pthread_mutex_unlock(&mutex);
    return sent;
}
const LabLiveState *live_view_state(void){return &shown;}
bool live_view_take_trace(Trace *out,unsigned *turn,int *depth){
    void *built=NULL;bool found=live_view_take_built(out,&built,turn,depth);
    release_built(built);return found;
}
bool live_view_take_built(Trace *out,void **built,unsigned *turn,int *depth){
    if(!out)return false;bool found=false;
    if(built)*built=NULL;
    pthread_mutex_lock(&mutex);
    if(client.pending.nodes&&client.pending_generation==client.generation){
        *out=client.pending;client.pending=(Trace){0};if(turn)*turn=client.pending_turn;if(depth)*depth=client.pending_depth;found=true;
        if(built)*built=client.pending_built;else release_built(client.pending_built);
        client.pending_built=NULL;
        unsigned seed=client.state.maximum_depth<6?client.state.maximum_depth:6;
        bool finished=client.state.search_finished||client.state.phase==LAB_LIVE_OPPONENT||client.state.phase==LAB_LIVE_READY||client.state.phase==LAB_LIVE_TERMINAL;
        if(client.pending_depth>=(int)seed||(finished&&client.pending_depth>=(int)client.state.completed_depth))client.seed_taken=true;
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&mutex);return found;
}
bool live_view_prefetch(unsigned turn){
    if(!client.thread_started)return false;
    pthread_mutex_lock(&mutex);
    bool ok=!client.stop&&turn==client.desired_turn+1;
    if(ok&&!(client.prefetch_active&&client.prefetch_turn==turn)){
        if(client.prefetch_busy){ok=false;} /* an import for another turn is finishing; ask again next frame */
        else{
            discard(&client.prefetched);release_built(client.prefetched_built);client.prefetched_built=NULL;
            memset(&client.prefetched_state,0,sizeof(client.prefetched_state));
            client.prefetch_active=true;client.prefetch_turn=turn;client.prefetch_depth=0;
            client.prefetch_sent=client.prefetch_done=client.prefetch_taken=false;
            pthread_cond_signal(&wake);
        }
    }
    pthread_mutex_unlock(&mutex);return ok;
}
bool live_view_take_prefetch(Trace *out,void **built,LabLiveState *state,unsigned *turn,int *depth){
    bool found=false;
    pthread_mutex_lock(&mutex);
    if(client.prefetch_active&&client.prefetched.nodes&&client.prefetch_turn==client.desired_turn+1){
        *out=client.prefetched;*built=client.prefetched_built;*state=client.prefetched_state;*turn=client.prefetch_turn;*depth=client.prefetch_depth;
        client.prefetched=(Trace){0};client.prefetched_built=NULL;client.prefetch_taken=true;found=true;
    }
    pthread_mutex_unlock(&mutex);return found;
}
bool live_view_loading(void){return shown_loading;}
const char *live_view_error(void){return shown_error;}
const char *live_view_session(void){return client.session;}
void live_view_close(void){
    pthread_mutex_lock(&mutex);client.stop=true;pthread_cond_signal(&wake);pthread_mutex_unlock(&mutex);
    if(client.thread_started){pthread_join(client.thread,NULL);client.thread_started=false;}
    parsed_forget(); /* the loader thread has stopped */
    child_stop();discard(&client.pending);release_built(client.pending_built);client.pending_built=NULL;
    discard(&client.prefetched);release_built(client.prefetched_built);client.prefetched_built=NULL;client.prefetch_active=false;shown_loading=false;
    if(cleanup_enabled()&&client.session[0]){remove_tree(client.session,0);client.session[0]=0;}
}

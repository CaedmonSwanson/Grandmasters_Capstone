#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
#include "../live_view.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
/* Stands in for visual_lab/quality.c: every knob at its original value (live.capacity). */
float lab_quality(const char *name,float original){(void)name;return original;}

static void write_text(const char *path,const char *text){
    FILE *file=fopen(path,"wb");assert(file);assert(fputs(text,file)>=0);assert(!fclose(file));
}
static double seconds(void){struct timespec now;clock_gettime(CLOCK_MONOTONIC,&now);return now.tv_sec+now.tv_nsec*1e-9;}
static void poll_tick(void){struct timespec delay={0,1000000};nanosleep(&delay,NULL);live_view_poll();assert(!*live_view_error());}
static void worker_check(void){
    assert(!live_view_finish_turn(0,0));
    assert(live_view_start(NULL,10,40000));
    double deadline=seconds()+20;
    /* Deliberately leave the first trace unconsumed while the engine advances:
     * depth 9/10 must never replace the smaller seed in the pending mailbox. */
    while(live_view_state()->completed_depth<7&&seconds()<deadline)poll_tick();
    assert(live_view_state()->completed_depth>=7);
    Trace seed={0};unsigned turn=99;int depth=0;
    while(!live_view_take_trace(&seed,&turn,&depth)&&seconds()<deadline)poll_tick();
    assert(seed.nodes&&turn==0&&depth==6&&seed.deepest==6);
    /* The next import may run concurrently. The finish file must exist when
     * this call returns, independent of that parser's progress. */
    double wait=seconds()+1;
    while(!live_view_loading()&&seconds()<wait)poll_tick();
    bool importing=live_view_loading();double sent_at=seconds();
    assert(live_view_finish_turn(0,0));double request_seconds=seconds()-sent_at;
    unsigned request_turn=99,request_depth=99;
    assert(lab_live_read_finish(live_view_session(),&request_turn,&request_depth)&&request_turn==0&&request_depth==0);
    assert(live_view_finish_turn(0,1)); /* first request is idempotent */
    assert(lab_live_read_finish(live_view_session(),&request_turn,&request_depth)&&request_depth==0);
    assert(!live_view_finish_turn(1,0)&&!live_view_finish_turn(0,11));
    assert(request_seconds<1.0);
    deadline=seconds()+20;unsigned revision=live_view_state()->revision;
    while(live_view_state()->phase!=LAB_LIVE_READY&&seconds()<deadline){
        poll_tick();assert(live_view_state()->revision>=revision);revision=live_view_state()->revision;
    }
    const LabLiveState *state=live_view_state();
    assert(state->phase==LAB_LIVE_READY&&state->committed_depth>=6&&state->committed_depth<=state->completed_depth);
    assert(!strcmp(state->own_uci,state->iteration[state->committed_depth].pv_uci[0]));
    char final[64];memcpy(final,state->final_board,64);free(seed.nodes);
    printf("Finish request: %.3f ms; deep import active: %s; committed depth %u\n",request_seconds*1000,importing?"yes":"no",state->committed_depth);

    /* Request the next turn and finish immediately, before its seed exists.
     * The worker queues it until depth 6 and makes exactly one legal pair. */
    assert(live_view_request_turn(1)&&live_view_finish_turn(1,0)&&live_view_finish_turn(1,0));
    assert(!memcmp(live_view_state()->root_board,final,64));
    deadline=seconds()+20;bool taken=false;
    while((!taken||live_view_state()->phase!=LAB_LIVE_READY)&&seconds()<deadline){
        poll_tick();Trace next={0};
        if(!taken&&live_view_take_trace(&next,&turn,&depth)){assert(turn==1&&depth==6);free(next.nodes);taken=true;}
    }
    state=live_view_state();assert(taken&&state->turn==1&&state->phase==LAB_LIVE_READY&&state->committed_depth>=6);
    assert(!memcmp(state->root_board,final,64)&&state->reply_uci[0]);
    assert(!live_view_finish_turn(0,0));
    printf("Client session retained: %s\n",live_view_session());live_view_close();
    assert(!live_view_finish_turn(1,0));
    /* A short budget ends before the normal six-ply seed. Keep enough time for
     * an actual completed iteration under load: a 1 ms budget may correctly
     * produce zero iterations, which belongs to the error-path tests. */
    assert(live_view_start(NULL,10,10));deadline=seconds()+20;
    while(!live_view_state()->search_finished&&seconds()<deadline)poll_tick();
    state=live_view_state();
    assert(state->search_finished&&state->phase==LAB_LIVE_SEARCHING&&state->completed_depth>0&&state->completed_depth<6);
    assert(!state->committed_depth&&state->own_from==-1&&state->reply_from==-1&&!memcmp(state->root_board,state->final_board,64));
    unsigned short_depth=state->completed_depth;Trace short_tree={0};
    while(!live_view_take_trace(&short_tree,&turn,&depth)&&seconds()<deadline)poll_tick();
    assert(short_tree.nodes&&turn==0&&depth==(int)short_depth);free(short_tree.nodes);
    assert(live_view_finish_turn(0,0));deadline=seconds()+20;
    while(live_view_state()->phase!=LAB_LIVE_READY&&seconds()<deadline)poll_tick();
    assert(live_view_state()->phase==LAB_LIVE_READY&&live_view_state()->committed_depth==short_depth);
    live_view_close();
    puts("Live client: depth-6 seed priority, immediate turn-scoped finish, idempotence, monotonic state during imports, queued early request, short deferred seed and legal rounds PASS");
}
int main(int argc,char **argv){
    char session[]="/tmp/ece453-live-parser-XXXXXX";assert(mkdtemp(session));
    char turn[512],first[512],second[512];snprintf(turn,sizeof(turn),"%s/turn-000000",session);assert(!mkdir(turn,0700));
    assert(lab_live_trace_path(first,sizeof(first),session,0,1));assert(lab_live_trace_path(second,sizeof(second),session,0,2));
    const char *one="# immutable depth one\n1 0 0 1 2 16 13 2 ROOT\n2 1 1 1 2 16 13 0 e4\n3 1 1 1 3 0 -5 0 d4\n";
    const char *two="# immutable depth two\n1 0 0 2 2 16 12 2 ROOT\n2 1 1 2 2 16 12 4 e4\n3 1 1 2 3 0 -5 0 d4\n4 2 2 2 2 16 -12 0 e5\n";
    write_text(first,one);write_text(second,two);
    LabLiveState state={.completed_depth=2,.maximum_depth=10};
    state.iteration[1]=(LabLiveIteration){.available=1,.depth=1,.candidates=3,.trace_fingerprint=lab_live_fingerprint(first)};
    state.iteration[2]=(LabLiveIteration){.available=1,.depth=2,.candidates=4,.trace_fingerprint=lab_live_fingerprint(second)};
    Trace trace={0};char error[256];assert(live_view_load_trace(session,&state,&trace,error,sizeof(error)));
    assert(trace.count==7&&trace.deepest==2&&trace.iterations==2&&trace.max_ply==2);
    assert(trace.roots[1]==1&&trace.roots[2]==4);
    assert(trace.nodes[1].first==2&&trace.nodes[2].next==3&&trace.nodes[1].size==3);
    assert(trace.nodes[4].best==5&&trace.nodes[5].parent==4&&trace.nodes[5].best==7&&trace.nodes[7].parent==5);
    assert(trace.nodes[4].size==4&&!strcmp(trace.nodes[7].san,"e5"));
    Node *saved=trace.nodes;
    /* Failure must preserve the last displayed trace and its ownership. */
    write_text(second,"1 0 0 2 2 0 0 0 ROOT\n");
    assert(!live_view_load_trace(session,&state,&trace,error,sizeof(error))&&error[0]&&trace.nodes==saved&&trace.count==7);
    write_text(second,"1 0 0 2 2 0 0 3 ROOT\n2 1 1 2 2 0 0 0 e4\n3 2 2 2 2 0 0 0 e5\n4 1 1 2 3 0 0 0 d4\n");
    state.iteration[2].trace_fingerprint=lab_live_fingerprint(second);
    assert(!live_view_load_trace(session,&state,&trace,error,sizeof(error))&&trace.nodes==saved);
    write_text(second,"1 0 0 2 2 0 0 0 ROOT\n2 3 1 2 2 0 0 0 e4\n3 1 1 2 2 0 0 0 d4\n4 1 1 2 2 0 0 0 c4\n");
    state.iteration[2].trace_fingerprint=lab_live_fingerprint(second);
    assert(!live_view_load_trace(session,&state,&trace,error,sizeof(error))&&trace.nodes==saved);
    state.iteration[2].candidates=LAB_TRACE_MAX_NODES;
    assert(!live_view_load_trace(session,&state,&trace,error,sizeof(error))&&trace.nodes==saved);
    state.completed_depth=11;
    assert(!live_view_load_trace(session,&state,&trace,error,sizeof(error))&&trace.nodes==saved);
    free(trace.nodes);unlink(first);unlink(second);rmdir(turn);rmdir(session);
    puts("Live trace parser: immutable iteration merge, IDs/PV/forest counts, fingerprint rejection, malformed trees and bounded allocation preserve displayed geometry PASS");
    if(argc>1){assert(argc==2&&!strcmp(argv[1],"--worker"));worker_check();}
    return 0;
}

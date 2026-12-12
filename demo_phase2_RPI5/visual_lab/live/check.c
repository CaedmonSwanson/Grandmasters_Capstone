#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE 1
#include "live_data.h"
#include "../../bot_fight/rules.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static void delay(void){struct timespec t={0,10000000};nanosleep(&t,NULL);}
static void cells(const chess_state_t *s,char out[64]){for(int i=0;i<64;i++){int p=s->board[i]&7;char c=p?" PNBRQK"[p]:' ';out[i]=p&&(s->board[i]&8)?c+32:c;}}
static void same_cells(const chess_state_t*s,const char text[64]){char actual[64];cells(s,actual);assert(!memcmp(actual,text,64));}
static void check_turn(const char *session,const LabLiveState *s,FightBoard *game){
    assert(s->phase==LAB_LIVE_READY||s->phase==LAB_LIVE_TERMINAL);assert(s->opponent_elo==2000);assert(game->state.turn==WHITE);same_cells(&game->state,s->root_board);
    assert(s->committed_depth>=1&&s->committed_depth<=s->completed_depth);
    assert(!strcmp(s->own_uci,s->iteration[s->committed_depth].pv_uci[0]));
    for(unsigned d=1;d<=s->completed_depth;d++){
        const LabLiveIteration *it=&s->iteration[d];assert(it->available&&it->depth==d&&it->stats.completed_depth==(int)d&&it->pv_length>=1);
        FightBoard pv=*game;for(int p=0;p<=it->pv_length;p++){
            same_cells(&pv.state,it->pv_board[p]);if(p==it->pv_length)break;chess_move_t m;assert(fight_parse_move(&pv.state,it->pv_uci[p],&m));assert(m.from==it->pv_from[p]&&m.to==it->pv_to[p]&&m.type==it->pv_type[p]);assert(fight_board_play(&pv,m));assert(!strcmp(pv.san[pv.count-1],it->pv_san[p]));
        }
        char path[4096];assert(lab_live_trace_path(path,sizeof(path),session,s->turn,d));assert(lab_live_fingerprint(path)==it->trace_fingerprint);
        FILE*f=fopen(path,"r");assert(f);char line[512];unsigned count=0,done=0,skipped=0;
        unsigned *parents=calloc(it->candidates+1,sizeof(*parents)),*best=calloc(it->candidates+1,sizeof(*best));assert(parents&&best);
        while(fgets(line,sizeof(line),f)){
            if(line[0]=='#')continue;unsigned id,parent,ply,iteration,status,flags,b;int score;char san[20];
            assert(sscanf(line,"%u %u %u %u %u %u %d %u %19s",&id,&parent,&ply,&iteration,&status,&flags,&score,&b,san)==9);
            assert(id==++count&&id<=it->candidates&&parent<id&&iteration==d&&status<=4&&flags<=127&&b<=it->candidates);parents[id]=parent;best[id]=b;done+=status==2;skipped+=status==3;
        }
        fclose(f);assert(count==it->candidates&&done==it->visited&&skipped==it->skipped);
        for(unsigned id=1;id<=count;id++)if(best[id])assert(parents[best[id]]==id);
        unsigned id=1;for(int p=0;p<it->pv_length;p++){assert(best[id]);id=best[id];}
        free(parents);free(best);
    }
    chess_move_t own,reply;assert(fight_parse_move(&game->state,s->own_uci,&own));assert(fight_board_play(game,own));same_cells(&game->state,s->after_our_board);assert(!strcmp(game->san[game->count-1],s->own_san));
    if(s->reply_from>=0){assert(fight_parse_move(&game->state,s->reply_uci,&reply));assert(fight_board_play(game,reply));assert(!strcmp(game->san[game->count-1],s->reply_san));}same_cells(&game->state,s->final_board);
}
static pid_t launch(char session[128],int mode){
    snprintf(session,128,"/tmp/ece453-live-check-XXXXXX");assert(mkdtemp(session));pid_t p=fork();assert(p>=0);
    if(!p){char log[256];snprintf(log,sizeof(log),"%s/worker.log",session);int f=open(log,O_WRONLY|O_CREAT,0600);assert(f>=0);dup2(f,1);dup2(f,2);close(f);
        if(mode==1)execl("build/live_game_worker","build/live_game_worker","--session",session,"--stockfish","/definitely/no/stockfish",NULL);
        else if(mode==2)execl("build/live_game_worker","build/live_game_worker","--session",session,"--depth","1","--time-ms","100","--sf-ms","1",NULL);
        else if(mode==3)execl("build/live_game_worker","build/live_game_worker","--session",session,"--depth","10","--time-ms","40000","--sf-ms","500","--defer-commit",NULL);
        else if(mode==4)execl("build/live_game_worker","build/live_game_worker","--session",session,"--depth","3","--time-ms","2000","--sf-ms","100","--defer-commit",NULL);
        else if(mode==5)execl("build/live_game_worker","build/live_game_worker","--session",session,"--depth","10","--time-ms","1","--sf-ms","100","--defer-commit",NULL);
        else execl("build/live_game_worker","build/live_game_worker","--session",session,"--depth","6","--time-ms","2000","--sf-ms","100",NULL);_exit(127);
    }return p;
}
static LabLiveState await_turn(const char*session,unsigned turn,int phase){
    double deadline=now()+20;LabLiveState s={0};while(now()<deadline){if(lab_live_read_state(session,&s)&&s.turn==turn){if(s.phase==(unsigned)phase||(phase==LAB_LIVE_READY&&s.phase==LAB_LIVE_TERMINAL))return s;if(s.phase==LAB_LIVE_ERROR){fprintf(stderr,"%s\n",s.error);assert(phase==LAB_LIVE_ERROR);}}delay();}fprintf(stderr,"Timed out %s / phase%u depth%u\n",session,s.phase,s.completed_depth);abort();
}
static pid_t search_child(pid_t worker){
    FILE *ps=popen("ps -axo pid=,ppid=,comm=","r");assert(ps);char row[1024],name[512];long pid,parent;pid_t found=-1;
    while(fgets(row,sizeof(row),ps))if(sscanf(row,"%ld %ld %511s",&pid,&parent,name)==3&&parent==worker&&strstr(name,"live_game_worke"))found=(pid_t)pid; /* Linux truncates comm to 15 characters */
    pclose(ps);return found;
}
static LabLiveState stop_search_at(const char *session,pid_t worker,unsigned turn,unsigned depth){
    double deadline=now()+30;LabLiveState s={0};
    while(now()<deadline){
        if(lab_live_read_state(session,&s)&&s.turn==turn&&s.phase==LAB_LIVE_SEARCHING&&s.working_depth>=depth&&s.completed_depth>=depth-1){
            pid_t child=search_child(worker);assert(child>0);assert(kill(child,SIGSTOP)==0);delay();assert(lab_live_read_state(session,&s));
            assert(s.phase==LAB_LIVE_SEARCHING&&s.completed_depth>=depth-1);return s;
        }delay();
    }
    fprintf(stderr,"Search never reached depth %u: phase %u depth %u/%u\n",depth,s.phase,s.completed_depth,s.working_depth);abort();
}
static LabLiveState finish_stopped(const char *session,unsigned turn,unsigned chosen){
    double start=now();assert(lab_live_finish(session,turn,chosen));
    LabLiveState committing=await_turn(session,turn,LAB_LIVE_OPPONENT);double commit_time=now()-start;
    LabLiveState ready=await_turn(session,turn,LAB_LIVE_READY);double total=now()-start;
    assert(committing.committed_depth&&commit_time<1.5&&total<3.0);
    printf("Early finish turn %u: committed depth %u / retained %u in %.3fs; Stockfish reply ready %.3fs\n",turn,ready.committed_depth,ready.completed_depth,commit_time,total);fflush(stdout);return ready;
}
static void stop_worker(pid_t worker){kill(worker,SIGTERM);int status;assert(waitpid(worker,&status,0)==worker&&WIFEXITED(status)&&WEXITSTATUS(status)==0);}
static void check_early_finish(void){
    char directory[128];pid_t worker=launch(directory,3);FightBoard game;fight_board_init(&game);
    /* A seek before startup depth must queue; no premature depth-1 move. */
    assert(lab_live_finish(directory,0,0));LabLiveState first=await_turn(directory,0,LAB_LIVE_READY);
    assert(first.committed_depth>=6&&first.committed_depth<10);check_turn(directory,&first,&game);
    for(int i=0;i<3;i++)assert(lab_live_finish(directory,0,1));for(int i=0;i<20;i++)delay();
    LabLiveState unchanged;assert(lab_live_read_state(directory,&unchanged)&&unchanged.revision==first.revision&&!memcmp(unchanged.final_board,first.final_board,64));
    assert(lab_live_request(directory,1));LabLiveState paused=stop_search_at(directory,worker,1,7);
    /* Stale turn-zero and future turn-two requests cannot stop turn one. */
    assert(lab_live_finish(directory,2,0));for(int i=0;i<20;i++)delay();
    assert(lab_live_read_state(directory,&unchanged)&&unchanged.phase==LAB_LIVE_SEARCHING&&unchanged.turn==1&&unchanged.revision==paused.revision);
    LabLiveState second=finish_stopped(directory,1,6);assert(second.committed_depth==6);check_turn(directory,&second,&game);
    LabLiveState cached;assert(lab_live_read_turn(directory,0,&cached)&&cached.revision==first.revision);stop_worker(worker);
    printf("Queued startup finish, duplicate/stale/future request isolation, stopped-depth7 selection PASS\n");
    for(int latest=0;latest<2;latest++){
        worker=launch(directory,3);fight_board_init(&game);paused=stop_search_at(directory,worker,0,9);
        LabLiveState done=finish_stopped(directory,0,latest?0:6);
        assert(done.completed_depth==paused.completed_depth);
        assert(done.committed_depth==(latest?done.completed_depth:6));
        for(unsigned d=1;d<=paused.completed_depth;d++)assert(done.iteration[d].trace_fingerprint==paused.iteration[d].trace_fingerprint);
        check_turn(directory,&done,&game);stop_worker(worker);
        printf("Stopped-depth9 %s selection and immutable replay PASS\n",latest?"latest":"exact depth6");
    }
    /* Natural completion must not play ahead of the visible replay. */
    worker=launch(directory,4);fight_board_init(&game);double deadline=now()+10;LabLiveState held={0};
    while(now()<deadline){if(lab_live_read_state(directory,&held)&&held.search_finished)break;delay();}
    assert(held.phase==LAB_LIVE_SEARCHING&&held.search_finished&&held.completed_depth==3&&held.committed_depth==0&&held.own_from==-1&&held.own_uci[0]==0);
    assert(!memcmp(held.root_board,held.after_our_board,64)&&!memcmp(held.root_board,held.final_board,64));
    for(int i=0;i<20;i++)delay();assert(lab_live_read_state(directory,&unchanged)&&unchanged.revision==held.revision);
    LabLiveState selected=finish_stopped(directory,0,2);assert(selected.completed_depth==3&&selected.committed_depth==2);check_turn(directory,&selected,&game);stop_worker(worker);
    /* Soft budget may finish below the startup minimum; a queued seek still
     * commits its available result instead of waiting for unreachable depth6. */
    worker=launch(directory,5);fight_board_init(&game);assert(lab_live_finish(directory,0,0));
    LabLiveState short_search=await_turn(directory,0,LAB_LIVE_READY);assert(short_search.search_finished&&short_search.completed_depth<6&&short_search.committed_depth==short_search.completed_depth);
    check_turn(directory,&short_search,&game);stop_worker(worker);
    printf("Deferred natural completion, exact post-completion selection, configured lower maximum and short-search queued finish PASS\n");
}
int main(int argc,char**argv){
    zobrist_init();FightBoard game;fight_board_init(&game);
    if(argc==2&&!strcmp(argv[1],"--finish")){check_early_finish();return 0;}
    if(argc==2&&!strcmp(argv[1],"--game")){
        char directory[128];pid_t worker=launch(directory,2);LabLiveState s={0};
        for(unsigned turn=0;turn<256;turn++){
            if(turn)assert(lab_live_request(directory,turn));s=await_turn(directory,turn,LAB_LIVE_READY);check_turn(directory,&s,&game);
            if(s.phase==LAB_LIVE_TERMINAL)break;
        }
        assert(s.phase==LAB_LIVE_TERMINAL&&s.result==game.state.game_result&&s.reason==game.state.game_reason);
        assert(lab_live_request(directory,s.turn+1));LabLiveState rejected=await_turn(directory,s.turn,LAB_LIVE_ERROR);assert(strstr(rejected.error,"Game is complete"));int status;assert(waitpid(worker,&status,0)==worker&&WIFEXITED(status)&&WEXITSTATUS(status)==1);
        printf("Live complete game: %d legal plies / %s / terminal next-turn refusal PASS\nSession %s\n",game.count,s.result_text,directory);return 0;
    }
    if(argc==2){LabLiveState s;assert(lab_live_read_turn(argv[1],0,&s));check_turn(argv[1],&s,&game);printf("Existing live session: depth%u, legal PVs/trace links/fingerprints and %s %s PASS\n",s.completed_depth,s.own_uci,s.reply_uci);return 0;}
    char directory[128];pid_t worker=launch(directory,false);
    LabLiveState first=await_turn(directory,0,LAB_LIVE_READY);check_turn(directory,&first,&game);
    for(int i=0;i<20;i++)delay();LabLiveState still;assert(lab_live_read_state(directory,&still)&&still.turn==0&&still.phase==LAB_LIVE_READY&&still.revision==first.revision);
    assert(lab_live_request(directory,1));LabLiveState second=await_turn(directory,1,LAB_LIVE_READY);check_turn(directory,&second,&game);
    LabLiveState cached;assert(lab_live_read_turn(directory,0,&cached)&&cached.revision==first.revision&&!memcmp(cached.final_board,first.final_board,64));
    char logpath[256],logtext[8192];snprintf(logpath,sizeof(logpath),"%s/worker.log",directory);FILE*log=fopen(logpath,"r");assert(log);size_t used=fread(logtext,1,sizeof(logtext)-1,log);logtext[used]=0;fclose(log);
    assert(strstr(logtext,"Opponent: Stockfish ")&&strstr(logtext,"UCI_LimitStrength true / UCI_Elo 2000"));
    /* Reader rejects truncated/malformed snapshots and leaves caller unchanged. */
    char statepath[256];snprintf(statepath,sizeof(statepath),"%s/state.bin",directory);FILE*f=fopen(statepath,"wb");assert(f);fwrite("bad",1,3,f);fclose(f);cached=second;assert(!lab_live_read_state(directory,&cached)&&!memcmp(&cached,&second,sizeof(cached)));assert(lab_live_write_state(directory,&second));
    for(int variant=0;variant<8;variant++){
        LabLiveState corrupt=second;
        if(variant==0)corrupt.iteration[1].pv_length=99;
        if(variant==1)corrupt.iteration[1].pv_from[0]=64;
        if(variant==2)corrupt.iteration[1].available=0;
        if(variant==3)corrupt.root_board[0]='X';
        if(variant==4)memset(corrupt.bot_white,'x',sizeof(corrupt.bot_white));
        if(variant==5)corrupt.iteration[1].trace_fingerprint=0;
        if(variant==6)corrupt.committed_depth=corrupt.completed_depth+1;
        if(variant==7)corrupt.search_finished=2;
        assert(lab_live_write_state(directory,&corrupt));cached=second;assert(!lab_live_read_state(directory,&cached)&&!memcmp(&cached,&second,sizeof(cached)));
    }
    assert(lab_live_write_state(directory,&second));
    assert(lab_live_request(directory,2));await_turn(directory,2,LAB_LIVE_SEARCHING);kill(worker,SIGTERM);int status;assert(waitpid(worker,&status,0)==worker&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
    char failure[128];worker=launch(failure,true);LabLiveState bad=await_turn(failure,0,LAB_LIVE_ERROR);assert(bad.error[0]&&bad.completed_depth==0);assert(waitpid(worker,&status,0)==worker&&WIFEXITED(status)&&WEXITSTATUS(status)==1);
    printf("Live game: two legal White/Stockfish2000 turns; every PV/board/trace/fingerprint; idle/cachedturn consistency; invalid snapshot; cancellation; missing opponent failure PASS\nSession %s\n",directory);
    return 0;
}

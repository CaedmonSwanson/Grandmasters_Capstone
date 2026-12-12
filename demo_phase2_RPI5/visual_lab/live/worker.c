/*
 * worker.c - the search worker (build/live_game_worker): the handwritten engine
 * (search.c, compiled from an instrumented copy, never edited) in a process of its
 * own, publishing what it finds into a session folder (live_data.h, PROTOCOL.txt).
 *
 * Three ways to run it. Without --search or --bench it plays a game against
 * Stockfish, one search per turn, for the old live show. --search MOVES searches
 * one position once and waits to be stopped: the play mode's bot move, the
 * visitor's game in the talk (play/bot_search.c) and the talk's stored search.
 * --bench MOVES measures one search. --bot NAME picks the bot: one of the eight of
 * play/play_bots.c; without it the strongest. A fixed-depth bot (play_bots.h) is searched
 * in --search mode at depth 1, 2, ... up to --depth, each a whole search of its own, each
 * published as it finishes; it has no time limit (--time-ms is not used for it), so it
 * searches to --depth however long that takes (lane bots-depth, 2026-12-09).
 * In --search mode the worker also writes progress.txt, the engine's running node
 * count between two published depths, and tree.bin, the top of the search tree as it
 * grows (worker_tree.c, live_tree.h), both from the profiling hook below.
 */
#define _POSIX_C_SOURCE 200809L
#include "live_data.h"
#include "worker_tree.h"
#include "../../tree_view/trace.h"
#include "../../bot_registry.h"
#include "../../bot_fight/rules.h"
#include "../../bot_fight/uci.h"
#include "../link/lab_paths.h"
#include "../play/play_position.h"
#include "../play/play_bots.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static const char *own_bot="pc_tb_killer_TT_ID_PV_SEE";
static volatile sig_atomic_t stop_requested;
static pid_t owner_pid;
static unsigned hook_count;
static const char *session;
static LabLiveState live;
static FightBoard search_root;
/* --search: the search in progress, whose counters progress() samples (NULL otherwise),
 * and its recording, whose top tree.bin shows (NULL otherwise). */
static const SearchContext *watched;
static const TreeTrace *watched_trace;
static double progress_due,tree_due;
#define PROGRESS_SECONDS 0.1
#define TREE_SECONDS 0.25    /* tree.bin between two depths: four times a second */
static void progress(void);

/* Generated search objects already expose these profiling call sites. The
 * presentation worker only uses them to avoid orphaned CPU work and, in --search
 * mode, to sample the running node count, not to alter search logic, scores,
 * ordering or pruning. */
void __cyg_profile_func_enter(void *fn,void *caller){
    (void)fn;(void)caller;
    if((++hook_count&16383u)!=0)return;
    if(getppid()!=owner_pid)_exit(0);
    if(watched)progress();
}
void __cyg_profile_func_exit(void *fn,void *caller){(void)fn;(void)caller;}
static void stop_signal(int sig){(void)sig;stop_requested=1;}
static void wait_tick(void){struct timespec delay={0,10000000};nanosleep(&delay,NULL);}
static bool alive(void){return !stop_requested&&getppid()==owner_pid;}
static void board_cells(const chess_state_t *position,char out[64]){
    for(int i=0;i<64;i++){int piece=position->board[i]&7;char c=piece?" PNBRQK"[piece]:' ';if(piece&&(position->board[i]&8))c+=(char)('a'-'A');out[i]=c;}
}
static bool publish(void){
    live.updated_at=fight_now();live.revision++;
    return lab_live_write_turn(session,&live)&&lab_live_write_state(session,&live);
}
/* progress.txt (live_data.h): called from inside the search (the hook above, every
 * 16,384 instrumented calls: 0.3 to 1.4 ms apart on the Mac, by bot), it writes the
 * engine's counters as they stand at most every PROGRESS_SECONDS. It only reads the
 * search's context. */
static void progress(void){
    double now=fight_now();if(now<progress_due)return;
    progress_due=now+PROGRESS_SECONDS;
    LabLiveProgress p={.nodes=watched->nodes_visited,.seconds=now-live.started_at,
        .working_depth=(uint32_t)watched->current_iteration_depth,.completed_depth=(uint32_t)watched->completed_iteration_depth};
    lab_live_write_progress(session,&p);
    /* the tree of the depth in progress (its start and end are written by iteration_observer) */
    if(watched_trace&&now>=tree_due){
        tree_due=now+TREE_SECONDS;
        worker_tree_publish(watched_trace,watched->current_iteration_depth,false,now-live.started_at);
    }
}
static bool fail(const char *why){
    live.phase=LAB_LIVE_ERROR;snprintf(live.error,sizeof(live.error),"%s",why);publish();fprintf(stderr,"Live game: %s\n",why);return false;
}
static void result(const FightBoard *board){
    live.phase=LAB_LIVE_TERMINAL;live.result=board->state.game_result;live.reason=board->state.game_reason;
    snprintf(live.result_text,sizeof(live.result_text),"%s",fight_result_reason(&board->state));
}
static const char *stockfish_path(const char *specified,char found[1024]){
    if(specified&&*specified)return specified;
    const char *env=getenv("LAB_STOCKFISH");if(env&&*env)return env;
    const char *paths[]={"opponents/vendor/stockfish-17.1/stockfish","/opt/homebrew/bin/stockfish","/usr/local/bin/stockfish","/usr/games/stockfish","/usr/bin/stockfish",NULL};
    for(int i=0;paths[i];i++)if(access(paths[i],X_OK)==0)return paths[i];
    const char *search=getenv("PATH");if(search){char copy[8192];snprintf(copy,sizeof(copy),"%s",search);char *save;
        for(char *p=strtok_r(copy,":",&save);p;p=strtok_r(NULL,":",&save))if(snprintf(found,1024,"%s/stockfish",p)<1024&&access(found,X_OK)==0)return found;
    }
    return NULL;
}
static void copy_stats(LabSearchStats *to,const TreeSearchStats *from){
    *to=(LabSearchStats){
        .nodes_visited=from->nodes_visited,.nodes_pruned=from->nodes_pruned,.leaves_visited=from->leaves_visited,.estimated_leaves_pruned=from->estimated_leaves_pruned,
        .tt_nodes=from->tt_nodes,.tt_hits=from->tt_hits,.tt_hints=from->tt_hints,.tt_updates=from->tt_updates,.tt_evictions=from->tt_evictions,.table_count=from->table_count,.table_bytes=from->table_bytes,
        .seconds=from->seconds,.iteration_seconds=from->iteration_seconds,.last_iteration_seconds=from->last_iteration_seconds,.budget_seconds=from->budget_seconds,.overrun_seconds=from->overrun_seconds,
        .time_ms=from->time_ms,.current_depth=from->current_depth,.completed_depth=from->completed_depth,.budget_active=from->budget_active,.available=from->available};
}
/* The rows are formatted by hand into a large buffer and the file's FNV-1a
 * fingerprint is taken from that buffer as it is written: the same bytes and
 * the same value as fprintf followed by lab_live_fingerprint (which reread the
 * whole file), at a fraction of the cost for millions of rows. The search
 * process is paused while an iteration is written. */
typedef struct { int fd; bool ok; size_t used; uint64_t hash; char data[1<<18]; } Output;
static void output_flush(Output *o){
    uint64_t h=o->hash;for(size_t i=0;i<o->used;i++){h^=(unsigned char)o->data[i];h*=UINT64_C(1099511628211);}o->hash=h;
    for(size_t done=0;done<o->used;){ssize_t n=write(o->fd,o->data+done,o->used-done);if(n<0&&errno==EINTR)continue;if(n<=0){o->ok=false;break;}done+=(size_t)n;}
    o->used=0;
}
static char *put_unsigned(char *p,unsigned v){char t[12];int n=0;do{t[n++]=(char)('0'+v%10);v/=10;}while(v);while(n)*p++=t[--n];return p;}
static char *put_int(char *p,int v){if(v<0){*p++='-';return put_unsigned(p,0u-(unsigned)v);}return put_unsigned(p,(unsigned)v);}
static void output_text(Output *o,const char *text){size_t n=strlen(text);if(o->used+n>sizeof(o->data))output_flush(o);memcpy(o->data+o->used,text,n);o->used+=n;}
static bool export_trace(const TreeTrace *trace,int depth,LabLiveIteration *iteration){
    char path[4096],temp[4096];if(!lab_live_trace_path(path,sizeof(path),session,live.turn,(unsigned)depth)||snprintf(temp,sizeof(temp),"%s.tmp.XXXXXX",path)>=(int)sizeof(temp))return false;
    int fd=mkstemp(temp);if(fd<0)return false;
    static Output out;out.fd=fd;out.ok=true;out.used=0;out.hash=UINT64_C(14695981039346656037);
    unsigned count=atomic_load(&trace->count);iteration->candidates=count;iteration->truncated=atomic_load(&trace->overflow);
    char header[256];snprintf(header,sizeof(header),"# ECE453 live search iteration %d / turn %u / geometry %s\n",depth,live.turn,iteration->truncated?"bounded":"complete");
    output_text(&out,header);output_text(&out,"# id parent ply iteration status flags score best_child san\n");
    for(unsigned id=1;id<=count;id++){
        const TreeNode *n=&trace->nodes[id];unsigned status=atomic_load(&n->status);
        iteration->visited+=status==TREE_DONE;iteration->skipped+=status==TREE_PRUNED;
        if(out.used+128>sizeof(out.data))output_flush(&out);
        char *p=out.data+out.used;
        p=put_unsigned(p,id);*p++='\t';p=put_unsigned(p,n->parent);*p++='\t';p=put_unsigned(p,n->ply);*p++='\t';p=put_unsigned(p,n->iteration);*p++='\t';
        p=put_unsigned(p,status);*p++='\t';p=put_unsigned(p,atomic_load(&n->flags));*p++='\t';p=put_int(p,atomic_load(&n->score));*p++='\t';
        p=put_unsigned(p,atomic_load(&n->best_child));*p++='\t';
        for(size_t k=0;k<sizeof(n->san)&&n->san[k];k++)*p++=n->san[k];
        *p++='\n';out.used=(size_t)(p-out.data);
    }
    output_flush(&out);
    bool ok=out.ok;if(fsync(fd))ok=false;if(close(fd))ok=false;
    if(ok&&rename(temp,path))ok=false;if(!ok){unlink(temp);return false;}
    iteration->trace_fingerprint=out.hash;
    /* How this iteration was sampled, beside the trace (not part of its contract). */
    char table[4200];if(snprintf(table,sizeof(table),"%s.sample",path)<(int)sizeof(table)){FILE *f=fopen(table,"w");if(f){tree_trace_live_report(f,NULL,0);fclose(f);}}
    return iteration->trace_fingerprint!=0;
}
static void iteration_observer(const TreeTrace *trace,int depth,bool complete,const ChessLine *line,void *user){
    (void)user;if(depth<1||depth>LAB_LIVE_DEPTH)return;
    live.working_depth=(unsigned)depth;
    if(watched_trace){tree_due=fight_now()+TREE_SECONDS;worker_tree_publish(trace,depth,complete,fight_now()-live.started_at);}
    if(!complete){if(!publish())_exit(3);return;}
    LabLiveIteration next={.depth=(unsigned)depth};
    copy_stats(&next.stats,&trace->iteration_stats[depth]);
    uint32_t root=atomic_load(&trace->roots[depth]);next.score_cp=atomic_load(&trace->nodes[root].score);
    FightBoard pv=search_root;board_cells(&pv.state,next.pv_board[0]);
    chess_move_list_t legal;generate_legal_moves(&pv.state,&legal);next.root_moves=legal.count;
    if(line)for(int i=0;i<line->length&&i<LAB_LIVE_PV;i++){
        chess_move_t move=line->moves[i];
        if(!fight_board_play(&pv,move))break;
        next.pv_from[i]=move.from;next.pv_to[i]=move.to;next.pv_type[i]=move.type;
        snprintf(next.pv_san[i],sizeof(next.pv_san[i]),"%s",pv.san[pv.count-1]);fight_move_text(move,next.pv_uci[i]);
        next.pv_length++;board_cells(&pv.state,next.pv_board[i+1]);
    }
    double export_started=fight_now();
    if(!next.pv_length||!export_trace(trace,depth,&next)){fail("Could not publish completed search iteration");_exit(3);}
    double export_seconds=fight_now()-export_started;
    next.available=1;live.iteration[depth]=next;live.completed_depth=(unsigned)depth;
    if(!publish())_exit(3);
    char summary[512];tree_trace_live_report(NULL,summary,sizeof(summary));
    fprintf(stdout,"TURN %u depth %d: %u geometry records%s; %" PRIu64 " engine nodes; PV %s; %.3fs\n",live.turn,depth,next.candidates,next.truncated?" (bounded)":"",next.stats.nodes_visited,next.pv_san[0],next.stats.seconds);
    fprintf(stdout,"TURN %u depth %d sample: %s; written in %.0f ms\n",live.turn,depth,summary,export_seconds*1e3);fflush(stdout);
}
static void engine_child(TreeMapping *mapping,UciEngine *opponent,int depth,int time_ms){
    owner_pid=getppid();signal(SIGTERM,SIG_DFL);signal(SIGINT,SIG_DFL);
    if(opponent->input>=0)close(opponent->input);if(opponent->output>=0)close(opponent->output);
    setenv("ECE453_TREE_TRACE",mapping->path,1);tree_trace_live_observer(iteration_observer,NULL);
    const BotEntry *bot=bot_find(own_bot);if(!bot)_exit(3);
    SearchContext ctx={0};init_tt(&ctx);if(!ctx.table)_exit(3);ctx.time_ms=time_ms;
    chess_state_t state=search_root.state;chess_move_t move={0};
    tree_trace_begin(&ctx,&state,depth);bool found=bot->choose(&ctx,&state,&move,depth);tree_trace_end(&ctx,move,found);
    free_tt(&ctx);fflush(stdout);_exit(found?0:2);
}
static bool run_search(FightBoard *board,UciEngine *opponent,int depth,int time_ms,unsigned capacity,bool defer_commit){
    search_root=*board;TreeMapping mapping={0};if(!tree_mapping_create(&mapping,capacity))return fail("Cannot allocate bounded search recording");
    live.phase=LAB_LIVE_SEARCHING;live.started_at=fight_now();if(!publish()){tree_mapping_close(&mapping);return false;}
    pid_t child=fork();if(child==0)engine_child(&mapping,opponent,depth,time_ms);
    if(child<0){tree_mapping_close(&mapping);return fail("Cannot start local search process");}
    /* Hard watchdog belongs to the parent. The bot's existing soft deadline
     * still controls normal search; a late iteration cannot stall the show. */
    double limit=live.started_at+time_ms*.001+10.0;
    bool timeout=false,finished=false,early_finish=false,finish_requested=false;
    unsigned finish_depth=0,minimum_depth=(unsigned)(depth<6?depth:6);
    int status=0;
    while(alive()){
        pid_t got=waitpid(child,&status,WNOHANG);if(got==child){finished=true;break;}
        if(got<0&&errno!=EINTR)break;
        unsigned request_turn=0,request_depth=0;
        if(lab_live_read_finish(session,&request_turn,&request_depth)&&request_turn==live.turn){
            finish_requested=true;finish_depth=request_depth;
        }
        if(finish_requested){
            LabLiveState progress;
            if(lab_live_read_state(session,&progress)&&progress.turn==live.turn&&progress.completed_depth>=minimum_depth){
                early_finish=true;break;
            }
        }
        if(fight_now()>limit){timeout=true;break;}wait_tick();
    }
    /* Stop before reading the final snapshot: a completed iteration publishing
     * concurrently with the request may be selected, but a partial one cannot.
     * SIGKILL also handles a stalled or externally stopped search process. */
    if(!finished){kill(child,SIGKILL);while(waitpid(child,&status,0)<0&&errno==EINTR){}}
    tree_mapping_close(&mapping);if(!alive())return false;
    LabLiveState newest;if(!lab_live_read_state(session,&newest)||newest.turn!=live.turn)return fail("Search did not publish a valid iteration");live=newest;
    if(live.phase==LAB_LIVE_ERROR)return false;
    if(!live.completed_depth)return fail(timeout?"Search watchdog expired before depth 1":"Search ended before a completed iteration");
    if(!timeout&&!early_finish&&(!WIFEXITED(status)||WEXITSTATUS(status)!=0))return fail("Local search process failed");
    /* A request can coincide with normal completion. Its explicit selection
     * still applies; depth zero always means the latest complete result. */
    unsigned request_turn=0,request_depth=0;
    if(lab_live_read_finish(session,&request_turn,&request_depth)&&request_turn==live.turn){finish_requested=true;finish_depth=request_depth;}
    unsigned stopped_depth=live.working_depth;
    live.search_finished=1;
    live.working_depth=live.completed_depth;
    if(defer_commit&&!finish_requested){
        /* A finished search is available for browsing, but only the viewer can
         * choose which retained iteration is committed to this game. */
        if(!publish())return false;
        while(alive()){
            if(lab_live_read_finish(session,&request_turn,&request_depth)&&request_turn==live.turn){
                finish_requested=true;finish_depth=request_depth;break;
            }
            wait_tick();
        }
        if(!alive())return false;
    }
    live.committed_depth=live.completed_depth;
    if(finish_requested&&finish_depth){
        live.committed_depth=finish_depth>live.completed_depth?live.completed_depth:finish_depth;
    }
    const LabLiveIteration *chosen=&live.iteration[live.committed_depth];chess_move_t move;
    if(!chosen->available||!chosen->pv_length||!fight_parse_move(&board->state,chosen->pv_uci[0],&move)||!fight_board_play(board,move))return fail("Completed search returned an illegal move");
    live.own_from=move.from;live.own_to=move.to;fight_move_text(move,live.own_uci);snprintf(live.own_san,sizeof(live.own_san),"%s",board->san[board->count-1]);board_cells(&board->state,live.after_our_board);memcpy(live.final_board,live.after_our_board,64);
    if(timeout)fprintf(stdout,"TURN %u watchdog: discarded incomplete depth %u; committed completed depth %u\n",live.turn,stopped_depth,live.committed_depth);
    if(early_finish)fprintf(stdout,"TURN %u early finish: stopped depth %u; retained through depth %u; committed depth %u\n",live.turn,stopped_depth,live.completed_depth,live.committed_depth);
    live.working_depth=live.completed_depth;
    if(board->state.game_result)result(board);else live.phase=LAB_LIVE_OPPONENT;
    return publish();
}
static bool opponent_reply(FightBoard *board,UciEngine *opponent,int milliseconds){
    char moves[4096];fight_position_text(board,moves);if(!uci_search(opponent,moves,milliseconds))return fail(opponent->error);
    while(alive()&&uci_poll(opponent)!=UCI_MOVED){if(opponent->status==UCI_ERROR)return fail(opponent->error);wait_tick();}
    if(!alive())return false;chess_move_t move;
    if(!fight_parse_move(&board->state,opponent->bestmove,&move)||!fight_board_play(board,move))return fail("Stockfish returned an illegal move");
    live.reply_from=move.from;live.reply_to=move.to;fight_move_text(move,live.reply_uci);snprintf(live.reply_san,sizeof(live.reply_san),"%s",board->san[board->count-1]);board_cells(&board->state,live.final_board);
    if(board->state.game_result)result(board);else live.phase=LAB_LIVE_READY;
    fprintf(stdout,"TURN %u complete: %s %s / Stockfish Elo setting %d\n",live.turn,live.own_uci,live.reply_uci,opponent->elo);fflush(stdout);
    return publish();
}
static bool begin_turn(unsigned turn,const FightBoard *board,int depth,int time_ms){
    char directory[4096];if(snprintf(directory,sizeof(directory),"%s/turn-%06u",session,turn)>=(int)sizeof(directory))return false;
    if(mkdir(directory,0700)&&errno!=EEXIST)return false;
    uint32_t revision=live.revision;
    live=(LabLiveState){.magic=LAB_LIVE_MAGIC,.version=LAB_LIVE_VERSION,.bytes=sizeof(LabLiveState),.revision=revision,.turn=turn,.phase=LAB_LIVE_STARTING,.maximum_depth=(unsigned)depth,.search_ms=(unsigned)time_ms,.opponent_elo=2000,.own_from=-1,.own_to=-1,.reply_from=-1,.reply_to=-1};
    snprintf(live.bot_white,sizeof(live.bot_white),"%s",own_bot);snprintf(live.bot_black,sizeof(live.bot_black),"Stockfish 2000");
    board_cells(&board->state,live.root_board);memcpy(live.after_our_board,live.root_board,64);memcpy(live.final_board,live.root_board,64);
    return publish();
}
/* Play mode (--search MOVES, visual_lab/play): the bot's move in a game against a
 * person. One search of the position after MOVES (UCI from the initial position,
 * "" for the start; a game from a set-up position comes as "fen <FEN> moves <UCI>",
 * play_position.h), recorded and published exactly like a game turn (turn 0), so
 * the presentation can show its tree while it runs. When the search ends its move
 * is published (phase OPPONENT, own_uci) and the worker waits until it is stopped.
 * SIGTERM ends it at once, also mid-search: the recording's file is unlinked as
 * soon as the search has attached to it, so nothing is left behind. */
static int play_search(const char *moves,int depth,int time_ms,unsigned capacity){
    FightBoard board;fight_board_init(&board);bool legal=true;
    if(!strncmp(moves,"fen ",4)){ /* the game began from this position, not the start */
        const char *rest=strstr(moves," moves");
        legal=play_position_from_fen(moves+4,&board.state);moves=rest?rest+6:"";
    }
    char *copy=strdup(moves),*save=NULL;legal=legal&&copy!=NULL;
    for(char *text=copy?strtok_r(copy," ",&save):NULL;text&&legal;text=strtok_r(NULL," ",&save)){
        chess_move_t move;legal=fight_parse_move(&board.state,text,&move)&&fight_board_play(&board,move);
    }
    free(copy);
    if(!begin_turn(0,&board,depth,time_ms))return 2;
    bool bot_white=board.state.turn==WHITE; /* the bot is the side to move; its opponent is the person */
    snprintf(live.bot_white,sizeof(live.bot_white),"%s",bot_white?own_bot:"Player");snprintf(live.bot_black,sizeof(live.bot_black),"%s",bot_white?"Player":own_bot);
    if(!legal){fail("Illegal move in the game record");return 1;}
    if(board.state.game_result){fail("The game is already over");return 1;}
    signal(SIGTERM,SIG_DFL);
    search_root=board;TreeMapping mapping={0};
    if(!tree_mapping_create(&mapping,capacity)){fail("Cannot allocate bounded search recording");return 2;}
    setenv("ECE453_TREE_TRACE",mapping.path,1);tree_trace_live_observer(iteration_observer,NULL);
    const BotEntry *bot=bot_find(own_bot);SearchContext ctx={0};init_tt(&ctx);
    if(!bot||!ctx.table){tree_mapping_close(&mapping);fail("Cannot start the search");return 3;}
    ctx.time_ms=time_ms;live.phase=LAB_LIVE_SEARCHING;live.started_at=fight_now();publish();
    chess_state_t state=search_root.state;chess_move_t move={0};
    tree_trace_begin(&ctx,&state,depth);
    unlink(mapping.path);mapping.path[0]=0; /* both mappings exist now: the file name is no longer needed */
    watched=&ctx;worker_tree_begin(session);watched_trace=mapping.trace;
    bool found=false;
    if(play_bot(play_bot_index(own_bot))->fixed){
        /* A fixed-depth bot searches exactly the depth it is given and ignores the clock (it has
         * no time limit: ctx.deadline stays 0, and bot_search.c sets no watchdog for it). It is
         * run at depth 1, 2, ... up to the limit, each a whole search of its own from the same
         * position (the move at the limit is the bot's own move at that depth), and each finished
         * depth is published as an iteration, so the screens show the search going on however
         * long the limit takes. Its own table, if any, is its own (pc_tb_MVV_LVA_q_TT allocates
         * and frees one each search). */
        free_tt(&ctx);
        for(int d=1;d<=depth&&alive();d++){
            chess_move_t at={0};state=search_root.state;
            ctx.current_iteration_depth=d;
            if(d>1)tree_trace_begin(&ctx,&state,d);
            bool ok=bot->choose(&ctx,&state,&at,d);
            if(ok)ctx.completed_iteration_depth=d;   /* before the trace's end: its stats say depth d is complete */
            tree_trace_end(&ctx,at,ok);
            if(!ok)break;
            found=true;move=at;
        }
    }else{
        found=bot->choose(&ctx,&state,&move,depth);tree_trace_end(&ctx,move,found);
    }
    progress_due=tree_due=0;progress();watched=NULL;watched_trace=NULL; /* the last sample: what the whole search visited */
    free_tt(&ctx);tree_mapping_close(&mapping);
    if(!found||!live.completed_depth||!fight_board_play(&board,move)){fail("The search found no move");return 1;}
    live.own_from=move.from;live.own_to=move.to;fight_move_text(move,live.own_uci);
    snprintf(live.own_san,sizeof(live.own_san),"%s",board.san[board.count-1]);
    board_cells(&board.state,live.after_our_board);memcpy(live.final_board,live.after_our_board,64);
    live.search_finished=1;live.committed_depth=live.working_depth=live.completed_depth;live.phase=LAB_LIVE_OPPONENT;
    if(!publish())return 2;
    printf("SEARCH done: depth %u, move %s (%s), %.1f s\n",live.completed_depth,live.own_uci,live.own_san,fight_now()-live.started_at);fflush(stdout);
    while(alive())wait_tick(); /* the presentation stops this worker once it has the move */
    return 0;
}
/* Measurement (--bench MOVES): one search of the position after MOVES (UCI,
 * from the initial position; "" for the start), in this process, without
 * Stockfish, recording into the session exactly as a game turn does (turn 0);
 * --no-trace searches without any recording. Prints the iteration lines and
 * the engine's speed. The search is deterministic for a depth it completes. */
static int bench(const char *moves,int depth,int time_ms,unsigned capacity,bool trace){
    FightBoard board;fight_board_init(&board);
    if(moves&&*moves&&!fight_opening_play(&board,moves)){fprintf(stderr,"Bench: illegal move list\n");return 2;}
    if(!begin_turn(0,&board,depth,time_ms))return 2;
    search_root=board;TreeMapping mapping={0};
    if(trace){
        if(!tree_mapping_create(&mapping,capacity)){fprintf(stderr,"Bench: cannot allocate the recording\n");return 2;}
        setenv("ECE453_TREE_TRACE",mapping.path,1);tree_trace_live_observer(iteration_observer,NULL);
    }
    live.phase=LAB_LIVE_SEARCHING;live.started_at=fight_now();publish();
    const BotEntry *bot=bot_find(own_bot);if(!bot)return 3;
    SearchContext ctx={0};init_tt(&ctx);if(!ctx.table)return 3;ctx.time_ms=time_ms;
    chess_state_t state=search_root.state;chess_move_t move={0};
    double started=fight_now();
    tree_trace_begin(&ctx,&state,depth);bool found=bot->choose(&ctx,&state,&move,depth);tree_trace_end(&ctx,move,found);
    double seconds=fight_now()-started;char text[6];fight_move_text(move,text);
    printf("BENCH %s: completed depth %d, %" PRIu64 " engine nodes in %.3f s (%.0f nodes/s, includes recording), move %s, recording %s capacity %u\n",
           found?"ok":"failed",ctx.completed_iteration_depth,ctx.nodes_visited,seconds,ctx.nodes_visited/fmax(seconds,1e-9),text,trace?"on":"off",capacity);
    fflush(stdout);free_tt(&ctx);if(trace)tree_mapping_close(&mapping);
    return found?0:1;
}
int main(int argc,char **argv){
    /* A Pi 5 launcher gives the search (and Stockfish, which inherits this) its own core. */
    lab_platform_apply_cpus("LAB_WORKER_CPUS");
    int depth=10,time_ms=40000,sf_ms=500;unsigned capacity=LAB_LIVE_GEOMETRY_DEFAULT;const char *sf=NULL,*bench_moves=NULL,*search_moves=NULL;bool defer_commit=false,trace=true;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--defer-commit"))defer_commit=true;
        else if(!strcmp(argv[i],"--no-trace"))trace=false;
        else if(i+1<argc&&!strcmp(argv[i],"--session"))session=argv[++i];
        else if(i+1<argc&&!strcmp(argv[i],"--stockfish"))sf=argv[++i];
        else if(i+1<argc&&!strcmp(argv[i],"--depth"))depth=atoi(argv[++i]);
        else if(i+1<argc&&!strcmp(argv[i],"--time-ms"))time_ms=atoi(argv[++i]);
        else if(i+1<argc&&!strcmp(argv[i],"--sf-ms"))sf_ms=atoi(argv[++i]);
        else if(i+1<argc&&!strcmp(argv[i],"--capacity"))capacity=(unsigned)strtoul(argv[++i],NULL,10);
        else if(i+1<argc&&!strcmp(argv[i],"--bench"))bench_moves=argv[++i];
        else if(i+1<argc&&!strcmp(argv[i],"--search"))search_moves=argv[++i];
        else if(i+1<argc&&!strcmp(argv[i],"--bot"))own_bot=argv[++i];
        else{fprintf(stderr,"Unknown/incomplete option %s\n",argv[i]);return 2;}
    }
    if(!session||depth<1||depth>LAB_LIVE_DEPTH||time_ms<1||time_ms>(bench_moves?600000:search_moves?99000:40000)||sf_ms<1||sf_ms>10000||capacity<16384||capacity>LAB_LIVE_GEOMETRY_LIMIT){
        fprintf(stderr,"Usage: live_game_worker --session DIR [--depth 1..16 --time-ms 1..40000 --sf-ms 500 --stockfish PATH --capacity 16384..%u --defer-commit]\n"
                       "       live_game_worker --session DIR --bench \"UCI MOVES\" [--depth --time-ms (to 600000) --capacity --no-trace]\n"
                       "       live_game_worker --session DIR --search \"UCI MOVES\" [--depth --time-ms (to 99000) --capacity]\n"
                       "       any of them with --bot NAME (one of play/play_bots.c; default %s)\n",LAB_LIVE_GEOMETRY_LIMIT,play_bot(PLAY_BOT_DEFAULT)->function);return 2;}
    /* Only the bots of play_bots.c may run (all eight of search.c; the fixed-depth ones are
     * searched depth by depth in --search mode, play_search). */
    if(!bot_find(own_bot)||play_bot_index(own_bot)<0){
        fprintf(stderr,"--bot %s: not one of",own_bot);
        for(int i=0;i<PLAY_BOT_COUNT;i++)fprintf(stderr," %s",play_bot(i)->function);
        fprintf(stderr,"\n");return 2;
    }
    if(mkdir(session,0700)&&errno!=EEXIST){perror(session);return 2;}
    owner_pid=getppid();signal(SIGTERM,stop_signal);signal(SIGINT,stop_signal);signal(SIGPIPE,SIG_IGN);zobrist_init();
    if(bench_moves)return bench(bench_moves,depth,time_ms,capacity,trace);
    if(search_moves)return play_search(search_moves,depth,time_ms,capacity);
    FightBoard board;fight_board_init(&board);if(!begin_turn(0,&board,depth,time_ms))return 2;
    char found[1024],error_log[4096];sf=stockfish_path(sf,found);if(!sf){fail("Stockfish executable missing (set LAB_STOCKFISH)");return 1;}
    snprintf(error_log,sizeof(error_log),"%s/stockfish.log",session);UciEngine opponent;uci_init(&opponent);
    if(!uci_start(&opponent,sf,2000,error_log)){fail(opponent.error);uci_close(&opponent);return 1;}
    while(alive()&&uci_poll(&opponent)!=UCI_READY){if(opponent.status==UCI_ERROR){fail(opponent.error);uci_close(&opponent);return 1;}wait_tick();}
    if(!alive()){uci_close(&opponent);return 0;}
    fprintf(stdout,"Opponent: %s / UCI_LimitStrength true / UCI_Elo %d / %s\n",opponent.name,opponent.elo,sf);fflush(stdout);
    unsigned turn=0;int exit_status=0;
    while(alive()){
        if(!run_search(&board,&opponent,depth,time_ms,capacity,defer_commit)){exit_status=alive()?1:0;break;}
        if(live.phase!=LAB_LIVE_TERMINAL&&!opponent_reply(&board,&opponent,sf_ms)){exit_status=alive()?1:0;break;}
        /* Completion does not start another move. The presentation explicitly
         * requests the next pair only when its natural loop wraps. */
        while(alive()){
            unsigned requested=turn;if(lab_live_read_request(session,&requested)&&requested>turn){
                if(live.phase==LAB_LIVE_TERMINAL){fail("Game is complete; start a new session");exit_status=1;goto done;}
                if(requested!=turn+1){fail("Requested turn is not the next game position");exit_status=1;goto done;}
                turn=requested;break;
            }
            wait_tick();
        }
        if(!alive())break;if(!begin_turn(turn,&board,depth,time_ms)){exit_status=1;break;}
    }
done:
    uci_close(&opponent);return exit_status;
}

// Local verification only; nothing here is linked into the normal apps.
#define _POSIX_C_SOURCE 200809L
#include "../../chess.c" // Lets fixture setup use the engine's own hash builder.
#include "../../bot_worker.h"
#include "../../bot_registry.h"
#include <ctype.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

extern int Delta_Quiesce(SearchContext *,chess_state_t *,chess_move_list_t *,int,int,int,bool);
static int evaluations;
static bool saw_promotion, saw_ep;
static int probe_eval(const chess_state_t *state){
    evaluations++;
    if(state->board[63]==QUEEN) saw_promotion=true; // White queen on h8.
    if(state->board[43]==PAWN && state->board[35]==EMPTY) saw_ep=true;
    return 0;
}
static void fixture(chess_state_t *s,const char *fen){
    memset(s,0,sizeof *s);int row=7,col=0;
    while(*fen!=' '){
        char c=*fen++;
        if(c=='/'){row--;col=0;continue;}
        if(isdigit((unsigned char)c)){col+=c-'0';continue;}
        const char *types=" pnbrqk";const char *at=strchr(types,tolower((unsigned char)c));assert(at);
        int type=(int)(at-types),color=islower((unsigned char)c)?BLACK:WHITE;
        int sq=row*8+col++;s->board[sq]=(uint8_t)(type|(color<<3));
        if(type==KING)s->king_sq[color]=(uint8_t)sq;
    }
    s->turn=fen[1]=='w'?WHITE:BLACK;build_bitmasks(s);
    // Only the EP fixture has an en-passant right; stored as the pawn square.
    if(strstr(fen," d6 "))s->en_passant_sq=35;
    s->repetition_keys[0]=zobrist_hash(s);
}
static void check_q(const char *fen,bool pruned){
    chess_state_t s;fixture(&s,fen);chess_state_t before=s;
    chess_move_list_t moves;generate_legal_moves(&s,&moves);assert(moves.count);
    SearchContext ctx={.evaluate=probe_eval};evaluations=0;
    int score=Delta_Quiesce(&ctx,&s,&moves,s.turn==WHITE?301:-302,s.turn==WHITE?302:-301,0,s.turn==WHITE);
    assert(!memcmp(&s,&before,sizeof s));assert(score==0);
    if(pruned)assert(evaluations==1);else assert(evaluations>1);
}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static BotStats request(BotWorker *w,const char *exe,const char *name,chess_state_t *s,int depth,int ms){
    chess_state_t before=*s;chess_move_t move;bool found=false;
    assert(bot_worker_start_limited(w,exe,s,depth,ms,name));double start=now();
    BotStatus status;
    do{
        status=bot_worker_poll(w,&move,&found);
        struct timespec wait={.tv_nsec=1000000};nanosleep(&wait,NULL);
        assert(now()-start<8);
    }while(status==BOT_RUNNING);
    assert(status==BOT_DONE && found && !memcmp(s,&before,sizeof *s));
    chess_move_list_t legal;generate_legal_moves(s,&legal);bool valid=false;
    for(int i=0;i<legal.count;i++)if(!memcmp(&move,&legal.moves[i],sizeof move))valid=true;
    assert(valid);return w->stats;
}
int main(int argc,char **argv){
    zobrist_init();
    if(argc==3 && !strcmp(argv[1],"--bot-worker"))return bot_worker_main(argv[2]);
    check_q("7k/8/8/3p4/3R4/8/8/K7 w - - 0 1",true);
    check_q("3k4/8/8/3p4/3R4/8/8/K7 w - - 0 1",false);
    check_q("k7/8/8/3r4/3P4/8/8/7K b - - 0 1",true);
    check_q("k7/8/8/3r4/3P4/8/8/3K4 b - - 0 1",false);
    check_q("r6k/8/8/8/8/8/7P/K7 w - - 0 1",false);
    check_q("7r/6P1/k7/8/8/8/8/K7 w - - 0 1",false);assert(saw_promotion);
    check_q("7k/8/8/3pP3/8/8/8/K7 w - d6 0 2",false);assert(saw_ep);
    puts("PASS: both colors prune ordinary captures, retain checks/evasions/promotion/EP, and restore state.");

    const char *q="pc_tb_MVV_LVA_q_TT_ID_PV",*dq="pc_tb_MVV_LVA_dq_TT_ID_PV";
    chess_state_t s;chess_init(&s);BotWorker fresh={0},mixed={0};
    BotStats q_cold=request(&fresh,argv[0],q,&s,3,0);bot_worker_cancel(&fresh);
    BotStats dq_cold=request(&fresh,argv[0],dq,&s,3,0);bot_worker_cancel(&fresh);
    request(&mixed,argv[0],dq,&s,3,0);pid_t pid=mixed.pid;
    BotStats q_after_dq=request(&mixed,argv[0],q,&s,3,0);
    assert(mixed.pid==pid && q_after_dq.nodes_visited==q_cold.nodes_visited && q_after_dq.best_score==q_cold.best_score);
    bot_worker_cancel(&mixed);
    request(&mixed,argv[0],q,&s,3,0);pid=mixed.pid;
    BotStats dq_after_q=request(&mixed,argv[0],dq,&s,3,0);
    assert(mixed.pid==pid && dq_after_q.nodes_visited==dq_cold.nodes_visited && dq_after_q.best_score==dq_cold.best_score);
    request(&mixed,argv[0],dq,&s,3,0);assert(mixed.pid==pid);
    BotStats legacy=request(&mixed,argv[0],"pc_tb_MVV_LVA_q",&s,3,0);
    BotStats legacy_again=request(&mixed,argv[0],"pc_tb_MVV_LVA_q",&s,3,0);
    assert(legacy.nodes_visited==legacy_again.nodes_visited && !legacy_again.budget_active);
    BotStats timed=request(&mixed,argv[0],dq,&s,20,20);
    assert(timed.budget_active && timed.completed_depth>0 && timed.seconds<1);
    assert(bot_worker_start_limited(&mixed,argv[0],&s,30,0,dq));
    struct timespec pause={.tv_nsec=10000000};nanosleep(&pause,NULL);
    double start=now();bot_worker_cancel(&mixed);assert(now()-start<1 && mixed.pid==0);
    request(&mixed,argv[0],dq,&s,3,0);bot_worker_cancel(&mixed);
    puts("PASS: separate variant caches, persistent PID, legacy reset, timer, cancel and restart.");
    return 0;
}

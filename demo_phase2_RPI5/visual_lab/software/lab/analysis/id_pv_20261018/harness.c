#define _POSIX_C_SOURCE 200809L
#include "search.h"
#include "piece_tables.h"
#include "measure.h"
#include <stdio.h>
#include <time.h>
#include <inttypes.h>
#ifndef COUNT_BUILD
#include "bot_worker.h"
#endif

bool pc_tb_MVV_LVA_q(SearchContext *,chess_state_t *,chess_move_t *,int);
bool pc_tb_MVV_LVA_q_TT(SearchContext *,chess_state_t *,chess_move_t *,int);
bool pc_tb_MVV_LVA_q_TT_ID_PV(SearchContext *,chess_state_t *,chess_move_t *,int);
Measurements measured;
static double clock_sec(clockid_t id){
    struct timespec t;clock_gettime(id,&t);return t.tv_sec+t.tv_nsec*1e-9;
}
typedef struct {double seconds,cpu;int complete;uint64_t nodes,hits,q;} Iteration;
static Iteration iterations[BINS];
static int active_depth;
static double iter_start,iter_cpu;
static SearchContext *active_ctx;
static uint64_t iter_nodes,iter_hits,iter_q;
static uint64_t q_total(void){uint64_t n=0;for(int i=0;i<BINS;i++)n+=measured.q[i];return n;}
void bench_iteration(int depth,int completed){
    if(completed==0){
        active_depth=depth;iter_start=clock_sec(CLOCK_MONOTONIC);
        iter_cpu=clock_sec(CLOCK_PROCESS_CPUTIME_ID);
        iter_nodes=active_ctx?active_ctx->nodes_visited:0;
        iter_hits=active_ctx?active_ctx->tt_hits:0;iter_q=q_total();
    } else if(active_depth){
        iterations[active_depth]=(Iteration){.seconds=clock_sec(CLOCK_MONOTONIC)-iter_start,
            .cpu=clock_sec(CLOCK_PROCESS_CPUTIME_ID)-iter_cpu,.complete=completed>0};
        iterations[active_depth].nodes=active_ctx?active_ctx->nodes_visited-iter_nodes:0;
        iterations[active_depth].hits=active_ctx?active_ctx->tt_hits-iter_hits:0;
        iterations[active_depth].q=q_total()-iter_q;
        active_depth=0;
    }
}

#ifdef COUNT_BUILD
extern void *chess_profile_addresses[],*search_profile_addresses[],*piece_tables_profile_addresses[];
extern const char *chess_profile_names[],*search_profile_names[],*piece_tables_profile_names[];
extern int chess_profile_count,search_profile_count,piece_tables_profile_count;
static void *addresses[100];static const char *names[100];
static uint64_t calls[100];static int map[512],nfunc;static bool counting;
void __cyg_profile_func_enter(void *fn,void *caller){
    (void)caller;if(!counting)return;
    unsigned at=((uintptr_t)fn>>2)%512;
    while(map[at]){int i=map[at]-1;if(addresses[i]==fn){calls[i]++;return;}at=(at+1)%512;}
}
void __cyg_profile_func_exit(void *fn,void *caller){(void)fn;(void)caller;}
static void hooks_init(void){
    for(int group=0;group<3;group++){
        int n=group==0?chess_profile_count:group==1?search_profile_count:piece_tables_profile_count;
        for(int j=0;j<n;j++){
            int i=nfunc++;assert(i<100);
            addresses[i]=group==0?chess_profile_addresses[j]:group==1?search_profile_addresses[j]:piece_tables_profile_addresses[j];
            names[i]=group==0?chess_profile_names[j]:group==1?search_profile_names[j]:piece_tables_profile_names[j];
            unsigned at=((uintptr_t)addresses[i]>>2)%512;
            while(map[at])at=(at+1)%512;map[at]=i+1;
        }
    }
}
#endif

static void text_move(chess_move_t m,char s[6]){
    snprintf(s,6,"%c%c%c%c",'a'+(m.from&7),'1'+(m.from>>3),'a'+(m.to&7),'1'+(m.to>>3));
    if(m.type>=1&&m.type<=4){s[4]=" nbrq"[m.type];s[5]=0;}
}
static void play(chess_state_t *state,const char *uci){
    chess_move_list_t legal;generate_legal_moves(state,&legal);
    for(int i=0;i<legal.count;i++){
        char s[6];text_move(legal.moves[i],s);
        if(!strcmp(s,uci)){make_bot_move(state,legal.moves[i]);return;}
    }
    fprintf(stderr,"Illegal replay move %s at ply %d\n",uci,state->ply_count);exit(2);
}
typedef struct {int id;char label[96];chess_state_t board;} Root;
static Root roots[300];static int nroot;
static void load(const char *path){
    FILE *file=fopen(path,"r");assert(file);char line[16384];
    while(fgets(line,sizeof line,file)){
        Root *r=&roots[nroot++];assert(nroot<=300);
        char *id=strtok(line,"\t"),*label=strtok(NULL,"\t"),*moves=strtok(NULL,"\n");
        r->id=atoi(id);snprintf(r->label,sizeof r->label,"%s",label);chess_init(&r->board);
        char *next=NULL;
        for(char *m=strtok_r(moves," ",&next);m;m=strtok_r(NULL," ",&next))play(&r->board,m);
    }
    fclose(file);
}
static void print_array(const char *name,uint64_t *values){
    printf(",\"%s\":[",name);for(int i=0;i<BINS;i++)printf("%s%" PRIu64,i?",":"",values[i]);printf("]");
}
static void output(Root *r,const char *kind,int depth,int budget,double wall,double cpu,
                   double allocation,SearchContext *ctx,chess_move_t move){
    char uci[6];text_move(move,uci);
    printf("{\"id\":%d,\"label\":\"%s\",\"kind\":\"%s\",\"depth\":%d,\"budget\":%d,\"wall\":%.9f,\"cpu\":%.9f,\"allocation\":%.9f,\"score\":%d,\"move\":\"%s\",\"nodes\":%" PRIu64 ",\"leaves\":%" PRIu64 ",\"hits\":%" PRIu64 ",\"tt_nodes\":%" PRIu64 ",\"tt_updates\":%" PRIu64 ",\"tt_evictions\":%" PRIu64 ",\"done_depth\":%d,\"current_depth\":%d,\"pv_length\":%d,\"overrun\":%.9f,\"iterations\":[",
        r->id,r->label,kind,depth,budget,wall,cpu,allocation,ctx->best_score,uci,ctx->nodes_visited,
        ctx->leaves_visited,ctx->tt_hits,ctx->tt_nodes,ctx->tt_updates,ctx->tt_evictions,
        ctx->completed_iteration_depth,ctx->current_iteration_depth,ctx->PV_length,ctx->time_overrun);
    bool first=true;
    for(int i=1;i<BINS;i++)if(iterations[i].seconds){
        printf("%s{\"depth\":%d,\"wall\":%.9f,\"cpu\":%.9f,\"complete\":%d,\"nodes\":%" PRIu64 ",\"hits\":%" PRIu64 ",\"q\":%" PRIu64 "}",first?"":",",i,iterations[i].seconds,iterations[i].cpu,iterations[i].complete,iterations[i].nodes,iterations[i].hits,iterations[i].q);first=false;
    }
    printf("]");
#ifdef COUNT_BUILD
    printf(",\"functions\":{");for(int i=0;i<nfunc;i++)printf("%s\"%s\":%" PRIu64,i?",":"",names[i],calls[i]);printf("}");
    print_array("ab",measured.ab);print_array("q",measured.q);print_array("remaining",measured.remaining);
    print_array("candidates",measured.candidates);print_array("tried",measured.tried);
    print_array("cuts",measured.cuts);print_array("firstcuts",measured.firstcuts);print_array("skipped",measured.skipped);print_array("qtried",measured.qtried);
    printf(",\"q_generated\":%" PRIu64 ",\"q_standpat\":%" PRIu64 ",\"q_incheck\":%" PRIu64 ",\"probes\":%" PRIu64 ",\"safe\":%" PRIu64 ",\"matches\":%" PRIu64 ",\"deep\":%" PRIu64 ",\"hash_order\":%" PRIu64 ",\"pv_order\":%" PRIu64,
        measured.q_generated,measured.q_standpat,measured.q_incheck,measured.probes,measured.safe,measured.matches,measured.deep,measured.hash_order,measured.pv_order);
#endif
    puts("}");fflush(stdout);
}

int main(int argc,char **argv){
    zobrist_init();
#ifndef COUNT_BUILD
    if(argc==3&&!strcmp(argv[1],"--bot-worker"))return bot_worker_main(argv[2]);
#else
    hooks_init();
#endif
    if(argc<5){fprintf(stderr,"usage: bench roots.tsv q|tt|id|persist|worker|sample depth rounds [ms]\n");return 2;}
    load(argv[1]);const char *kind=argv[2];int depth=atoi(argv[3]),rounds=atoi(argv[4]),budget=argc>5?atoi(argv[5]):0;
    SearchContext saved={0};
    bool persistent=!strcmp(kind,"persist");
    bool sampling=!strcmp(kind,"sample");
    double stop=clock_sec(CLOCK_MONOTONIC)+rounds;
    if(persistent)init_tt(&saved);
    for(int round=0;sampling?clock_sec(CLOCK_MONOTONIC)<stop:round<rounds;round++){
        for(int i=0;i<nroot;i++){
            Root *r=&roots[i];chess_state_t state=r->board;
            SearchContext local={0};SearchContext *ctx=persistent?&saved:&local;
            double allocation=clock_sec(CLOCK_MONOTONIC);
            if(strcmp(kind,"q")&&strcmp(kind,"tt")&&!persistent)init_tt(ctx);
            allocation=clock_sec(CLOCK_MONOTONIC)-allocation;
            ctx->time_ms=budget;chess_move_t move={0};
            active_ctx=ctx;
            memset(iterations,0,sizeof iterations);active_depth=0;measured=(Measurements){0};
#ifdef COUNT_BUILD
            memset(calls,0,sizeof calls);counting=true;
#endif
            double wall=clock_sec(CLOCK_MONOTONIC),cpu=clock_sec(CLOCK_PROCESS_CPUTIME_ID);
            bool found;
#ifndef COUNT_BUILD
            if(!strcmp(kind,"worker")){
                BotWorker worker={0};found=false;
                assert(bot_worker_start_limited(&worker,argv[0],&state,depth,budget,"pc_tb_MVV_LVA_q_TT_ID_PV"));
                BotStatus status;
                do{
                    status=bot_worker_poll(&worker,&move,&found);
                    struct timespec wait={.tv_nsec=1000000};nanosleep(&wait,NULL);
                }while(status==BOT_RUNNING);
                assert(status==BOT_DONE);
                ctx->nodes_visited=worker.stats.nodes_visited;ctx->best_score=worker.stats.best_score;
                ctx->completed_iteration_depth=worker.stats.completed_depth;
                cpu=worker.stats.seconds;
                bot_worker_cancel(&worker);
            }else
#endif
            {
                BotInterface choose=!strcmp(kind,"q")?pc_tb_MVV_LVA_q:!strcmp(kind,"tt")?pc_tb_MVV_LVA_q_TT:pc_tb_MVV_LVA_q_TT_ID_PV;
                found=choose(ctx,&state,&move,depth);
                cpu=clock_sec(CLOCK_PROCESS_CPUTIME_ID)-cpu;
            }
            wall=clock_sec(CLOCK_MONOTONIC)-wall;
            if(active_depth)bench_iteration(active_depth,-1);
#ifdef COUNT_BUILD
            counting=false;
#endif
            assert(found);assert(memcmp(&state,&r->board,sizeof state)==0);
            if(!sampling)output(r,kind,depth,budget,wall,cpu,allocation,ctx,move);
            if(!persistent)free_tt(ctx);
        }
    }
    if(persistent)free_tt(&saved);
    return 0;
}

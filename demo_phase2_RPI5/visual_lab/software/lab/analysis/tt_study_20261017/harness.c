#define _POSIX_C_SOURCE 200809L
#include "search.h"
#include "bench.h"
#include <stdio.h>
#include <time.h>
#include <inttypes.h>
BenchCounts bc;
bool bench_search(SearchContext *, chess_state_t *, chess_move_t *, int);
static double clock_seconds(clockid_t id){
    struct timespec t; clock_gettime(id,&t);
    return t.tv_sec+t.tv_nsec*1e-9;
}
static void move_text(chess_move_t m,char out[6]){
    snprintf(out,6,"%c%c%c%c",'a'+(m.from&7),'1'+(m.from>>3),
            'a'+(m.to&7),'1'+(m.to>>3));
    if(m.type>=1 && m.type<=4){out[4]=" nbrq"[m.type];out[5]=0;}
}
static void play(chess_state_t *state,const char *uci){
    chess_move_list_t legal; generate_legal_moves(state,&legal);
    for(int i=0;i<legal.count;i++){
        char text[6];move_text(legal.moves[i],text);
        if(strcmp(text,uci)==0){make_bot_move(state,legal.moves[i]);return;}
    }
    fprintf(stderr,"Illegal corpus move %s at ply %d\n",uci,state->ply_count);exit(2);
}
int main(int argc,char **argv){
    if(argc<4){fprintf(stderr,"usage: bench positions.tsv position_id depth [micro]\n");return 2;}
    zobrist_init();
    int wanted=atoi(argv[2]),depth=atoi(argv[3]);
    chess_state_t state;chess_init(&state);
    FILE *file=fopen(argv[1],"r");assert(file);
    char line[8192],name[80]="";
    bool loaded=false;
    while(fgets(line,sizeof line,file)){
        char *id=strtok(line,"\t"),*label=strtok(NULL,"\t"),*moves=strtok(NULL,"\n");
        if(atoi(id)!=wanted)continue;
        snprintf(name,sizeof name,"%s",label);
        char *next=NULL;
        for(char *m=strtok_r(moves," ",&next);m;m=strtok_r(NULL," ",&next))play(&state,m);
        loaded=true;break;
    }
    fclose(file);assert(loaded && state.game_result==0);
    chess_state_t before=state;
    int pieces=__builtin_popcountll(state.color_bitmask[0]|state.color_bitmask[1]);
    SearchContext ctx={0};chess_move_t move={0};
    bc=(BenchCounts){0};
    double wall=clock_seconds(CLOCK_MONOTONIC),cpu=clock_seconds(CLOCK_PROCESS_CPUTIME_ID);
    if(argc>4){
        chess_move_list_t moves;generate_legal_moves(&state,&moves);
        const int loops=1000000;
        volatile uint64_t checksum=0;
        for(int i=0;i<loops;i++){
            chess_move_t m=moves.moves[i%moves.count];
            chess_move_undo_t undo=make_bot_move(&state,m);
            checksum^=state.repetition_keys[state.ply_count];
            undo_bot_move(&state,m,undo);
        }
        cpu=clock_seconds(CLOCK_PROCESS_CPUTIME_ID)-cpu;
        wall=clock_seconds(CLOCK_MONOTONIC)-wall;
        assert(memcmp(&state,&before,sizeof state)==0);
        printf("{\"id\":%d,\"name\":\"%s\",\"loops\":%d,\"cpu\":%.9f,\"wall\":%.9f,\"checksum\":%" PRIu64 "}\n",wanted,name,loops,cpu,wall,checksum);
        return 0;
    }
    bool found=bench_search(&ctx,&state,&move,depth);
    cpu=clock_seconds(CLOCK_PROCESS_CPUTIME_ID)-cpu;
    wall=clock_seconds(CLOCK_MONOTONIC)-wall;
    assert(found);assert(memcmp(&state,&before,sizeof state)==0);
    char uci[6];move_text(move,uci);
    printf("{\"id\":%d,\"name\":\"%s\",\"pieces\":%d,\"depth\":%d,\"cpu\":%.9f,\"wall\":%.9f,\"score\":%d,\"move\":\"%s\",\"nodes\":%" PRIu64 ",\"leaves\":%" PRIu64 ",\"tt_nodes\":%" PRIu64 ",\"hits\":%" PRIu64 ",\"updates\":%" PRIu64 ",\"evictions\":%" PRIu64 ",\"ab\":%" PRIu64 ",\"q\":%" PRIu64 ",\"gen\":%" PRIu64 ",\"make\":%" PRIu64 ",\"probes\":%" PRIu64 ",\"safe\":%" PRIu64 ",\"matches\":%" PRIu64 ",\"deep_matches\":%" PRIu64 ",\"orders\":%" PRIu64 ",\"entry_bytes\":%zu}\n",
        wanted,name,pieces,depth,cpu,wall,ctx.best_score,uci,ctx.nodes_visited,ctx.leaves_visited,ctx.tt_nodes,ctx.tt_hits,ctx.tt_updates,ctx.tt_evictions,bc.ab,bc.q,bc.gen,bc.make,bc.probes,bc.safe,bc.matches,bc.deep_matches,bc.orders,sizeof(TransTableEntry));
}

#include "search.h"
#include "bench.h"
#include <stdio.h>
BenchCounts bc;
void bench_refresh(chess_state_t *);
void bench_probe_init(SearchContext *);
int bench_probe(SearchContext *,chess_state_t *,int);
static void play(chess_state_t *s,int from,int to){
    chess_move_list_t moves;generate_legal_moves(s,&moves);
    for(int i=0;i<moves.count;i++) if(moves.moves[i].from==from && moves.moves[i].to==to){
        make_bot_move(s,moves.moves[i]);return;
    }
    assert(false);
}
int main(void){
    zobrist_init();
    chess_state_t rich={0};
    rich.board[0]=KING;rich.board[63]=KING|8;
    rich.board[1]=KNIGHT;rich.board[62]=KNIGHT|8;
    rich.board[20]=QUEEN;
    bench_refresh(&rich);
    // Return to A once via ...Nh6; approach A again via ...Nf6.
    // The final position is new, but Black can repeat A a third time NOW.
    int moves[][2]={{1,18},{62,47},{18,1},{47,62},{1,18},{62,45},{18,1}};
    for(int i=0;i<7;i++) play(&rich,moves[i][0],moves[i][1]);
    assert(rich.game_result==0);
    uint64_t key=rich.repetition_keys[rich.ply_count];
    for(int i=rich.ply_count-2;i>=0;i-=2) assert(rich.repetition_keys[i]!=key);
    chess_state_t fresh=rich;
    memset(fresh.repetition_keys,0,sizeof fresh.repetition_keys);
    fresh.ply_count=fresh.repetition_start=0;fresh.repetition_keys[0]=key;
    SearchContext ctx;bench_probe_init(&ctx);
    int first=bench_probe(&ctx,&fresh,3);
    uint64_t hits=ctx.tt_hits;
    int reused=bench_probe(&ctx,&rich,3);
    uint64_t added_hits=ctx.tt_hits-hits;
    free(ctx.table);bench_probe_init(&ctx);
    int cold=bench_probe(&ctx,&rich,3);
    printf("{\"fresh_score\":%d,\"rich_warm_score\":%d,\"rich_cold_score\":%d,\"added_hits\":%llu}\n",first,reused,cold,(unsigned long long)added_hits);
    free(ctx.table);
}

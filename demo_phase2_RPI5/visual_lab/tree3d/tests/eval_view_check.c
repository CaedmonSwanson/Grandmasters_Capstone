/* lab_eval_compute (eval_view.c) against the engine's own piece_table_eval (piece_tables.c):
 *   - random boards of every density, any mix of the twelve pieces (so promotions and a phase
 *     far past the cap of 24 are covered), and the empty board;
 *   - every position of random legal games played with chess.c's own move generator
 *     (promotions, castling and en passant as the engine makes them);
 *   - the breakdown's own sums: per side, the phase cap and the taper, recomputed here;
 *   - a board holding a letter that is not a piece is reported invalid.
 * Prints PASS, or FAIL with the first difference. Headless: no window. */
#include "../eval_view.h"
/* chess.h's WHITE/BLACK (0/1) would collide with raylib's colour macros; nothing here draws. */
#undef WHITE
#undef BLACK
#include "chess.h"
#include "piece_tables.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t rng=0x9E3779B97F4A7C15ull;
static uint32_t next(void){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return (uint32_t)(rng>>16);}

static void ascii(const chess_state_t *s,char board[64]){
    static const char *letters=" PNBRQK";
    for(int sq=0;sq<64;sq++){
        int piece=s->board[sq],type=piece&7;
        char c=type>=1&&type<=6?letters[type]:' ';
        if(type>=1&&type<=6&&(piece>>3))c=(char)(c-'A'+'a');
        board[sq]=c;
    }
}
static int failures;
static bool same(const chess_state_t *s,const char *what,long index){
    char board[64];ascii(s,board);
    LabEvalBreakdown b;lab_eval_compute(board,&b);
    int engine=piece_table_eval(s);
    /* the breakdown must also add up on its own */
    int mg[2]={0,0},eg[2]={0,0},raw=0;
    for(int sq=0;sq<64;sq++){if(board[sq]==' ')continue;int side=board[sq]>='a';mg[side]+=b.mg[sq];eg[side]+=b.eg[sq];raw+=b.phase_inc[sq];}
    int phase=raw>24?24:raw,taper=((mg[0]-mg[1])*phase+(eg[0]-eg[1])*(24-phase))/24;
    bool ok=b.valid&&b.score==engine&&mg[0]==b.mg_side[0]&&mg[1]==b.mg_side[1]&&eg[0]==b.eg_side[0]&&eg[1]==b.eg_side[1]&&
            raw==b.phase_raw&&phase==b.phase&&b.mg_score==mg[0]-mg[1]&&b.eg_score==eg[0]-eg[1]&&taper==b.score;
    if(!ok&&failures++<5){
        printf("FAIL %s %ld: lab_eval_compute %d, piece_table_eval %d (valid %d, phase %d of %d)\n  ",what,index,b.score,engine,b.valid,b.phase,b.phase_raw);
        for(int r=7;r>=0;r--){for(int f=0;f<8;f++)putchar(board[r*8+f]==' '?'.':board[r*8+f]);putchar(r?'/':'\n');}
    }
    return ok;
}

int main(void){
    init_piece_tables();zobrist_init();
    long boards=0,positions=0,games=0,promotions=0,capped=0;
    /* random boards */
    for(long i=0;i<200000;i++){
        chess_state_t s;memset(&s,0,sizeof s);
        uint32_t density=i==0?0:next()%101; /* percent of squares occupied */
        for(int sq=0;sq<64;sq++){
            if(next()%100>=density)continue;
            int type=1+(int)(next()%6),side=(int)(next()%2);
            s.board[sq]=(uint8_t)(type|(side<<3));
            s.color_bitmask[side]|=1ull<<sq;s.piece_bitmask[type-1]|=1ull<<sq;
        }
        char board[64];ascii(&s,board);LabEvalBreakdown b;lab_eval_compute(board,&b);if(b.phase_raw>24)capped++;
        same(&s,"random board",i);boards++;
    }
    /* random legal games, every position */
    for(long g=0;g<3000;g++){
        chess_state_t *s=malloc(sizeof *s);if(!s)return 1;
        chess_init(s);same(s,"game start",g);positions++;
        for(int ply=0;ply<400&&s->game_result==0;ply++){
            chess_move_list_t moves;generate_legal_moves(s,&moves);
            if(!moves.count)break;
            /* prefer promotions and captures now and then, so the long tail is reached */
            chess_move_t move=moves.moves[next()%moves.count];
            for(int k=0;k<moves.count;k++)if(moves.moves[k].type>=1&&moves.moves[k].type<=4&&next()%2){move=moves.moves[k];break;}
            if(move.type>=1&&move.type<=4)promotions++;
            if(!make_move(s,move))break;
            same(s,"game position",positions);positions++;
        }
        free(s);games++;
    }
    /* a letter that is not a piece */
    char odd[64];memset(odd,' ',64);odd[4]='K';odd[60]='k';odd[27]='x';
    LabEvalBreakdown b;lab_eval_compute(odd,&b);
    if(b.valid&&failures++<5)printf("FAIL: a board with 'x' is reported valid\n");
    printf("%ld random boards (%ld with the phase past 24), %ld positions of %ld random legal games (%ld promotions)\n",boards,capped,positions,games,promotions);
    if(failures){printf("FAIL: %d differences\n",failures);return 1;}
    printf("PASS: lab_eval_compute equals piece_table_eval on all of them\n");
    return 0;
}

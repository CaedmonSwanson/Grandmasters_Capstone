#include "search.h"
#include "piece_tables.h"
#include "measure.h"
#include <stdio.h>
int Quiesce(SearchContext*,chess_state_t*,chess_move_list_t*,int,int,int,bool);
void MVV_LVA_ordering(const chess_state_t*,chess_move_list_t*);
static void place(chess_state_t *s,int sq,int type,int side){s->board[sq]=type|(side<<3);s->piece_bitmask[type-1]|=UINT64_C(1)<<sq;s->color_bitmask[side]|=UINT64_C(1)<<sq;if(type==KING)s->king_sq[side]=sq;}
int main(int argc,char**argv){
 (void)argc;zobrist_init();init_piece_tables();prof_init();bool lazy=!strcmp(argv[1],"lazy");
 for(int side=0;side<2;side++)for(int mate=0;mate<2;mate++){
  chess_state_t s={0};s.turn=side;
  if(side==BLACK){place(&s,56,KING,BLACK);place(&s,42,KING,WHITE);place(&s,mate?49:41,QUEEN,WHITE);}
  else{place(&s,0,KING,WHITE);place(&s,18,KING,BLACK);place(&s,mate?9:17,QUEEN,BLACK);}
  chess_move_list_t moves;generate_legal_moves(&s,&moves);assert(moves.count==0);
  SearchContext ctx={.evaluate=piece_table_eval,.order=MVV_LVA_ordering};prof_start();
  int alpha=side==BLACK?2000:-3000,beta=side==BLACK?3000:-2000;
  int got=Quiesce(&ctx,&s,lazy?NULL:&moves,alpha,beta,0,side==WHITE);prof_stop();
  int want=mate?(side==BLACK?32000:-32000):0;assert(got==want);
 }
 puts("PASS: both colors, mate and stalemate, including stand-pat cutoff windows");
}

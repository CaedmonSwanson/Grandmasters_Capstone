#define _POSIX_C_SOURCE 200809L
#include "search.h"
#include "measure.h"
#include <stdio.h>
#include <time.h>
#include <inttypes.h>
#include <stddef.h>
bool pc_tb_MVV_LVA_q_TT_ID_PV(SearchContext*,chess_state_t*,chess_move_t*,int);
bool pc_tb_MVV_LVA_TT_ID_PV_SEE(SearchContext*,chess_state_t*,chess_move_t*,int);
bool experiment_choose(SearchContext*,chess_state_t*,chess_move_t*,int);
static double now(clockid_t id){struct timespec t;clock_gettime(id,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static void textmove(chess_move_t m,char out[6]){snprintf(out,6,"%c%c%c%c",'a'+(m.from&7),'1'+(m.from>>3),'a'+(m.to&7),'1'+(m.to>>3));if(m.type>=1&&m.type<=4){out[4]=" nbrq"[m.type];out[5]=0;}}
static void play(chess_state_t *s,const char *uci){chess_move_list_t ms;generate_legal_moves(s,&ms);for(int i=0;i<ms.count;i++){char text[6];textmove(ms.moves[i],text);if(!strcmp(text,uci)){make_bot_move(s,ms.moves[i]);return;}}fprintf(stderr,"Illegal replay %s ply %d\n",uci,s->ply_count);exit(2);}
static void choose(chess_state_t *s,SearchContext *ctx,const char *bot,int depth,int ms,int id){
 chess_state_t before=*s;chess_move_t m={0};ctx->time_ms=ms;prof_start();
 double wall=now(CLOCK_MONOTONIC),cpu=now(CLOCK_PROCESS_CPUTIME_ID);
 bool ok=experiment_choose(ctx,s,&m,depth);
 cpu=now(CLOCK_PROCESS_CPUTIME_ID)-cpu;wall=now(CLOCK_MONOTONIC)-wall;prof_stop();
 assert(memcmp(&before,s,offsetof(chess_state_t,repetition_keys))==0);
 assert(before.repetition_start==s->repetition_start);
 assert(!memcmp(before.repetition_keys,s->repetition_keys,(s->ply_count+1)*sizeof(uint64_t)));
 char text[6];textmove(m,text);
 printf("{\"id\":%d,\"ok\":%d,\"move\":\"%s\",\"score\":%d,\"wall\":%.9f,\"cpu\":%.9f,\"depth\":%d,\"current\":%d,\"nodes\":%llu,\"tt_hits\":%llu,\"leaves\":%llu",id,ok,text,ctx->best_score,wall,cpu,ctx->completed_iteration_depth,ctx->current_iteration_depth,ctx->nodes_visited,ctx->tt_hits,ctx->leaves_visited);
 metric_dump(stdout);prof_dump(stdout);puts("}");fflush(stdout);
}
int main(int argc,char **argv){
 zobrist_init();prof_init();
 if(argc==2&&!strcmp(argv[1],"serve")){
  chess_state_t state;chess_init(&state);SearchContext ctx[2]={0};char line[32768];
  while(fgets(line,sizeof line,stdin)){
   if(!strncmp(line,"play ",5)){line[strcspn(line,"\r\n")]=0;play(&state,line+5);puts("{}");fflush(stdout);}
   else if(!strncmp(line,"go ",3)){char bot[32];int depth,ms;sscanf(line+3,"%31s %d %d",bot,&depth,&ms);int i=state.turn;if(!ctx[i].table)init_tt(&ctx[i]);choose(&state,&ctx[i],bot,depth,ms,0);}
   else if(!strncmp(line,"quit",4))break;
  }for(int i=0;i<2;i++)free_tt(&ctx[i]);return 0;
 }
 if(argc<6){fprintf(stderr,"bench positions.tsv id depth rounds bot [ms]\n");return 2;}
 FILE *f=fopen(argv[1],"r");assert(f);char line[32768];int requested=atoi(argv[2]),depth=atoi(argv[3]),rounds=atoi(argv[4]),ms=argc>6?atoi(argv[6]):0;
 while(fgets(line,sizeof line,f)){char *idtext=strtok(line,"\t"),*label=strtok(NULL,"\t"),*moves=strtok(NULL,"\n");(void)label;int id=atoi(idtext);if(requested>=0&&id!=requested)continue;chess_state_t s;chess_init(&s);char *save=NULL;for(char *m=strtok_r(moves," ",&save);m;m=strtok_r(NULL," ",&save))play(&s,m);
 for(int r=0;r<rounds;r++){SearchContext ctx={0};init_tt(&ctx);choose(&s,&ctx,argv[5],depth,ms,id);free_tt(&ctx);}}
 fclose(f);return 0;
}

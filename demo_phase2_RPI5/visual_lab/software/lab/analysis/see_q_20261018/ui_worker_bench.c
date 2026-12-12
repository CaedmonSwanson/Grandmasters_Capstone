#define main unused_benchmark_main
#include "harness.c"
#undef main
#include "bot_worker.h"
#include <unistd.h>
int main(int argc,char **argv){
 zobrist_init();
 if(argc==3&&!strcmp(argv[1],"--bot-worker"))return bot_worker_main(argv[2]);
 assert(argc==4);FILE *f=fopen(argv[1],"r");assert(f);
 const char *name=!strcmp(argv[2],"old")?"pc_tb_MVV_LVA_q_TT_ID_PV":"pc_tb_MVV_LVA_TT_ID_PV_SEE";
 char line[32768];int rounds=atoi(argv[3]);
 while(fgets(line,sizeof line,f)){
  char *idtext=strtok(line,"\t"),*label=strtok(NULL,"\t"),*moves=strtok(NULL,"\n");(void)label;
  chess_state_t s;chess_init(&s);char *save=NULL;
  for(char *m=strtok_r(moves," ",&save);m;m=strtok_r(NULL," ",&save))play(&s,m);
  for(int r=0;r<rounds;r++){
   BotWorker worker={0};chess_move_t move;bool found=false;
   double wall=now(CLOCK_MONOTONIC);
   assert(bot_worker_start_limited(&worker,argv[0],&s,6,0,name));
   BotStatus status;
   do{status=bot_worker_poll(&worker,&move,&found);if(status==BOT_RUNNING){struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);}}while(status==BOT_RUNNING);
   assert(status==BOT_DONE&&found);char text[6];textmove(move,text);
   printf("{\"id\":%d,\"round\":%d,\"variant\":\"%s\",\"search_seconds\":%.9f,\"total_wall\":%.9f,\"score\":%d,\"move\":\"%s\"}\n",atoi(idtext),r,argv[2],worker.stats.seconds,now(CLOCK_MONOTONIC)-wall,worker.stats.best_score,text);
   fflush(stdout);bot_worker_cancel(&worker);
  }
 }
 fclose(f);return 0;
}

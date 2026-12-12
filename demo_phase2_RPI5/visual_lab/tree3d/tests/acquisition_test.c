#define _POSIX_C_SOURCE 200809L
#include "../acquisition_model.h"
#include "../rfid_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>
int main(int argc,char **argv){
 char board[64];memset(board,' ',64);board[0]='R';board[63]='k';
 if(argc>1&&!strcmp(argv[1],"--invalid-env")){
  setenv("LAB_ACQUISITION_REPLAY","/tmp/ece453-no-such-replay-input.invalid",1);
  AcqSnapshot rejected;acq_snapshot(board,15,&rejected);
  assert(rejected.replay_rejected&&!rejected.recording&&rejected.modeled&&rejected.completed==64);
  assert(strstr(rejected.source,"REPLAY REJECTED / modeled fixture")&&rejected.replay_error[0]);
  return 0;
 }
 unsetenv("LAB_ACQUISITION_REPLAY");
 unsigned char seen[64]={0};for(int b=0;b<16;b++)for(int c=0;c<4;c++){int s=acq_square_for_batch(b,c);assert(s>=0&&s<64&&!seen[s]++);assert(acq_batch_for_square(s)==b);}
 AcqSnapshot q;acq_snapshot(board,0,&q);assert(q.completed==0&&q.pending==64);
 acq_snapshot(board,15,&q);assert(q.completed==64&&q.occupied==2&&!q.recording&&q.modeled);assert(!memcmp(q.pieces,board,64));
 assert(q.chain[3].uid_len==7&&q.chain[3].operation==ACQ_UID_MAP);
 int commands=0;for(int t=0;t<15000;t++){
  acq_snapshot(board,t*.001,&q);AcqEvent *e=q.chain;
  if(e->operation==ACQ_SELECT_CL1||e->operation==ACQ_SELECT_CL2){assert(e->tx_len==9&&e->rx_len==3);uint16_t crc=rfid_crc_a(e->tx,7);assert(e->tx[7]==(uint8_t)crc&&e->tx[8]==(uint8_t)(crc>>8));commands++;}
 }
 assert(commands>0);
 const char *path="/tmp/ece453-acquisition-test.tsv";assert(acq_write_fixture(path,board));char error[256];assert(acq_load_replay(path,error,sizeof(error)));
 AcqSnapshot recorded;acq_snapshot(board,15,&recorded);assert(recorded.recording&&recorded.modeled&&recorded.completed==64&&!memcmp(recorded.pieces,board,64));
 acq_clear_replay();for(int t=0;t<=150;t++){
  acq_snapshot(board,t*.1,&q);assert(acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,t*.1,&recorded);assert(q.completed==recorded.completed&&q.revealed==recorded.revealed);acq_clear_replay();
 }
 // A failed reload must preserve a known source and its provenance/results.
 assert(acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,15,&recorded);
 FILE *f=fopen(path,"w");assert(f);fputs("# acquisition-v1 source=measured\n0\t1\t9\t0\t0\t0\t0\t0\t-\t-\t-\t-\t0\n",f);fclose(f);
 assert(!acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,15,&q);
 assert(q.replay_rejected&&q.recording&&q.modeled&&q.replay_error[0]);
 assert(strstr(q.source,"REPLAY REJECTED / retained modeled recording"));
 assert(q.revealed==recorded.revealed&&!memcmp(q.pieces,recorded.pieces,64));
 acq_clear_replay();assert(!acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,15,&q);
 assert(q.replay_rejected&&!q.recording&&q.modeled&&strstr(q.source,"modeled fixture"));
 assert(acq_write_fixture(path,board)&&acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,15,&q);
 assert(!q.replay_rejected&&!q.replay_error[0]);
 // A source declared measured keeps that provenance after a failed reload;
 // these bytes are a parser test vector, not a hardware fixture for the show.
 f=fopen(path,"w");assert(f);fputs("# acquisition-v1 source=measured\n0\t100\t0\t0\t0\t7\t1\t0\t-\t-\t04454345353301\tR\t0\n",f);fclose(f);
 assert(acq_load_replay(path,error,sizeof(error)));acq_snapshot(board,15,&recorded);
 assert(recorded.recording&&!recorded.modeled&&recorded.completed==1);
 assert(!acq_load_replay("/tmp/ece453-no-such-replay-input.invalid",error,sizeof(error)));acq_snapshot(board,15,&q);
 assert(q.replay_rejected&&q.recording&&!q.modeled&&strstr(q.source,"retained measured recording"));
 assert(q.revealed==recorded.revealed&&!memcmp(q.pieces,recorded.pieces,64));
 // Fresh-process regression covers the environment-variable entry point,
 // including visible snapshot status rather than merely stderr reporting.
 pid_t pid=fork();assert(pid>=0);if(!pid){execl(argv[0],argv[0],"--invalid-env",(char*)NULL);_exit(127);}
 int status;assert(waitpid(pid,&status,0)==pid&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
 remove(path);
 puts("Acquisition: mapping/protocol/replay PASS; rejected env input visible, failed reload retains source, successful reload clears error PASS");
}

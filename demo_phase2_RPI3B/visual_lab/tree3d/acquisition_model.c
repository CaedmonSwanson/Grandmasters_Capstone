/* acquisition_model.c - one sweep of the chessboard's 64 RFID squares, as a model: which chain, board
 * and antenna read each square, and the NFC-A exchanges of each read (example UIDs, modelled timing).
 *
 * The scan scene, the system tour's chain labels, the second display's scan and control views and the
 * link all ask this file which square a chain reads in each of the 16 scan batches, so every picture
 * agrees. Two orders are kept. The show's first guess: a chain reads a pair of ranks, its four boards
 * along the files. The order measured in the built chessboard on 2026-12-05
 * (chessboard_play/source/app/board_map.c): a chain reads a pair of files (A0 = a-b ... A3 = g-h), its
 * boards along the ranks (CS0 = ranks 1-2 ... CS3 = 7-8), the antennas of a board in the firmware's
 * order. The knob scan.measured_map (original 0) chooses the measured order (deck_hw.md 2.9); both
 * programs read it from their own config/quality.conf. The scan at the firmware's pace (the knob
 * scan.board_ms_per_s) is here too, so the main CRT's SCAN scene and the second display's scan view
 * run one model at one pace; both programs read that knob the same way. Pure C: no raylib. */
#include "acquisition_model.h"
#include "rfid_model.h"
#include "../quality.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Explicit scheduler model: 20 ms per four-chain slot including 5 ms field
 * guard and conservative idle budget. Neither timing nor example UIDs are
 * measured. On-air frames follow the NXP NTAG21x selection state machine.
 * ST25R100 reference: DS14139 rev5 sec5.5,5.6,5.14 (FIFO5F/DF, TX6A).
 * https://www.st.com/resource/en/datasheet/st25r100.pdf
 * https://www.nxp.com/docs/en/data-sheet/NTAG213_215_216.pdf */
#define BATCH_US 20000u
static AcqEvent replay[ACQ_MAX_EVENTS];
static int replay_count;
static uint64_t replay_duration;
static bool replay_modeled=true,environment_checked;
static char replay_source[192],replay_error[192];
static bool replay_rejected;
static bool piece_valid(char p){return p&&strchr("PNBRQKpnbrqk",p)!=NULL;}
static double clip(double x,double lo,double hi){return fmax(lo,fmin(hi,x));}

/* ---- which square a chain reads (squares: rank * 8 + file, a1 = 0) ---- */
/* The knob's reader is visual_lab/quality.c, which both programs link. Tests that link this file
 * without it (the link's, the show schedule's, the second display's test master) get the knob's
 * original value from these two weak stand-ins; wherever quality.c is linked, its own definitions win. */
__attribute__((weak)) float lab_quality(const char *name,float original){(void)name;return original;}
__attribute__((weak)) unsigned lab_quality_generation(void){return 1;}
/* scan.measured_map, read again only when the knobs change (quality.h: never in a per-square loop). */
static bool measured_map(void){
 static unsigned seen;static bool on;
 unsigned generation=lab_quality_generation();
 if(generation!=seen){seen=generation;on=lab_quality("scan.measured_map",0)>=.5f;}
 return on;
}
/* Measured: each antenna's (file, rank) offset inside its board's 2 x 2 block, in the firmware's antenna
 * order Y0..Y3 (board_map.c's antenna_offset: the boards are mounted turned 180 degrees). */
static const int antenna_file[4]={1,0,1,0},antenna_rank[4]={0,0,1,1};
int acq_square_for_batch(int batch,int chain){
 if(batch<0||batch>=16||chain<0||chain>=4)return -1;
 int board=batch/4,antenna=batch%4;
 if(measured_map())return (board*2+antenna_rank[antenna])*8+chain*2+antenna_file[antenna];
 return (chain*2+antenna/2)*8+board*2+antenna%2;   /* the first guess: a chain on two ranks */
}
int acq_batch_for_square(int square){
 if(square<0||square>=64)return -1;
 int file=square%8,rank=square/8;
 if(measured_map())return (rank/2)*4+(rank%2)*2+(1-file%2);   /* board * 4 + antenna; the chain is file / 2 */
 return (file/2)*4+(rank%2)*2+file%2;
}
/* ---- the scan at the firmware's pace (scan.board_ms_per_s; original 0: one modelled 15 s sweep) ----
 * The chessboard's firmware (chessboard_play/source/tasks/task_chain.c) runs one task per chain, all four
 * side by side; each reads its boards CS0..CS3 in turn and each board's antennas Y0..Y3 in turn, then
 * pauses SCAN_SWEEP_IDLE_MS and sweeps again. One read (drivers/rfid_board.c, rfid_board_read_antenna):
 * the field off for ANT_SWITCH_FIELD_OFF_MS, S0/S1 written to the board's expander over I2C (3 bytes at
 * 100 kHz), ANT_SWITCH_SETTLE_MS, the field on for SCAN_GUARD_TIME_MS, then WUPA (drivers/nfc_a.c): an
 * empty square gives no answer within NFC_A_WUPA_TIMEOUT_US; a tag answers ATQA, then anticollision and
 * select at two cascade levels, 4.1 ms on the air at 106 kbit/s (computed from the frames' lengths). The
 * minimum times are used: the firmware's tick rounding adds up to 1 ms to each wait. A chain with more
 * tags takes longer, so the four drift apart as they do on the board. The knob is read again only when
 * the knobs change, as scan.measured_map is. */
static const float read_step_ms[2][ACQ_STEPS]={{2,.29f,2,5,1},{2,.29f,2,5,4.1f}};   /* empty, tag */
#define SWEEP_IDLE_MS 2.0
float acq_board_ms_per_s(void){
 static unsigned seen;static float pace;
 unsigned generation=lab_quality_generation();
 if(generation!=seen){seen=generation;pace=fmaxf(0,lab_quality("scan.board_ms_per_s",0));}
 return pace;
}
double acq_board_ms(double elapsed,float ms_per_s){return elapsed<0?-1:fmin(elapsed,ACQ_SCAN_SECONDS)*ms_per_s;}
float acq_step_ms(bool tag,int step){return step>=0&&step<ACQ_STEPS?read_step_ms[tag?1:0][step]:0;}
double acq_read_ms(bool tag){double sum=0;for(int i=0;i<ACQ_STEPS;i++)sum+=read_step_ms[tag?1:0][i];return sum;}
double acq_sweep_ms(const char board[64],int chain){
 double sum=SWEEP_IDLE_MS;
 for(int batch=0;batch<16;batch++)sum+=acq_read_ms(piece_valid(board[acq_square_for_batch(batch,chain)]));
 return sum;
}
/* Where chain 'chain' is 'ms' board milliseconds after the scan starts; read -1 in the pause. */
void acq_chain_read(const char board[64],int chain,double ms,AcqRead *out){
 AcqRead r={.chain=chain,.read=-1,.square=-1,.step=-1};
 double sweep=acq_sweep_ms(board,chain);
 if(ms<0)ms=0;
 r.sweep=(int)floor(ms/sweep);double at=ms-r.sweep*sweep;r.board_ms=ms;
 for(int batch=0;batch<16;batch++){
  int square=acq_square_for_batch(batch,chain);bool tag=piece_valid(board[square]);double length=acq_read_ms(tag);
  if(at<length){
   r.read=batch;r.square=square;r.tag=tag;r.read_ms=at;
   for(int step=0;step<ACQ_STEPS;step++){
    if(at<read_step_ms[tag][step]||step==ACQ_STEPS-1){r.step=step;r.step_fraction=(float)fmin(1,at/read_step_ms[tag][step]);break;}
    at-=read_step_ms[tag][step];
   }
   break;
  }
  at-=length;
 }
 *out=r;   /* read -1: the pause between sweeps */
}
double acq_first_read_end_ms(const char board[64],int sq){
 int batch=acq_batch_for_square(sq),chain=-1;
 for(int c=0;c<4;c++)if(acq_square_for_batch(batch,c)==sq)chain=c;
 if(chain<0)return 0;
 double end=0;for(int b=0;b<=batch;b++)end+=acq_read_ms(piece_valid(board[acq_square_for_batch(b,chain)]));
 return end;
}
int acq_scan_count(double elapsed){return (int)clip(floor(elapsed/ACQ_SCAN_SECONDS*16+1e-10),0,16)*4;}
bool acq_revealed(int square,double elapsed){return square>=0&&square<64&&acq_batch_for_square(square)<acq_scan_count(elapsed)/4;}
const char *acq_operation_name(AcqOperation op){
 static const char *n[]={"MUX SELECT","FIELD GUARD","REQA","ANTICOLL CL1","SELECT CL1","ANTICOLL CL2","SELECT CL2","UID -> PIECE","READ","HALT"};
 return op>=ACQ_MUX&&op<=ACQ_HALT?n[op]:"UNKNOWN";
}
const char *acq_status_name(AcqStatus st){
 static const char *n[]={"PENDING","OK","NO TAG","COLLISION","CRC ERROR","UNMAPPED"};
 return st>=ACQ_PENDING&&st<=ACQ_UNMAPPED?n[st]:"UNKNOWN";
}
static void crc_append(uint8_t *bytes,uint8_t *length){uint16_t crc=rfid_crc_a(bytes,*length);bytes[(*length)++]=(uint8_t)crc;bytes[(*length)++]=(uint8_t)(crc>>8);}
static uint32_t exchange_us(const AcqEvent *e){
 /* SOF/EOF and odd parity cells, plus approximate minimum turnaround.
  * Timer/firmware scheduling overhead remains a declared model assumption. */
 double txcells=e->tx_bits==7?9:e->tx_len*9+3;
 double rxcells=e->rx_len?e->rx_len*9+2:0;
 return (uint32_t)ceil((txcells+rxcells)*RFID_BIT_US+(e->rx_len?91:1000));
}
static int fixture_chain(const char board[64],int batch,int chain,AcqEvent out[8]){
 int square=acq_square_for_batch(batch,chain),n=0;bool occupied=piece_valid(board[square]);
 AcqEvent e={.timestamp_us=(uint64_t)batch*BATCH_US,.duration_us=100,.chain=chain,.board=batch/4,.antenna=batch%4,.square=square,.operation=ACQ_MUX,.status=ACQ_OK,.piece=occupied?board[square]:' '};
 /* Clearly fictional enrollment IDs, stable for this checked board fixture.
  * They are not read from retail tags or synthesized from an NFC memory READ. */
 const uint8_t uid[]={0x04,0x45,0x43,0x45,0x35,0x33,(uint8_t)(square+1)};
 if(occupied){memcpy(e.uid,uid,7);e.uid_len=7;}
 out[n++]=e;e.timestamp_us+=e.duration_us;e.operation=ACQ_FIELD;e.duration_us=5000;out[n++]=e;
 e.timestamp_us+=e.duration_us;e.operation=ACQ_REQA;e.tx[0]=0x26;e.tx_len=1;e.tx_bits=7;
 if(occupied){e.rx[0]=0x44;e.rx[1]=0;e.rx_len=2;}else e.status=ACQ_TIMEOUT;
 e.duration_us=exchange_us(&e);out[n++]=e;if(!occupied)return n;
 uint8_t blocks[2][5]={{0x88,uid[0],uid[1],uid[2],0},{uid[3],uid[4],uid[5],uid[6],0}};
 for(int cascade=0;cascade<2;cascade++){
  blocks[cascade][4]=blocks[cascade][0]^blocks[cascade][1]^blocks[cascade][2]^blocks[cascade][3];
  e.timestamp_us+=e.duration_us;e.operation=cascade?ACQ_ANTICOLL_CL2:ACQ_ANTICOLL_CL1;
  e.tx[0]=cascade?0x95:0x93;e.tx[1]=0x20;e.tx_len=2;e.tx_bits=16;
  memcpy(e.rx,blocks[cascade],5);e.rx_len=5;e.duration_us=exchange_us(&e);out[n++]=e;
  e.timestamp_us+=e.duration_us;e.operation=cascade?ACQ_SELECT_CL2:ACQ_SELECT_CL1;
  e.tx[1]=0x70;memcpy(e.tx+2,blocks[cascade],5);e.tx_len=7;crc_append(e.tx,&e.tx_len);e.tx_bits=e.tx_len*8;
  e.rx[0]=cascade?0x00:0x04;e.rx_len=1;crc_append(e.rx,&e.rx_len);e.duration_us=exchange_us(&e);out[n++]=e;
 }
 e.timestamp_us+=e.duration_us;e.operation=ACQ_UID_MAP;e.tx_len=e.rx_len=e.tx_bits=0;e.duration_us=100;out[n++]=e;
 return n;
}
static int event_compare(const void *a,const void *b){const AcqEvent *x=a,*y=b;return x->timestamp_us<y->timestamp_us?-1:x->timestamp_us>y->timestamp_us?1:x->chain-y->chain;}
static void snapshot_event(AcqSnapshot *s,const AcqEvent *e){
 s->chain[e->chain]=*e;s->events_seen++;
 if(s->time_us<e->timestamp_us+e->duration_us){s->chain[e->chain].status=ACQ_PENDING;return;}
 if(e->operation==ACQ_UID_MAP||(e->operation==ACQ_REQA&&e->status==ACQ_TIMEOUT)){
  s->revealed|=UINT64_C(1)<<e->square;s->pieces[e->square]=e->operation==ACQ_UID_MAP&&e->status==ACQ_OK?e->piece:' ';
 }
}
static void environment_load(void){
 if(environment_checked)return;environment_checked=true;const char *path=getenv("LAB_ACQUISITION_REPLAY");
 if(path&&*path){char error[256];if(!acq_load_replay(path,error,sizeof(error)))fprintf(stderr,"Acquisition replay rejected: %s\n",error);}
}
/* At the firmware's pace: each chain's exchange now (the modelled exchanges of its read, the WUPA step
 * shared among them by their lengths; in the pause, the sweep's last), and the squares whose first read
 * has ended. */
static void paced_snapshot(const char board[64],double elapsed,float ms_per_s,AcqSnapshot *s){
 double ms=acq_board_ms(elapsed,ms_per_s);
 s->modeled=true;s->duration_us=(uint64_t)(ACQ_SCAN_SECONDS*ms_per_s*1000);s->time_us=ms>0?(uint64_t)(ms*1000):0;
 snprintf(s->source,sizeof(s->source),"MODELED NFC-A / the firmware's timing / example enrollment UIDs");
 for(int chain=0;chain<4;chain++){
  AcqRead r;acq_chain_read(board,chain,fmax(ms,0),&r);
  int read=r.read<0?15:r.read;
  AcqEvent events[8];int n=fixture_chain(board,read,chain,events),pick=n-1;
  if(ms<0)pick=0;
  else if(r.read>=0&&r.step<ACQ_STEP_GUARD)pick=0;                          /* field off, S0/S1, settle */
  else if(r.read>=0&&r.step==ACQ_STEP_GUARD)pick=1;                         /* the field on */
  else if(r.read>=0){                                                       /* WUPA and what follows it */
   double total=0,at=0;for(int i=2;i<n;i++)total+=events[i].duration_us;
   for(pick=2;pick<n-1;pick++){at+=events[pick].duration_us;if(r.step_fraction*total<at)break;}
  }
  s->chain[chain]=events[pick];
  if(ms<0)s->chain[chain].status=ACQ_PENDING;   /* before the scan */
  if(chain==0){s->batch=read;s->batch_fraction=r.read<0?1:fmin(1,r.read_ms/acq_read_ms(r.tag));}
 }
 if(ms>=0)for(int sq=0;sq<64;sq++)if(ms>=acq_first_read_end_ms(board,sq)){
  s->revealed|=UINT64_C(1)<<sq;s->pieces[sq]=piece_valid(board[sq])?board[sq]:' ';s->completed++;s->occupied+=piece_valid(board[sq]);
 }
 s->pending=64-s->completed;
}
void acq_snapshot(const char board[64],double elapsed,AcqSnapshot *s){
 environment_load();memset(s,0,sizeof(*s));memset(s->pieces,' ',64);
 for(int i=0;i<4;i++){s->chain[i].chain=i;s->chain[i].status=ACQ_PENDING;}
 float ms_per_s=acq_board_ms_per_s();
 if(ms_per_s>0&&replay_count==0&&!replay_rejected){paced_snapshot(board,elapsed,ms_per_s,s);return;}
 double progress=clip(elapsed/ACQ_SCAN_SECONDS,0,1);
 s->batch=(int)fmin(15,floor(progress*16));s->batch_fraction=progress>=1?1:progress*16-s->batch;
 s->recording=replay_count>0;s->modeled=s->recording?replay_modeled:true;
 s->duration_us=s->recording?replay_duration:16*BATCH_US;s->time_us=(uint64_t)(progress*s->duration_us);
 s->replay_rejected=replay_rejected;
 snprintf(s->replay_error,sizeof(s->replay_error),"%s",replay_error);
 if(replay_rejected)snprintf(s->source,sizeof(s->source),"REPLAY REJECTED / %s",s->recording?(s->modeled?"retained modeled recording":"retained measured recording"):"modeled fixture");
 else snprintf(s->source,sizeof(s->source),"%s",s->recording?replay_source:"MODELED NFC-A / example enrollment UIDs");
 if(s->recording){for(int i=0;i<replay_count;i++){if(replay[i].timestamp_us>s->time_us)break;snapshot_event(s,&replay[i]);}}
 else for(int batch=0;batch<=s->batch;batch++)for(int chain=0;chain<4;chain++){
  AcqEvent events[8];int n=fixture_chain(board,batch,chain,events);
  for(int i=0;i<n;i++)if(events[i].timestamp_us<=s->time_us)snapshot_event(s,&events[i]);
 }
 for(int i=0;i<64;i++)if(s->revealed&(UINT64_C(1)<<i)){s->completed++;if(piece_valid(s->pieces[i]))s->occupied++;}
 s->pending=64-s->completed;
}
void acq_format_event(const AcqEvent *e,char *out,size_t size){
 if(!size)return;
 if(e->tx_len)snprintf(out,size,"C%u B%u A%u  %s  %02X%s -> %s",e->chain+1,e->board+1,e->antenna+1,acq_operation_name(e->operation),e->tx[0],e->tx_bits==7?"/7b":"",acq_status_name(e->status));
 else snprintf(out,size,"C%u B%u A%u  %s",e->chain+1,e->board+1,e->antenna+1,acq_operation_name(e->operation));
}
size_t acq_spi_fifo_tx(const AcqEvent *e,uint8_t *out,size_t capacity){if(!e||!e->tx_len||capacity<(size_t)e->tx_len+1)return 0;out[0]=0x5f;memcpy(out+1,e->tx,e->tx_len);return e->tx_len+1;}
size_t acq_spi_fifo_rx(const AcqEvent *e,uint8_t *mosi,uint8_t *miso,size_t capacity){if(!e||!e->rx_len||capacity<(size_t)e->rx_len+1)return 0;memset(mosi,0,e->rx_len+1);memset(miso,0,e->rx_len+1);mosi[0]=0xdf;memcpy(miso+1,e->rx,e->rx_len);return e->rx_len+1;}
static bool number(const char *text,uint64_t max,uint64_t *out){if(!text||!*text||*text=='-')return false;char *end;errno=0;unsigned long long v=strtoull(text,&end,10);if(errno||*end||v>max)return false;*out=v;return true;}
static bool hexbytes(const char *text,uint8_t *out,uint8_t *length,int max){
 *length=0;if(!strcmp(text,"-"))return true;size_t n=strlen(text);if(n%2||n>(size_t)max*2)return false;
 for(size_t i=0;i<n;i+=2){if(!isxdigit((unsigned char)text[i])||!isxdigit((unsigned char)text[i+1]))return false;char pair[3]={text[i],text[i+1],0};out[(*length)++]=(uint8_t)strtoul(pair,NULL,16);}return true;
}
static bool reject_replay(const char *message,char *error,size_t capacity){
 replay_rejected=true;snprintf(replay_error,sizeof(replay_error),"%s",message);
 if(error&&capacity)snprintf(error,capacity,"%s",message);
 return false;
}
bool acq_load_replay(const char *path,char *error,size_t capacity){
 if(!path||!*path)return reject_replay("No acquisition replay path supplied",error,capacity);
 FILE *f=fopen(path,"r");if(!f){char detail[192];snprintf(detail,sizeof(detail),"Cannot open acquisition replay: %.140s",path);return reject_replay(detail,error,capacity);}
 AcqEvent *events=calloc(ACQ_MAX_EVENTS,sizeof(*events));if(!events){fclose(f);return reject_replay("Cannot allocate acquisition replay buffer",error,capacity);}
 char line[2048];int n=0,row=0;bool header=false,modeled=true,ok=true;uint64_t end_time=0,declared_duration=0;
 while(fgets(line,sizeof(line),f)){
  row++;line[strcspn(line,"\r\n")]=0;if(!line[0])continue;
  if(line[0]=='#'){if(!strcmp(line,"# acquisition-v1 source=measured")){header=true;modeled=false;}if(!strcmp(line,"# acquisition-v1 source=modeled")){header=true;modeled=true;}if(!strncmp(line,"# duration_us=",14)&&!number(line+14,UINT64_MAX,&declared_duration)){ok=false;break;}continue;}
  char *fields[13],*save=NULL,*p=strtok_r(line,"\t",&save);int nf=0;while(p&&nf<13){fields[nf++]=p;p=strtok_r(NULL,"\t",&save);}if(nf!=13||p||n>=ACQ_MAX_EVENTS){ok=false;break;}
  AcqEvent *e=events+n;uint64_t v[8];uint64_t maxima[]={UINT64_MAX,UINT32_MAX,3,3,3,ACQ_HALT,ACQ_UNMAPPED,256};
  for(int i=0;i<8;i++)if(!number(fields[i],maxima[i],&v[i]))ok=false;
  if(!ok)break;
  e->timestamp_us=v[0];e->duration_us=v[1];e->chain=v[2];e->board=v[3];e->antenna=v[4];e->operation=v[5];e->status=v[6];e->tx_bits=v[7];e->square=acq_square_for_batch(e->board*4+e->antenna,e->chain);
  ok=hexbytes(fields[8],e->tx,&e->tx_len,32)&&hexbytes(fields[9],e->rx,&e->rx_len,32)&&hexbytes(fields[10],e->uid,&e->uid_len,7);
  e->piece=fields[11][0]=='-'?' ':fields[11][0];uint64_t square;
  ok=ok&&strlen(fields[11])==1&&(e->piece==' '||piece_valid(e->piece))&&number(fields[12],63,&square)&&square==e->square&&e->tx_bits<=e->tx_len*8&&(e->uid_len==0||e->uid_len==7)&&e->duration_us>0&&UINT64_MAX-e->timestamp_us>=e->duration_us;
  if(!ok)break;uint64_t end=e->timestamp_us+e->duration_us;if(end>end_time)end_time=end;n++;
 }
 if(ferror(f))ok=false;fclose(f);ok=ok&&header&&n>0&&end_time>0&&(declared_duration==0||declared_duration>=end_time);
 if(ok){qsort(events,n,sizeof(*events),event_compare);memcpy(replay,events,n*sizeof(*events));replay_count=n;replay_duration=declared_duration?declared_duration:end_time;replay_modeled=modeled;snprintf(replay_source,sizeof(replay_source),"%s / %s",modeled?"MODELED REPLAY":"RECORDED FIRMWARE",path);replay_rejected=false;replay_error[0]=0;if(error&&capacity)error[0]=0;}
 else{char detail[192];snprintf(detail,sizeof(detail),"Invalid acquisition-v1 TSV at/near line %d",row);reject_replay(detail,error,capacity);}
 free(events);return ok;
}
void acq_clear_replay(void){replay_count=0;replay_duration=0;replay_rejected=false;replay_error[0]=0;replay_source[0]=0;}
static void print_hex(FILE *f,const uint8_t *p,int n){if(!n)fputc('-',f);for(int i=0;i<n;i++)fprintf(f,"%02X",p[i]);}
bool acq_write_fixture(const char *path,const char board[64]){
 FILE *f=fopen(path,"w");if(!f)return false;
 fprintf(f,"# acquisition-v1 source=modeled\n# duration_us=%u\n# timestamp_us duration_us chain board antenna operation status tx_bits tx_hex rx_hex uid_hex piece square (TAB separated)\n",16*BATCH_US);
 AcqEvent events[512];int count=0;for(int batch=0;batch<16;batch++)for(int c=0;c<4;c++)count+=fixture_chain(board,batch,c,events+count);qsort(events,count,sizeof(*events),event_compare);
 for(int i=0;i<count;i++){AcqEvent *e=events+i;fprintf(f,"%llu\t%u\t%u\t%u\t%u\t%d\t%d\t%u\t",(unsigned long long)e->timestamp_us,e->duration_us,e->chain,e->board,e->antenna,e->operation,e->status,e->tx_bits);print_hex(f,e->tx,e->tx_len);fputc('\t',f);print_hex(f,e->rx,e->rx_len);fputc('\t',f);print_hex(f,e->uid,e->uid_len);fprintf(f,"\t%c\t%u\n",piece_valid(e->piece)?e->piece:'-',e->square);}
 bool ok=!ferror(f);return fclose(f)==0&&ok;
}

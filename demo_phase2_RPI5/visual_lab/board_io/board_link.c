/* The primary's side of the sensor control board link. See board_link.h and PROTOCOL.txt. */
#if !defined(_GNU_SOURCE) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE /* glob, CRTSCTS on Linux under -std=c11 */
#endif
#include "board_link.h"
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#define LIVE_SECONDS 2.0     /* LIVE while a valid line arrived this recently (heartbeat: 500 ms) */
#define ASK_SECONDS 2.0      /* "?" this often while the board is not LIVE */
#define RETRY_SECONDS 1.0    /* look for / reopen the port this often while there is none */
#define QUIET_SECONDS 0.5    /* after opening, input is dropped this long: the KitProg3 keeps ~400 bytes of
                              * old output while no program has the port open and replays them, the last
                              * line cut, on the next open (seen 2026-11-17); a stale HELLO among them would
                              * make the link send an old number back with "V" */
#define READ_BYTES 512       /* one read() */
/* The port's path as opened (and stat'ed for unplugging). Not the snapshot's 48-byte port[]: the
 * KitProg3's by-id link is 84 characters ("/dev/serial/by-id/usb-Cypress_Semiconductor_KitProg3_
 * CMSIS-DAP_<serial>-if02"); cut to 47 it named no file and the port never opened (integration
 * fix, 2026-11-17). The snapshot shows the device the path leads to (/dev/ttyACM0). */
#define PORT_PATH_BYTES 512
#define READS_PER_POLL 16    /* at most 8 KB a frame: the UART brings ~11.5 KB/s */
#define LINE_BYTES 160       /* longer lines (the protocol's are <= 64) are garbage */
#define RING 256             /* events kept here; the newest LAB_BOARD_EVENTS go into the snapshot */
#define CB_RING 64           /* chessboard messages (@CB) waiting for visual_lab/play/chessboard.c */
#define TONE_ANSWER_SECONDS 1.5 /* "TONE OFF" after a HELLO unanswered this long: a firmware without the speaker */

static struct {
    bool started;
    int fd;                  /* -1: no port open */
    char path[PORT_PATH_BYTES];
    double next_try,next_ask,next_p_try,next_check,quiet_until;
    char line[LINE_BYTES];size_t length;bool overflow;
    LabBoardEvent ring[RING];uint32_t seq;           /* ring[(seq-1)%RING] is the newest */
    LabBoardIO io;
    int paused;                                      /* -1 unknown, else the show's state */
    int sent_paused;                                 /* the last "P" sent: -1 none since the port opened */
    bool want_p;                                     /* a HELLO arrived: send "P" again */
    bool hello_seen;                                 /* since the port opened: "P" also goes out on a change */
    bool digits_seen,want_v;                         /* an @DIG since the port opened; HELLO without one: ask with "V" */
    unsigned presses[3];                             /* button presses not yet taken (LAB_BOARD_BTN_*) */
    bool chessboard_up;                              /* protocol 2: the last @CBLINK */
    struct { uint8_t type,len,payload[72]; } cb[CB_RING];unsigned cb_read,cb_write; /* @CB messages not yet taken */
    /* the speaker (speaker.c, protocol 2 TONE): "TONE OFF" after each HELLO while it is wanted */
    bool tone_wanted,want_tone_probe,tone_probe_sent,tone_seen;double tone_probe_at;unsigned tone_answers;
} L={.fd=-1,.paused=-1,.sent_paused=-1};
/* The speaker's helper thread writes TONE lines through this link (board_link_send_any_thread):
 * the port's opening and closing and every write hold this lock, so a line never goes to a closed
 * or reused descriptor and never interleaves with another. tone_state is under it too. */
static pthread_mutex_t wlock=PTHREAD_MUTEX_INITIALIZER;
static int tone_state;      /* board_link_tone_state() */
static unsigned tone_answers_shared;
static bool write_locked(const char *buffer,size_t n){
    pthread_mutex_lock(&wlock);
    bool ok=L.fd>=0&&write(L.fd,buffer,n)==(ssize_t)n;
    pthread_mutex_unlock(&wlock);
    return ok;
}
static void set_fd(int fd){pthread_mutex_lock(&wlock);if(L.fd>=0&&L.fd!=fd)close(L.fd);L.fd=fd;pthread_mutex_unlock(&wlock);}

/* ---- parsing ------------------------------------------------------------------------- */
static bool dec_u32(const char *s,uint32_t *out){
    if(!*s)return false;
    unsigned long long v=0;int n=0;
    for(;*s;s++,n++){if(*s<'0'||*s>'9'||n>=10)return false;v=v*10+(unsigned)(*s-'0');}
    if(v>0xFFFFFFFFull)return false;
    *out=(uint32_t)v;return true;
}
static bool dec_range(const char *s,long lo,long hi,long *out){
    uint32_t v;if(!dec_u32(s,&v)||(long)v<lo||(long)v>hi)return false;
    *out=(long)v;return true;
}
static int hex_digit(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:c>='a'&&c<='f'?c-'a'+10:-1;}
/* A mask or address: one or two hex digits. */
static bool hex_byte(const char *s,uint8_t *out){
    size_t n=strlen(s);if(n<1||n>2)return false;
    int v=0;for(size_t i=0;i<n;i++){int d=hex_digit(s[i]);if(d<0)return false;v=v*16+d;}
    *out=(uint8_t)v;return true;
}
/* A byte written on the bus: exactly two hex digits ("A" alone is the acknowledge flag). */
static bool hex_pair(const char *s,uint8_t *out){return strlen(s)==2&&hex_byte(s,out);}
#define MAX_TOKENS 16
static int split(char *s,char **token){
    int n=0;
    while(*s){
        while(*s==' '||*s=='\t')*s++=0;
        if(!*s)break;
        if(n==MAX_TOKENS)return -1; /* more fields than any line has */
        token[n++]=s;
        while(*s&&*s!=' '&&*s!='\t')s++;
    }
    return n;
}
static bool printable(const char *s){for(;*s;s++)if(((unsigned char)*s<32&&*s!='\t')||(unsigned char)*s>126)return false;return true;}
bool board_link_parse(const char *line,LabBoardEvent *out){
    memset(out,0,sizeof(*out));
    if(!line||line[0]!='@'||strlen(line)>=LINE_BYTES||!printable(line))return false;
    char copy[LINE_BYTES];snprintf(copy,sizeof(copy),"%s",line);
    char *t[MAX_TOKENS];int n=split(copy,t);if(n<2)return false;
    snprintf(out->raw,sizeof(out->raw),"%s",line);
    const char *k=t[0];long v=0;uint8_t b=0;
    if(!strcmp(k,"@HELLO")){
        if(n!=5||strlen(t[1])>=sizeof(((LabBoardIO*)0)->firmware)||!dec_range(t[2],0,999,&v)||!hex_byte(t[3],&b)||!dec_range(t[4],0,9999,&v))return false;
        out->kind=LAB_BEV_HELLO;out->a=b;out->value=(int32_t)v;return true;
    }
    if(n<3||!dec_u32(t[1],&out->board_us))return false; /* every other line carries T */
    if(!strcmp(k,"@HB")){
        uint8_t leds,buttons;long ab;uint32_t writes,errors;
        if(n!=8||!dec_range(t[2],0,9999,&v)||!hex_byte(t[3],&leds)||!hex_byte(t[4],&buttons)||!dec_range(t[5],0,3,&ab)||!dec_u32(t[6],&writes)||!dec_u32(t[7],&errors))return false;
        out->kind=LAB_BEV_HEARTBEAT;out->value=(int32_t)v;out->a=leds;out->b=buttons;out->c=(uint8_t)ab;return true;
    }
    if(!strcmp(k,"@ENC")){
        if(n!=3||!dec_range(t[2],0,3,&v))return false;
        out->kind=LAB_BEV_ENC;out->a=(uint8_t)v;return true;
    }
    if(!strcmp(k,"@DET")){
        if(n!=4||!dec_range(t[3],0,9999,&v))return false;
        if(!strcmp(t[2],"+1")||!strcmp(t[2],"1"))out->a=1;else if(!strcmp(t[2],"-1"))out->a=2;else return false;
        out->kind=LAB_BEV_DETENT;out->value=(int32_t)v;return true;
    }
    if(!strcmp(k,"@BTN")){
        if(n!=4)return false;
        if(!strcmp(t[2],"DIAL"))out->a=LAB_BOARD_BTN_DIAL;else if(!strcmp(t[2],"S400"))out->a=LAB_BOARD_BTN_S400;else if(!strcmp(t[2],"S900"))out->a=LAB_BOARD_BTN_S900;else return false;
        if(!strcmp(t[3],"1"))out->b=1;else if(!strcmp(t[3],"0"))out->b=0;else return false;
        out->kind=LAB_BEV_BUTTON;return true;
    }
    if(!strcmp(k,"@I2C")){
        /* @I2C T addr W byte [byte...] A|N us */
        if(n<7||!hex_byte(t[2],&b)||b>127||strcmp(t[3],"W"))return false;
        int count=0,i=4;uint8_t byte;
        for(;i<n&&hex_pair(t[i],&byte);i++){if(count<6)out->data[count]=byte;count++;} /* a 7th byte on is counted, not kept */
        if(count<1||i!=n-2)return false;
        if(!strcmp(t[i],"A"))out->c=1;else if(!strcmp(t[i],"N"))out->c=0;else return false;
        if(!dec_range(t[i+1],0,65535,&v))return false;
        out->kind=LAB_BEV_I2C;out->a=b;out->b=(uint8_t)count;out->duration_us=(uint16_t)v;return true;
    }
    if(!strcmp(k,"@LED")){
        if(n!=3||!hex_byte(t[2],&b))return false;
        out->kind=LAB_BEV_LEDS;out->a=b;return true;
    }
    if(!strcmp(k,"@DIG")){
        if(n!=7||!dec_range(t[2],0,9999,&v))return false;
        for(int i=0;i<4;i++)if(!hex_byte(t[3+i],&out->data[i]))return false;
        out->kind=LAB_BEV_DIGITS;out->value=(int32_t)v;return true;
    }
    if(!strcmp(k,"@ERR")){
        out->kind=LAB_BEV_ERROR;return true; /* the words are in raw */
    }
    return false;
}
bool board_link_parse_hello_name(const char *line,char *out,size_t size){
    LabBoardEvent e;if(!board_link_parse(line,&e)||e.kind!=LAB_BEV_HELLO)return false;
    char copy[LINE_BYTES];snprintf(copy,sizeof(copy),"%s",line);
    char *t[MAX_TOKENS];if(split(copy,t)!=5)return false;
    snprintf(out,size,"%s %s",t[1],t[2]);return true;
}

/* ---- state ---------------------------------------------------------------------------- */
static void start(void){
    if(L.started)return;
    L.started=true;L.fd=-1;L.paused=-1;L.sent_paused=-1;L.io.value=-1;
}
static void publish(void){
    uint32_t count=L.seq<LAB_BOARD_EVENTS?L.seq:LAB_BOARD_EVENTS;
    for(uint32_t i=0;i<count;i++){uint32_t s=L.seq-count+1+i;L.io.events[i]=L.ring[(s-1)%RING];}
    L.io.count=count;
}
static void push(LabBoardEvent *e,double now){
    e->seq=++L.seq;e->host_seconds=now;L.ring[(e->seq-1)%RING]=*e;
}
static void apply(const LabBoardEvent *e,const char *line){
    LabBoardIO *io=&L.io;
    switch(e->kind){
    case LAB_BEV_HELLO:
        io->expanders=e->a;io->value=e->value;
        board_link_parse_hello_name(line,io->firmware,sizeof(io->firmware));
        L.want_p=L.hello_seen=true;L.want_v=!L.digits_seen;
        L.tone_seen=L.tone_probe_sent=false;L.want_tone_probe=L.tone_wanted;break;
    case LAB_BEV_HEARTBEAT:{
        io->value=e->value;io->leds=e->a;io->buttons=e->b;io->enc_ab=e->c;
        /* the counters are the heartbeat's last two fields */
        char copy[LINE_BYTES];snprintf(copy,sizeof(copy),"%s",line);char *t[MAX_TOKENS];
        if(split(copy,t)==8){dec_u32(t[6],&io->i2c_writes);dec_u32(t[7],&io->i2c_errors);}
        break;}
    case LAB_BEV_ENC:io->enc_ab=e->a;break;
    case LAB_BEV_DETENT:io->value=e->value;break;
    case LAB_BEV_BUTTON:
        if(e->b)io->buttons|=(uint8_t)(1u<<e->a);else io->buttons&=(uint8_t)~(1u<<e->a);
        if(e->b&&e->a<3)L.presses[e->a]++;
        break;
    case LAB_BEV_LEDS:io->leds=e->a;break;
    case LAB_BEV_DIGITS:io->value=e->value;memcpy(io->segments,e->data,4);L.digits_seen=true;break;
    default:break;
    }
}
/* Protocol 2: "@CBLINK <0|1>" and "@CB <type> <payload>" (hex; "-" for none) from the chessboard.
 * False if the line is not one of them (or is malformed): it is then parsed as any other line. */
static bool chessboard_line(const char *s){
    if(!strcmp(s,"@CBLINK 1")||!strcmp(s,"@CBLINK 0")){L.chessboard_up=s[8]=='1';return true;}
    if(strncmp(s,"@CB ",4)||strlen(s)<7||s[6]!=' ')return false;
    int hi=hex_digit(s[4]),lo=hex_digit(s[5]);if(hi<0||lo<0)return false;
    const char *p=s+7;size_t n=strlen(p);
    if(!strcmp(p,"-"))n=0;else if(n%2||n/2>72)return false;
    uint8_t payload[72];
    for(size_t i=0;i<n/2;i++){int a=hex_digit(p[2*i]),b=hex_digit(p[2*i+1]);if(a<0||b<0)return false;payload[i]=(uint8_t)(a*16+b);}
    if(L.cb_write-L.cb_read>=CB_RING)L.cb_read++; /* nobody takes them: the oldest goes */
    unsigned slot=L.cb_write++%CB_RING;
    L.cb[slot].type=(uint8_t)(hi*16+lo);L.cb[slot].len=(uint8_t)(n/2);memcpy(L.cb[slot].payload,payload,n/2);
    return true;
}
static void line_done(double now){
    L.line[L.length]=0;
    const char *s=L.line;
    if(L.overflow){L.io.bad_lines++;}
    else if(!strncmp(s,"@CB",3)&&chessboard_line(s)){L.io.lines++;L.io.last_seconds=now;}
    else if(!strncmp(s,"@TONE ",6)){L.tone_seen=true;L.tone_answers++;L.io.lines++;L.io.last_seconds=now;} /* the speaker's answer */
    else if(*s){
        LabBoardEvent e;
        if(board_link_parse(s,&e)){apply(&e,s);push(&e,now);L.io.lines++;L.io.last_seconds=now;}
        else L.io.bad_lines++;
    }
    L.length=0;L.overflow=false;
}
void board_link_feed(const char *bytes,size_t n,double now){
    start();
    if(L.fd>=0&&now<L.quiet_until){ /* the replay of old output right after opening: dropped, counted */
        for(size_t i=0;i<n;i++)if(bytes[i]=='\n')L.io.bad_lines++;
        L.length=0;L.overflow=false;publish();return;
    }
    for(size_t i=0;i<n;i++){
        char c=bytes[i];
        if(c=='\n'){line_done(now);continue;}
        if(c=='\r')continue; /* "\r\n" endings; a stray "\r" inside a line is dropped as well */
        if(L.length+1>=sizeof(L.line)){L.overflow=true;continue;}
        L.line[L.length++]=c;
    }
    publish();
}

/* ---- the port ------------------------------------------------------------------------- */
static bool find_port(char *out,size_t size){
    const char *forced=getenv("LAB_BOARD_PORT");
    if(forced){
        if(!*forced||!strcmp(forced,"none")||!strcmp(forced,"off"))return false;
        if(strlen(forced)>=size){ /* never open a cut path */
            static bool told;if(!told){printf("Board link: LAB_BOARD_PORT is longer than %zu characters; not used\n",size-1);fflush(stdout);told=true;}
            return false;
        }
        snprintf(out,size,"%s",forced);return true;
    }
#ifdef __linux__
    glob_t g;bool found=false;
    if(glob("/dev/serial/by-id/*KitProg3*if02",0,NULL,&g)==0&&g.gl_pathc>0&&strlen(g.gl_pathv[0])<size){snprintf(out,size,"%s",g.gl_pathv[0]);found=true;}
    globfree(&g);return found;
#else
    (void)out;(void)size;return false;
#endif
}
static bool configure(int fd){
    struct termios t;if(tcgetattr(fd,&t))return false;
    t.c_iflag&=~(tcflag_t)(IGNBRK|BRKINT|PARMRK|ISTRIP|INLCR|IGNCR|ICRNL|IXON|IXOFF|IXANY);
    t.c_oflag&=~(tcflag_t)OPOST;
    t.c_lflag&=~(tcflag_t)(ECHO|ECHONL|ICANON|ISIG|IEXTEN);
    t.c_cflag&=~(tcflag_t)(CSIZE|PARENB|CSTOPB);
#ifdef CRTSCTS
    t.c_cflag&=~(tcflag_t)CRTSCTS;
#endif
    t.c_cflag|=CS8|CLOCAL|CREAD;
    /* MIN 1 with O_NONBLOCK: no data reads as EAGAIN, a hang-up as 0 (with MIN 0 both read 0) */
    t.c_cc[VMIN]=1;t.c_cc[VTIME]=0;
    cfsetispeed(&t,B115200);cfsetospeed(&t,B115200);
    return tcsetattr(fd,TCSANOW,&t)==0;
}
static void drop_port(double now,const char *why){
    if(L.fd>=0){set_fd(-1);printf("Board link: %s closed (%s)\n",L.path,why);fflush(stdout);}
    L.tone_seen=L.tone_probe_sent=L.want_tone_probe=false;L.io.port[0]=0;L.next_try=now+RETRY_SECONDS;L.length=0;L.overflow=false;L.sent_paused=-1;L.hello_seen=L.want_p=L.digits_seen=L.want_v=false;
    L.chessboard_up=false;L.cb_read=L.cb_write;
}
static bool send_text(const char *text,double now){
    if(L.fd<0)return false;
    char buffer[200];int n=snprintf(buffer,sizeof(buffer),"%s\n",text);if(n>=(int)sizeof(buffer))return false;
    if(!write_locked(buffer,(size_t)n))return false; /* a full output queue: dropped (the next change or HELLO sends again) */
    LabBoardEvent e;memset(&e,0,sizeof(e));e.kind=LAB_BEV_SENT;snprintf(e.raw,sizeof(e.raw),"%s",text);
    push(&e,now);return true;
}
static void send_paused(double now){
    if(L.paused<0||L.fd<0)return;
    if(send_text(L.paused?"P 0":"P 1",now))L.sent_paused=L.paused;
}
static void open_port(double now){
    char path[sizeof(L.path)];
    L.next_try=now+RETRY_SECONDS;
    if(!find_port(path,sizeof(path)))return;
    int fd=open(path,O_RDWR|O_NOCTTY|O_NONBLOCK);
    if(fd<0)return; /* not there (yet): tried again in a second */
    if(!configure(fd)){close(fd);return;}
    fcntl(fd,F_SETFD,FD_CLOEXEC);
    tcflush(fd,TCIFLUSH);
    set_fd(fd);snprintf(L.path,sizeof(L.path),"%s",path);
    { /* the screens' name for it: the device the path leads to (the by-id link: /dev/ttyACM0), or its tail */
        char *real=realpath(path,NULL);const char *shown=real?real:path;size_t n=strlen(shown),room=sizeof(L.io.port)-1;
        snprintf(L.io.port,sizeof(L.io.port),"%s",n>room?shown+(n-room):shown);free(real);
    }
    L.length=0;L.overflow=false;L.sent_paused=-1;L.hello_seen=L.want_p=L.digits_seen=L.want_v=false;
    L.tone_seen=L.tone_probe_sent=L.want_tone_probe=false;
    L.quiet_until=L.next_ask=now+QUIET_SECONDS; /* "?" once the replay of old output is past */
    L.next_check=now+RETRY_SECONDS;
    printf("Board link: %s open (115200 8N1)\n",path);fflush(stdout);
}
void board_link_poll(double now){
    start();
    if(L.fd<0&&now>=L.next_try)open_port(now);
    /* An unplugged USB device takes its node (and the by-id link) with it: checked once a second,
     * besides read()'s own hang-up (0) or error. */
    if(L.fd>=0&&now>=L.next_check){struct stat st;L.next_check=now+RETRY_SECONDS;if(stat(L.path,&st))drop_port(now,"gone");}
    if(L.fd>=0){
        char buffer[READ_BYTES];
        for(int i=0;i<READS_PER_POLL;i++){
            ssize_t got=read(L.fd,buffer,sizeof(buffer));
            if(got>0){board_link_feed(buffer,(size_t)got,now);if(got<(ssize_t)sizeof(buffer))break;continue;}
            if(got<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))break;
            drop_port(now,got==0?"hang-up":strerror(errno)); /* unplugged (EIO, ENXIO) or the other end closed */
            break;
        }
    }
    bool live=L.io.last_seconds>0&&now-L.io.last_seconds<=LIVE_SECONDS;
    L.io.status=L.fd<0?LAB_BOARD_ABSENT:live?LAB_BOARD_LIVE:LAB_BOARD_PORT;
    /* "?" until a HELLO has parsed on this opening (an answer can be lost: without HELLO no "P" or "V"
     * would ever go out), and again whenever the board falls silent */
    if(L.fd>=0&&(!live||!L.hello_seen)&&now>=L.next_ask){send_text("?",now);L.next_ask=now+ASK_SECONDS;}
    if(L.fd>=0&&L.want_p){L.want_p=false;send_paused(now);}
    /* HELLO tells the number shown but not the segments: when no @DIG has come since the port opened
     * (the board was running before the Pi listened), "V <that number>" makes the board show the same
     * number again and report its @DIG. Nothing changes on the board. */
    if(L.fd>=0&&L.want_v){L.want_v=false;if(L.io.value>=0&&!L.digits_seen){char text[16];snprintf(text,sizeof(text),"V %d",(int)L.io.value);send_text(text,now);}}
    /* The speaker's question after each HELLO: "TONE OFF" (silence) is answered @TONE by a firmware
     * with the speaker and ignored by an older one. Not logged as an event, as the play mode's lines. */
    if(L.fd>=0&&L.want_tone_probe&&write_locked("TONE OFF\n",9)){L.want_tone_probe=false;L.tone_probe_sent=true;L.tone_probe_at=now;}
    int state=0;
    if(L.fd>=0&&live&&L.hello_seen){
        if(L.tone_seen)state=1;
        else if(L.tone_probe_sent&&now-L.tone_probe_at>TONE_ANSWER_SECONDS)state=-1;
    }
    pthread_mutex_lock(&wlock);tone_state=state;tone_answers_shared=L.tone_answers;pthread_mutex_unlock(&wlock);
    publish();
}
void board_link_set_paused(bool paused,double now){
    start();
    L.paused=paused?1:0;
    /* After the port opens the first "P" follows the board's HELLO (the answer to "?"); from then on
     * every change goes out. A refused write (full queue) is tried again a quarter second later. */
    if(L.fd>=0&&L.hello_seen&&L.sent_paused!=L.paused&&now>=L.next_p_try){L.next_p_try=now+.25;send_paused(now);publish();}
}
bool board_link_send_value(int value,double now){
    start();
    if(value<0||value>9999||L.fd<0)return false;
    char text[16];snprintf(text,sizeof(text),"V %d",value);
    bool ok=send_text(text,now);publish();return ok;
}
bool board_link_take_press(int button){
    if(button<0||button>2||!L.presses[button])return false;
    L.presses[button]--;return true;
}
bool board_link_take_dial_press(void){return board_link_take_press(LAB_BOARD_BTN_DIAL);}
bool board_link_send(const char *line,double now){
    start();(void)now;
    if(L.fd<0)return false;
    char buffer[200];int n=snprintf(buffer,sizeof(buffer),"%s\n",line);
    return n<(int)sizeof(buffer)&&write_locked(buffer,(size_t)n);
}
bool board_link_send_any_thread(const char *line){
    char buffer[200];int n=snprintf(buffer,sizeof(buffer),"%s\n",line);
    return n>0&&n<(int)sizeof(buffer)&&write_locked(buffer,(size_t)n);
}
void board_link_want_tone(bool wanted){start();L.tone_wanted=wanted;if(wanted&&L.hello_seen&&!L.tone_seen)L.want_tone_probe=true;}
int board_link_tone_state(void){pthread_mutex_lock(&wlock);int s=tone_state;pthread_mutex_unlock(&wlock);return s;}
unsigned board_link_tone_answers(void){pthread_mutex_lock(&wlock);unsigned n=tone_answers_shared;pthread_mutex_unlock(&wlock);return n;}
bool board_link_chessboard_up(void){return L.chessboard_up;}
bool board_link_take_chessboard(uint8_t *type,uint8_t payload[72],uint8_t *len){
    if(L.cb_read==L.cb_write)return false;
    unsigned slot=L.cb_read++%CB_RING;
    *type=L.cb[slot].type;*len=L.cb[slot].len;memcpy(payload,L.cb[slot].payload,L.cb[slot].len);
    return true;
}
const LabBoardIO *board_link_state(void){start();return &L.io;}
void board_link_close(void){
    if(L.fd>=0)set_fd(-1);
}
void board_link_reset(void){
    board_link_close();
    pthread_mutex_lock(&wlock);
    memset(&L,0,sizeof(L));L.fd=-1;L.paused=-1;L.sent_paused=-1;L.started=true;L.io.value=-1;tone_state=0;tone_answers_shared=0;
    pthread_mutex_unlock(&wlock);
}

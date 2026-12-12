/* The control board link (visual_lab/board_io/board_link.c): every line kind of PROTOCOL.txt,
 * the board clock's wrap, truncated and garbage lines, CRLF, lines split across reads, the
 * state and the event ring, and the port itself against a pseudo-terminal: "?" until the board
 * answers, "P" after HELLO and on changes, the 2 s LIVE rule, unplugging. make check_board. */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/board_io/board_link.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures,checks;
#define CHECK(cond,...) do{checks++;if(!(cond)){failures++;printf("FAIL %s:%d: ",__FILE__,__LINE__);printf(__VA_ARGS__);printf("\n");}}while(0)

static LabBoardEvent parse_ok(const char *line,int kind){
    LabBoardEvent e;bool ok=board_link_parse(line,&e);
    CHECK(ok&&e.kind==kind,"parses as kind %d: \"%s\" (ok %d kind %d)",kind,line,ok,e.kind);
    CHECK(!strncmp(e.raw,line,LAB_BOARD_RAW-1),"raw keeps the line: \"%s\"",line);
    return e;
}
static void parse_bad(const char *line){
    LabBoardEvent e;CHECK(!board_link_parse(line,&e),"rejected: \"%s\"",line);
}
static void parser(void){
    LabBoardEvent e=parse_ok("@HELLO ece453-ctl 1 F1 1234",LAB_BEV_HELLO);
    CHECK(e.a==0xF1&&e.value==1234,"HELLO found F1 value 1234");
    char name[24];CHECK(board_link_parse_hello_name("@HELLO ece453-ctl 1 F1 1234",name,sizeof(name))&&!strcmp(name,"ece453-ctl 1"),"HELLO name");
    e=parse_ok("@HB 500000 42 05 02 3 77 1",LAB_BEV_HEARTBEAT);
    CHECK(e.board_us==500000&&e.value==42&&e.a==5&&e.b==2&&e.c==3,"HB fields");
    e=parse_ok("@ENC 1000 2",LAB_BEV_ENC);CHECK(e.board_us==1000&&e.a==2,"ENC fields");
    e=parse_ok("@DET 2000 +1 43",LAB_BEV_DETENT);CHECK(e.a==1&&e.value==43,"DET clockwise");
    e=parse_ok("@DET 2001 -1 9999",LAB_BEV_DETENT);CHECK(e.a==2&&e.value==9999,"DET counter-clockwise");
    e=parse_ok("@BTN 3000 DIAL 1",LAB_BEV_BUTTON);CHECK(e.a==LAB_BOARD_BTN_DIAL&&e.b==1,"BTN DIAL press");
    e=parse_ok("@BTN 3001 S400 0",LAB_BEV_BUTTON);CHECK(e.a==LAB_BOARD_BTN_S400&&e.b==0,"BTN S400 release");
    e=parse_ok("@BTN 3002 S900 1",LAB_BEV_BUTTON);CHECK(e.a==LAB_BOARD_BTN_S900&&e.b==1,"BTN S900 press");
    e=parse_ok("@I2C 4000 24 W 01 F9 A 230",LAB_BEV_I2C);
    CHECK(e.a==0x24&&e.b==2&&e.data[0]==1&&e.data[1]==0xF9&&e.c==1&&e.duration_us==230,"I2C write to 0x24");
    e=parse_ok("@I2C 4001 20 W 03 N 95",LAB_BEV_I2C);CHECK(e.a==0x20&&e.b==1&&e.data[0]==3&&e.c==0&&e.duration_us==95,"I2C not acknowledged");
    e=parse_ok("@I2C 4002 26 W 01 0A A 23",LAB_BEV_I2C);CHECK(e.b==2&&e.data[1]==0x0A&&e.c==1&&e.duration_us==23,"I2C byte 0A then the flag A");
    e=parse_ok("@I2C 4003 27 W 01 02 03 04 05 06 07 A 900",LAB_BEV_I2C);
    CHECK(e.b==7&&e.data[5]==6,"I2C: seven bytes counted, six kept");
    e=parse_ok("@LED 5000 07",LAB_BEV_LEDS);CHECK(e.a==7,"LED");
    e=parse_ok("@DIG 6000 1234 06 5B 4F 66",LAB_BEV_DIGITS);
    CHECK(e.value==1234&&e.data[0]==0x06&&e.data[1]==0x5B&&e.data[2]==0x4F&&e.data[3]==0x66,"DIG");
    e=parse_ok("@ERR 7000 expander 0x25 did not acknowledge",LAB_BEV_ERROR);CHECK(e.board_us==7000,"ERR");
    /* the board clock: 32 bits, wraps after 71.6 minutes */
    e=parse_ok("@ENC 4294967295 1",LAB_BEV_ENC);CHECK(e.board_us==4294967295u,"T at the top of the clock");
    LabBoardEvent f=parse_ok("@ENC 3 3",LAB_BEV_ENC);
    CHECK(board_link_us_between(f.board_us,e.board_us)==4,"4 us across the wrap");
    CHECK(board_link_us_between(1000,400)==600,"600 us without a wrap");
    parse_bad("@ENC 4294967296 1");
    parse_bad("@ENC 99999999999 1");
    /* garbage, truncated lines and out-of-range fields */
    const char *bad[]={"","@","hello","HB 1 2 3","@hb 1 0 00 00 0 0 0","@NOPE 1 2","@HELLO ece453-ctl 1 F1","@HELLO ece453-ctl 1 F1 12345",
        "@HB 1 42 05 02 3 77","@HB 1 42 05 02 4 77 1","@HB 1 42 105 02 3 77 1","@HB -1 42 05 02 3 77 1","@ENC 10","@ENC 10 4","@ENC 10 2 7",
        "@ENC x 1","@DET 1 +2 5","@DET 1 +1","@DET 1 +1 10000","@BTN 1 S500 1","@BTN 1 DIAL 2","@BTN 1 DIAL","@I2C 1 24 W A 3",
        "@I2C 1 24 R 01 A 3","@I2C 1 24 W 01 F9 230","@I2C 1 24 W 01 F9 A","@I2C 1 24 W 1 F9 A 3","@I2C 1 80 W 01 A 3","@I2C 1 24 W 01 X 3",
        "@I2C 1 24 W 01 A 70000","@LED 1","@LED 1 100","@DIG 1 12 06 5B 4F","@DIG 1 12 06 5B 4F 66 77","@DIG 1 12 06 5B 4F G6","@ERR",
        "@ENC 10 1\x01","@ENC\t10\t1x"};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)parse_bad(bad[i]);
    e=parse_ok("@ENC  10\t1",LAB_BEV_ENC);CHECK(e.a==1,"extra spaces and tabs between fields are tolerated");
}

/* Feeding: the same events however the stream is cut into reads. */
static const char stream[]=
    "boot banner from another firmware\r\n"
    "\r\n"
    "@HELLO ece453-ctl 1 F1 0\r\n"
    "@I2C 100 20 W 01 00 A 230\n"
    "@I2C 120 20 W 03 1F A 231\n"
    "@ENC 1000 2\r\n@ENC 1500 0\r\n@ENC 2000 1\r\n@ENC 2500 3\r\n"
    "@DET 2500 +1 1\n"
    "@I2C 2700 27 W 01 F9 A 230\n"
    "@DIG 2900 1 00 00 00 06\n"
    "@BTN 4294967000 S400 1\n"
    "@I2C 4294967200 20 W 01 80 A 230\n"
    "@LED 4294967290 01\n"
    "@BTN 200 S400 0\n"
    "@BTN 300 DIAL 1\n"
    "@BTN 400 DIAL 0\n"
    "@HB 500 1 00 00 3 6 0\n";
static void feed_all(size_t piece,double now){
    board_link_reset();
    size_t n=strlen(stream);
    for(size_t at=0;at<n;at+=piece)board_link_feed(stream+at,at+piece<n?piece:n-at,now);
}
static void feeding(void){
    feed_all(sizeof(stream),10);
    const LabBoardIO *io=board_link_state();
    LabBoardIO whole=*io;
    CHECK(io->lines==17&&io->bad_lines==1,"17 lines, 1 bad (the banner; the empty line is not counted): %u %u",io->lines,io->bad_lines);
    CHECK(io->count==17&&io->events[0].seq==1&&io->events[16].seq==17,"ring holds all 17, oldest first (count %u)",io->count);
    CHECK(io->events[0].kind==LAB_BEV_HELLO&&io->events[16].kind==LAB_BEV_HEARTBEAT,"order kept");
    CHECK(io->value==1&&io->expanders==0xF1&&!strcmp(io->firmware,"ece453-ctl 1"),"HELLO state (value %d, firmware %s)",io->value,io->firmware);
    CHECK(io->segments[3]==6&&io->segments[0]==0,"segments from DIG");
    CHECK(io->leds==0&&io->buttons==0&&io->enc_ab==3&&io->i2c_writes==6&&io->i2c_errors==0,"state from the heartbeat (leds %u buttons %u)",io->leds,io->buttons);
    CHECK(io->events[12].kind==LAB_BEV_LEDS&&io->events[12].a==1,"LED event kept");
    CHECK(io->last_seconds==10,"last line at 10 s");
    CHECK(board_link_take_dial_press()&&!board_link_take_dial_press(),"one DIAL press, taken once");
    CHECK(board_link_us_between(io->events[13].board_us,io->events[12].board_us)==206,"board clock across the wrap between events");
    /* every split: one byte, two, three ... and an odd size */
    size_t pieces[]={1,2,3,5,7,13,64,100};
    for(size_t k=0;k<sizeof(pieces)/sizeof(*pieces);k++){
        feed_all(pieces[k],10);io=board_link_state();
        bool same=io->lines==whole.lines&&io->bad_lines==whole.bad_lines&&io->count==whole.count;
        for(uint32_t i=0;same&&i<io->count;i++)same=!memcmp(&io->events[i],&whole.events[i],sizeof(LabBoardEvent));
        CHECK(same,"reads of %zu bytes give the same events",pieces[k]);
        board_link_take_dial_press();
    }
    /* a line far beyond the protocol's 64 bytes is one bad line; the next line is fine */
    board_link_reset();
    char longline[1200];memset(longline,'@',sizeof(longline)-2);longline[sizeof(longline)-2]='\n';longline[sizeof(longline)-1]=0;
    board_link_feed(longline,strlen(longline),1);board_link_feed("@ENC 5 1\n",9,1);
    io=board_link_state();
    CHECK(io->bad_lines==1&&io->lines==1&&io->count==1&&io->events[0].kind==LAB_BEV_ENC,"overlong line: 1 bad, then a good line (%u bad %u good)",io->bad_lines,io->lines);
    /* a line cut off by the next one (lost bytes) does not parse; a partial line stays pending */
    board_link_reset();
    board_link_feed("@I2C 7 24 W 01@ENC 8 2\n@DIG 9 1",31,2);
    io=board_link_state();
    CHECK(io->bad_lines==1&&io->lines==0,"mangled line is bad, partial line pending");
    board_link_feed(" 00 00 00 06\n",13,3);io=board_link_state();
    CHECK(io->lines==1&&io->events[0].kind==LAB_BEV_DIGITS&&io->events[0].host_seconds==3,"partial line completed by the next read, stamped then");
    /* the ring keeps the newest LAB_BOARD_EVENTS in the snapshot */
    board_link_reset();
    for(int i=0;i<300;i++){char l[32];int n=snprintf(l,sizeof(l),"@ENC %d %d\n",i,i&3);board_link_feed(l,(size_t)n,i);}
    io=board_link_state();
    CHECK(io->count==LAB_BOARD_EVENTS&&io->events[0].seq==300-LAB_BOARD_EVENTS+1&&io->events[LAB_BOARD_EVENTS-1].seq==300,"newest %d of 300 (first seq %u)",LAB_BOARD_EVENTS,io->events[0].seq);
    CHECK(io->events[LAB_BOARD_EVENTS-1].board_us==299&&io->events[LAB_BOARD_EVENTS-1].host_seconds==299,"newest is last");
}

/* ---- the port: a pseudo-terminal stands in for the KitProg3 ---------------------------------- */
static int master=-1;
static char sent[4096];
static void drain(void){ /* what the link wrote, appended to sent[] */
    char buffer[512];ssize_t n;
    while((n=read(master,buffer,sizeof(buffer)))>0){size_t have=strlen(sent);if(have+(size_t)n<sizeof(sent)){memcpy(sent+have,buffer,(size_t)n);sent[have+(size_t)n]=0;}}
}
static void say(const char *text){CHECK(write(master,text,strlen(text))==(ssize_t)strlen(text),"wrote to the pty");}
static int count_sent(const char *what){int n=0;for(const char *p=sent;(p=strstr(p,what));p+=strlen(what))n++;return n;}
static int count_kind(int kind,const char *raw){
    const LabBoardIO *io=board_link_state();int n=0;
    for(uint32_t i=0;i<io->count;i++)if(io->events[i].kind==kind&&(!raw||!strcmp(io->events[i].raw,raw)))n++;
    return n;
}
static void port(void){
    board_link_reset();
    setenv("LAB_BOARD_PORT","none",1);board_link_poll(1);
    CHECK(board_link_state()->status==LAB_BOARD_ABSENT&&board_link_state()->count==0,"LAB_BOARD_PORT=none: absent, no events");
    setenv("LAB_BOARD_PORT","/nonexistent/tty.board",1);board_link_reset();board_link_poll(1);board_link_poll(1.5);
    CHECK(board_link_state()->status==LAB_BOARD_ABSENT&&!board_link_state()->port[0],"a missing port: absent");

    master=posix_openpt(O_RDWR|O_NOCTTY);
    CHECK(master>=0&&grantpt(master)==0&&unlockpt(master)==0,"pseudo-terminal");
    if(master<0)return;
    const char *slave=ptsname(master);CHECK(slave!=NULL,"slave name");if(!slave)return;
    fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);
    setenv("LAB_BOARD_PORT",slave,1);
    board_link_reset();
    board_link_poll(100);board_link_set_paused(false,100);
    const LabBoardIO *io=board_link_state();
    CHECK(io->status==LAB_BOARD_PORT&&!strcmp(io->port,slave),"port open, silent: PORT (%d, %s)",io->status,io->port);
    drain();CHECK(!sent[0],"nothing sent while the port settles (sent \"%s\")",sent);
    /* the KitProg3 replays old output when the port opens, the last line cut: dropped, a stale
     * HELLO included (it would make the link send an old number back with V) */
    say("@HELLO ece453-ctl 1 F1 7\n@HB 999 7 00 00 3 6 0\n@I2C 5 2");board_link_poll(100.2);io=board_link_state();
    CHECK(io->lines==0&&io->count==0&&io->status==LAB_BOARD_PORT&&io->value==-1,"the replay after opening is dropped (lines %u events %u value %d)",io->lines,io->count,io->value);
    board_link_poll(100.6);drain();
    CHECK(!strcmp(sent,"?\n"),"\"?\" once the port settled, no P before HELLO (sent \"%s\")",sent);
    CHECK(count_kind(LAB_BEV_SENT,"?")==1,"the \"?\" is logged as SENT");
    board_link_poll(101);board_link_set_paused(true,101);drain();
    CHECK(!strcmp(sent,"?\n"),"nothing more within 2 s, no P before HELLO");
    /* lines without a HELLO (its answer was lost): LIVE, yet "?" goes on until a HELLO parses */
    say("@HB 1001 7 00 00 3 6 0\n");board_link_poll(101.5);
    CHECK(board_link_state()->status==LAB_BOARD_LIVE&&board_link_state()->value==7,"a fresh heartbeat counts");
    board_link_poll(102.61);drain();
    CHECK(count_sent("?\n")==2,"\"?\" again after 2 s while no HELLO has come, LIVE or not");
    /* the board answers, then a line arrives in two reads */
    say("@HELLO ece453-ctl 1 F1 0\r\n@ENC 77");
    board_link_poll(102.65);io=board_link_state();drain();
    CHECK(io->status==LAB_BOARD_LIVE&&io->expanders==0xF1,"HELLO: LIVE");
    CHECK(count_sent("P 0\n")==1,"P 0 after HELLO (the show is paused): sent \"%s\"",sent);
    CHECK(count_sent("V 0\n")==1,"no @DIG yet: V with HELLO's number, to learn the segments");
    say(" 2\n");board_link_poll(102.7);io=board_link_state();
    CHECK(io->lines==3&&io->events[io->count-1].kind==LAB_BEV_ENC&&io->events[io->count-1].a==2,"a line across two reads of the port (lines %u)",io->lines);
    board_link_poll(104.66);drain();
    CHECK(count_sent("?\n")==2,"no more \"?\" once a HELLO came, while lines keep arriving");
    board_link_set_paused(true,104.72);board_link_set_paused(true,104.73);drain();
    CHECK(count_sent("P ")==1,"no repeat while the state stays");
    board_link_set_paused(false,104.74);drain();
    CHECK(count_sent("P 1\n")==1,"P 1 when the show plays");
    CHECK(count_kind(LAB_BEV_SENT,"P 1")==1&&count_kind(LAB_BEV_SENT,"P 0")==1,"P commands logged as SENT");
    CHECK(board_link_send_value(1234,104.75)&&(drain(),count_sent("V 1234\n")==1),"V 1234");
    /* heartbeats keep it LIVE; silence for more than 2 s: PORT and "?" again */
    say("@HB 1000 0 04 00 3 6 0\n");board_link_poll(104.76);
    board_link_poll(106.66);CHECK(board_link_state()->status==LAB_BOARD_LIVE,"LIVE 1.9 s after the last line");
    int asked=count_sent("?\n");
    board_link_poll(106.86);drain();
    CHECK(board_link_state()->status==LAB_BOARD_PORT,"PORT 2.1 s after the last line");
    CHECK(count_sent("?\n")==asked+1,"\"?\" again once silent");
    /* a HELLO again (the board rebooted): P goes out again */
    say("@HELLO ece453-ctl 1 F1 0\n");board_link_poll(107.26);drain();
    CHECK(count_sent("P 1\n")==2,"P after every HELLO");
    CHECK(count_sent("V 0\n")==2,"V again: still no @DIG");
    say("@DIG 50 0 00 00 00 3F\n@HELLO ece453-ctl 1 F1 0\n");board_link_poll(107.31);drain();
    CHECK(count_sent("V 0\n")==2&&count_sent("P 1\n")==3,"after an @DIG a HELLO brings P only");
    CHECK(board_link_state()->segments[3]==0x3F,"segments from that @DIG");
    say("@BTN 9 DIAL 1\n@BTN 10 DIAL 0\n");board_link_poll(107.36);
    CHECK(board_link_take_dial_press()&&!board_link_take_dial_press(),"DIAL press through the port");
    /* unplugged: the other end goes away */
    close(master);master=-1;
    board_link_poll(107.76);board_link_poll(107.86);io=board_link_state();
    CHECK(io->status==LAB_BOARD_ABSENT&&!io->port[0],"unplugged: ABSENT (status %d)",io->status);
    board_link_poll(108.96);CHECK(board_link_state()->status==LAB_BOARD_ABSENT,"retry finds nothing");
    CHECK(io->lines>=5,"history kept after unplugging (%u lines)",io->lines);
    /* plugged in again: a new pseudo-terminal at the path the variable names */
    master=posix_openpt(O_RDWR|O_NOCTTY);
    if(master>=0&&grantpt(master)==0&&unlockpt(master)==0&&ptsname(master)){
        fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);
        setenv("LAB_BOARD_PORT",ptsname(master),1);sent[0]=0;
        board_link_poll(109.26);CHECK(board_link_state()->status==LAB_BOARD_ABSENT,"not before the retry second");
        board_link_poll(110.06);io=board_link_state();drain();
        CHECK(io->status==LAB_BOARD_PORT&&!sent[0],"reopened within a second: PORT, quiet while it settles (status %d sent \"%s\")",io->status,sent);
        board_link_poll(110.66);drain();
        CHECK(!strcmp(sent,"?\n"),"then \"?\" (sent \"%s\")",sent);
        close(master);master=-1;
    }
    board_link_reset();
}
/* The KitProg3's by-id link on the Pi 5 is 84 characters, longer than LabBoardIO.port (48): the link
 * must still open it (it used to cut the path and never open the real board), name the device it
 * leads to, and close when the link goes away (the board unplugged). Integration, 2026-11-17. */
static void long_path(void){
    board_link_reset();
    int m=posix_openpt(O_RDWR|O_NOCTTY);
    CHECK(m>=0&&grantpt(m)==0&&unlockpt(m)==0&&ptsname(m),"pseudo-terminal for the long path");
    if(m<0||!ptsname(m))return;
    fcntl(m,F_SETFL,fcntl(m,F_GETFL)|O_NONBLOCK);
    char slave[128];snprintf(slave,sizeof(slave),"%s",ptsname(m));
    char dir[]="/tmp/board_link_test.XXXXXX";
    if(!mkdtemp(dir)){CHECK(0,"temporary folder");close(m);return;}
    char path[256];snprintf(path,sizeof(path),"%s/usb-Cypress_Semiconductor_KitProg3_CMSIS-DAP_1C1C13F002152400-if02",dir);
    CHECK(strlen(path)>=sizeof(((LabBoardIO*)0)->port),"the path (%zu characters) is longer than the snapshot's port name",strlen(path));
    CHECK(symlink(slave,path)==0,"a by-id style link to the pseudo-terminal");
    setenv("LAB_BOARD_PORT",path,1);
    board_link_poll(200);board_link_poll(200.6); /* opens, then "?" once the port settled */
    const LabBoardIO *io=board_link_state();char *real=realpath(slave,NULL);
    CHECK(io->status==LAB_BOARD_PORT&&real&&!strcmp(io->port,real),"the long path opens and shows the device it leads to (status %d, port \"%s\")",io->status,io->port);
    free(real);
    char got[64]={0};ssize_t n=read(m,got,sizeof(got)-1);
    CHECK(n==2&&!strcmp(got,"?\n"),"\"?\" reached the device through the link (%zd bytes)",n);
    unlink(path);
    board_link_poll(201.5);
    CHECK(board_link_state()->status==LAB_BOARD_ABSENT&&!board_link_state()->port[0],"the link gone (unplugged): closed");
    rmdir(dir);close(m);
    char huge[700];memset(huge,'x',sizeof(huge)-1);huge[0]='/';huge[sizeof(huge)-1]=0;
    setenv("LAB_BOARD_PORT",huge,1);board_link_reset();board_link_poll(300);
    CHECK(board_link_state()->status==LAB_BOARD_ABSENT,"a path too long even for the link is refused, not cut");
    board_link_reset();
}
int main(void){
    parser();feeding();port();long_path();
    printf("board_link_test: %d checks, %d failed\n",checks,failures);
    return failures?1:0;
}

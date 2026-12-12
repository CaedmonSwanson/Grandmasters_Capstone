/* The link's loud oversize error (lane wire; CONTRACT.md 5.14), over loopback with no beacons.
 * make check_link builds this file with LINK_STATE_MAX_BYTES = 4096 (visual_lab/talk/mk/wire.rules.mk),
 * so a long game's STATE no longer fits the buffer it is encoded into.
 *
 * Before the talk such a STATE was dropped without a word and the second display simply went stale.
 * Now the master must never pretend: it counts the STATEs it could not send (LinkInfo.oversize), counts
 * none of them as sent, its one-line summary says LINK ERROR, and it logs the error and prints it on
 * stderr at most once a second. The second display stays connected but goes stale, and a STATE that
 * fits again is delivered at once. No window, no GPU. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/link/link.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

static int failures,checks;
#define CHECK(condition,...) do{checks++;if(!(condition)){failures++;printf("FAIL %s:%d: ",__FILE__,__LINE__);printf(__VA_ARGS__);printf("\n");}}while(0)

/* stdout and stderr while the master fails to send, read back afterwards: the lines are part of the contract. */
typedef struct { int saved; FILE *file; } Capture;
static void capture_begin(Capture *c,int fd){
    if(fd==1)fflush(stdout);else fflush(stderr);
    c->file=tmpfile();c->saved=dup(fd);if(c->file&&c->saved>=0)dup2(fileno(c->file),fd);
}
static void capture_end(Capture *c,int fd,char *out,size_t size){
    if(fd==1)fflush(stdout);else fflush(stderr);
    size_t n=0;
    if(c->saved>=0){dup2(c->saved,fd);close(c->saved);}
    if(c->file){if(!fseek(c->file,0,SEEK_SET))n=fread(out,1,size-1,c->file);fclose(c->file);}
    out[n]=0;
}
static int count_lines(const char *text,const char *needle){int n=0;for(const char *p=text;(p=strstr(p,needle));p+=strlen(needle))n++;return n;}
static void show(const char *what,const char *text){
    for(const char *line=text;*line;){const char *end=strchr(line,'\n');int n=end?(int)(end-line):(int)strlen(line);
        if(n)printf("  %s: %.*s\n",what,n,line);line+=n+(end?1:0);}
}
/* A loopback port nothing holds now, as tests/link_test.c's free_port: 50000-50999 lies in the range macOS
 * hands to outgoing connections (49152-65535), and the master binds once. fallback if the probe fails. */
static int free_port(int fallback){
    int fd=socket(AF_INET,SOCK_STREAM,0),port=0;
    struct sockaddr_in at={.sin_family=AF_INET};at.sin_addr.s_addr=htonl(INADDR_LOOPBACK);socklen_t size=sizeof(at);
    if(fd>=0&&!bind(fd,(struct sockaddr *)&at,sizeof(at))&&!getsockname(fd,(struct sockaddr *)&at,&size))port=ntohs(at.sin_port);
    if(fd>=0)close(fd);
    return port>0?port:fallback;
}
static bool wait_for(LabSnapshot *out,LinkFrame *frame,bool want_play,int ms){
    for(int i=0;i<ms/5;i++){*frame=link_secondary_frame(.005,out);if(frame->have_state&&frame->connected&&!frame->stale&&(out->play_mode!=0)==want_play)return true;usleep(5000);}
    return false;
}

int main(void){
    setvbuf(stdout,NULL,_IOLBF,0);
    printf("oversize STATE (LINK_STATE_MAX_BYTES %d, loopback, no beacons)\n",LINK_STATE_MAX_BYTES);
    int port=free_port(43000+(int)(getpid()%1000));
    LinkConfig mc,sc;link_config_defaults(&mc,LINK_ROLE_PRIMARY);link_config_defaults(&sc,LINK_ROLE_SECONDARY);
    mc.port=sc.port=port;mc.discovery=sc.discovery=false;
    snprintf(mc.bind_host,sizeof(mc.bind_host),"127.0.0.1");snprintf(sc.master_host,sizeof(sc.master_host),"127.0.0.1");
    static LabSnapshot s,out;LinkFrame frame={0};LinkInfo info;
    memset(&s,0,sizeof(s));s.version=LAB_SNAPSHOT_VERSION;s.tree_duration=40;s.manual_layer=-1;s.inspected_board=-1;
    s.second.view=LAB_SECOND_PLAYER;s.second.epoch=1;s.second.rate=1;
    CHECK(link_master_start(&mc)&&link_secondary_start(&sc),"both ends start on 127.0.0.1:%d",port);
    link_master_publish(&s,0,-1);
    CHECK(wait_for(&out,&frame,false,3000),"a small STATE arrives");
    link_master_info(&info);CHECK(info.oversize==0&&!strncmp(info.text,"SECONDARY",9),"nothing is reported (%s)",info.text);

    /* A long game beside a selected tree node: larger than this build's limit. */
    s.play_mode=1;memset(s.play.moves,'x',sizeof(s.play.moves)-1);s.inspect.active=1;memset(s.inspect.path,'p',sizeof(s.inspect.path)-1);
    for(int i=0;i<LAB_INSPECT_LINES;i++)memset(s.inspect.lines[i],'L',sizeof(s.inspect.lines[i])-1);
    static uint8_t roomy[1<<16];LinkStateMeta meta={.rfid_seconds=LAB_RFID_SECONDS,.scan_seconds=LAB_SCAN_SECONDS,.system_seconds=LAB_SYSTEM_SECONDS};
    size_t needs=link_encode_state(&meta,&s,roomy,sizeof(roomy));
    CHECK(needs>LINK_STATE_MAX_BYTES,"this STATE needs %zu bytes, more than %d",needs,LINK_STATE_MAX_BYTES);
    link_master_info(&info);unsigned sent_before=info.states;
    Capture out_log,err_log;char said[8192],shouted[8192];capture_begin(&out_log,1);capture_begin(&err_log,2);
    uint64_t began=link_now_us();
    for(int i=0;i<150;i++){s.time+=.01;link_master_publish(&s,0,-1);usleep(10000);} /* 1.5 s or more of STATEs that cannot be sent */
    link_master_info(&info);frame=link_secondary_frame(.005,&out);
    /* A STATE that fits again goes out at once. Only then are the captures closed: the master has stopped
     * failing, so no line can be half written, in one capture and not yet in the other. */
    memset(s.play.moves,0,sizeof(s.play.moves));memset(&s.inspect,0,sizeof(s.inspect));s.time+=.01;link_master_publish(&s,0,-1);
    static LabSnapshot again;LinkFrame back;bool recovered=wait_for(&again,&back,true,1000);
    double lasted=(link_now_us()-began)/1e6;
    capture_end(&err_log,2,shouted,sizeof(shouted));capture_end(&out_log,1,said,sizeof(said));
    CHECK(info.oversize>0,"the master counts the STATEs it could not send (%u)",info.oversize);
    CHECK(info.states==sent_before,"and counts none of them as sent (%u before, %u after)",sent_before,info.states);
    char expected[200];snprintf(expected,sizeof(expected),"LINK ERROR / %u STATE messages too large to send (LINK_STATE_MAX_BYTES)",info.oversize);
    CHECK(!strcmp(info.text,expected),"its one-line summary says so: %s",info.text);
    CHECK(frame.connected&&frame.stale&&!out.play_mode&&frame.state_age>1.0,"the display is connected but stale: it never saw the oversize state (age %.2f s)",frame.state_age);
    CHECK(recovered,"a STATE that fits again is delivered at once");
    char line[160];snprintf(line,sizeof(line),"ERROR: STATE does not fit LINK_STATE_MAX_BYTES (%d); it was NOT sent.",LINK_STATE_MAX_BYTES);
    int logged=count_lines(said,line),printed=count_lines(shouted,line);
    CHECK(logged>=1&&logged<=1+(int)lasted,"the log says so, at most once a second: %d lines in %.2f s",logged,lasted);
    CHECK(printed==logged,"and stderr the same (%d lines)",printed);
    show("log",said);show("stderr",shouted);
    /* The count stays, so the error stays on the master's screen until the program restarts. */
    link_master_info(&info);unsigned counted=info.oversize;usleep(300000);link_master_info(&info);
    CHECK(counted>0&&info.oversize==counted&&!strncmp(info.text,"LINK ERROR",10),"the count stays (%u), and with it the error (%s)",info.oversize,info.text);
    link_secondary_stop();link_master_stop();
    printf("%s: %d checks, %d failures\n",failures?"FAILED":"PASSED",checks,failures);
    return failures?1:0;
}

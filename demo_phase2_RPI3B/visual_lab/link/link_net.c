/* TCP transport, handshake, reconnect, discovery and clock sync for both roles.
 * A background thread owns every socket. The render thread only exchanges
 * small mutex-protected mailboxes with it, so a slow or absent peer can never
 * stall a frame. Queues are bounded: STATE is latest-wins, everything else has
 * a fixed-size ring, and a peer that stops reading is disconnected. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "link.h"
#include "link_wire.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <math.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define SEND_FLAGS MSG_NOSIGNAL
#else
#define SEND_FLAGS 0
#endif
#define TX_LIMIT (4u<<20)            /* a peer this far behind is treated as gone */
#define STATE_BACKLOG_LIMIT (64u<<10) /* do not queue fresh STATE behind unsent data */
#define PEER_TIMEOUT_US 3000000u
#define HANDSHAKE_TIMEOUT_US 3000000u
#define COMMAND_RESEND_US 1000000u
#define BEACON_MAGIC 0x42353445u /* 'E','4','5','B' */

uint64_t link_now_us(void){
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;
}
/* Timestamps taken inside handlers can be newer than a loop's cached "now". */
static uint64_t since(uint64_t now,uint64_t then){return now>then?now-then:0;}
void link_log(const char *format,...){
    static uint64_t start;if(!start)start=link_now_us();
    char line[512];va_list args;va_start(args,format);vsnprintf(line,sizeof(line),format,args);va_end(args);
    printf("[link %9.3f] %s\n",(link_now_us()-start)/1e6,line);fflush(stdout);
}
static uint64_t random_id(void){
    uint64_t value=0;FILE *f=fopen("/dev/urandom","rb");
    if(f){if(fread(&value,sizeof(value),1,f)!=1)value=0;fclose(f);}
    if(!value)value=link_now_us()*0x9E3779B97F4A7C15ull^(uint64_t)getpid();
    return value?value:1;
}
static void host_name(char *out,size_t size){if(gethostname(out,size))snprintf(out,size,"unknown");out[size-1]=0;}

void link_config_defaults(LinkConfig *c,int role){
    memset(c,0,sizeof(*c));c->port=LINK_DEFAULT_PORT;c->state_hz=30;c->layout=LINK_LAYOUT_SECONDARY_LEFT;
    c->pointer_mode=LINK_POINTER_NATIVE;c->discovery=true; /* allow: all zero, any address */
    if(role==LINK_ROLE_PRIMARY){c->display_w=1600;c->display_h=1200;c->refresh_hz=70;}
    else{c->display_w=1024;c->display_h=768;c->refresh_hz=60;}
    snprintf(c->build,sizeof(c->build),"phase2-%s %s",role==LINK_ROLE_PRIMARY?"rpi5":"rpi3b",__DATE__);
}
/* ---------------------------------------------------- the allow range (pure) */
/* The text is read as unsigned bytes, so the parse is the same code where plain char is signed (this
 * Mac) and where it is unsigned (the Pis). A decimal number of at most three digits, at most max. */
static bool allow_number(const unsigned char **text,unsigned max,unsigned *out){
    const unsigned char *p=*text;unsigned value=0;int digits=0;
    while(*p>='0'&&*p<='9'){value=value*10+(unsigned)(*p-'0');if(++digits>3||value>max)return false;p++;}
    if(!digits)return false;
    *text=p;*out=value;return true;
}
bool link_allow_parse(const char *text,LinkAllow *out){
    const unsigned char *p=(const unsigned char *)text;LinkAllow allow={0};
    while(*p==' '||*p=='\t')p++;
    if(p[0]=='a'&&p[1]=='n'&&p[2]=='y')p+=3;
    else{
        uint32_t address=0;unsigned part,bits=32;
        for(int i=0;i<4;i++){
            if(i&&*p++!='.')return false;
            if(!allow_number(&p,255,&part))return false;
            address=address<<8|part;
        }
        if(*p=='/'){p++;if(!allow_number(&p,32,&bits))return false;}
        allow.limited=true;allow.loopback=true;
        allow.mask=bits?0xFFFFFFFFu<<(32-bits):0;
        allow.network=address&allow.mask;
    }
    while(*p==' '||*p=='\t')p++;
    if(*p&&*p!='#')return false; /* nothing after the range but a comment */
    *out=allow;return true;
}
bool link_allow_contains(const LinkAllow *allow,uint32_t address){
    if(!allow->limited)return true;
    if(allow->loopback&&address>>24==127)return true;
    return (address&allow->mask)==allow->network;
}
void link_allow_format(const LinkAllow *allow,char *out,size_t size){
    if(!allow->limited){snprintf(out,size,"any");return;}
    int bits=0;for(uint32_t m=allow->mask;m;m<<=1)bits++;
    uint32_t n=allow->network;
    snprintf(out,size,"%u.%u.%u.%u/%d",n>>24,n>>16&255u,n>>8&255u,n&255u,bits);
}
bool link_config_load(LinkConfig *c,const char *path){
    FILE *f=fopen(path,"r");if(!f)return false;
    char line[256];
    while(fgets(line,sizeof(line),f)){
        char key[64],value[160];
        if(line[0]=='#'||line[0]==';'||sscanf(line," %63[^= \t] = %159[^\r\n]",key,value)!=2)continue;
        size_t n=strlen(value);while(n&&(value[n-1]==' '||value[n-1]=='\t'))value[--n]=0;
        if(!strcmp(key,"port"))c->port=atoi(value);
        else if(!strcmp(key,"master"))snprintf(c->master_host,sizeof(c->master_host),"%s",strcmp(value,"auto")?value:"");
        else if(!strcmp(key,"bind"))snprintf(c->bind_host,sizeof(c->bind_host),"%s",strcmp(value,"any")?value:"");
        else if(!strcmp(key,"state_hz"))c->state_hz=atoi(value);
        else if(!strcmp(key,"discovery"))c->discovery=atoi(value)!=0||!strcmp(value,"yes");
        else if(!strcmp(key,"pointer"))c->pointer_mode=!strcmp(value,"shared")?LINK_POINTER_SHARED:LINK_POINTER_NATIVE;
        else if(!strcmp(key,"secondary_side"))c->layout=!strcmp(value,"right")?LINK_LAYOUT_SECONDARY_RIGHT:!strcmp(value,"above")?LINK_LAYOUT_SECONDARY_ABOVE:
            !strcmp(value,"below")?LINK_LAYOUT_SECONDARY_BELOW:LINK_LAYOUT_SECONDARY_LEFT;
        else if(!strcmp(key,"allow")&&!link_allow_parse(value,&c->allow)){
            /* refused: a range nobody can read must never open the link to every network */
            c->allow=(LinkAllow){.limited=true,.network=0x7F000000u,.mask=0xFF000000u,.loopback=true};
            link_log("%s: allow = %s is not A.B.C.D/N; only this machine may connect until it is corrected",path,value);
        }
    }
    fclose(f);
    if(c->port<1||c->port>65535)c->port=LINK_DEFAULT_PORT;
    if(c->state_hz<1)c->state_hz=1;
    if(c->state_hz>240)c->state_hz=240;
    return true;
}

/* ------------------------------------------------------------ connections */
typedef struct {
    int fd;
    uint8_t *rx,*tx;
    size_t rx_len,rx_cap,tx_len,tx_off,tx_cap;
    uint64_t opened,last_rx;
    bool broken,closing;
    char address[64];
} Conn;
typedef void (*Handler)(Conn *c,uint16_t type,const uint8_t *payload,size_t length);

static void conn_init(Conn *c){memset(c,0,sizeof(*c));c->fd=-1;}
static void conn_close(Conn *c){if(c->fd>=0)close(c->fd);free(c->rx);free(c->tx);conn_init(c);}
static void socket_options(int fd){
    int one=1;fcntl(fd,F_SETFL,fcntl(fd,F_GETFL,0)|O_NONBLOCK);fcntl(fd,F_SETFD,FD_CLOEXEC);
    setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));
#ifdef SO_NOSIGPIPE
    setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#endif
}
static bool conn_open(Conn *c,int fd,const char *address){
    conn_close(c);c->rx_cap=64u<<10;c->tx_cap=256u<<10;c->rx=malloc(c->rx_cap);c->tx=malloc(c->tx_cap);
    if(!c->rx||!c->tx){free(c->rx);free(c->tx);conn_init(c);close(fd);return false;}
    c->fd=fd;c->opened=c->last_rx=link_now_us();snprintf(c->address,sizeof(c->address),"%s",address);return true;
}
static size_t conn_backlog(const Conn *c){return c->tx_len-c->tx_off;}
static bool conn_send(Conn *c,uint16_t type,const uint8_t *payload,size_t length){
    if(c->fd<0||c->broken)return false;
    size_t need=LINK_HEADER_BYTES+length;
    if(c->tx_off){memmove(c->tx,c->tx+c->tx_off,c->tx_len-c->tx_off);c->tx_len-=c->tx_off;c->tx_off=0;}
    if(c->tx_len+need>c->tx_cap){
        size_t cap=c->tx_cap;while(cap<c->tx_len+need)cap*=2;
        uint8_t *grown=cap<=TX_LIMIT?realloc(c->tx,cap):NULL;
        if(!grown){c->broken=true;return false;}
        c->tx=grown;c->tx_cap=cap;
    }
    link_encode_header(c->tx+c->tx_len,type,payload,(uint32_t)length);
    if(length)memcpy(c->tx+c->tx_len+LINK_HEADER_BYTES,payload,length);
    c->tx_len+=need;return true;
}
static void conn_flush(Conn *c){
    while(c->fd>=0&&!c->broken&&c->tx_off<c->tx_len){
        ssize_t n=send(c->fd,c->tx+c->tx_off,c->tx_len-c->tx_off,SEND_FLAGS);
        if(n>0)c->tx_off+=(size_t)n;
        else if(n<0&&errno==EINTR)continue;
        else if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;
        else{c->broken=true;break;}
    }
    if(c->tx_off==c->tx_len)c->tx_off=c->tx_len=0;
}
static void conn_read(Conn *c,Handler handler){
    while(c->fd>=0&&!c->broken){
        ssize_t n=recv(c->fd,c->rx+c->rx_len,c->rx_cap-c->rx_len,0);
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return;
        if(n<=0){c->broken=true;return;}
        c->rx_len+=(size_t)n;c->last_rx=link_now_us();
        size_t at=0;
        while(c->rx_len-at>=LINK_HEADER_BYTES){
            LinkHeader header;
            if(!link_decode_header(c->rx+at,&header)){c->broken=true;return;}
            size_t total=LINK_HEADER_BYTES+header.length;
            if(c->rx_len-at<total){
                if(total>c->rx_cap){
                    uint8_t *grown=realloc(c->rx,total);
                    if(!grown){c->broken=true;return;}
                    c->rx=grown;c->rx_cap=total;
                }
                break;
            }
            const uint8_t *payload=c->rx+at+LINK_HEADER_BYTES;
            if(link_crc32(payload,header.length)!=header.crc){c->broken=true;return;}
            int fd=c->fd;handler(c,header.type,payload,header.length);
            if(c->fd!=fd||c->broken)return;
            at+=total;
        }
        if(at){memmove(c->rx,c->rx+at,c->rx_len-at);c->rx_len-=at;}
        if(c->rx_len==c->rx_cap){ /* a full buffer always holds a parsed header, so this cannot loop */
            uint8_t *grown=realloc(c->rx,c->rx_cap*2);
            if(!grown){c->broken=true;return;}
            c->rx=grown;c->rx_cap*=2;
        }
    }
}
static void wake_pipe(int wake[2]){
    if(pipe(wake)){wake[0]=wake[1]=-1;return;}
    for(int i=0;i<2;i++){fcntl(wake[i],F_SETFL,fcntl(wake[i],F_GETFL,0)|O_NONBLOCK);fcntl(wake[i],F_SETFD,FD_CLOEXEC);}
}
static void wake_signal(int wake[2]){if(wake[1]>=0){char byte=1;ssize_t ignored=write(wake[1],&byte,1);(void)ignored;}}
static void wake_drain(int wake[2]){char bytes[64];while(wake[0]>=0&&read(wake[0],bytes,sizeof(bytes))>0){}}
static size_t encode_blob(const LinkBlob *b,uint8_t *out,size_t cap){
    LinkWriter w;lw_init(&w,out,cap);lw_u16(&w,b->kind);lw_str(&w,b->name,sizeof(b->name));lw_u32(&w,b->size);lw_bytes(&w,b->data,b->size);
    return w.overflow?0:w.len;
}
static bool decode_blob(const uint8_t *in,size_t len,LinkBlob *b){
    LinkReader r;lr_init(&r,in,len);memset(b,0,sizeof(*b));
    b->kind=lr_u16(&r);lr_str(&r,b->name,sizeof(b->name));b->size=lr_u32(&r);
    if(r.error||b->size>LINK_BLOB_MAX_BYTES||b->size>lr_left(&r))return false;
    b->data=malloc(b->size?b->size:1);if(!b->data)return false;
    lr_bytes(&r,b->data,b->size);return true;
}

/* SETTING lines waiting in either direction (fixed rings of heap strings). */
#define MAX_SETTINGS 16
typedef struct { char *text[MAX_SETTINGS]; int count; } SettingRing;
static void ring_push(SettingRing *r,const char *text){
    char *copy=strdup(text);if(!copy)return;
    if(r->count==MAX_SETTINGS){free(r->text[0]);memmove(r->text,r->text+1,sizeof(r->text[0])*(MAX_SETTINGS-1));r->count--;}
    r->text[r->count++]=copy;
}
static bool ring_pop(SettingRing *r,char *out,size_t size){
    if(!r->count)return false;
    snprintf(out,size,"%s",r->text[0]);free(r->text[0]);
    memmove(r->text,r->text+1,sizeof(r->text[0])*(size_t)(r->count-1));r->count--;return true;
}
static void ring_clear(SettingRing *r){for(int i=0;i<r->count;i++)free(r->text[i]);r->count=0;}
static void send_settings(Conn *c,char **texts,int count){
    static uint8_t buffer[LINK_SETTING_MAX_BYTES+16];
    for(int i=0;i<count;i++){size_t n=link_encode_setting(texts[i],buffer,sizeof(buffer));if(n)conn_send(c,LINK_MSG_SETTING,buffer,n);free(texts[i]);}
}

/* ---------------------------------------------------------------- master */
#define MAX_COMMANDS 32
#define MAX_INPUTS 64
#define MAX_POINTERS 64
#define MAX_BLOBS 4
static struct {
    bool running,stopping;
    pthread_t thread;pthread_mutex_t lock;int wake[2];
    LinkConfig config;uint64_t session;char host[64];
    int listen_fd,beacon_fd;
    Conn conns[2];int client; /* index of the handshaken secondary, or -1 */
    /* shared with the render thread, under lock */
    LabSnapshot state,previous;LinkStateMeta meta;uint64_t state_us,previous_us;
    bool have_state,have_previous,dirty,urgent,resync;
    uint32_t epoch,seq;
    LinkVgaCapture *vga;uint32_t vga_id;bool vga_dirty;
    RfidSlice slice;bool slice_dirty;
    LinkCommand commands[MAX_COMMANDS];int command_count;
    uint64_t command_instance;uint32_t command_seq;bool command_seen;
    LinkInput inputs[MAX_INPUTS];int input_count;
    LinkPointer pointers[MAX_POINTERS];int pointer_count;
    LinkBlob blobs[MAX_BLOBS];int blob_count;
    SettingRing settings_out,settings_in;
    LinkInfo info;uint64_t up_since;
    uint32_t ping_id;uint64_t ping_sent;
} M={.listen_fd=-1,.beacon_fd=-1,.client=-1,.wake={-1,-1}};

static void master_drop_client(const char *reason){
    if(M.client<0)return;
    link_log("secondary %s disconnected: %s",M.conns[M.client].address,reason);
    conn_close(&M.conns[M.client]);M.client=-1;
    pthread_mutex_lock(&M.lock);
    M.info.phase=LINK_DOWN;M.info.peer_ready=false;M.info.drops++;snprintf(M.info.reason,sizeof(M.info.reason),"%s",reason);
    M.command_count=M.input_count=M.pointer_count=0;ring_clear(&M.settings_out);
    pthread_mutex_unlock(&M.lock);
}
static void master_hello(Conn *c,const uint8_t *payload,size_t length){
    LinkHello hello;LinkReject reject={0};uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(!link_decode_hello(payload,length,&hello)){reject.code=LINK_REJECT_VERSION;snprintf(reject.reason,sizeof(reject.reason),"Malformed HELLO");}
    else if(hello.major!=LINK_PROTO_MAJOR){reject.code=LINK_REJECT_VERSION;snprintf(reject.reason,sizeof(reject.reason),"Protocol %u.%u; master speaks %d.%d",hello.major,hello.minor,LINK_PROTO_MAJOR,LINK_PROTO_MINOR);}
    else if(hello.schema!=LAB_SNAPSHOT_VERSION){reject.code=LINK_REJECT_SCHEMA;snprintf(reject.reason,sizeof(reject.reason),"Snapshot schema %u; master has %u. Rebuild both from the same source",hello.schema,LAB_SNAPSHOT_VERSION);}
    else if(hello.role!=LINK_ROLE_SECONDARY){reject.code=LINK_REJECT_ROLE;snprintf(reject.reason,sizeof(reject.reason),"Only a secondary display may connect");}
    if(reject.code){
        link_log("rejected %s: %s",c->address,reject.reason);
        conn_send(c,LINK_MSG_REJECT,buffer,link_encode_reject(&reject,buffer,sizeof(buffer)));c->closing=true;return;
    }
    int index=(int)(c-M.conns);
    if(M.client>=0&&M.client!=index){ /* a reconnecting display replaces its own stale connection */
        link_log("replacing previous secondary connection %s",M.conns[M.client].address);
        conn_close(&M.conns[M.client]);
    }
    M.client=index;
    LinkWelcome welcome={.major=LINK_PROTO_MAJOR,.minor=hello.minor<LINK_PROTO_MINOR?hello.minor:LINK_PROTO_MINOR,.session=M.session,
        .caps=hello.caps&LINK_CAPS_PHASE2,.schema=LAB_SNAPSHOT_VERSION,.width=(uint16_t)M.config.display_w,.height=(uint16_t)M.config.display_h,
        .refresh_hz=M.config.refresh_hz,.layout=(uint8_t)M.config.layout,.pointer_mode=(uint8_t)M.config.pointer_mode,
        .state_hz=(uint16_t)M.config.state_hz,.master_us=link_now_us()};
    snprintf(welcome.build,sizeof(welcome.build),"%s",M.config.build);snprintf(welcome.host,sizeof(welcome.host),"%s",M.host);
    conn_send(c,LINK_MSG_WELCOME,buffer,link_encode_welcome(&welcome,buffer,sizeof(buffer)));
    pthread_mutex_lock(&M.lock);
    M.info.phase=LINK_UP;M.info.peer_ready=false;M.info.caps=welcome.caps;M.info.connects++;M.info.reason[0]=0;
    M.info.peer_w=hello.width;M.info.peer_h=hello.height;M.info.peer_hz=hello.refresh_hz;
    snprintf(M.info.peer_host,sizeof(M.info.peer_host),"%s",hello.host);snprintf(M.info.peer_build,sizeof(M.info.peer_build),"%s",hello.build);
    snprintf(M.info.peer_address,sizeof(M.info.peer_address),"%s",c->address);
    memset(&M.info.peer,0,sizeof(M.info.peer));M.up_since=link_now_us();
    if(!M.command_seen||M.command_instance!=hello.instance){M.command_instance=hello.instance;M.command_seq=0;M.command_seen=true;}
    M.resync=M.urgent=true;M.slice.valid=false;
    pthread_mutex_unlock(&M.lock);
    link_log("secondary connected: %s (%s, %s, %ux%u@%.0f, caps %#x)",c->address,hello.host,hello.build,hello.width,hello.height,hello.refresh_hz,welcome.caps);
}
static void master_message(Conn *c,uint16_t type,const uint8_t *payload,size_t length){
    uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(type==LINK_MSG_HELLO){master_hello(c,payload,length);return;}
    if(M.client<0||c!=&M.conns[M.client])return; /* nothing else is valid before the handshake */
    if(type==LINK_MSG_PING){
        LinkPing ping;if(!link_decode_ping(payload,length,&ping))return;
        ping.t1=c->last_rx;ping.t2=link_now_us();conn_send(c,LINK_MSG_PONG,buffer,link_encode_ping(&ping,buffer,sizeof(buffer)));
    }else if(type==LINK_MSG_PONG){
        LinkPing pong;if(!link_decode_ping(payload,length,&pong)||pong.id!=M.ping_id)return;
        pthread_mutex_lock(&M.lock);M.info.rtt_ms=((double)(link_now_us()-pong.t0)-(double)(pong.t2-pong.t1))/1000.0;pthread_mutex_unlock(&M.lock);
    }else if(type==LINK_MSG_COMMAND){
        LinkCommand command;if(!link_decode_command(payload,length,&command))return;
        pthread_mutex_lock(&M.lock);
        bool fresh=command.instance==M.command_instance&&(int32_t)(command.seq-M.command_seq)>0;
        if(fresh){
            M.command_seq=command.seq;M.info.commands++;
            if(M.command_count<MAX_COMMANDS)M.commands[M.command_count++]=command;
        }
        uint32_t ack=M.command_seq;
        pthread_mutex_unlock(&M.lock);
        conn_send(c,LINK_MSG_COMMAND_ACK,buffer,link_encode_u32(ack,buffer,sizeof(buffer)));
    }else if(type==LINK_MSG_INPUT){
        LinkInput input;if(!link_decode_input(payload,length,&input))return;
        pthread_mutex_lock(&M.lock);
        if(M.input_count==MAX_INPUTS){ /* keep motion, never lose button or key edges silently */
            LinkInput *last=&M.inputs[MAX_INPUTS-1];
            if(!input.key_count&&!last->key_count&&input.buttons==last->buttons){last->dx+=input.dx;last->dy+=input.dy;last->wheel+=input.wheel;}
            else{memmove(M.inputs,M.inputs+1,sizeof(M.inputs[0])*(MAX_INPUTS-1));M.inputs[MAX_INPUTS-1]=input;}
        }else M.inputs[M.input_count++]=input;
        pthread_mutex_unlock(&M.lock);
    }else if(type==LINK_MSG_STATUS){
        LinkStatus status;if(!link_decode_status(payload,length,&status))return;
        pthread_mutex_lock(&M.lock);M.info.peer=status;pthread_mutex_unlock(&M.lock);
    }else if(type==LINK_MSG_READY){
        uint32_t ready;if(!link_decode_u32(payload,length,&ready))return;
        pthread_mutex_lock(&M.lock);bool changed=M.info.peer_ready!=(ready!=0);M.info.peer_ready=ready!=0;pthread_mutex_unlock(&M.lock);
        if(changed)link_log("secondary %s",ready?"ready: assets loaded, first frame drawn":"not ready");
    }else if(type==LINK_MSG_RESYNC){
        pthread_mutex_lock(&M.lock);M.resync=M.urgent=true;M.info.resyncs++;pthread_mutex_unlock(&M.lock);
        link_log("secondary requested a full resynchronisation");
    }else if(type==LINK_MSG_SETTING){
        static char text[LINK_SETTING_MAX_BYTES];if(!link_decode_setting(payload,length,text,sizeof(text)))return;
        pthread_mutex_lock(&M.lock);ring_push(&M.settings_in,text);pthread_mutex_unlock(&M.lock);
    }else if(type==LINK_MSG_BYE)master_drop_client("secondary closed");
    /* Unknown types are ignored: a newer peer may send messages this build does not know. */
}
static void master_beacon(void){
    if(M.beacon_fd<0)return;
    uint8_t packet[128];LinkWriter w;lw_init(&w,packet,sizeof(packet));
    lw_u32(&w,BEACON_MAGIC);lw_u16(&w,LINK_PROTO_MAJOR);lw_u16(&w,LINK_PROTO_MINOR);lw_u16(&w,(uint16_t)M.config.port);lw_u64(&w,M.session);lw_str(&w,M.host,sizeof(M.host));
    struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons((uint16_t)M.config.port)};
    to.sin_addr.s_addr=htonl(INADDR_LOOPBACK);sendto(M.beacon_fd,packet,w.len,0,(struct sockaddr*)&to,sizeof(to));
    struct ifaddrs *list=NULL;if(getifaddrs(&list))return;
    for(struct ifaddrs *i=list;i;i=i->ifa_next){
        if(!i->ifa_addr||i->ifa_addr->sa_family!=AF_INET||!(i->ifa_flags&IFF_UP)||!(i->ifa_flags&IFF_BROADCAST)||!i->ifa_broadaddr)continue;
        to.sin_addr=((struct sockaddr_in*)i->ifa_broadaddr)->sin_addr;
        sendto(M.beacon_fd,packet,w.len,0,(struct sockaddr*)&to,sizeof(to));
    }
    freeifaddrs(list);
}
/* A display outside the allow range (link.conf) is told why in a REJECT and closed at once, before
 * a byte of it is read: the link runs on the Ethernet cable only. It then waits 5 s to try again.
 * One log line per refusal, at most one a minute for the same address (with the count between). */
static void master_refuse(int fd,const struct sockaddr_in *from,uint64_t now){
    char host[INET_ADDRSTRLEN]="?",range[32];
    inet_ntop(AF_INET,&from->sin_addr,host,sizeof(host));link_allow_format(&M.config.allow,range,sizeof(range));
    LinkReject reject={.code=LINK_REJECT_NETWORK};
    /* the display shows it as "MASTER REFUSED: ..." in 21 px mono on its 1024 px screen: short enough to fit */
    snprintf(reject.reason,sizeof(reject.reason),"%s is not on the Ethernet cable (%s)",host,range);
    uint8_t frame[LINK_SMALL_MAX_BYTES];size_t n=link_encode_reject(&reject,frame+LINK_HEADER_BYTES,sizeof(frame)-LINK_HEADER_BYTES);
    link_encode_header(frame,LINK_MSG_REJECT,frame+LINK_HEADER_BYTES,(uint32_t)n);
    ssize_t sent=send(fd,frame,LINK_HEADER_BYTES+n,SEND_FLAGS);(void)sent; /* best effort: a new socket's buffer is empty */
    close(fd);
    pthread_mutex_lock(&M.lock);
    M.info.refused++;
    if(M.client<0)snprintf(M.info.reason,sizeof(M.info.reason),"refused %s: outside allow = %s",host,range); /* never over a live link's */
    pthread_mutex_unlock(&M.lock);
    static in_addr_t last;static uint64_t said;static unsigned quiet;
    if(said&&from->sin_addr.s_addr==last&&since(now,said)<60000000u){quiet++;return;}
    if(quiet)link_log("refused %s: outside allow = %s, closed (and %u more since the last line)",host,range,quiet);
    else link_log("refused %s: outside allow = %s, closed",host,range);
    last=from->sin_addr.s_addr;said=now;quiet=0;
}
/* A STATE larger than LINK_STATE_MAX_BYTES cannot be sent. Never silently: the second display would
 * show a stale picture while the link looks well. It is counted (LinkInfo.oversize; the info text
 * then says LINK ERROR), and logged and printed on stderr at most once a second. */
static void master_oversize(uint64_t now){
    static uint64_t said;
    if(said&&since(now,said)<1000000u)return;
    said=now;
    char line[160];
    snprintf(line,sizeof(line),"ERROR: STATE does not fit LINK_STATE_MAX_BYTES (%d); it was NOT sent. Raise the limit in link_proto.h.",
             LINK_STATE_MAX_BYTES);
    link_log("%s",line);fprintf(stderr,"link: %s\n",line);
}
static void master_send_state(Conn *c,uint64_t now,uint64_t *last_state,bool *force){
    static LabSnapshot snapshot;LinkStateMeta meta;uint8_t buffer[LINK_STATE_MAX_BYTES];
    uint64_t interval=1000000u/(uint64_t)M.config.state_hz;
    pthread_mutex_lock(&M.lock);
    bool due=M.have_state&&((M.dirty&&since(now,*last_state)>=interval)||M.urgent||*force||since(now,*last_state)>=250000u);
    if(due&&conn_backlog(c)>STATE_BACKLOG_LIMIT&&!M.urgent&&!*force)due=false;
    if(due){
        snapshot=M.state;meta=M.meta;meta.session=M.session;meta.seq=++M.seq;meta.master_us=M.state_us;meta.epoch=M.epoch;
        meta.rfid_seconds=LAB_RFID_SECONDS;meta.scan_seconds=LAB_SCAN_SECONDS;meta.system_seconds=LAB_SYSTEM_SECONDS;
        M.dirty=M.urgent=false;
    }
    pthread_mutex_unlock(&M.lock);
    if(!due)return;
    size_t size=link_encode_state(&meta,&snapshot,buffer,sizeof(buffer));
    pthread_mutex_lock(&M.lock);if(size)M.info.states++;else M.info.oversize++;pthread_mutex_unlock(&M.lock);
    if(!size){master_oversize(now);*last_state=now;*force=false;return;} /* try again at the normal rate */
    if(conn_send(c,LINK_MSG_STATE,buffer,size)){*last_state=now;*force=false;}
}
static void master_send_reliable(Conn *c){
    /* Full resynchronisation: recorded inputs, the live scope capture, then STATE. */
    pthread_mutex_lock(&M.lock);
    bool resync=M.resync;M.resync=false;
    LinkVgaCapture *vga=NULL;
    if(M.vga&&(resync||M.vga_dirty)){vga=malloc(sizeof(*vga));if(vga)*vga=*M.vga;M.vga_dirty=false;}
    LinkBlob blobs[MAX_BLOBS];int blob_count=0;
    if(resync)for(int i=0;i<M.blob_count;i++){
        blobs[blob_count]=M.blobs[i];blobs[blob_count].data=malloc(M.blobs[i].size?M.blobs[i].size:1);
        if(blobs[blob_count].data){memcpy(blobs[blob_count].data,M.blobs[i].data,M.blobs[i].size);blob_count++;}
    }
    LinkPointer pointers[MAX_POINTERS];int pointer_count=M.pointer_count;
    memcpy(pointers,M.pointers,sizeof(pointers[0])*(size_t)pointer_count);M.pointer_count=0;
    char *settings[MAX_SETTINGS];int setting_count=M.settings_out.count;
    memcpy(settings,M.settings_out.text,sizeof(settings[0])*(size_t)setting_count);M.settings_out.count=0;
    pthread_mutex_unlock(&M.lock);
    send_settings(c,settings,setting_count);
    for(int i=0;i<blob_count;i++){
        size_t cap=blobs[i].size+256;uint8_t *buffer=malloc(cap);
        if(buffer){conn_send(c,LINK_MSG_BLOB,buffer,encode_blob(&blobs[i],buffer,cap));free(buffer);}
        free(blobs[i].data);
    }
    if(vga){
        uint8_t *buffer=malloc(LINK_VGA_CAPTURE_MAX_BYTES);
        if(buffer){conn_send(c,LINK_MSG_VGA_CAPTURE,buffer,link_encode_vga(vga,buffer,LINK_VGA_CAPTURE_MAX_BYTES));free(buffer);}
        free(vga);
    }
    uint8_t small[LINK_SMALL_MAX_BYTES];
    for(int i=0;i<pointer_count;i++)conn_send(c,LINK_MSG_POINTER,small,link_encode_pointer(&pointers[i],small,sizeof(small)));
    /* Field sections are latest-wins: never queue one behind unsent data. */
    static RfidSlice slice;bool send_slice=false;
    pthread_mutex_lock(&M.lock);
    if(M.slice_dirty&&conn_backlog(c)<=STATE_BACKLOG_LIMIT){slice=M.slice;M.slice_dirty=false;send_slice=true;}
    pthread_mutex_unlock(&M.lock);
    if(send_slice){
        static uint8_t buffer[LINK_RFID_SLICE_MAX_BYTES];
        conn_send(c,LINK_MSG_RFID_SLICE,buffer,link_encode_rfid_slice(&slice,buffer,sizeof(buffer)));
    }
}
static void *master_thread(void *unused){
    (void)unused;uint64_t last_beacon=0,last_state=0,last_ping=0;bool force_state=false;
    for(;;){
        pthread_mutex_lock(&M.lock);bool stopping=M.stopping;pthread_mutex_unlock(&M.lock);
        if(stopping)break;
        struct pollfd fds[4];int count=0,slot[2]={-1,-1};
        fds[count++]=(struct pollfd){.fd=M.wake[0],.events=POLLIN};
        fds[count++]=(struct pollfd){.fd=M.listen_fd,.events=POLLIN};
        for(int i=0;i<2;i++)if(M.conns[i].fd>=0){slot[i]=count;fds[count++]=(struct pollfd){.fd=M.conns[i].fd,.events=(short)(POLLIN|(conn_backlog(&M.conns[i])?POLLOUT:0))};}
        poll(fds,(nfds_t)count,10);
        uint64_t now=link_now_us();wake_drain(M.wake);
        if(fds[1].revents&POLLIN)for(;;){
            struct sockaddr_in from;socklen_t size=sizeof(from);int fd=accept(M.listen_fd,(struct sockaddr*)&from,&size);
            if(fd<0)break;
            socket_options(fd);
            if(!link_allow_contains(&M.config.allow,ntohl(from.sin_addr.s_addr))){master_refuse(fd,&from,now);continue;}
            char address[64];snprintf(address,sizeof(address),"%s:%u",inet_ntoa(from.sin_addr),ntohs(from.sin_port));
            int index=M.client==0?1:0; /* the slot that is not the live secondary; an unfinished handshake there gives way */
            if(M.conns[index].fd>=0&&M.client<0&&M.conns[1-index].fd<0)index=1-index;
            conn_open(&M.conns[index],fd,address);
        }
        for(int i=0;i<2;i++)if(slot[i]>=0&&(fds[slot[i]].revents&(POLLIN|POLLHUP|POLLERR)))conn_read(&M.conns[i],master_message);
        if(M.config.discovery&&since(now,last_beacon)>=1000000u){last_beacon=now;master_beacon();}
        if(M.client>=0){
            Conn *c=&M.conns[M.client];
            pthread_mutex_lock(&M.lock);if(M.resync)force_state=true;pthread_mutex_unlock(&M.lock);
            master_send_reliable(c);master_send_state(c,now,&last_state,&force_state);
            if(since(now,last_ping)>=1000000u){
                uint8_t buffer[LINK_SMALL_MAX_BYTES];LinkPing ping={.id=++M.ping_id,.t0=now};last_ping=now;
                conn_send(c,LINK_MSG_PING,buffer,link_encode_ping(&ping,buffer,sizeof(buffer)));
            }
        }
        for(int i=0;i<2;i++){
            Conn *c=&M.conns[i];if(c->fd<0)continue;
            conn_flush(c);
            bool client=i==M.client;
            const char *reason=c->broken?"connection lost":client&&since(now,c->last_rx)>PEER_TIMEOUT_US?"no data for 3 s":
                !client&&c->closing&&(!conn_backlog(c)||since(now,c->opened)>HANDSHAKE_TIMEOUT_US)?"rejected":
                !client&&since(now,c->opened)>HANDSHAKE_TIMEOUT_US?"no HELLO":NULL;
            if(!reason)continue;
            if(client)master_drop_client(reason);else conn_close(c);
        }
        pthread_mutex_lock(&M.lock);
        M.info.up_seconds=M.client>=0?since(now,M.up_since)/1e6:0;
        M.info.idle_seconds=M.client>=0?since(now,M.conns[M.client].last_rx)/1e6:0;
        pthread_mutex_unlock(&M.lock);
    }
    if(M.client>=0){
        uint8_t buffer[16];conn_send(&M.conns[M.client],LINK_MSG_BYE,buffer,link_encode_u32(0,buffer,sizeof(buffer)));
        for(int i=0;i<20&&conn_backlog(&M.conns[M.client])&&!M.conns[M.client].broken;i++){conn_flush(&M.conns[M.client]);usleep(5000);}
    }
    for(int i=0;i<2;i++)conn_close(&M.conns[i]);
    M.client=-1;return NULL;
}
bool link_master_start(const LinkConfig *config){
    if(M.running)return true;
    signal(SIGPIPE,SIG_IGN);
    M.config=*config;M.session=random_id();host_name(M.host,sizeof(M.host));
    for(int i=0;i<2;i++)conn_init(&M.conns[i]);
    M.client=-1;M.stopping=false;memset(&M.info,0,sizeof(M.info));
    M.info.layout=config->layout;M.info.pointer_mode=config->pointer_mode;M.info.session=M.session;
    M.listen_fd=socket(AF_INET,SOCK_STREAM,0);
    if(M.listen_fd<0)return false;
    int one=1;setsockopt(M.listen_fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
    struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons((uint16_t)config->port)};
    address.sin_addr.s_addr=htonl(INADDR_ANY);
    if(config->bind_host[0]&&inet_pton(AF_INET,config->bind_host,&address.sin_addr)!=1){
        link_log("bind address %s is not a numeric IPv4 address",config->bind_host);close(M.listen_fd);M.listen_fd=-1;return false;
    }
    if(bind(M.listen_fd,(struct sockaddr*)&address,sizeof(address))||listen(M.listen_fd,4)){
        link_log("cannot listen on port %d: %s",config->port,strerror(errno));close(M.listen_fd);M.listen_fd=-1;return false;
    }
    fcntl(M.listen_fd,F_SETFL,fcntl(M.listen_fd,F_GETFL,0)|O_NONBLOCK);fcntl(M.listen_fd,F_SETFD,FD_CLOEXEC);
    if(config->discovery){
        M.beacon_fd=socket(AF_INET,SOCK_DGRAM,0);
        if(M.beacon_fd>=0){setsockopt(M.beacon_fd,SOL_SOCKET,SO_BROADCAST,&one,sizeof(one));fcntl(M.beacon_fd,F_SETFD,FD_CLOEXEC);}
    }
    pthread_mutex_init(&M.lock,NULL);wake_pipe(M.wake);
    if(pthread_create(&M.thread,NULL,master_thread,NULL)){close(M.listen_fd);M.listen_fd=-1;return false;}
    M.running=true;
    char range[32];link_allow_format(&config->allow,range,sizeof(range));
    link_log("master listening on %s:%d, session %016llx, %d STATE/s, discovery %s, allow %s%s",config->bind_host[0]?config->bind_host:"*",
        config->port,(unsigned long long)M.session,config->state_hz,config->discovery?"on":"off",range,
        config->allow.limited&&config->allow.loopback?" and this machine":"");
    return true;
}
/* The talk's second display (LabSecond): a switch of view or companion, a new epoch, a change of rate,
 * or a new clock base that moves the slide's clock by more than a frame of either CRT reaches it at
 * once. A loop may re-base the clock every frame without moving it: that alone is not urgent, so the
 * STATE rate stays at state_hz. */
#define SECOND_CLOCK_JUMP 0.02   /* seconds; a frame is 14.3 ms on the Pi 5's CRT, 16.7 ms on the Pi 3B+'s */
static bool second_changed(const LabSecond *s,const LabSecond *p,uint64_t now){
    if(s->view!=p->view||s->companion!=p->companion||s->epoch!=p->epoch||s->rate!=p->rate)return true;
    if(s->base_us==p->base_us&&s->base_seconds==p->base_seconds)return false;
    return fabs(link_second_time(s,now)-link_second_time(p,now))>SECOND_CLOCK_JUMP;
}
void link_master_publish(const LabSnapshot *s,uint32_t vga_capture,int vga_segment){
    if(!M.running)return;
    uint64_t now=link_now_us();bool urgent=false;
    pthread_mutex_lock(&M.lock);
    if(M.have_previous){
        const LabSnapshot *p=&M.previous;double wall=(now-M.previous_us)/1e6,rate=p->playback_rate>0?p->playback_rate:0;
        /* The master clamps a stalled frame to 50 ms of show time, so compare
         * with what a free-running display would have assumed in the meantime. */
        double advanced=s->phase==p->phase?s->phase_time-p->phase_time:s->phase==p->phase+1?s->phase_time:1e9;
        bool continuous=s->game_turn==p->game_turn&&s->navigation_generation==p->navigation_generation&&
            advanced>-1e-6&&fabs(advanced-wall*rate)<=.12+.06*rate;
        if(!continuous){M.epoch++;urgent=true;}
        if(s->paused!=p->paused||s->search_waiting!=p->search_waiting||s->phase!=p->phase||s->manual_layer!=p->manual_layer||
           s->resume_generation!=p->resume_generation||s->playback_rate!=p->playback_rate||M.meta.vga_capture!=vga_capture||
           second_changed(&s->second,&p->second,now))urgent=true;
    }
    M.previous=*s;M.previous_us=now;M.have_previous=true;
    M.state=*s;M.state_us=now;M.meta.vga_capture=vga_capture;M.meta.vga_segment=vga_segment;M.have_state=M.dirty=true;
    if(urgent)M.urgent=true;
    pthread_mutex_unlock(&M.lock);
    if(urgent)wake_signal(M.wake);
}
void link_master_show(const LinkShow *show){
    if(!M.running)return;
    pthread_mutex_lock(&M.lock);
    const LinkShow *p=&M.meta.show;
    bool changed=show->active!=p->active||show->epoch!=p->epoch||show->base_us!=p->base_us||show->rate!=p->rate||
        show->base_seconds!=p->base_seconds||show->video_start!=p->video_start||show->video_end!=p->video_end;
    M.meta.show=*show;
    if(changed){M.urgent=true;M.dirty=true;}
    pthread_mutex_unlock(&M.lock);
    if(changed)wake_signal(M.wake);
}
uint32_t link_master_vga_capture(const LinkVgaCapture *capture){
    if(!M.running)return 0;
    LinkVgaCapture *copy=malloc(sizeof(*copy));if(!copy)return 0;
    *copy=*capture;
    pthread_mutex_lock(&M.lock);
    if(!++M.vga_id)M.vga_id=1;
    copy->id=M.vga_id;copy->session=M.session;free(M.vga);M.vga=copy;M.vga_dirty=true;uint32_t id=M.vga_id;
    pthread_mutex_unlock(&M.lock);
    wake_signal(M.wake);return id;
}
void link_master_rfid_slice(const RfidSlice *slice){
    if(!M.running||!slice->valid)return;
    pthread_mutex_lock(&M.lock);
    bool changed=!M.slice.valid||M.slice.physical_s!=slice->physical_s||M.slice.playback!=slice->playback||M.slice.wall_time!=slice->wall_time;
    if(changed&&M.info.phase==LINK_UP){M.slice=*slice;M.slice_dirty=true;}
    pthread_mutex_unlock(&M.lock);
    if(changed)wake_signal(M.wake);
}
unsigned link_master_commands(const LabSnapshot *current){
    if(!M.running)return 0;
    unsigned mask=0;int paused=current->paused;
    pthread_mutex_lock(&M.lock);
    for(int i=0;i<M.command_count;i++){
        const LinkCommand *c=&M.commands[i];
        if(c->kind==LINK_CMD_SET_PAUSED){if((c->a!=0)!=(paused!=0)){mask^=LAB_CMD_PAUSE;paused=!paused;}}
        else if(c->kind==LINK_CMD_NEXT_PHASE){if(c->a==current->phase)mask|=LAB_CMD_NEXT;} /* stale if the show already moved on */
        else if(c->kind==LINK_CMD_RESET)mask|=LAB_CMD_RESET;
        else if(c->kind==LINK_CMD_STEP)mask|=c->a<0?LAB_CMD_BACK:LAB_CMD_FORWARD;
        else if(c->kind==LINK_CMD_INSPECT)mask|=LAB_CMD_INSPECT;
        else if(c->kind==LINK_CMD_RESUME)mask|=LAB_CMD_RESUME;
    }
    M.command_count=0;
    pthread_mutex_unlock(&M.lock);
    return mask;
}
int link_master_take_input(LinkInput *out,int max){
    if(!M.running)return 0;
    pthread_mutex_lock(&M.lock);
    int count=M.input_count<max?M.input_count:max;
    memcpy(out,M.inputs,sizeof(out[0])*(size_t)count);
    memmove(M.inputs,M.inputs+count,sizeof(M.inputs[0])*(size_t)(M.input_count-count));M.input_count-=count;
    pthread_mutex_unlock(&M.lock);
    return count;
}
void link_master_send_pointer(const LinkPointer *pointer){
    if(!M.running)return;
    pthread_mutex_lock(&M.lock);
    if(M.info.phase==LINK_UP){
        if(M.pointer_count==MAX_POINTERS){memmove(M.pointers,M.pointers+1,sizeof(M.pointers[0])*(MAX_POINTERS-1));M.pointer_count--;}
        M.pointers[M.pointer_count++]=*pointer;
    }
    pthread_mutex_unlock(&M.lock);
    wake_signal(M.wake);
}
void link_master_blob(int kind,const char *name,const void *data,size_t size){
    if(size>LINK_BLOB_MAX_BYTES){link_log("blob %s is %zu bytes; limit %u",name,size,LINK_BLOB_MAX_BYTES);return;}
    uint8_t *copy=malloc(size?size:1);if(!copy)return;
    memcpy(copy,data,size);
    pthread_mutex_lock(&M.lock);
    int at=-1;for(int i=0;i<M.blob_count;i++)if(M.blobs[i].kind==kind)at=i;
    if(at<0&&M.blob_count<MAX_BLOBS)at=M.blob_count++;
    if(at>=0){free(M.blobs[at].data);M.blobs[at]=(LinkBlob){.kind=(uint16_t)kind,.size=(uint32_t)size,.data=copy};snprintf(M.blobs[at].name,sizeof(M.blobs[at].name),"%s",name);M.resync=true;}
    else free(copy);
    pthread_mutex_unlock(&M.lock);
}
void link_master_setting(const char *text){
    if(!M.running||!text)return;
    pthread_mutex_lock(&M.lock);bool up=M.info.phase==LINK_UP;if(up)ring_push(&M.settings_out,text);pthread_mutex_unlock(&M.lock);
    if(up)wake_signal(M.wake);
}
bool link_master_take_setting(char *out,size_t size){
    if(!M.running)return false;
    pthread_mutex_lock(&M.lock);bool have=ring_pop(&M.settings_in,out,size);pthread_mutex_unlock(&M.lock);
    return have;
}
void link_master_info(LinkInfo *info){
    memset(info,0,sizeof(*info));if(!M.running){snprintf(info->text,sizeof(info->text),"LINK OFF");return;}
    pthread_mutex_lock(&M.lock);*info=M.info;pthread_mutex_unlock(&M.lock);
    if(info->phase==LINK_UP)snprintf(info->text,sizeof(info->text),"SECONDARY %s / %s / %.1f ms",info->peer_ready?"READY":"LOADING",info->peer_host,info->rtt_ms);
    else snprintf(info->text,sizeof(info->text),"SECONDARY OFFLINE / listening on port %d%s%s",M.config.port,info->reason[0]?" / ":"",info->reason);
    if(info->oversize)snprintf(info->text,sizeof(info->text),"LINK ERROR / %u STATE messages too large to send (LINK_STATE_MAX_BYTES)",info->oversize);
}
void link_master_stop(void){
    if(!M.running)return;
    pthread_mutex_lock(&M.lock);M.stopping=true;pthread_mutex_unlock(&M.lock);
    wake_signal(M.wake);pthread_join(M.thread,NULL);
    if(M.listen_fd>=0)close(M.listen_fd);if(M.beacon_fd>=0)close(M.beacon_fd);
    for(int i=0;i<2;i++)if(M.wake[i]>=0)close(M.wake[i]);
    free(M.vga);M.vga=NULL;for(int i=0;i<M.blob_count;i++)free(M.blobs[i].data);
    ring_clear(&M.settings_out);ring_clear(&M.settings_in);
    M.blob_count=0;M.listen_fd=M.beacon_fd=-1;M.wake[0]=M.wake[1]=-1;
    M.have_state=M.have_previous=M.dirty=M.urgent=M.resync=false;M.command_count=M.input_count=M.pointer_count=0;
    pthread_mutex_destroy(&M.lock);M.running=false;link_log("master link stopped");
}

/* ------------------------------------------------------------- secondary */
#define CLOCK_SAMPLES 8
typedef struct { LinkCommand command; uint64_t issued; bool sent; } PendingCommand;
static struct {
    bool running,stopping;
    pthread_t thread;pthread_mutex_t lock;int wake[2];
    LinkConfig config;uint64_t instance;char host[64];
    Conn conn;int discover_fd;
    LinkPhase phase;uint64_t phase_since,next_attempt,backoff_us,up_since;
    struct sockaddr_in target;bool have_target;
    struct { int64_t offset; uint64_t rtt; } samples[CLOCK_SAMPLES];int sample_count,sample_at;
    uint32_t ping_id;uint64_t last_ping;
    /* shared, under lock */
    int64_t offset_us;
    LabSnapshot in_state;LinkStateMeta in_meta;bool in_new;uint64_t last_state_us;
    LinkVgaCapture *in_vga,*app_vga;
    RfidSlice in_slice;bool in_slice_new;
    LinkPointer pointers[MAX_POINTERS];int pointer_count;
    LinkBlob blobs[MAX_BLOBS];int blob_count;
    PendingCommand pending[MAX_COMMANDS];int pending_count;uint32_t command_seq;
    LinkInput inputs[MAX_INPUTS];int input_count;uint32_t input_seq;
    LinkStatus status;bool status_dirty,ready,ready_dirty,want_resync;
    SettingRing settings_out,settings_in;
    LinkInfo info;
    /* render thread only */
    LinkPlayback playback;
} S={.discover_fd=-1,.wake={-1,-1},.conn={.fd=-1}};

static void secondary_set_phase(LinkPhase phase,const char *reason){
    pthread_mutex_lock(&S.lock);
    if(S.phase==LINK_UP&&phase!=LINK_UP)S.info.drops++;
    S.phase=phase;S.info.phase=phase;S.phase_since=link_now_us();
    if(reason)snprintf(S.info.reason,sizeof(S.info.reason),"%s",reason);
    if(phase!=LINK_UP){S.info.peer_ready=false;S.pointer_count=0;ring_clear(&S.settings_out);}
    pthread_mutex_unlock(&S.lock);
}
static void secondary_disconnect(const char *reason,uint64_t retry_us){
    if(S.conn.fd>=0)link_log("link to master closed: %s",reason);
    conn_close(&S.conn);secondary_set_phase(LINK_DOWN,reason);
    S.next_attempt=link_now_us()+retry_us;
}
static void secondary_clock(const LinkPing *pong,uint64_t now){
    uint64_t rtt=(now-pong->t0)-(pong->t2-pong->t1);
    int64_t offset=((int64_t)(pong->t1-pong->t0)+(int64_t)(pong->t2-now))/2;
    S.samples[S.sample_at].offset=offset;S.samples[S.sample_at].rtt=rtt;
    S.sample_at=(S.sample_at+1)%CLOCK_SAMPLES;if(S.sample_count<CLOCK_SAMPLES)S.sample_count++;
    int best=0;for(int i=1;i<S.sample_count;i++)if(S.samples[i].rtt<S.samples[best].rtt)best=i;
    pthread_mutex_lock(&S.lock);S.offset_us=S.samples[best].offset;S.info.rtt_ms=rtt/1000.0;pthread_mutex_unlock(&S.lock);
}
static void secondary_message(Conn *c,uint16_t type,const uint8_t *payload,size_t length){
    uint8_t buffer[LINK_SMALL_MAX_BYTES];uint64_t now=link_now_us();
    if(type==LINK_MSG_WELCOME){
        LinkWelcome welcome;
        if(!link_decode_welcome(payload,length,&welcome)||welcome.major!=LINK_PROTO_MAJOR||welcome.schema!=LAB_SNAPSHOT_VERSION){
            secondary_disconnect("master sent an incompatible WELCOME",5000000u);return;
        }
        pthread_mutex_lock(&S.lock);
        bool new_session=S.info.session!=welcome.session;
        S.info.session=welcome.session;S.info.caps=welcome.caps;S.info.layout=welcome.layout;S.info.pointer_mode=welcome.pointer_mode;
        S.info.peer_w=welcome.width;S.info.peer_h=welcome.height;S.info.peer_hz=welcome.refresh_hz;S.info.connects++;S.info.reason[0]=0;
        snprintf(S.info.peer_host,sizeof(S.info.peer_host),"%s",welcome.host);snprintf(S.info.peer_build,sizeof(S.info.peer_build),"%s",welcome.build);
        snprintf(S.info.peer_address,sizeof(S.info.peer_address),"%s",c->address);
        if(new_session){S.sample_count=S.sample_at=0;S.offset_us=(int64_t)welcome.master_us-(int64_t)now;}
        /* A command the master may not have seen is repeated once if it is recent;
         * the master applies each sequence number at most once. */
        int kept=0;
        for(int i=0;i<S.pending_count;i++)if(since(now,S.pending[i].issued)<=COMMAND_RESEND_US){S.pending[kept]=S.pending[i];S.pending[kept++].sent=false;}
        S.pending_count=kept;S.ready_dirty=true;S.status_dirty=true;S.input_count=0;
        pthread_mutex_unlock(&S.lock);
        S.backoff_us=250000u;S.last_ping=0;S.up_since=now;secondary_set_phase(LINK_UP,NULL);
        link_log("connected to master %s (%s, %s, protocol %u.%u, caps %#x, session %016llx)",c->address,welcome.host,welcome.build,
            welcome.major,welcome.minor,welcome.caps,(unsigned long long)welcome.session);
    }else if(type==LINK_MSG_REJECT){
        LinkReject reject;if(!link_decode_reject(payload,length,&reject))snprintf(reject.reason,sizeof(reject.reason),"Rejected by master");
        link_log("master refused the connection: %s",reject.reason);
        conn_close(&S.conn);secondary_set_phase(LINK_REJECTED,reject.reason);S.next_attempt=now+5000000u;
    }else if(S.phase!=LINK_UP){
        return;
    }else if(type==LINK_MSG_STATE){
        static LabSnapshot state;LinkStateMeta meta;
        if(!link_decode_state(payload,length,&meta,&state)){pthread_mutex_lock(&S.lock);S.want_resync=true;pthread_mutex_unlock(&S.lock);return;}
        pthread_mutex_lock(&S.lock);
        S.in_state=state;S.in_meta=meta;S.in_new=true;S.last_state_us=now;S.info.states++;
        pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_VGA_CAPTURE){
        LinkVgaCapture *capture=malloc(sizeof(*capture));
        if(!capture)return;
        if(!link_decode_vga(payload,length,capture)){free(capture);return;}
        pthread_mutex_lock(&S.lock);free(S.in_vga);S.in_vga=capture;pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_RFID_SLICE){
        static RfidSlice slice;if(!link_decode_rfid_slice(payload,length,&slice))return;
        pthread_mutex_lock(&S.lock);S.in_slice=slice;S.in_slice_new=true;pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_POINTER){
        LinkPointer pointer;if(!link_decode_pointer(payload,length,&pointer))return;
        pthread_mutex_lock(&S.lock);
        if(S.pointer_count==MAX_POINTERS){memmove(S.pointers,S.pointers+1,sizeof(S.pointers[0])*(MAX_POINTERS-1));S.pointer_count--;}
        S.pointers[S.pointer_count++]=pointer;
        pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_COMMAND_ACK){
        uint32_t ack;if(!link_decode_u32(payload,length,&ack))return;
        pthread_mutex_lock(&S.lock);
        int kept=0;for(int i=0;i<S.pending_count;i++)if((int32_t)(S.pending[i].command.seq-ack)>0)S.pending[kept++]=S.pending[i];
        S.pending_count=kept;
        pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_PING){
        LinkPing ping;if(!link_decode_ping(payload,length,&ping))return;
        ping.t1=c->last_rx;ping.t2=link_now_us();conn_send(c,LINK_MSG_PONG,buffer,link_encode_ping(&ping,buffer,sizeof(buffer)));
    }else if(type==LINK_MSG_PONG){
        LinkPing pong;if(link_decode_ping(payload,length,&pong)&&pong.id==S.ping_id)secondary_clock(&pong,now);
    }else if(type==LINK_MSG_BLOB){
        LinkBlob blob;if(!decode_blob(payload,length,&blob))return;
        pthread_mutex_lock(&S.lock);
        if(S.blob_count<MAX_BLOBS)S.blobs[S.blob_count++]=blob;else free(blob.data);
        pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_SETTING){
        static char text[LINK_SETTING_MAX_BYTES];if(!link_decode_setting(payload,length,text,sizeof(text)))return;
        pthread_mutex_lock(&S.lock);ring_push(&S.settings_in,text);pthread_mutex_unlock(&S.lock);
    }else if(type==LINK_MSG_BYE)secondary_disconnect("master stopped",500000u);
}
static bool secondary_resolve(void){
    if(!S.config.master_host[0])return S.have_target;
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*found=NULL;char port[16];snprintf(port,sizeof(port),"%d",S.config.port);
    if(getaddrinfo(S.config.master_host,port,&hints,&found)||!found)return false;
    memcpy(&S.target,found->ai_addr,sizeof(S.target));freeaddrinfo(found);S.have_target=true;return true;
}
static void secondary_listen_beacon(void){
    if(S.discover_fd<0)return;
    for(;;){
        uint8_t packet[256];struct sockaddr_in from;socklen_t size=sizeof(from);
        ssize_t n=recvfrom(S.discover_fd,packet,sizeof(packet),0,(struct sockaddr*)&from,&size);
        if(n<=0)return;
        LinkReader r;lr_init(&r,packet,(size_t)n);
        uint32_t magic=lr_u32(&r);uint16_t major=lr_u16(&r);lr_u16(&r);uint16_t port=lr_u16(&r);
        if(r.error||magic!=BEACON_MAGIC||major!=LINK_PROTO_MAJOR||S.config.master_host[0])continue;
        if(!S.have_target||S.target.sin_addr.s_addr!=from.sin_addr.s_addr||S.target.sin_port!=htons(port)){
            S.target=(struct sockaddr_in){.sin_family=AF_INET,.sin_port=htons(port),.sin_addr=from.sin_addr};S.have_target=true;
            link_log("found master beacon at %s:%u",inet_ntoa(from.sin_addr),port);
        }
    }
}
static void secondary_connect(uint64_t now){
    if(!secondary_resolve()){S.next_attempt=now+1000000u;return;}
    int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0){S.next_attempt=now+1000000u;return;}
    socket_options(fd);
    char address[64];snprintf(address,sizeof(address),"%s:%u",inet_ntoa(S.target.sin_addr),ntohs(S.target.sin_port));
    if(connect(fd,(struct sockaddr*)&S.target,sizeof(S.target))&&errno!=EINPROGRESS){
        close(fd);S.next_attempt=now+S.backoff_us;if(S.backoff_us<2000000u)S.backoff_us*=2;
        if(!S.config.master_host[0])S.have_target=false;
        return;
    }
    if(!conn_open(&S.conn,fd,address))return;
    secondary_set_phase(LINK_CONNECTING,NULL);
}
static void secondary_send_queued(Conn *c,uint64_t now){
    uint8_t buffer[LINK_SMALL_MAX_BYTES];
    pthread_mutex_lock(&S.lock);
    LinkCommand commands[MAX_COMMANDS];int command_count=0;
    for(int i=0;i<S.pending_count;i++)if(!S.pending[i].sent){S.pending[i].sent=true;commands[command_count++]=S.pending[i].command;}
    LinkInput inputs[MAX_INPUTS];int input_count=S.input_count;memcpy(inputs,S.inputs,sizeof(inputs[0])*(size_t)input_count);S.input_count=0;
    bool send_ready=S.ready_dirty,ready=S.ready,send_status=S.status_dirty,resync=S.want_resync;LinkStatus status=S.status;
    S.ready_dirty=S.status_dirty=S.want_resync=false;
    char *settings[MAX_SETTINGS];int setting_count=S.settings_out.count;
    memcpy(settings,S.settings_out.text,sizeof(settings[0])*(size_t)setting_count);S.settings_out.count=0;
    pthread_mutex_unlock(&S.lock);
    send_settings(c,settings,setting_count);
    for(int i=0;i<command_count;i++)conn_send(c,LINK_MSG_COMMAND,buffer,link_encode_command(&commands[i],buffer,sizeof(buffer)));
    for(int i=0;i<input_count;i++)conn_send(c,LINK_MSG_INPUT,buffer,link_encode_input(&inputs[i],buffer,sizeof(buffer)));
    if(send_ready)conn_send(c,LINK_MSG_READY,buffer,link_encode_u32(ready,buffer,sizeof(buffer)));
    if(send_status)conn_send(c,LINK_MSG_STATUS,buffer,link_encode_status(&status,buffer,sizeof(buffer)));
    if(resync)conn_send(c,LINK_MSG_RESYNC,buffer,link_encode_u32(0,buffer,sizeof(buffer)));
    uint64_t interval=since(now,S.up_since)<2000000u?200000u:1000000u; /* settle the clock quickly, then idle */
    if(since(now,S.last_ping)>=interval){
        LinkPing ping={.id=++S.ping_id,.t0=now};S.last_ping=now;
        conn_send(c,LINK_MSG_PING,buffer,link_encode_ping(&ping,buffer,sizeof(buffer)));
    }
}
static void *secondary_thread(void *unused){
    (void)unused;
    for(;;){
        pthread_mutex_lock(&S.lock);bool stopping=S.stopping;pthread_mutex_unlock(&S.lock);
        if(stopping)break;
        struct pollfd fds[3];int count=0,conn_slot=-1,beacon_slot=-1;
        fds[count++]=(struct pollfd){.fd=S.wake[0],.events=POLLIN};
        if(S.discover_fd>=0){beacon_slot=count;fds[count++]=(struct pollfd){.fd=S.discover_fd,.events=POLLIN};}
        if(S.conn.fd>=0){
            conn_slot=count;short events=S.phase==LINK_CONNECTING?POLLOUT:(short)(POLLIN|(conn_backlog(&S.conn)?POLLOUT:0));
            fds[count++]=(struct pollfd){.fd=S.conn.fd,.events=events};
        }
        poll(fds,(nfds_t)count,10);
        uint64_t now=link_now_us();wake_drain(S.wake);
        if(beacon_slot>=0&&(fds[beacon_slot].revents&POLLIN))secondary_listen_beacon();
        if(S.conn.fd<0){
            if(now>=S.next_attempt&&(S.config.master_host[0]||S.have_target))secondary_connect(now);
            continue;
        }
        Conn *c=&S.conn;
        if(S.phase==LINK_CONNECTING){
            if(conn_slot>=0&&(fds[conn_slot].revents&(POLLOUT|POLLERR|POLLHUP))){
                int error=0;socklen_t size=sizeof(error);getsockopt(c->fd,SOL_SOCKET,SO_ERROR,&error,&size);
                if(error){
                    conn_close(c);secondary_set_phase(LINK_DOWN,"master not reachable");
                    S.next_attempt=now+S.backoff_us;if(S.backoff_us<2000000u)S.backoff_us*=2;
                    if(!S.config.master_host[0])S.have_target=false; /* wait for a fresh beacon */
                    continue;
                }
                LinkHello hello={.major=LINK_PROTO_MAJOR,.minor=LINK_PROTO_MINOR,.role=LINK_ROLE_SECONDARY,.schema=LAB_SNAPSHOT_VERSION,
                    .caps=LINK_CAPS_PHASE2,.instance=S.instance,.width=(uint16_t)S.config.display_w,.height=(uint16_t)S.config.display_h,.refresh_hz=S.config.refresh_hz};
                snprintf(hello.build,sizeof(hello.build),"%s",S.config.build);snprintf(hello.host,sizeof(hello.host),"%s",S.host);
                uint8_t buffer[LINK_SMALL_MAX_BYTES];conn_send(c,LINK_MSG_HELLO,buffer,link_encode_hello(&hello,buffer,sizeof(buffer)));
                c->last_rx=now;secondary_set_phase(LINK_HANDSHAKE,NULL);
            }else if(since(now,c->opened)>HANDSHAKE_TIMEOUT_US){
                secondary_disconnect("connection attempt timed out",S.backoff_us);if(S.backoff_us<2000000u)S.backoff_us*=2;
                if(!S.config.master_host[0])S.have_target=false;
                continue;
            }
        }else if(conn_slot>=0&&(fds[conn_slot].revents&(POLLIN|POLLHUP|POLLERR)))conn_read(c,secondary_message);
        if(S.conn.fd<0)continue; /* closed by a handler */
        if(S.phase==LINK_UP)secondary_send_queued(c,now);
        conn_flush(c);
        if(c->broken)secondary_disconnect("connection lost",250000u);
        else if(S.phase!=LINK_CONNECTING&&since(now,c->last_rx)>PEER_TIMEOUT_US)secondary_disconnect(S.phase==LINK_UP?"no data from master for 3 s":"master did not answer HELLO",500000u);
    }
    if(S.conn.fd>=0&&S.phase==LINK_UP){
        uint8_t buffer[16];conn_send(&S.conn,LINK_MSG_BYE,buffer,link_encode_u32(0,buffer,sizeof(buffer)));
        for(int i=0;i<20&&conn_backlog(&S.conn)&&!S.conn.broken;i++){conn_flush(&S.conn);usleep(5000);}
    }
    conn_close(&S.conn);return NULL;
}
bool link_secondary_start(const LinkConfig *config){
    if(S.running)return true;
    signal(SIGPIPE,SIG_IGN);
    S.config=*config;S.instance=random_id();host_name(S.host,sizeof(S.host));conn_init(&S.conn);
    S.stopping=false;S.phase=LINK_DOWN;S.backoff_us=250000u;S.next_attempt=0;S.have_target=false;S.sample_count=S.sample_at=0;
    memset(&S.info,0,sizeof(S.info));link_playback_reset(&S.playback);
    if(config->discovery&&!config->master_host[0]){
        S.discover_fd=socket(AF_INET,SOCK_DGRAM,0);
        if(S.discover_fd>=0){
            int one=1;setsockopt(S.discover_fd,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
#ifdef SO_REUSEPORT
            setsockopt(S.discover_fd,SOL_SOCKET,SO_REUSEPORT,&one,sizeof(one));
#endif
            struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons((uint16_t)config->port)};address.sin_addr.s_addr=htonl(INADDR_ANY);
            if(bind(S.discover_fd,(struct sockaddr*)&address,sizeof(address))){
                link_log("cannot listen for master beacons on UDP %d: %s",config->port,strerror(errno));close(S.discover_fd);S.discover_fd=-1;
            }else{fcntl(S.discover_fd,F_SETFL,fcntl(S.discover_fd,F_GETFL,0)|O_NONBLOCK);fcntl(S.discover_fd,F_SETFD,FD_CLOEXEC);}
        }
    }
    pthread_mutex_init(&S.lock,NULL);wake_pipe(S.wake);
    if(pthread_create(&S.thread,NULL,secondary_thread,NULL))return false;
    S.running=true;
    link_log("secondary link started: master %s, port %d",config->master_host[0]?config->master_host:"by beacon",config->port);
    return true;
}
LinkFrame link_secondary_frame(double dt,LabSnapshot *out){
    LinkFrame frame={0};
    if(!S.running){memset(out,0,sizeof(*out));return frame;}
    uint64_t now=link_now_us();
    pthread_mutex_lock(&S.lock);
    if(S.in_new){link_playback_accept(&S.playback,&S.in_state,&S.in_meta);S.in_new=false;}
    if(S.in_vga){free(S.app_vga);S.app_vga=S.in_vga;S.in_vga=NULL;}
    int64_t offset=S.offset_us;frame.connected=S.phase==LINK_UP;
    frame.state_age=S.playback.have?since(now,S.last_state_us)/1e6:0;
    pthread_mutex_unlock(&S.lock);
    frame.have_state=S.playback.have;frame.stale=!frame.connected||frame.state_age>1.0;
    frame.master_us=(uint64_t)((int64_t)now+offset);
    link_playback_sample(&S.playback,frame.master_us,dt,out);
    frame.vga_capture=S.playback.meta.vga_capture;frame.vga_segment=S.playback.meta.vga_segment;
    frame.show=S.playback.meta.show;
    return frame;
}
const LinkVgaCapture *link_secondary_vga(uint32_t id){
    return S.running&&id&&S.app_vga&&S.app_vga->id==id&&S.app_vga->session==S.playback.meta.session?S.app_vga:NULL;
}
bool link_secondary_take_rfid_slice(RfidSlice *out){
    if(!S.running)return false;
    pthread_mutex_lock(&S.lock);
    bool fresh=S.in_slice_new;
    if(fresh){*out=S.in_slice;S.in_slice_new=false;}
    pthread_mutex_unlock(&S.lock);
    return fresh;
}
void link_secondary_command(int kind,int a){
    if(!S.running)return;
    pthread_mutex_lock(&S.lock);
    if(S.pending_count==MAX_COMMANDS){memmove(S.pending,S.pending+1,sizeof(S.pending[0])*(MAX_COMMANDS-1));S.pending_count--;}
    S.pending[S.pending_count++]=(PendingCommand){.command={.instance=S.instance,.seq=++S.command_seq,.state_seq=S.playback.meta.seq,.kind=(uint16_t)kind,.a=a},.issued=link_now_us()};
    S.info.commands++;
    pthread_mutex_unlock(&S.lock);
    wake_signal(S.wake);
}
void link_secondary_input(const LinkInput *input){
    if(!S.running)return;
    pthread_mutex_lock(&S.lock);
    if(S.phase==LINK_UP){
        LinkInput next=*input;next.seq=++S.input_seq;
        if(S.input_count==MAX_INPUTS){memmove(S.inputs,S.inputs+1,sizeof(S.inputs[0])*(MAX_INPUTS-1));S.input_count--;}
        S.inputs[S.input_count++]=next;
    }
    pthread_mutex_unlock(&S.lock);
    wake_signal(S.wake);
}
int link_secondary_take_pointer(LinkPointer *out,int max){
    if(!S.running)return 0;
    pthread_mutex_lock(&S.lock);
    int count=S.pointer_count<max?S.pointer_count:max;
    memcpy(out,S.pointers,sizeof(out[0])*(size_t)count);
    memmove(S.pointers,S.pointers+count,sizeof(S.pointers[0])*(size_t)(S.pointer_count-count));S.pointer_count-=count;
    pthread_mutex_unlock(&S.lock);
    return count;
}
bool link_secondary_take_blob(LinkBlob *blob){
    if(!S.running)return false;
    pthread_mutex_lock(&S.lock);
    bool have=S.blob_count>0;
    if(have){*blob=S.blobs[0];memmove(S.blobs,S.blobs+1,sizeof(S.blobs[0])*(size_t)(--S.blob_count));}
    pthread_mutex_unlock(&S.lock);
    return have;
}
void link_secondary_set_ready(bool ready){
    if(!S.running)return;
    pthread_mutex_lock(&S.lock);if(S.ready!=ready){S.ready=ready;S.ready_dirty=true;}pthread_mutex_unlock(&S.lock);
    wake_signal(S.wake);
}
void link_secondary_report(const LinkStatus *status){
    if(!S.running)return;
    pthread_mutex_lock(&S.lock);S.status=*status;S.status_dirty=true;pthread_mutex_unlock(&S.lock);
}
void link_secondary_setting(const char *text){
    if(!S.running||!text)return;
    pthread_mutex_lock(&S.lock);bool up=S.phase==LINK_UP;if(up)ring_push(&S.settings_out,text);pthread_mutex_unlock(&S.lock);
    if(up)wake_signal(S.wake);
}
bool link_secondary_take_setting(char *out,size_t size){
    if(!S.running)return false;
    pthread_mutex_lock(&S.lock);bool have=ring_pop(&S.settings_in,out,size);pthread_mutex_unlock(&S.lock);
    return have;
}
void link_secondary_info(LinkInfo *info){
    memset(info,0,sizeof(*info));if(!S.running){snprintf(info->text,sizeof(info->text),"LINK OFF");return;}
    uint64_t now=link_now_us();
    pthread_mutex_lock(&S.lock);*info=S.info;uint64_t phase_since=S.phase_since;bool have_target=S.have_target;pthread_mutex_unlock(&S.lock);
    info->up_seconds=info->phase==LINK_UP?since(now,S.up_since)/1e6:0;info->idle_seconds=since(now,phase_since)/1e6;
    const char *where=S.config.master_host[0]?S.config.master_host:have_target?info->peer_address[0]?info->peer_address:"beacon":"beacon";
    if(info->phase==LINK_UP)snprintf(info->text,sizeof(info->text),"MASTER %s / %.1f ms",info->peer_host,info->rtt_ms);
    else if(info->phase==LINK_REJECTED)snprintf(info->text,sizeof(info->text),"MASTER REFUSED: %s",info->reason);
    else if(info->phase==LINK_HANDSHAKE)snprintf(info->text,sizeof(info->text),"HANDSHAKE WITH MASTER %s",where);
    else if(info->phase==LINK_CONNECTING)snprintf(info->text,sizeof(info->text),"CONNECTING TO MASTER %s",where);
    else if(!S.config.master_host[0]&&!have_target)snprintf(info->text,sizeof(info->text),"WAITING FOR MASTER BEACON / UDP %d",S.config.port);
    else snprintf(info->text,sizeof(info->text),"WAITING FOR MASTER %s:%d%s%s",where,S.config.port,info->reason[0]?" / ":"",info->reason);
}
void link_secondary_stop(void){
    if(!S.running)return;
    pthread_mutex_lock(&S.lock);S.stopping=true;pthread_mutex_unlock(&S.lock);
    wake_signal(S.wake);pthread_join(S.thread,NULL);
    if(S.discover_fd>=0)close(S.discover_fd);
    for(int i=0;i<2;i++)if(S.wake[i]>=0)close(S.wake[i]);
    free(S.in_vga);free(S.app_vga);S.in_vga=S.app_vga=NULL;
    for(int i=0;i<S.blob_count;i++)free(S.blobs[i].data);
    ring_clear(&S.settings_out);ring_clear(&S.settings_in);
    S.blob_count=S.pending_count=S.input_count=S.pointer_count=0;S.in_new=false;S.discover_fd=-1;S.wake[0]=S.wake[1]=-1;
    pthread_mutex_destroy(&S.lock);S.running=false;link_log("secondary link stopped");
}

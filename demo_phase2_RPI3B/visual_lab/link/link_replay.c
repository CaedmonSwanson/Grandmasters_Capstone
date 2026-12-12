/* Record the master's side of the link once, then play it back to a secondary
 * display without the Pi 5: every view of the secondary can be measured or
 * checked repeatably, offline. A standalone tool (build/link_replay); it uses
 * only the message codec (link_proto.c), never the renderer.
 *
 *   link_replay record --master HOST [--port 45353] --out FILE [--seconds N]
 *       Connects as a secondary display would (HELLO, READY, answers pings)
 *       and stores every message the master sends with its arrival time.
 *       The master serves one secondary at a time: stop the real one first.
 *   link_replay serve --in FILE [--port 45360] [--bind 127.0.0.1]
 *                     [--start SECONDS | --show SHOW_TIME] [--loop] [--once]
 *       Acts as the master for one secondary at a time (the newest connection
 *       wins, as with the real master). Each connection is played from the
 *       chosen point with the recorded spacing: first the recorded inputs
 *       (BLOB), the scope capture and field section in effect at that point and
 *       the STATE, then everything after it. --start is seconds into the
 *       recording, --show the master's show time (the first STATE at or after
 *       it). Playback ends with the recording (--loop: starts again; --once:
 *       the tool exits after its first connection ends). --freeze holds that
 *       instant, paused, for captures that must match pixel for pixel. The
 *       secondary is pointed at it with --master 127.0.0.1 --port 45360.
 *       A recording made with another snapshot schema is refused with the
 *       reason: a display of this build could not draw one of its STATEs.
 *   link_replay info --in FILE
 *       What a recording holds: length, messages, its snapshot schema, and
 *       where each phase is.
 *
 * STATE and VGA_CAPTURE are sent as recorded except for the fields that tie
 * them to a master process: session (a new one per connection), sequence,
 * the master clock of each STATE (mapped onto this machine's clock with the
 * recorded spacing) and the timeline epoch (moved on at every loop). PING is
 * answered from this machine's clock, so the secondary's clock sync and
 * playback run exactly as with a master.
 *
 * File: "E453REC1", then records of u64 arrival_us | u16 type | u16 0 |
 * u32 length | payload, little-endian; payloads are the wire payloads. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "link_proto.h"
#include "link_wire.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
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
#define FILE_MAGIC "E453REC1"
#define RECORD_HEADER 16
#define REPLAY_PORT 45360

static volatile sig_atomic_t stop_requested;
static void on_signal(int sig){(void)sig;stop_requested=1;}
static uint64_t now_us(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000u+(uint64_t)t.tv_nsec/1000u;}
static uint64_t random_id(void){
    uint64_t value=0;FILE *f=fopen("/dev/urandom","rb");
    if(f){if(fread(&value,sizeof(value),1,f)!=1)value=0;fclose(f);}
    if(!value)value=now_us()*0x9E3779B97F4A7C15ull^(uint64_t)getpid();
    return value?value:1;
}
static const char *type_name(unsigned type){
    static const char *names[]={"?","HELLO","WELCOME","REJECT","READY","STATE","VGA_CAPTURE","COMMAND","COMMAND_ACK","PING","PONG",
        "INPUT","POINTER","STATUS","BYE","RESYNC","BLOB","RFID_SLICE"};
    return type<sizeof(names)/sizeof(*names)?names[type]:"UNKNOWN";
}
static const char *phase_name(int phase){return phase==LAB_PHASE_TREE?"tree":phase==LAB_PHASE_RFID?"rfid":phase==LAB_PHASE_SCAN?"scan":phase==LAB_PHASE_SYSTEM?"system":"?";}

/* ------------------------------------------------------------ connection */
typedef struct { int fd; uint8_t *rx; size_t len,cap; } Peer;
static bool send_all(int fd,const uint8_t *data,size_t length){
    while(length){
        ssize_t n=send(fd,data,length,SEND_FLAGS);
        if(n<0&&errno==EINTR)continue;
        if(n<=0)return false;
        data+=n;length-=(size_t)n;
    }
    return true;
}
static bool send_message(int fd,uint16_t type,const uint8_t *payload,size_t length){
    uint8_t header[LINK_HEADER_BYTES];link_encode_header(header,type,payload,(uint32_t)length);
    return send_all(fd,header,sizeof(header))&&(!length||send_all(fd,payload,length));
}
static void peer_open(Peer *p,int fd){
    p->fd=fd;p->len=0;if(!p->rx){p->cap=1u<<16;p->rx=malloc(p->cap);}
    int one=1;setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&one,sizeof(one));
#ifdef SO_NOSIGPIPE
    setsockopt(fd,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#endif
    struct timeval limit={2,0};setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof(limit));
}
static void peer_close(Peer *p){if(p->fd>=0)close(p->fd);p->fd=-1;p->len=0;}
typedef void (*Handler)(Peer *p,uint16_t type,const uint8_t *payload,uint32_t length,uint64_t at);
/* Reads what is waiting (non-blocking) and hands every complete message on.
 * False when the connection ended or the stream cannot be trusted. */
static bool peer_read(Peer *p,Handler handler){
    for(;;){
        if(p->len==p->cap){uint8_t *grown=realloc(p->rx,p->cap*2);if(!grown)return false;p->rx=grown;p->cap*=2;}
        ssize_t n=recv(p->fd,p->rx+p->len,p->cap-p->len,MSG_DONTWAIT);
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return true;
        if(n<=0)return false;
        p->len+=(size_t)n;uint64_t at=now_us();size_t used=0;
        while(p->len-used>=LINK_HEADER_BYTES){
            LinkHeader h;if(!link_decode_header(p->rx+used,&h))return false;
            size_t total=LINK_HEADER_BYTES+h.length;
            if(p->len-used<total){
                if(total>p->cap){uint8_t *grown=realloc(p->rx,total);if(!grown)return false;p->rx=grown;p->cap=total;}
                break;
            }
            const uint8_t *payload=p->rx+used+LINK_HEADER_BYTES;
            if(link_crc32(payload,h.length)!=h.crc)return false;
            handler(p,h.type,payload,h.length,at);
            if(p->fd<0)return false;
            used+=total;
        }
        if(used){memmove(p->rx,p->rx+used,p->len-used);p->len-=used;}
    }
}
static void answer_ping(Peer *p,const uint8_t *payload,uint32_t length,uint64_t at){
    LinkPing ping;uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(!link_decode_ping(payload,length,&ping))return;
    ping.t1=at;ping.t2=now_us();
    if(!send_message(p->fd,LINK_MSG_PONG,buffer,link_encode_ping(&ping,buffer,sizeof(buffer))))peer_close(p);
}

/* ---------------------------------------------------------------- record */
static struct { FILE *out; uint64_t start; unsigned counts[32]; bool welcomed,rejected,ended; double last_time,last_phase_time; int last_phase; } R;
static void record_write(uint64_t at,uint16_t type,const uint8_t *payload,uint32_t length){
    uint8_t header[RECORD_HEADER];LinkWriter w;lw_init(&w,header,sizeof(header));
    lw_u64(&w,at-R.start);lw_u16(&w,type);lw_u16(&w,0);lw_u32(&w,length);
    if(fwrite(header,1,sizeof(header),R.out)!=sizeof(header)||(length&&fwrite(payload,1,length,R.out)!=length)){
        fprintf(stderr,"record: write failed: %s\n",strerror(errno));stop_requested=1;
    }
    R.counts[type<32?type:0]++;
}
static void record_message(Peer *p,uint16_t type,const uint8_t *payload,uint32_t length,uint64_t at){
    uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(type==LINK_MSG_PING){answer_ping(p,payload,length,at);return;}
    if(type==LINK_MSG_PONG||type==LINK_MSG_COMMAND_ACK||type==LINK_MSG_POINTER)return;
    if(type==LINK_MSG_REJECT){
        LinkReject reject;if(!link_decode_reject(payload,length,&reject))snprintf(reject.reason,sizeof(reject.reason),"(unreadable)");
        fprintf(stderr,"record: the master refused the connection: %s\n",reject.reason);R.rejected=true;peer_close(p);return;
    }
    if(type==LINK_MSG_BYE){printf("record: the master said goodbye.\n");R.ended=true;}
    record_write(at,type,payload,length);
    if(type==LINK_MSG_WELCOME){
        LinkWelcome welcome;
        if(link_decode_welcome(payload,length,&welcome))printf("record: connected to %s (%s), session %016llx, %u STATE/s\n",
            welcome.host,welcome.build,(unsigned long long)welcome.session,welcome.state_hz);
        R.welcomed=true;
        if(!send_message(p->fd,LINK_MSG_READY,buffer,link_encode_u32(1,buffer,sizeof(buffer))))peer_close(p);
    }else if(type==LINK_MSG_STATE){
        static LabSnapshot s;LinkStateMeta meta;
        if(link_decode_state(payload,length,&meta,&s)){R.last_time=s.time;R.last_phase=s.phase;R.last_phase_time=s.phase_time;}
    }
}
static int connect_to(const char *host,int port,bool quiet){
    struct addrinfo hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM},*found=NULL;char service[16];snprintf(service,sizeof(service),"%d",port);
    if(getaddrinfo(host,service,&hints,&found)||!found){if(!quiet)fprintf(stderr,"Cannot resolve %s\n",host);return -1;}
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0||connect(fd,found->ai_addr,found->ai_addrlen)){if(!quiet)fprintf(stderr,"Cannot connect to %s:%d: %s\n",host,port,strerror(errno));if(fd>=0)close(fd);fd=-1;}
    freeaddrinfo(found);return fd;
}
static int record(const char *host,int port,const char *path,double seconds,double wait){
    R.out=fopen(path,"wb");if(!R.out){fprintf(stderr,"Cannot write %s\n",path);return 1;}
    fwrite(FILE_MAGIC,1,8,R.out);
    /* --wait: the master may still be starting; keep trying that long. */
    Peer p={.fd=-1};int fd=connect_to(host,port,wait>0);
    for(uint64_t give_up=now_us()+(uint64_t)(wait*1e6);fd<0&&!stop_requested&&now_us()<give_up;)
        {usleep(500000);fd=connect_to(host,port,now_us()<give_up);}
    if(fd<0){fclose(R.out);return 1;}
    peer_open(&p,fd);R.start=now_us();R.last_phase=-1;
    char host_name[64]="link_replay";gethostname(host_name,sizeof(host_name));host_name[sizeof(host_name)-1]=0;
    LinkHello hello={.major=LINK_PROTO_MAJOR,.minor=LINK_PROTO_MINOR,.role=LINK_ROLE_SECONDARY,.schema=LAB_SNAPSHOT_VERSION,
        .caps=LINK_CAPS_PHASE2,.instance=random_id(),.width=1024,.height=768,.refresh_hz=60};
    snprintf(hello.build,sizeof(hello.build),"link_replay record");snprintf(hello.host,sizeof(hello.host),"%s",host_name);
    uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(!send_message(p.fd,LINK_MSG_HELLO,buffer,link_encode_hello(&hello,buffer,sizeof(buffer)))){fprintf(stderr,"record: HELLO not sent\n");return 1;}
    uint64_t last_ping=0,last_report=R.start,last_flush=R.start;uint32_t ping_id=0;
    printf("record: %s:%d -> %s%s\n",host,port,path,seconds>0?"":" (until interrupted)");
    while(!stop_requested&&p.fd>=0&&!R.ended){
        struct pollfd poller={.fd=p.fd,.events=POLLIN};poll(&poller,1,50);
        if((poller.revents&(POLLIN|POLLHUP|POLLERR))&&!peer_read(&p,record_message)){if(p.fd>=0)printf("record: connection closed by the master.\n");break;}
        uint64_t now=now_us();
        if(p.fd>=0&&R.welcomed&&now-last_ping>=1000000u){ /* the master drops a secondary it has not heard from for 3 s */
            LinkPing ping={.id=++ping_id,.t0=now};last_ping=now;
            if(!send_message(p.fd,LINK_MSG_PING,buffer,link_encode_ping(&ping,buffer,sizeof(buffer))))break;
        }
        if(now-last_flush>=1000000u){fflush(R.out);last_flush=now;}
        if(now-last_report>=5000000u){
            last_report=now;
            printf("record: %6.1f s  STATE %u  RFID_SLICE %u  VGA_CAPTURE %u  BLOB %u  show %.1f s (%s %.1f s)\n",(now-R.start)/1e6,
                R.counts[LINK_MSG_STATE],R.counts[LINK_MSG_RFID_SLICE],R.counts[LINK_MSG_VGA_CAPTURE],R.counts[LINK_MSG_BLOB],
                R.last_time,phase_name(R.last_phase),R.last_phase_time);
            fflush(stdout);
        }
        if(seconds>0&&now-R.start>=seconds*1e6)break;
    }
    if(p.fd>=0){send_message(p.fd,LINK_MSG_BYE,buffer,link_encode_u32(0,buffer,sizeof(buffer)));peer_close(&p);}
    bool ok=fclose(R.out)==0;
    printf("record: %s, %.1f s: STATE %u, RFID_SLICE %u, VGA_CAPTURE %u, BLOB %u\n",ok?"saved":"FAILED to save",(now_us()-R.start)/1e6,
        R.counts[LINK_MSG_STATE],R.counts[LINK_MSG_RFID_SLICE],R.counts[LINK_MSG_VGA_CAPTURE],R.counts[LINK_MSG_BLOB]);
    return ok&&!R.rejected&&R.welcomed?0:1;
}

/* ------------------------------------------------------------- recording */
typedef struct { uint64_t at; long offset; uint32_t length; uint16_t type; } Entry;
typedef struct { FILE *f; Entry *e; size_t count; int64_t clock_shift; bool have_shift;
                 uint32_t schema; /* the snapshot schema of its first STATE (0: none) */ } Recording;
static bool load(Recording *r,const char *path){
    memset(r,0,sizeof(*r));r->f=fopen(path,"rb");char magic[8];
    if(!r->f||fread(magic,1,8,r->f)!=8||memcmp(magic,FILE_MAGIC,8)){fprintf(stderr,"%s is not a link recording\n",path);return false;}
    size_t cap=0;uint8_t header[RECORD_HEADER];static uint8_t payload[LINK_STATE_MAX_BYTES];
    while(fread(header,1,sizeof(header),r->f)==sizeof(header)){
        LinkReader q;lr_init(&q,header,sizeof(header));Entry e;
        e.at=lr_u64(&q);e.type=lr_u16(&q);lr_u16(&q);e.length=lr_u32(&q);e.offset=ftell(r->f);
        if(e.length>LINK_MAX_PAYLOAD)break;
        if(e.type==LINK_MSG_STATE&&e.length<=sizeof(payload)){ /* the master clock against arrival: the least-delayed STATE sets the shift */
            if(fread(payload,1,e.length,r->f)!=e.length)break;
            LinkReader s;lr_init(&s,payload,e.length);lr_u64(&s);lr_u32(&s);uint64_t master=lr_u64(&s);
            int64_t shift=(int64_t)e.at-(int64_t)master;
            if(!s.error&&(!r->have_shift||shift<r->clock_shift)){r->clock_shift=shift;r->have_shift=true;}
            if(!r->schema){ /* epoch, section count, then the TIMELINE section, which begins with the schema */
                lr_u32(&s);lr_u32(&s);uint16_t id=lr_u16(&s);lr_u16(&s);lr_u32(&s);uint32_t schema=lr_u32(&s);
                if(!s.error&&id==LINK_SEC_TIMELINE)r->schema=schema;
            }
        }else if(fseek(r->f,e.length,SEEK_CUR))break;
        if(r->count==cap){cap=cap?cap*2:4096;Entry *grown=realloc(r->e,cap*sizeof(*grown));if(!grown)return false;r->e=grown;}
        r->e[r->count++]=e;
    }
    if(!r->count){fprintf(stderr,"%s holds no messages\n",path);return false;}
    return true;
}
static bool payload_of(const Recording *r,const Entry *e,uint8_t *out,size_t cap){
    return e->length<=cap&&fseek(r->f,e->offset,SEEK_SET)==0&&fread(out,1,e->length,r->f)==e->length;
}
static bool state_of(const Recording *r,const Entry *e,LinkStateMeta *meta,LabSnapshot *s){
    static uint8_t payload[LINK_STATE_MAX_BYTES];
    return e->type==LINK_MSG_STATE&&payload_of(r,e,payload,sizeof(payload))&&link_decode_state(payload,e->length,meta,s);
}
static int info(const char *path){
    Recording r;if(!load(&r,path))return 1;
    unsigned counts[32]={0};uint64_t bytes=0;
    for(size_t i=0;i<r.count;i++){counts[r.e[i].type<32?r.e[i].type:0]++;bytes+=r.e[i].length;}
    printf("%s: %.1f s, %zu messages, %.1f MB\n",path,r.e[r.count-1].at/1e6,r.count,bytes/1e6);
    printf("  snapshot schema %u%s\n",r.schema,r.schema&&r.schema!=LAB_SNAPSHOT_VERSION?" (this build has another: serve refuses it)":"");
    for(unsigned t=0;t<32;t++)if(counts[t])printf("  %-12s %u\n",type_name(t),counts[t]);
    printf("  recording s  show s   phase   phase s  (each phase change, seek or turn)\n");
    static LabSnapshot s;LinkStateMeta meta;int phase=-1;uint32_t epoch=0;int turn=-1;double last_time=-1;
    for(size_t i=0;i<r.count;i++){
        if(!state_of(&r,&r.e[i],&meta,&s))continue;
        if(s.phase!=phase||meta.epoch!=epoch||s.game_turn!=turn)
            printf("  %10.2f  %7.2f   %-6s  %7.2f%s%s\n",r.e[i].at/1e6,s.time,phase_name(s.phase),s.phase_time,
                meta.epoch!=epoch&&phase>=0?"  (new epoch)":"",s.search_waiting?"  (search waiting)":"");
        phase=s.phase;epoch=meta.epoch;turn=s.game_turn;last_time=s.time;
    }
    printf("  last STATE: show %.2f s\n",last_time);
    fclose(r.f);free(r.e);return 0;
}

/* ----------------------------------------------------------------- serve */
static struct { Peer peer; uint64_t session; uint32_t seq; bool welcomed; } V={.peer={.fd=-1}};
static void serve_message(Peer *p,uint16_t type,const uint8_t *payload,uint32_t length,uint64_t at){
    uint8_t buffer[LINK_SMALL_MAX_BYTES];
    if(type==LINK_MSG_HELLO){
        LinkHello hello;LinkReject reject={0};
        if(!link_decode_hello(payload,length,&hello)){reject.code=LINK_REJECT_VERSION;snprintf(reject.reason,sizeof(reject.reason),"Malformed HELLO");}
        else if(hello.major!=LINK_PROTO_MAJOR){reject.code=LINK_REJECT_VERSION;snprintf(reject.reason,sizeof(reject.reason),"Protocol %u.%u; the replay speaks %d.%d",hello.major,hello.minor,LINK_PROTO_MAJOR,LINK_PROTO_MINOR);}
        else if(hello.schema!=LAB_SNAPSHOT_VERSION){reject.code=LINK_REJECT_SCHEMA;snprintf(reject.reason,sizeof(reject.reason),"Snapshot schema %u; this replay tool was built for %u",hello.schema,LAB_SNAPSHOT_VERSION);}
        if(reject.code){
            printf("serve: refused: %s\n",reject.reason);
            send_message(p->fd,LINK_MSG_REJECT,buffer,link_encode_reject(&reject,buffer,sizeof(buffer)));peer_close(p);return;
        }
        V.session=random_id();V.seq=0;
        LinkWelcome welcome={.major=LINK_PROTO_MAJOR,.minor=hello.minor<LINK_PROTO_MINOR?hello.minor:LINK_PROTO_MINOR,.session=V.session,
            .caps=hello.caps&LINK_CAPS_PHASE2,.schema=LAB_SNAPSHOT_VERSION,.width=1600,.height=1200,.refresh_hz=70,
            .layout=LINK_LAYOUT_SECONDARY_LEFT,.pointer_mode=LINK_POINTER_NATIVE,.state_hz=30,.master_us=now_us()};
        snprintf(welcome.build,sizeof(welcome.build),"link_replay");snprintf(welcome.host,sizeof(welcome.host),"replay");
        if(!send_message(p->fd,LINK_MSG_WELCOME,buffer,link_encode_welcome(&welcome,buffer,sizeof(buffer)))){peer_close(p);return;}
        V.welcomed=true;printf("serve: secondary %s (%s) connected\n",hello.host,hello.build);
    }else if(type==LINK_MSG_PING)answer_ping(p,payload,length,at);
    else if(type==LINK_MSG_COMMAND){
        LinkCommand c;if(link_decode_command(payload,length,&c))printf("serve: command %u (%d) from the secondary; a recording cannot obey it\n",c.kind,c.a);
        if(link_decode_command(payload,length,&c))send_message(p->fd,LINK_MSG_COMMAND_ACK,buffer,link_encode_u32(c.seq,buffer,sizeof(buffer)));
    }else if(type==LINK_MSG_STATUS){
        static uint64_t last;LinkStatus st;
        if(link_decode_status(payload,length,&st)&&at-last>=5000000u){
            last=at;printf("serve: secondary reports %.1f fps, frame %.1f ms, worst %.1f ms, phase %d%s\n",st.fps,st.frame_ms,st.worst_ms,st.phase,st.explorer?", explorer open":"");
            fflush(stdout);
        }
    }else if(type==LINK_MSG_BYE){printf("serve: the secondary closed the link\n");peer_close(p);}
}
static bool send_recorded(const Recording *r,const Entry *e,uint64_t local_now,int64_t to_local,uint32_t epoch_shift){
    static uint8_t *buffer;static size_t cap;
    if(e->length>cap){free(buffer);cap=e->length;buffer=malloc(cap);if(!buffer){cap=0;return false;}}
    if(!payload_of(r,e,buffer,cap))return false;
    if(e->type==LINK_MSG_STATE&&e->length>=24){
        LinkReader q;lr_init(&q,buffer,e->length);lr_u64(&q);lr_u32(&q);uint64_t master=lr_u64(&q);uint32_t epoch=lr_u32(&q);
        uint64_t mapped=(uint64_t)((int64_t)master+to_local);
        if(mapped>local_now)mapped=local_now; /* never claim a snapshot from the future */
        LinkWriter w;lw_init(&w,buffer,24);lw_u64(&w,V.session);lw_u32(&w,++V.seq);lw_u64(&w,mapped);lw_u32(&w,epoch+epoch_shift);
    }else if(e->type==LINK_MSG_VGA_CAPTURE&&e->length>=8){
        LinkWriter w;lw_init(&w,buffer,8);lw_u64(&w,V.session); /* the scope only uses captures of its own session */
    }else if(e->type!=LINK_MSG_BLOB&&e->type!=LINK_MSG_RFID_SLICE)return true; /* handshake and liveness belong to this connection */
    return send_message(V.peer.fd,e->type,buffer,e->length);
}
/* --freeze: the STATE in effect, paused (playback rate 0), so the display sits
 * exactly on that instant and every frame shows the same picture (captures to
 * compare two builds pixel for pixel). Sent again every 200 ms with the field
 * section in effect, so the display never thinks the master went quiet. */
static bool send_frozen(const Recording *r,size_t state,size_t slice,uint64_t now){
    static uint8_t in[LINK_STATE_MAX_BYTES],out[LINK_STATE_MAX_BYTES];static LabSnapshot s;LinkStateMeta meta;
    if(state>=r->count||!payload_of(r,&r->e[state],in,sizeof(in))||!link_decode_state(in,r->e[state].length,&meta,&s))return false;
    s.paused=1;s.playback_rate=0;meta.session=V.session;meta.seq=++V.seq;meta.master_us=now;
    size_t length=link_encode_state(&meta,&s,out,sizeof(out));
    if(!length||!send_message(V.peer.fd,LINK_MSG_STATE,out,length))return false;
    return slice>=r->count||send_recorded(r,&r->e[slice],now,0,0);
}
/* What the master sends a newly connected display: recorded inputs, the scope
 * capture in effect, then the state; here also the field section in effect,
 * so a start inside RFID shows the field at once. */
static size_t caught_state,caught_slice; /* what catch_up sent, for --freeze */
static bool catch_up(const Recording *r,size_t first,bool blobs,uint64_t now,int64_t to_local,uint32_t epoch_shift){
    size_t vga=r->count,slice=r->count,state=r->count;bool ok=true;
    for(size_t i=0;i<r->count&&ok&&blobs;i++)if(r->e[i].type==LINK_MSG_BLOB)ok=send_recorded(r,&r->e[i],now,to_local,epoch_shift);
    for(size_t i=0;i<=first;i++){
        if(r->e[i].type==LINK_MSG_VGA_CAPTURE)vga=i;
        if(r->e[i].type==LINK_MSG_RFID_SLICE)slice=i;
        if(r->e[i].type==LINK_MSG_STATE)state=i;
    }
    if(slice<r->count&&r->e[first].at-r->e[slice].at>=500000u)slice=r->count;
    caught_state=state;caught_slice=slice;
    if(ok&&vga<r->count)ok=send_recorded(r,&r->e[vga],now,to_local,epoch_shift);
    if(ok&&slice<r->count)ok=send_recorded(r,&r->e[slice],now,to_local,epoch_shift);
    if(ok&&state<r->count)ok=send_recorded(r,&r->e[state],now,to_local,epoch_shift);
    return ok;
}
static int serve(const char *path,const char *bind_host,int port,double start,double show,bool loop,bool once,bool freeze){
    Recording r;if(!load(&r,path))return 1;
    if(r.schema&&r.schema!=LAB_SNAPSHOT_VERSION){ /* a display of this build could not draw a single STATE of it */
        fprintf(stderr,"serve: %s was recorded with snapshot schema %u; this build has %u. Record it again "
                "(link_replay record) from a master of this build.\n",path,r.schema,LAB_SNAPSHOT_VERSION);
        fclose(r.f);free(r.e);return 1;
    }
    size_t first=0;
    if(show>=0){
        static LabSnapshot s;LinkStateMeta meta;bool found=false;
        for(size_t i=0;i<r.count&&!found;i++)if(state_of(&r,&r.e[i],&meta,&s)&&s.time>=show){first=i;found=true;}
        if(!found){fprintf(stderr,"serve: the recording never reaches show time %.2f s\n",show);return 1;}
    }else while(first<r.count&&r.e[first].at<(uint64_t)(start*1e6))first++;
    if(first>=r.count){fprintf(stderr,"serve: the recording is shorter than %.2f s\n",start);return 1;}
    uint64_t origin=r.e[first].at; /* recording time that playback starts at */
    printf("serve: %s, %zu messages; %s %.2f s of %.2f s%s\n",path,r.count,freeze?"frozen at":"playing from",origin/1e6,r.e[r.count-1].at/1e6,loop?", looping":"");
    int listener=socket(AF_INET,SOCK_STREAM,0),one=1;
    setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&one,sizeof(one));
    struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons((uint16_t)port)};
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(bind_host&&*bind_host&&strcmp(bind_host,"any")){if(inet_pton(AF_INET,bind_host,&address.sin_addr)!=1){fprintf(stderr,"--bind takes a numeric address\n");return 1;}}
    else if(bind_host&&!strcmp(bind_host,"any"))address.sin_addr.s_addr=htonl(INADDR_ANY);
    if(listener<0||bind(listener,(struct sockaddr*)&address,sizeof(address))||listen(listener,2)){fprintf(stderr,"serve: cannot listen on port %d: %s\n",port,strerror(errno));return 1;}
    printf("serve: listening on %s:%d\n",inet_ntoa(address.sin_addr),port);fflush(stdout);
    size_t next=0;uint64_t local_origin=0,last_ping=0,last_frozen=0;int64_t to_local=0;uint32_t epoch_shift=0,ping_id=0;bool playing=false,served=false;
    while(!stop_requested){
        struct pollfd fds[2]={{.fd=listener,.events=POLLIN},{.fd=V.peer.fd,.events=POLLIN}};
        int timeout=50;
        if(playing&&next<r.count&&!freeze){
            uint64_t due=local_origin+(r.e[next].at-origin),now=now_us();
            timeout=due<=now?0:(int)((due-now)/1000);if(timeout>50)timeout=50;
        }
        poll(fds,V.peer.fd>=0?2:1,timeout);
        if(fds[0].revents&POLLIN){
            int fd=accept(listener,NULL,NULL);
            if(fd>=0){
                if(V.peer.fd>=0){printf("serve: a new connection replaces the current one\n");peer_close(&V.peer);}
                peer_open(&V.peer,fd);V.welcomed=false;playing=false;
            }
        }
        if(V.peer.fd>=0&&(fds[1].revents&(POLLIN|POLLHUP|POLLERR))&&!peer_read(&V.peer,serve_message))peer_close(&V.peer);
        if(V.peer.fd<0){
            if(served&&once)break;
            playing=false;continue;
        }
        uint64_t now=now_us();
        if(V.welcomed&&!playing){
            playing=served=true;local_origin=now;
            to_local=(int64_t)local_origin+r.clock_shift-(int64_t)origin;
            next=first+1;
            if(!catch_up(&r,first,true,now,to_local,epoch_shift)){peer_close(&V.peer);continue;}
            if(freeze&&!send_frozen(&r,caught_state,caught_slice,now)){peer_close(&V.peer);continue;}
            last_frozen=now;
        }
        if(playing&&freeze){
            if(now-last_frozen>=200000u){last_frozen=now;if(!send_frozen(&r,caught_state,caught_slice,now))peer_close(&V.peer);}
            next=r.count+1; /* never advances, never ends */
        }
        while(playing&&!freeze&&next<r.count&&local_origin+(r.e[next].at-origin)<=now){
            const Entry *e=&r.e[next++];
            if(e->type==LINK_MSG_BLOB)continue; /* already sent at the start */
            if(!send_recorded(&r,e,now,to_local,epoch_shift)){printf("serve: the secondary stopped reading\n");peer_close(&V.peer);break;}
        }
        if(V.peer.fd<0)continue;
        if(playing&&!freeze&&next>=r.count){
            if(loop){
                epoch_shift+=1000;local_origin=now;to_local=(int64_t)local_origin+r.clock_shift-(int64_t)origin;next=first+1;
                printf("serve: end of the recording; again from %.2f s\n",origin/1e6);
                if(!catch_up(&r,first,false,now,to_local,epoch_shift)){peer_close(&V.peer);continue;}
            }
            else{printf("serve: end of the recording\n");peer_close(&V.peer);if(once)break;playing=false;continue;}
        }
        if(V.welcomed&&now-last_ping>=1000000u){
            uint8_t buffer[LINK_SMALL_MAX_BYTES];LinkPing ping={.id=++ping_id,.t0=now};last_ping=now;
            if(!send_message(V.peer.fd,LINK_MSG_PING,buffer,link_encode_ping(&ping,buffer,sizeof(buffer))))peer_close(&V.peer);
        }
        fflush(stdout);
    }
    if(V.peer.fd>=0){uint8_t buffer[16];send_message(V.peer.fd,LINK_MSG_BYE,buffer,link_encode_u32(0,buffer,sizeof(buffer)));peer_close(&V.peer);}
    close(listener);fclose(r.f);free(r.e);return 0;
}

static void usage(void){
    printf("link_replay record --master HOST [--port N] --out FILE [--seconds N] [--wait N]\n"
           "link_replay serve --in FILE [--port N (%d)] [--bind ADDR|any (127.0.0.1)] [--start S | --show T] [--loop] [--once] [--freeze]\n"
           "link_replay info --in FILE\n",REPLAY_PORT);
}
int main(int argc,char **argv){
    if(argc<2){usage();return 2;}
    const char *mode=argv[1],*host=NULL,*in=NULL,*out=NULL,*bind_host=NULL;int port=0;double seconds=0,start=0,show=-1,wait=0;bool loop=false,once=false,freeze=false;
    for(int i=2;i<argc;i++){
        if(!strcmp(argv[i],"--loop")){loop=true;continue;}
        if(!strcmp(argv[i],"--once")){once=true;continue;}
        if(!strcmp(argv[i],"--freeze")){freeze=true;continue;}
        if(i+1>=argc){fprintf(stderr,"Missing value for %s\n",argv[i]);return 2;}
        const char *key=argv[i],*value=argv[++i];
        if(!strcmp(key,"--master"))host=value;
        else if(!strcmp(key,"--port"))port=atoi(value);
        else if(!strcmp(key,"--out"))out=value;
        else if(!strcmp(key,"--in"))in=value;
        else if(!strcmp(key,"--seconds"))seconds=atof(value);
        else if(!strcmp(key,"--start"))start=atof(value);
        else if(!strcmp(key,"--show"))show=atof(value);
        else if(!strcmp(key,"--bind"))bind_host=value;
        else if(!strcmp(key,"--wait"))wait=atof(value);
        else{fprintf(stderr,"Unknown option %s\n",key);usage();return 2;}
    }
    signal(SIGPIPE,SIG_IGN);signal(SIGINT,on_signal);signal(SIGTERM,on_signal);setvbuf(stdout,NULL,_IOLBF,0);
    if(!strcmp(mode,"record")&&host&&out)return record(host,port?port:LINK_DEFAULT_PORT,out,seconds,wait);
    if(!strcmp(mode,"serve")&&in)return serve(in,bind_host,port?port:REPLAY_PORT,start,show,loop,once,freeze);
    if(!strcmp(mode,"info")&&in)return info(in);
    usage();return 2;
}

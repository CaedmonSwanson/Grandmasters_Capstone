/* Headless checks of the dual-Pi link: wire encoding, clock-synced playback
 * and the real TCP handshake / resync / reconnect path over loopback.
 * No window, no GPU. Build and run with: make check_link
 *
 * The talk's fields (schema 13, protocol 1.4; CONTRACT.md 5.14): the PLAY section's player fields, the
 * SECOND section, STATUS.view, every clamp of the decoder, the largest possible STATE, the slide's
 * clock (link_second_time), the master's allow range, and over loopback the urgent view switch and
 * the two displays' agreement on the slide's clock. Each loopback case listens on a port the kernel
 * reports free at that moment (free_port), so a run beside other tests and pairs never collides. The two
 * timed checks hold ten times their target inside make check, where several builds share this Mac
 * (LANES.md 1.1), and print the measurement with the load average; LAB_LINK_TEST_STRICT=1 checks the
 * targets themselves (20 ms, 2 ms) on a quiet machine.
 * `link_test --master-conf FILE` only reads a master's link file and checks the cable-only settings. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/link/link.h"
#include "../visual_lab/link/link_wire.h"
#include <arpa/inet.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int failures,checks;
#define CHECK(condition,...) do{checks++;if(!(condition)){failures++;printf("FAIL %s:%d: ",__FILE__,__LINE__);printf(__VA_ARGS__);printf("\n");}}while(0)

static uint32_t rng_state=0x453u;
static uint32_t rng(void){rng_state^=rng_state<<13;rng_state^=rng_state>>17;rng_state^=rng_state<<5;return rng_state;}
static const char START[65]="RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
static const LinkStateMeta DURATIONS={.rfid_seconds=LAB_RFID_SECONDS,.scan_seconds=LAB_SCAN_SECONDS,.system_seconds=LAB_SYSTEM_SECONDS};

/* A snapshot the way the master's snapshot_at() shapes it, for timeline second t. */
static void make_state(LabSnapshot *s,double t,bool paused,int turn,uint32_t navigation,double tree){
    memset(s,0,sizeof(*s));
    s->version=LAB_SNAPSHOT_VERSION;s->tree_duration=tree;s->time=t;s->paused=paused;s->playback_rate=paused?0:1;
    s->phase=t<tree?LAB_PHASE_TREE:t<tree+LAB_RFID_SECONDS?LAB_PHASE_RFID:t<tree+LAB_RFID_SECONDS+LAB_SCAN_SECONDS?LAB_PHASE_SCAN:LAB_PHASE_SYSTEM;
    double start=s->phase==0?0:s->phase==1?tree:s->phase==2?tree+LAB_RFID_SECONDS:tree+LAB_RFID_SECONDS+LAB_SCAN_SECONDS;
    s->phase_time=t-start;s->manual_layer=-1;s->inspected_board=-1;s->navigation_generation=navigation;s->game_turn=turn;s->live_game=1;
    memcpy(s->root_board,START,64);memcpy(s->board,START,64);memcpy(s->final_board,START,64);
    for(int i=0;i<11;i++)memcpy(s->pv_board[i],START,64);
    for(int i=0;i<10;i++)snprintf(s->pv_san[i],sizeof(s->pv_san[i]),"Nf%d",i+1);
    snprintf(s->bot_white,sizeof(s->bot_white),"pc_tb_killer_TT_ID_PV_SEE");snprintf(s->bot_black,sizeof(s->bot_black),"Stockfish 2000");
    snprintf(s->detected_san,sizeof(s->detected_san),"e5");snprintf(s->own_move_san,sizeof(s->own_move_san),"e4");
    s->search_max_depth=10;s->move_from=12;s->move_to=28;s->current_ply=3;s->iteration=6;s->score_cp=-37;s->candidates=123456;
    s->visited=777;s->cutoffs=55;s->root_moves=20;s->pv_length=7;s->rfid_delta_reference=3.25e-9;
    s->stats=(LabSearchStats){.nodes_visited=1234567890123ull,.nodes_pruned=99,.leaves_visited=5,.estimated_leaves_pruned=6,.tt_nodes=7,.tt_hits=8,
        .tt_hints=9,.tt_updates=10,.tt_evictions=11,.table_count=1u<<20,.table_bytes=16u<<20,.seconds=1.5,.iteration_seconds=.25,
        .last_iteration_seconds=.125,.budget_seconds=40,.overrun_seconds=.01,.time_ms=40000,.current_depth=7,.completed_depth=6,.budget_active=1,.available=1};
    if(s->phase>=LAB_PHASE_SCAN){acq_snapshot(s->final_board,s->phase==LAB_PHASE_SCAN?s->phase_time-5:15,&s->acquisition);s->scan_index=s->acquisition.completed;}
}

static void test_wire(void){
    CHECK(link_crc32((const uint8_t*)"123456789",9)==0xCBF43926u,"CRC-32 check value");
    uint8_t header[LINK_HEADER_BYTES],payload[8]={1,2,3,4,5,6,7,8};LinkHeader h;
    link_encode_header(header,LINK_MSG_STATE,payload,8);
    CHECK(link_decode_header(header,&h)&&h.type==LINK_MSG_STATE&&h.length==8&&h.crc==link_crc32(payload,8),"header round trip");
    CHECK(header[0]=='E'&&header[1]=='4'&&header[2]=='5'&&header[3]=='3',"magic bytes on the wire are E453");
    header[0]^=1;CHECK(!link_decode_header(header,&h),"bad magic rejected");
    uint8_t bytes[32];LinkWriter w;lw_init(&w,bytes,sizeof(bytes));lw_u32(&w,0x11223344u);lw_f64(&w,-2.5);lw_u16(&w,0xBEEF);
    CHECK(bytes[0]==0x44&&bytes[3]==0x11&&bytes[12]==0xEF&&bytes[13]==0xBE,"integers are little-endian on the wire");
    LinkReader r;lr_init(&r,bytes,w.len);CHECK(lr_u32(&r)==0x11223344u&&lr_f64(&r)==-2.5&&lr_u16(&r)==0xBEEF&&!r.error,"scalar round trip");
    lr_u8(&r);CHECK(r.error,"reading past the end sets the error flag");
}

static void test_messages(void){
    uint8_t buffer[LINK_STATE_MAX_BYTES];size_t n;
    LinkHello hello={.major=1,.minor=0,.role=LINK_ROLE_SECONDARY,.schema=LAB_SNAPSHOT_VERSION,.caps=LINK_CAPS_PHASE2,.instance=0x1122334455667788ull,.width=1024,.height=768,.refresh_hz=60},hello2;
    snprintf(hello.build,sizeof(hello.build),"build");snprintf(hello.host,sizeof(hello.host),"pi3");
    n=link_encode_hello(&hello,buffer,sizeof(buffer));CHECK(n&&link_decode_hello(buffer,n,&hello2)&&!memcmp(&hello,&hello2,sizeof(hello)),"HELLO round trip");
    LinkWelcome welcome={.major=1,.minor=0,.session=42,.caps=3,.schema=9,.width=1600,.height=1200,.refresh_hz=70,.layout=1,.pointer_mode=1,.state_hz=30,.master_us=123456789},welcome2;
    n=link_encode_welcome(&welcome,buffer,sizeof(buffer));CHECK(n&&link_decode_welcome(buffer,n,&welcome2)&&!memcmp(&welcome,&welcome2,sizeof(welcome)),"WELCOME round trip");
    LinkCommand command={.instance=7,.seq=9,.state_seq=11,.kind=LINK_CMD_STEP,.a=-1,.b=4,.value=1.25},command2;
    n=link_encode_command(&command,buffer,sizeof(buffer));CHECK(n&&link_decode_command(buffer,n,&command2)&&!memcmp(&command,&command2,sizeof(command)),"COMMAND round trip");
    LinkPointer pointer={.seq=5,.focus=1,.x=511.5f,.y=-3,.wheel=1,.buttons=1,.key_count=2,.keys={{32,1},{258,0}}},pointer2;
    n=link_encode_pointer(&pointer,buffer,sizeof(buffer));CHECK(n&&link_decode_pointer(buffer,n,&pointer2)&&!memcmp(&pointer,&pointer2,sizeof(pointer)),"POINTER round trip");
    LinkInput input={.seq=6,.dx=2,.dy=-1,.wheel=-1,.buttons=2,.key_count=1,.keys={{82,1}}},input2;
    n=link_encode_input(&input,buffer,sizeof(buffer));CHECK(n&&link_decode_input(buffer,n,&input2)&&!memcmp(&input,&input2,sizeof(input)),"INPUT round trip");
    LinkStatus status={.fps=59.9f,.frame_ms=4.5f,.worst_ms=21,.state_age_ms=12,.rss_kb=88000,.frames=1000,.resyncs=1,.phase=2,.explorer=1,.ready=1},status2;
    snprintf(status.note,sizeof(status.note),"ok");
    n=link_encode_status(&status,buffer,sizeof(buffer));CHECK(n&&link_decode_status(buffer,n,&status2)&&!memcmp(&status,&status2,sizeof(status)),"STATUS round trip");
    CHECK(link_encode_hello(&hello,buffer,10)==0,"encoder reports a buffer that is too small");

    static LabSnapshot a,b;LinkStateMeta meta=DURATIONS,meta2;
    meta.session=0xABCDEF;meta.seq=77;meta.master_us=999;meta.epoch=3;meta.vga_capture=12;meta.vga_segment=2;
    for(int phase=0;phase<4;phase++){
        double t=phase==0?5:phase==1?60:phase==2?40+64+11.3:40+64+23+30;
        make_state(&a,t,phase==1,3,5,40);snprintf(a.live_status,sizeof(a.live_status),"Starting search / depth 6");a.search_waiting=phase==0;
        n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
        CHECK(n>0&&n<LINK_STATE_MAX_BYTES/2,"STATE fits with headroom (%zu bytes)",n);
        CHECK(link_decode_state(buffer,n,&meta2,&b),"STATE decodes in phase %d",phase);
        CHECK(!memcmp(&meta,&meta2,sizeof(meta)),"STATE meta round trip in phase %d",phase);
        CHECK(!memcmp(&a,&b,sizeof(a)),"every LabSnapshot field survives the wire in phase %d",phase);
        for(size_t cut=0;cut<n;cut+=cut<200?1:37)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated STATE (%zu of %zu) rejected",cut,n);
    }
    /* A newer master may append sections and fields this build has never heard of. */
    make_state(&a,5,false,1,0,40);n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    LinkWriter w;lw_init(&w,buffer+n,sizeof(buffer)-n);lw_u16(&w,99);lw_u16(&w,0);lw_u32(&w,6);lw_bytes(&w,"future",6);
    buffer[24]=6; /* section count */
    CHECK(link_decode_state(buffer,n+w.len,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),"unknown STATE section is skipped");
    /* Arbitrary bytes must never crash or index out of range. */
    int accepted=0;
    for(int i=0;i<20000;i++){
        make_state(&a,(rng()%2490)/10.0,false,1,0,40);n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
        for(int k=0;k<1+(int)(rng()%6);k++)buffer[rng()%n]=(uint8_t)rng();
        if(link_decode_state(buffer,n,&meta2,&b)){
            accepted++;
            CHECK(b.phase>=0&&b.phase<=3&&b.pv_length>=0&&b.pv_length<=10&&b.current_ply>=0&&b.current_ply<=10&&b.move_from>=-1&&b.move_from<64&&b.move_to>=-1&&b.move_to<64,"decoded indices stay in range");
            for(int c=0;c<4;c++)CHECK(b.acquisition.chain[c].square<64,"acquisition square in range");
            CHECK(memchr(b.live_status,0,sizeof(b.live_status))&&memchr(b.bot_white,0,sizeof(b.bot_white))&&memchr(b.pv_san[9],0,sizeof(b.pv_san[9])),"strings stay terminated");
        }
    }
    printf("  fuzz: %d of 20000 corrupted payloads still parsed, all within bounds (the frame CRC rejects these in practice)\n",accepted);

    /* The interlude travels in its own section (minor 1), only while active. */
    LinkStateMeta shown=meta;
    shown.show=(LinkShow){.active=1,.segment=2,.segments=2,.epoch=7,.base_us=123456789,.base_seconds=3.5,.rate=1,
        .black_seconds=1,.title_seconds=8,.video_start=260,.video_end=499.134};
    snprintf(shown.show.title,sizeof(shown.show.title),"Color Test 2/2");
    snprintf(shown.show.line1,sizeof(shown.show.line1),"Really just an excuse to finally edit some of this footage");
    snprintf(shown.show.line2,sizeof(shown.show.line2),"Shoutout Thomas Scoles for always being down for these epics");
    make_state(&a,248,false,4,2,40);a.playback_rate=0;
    size_t plain=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    n=link_encode_state(&shown,&a,buffer,sizeof(buffer));
    CHECK(n>plain&&n<LINK_STATE_MAX_BYTES/2,"STATE with the interlude fits (%zu bytes, %zu without)",n,plain);
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&shown,&meta2,sizeof(shown))&&!memcmp(&a,&b,sizeof(a)),"interlude section round trip");
    for(size_t cut=0;cut<n;cut+=cut<plain?53:1)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated interlude STATE (%zu of %zu) rejected",cut,n);
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!meta2.show.active&&meta2.show.epoch==0,"no section: no interlude");
    LinkStateMeta odd=shown;odd.show.rate=NAN;n=link_encode_state(&odd,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!meta2.show.active,"an interlude with an unusable time is dropped, the state kept");
    odd=shown;odd.show.video_end=odd.show.video_start-1;n=link_encode_state(&odd,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!meta2.show.active,"an interlude whose video ends before it starts is dropped");
    /* Interlude time from the master's clock: running, paused, and before its base. */
    LinkShow clock=shown.show;
    CHECK(fabs(link_show_time(&clock,123456789+2500000)-6.0)<1e-9,"interlude time runs with the master clock");
    CHECK(fabs(link_show_time(&clock,123456789-1000)-3.5)<1e-9,"interlude time never runs backwards past its base");
    clock.rate=0;CHECK(link_show_time(&clock,999999999)==3.5,"a paused interlude holds its time");

    /* inspect lane: the selected tree node travels in its own section, only while one is selected;
     * every line and the longest path at full length, with the interlude section too. */
    make_state(&a,6,true,2,3,40);
    LabInspect *v=&a.inspect;v->active=1;v->generation=0x80000003u;v->kind=LAB_INSPECT_PRUNED;v->eval_view=0;v->ply=7;v->depth=9;
    v->status=3;v->flags=64|8;v->score=40000;v->eval_cp=-35;v->children=0;v->searched=0;v->skipped=0;v->side_to_move=1;
    v->move_from=12;v->move_to=28;v->depths_mask=(1<<9)|(1<<10);v->exact_root=1;memcpy(v->board,START,64);
    snprintf(v->san,sizeof(v->san),"exd8=Q");
    for(size_t i=0;i+1<sizeof(v->path);i++)v->path[i]=(char)('a'+i%26);
    snprintf(v->headline,sizeof(v->headline),"Pruned: never searched");
    for(int i=0;i<LAB_INSPECT_LINES;i++)for(size_t k=0;k+1<sizeof(v->lines[i]);k++)v->lines[i][k]=(char)('A'+(i+k)%26);
    plain=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(plain>0&&plain<LINK_STATE_MAX_BYTES,"STATE with a full inspect section fits (%zu bytes)",plain);
    CHECK(link_decode_state(buffer,plain,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),"inspect section round trip");
    for(size_t cut=0;cut<plain;cut+=cut<plain-600?61:1)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated inspect STATE (%zu of %zu) rejected",cut,plain);
    n=link_encode_state(&shown,&a,buffer,sizeof(buffer));
    CHECK(n>plain&&n<LINK_STATE_MAX_BYTES&&link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a))&&!memcmp(&shown,&meta2,sizeof(shown)),
          "inspect and interlude sections together (%zu bytes)",n);
    v->move_from=99;n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.inspect.move_from==-1,"an inspect square out of range is dropped");
    memset(v,0,sizeof(*v));n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!b.inspect.active&&!memcmp(&a,&b,sizeof(a)),"no selection: no inspect section");

    /* control board lane: the live board travels in BOARDIO while a port exists or events are held;
     * a full event list with every raw line at full length fits beside a full inspect section and the interlude. */
    make_state(&a,6,true,2,3,40);
    LabBoardIO *bio=&a.live_board;bio->status=LAB_BOARD_LIVE;bio->value=1234;bio->segments[0]=0x06;bio->segments[1]=0x5B;bio->segments[2]=0x4F;bio->segments[3]=0x66;
    bio->leds=5;bio->buttons=2;bio->enc_ab=3;bio->expanders=0xF1;bio->i2c_writes=77777;bio->i2c_errors=3;bio->lines=123456;bio->bad_lines=2;bio->last_seconds=4321.25;
    snprintf(bio->firmware,sizeof(bio->firmware),"ece453-ctl 1");for(size_t k=0;k+1<sizeof(bio->port);k++)bio->port[k]=(char)('a'+k%26);
    bio->count=LAB_BOARD_EVENTS;
    for(int i=0;i<LAB_BOARD_EVENTS;i++){LabBoardEvent *e=&bio->events[i];e->seq=1000+i;e->board_us=0xFFFFFF00u+(uint32_t)i;e->host_seconds=4000+i*.01;
        e->value=i*7;e->duration_us=(uint16_t)(250+i);e->kind=(uint8_t)(LAB_BEV_HELLO+i%LAB_BEV_SENT);e->a=(uint8_t)i;e->b=(uint8_t)(i*3);e->c=1;
        for(int k=0;k<6;k++)e->data[k]=(uint8_t)(i*16+k);for(size_t k=0;k+1<sizeof(e->raw);k++)e->raw[k]=(char)('0'+(i+k)%10);}
    plain=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(plain>0&&plain<LINK_STATE_MAX_BYTES&&link_decode_state(buffer,plain,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),"board section round trip (%zu bytes)",plain);
    for(size_t cut=0;cut<plain;cut+=cut<plain-900?61:1)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated board STATE (%zu of %zu) rejected",cut,plain);
    {LabInspect *w=&a.inspect;w->active=1;w->move_from=-1;w->move_to=-1;for(size_t i=0;i+1<sizeof(w->path);i++)w->path[i]='p';
     for(int i=0;i<LAB_INSPECT_LINES;i++)for(size_t k=0;k+1<sizeof(w->lines[i]);k++)w->lines[i][k]='L';
     n=link_encode_state(&shown,&a,buffer,sizeof(buffer));
     CHECK(n>plain&&n<LINK_STATE_MAX_BYTES&&link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),
           "board, inspect and interlude sections together fit (%zu of %d bytes)",n,LINK_STATE_MAX_BYTES);
     memset(w,0,sizeof(*w));}
    bio->status=99;bio->value=123456;bio->events[3].kind=200;n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.live_board.status==LAB_BOARD_ABSENT&&b.live_board.value==-1&&b.live_board.events[3].kind==0,
          "an unknown board status, value or event kind is dropped");
    memset(bio,0,sizeof(*bio));n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.live_board.status==LAB_BOARD_ABSENT&&!memcmp(&a,&b,sizeof(a)),"no board: no board section");

    static LinkVgaCapture capture,capture2;uint8_t *big=malloc(LINK_VGA_CAPTURE_MAX_BYTES);
    capture.session=5;capture.id=9;capture.segment=3;
    for(size_t i=0;i<sizeof(capture.codes);i++)((uint8_t*)capture.codes)[i]=(uint8_t)(rng()&63);
    for(size_t i=0;i<sizeof(capture.scanline);i++)((uint8_t*)capture.scanline)[i]=(uint8_t)(rng()&63);
    for(int c=0;c<3;c++){capture.mean_volts[c]=.1f*c;capture.peak_volts[c]=.7f;for(int k=0;k<6;k++)capture.duty[c][k]=.01f*k;}
    n=link_encode_vga(&capture,big,LINK_VGA_CAPTURE_MAX_BYTES);
    CHECK(n&&link_decode_vga(big,n,&capture2)&&!memcmp(&capture,&capture2,sizeof(capture)),"VGA capture round trip (%zu bytes)",n);
    CHECK(!link_decode_vga(big,n-1,&capture2),"truncated VGA capture rejected");
    free(big);
}

static void test_playback(void){
    LinkPlayback p;link_playback_reset(&p);static LabSnapshot s,out;LinkStateMeta meta=DURATIONS;meta.session=1;
    /* Master renders at 70 Hz and sends STATE at 30 Hz; the display samples at 60 Hz with 2 ms delivery jitter. */
    double master_time=38.0,worst=0,previous=-1;uint64_t clock=1000000,next_frame=clock,next_state=clock,next_sample=clock+7000;int samples=0;
    for(;clock<1000000+9000000;clock+=500){
        if(clock>=next_frame){master_time+=1.0/70;next_frame+=14286;}
        if(clock>=next_state){make_state(&s,master_time,false,1,0,40);meta.seq++;meta.master_us=clock;next_state+=33333+(rng()%2000);link_playback_accept(&p,&s,&meta);}
        if(clock>=next_sample){
            link_playback_sample(&p,clock,1.0/60,&out);next_sample+=16667;samples++;
            double truth=master_time+(clock-(next_frame-14286))/1e6;
            if(samples>30){double error=fabs(out.time-truth);if(error>worst)worst=error;}
            CHECK(out.time>=previous,"playback never steps backwards while playing (%.4f after %.4f)",out.time,previous);previous=out.time;
            CHECK(out.phase==(out.time<40?LAB_PHASE_TREE:LAB_PHASE_RFID)&&fabs(out.phase_time-(out.time-(out.phase?40:0)))<1e-9,"phase derived from extrapolated time");
        }
    }
    CHECK(worst<.02,"steady playback tracks the master within 20 ms (worst %.1f ms)",worst*1000);
    CHECK(p.snaps==1,"no snaps during steady playback (%u)",p.snaps);
    printf("  playback: 60 Hz display vs 70 Hz master at 30 STATE/s, worst error %.2f ms across a phase boundary\n",worst*1000);

    /* Pause converges exactly; a seek snaps on the first state of the new epoch. */
    make_state(&s,master_time,true,1,0,40);meta.seq++;meta.master_us=clock;link_playback_accept(&p,&s,&meta);
    link_playback_sample(&p,clock+400000,1.0/60,&out);CHECK(out.time==master_time&&out.paused,"paused display sits exactly on the master's time");
    make_state(&s,150.0,true,1,1,40);meta.seq++;meta.epoch++;meta.master_us=clock;link_playback_accept(&p,&s,&meta);
    link_playback_sample(&p,clock+16667,1.0/60,&out);CHECK(out.time==150.0&&out.phase==LAB_PHASE_SYSTEM,"seek snaps to the new time");
    unsigned before=p.snaps;
    /* Duplicate, older and out-of-order states are ignored. */
    LinkStateMeta old=meta;old.seq=meta.seq-1;make_state(&s,5,false,1,1,40);
    CHECK(!link_playback_accept(&p,&s,&old)&&!link_playback_accept(&p,&s,&meta),"stale and duplicate sequence numbers ignored");
    link_playback_sample(&p,clock+33333,1.0/60,&out);CHECK(out.time==150.0&&p.snaps==before,"stale state did not move the display");

    /* The live tree grows by 4 s while RFID plays: local phase time must not jump. */
    link_playback_reset(&p);meta=DURATIONS;meta.session=2;meta.seq=1;meta.master_us=5000000;
    make_state(&s,50.0,false,1,0,40);link_playback_accept(&p,&s,&meta);link_playback_sample(&p,5000000,1.0/60,&out);
    link_playback_sample(&p,5016667,1.0/60,&out);double local=out.phase_time;
    make_state(&s,54.0+.033,false,1,0,44);meta.seq=2;meta.master_us=5033333;link_playback_accept(&p,&s,&meta);
    link_playback_sample(&p,5033333,1.0/60,&out);
    CHECK(out.phase==LAB_PHASE_RFID&&fabs(out.phase_time-local-.0167)<.01&&p.snaps==1,"tree duration change keeps RFID phase time continuous (%.4f -> %.4f, snaps %u)",local,out.phase_time,p.snaps);

    /* Only the master wraps the playlist; a long gap holds rather than runs away. */
    double total=40+LAB_RFID_SECONDS+LAB_SCAN_SECONDS+LAB_SYSTEM_SECONDS;
    link_playback_reset(&p);meta.session=3;meta.seq=1;meta.master_us=1000000;make_state(&s,total-.05,false,1,0,40);link_playback_accept(&p,&s,&meta);
    for(int i=0;i<60;i++)link_playback_sample(&p,1000000+(uint64_t)i*16667,1.0/60,&out);
    CHECK(out.time<total&&out.time>total-.01&&out.phase==LAB_PHASE_SYSTEM,"display holds at the end of the playlist instead of wrapping (%.4f)",out.time);
    link_playback_reset(&p);meta.session=4;meta.seq=1;meta.master_us=1000000;make_state(&s,10,false,1,0,40);link_playback_accept(&p,&s,&meta);
    for(int i=0;i<300;i++)link_playback_sample(&p,1000000+(uint64_t)i*16667,1.0/60,&out);
    CHECK(fabs(out.time-(10+LINK_EXTRAPOLATE_MAX))<.02,"a silent link extrapolates at most %.1f s then holds (%.3f)",LINK_EXTRAPOLATE_MAX,out.time);

    /* Board-scan progress is derived locally and matches the master's own derivation. */
    link_playback_reset(&p);meta.session=5;meta.seq=1;meta.master_us=1000000;make_state(&s,40+LAB_RFID_SECONDS+9.0,false,1,0,40);
    link_playback_accept(&p,&s,&meta);link_playback_sample(&p,1000000+250000,1.0/60,&out);
    static LabSnapshot truth;make_state(&truth,out.time,false,1,0,40);
    CHECK(out.scan_index==truth.scan_index&&!memcmp(&out.acquisition,&truth.acquisition,sizeof(truth.acquisition)),"scan progress derived at the display equals the master's (%d squares)",out.scan_index);
    /* A recording on the master is authoritative and must not be re-modelled. */
    s.acquisition.recording=true;s.acquisition.completed=17;s.scan_index=17;meta.seq=2;link_playback_accept(&p,&s,&meta);
    link_playback_sample(&p,1000000+500000,1.0/60,&out);CHECK(out.scan_index==17&&out.acquisition.completed==17,"authoritative acquisition data passes through untouched");
}

static void wait_ms(int ms){usleep((useconds_t)ms*1000);}
/* A loopback TCP port that nothing holds right now: the kernel picks it for a probe socket bound to
 * 127.0.0.1 port 0, closed again at once (no connection, so nothing lingers). A fixed range could be
 * taken: macOS hands 49152-65535 to other programs' outgoing connections, and tools/talk_run.py's pairs
 * use 48100-48899; the master binds once and never retries (link_net.c), so a taken port failed the
 * test at random. fallback (44000-47999, never a range of the above) when the probe itself fails. */
static int free_port(int fallback){
    int fd=socket(AF_INET,SOCK_STREAM,0),port=0;
    struct sockaddr_in at={.sin_family=AF_INET};at.sin_addr.s_addr=htonl(INADDR_LOOPBACK);socklen_t size=sizeof(at);
    if(fd>=0&&!bind(fd,(struct sockaddr *)&at,sizeof(at))&&!getsockname(fd,(struct sockaddr *)&at,&size))port=ntohs(at.sin_port);
    if(fd>=0)close(fd);
    return port>0?port:fallback;
}
static bool wait_state(int ms,LabSnapshot *out,LinkFrame *frame){
    for(int i=0;i<ms/5;i++){*frame=link_secondary_frame(.005,out);if(frame->have_state&&frame->connected&&!frame->stale)return true;wait_ms(5);}
    return false;
}
static void test_network(void){
    int port=free_port(46000+(int)(getpid()%1000));
    LinkConfig mc,sc;link_config_defaults(&mc,LINK_ROLE_PRIMARY);link_config_defaults(&sc,LINK_ROLE_SECONDARY);
    /* LAB_LINK_TEST_LOCAL=1 (make check on the development Mac): the master listens on loopback only and
     * neither end uses discovery, so no beacon leaves this machine; the discovery check is skipped. */
    const char *local_only=getenv("LAB_LINK_TEST_LOCAL");bool local=local_only&&*local_only&&strcmp(local_only,"0");
    if(local){snprintf(mc.bind_host,sizeof mc.bind_host,"127.0.0.1");mc.discovery=sc.discovery=false;}
    mc.port=sc.port=port;snprintf(sc.master_host,sizeof(sc.master_host),"127.0.0.1");
    static LabSnapshot s,out;LinkFrame frame;LinkInfo info;
    link_master_blob(LINK_BLOB_ACQ_REPLAY,"recording.tsv","# acquisition-v1 source=modeled\n",32);
    CHECK(link_master_start(&mc),"master starts listening on %d",port);
    make_state(&s,12.0,false,1,0,40);link_master_publish(&s,0,-1);
    CHECK(link_secondary_start(&sc),"secondary starts");
    CHECK(wait_state(3000,&out,&frame),"secondary receives a full state after the handshake");
    CHECK(out.version==LAB_SNAPSHOT_VERSION&&!strcmp(out.bot_white,"pc_tb_killer_TT_ID_PV_SEE")&&out.score_cp==-37&&!memcmp(out.final_board,START,64),"state content arrived intact");
    LinkBlob blob;CHECK(link_secondary_take_blob(&blob)&&blob.kind==LINK_BLOB_ACQ_REPLAY&&blob.size==32&&!strcmp(blob.name,"recording.tsv"),"recorded-input blob delivered on connect");
    if(blob.data)free(blob.data);
    link_secondary_set_ready(true);wait_ms(100);link_master_info(&info);
    CHECK(info.phase==LINK_UP&&info.peer_ready&&info.connects==1&&info.peer_w==1024&&info.caps==LINK_CAPS_PHASE2,"master sees the secondary as connected and ready (%s)",info.text);

    /* Free-running playback over the real link: both ends share this process's clock. */
    double t=12.0,worst=0;uint64_t start=link_now_us(),last=start;bool paused=false;
    for(int i=0;i<140;i++){
        wait_ms(14);uint64_t now=link_now_us();double dt=(now-last)/1e6;if(!paused)t+=dt;last=now;
        make_state(&s,t,paused,1,0,40);link_master_publish(&s,0,-1);
        frame=link_secondary_frame(dt,&out);
        if(i>40){double error=fabs(out.time-(t+(link_now_us()-last)/1e6));if(error>worst)worst=error;}
    }
    CHECK(worst<.03,"display tracks the master over TCP within 30 ms (worst %.1f ms)",worst*1000);
    link_secondary_info(&info);printf("  network: worst tracking error %.2f ms, round trip %.3f ms, %u states received\n",worst*1000,info.rtt_ms,info.states);

    /* Commands: applied once, idempotent, and dropped when stale. */
    link_secondary_command(LINK_CMD_SET_PAUSED,1);link_secondary_command(LINK_CMD_SET_PAUSED,1);wait_ms(80);
    unsigned mask=link_master_commands(&s);CHECK(mask==LAB_CMD_PAUSE,"two identical pause requests toggle pause exactly once (mask %u)",mask);
    paused=true;make_state(&s,t,true,1,0,40);link_master_publish(&s,0,-1);wait_ms(80);
    frame=link_secondary_frame(.016,&out);CHECK(out.paused&&out.time==t,"both displays converge on the paused time exactly");
    link_secondary_command(LINK_CMD_SET_PAUSED,1);wait_ms(60);CHECK(link_master_commands(&s)==0,"pause request against an already paused show does nothing");
    link_secondary_command(LINK_CMD_NEXT_PHASE,LAB_PHASE_SYSTEM);wait_ms(60);CHECK(link_master_commands(&s)==0,"next-phase issued against a phase the show already left is dropped");
    link_secondary_command(LINK_CMD_NEXT_PHASE,LAB_PHASE_TREE);link_secondary_command(LINK_CMD_STEP,-1);link_secondary_command(LINK_CMD_INSPECT,0);wait_ms(60);
    CHECK(link_master_commands(&s)==(LAB_CMD_NEXT|LAB_CMD_BACK|LAB_CMD_INSPECT),"next/back/inspect arrive as the master loop's command bits");
    CHECK(link_master_commands(&s)==0,"commands are consumed once");

    /* The interlude reaches the display at once, with a clock that agrees with the master's. */
    LinkShow show={.active=1,.segment=1,.segments=2,.epoch=1,.base_us=link_now_us(),.base_seconds=0,.rate=1,.black_seconds=1,.title_seconds=8,.video_start=0,.video_end=260};
    snprintf(show.title,sizeof(show.title),"Color Test 1/2");
    link_master_show(&show);link_master_publish(&s,0,-1);
    bool got_show=false;for(int i=0;i<200&&!got_show;i++){frame=link_secondary_frame(.005,&out);got_show=frame.show.active&&frame.show.epoch==1;if(!got_show)wait_ms(5);}
    double show_error=fabs(link_show_time(&frame.show,frame.master_us)-link_show_time(&show,link_now_us()));
    CHECK(got_show&&!strcmp(frame.show.title,"Color Test 1/2")&&frame.show.video_end==260,"the interlude arrives in STATE");
    CHECK(show_error<.002,"both displays agree on the interlude time within 2 ms (%.3f ms)",show_error*1000);
    show.active=0;link_master_show(&show);link_master_publish(&s,0,-1);
    bool cleared=false;for(int i=0;i<200&&!cleared;i++){frame=link_secondary_frame(.005,&out);cleared=!frame.show.active;if(!cleared)wait_ms(5);}
    CHECK(cleared,"the end of the interlude arrives in STATE");

    /* Scope telemetry capture and shared-pointer traffic. */
    static LinkVgaCapture capture;for(size_t i=0;i<sizeof(capture.codes);i++)((uint8_t*)capture.codes)[i]=(uint8_t)(rng()&63);
    capture.segment=1;uint32_t id=link_master_vga_capture(&capture);link_master_publish(&s,id,1);wait_ms(120);
    frame=link_secondary_frame(.016,&out);const LinkVgaCapture *got=link_secondary_vga(frame.vga_capture);
    CHECK(id&&frame.vga_capture==id&&got&&!memcmp(got->codes,capture.codes,sizeof(capture.codes))&&got->segment==1,"scope capture %u arrives intact and is referenced by STATE",id);
    LinkPointer pointer={.focus=1,.x=100,.y=200,.buttons=1};link_master_send_pointer(&pointer);
    LinkInput input={.dx=3,.dy=-2,.buttons=1,.key_count=1,.keys={{32,1}}};link_secondary_input(&input);wait_ms(60);
    LinkPointer pointers[8];LinkInput inputs[8];
    CHECK(link_secondary_take_pointer(pointers,8)==1&&pointers[0].x==100&&pointers[0].buttons==1,"pointer state reaches the secondary");
    CHECK(link_master_take_input(inputs,8)==1&&inputs[0].dx==3&&inputs[0].key_count==1&&inputs[0].keys[0].key==32,"raw input reaches the master");

    /* Secondary restarts (power cycle): reconnect, full resync, capture resent. */
    link_secondary_stop();wait_ms(100);link_master_info(&info);CHECK(info.phase==LINK_DOWN&&info.drops==1,"master notices the secondary leaving (%s)",info.text);
    CHECK(link_secondary_start(&sc)&&wait_state(3000,&out,&frame),"restarted secondary reconnects and is resynchronised");
    CHECK(out.paused&&out.time==t,"resynchronised state matches the master");
    wait_ms(100);frame=link_secondary_frame(.016,&out);CHECK(link_secondary_vga(frame.vga_capture)!=NULL,"live scope capture is resent after a reconnect");
    link_secondary_command(LINK_CMD_RESUME,0);wait_ms(80);CHECK(link_master_commands(&s)==LAB_CMD_RESUME,"commands work after the reconnect");

    /* Master restarts (new session): the display returns without being restarted. */
    link_master_stop();wait_ms(150);frame=link_secondary_frame(.016,&out);
    CHECK(!frame.connected&&frame.have_state,"display keeps its last state and reports the lost link");
    link_secondary_info(&info);printf("  after master stop: %s\n",info.text);
    CHECK(link_master_start(&mc),"master restarts");
    make_state(&s,3.0,false,2,7,36);link_master_publish(&s,0,-1);
    bool back=false;for(int i=0;i<1200&&!back;i++){frame=link_secondary_frame(.005,&out);back=frame.connected&&!frame.stale&&out.game_turn==2;wait_ms(5);}
    CHECK(back&&out.tree_duration==36&&fabs(out.time-3.0)<.5,"display rejoins a restarted master and adopts its new session state");
    link_secondary_stop();

    /* Discovery: no configured address, the display finds the master by its beacon. */
    if(local)printf("  discovery check skipped (LAB_LINK_TEST_LOCAL: no beacon leaves this machine)\n");
    else{sc.master_host[0]=0;CHECK(link_secondary_start(&sc)&&wait_state(5000,&out,&frame),"display discovers the master by UDP beacon");
        link_secondary_stop();}

    /* An incompatible peer gets a readable refusal, not silence. */
    int fd=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in to={.sin_family=AF_INET,.sin_port=htons((uint16_t)port)};to.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    CHECK(!connect(fd,(struct sockaddr*)&to,sizeof(to)),"raw client connects");
    LinkHello hello={.major=99,.role=LINK_ROLE_SECONDARY,.schema=LAB_SNAPSHOT_VERSION};uint8_t packet[LINK_SMALL_MAX_BYTES],reply[LINK_SMALL_MAX_BYTES];
    size_t n=link_encode_hello(&hello,packet+LINK_HEADER_BYTES,sizeof(packet)-LINK_HEADER_BYTES);link_encode_header(packet,LINK_MSG_HELLO,packet+LINK_HEADER_BYTES,(uint32_t)n);
    CHECK(send(fd,packet,LINK_HEADER_BYTES+n,0)==(ssize_t)(LINK_HEADER_BYTES+n),"raw HELLO sent");
    size_t got_bytes=0;for(int i=0;i<100&&got_bytes<LINK_HEADER_BYTES+8;i++){ssize_t k=recv(fd,reply+got_bytes,sizeof(reply)-got_bytes,MSG_DONTWAIT);if(k>0)got_bytes+=(size_t)k;else wait_ms(10);}
    LinkHeader header;LinkReject reject={0};
    CHECK(got_bytes>=LINK_HEADER_BYTES&&link_decode_header(reply,&header)&&header.type==LINK_MSG_REJECT&&link_decode_reject(reply+LINK_HEADER_BYTES,header.length,&reject)&&reject.code==LINK_REJECT_VERSION,
          "protocol-version mismatch is refused with a reason: %s",reject.reason);
    close(fd);link_master_stop();
}

/* ==================================================================================================
 * The talk (schema 13, protocol 1.4): the PLAY section's player fields, SECOND, STATUS.view, the clamps,
 * the slide's clock, the allow range, and the urgent switch over loopback.
 * ================================================================================================== */

/* A game in progress as the game's fill_view() shapes it, with every field of schema 13 set. */
static void make_play(PlayView *v){
    memset(v,0,sizeof(*v));
    v->phase=PLAY_BOT_THINKING;v->options=(PlayOptions){.color=PLAY_BLACK,.clock_minutes=30,.bot_seconds=10,.bot=2};
    for(int i=0;i<64;i++)v->board[i]=i<16?(uint8_t)(1+i%6):i>=48?(uint8_t)((1+i%6)|8):0;
    v->sensed=~0ull;v->red=1ull<<52;v->green=1ull<<12;v->wrong=1ull<<33;v->last_from=12;v->last_to=28;
    snprintf(v->title,sizeof(v->title),"BOT THINKING");snprintf(v->detail,sizeof(v->detail),"The bot is choosing its move.");
    v->timed=1;v->clock=1711.25;v->bot_left=7.2;
    snprintf(v->moves,sizeof(v->moves),"1. e4 e5 2. Nf3 Nc6 3. Bb5 a6");snprintf(v->seg,sizeof(v->seg)," 7.20");
    v->lamps=2;v->can_undo=1;v->input_board=1;v->chessboard_online=1;v->squares_sensed=64;
    v->game_id=3;v->move_count=6;v->result=PLAY_RESULT_NONE;v->in_check=1;v->side_to_move=PLAY_WHITE;v->held=PLAY_HELD_INPUT_SLIDE;
    v->taken[PLAY_WHITE][0]=1|8;v->taken[PLAY_WHITE][1]=3|8;v->taken[PLAY_BLACK][0]=2;
    v->eval_source=PLAY_EVAL_SEARCH;v->eval_cp=-135;v->eval_depth=8;
    snprintf(v->bot_name,sizeof(v->bot_name),"V8 +KILLERS");snprintf(v->bot_function,sizeof(v->bot_function),"pc_tb_killer_TT_ID_PV_SEE");
    v->bot_depth=8;v->bot_working=9;v->bot_depth_cap=10;v->bot_nodes=1204331;v->bot_tt_hits=88412;v->bot_nps=412345.5;v->bot_used=9.84;
    snprintf(v->bot_line,sizeof(v->bot_line),"Nf6 O-O Be7 Re1 b5 Bb3 d6 c3");
    v->setup_row=PLAY_ROW_THINK;   /* minor 6 */
    v->options.depth=7;v->bot_elo=2150;   /* minor 7 */
    v->bot_flags=PLAY_BOT_UNTIMED|PLAY_BOT_ELO_FLOOR;v->bot_elapsed=123.25;   /* minor 8 */
}
static void full(char *field,size_t size){memset(field,'x',size);} /* no terminator: the longest a field can travel */
/* The bot's search tree while it thinks (minor 5, lane game-view): `rows` root moves, the first the best, one
 * being searched, the rest refuted with one reply searched and the others cut off; names of seven letters
 * when `longest` (the most a row's name can be). */
static void make_tree(PlayView *v,int rows,bool longest){
    PlayTree *t=&v->tree;memset(t,0,sizeof(*t));
    v->bot_total=83.25;t->depth=9;t->completed=8;t->count=(uint8_t)rows;t->more=3;t->searching=(int8_t)(rows>2?2:-1);
    t->positions=3048106;t->completed_positions=2105904;
    for(int i=0;i<rows;i++){
        PlayTreeMove *m=&t->move[i];
        if(longest)memset(m->san,'Q',sizeof(m->san)-1);else snprintf(m->san,sizeof(m->san),"%c%d",'a'+i%8,1+i%8);
        m->state=i==2?PLAY_TREE_SEARCHING:PLAY_TREE_DONE;m->bound=i==0?PLAY_TREE_EXACT:PLAY_TREE_AT_LEAST;m->flags=i==0?PLAY_TREE_BEST:i>2?PLAY_TREE_OLDER:0;
        m->depth=(uint8_t)(i>2?8:9);m->score=(int16_t)(10+i);m->replies=32;m->searched=(uint8_t)(i==0?32:i==2?5:1);m->cut=(uint8_t)(i==0||i==2?0:31);
        m->best_reply=(int8_t)(i==2?-1:0);m->positions=(uint32_t)(865630/(i+1));
    }
}
/* The talk's fields with every byte defined: LabSecond has padding before base_us, and these tests
 * compare whole snapshots with memcmp (a compound literal leaves padding unspecified). */
static void set_second(LabSecond *s,int32_t view,int32_t companion,uint32_t epoch,uint64_t base_us,double base_seconds,double rate,
                       int32_t slide,int32_t slides,const char *id){
    memset(s,0,sizeof(*s));
    s->view=view;s->companion=companion;s->epoch=epoch;s->base_us=base_us;s->base_seconds=base_seconds;s->rate=rate;s->slide=slide;s->slides=slides;
    snprintf(s->slide_id,sizeof(s->slide_id),"%s",id);
}
/* The section with this id inside an encoded STATE: its body's offset and size. */
static bool find_section(const uint8_t *in,size_t len,uint16_t id,size_t *at,size_t *size){
    LinkReader r;lr_init(&r,in,len);lr_u64(&r);lr_u32(&r);lr_u64(&r);lr_u32(&r);uint32_t count=lr_u32(&r);
    for(uint32_t i=0;i<count&&!r.error;i++){
        uint16_t sid=lr_u16(&r);lr_u16(&r);uint32_t n=lr_u32(&r);
        if(r.error||n>lr_left(&r))return false;
        if(sid==id){*at=r.pos;*size=n;return true;}
        lr_skip(&r,n);
    }
    return false;
}

/* One clamp: a talk STATE whose field holds `sent` must decode with `expected` in that field. */
static LabSnapshot clamp_in,clamp_out;
static void clamp_reset(void){
    make_state(&clamp_in,6,false,2,3,40);clamp_in.play_mode=1;make_play(&clamp_in.play);
    set_second(&clamp_in.second,LAB_SECOND_PAGE,17,2,5,1,1,1,26,"rfid_smith");
}
static bool clamp_trip(void){
    static uint8_t buffer[LINK_STATE_MAX_BYTES];LinkStateMeta meta=DURATIONS,meta2;meta.session=1;meta.seq=1;
    size_t n=link_encode_state(&meta,&clamp_in,buffer,sizeof(buffer));
    return n&&link_decode_state(buffer,n,&meta2,&clamp_out);
}
#define CLAMP(field,sent,expected) do{clamp_reset();clamp_in.field=(sent);bool trip=clamp_trip(); \
    CHECK(trip&&clamp_out.field==(expected),"clamp %s: %g arrives as %g (got %g)",#field,(double)(sent),(double)(expected),(double)clamp_out.field);}while(0)

/* Minor 5 (lane game-view): the bot's search tree and its time at PLAY's end. An older peer skips them; a
 * 1.4 master's PLAY reads as a game with no tree; a tree cut short is malformed; every row is clamped. */
static void test_tree_wire(void){
    static uint8_t buffer[LINK_STATE_MAX_BYTES];static LabSnapshot a,b;LinkStateMeta meta=DURATIONS,meta2;meta.session=5;meta.seq=9;
    make_state(&a,6,false,2,3,40);a.play_mode=1;make_play(&a.play);make_tree(&a.play,30,false);
    size_t n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(n>0&&link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),"PLAY with a tree of 30 moves: the whole snapshot round trips (%zu bytes)",n);
    CHECK(b.play.tree.depth==9&&b.play.tree.count==30&&b.play.tree.searching==2&&b.play.tree.move[0].flags==PLAY_TREE_BEST&&b.play.bot_total==83.25,
          "the tree's depth, rows, the move searched now, the best move and the bot's time arrive");
    size_t at=0,size=0;CHECK(find_section(buffer,n,LINK_SEC_PLAY,&at,&size)&&at+size==n,"PLAY is the last section here");
    size_t rows=0;for(int i=0;i<30;i++)rows+=2+strlen(a.play.tree.move[i].san)+14;
    size_t tail=8+19+rows+1+8+9;   /* minor 5's bytes, minor 6's one, minor 7's eight, minor 8's nine */
    /* a 1.4 master: PLAY ends after options.bot; this build reads a game with no tree and no time */
    LinkWriter patch;lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-tail));
    CHECK(link_decode_state(buffer,n-tail,&meta2,&b)&&b.play_mode&&b.play.tree.depth==0&&b.play.tree.count==0&&b.play.bot_total==0&&b.play.bot_nodes==a.play.bot_nodes,
          "a 1.4 PLAY section (without the %zu bytes of minors 5 to 8) is a game with no tree",tail);
    /* a 1.5 master: the tree, and no set-up row after it */
    lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-18));
    CHECK(link_decode_state(buffer,n-18,&meta2,&b)&&b.play.tree.count==30&&b.play.setup_row==PLAY_ROW_NONE&&b.play.options.depth==0&&b.play.bot_flags==0,
          "a 1.5 PLAY section (without minor 6's byte, minor 7's and minor 8's) has its tree and no set-up row");
    /* a 1.6 master: the row, and no depth or estimate after it */
    lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-17));
    CHECK(link_decode_state(buffer,n-17,&meta2,&b)&&b.play.setup_row==PLAY_ROW_THINK&&b.play.options.depth==0&&b.play.bot_elo==0&&b.play.bot_flags==0,
          "a 1.6 PLAY section (without minor 7's eight bytes and minor 8's nine) has its row, and no depth limit or estimate");
    /* a 1.7 master: the depth limit and the estimate, and no flags: a timed bot, a plain estimate */
    lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-9));
    CHECK(link_decode_state(buffer,n-9,&meta2,&b)&&b.play.options.depth==7&&b.play.bot_elo==2150&&b.play.bot_flags==0&&b.play.bot_elapsed==0,
          "a 1.7 PLAY section (without minor 8's nine bytes) has the depth limit and the estimate, a timed bot");
    lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)size);
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.play.options.depth==7&&b.play.bot_elo==2150,"minor 7: the depth limit and the estimate arrive");
    CHECK(b.play.bot_flags==(PLAY_BOT_UNTIMED|PLAY_BOT_ELO_FLOOR)&&b.play.bot_elapsed==123.25,"minor 8: no time limit, the estimate a floor, "
          "the seconds it has thought arrive");
    /* a tree cut anywhere inside is malformed, never half a tree */
    int refused=0,tried=0;
    for(size_t cut=19;cut<tail;cut+=cut<57?1:13){   /* (cuts of 1-18 bytes end inside minors 6 to 8: an older PLAY) */
        lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-cut));tried++;
        refused+=!link_decode_state(buffer,n-cut,&meta2,&b);
    }
    CHECK(refused==tried,"a tree cut short is refused (%d of %d cuts)",refused,tried);
    lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)size);
    /* a 1.5 PLAY read by a 1.4 peer: its fields end before the tree, which it skips as trailing bytes; here the
     * section's own length keeps the next section in step (checked by appending SECOND after it) */
    set_second(&a.second,LAB_SECOND_PLAYER,0,4,5,0,1,3,26,"sys_blocks");
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.second.view==LAB_SECOND_PLAYER&&!strcmp(b.second.slide_id,"sys_blocks")&&b.play.tree.count==30,
          "a section after the tree is read in step");
    /* no tree: minor 5 is 27 bytes (the time and an empty tree's header); each row adds its own */
    make_state(&a,6,false,2,3,40);a.play_mode=1;make_play(&a.play);
    size_t plain=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    make_tree(&a.play,30,false);
    CHECK(link_encode_state(&meta,&a,buffer,sizeof(buffer))-plain==rows,"30 rows add %zu bytes to the 27 of minor 5",rows);
    /* the clamps: a row's counts add up, the best reply is one searched, unknown states and flags are dropped */
    make_state(&a,6,false,2,3,40);a.play_mode=1;make_play(&a.play);make_tree(&a.play,4,false);
    PlayTreeMove *m=a.play.tree.move;
    m[0].state=7;m[0].bound=9;m[0].flags=0xFF;m[1].searched=40;m[1].cut=0;m[1].best_reply=39;m[2].cut=200;m[3].best_reply=-5;m[3].depth=150;
    a.play.tree.searching=9;a.play.bot_total=-4;
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b),"a tree with values out of range still decodes");
    const PlayTreeMove *r=b.play.tree.move;
    CHECK(r[0].state==PLAY_TREE_WAITING&&r[0].bound==PLAY_TREE_EXACT&&r[0].flags==(PLAY_TREE_BEST|PLAY_TREE_TABLE|PLAY_TREE_OLDER),
          "an unknown state reads as waiting, an unknown bound as exact, unknown flags are dropped");
    CHECK(r[1].searched==r[1].replies&&r[1].best_reply==-1&&r[2].cut==r[2].replies-r[2].searched&&r[3].best_reply==-1&&r[3].depth==0,
          "searched and cut never pass the replies; the best reply is one of the searched");
    CHECK(b.play.tree.searching==-1&&b.play.bot_total==0,"a searched row past the rows reads as none; a negative time as 0");
    make_tree(&a.play,4,false);a.play.tree.depth=0;
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.play.tree.count==0&&b.play.tree.depth==0,"rows without a depth are no tree");
    make_tree(&a.play,4,false);a.play.tree.depth=100;
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.play.tree.count==0,"a depth past 99 is no tree");
    printf("  the search tree: %zu bytes for 30 moves; a 1.4 PLAY reads as no tree\n",tail);
}

static void test_talk_wire(void){
    static uint8_t buffer[LINK_STATE_MAX_BYTES];static LabSnapshot a,b;LinkStateMeta meta=DURATIONS,meta2;size_t n;
    meta.session=0xABCDEF;meta.seq=77;meta.master_us=999;meta.epoch=3;
    /* PLAY as --play sends it: the whole snapshot survives, and no SECOND section travels (AUTO). */
    make_state(&a,6,false,2,3,40);a.play_mode=1;make_play(&a.play);
    size_t play=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(play>0&&link_decode_state(buffer,play,&meta2,&b)&&!memcmp(&a,&b,sizeof(a))&&!memcmp(&meta,&meta2,sizeof(meta)),"PLAY round trip: the whole snapshot (%zu bytes)",play);
    CHECK(b.play_mode==1&&b.second.view==LAB_SECOND_AUTO&&b.play.options.bot==2&&b.play.bot_nodes==1204331&&!strcmp(b.play.bot_line,"Nf6 O-O Be7 Re1 b5 Bb3 d6 c3"),
          "no SECOND section reads as AUTO; the player fields and options.bot arrive");
    for(size_t cut=0;cut<play;cut+=cut<play-400?67:1)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated PLAY STATE (%zu of %zu) rejected",cut,play);
    /* A PLAY section of protocol 1.3 (no player fields) is malformed: both Pis are rebuilt together. */
    size_t at=0,size=0;CHECK(find_section(buffer,play,LINK_SEC_PLAY,&at,&size)&&at+size==play,"PLAY is the last section here");
    size_t tail=107+6+strlen(a.play.bot_name)+strlen(a.play.bot_function)+strlen(a.play.bot_line)+8+19+1;   /* minor 4's fields, minor 5's (no rows), minor 6's */
    LinkWriter patch;lw_init(&patch,buffer+at-4,4);lw_u32(&patch,(uint32_t)(size-tail));
    CHECK(size>tail&&!link_decode_state(buffer,play-tail,&meta2,&b),"a 1.3 PLAY section, without the %zu bytes of player fields, is refused",tail);
    /* SECOND: 8 bytes of section header, 44 fixed bytes and the slide's id. */
    make_state(&a,6,false,2,3,40);a.play_mode=1;make_play(&a.play);
    set_second(&a.second,LAB_SECOND_PAGE,17,41,123456789,12.5,1,7,26,"rfid_smith");
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(n==play+8+44+2+10&&link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a)),"SECOND round trip: the whole snapshot (%zu bytes, %zu more)",n,n-play);
    for(size_t cut=play;cut<n;cut++)CHECK(!link_decode_state(buffer,cut,&meta2,&b),"truncated SECOND section (%zu of %zu) rejected",cut,n);
    a.second.view=LAB_SECOND_AUTO;n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(n==play&&link_decode_state(buffer,n,&meta2,&b)&&b.second.view==LAB_SECOND_AUTO&&b.second.epoch==0&&!b.second.slide_id[0],"view AUTO sends no SECOND section: everything in it reads 0");
    /* A game whose new fields are unknown (all zero) arrives as unknown; no game, no PLAY section. */
    make_state(&a,6,false,2,3,40);a.play_mode=1;a.play.phase=PLAY_SETUP;a.play.last_from=a.play.last_to=-1;
    n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a))&&b.play.eval_source==PLAY_EVAL_NONE&&!b.play.bot_name[0]&&!b.play.taken[0][0],"unknown player fields stay unknown");
    make_state(&a,6,false,2,3,40);n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&!b.play_mode&&!memcmp(&a,&b,sizeof(a)),"no game: no PLAY section");

    /* PLAY beside INSPECT, BOARDIO, SECOND and SHOW, in all 16 combinations. */
    LinkStateMeta shown=meta;
    shown.show=(LinkShow){.active=1,.segment=1,.segments=1,.epoch=7,.base_us=123456789,.base_seconds=3.5,.rate=1,.black_seconds=1,.title_seconds=8,.video_start=0,.video_end=30};
    snprintf(shown.show.title,sizeof(shown.show.title),"Video");
    size_t largest=0;
    for(int mask=0;mask<16;mask++){
        make_state(&a,40+64+23+29,false,2,3,40);a.play_mode=1;make_play(&a.play);
        if(mask&1){LabInspect *v=&a.inspect;v->active=1;v->generation=5;v->kind=LAB_INSPECT_LEAF;v->move_from=12;v->move_to=28;memcpy(v->board,START,64);snprintf(v->path,sizeof(v->path),"e4 e5 Nf3");}
        if(mask&2){LabBoardIO *bio=&a.live_board;bio->status=LAB_BOARD_LIVE;bio->value=1234;bio->count=LAB_BOARD_EVENTS;
            for(int i=0;i<LAB_BOARD_EVENTS;i++){bio->events[i].seq=1000+(uint32_t)i;bio->events[i].kind=LAB_BEV_BUTTON;snprintf(bio->events[i].raw,sizeof(bio->events[i].raw),"@BTN 2 1 %d",i);}}
        if(mask&4)set_second(&a.second,LAB_SECOND_TIMELINE,0,3,99,2,1,14,26,"ctrl_board");
        const LinkStateMeta *m=mask&8?&shown:&meta;
        n=link_encode_state(m,&a,buffer,sizeof(buffer));if(n>largest)largest=n;
        CHECK(n>0&&link_decode_state(buffer,n,&meta2,&b)&&!memcmp(&a,&b,sizeof(a))&&!memcmp(m,&meta2,sizeof(meta2)),
              "PLAY with inspect=%d board=%d second=%d show=%d: round trip (%zu bytes)",mask&1,(mask>>1)&1,(mask>>2)&1,(mask>>3)&1,n);
    }
    printf("  PLAY beside every other section: up to %zu bytes with realistic text\n",largest);

    /* The largest possible STATE: every optional section, every text field full to its last byte. */
    make_state(&a,6,true,2,3,40);
    full(a.live_status,sizeof(a.live_status));for(int i=0;i<10;i++)full(a.pv_san[i],sizeof(a.pv_san[i]));
    full(a.bot_white,sizeof(a.bot_white));full(a.bot_black,sizeof(a.bot_black));full(a.detected_san,sizeof(a.detected_san));full(a.own_move_san,sizeof(a.own_move_san));
    full(a.acquisition.source,sizeof(a.acquisition.source));full(a.acquisition.replay_error,sizeof(a.acquisition.replay_error));
    LinkStateMeta most=shown;full(most.show.title,sizeof(most.show.title));full(most.show.line1,sizeof(most.show.line1));full(most.show.line2,sizeof(most.show.line2));
    a.inspect.active=1;full(a.inspect.san,sizeof(a.inspect.san));full(a.inspect.path,sizeof(a.inspect.path));full(a.inspect.headline,sizeof(a.inspect.headline));
    for(int i=0;i<LAB_INSPECT_LINES;i++)full(a.inspect.lines[i],sizeof(a.inspect.lines[i]));
    a.live_board.status=LAB_BOARD_LIVE;full(a.live_board.firmware,sizeof(a.live_board.firmware));full(a.live_board.port,sizeof(a.live_board.port));
    a.live_board.count=LAB_BOARD_EVENTS;for(int i=0;i<LAB_BOARD_EVENTS;i++)full(a.live_board.events[i].raw,sizeof(a.live_board.events[i].raw));
    a.play_mode=1;make_play(&a.play);full(a.play.title,sizeof(a.play.title));full(a.play.detail,sizeof(a.play.detail));full(a.play.moves,sizeof(a.play.moves));
    full(a.play.seg,sizeof(a.play.seg));full(a.play.bot_name,sizeof(a.play.bot_name));full(a.play.bot_function,sizeof(a.play.bot_function));full(a.play.bot_line,sizeof(a.play.bot_line));
    make_tree(&a.play,PLAY_TREE_MOVES,true);              /* the bot's search tree, every row, every name its longest */
    set_second(&a.second,LAB_SECOND_PAGE,17,1,1,1,1,1,2,"");full(a.second.slide_id,sizeof(a.second.slide_id));
    n=link_encode_state(&most,&a,buffer,sizeof(buffer));
    printf("  the largest possible STATE: %zu bytes; LINK_STATE_MAX_BYTES %d, of which three quarters is %d\n",n,LINK_STATE_MAX_BYTES,LINK_STATE_MAX_BYTES*3/4);
    CHECK(n>0&&n<=(size_t)LINK_STATE_MAX_BYTES*3/4,"the largest possible STATE (%zu bytes) leaves a quarter of LINK_STATE_MAX_BYTES (%d) free",n,LINK_STATE_MAX_BYTES);
    CHECK(link_decode_state(buffer,n,&meta2,&b)&&b.play_mode&&b.inspect.active&&b.live_board.count==LAB_BOARD_EVENTS&&meta2.show.active&&b.second.view==LAB_SECOND_PAGE&&
          b.play.tree.count==PLAY_TREE_MOVES&&!memcmp(&a.play.tree,&b.play.tree,sizeof(a.play.tree)),"the largest possible STATE decodes with every section, the whole tree among them");
    CHECK(strlen(b.play.moves)==sizeof(b.play.moves)-1&&strlen(b.play.bot_line)==sizeof(b.play.bot_line)-1&&strlen(b.play.bot_function)==sizeof(b.play.bot_function)-1&&
          strlen(b.second.slide_id)==sizeof(b.second.slide_id)-1&&strlen(b.inspect.path)==sizeof(b.inspect.path)-1,"full text fields arrive terminated");
    CHECK(link_encode_state(&most,&a,buffer,n-1)==0,"the encoder reports a buffer one byte too small");

    /* Every clamp: a value just inside its range arrives as sent, one just outside as the safe value. */
    CLAMP(play.phase,PLAY_OVER,PLAY_OVER);CLAMP(play.phase,PLAY_OVER+1,PLAY_IDLE);CLAMP(play.phase,-1,PLAY_IDLE);
    CLAMP(play.options.color,PLAY_BLACK,PLAY_BLACK);CLAMP(play.options.color,2,PLAY_WHITE);CLAMP(play.options.color,-1,PLAY_WHITE);
    CLAMP(play.options.bot,15,15);CLAMP(play.options.bot,16,0);CLAMP(play.options.bot,-1,0);
    CLAMP(play.setup_row,PLAY_ROW_THINK,PLAY_ROW_THINK);CLAMP(play.setup_row,PLAY_ROWS+1,PLAY_ROW_NONE);
    CLAMP(play.setup_row,PLAY_ROW_DEPTH,PLAY_ROW_DEPTH);CLAMP(play.options.depth,7,7);CLAMP(play.options.depth,100,0);CLAMP(play.options.depth,-1,0);
    CLAMP(play.bot_elo,2150,2150);CLAMP(play.bot_elo,4001,0);CLAMP(play.bot_elo,-5,0);
    CLAMP(play.bot_flags,PLAY_BOT_UNTIMED|PLAY_BOT_ELO_FLOOR,PLAY_BOT_UNTIMED|PLAY_BOT_ELO_FLOOR);CLAMP(play.bot_flags,7,3);CLAMP(play.bot_flags,4,0);
    CLAMP(play.bot_elapsed,1e6,1e6);CLAMP(play.bot_elapsed,1e6+1,0);CLAMP(play.bot_elapsed,-.5,0);CLAMP(play.bot_elapsed,NAN,0);
    CLAMP(play.last_from,-1,-1);CLAMP(play.last_from,63,63);CLAMP(play.last_from,64,-1);CLAMP(play.last_from,-2,-1);
    CLAMP(play.last_to,-1,-1);CLAMP(play.last_to,63,63);CLAMP(play.last_to,64,-1);CLAMP(play.last_to,-2,-1);
    CLAMP(play.clock,1e6,1e6);CLAMP(play.clock,1e6+1,0);CLAMP(play.clock,-.5,0);CLAMP(play.clock,NAN,0);CLAMP(play.clock,INFINITY,0);
    CLAMP(play.bot_left,1e6,1e6);CLAMP(play.bot_left,1e6+1,0);CLAMP(play.bot_left,-.5,0);CLAMP(play.bot_left,NAN,0);
    CLAMP(play.game_id,INT32_MAX,INT32_MAX);CLAMP(play.game_id,0,0);CLAMP(play.game_id,-1,0);
    CLAMP(play.move_count,4096,4096);CLAMP(play.move_count,4097,0);CLAMP(play.move_count,-1,0);
    CLAMP(play.result,PLAY_RESULT_DRAW,PLAY_RESULT_DRAW);CLAMP(play.result,PLAY_RESULT_DRAW+1,PLAY_RESULT_NONE);CLAMP(play.result,-1,PLAY_RESULT_NONE);
    CLAMP(play.in_check,0,0);CLAMP(play.in_check,1,1);CLAMP(play.in_check,7,1);
    CLAMP(play.side_to_move,PLAY_BLACK,PLAY_BLACK);CLAMP(play.side_to_move,2,PLAY_WHITE);CLAMP(play.side_to_move,255,PLAY_WHITE);
    CLAMP(play.held,PLAY_HELD_INPUT_SLIDE,PLAY_HELD_INPUT_SLIDE);CLAMP(play.held,PLAY_HELD_INPUT_SLIDE+1,PLAY_HELD_NO);
    CLAMP(play.eval_source,PLAY_EVAL_SEARCH,PLAY_EVAL_SEARCH);CLAMP(play.eval_source,PLAY_EVAL_SEARCH+1,PLAY_EVAL_NONE);CLAMP(play.eval_source,-1,PLAY_EVAL_NONE);
    CLAMP(play.eval_cp,32000,32000);CLAMP(play.eval_cp,-32000,-32000);CLAMP(play.eval_cp,32001,32000);CLAMP(play.eval_cp,INT32_MIN,-32000);
    CLAMP(play.eval_depth,99,99);CLAMP(play.eval_depth,100,0);CLAMP(play.eval_depth,-1,0);
    CLAMP(play.bot_depth,99,99);CLAMP(play.bot_depth,100,0);CLAMP(play.bot_depth,-1,0);
    CLAMP(play.bot_working,99,99);CLAMP(play.bot_working,100,0);CLAMP(play.bot_working,-1,0);
    CLAMP(play.bot_depth_cap,99,99);CLAMP(play.bot_depth_cap,100,0);CLAMP(play.bot_depth_cap,-1,0);
    CLAMP(play.bot_nps,1e12,1e12);CLAMP(play.bot_nps,2e12,0);CLAMP(play.bot_nps,-1,0);CLAMP(play.bot_nps,NAN,0);
    CLAMP(play.bot_used,1e6,1e6);CLAMP(play.bot_used,1e6+1,0);CLAMP(play.bot_used,-1,0);CLAMP(play.bot_used,INFINITY,0);
    CLAMP(second.view,LAB_SECOND_PAGE,LAB_SECOND_PAGE);CLAMP(second.view,LAB_SECOND_PAGE+1,LAB_SECOND_AUTO);CLAMP(second.view,-1,LAB_SECOND_AUTO);
    CLAMP(second.companion,65535,65535);CLAMP(second.companion,65536,0);CLAMP(second.companion,-1,0);
    CLAMP(second.base_seconds,1e6,1e6);CLAMP(second.base_seconds,1e6+1,0);CLAMP(second.base_seconds,-1,0);CLAMP(second.base_seconds,NAN,0);
    CLAMP(second.rate,100,100);CLAMP(second.rate,100.5,0);CLAMP(second.rate,-.1,0);CLAMP(second.rate,INFINITY,0);
    CLAMP(second.slide,9999,9999);CLAMP(second.slide,10000,0);CLAMP(second.slide,-1,0);
    CLAMP(second.slides,9999,9999);CLAMP(second.slides,10000,0);CLAMP(second.slides,-1,0);
    /* The captured pieces: the other side's pawn to queen; the first byte that is not one ends the list. */
    clamp_reset();uint8_t *w=clamp_in.play.taken[PLAY_WHITE];w[0]=1|8;w[1]=6|8;w[2]=2|8;
    CHECK(clamp_trip()&&clamp_out.play.taken[PLAY_WHITE][0]==(1|8)&&clamp_out.play.taken[PLAY_WHITE][1]==0&&clamp_out.play.taken[PLAY_WHITE][2]==0,"a king cannot be captured: the list ends there");
    clamp_reset();w=clamp_in.play.taken[PLAY_WHITE];w[0]=5|8;w[1]=2;w[2]=4|8;
    CHECK(clamp_trip()&&clamp_out.play.taken[PLAY_WHITE][0]==(5|8)&&clamp_out.play.taken[PLAY_WHITE][1]==0&&clamp_out.play.taken[PLAY_WHITE][2]==0,"White cannot have captured a white piece");
    clamp_reset();w=clamp_in.play.taken[PLAY_BLACK];w[0]=0x10|1;w[1]=3;
    CHECK(clamp_trip()&&clamp_out.play.taken[PLAY_BLACK][0]==0&&clamp_out.play.taken[PLAY_BLACK][1]==0,"a byte with bits above the colour ends the list");
    clamp_reset();for(int i=0;i<PLAY_TAKEN_MAX;i++){clamp_in.play.taken[PLAY_WHITE][i]=4|8;clamp_in.play.taken[PLAY_BLACK][i]=1+i%5;}
    CHECK(clamp_trip()&&clamp_out.play.taken[PLAY_WHITE][PLAY_TAKEN_MAX-2]==(4|8)&&clamp_out.play.taken[PLAY_WHITE][PLAY_TAKEN_MAX-1]==0&&
          clamp_out.play.taken[PLAY_BLACK][PLAY_TAKEN_MAX-2]==1+(PLAY_TAKEN_MAX-2)%5&&clamp_out.play.taken[PLAY_BLACK][PLAY_TAKEN_MAX-1]==0,
          "a full list keeps 15 pieces and always ends with 0");
    clamp_reset();
    CHECK(clamp_trip()&&!memcmp(clamp_in.play.taken,clamp_out.play.taken,sizeof(clamp_in.play.taken)),"valid lists of both sides arrive as sent");

    /* Arbitrary bytes in a talk STATE must never crash or leave the ranges. */
    int accepted=0;
    for(int i=0;i<20000;i++){
        make_state(&a,(rng()%2490)/10.0,false,1,0,40);a.play_mode=1;make_play(&a.play);
        set_second(&a.second,1+(int32_t)(rng()%3),16+(int32_t)(rng()%4),rng(),rng(),3,1,(int32_t)(rng()%26),26,"slide");
        n=link_encode_state(&meta,&a,buffer,sizeof(buffer));
        for(int k=0;k<1+(int)(rng()%6);k++)buffer[rng()%n]=(uint8_t)rng();
        if(link_decode_state(buffer,n,&meta2,&b)){
            accepted++;const PlayView *p=&b.play;const LabSecond *s=&b.second;
            bool lists=true;for(int side=0;side<2;side++){lists&=p->taken[side][PLAY_TAKEN_MAX-1]==0;
                for(int k=0;k<PLAY_TAKEN_MAX;k++)if(p->taken[side][k]){int t=p->taken[side][k]&7;lists&=t>=1&&t<=5&&!(p->taken[side][k]&0xF0)&&((p->taken[side][k]&8)!=0)==(side==PLAY_WHITE)&&(k==0||p->taken[side][k-1]);}}
            CHECK(p->phase>=PLAY_IDLE&&p->phase<=PLAY_OVER&&p->last_from>=-1&&p->last_from<64&&p->last_to>=-1&&p->last_to<64&&isfinite(p->clock)&&p->clock>=0&&
                  isfinite(p->bot_left)&&(p->options.color==PLAY_WHITE||p->options.color==PLAY_BLACK)&&p->options.bot>=0&&p->options.bot<=15&&p->game_id>=0&&
                  p->move_count>=0&&p->move_count<=4096&&p->result>=0&&p->result<=3&&p->in_check<=1&&p->side_to_move<=1&&p->held<=2&&lists&&
                  p->eval_source>=0&&p->eval_source<=2&&p->eval_cp>=-32000&&p->eval_cp<=32000&&p->eval_depth>=0&&p->eval_depth<=99&&p->bot_depth>=0&&p->bot_depth<=99&&
                  p->bot_working>=0&&p->bot_working<=99&&p->bot_depth_cap>=0&&p->bot_depth_cap<=99&&isfinite(p->bot_nps)&&p->bot_nps>=0&&isfinite(p->bot_used)&&p->bot_used>=0,
                  "decoded player fields stay in range");
            CHECK(s->view>=LAB_SECOND_AUTO&&s->view<=LAB_SECOND_PAGE&&s->companion>=0&&s->companion<=65535&&isfinite(s->base_seconds)&&s->base_seconds>=0&&
                  isfinite(s->rate)&&s->rate>=0&&s->rate<=100&&s->slide>=0&&s->slide<=9999&&s->slides>=0&&s->slides<=9999,"decoded talk fields stay in range");
            CHECK(memchr(p->title,0,sizeof(p->title))&&memchr(p->moves,0,sizeof(p->moves))&&memchr(p->bot_name,0,sizeof(p->bot_name))&&
                  memchr(p->bot_function,0,sizeof(p->bot_function))&&memchr(p->bot_line,0,sizeof(p->bot_line))&&memchr(s->slide_id,0,sizeof(s->slide_id)),"talk strings stay terminated");
        }
    }
    printf("  fuzz: %d of 20000 corrupted talk STATEs still parsed, all within bounds\n",accepted);

    /* STATUS says what the second display shows. A 1.3 STATUS (no view) and a view this build does not know read as LINK. */
    LinkStatus status={.fps=60,.frame_ms=4,.phase=3,.ready=1},status2;uint8_t small[LINK_SMALL_MAX_BYTES];
    snprintf(status.note,sizeof(status.note),"player view");
    for(int view=LINK_SHOWN_LINK;view<=LINK_SHOWN_EXPLORER;view++){
        status.view=(uint8_t)view;n=link_encode_status(&status,small,sizeof(small));
        CHECK(n&&link_decode_status(small,n,&status2)&&!memcmp(&status,&status2,sizeof(status)),"STATUS carries view %d",view);
    }
    status.view=LINK_SHOWN_PAGE;n=link_encode_status(&status,small,sizeof(small));
    CHECK(link_decode_status(small,n-1,&status2)&&status2.view==LINK_SHOWN_LINK&&!strcmp(status2.note,"player view"),"a STATUS without the view byte (1.3) reads as the link screen");
    status.view=LINK_SHOWN_EXPLORER+1;n=link_encode_status(&status,small,sizeof(small));
    CHECK(link_decode_status(small,n,&status2)&&status2.view==LINK_SHOWN_LINK,"a view this build does not know reads as the link screen");
}

static void test_second_clock(void){
    /* The slide's clock for a page companion: the interlude's arithmetic on the master's clock. */
    LabSecond s={.view=LAB_SECOND_PAGE,.companion=17,.epoch=5,.base_us=123456789,.base_seconds=3.5,.rate=1};
    CHECK(fabs(link_second_time(&s,123456789+2500000)-6.0)<1e-9,"the slide clock runs with the master clock");
    CHECK(link_second_time(&s,123456789)==3.5,"at its base it reads base_seconds");
    CHECK(fabs(link_second_time(&s,123456789-1000)-3.5)<1e-9&&link_second_time(&s,0)==3.5,"it never runs backwards past its base");
    s.rate=0;CHECK(link_second_time(&s,999999999)==3.5,"a held or paused slide holds its time");
    s.rate=NAN;CHECK(link_second_time(&s,999999999)==3.5,"a rate that is not a number holds it too");
    s.rate=.5;CHECK(fabs(link_second_time(&s,123456789+4000000)-5.5)<1e-9,"half rate: 4 s of master clock move it 2 s");
    s.rate=1;s.base_us=0;CHECK(isfinite(link_second_time(&s,UINT64_MAX))&&link_second_time(&s,UINT64_MAX)>1e13,"a far-away base gives a large, finite time (the held frame)");
    /* The display's copy passes through playback untouched while the timeline is held. */
    LinkPlayback p;link_playback_reset(&p);static LabSnapshot in,out;LinkStateMeta meta=DURATIONS;meta.session=1;meta.seq=1;meta.master_us=5000000;
    make_state(&in,150,true,1,0,40);set_second(&in.second,LAB_SECOND_PAGE,17,5,4900000,3.5,1,9,26,"rfid_smith");
    link_playback_accept(&p,&in,&meta);link_playback_sample(&p,5400000,1.0/60,&out);
    CHECK(!memcmp(&out.second,&in.second,sizeof(in.second))&&out.time==150,"playback leaves the talk's fields as the master sent them");
}

/* What the link logs (stdout) while a check runs, read back afterwards: the log lines are part of its contract. */
typedef struct { int saved; FILE *file; } Capture;
static void capture_begin(Capture *c){fflush(stdout);c->file=tmpfile();c->saved=dup(1);if(c->file&&c->saved>=0)dup2(fileno(c->file),1);}
static void capture_end(Capture *c,char *out,size_t size){
    fflush(stdout);size_t n=0;
    if(c->saved>=0){dup2(c->saved,1);close(c->saved);}
    if(c->file){if(!fseek(c->file,0,SEEK_SET))n=fread(out,1,size-1,c->file);fclose(c->file);}
    out[n]=0;
}
static int count_lines(const char *text,const char *needle){int n=0;for(const char *p=text;(p=strstr(p,needle));p+=strlen(needle))n++;return n;}
static void show_lines(const char *text,const char *needle){
    for(const char *line=text;*line;){const char *end=strchr(line,'\n');size_t n=end?(size_t)(end-line):strlen(line);
        if(strstr(line,needle)&&(size_t)(strstr(line,needle)-line)<n)printf("  log: %.*s\n",(int)n,line);line+=n+(end?1:0);}
}
/* A link file in the temporary folder (removed by the caller). */
static bool temp_config(const char *text,char *path,size_t size){
    const char *dir=getenv("TMPDIR");snprintf(path,size,"%s/ece453-link-test-XXXXXX",dir&&*dir?dir:"/tmp");
    int fd=mkstemp(path);if(fd<0)return false;
    size_t n=strlen(text);bool ok=write(fd,text,n)==(ssize_t)n;close(fd);return ok;
}
static uint32_t ip(unsigned a,unsigned b,unsigned c,unsigned d){return (uint32_t)a<<24|(uint32_t)b<<16|(uint32_t)c<<8|d;}

static void test_allow(void){
    LinkAllow a,untouched;char text[40];
    /* The Pi 5's range: the Ethernet cable's network. */
    CHECK(link_allow_parse("10.45.3.0/24",&a)&&a.limited&&a.loopback&&a.network==ip(10,45,3,0)&&a.mask==0xFFFFFF00u,"10.45.3.0/24 is read");
    link_allow_format(&a,text,sizeof(text));CHECK(!strcmp(text,"10.45.3.0/24"),"and written back (%s)",text);
    CHECK(link_allow_contains(&a,ip(10,45,3,3))&&link_allow_contains(&a,ip(10,45,3,5))&&link_allow_contains(&a,ip(10,45,3,0))&&link_allow_contains(&a,ip(10,45,3,255)),
          "inside: the Pi 3B+ (10.45.3.3), the Pi 5 (10.45.3.5), both ends of the range");
    CHECK(!link_allow_contains(&a,ip(192,168,1,20))&&!link_allow_contains(&a,ip(10,45,4,3))&&!link_allow_contains(&a,ip(10,45,2,255))&&
          !link_allow_contains(&a,ip(10,144,0,7))&&!link_allow_contains(&a,0)&&!link_allow_contains(&a,0xFFFFFFFFu),"outside: Wi-Fi, the next networks, 0.0.0.0, broadcast");
    CHECK(link_allow_contains(&a,ip(127,0,0,1))&&link_allow_contains(&a,ip(127,255,255,254))&&link_allow_contains(&a,ip(127,0,0,0)),"127.0.0.0/8 is always inside");
    LinkAllow strict=a;strict.loopback=false;CHECK(!link_allow_contains(&strict,ip(127,0,0,1)),"unless a test clears the exemption");
    /* any, a single address, a range written from one of its addresses, the whole space, comments and spaces */
    CHECK(link_allow_parse("any",&a)&&!a.limited&&link_allow_contains(&a,ip(192,168,1,20)),"any: every address");
    link_allow_format(&a,text,sizeof(text));CHECK(!strcmp(text,"any"),"and written back (%s)",text);
    LinkConfig defaults;link_config_defaults(&defaults,LINK_ROLE_PRIMARY);CHECK(!defaults.allow.limited,"without an allow line: any (as before)");
    CHECK(link_allow_parse("10.45.3.3",&a)&&a.mask==0xFFFFFFFFu&&link_allow_contains(&a,ip(10,45,3,3))&&!link_allow_contains(&a,ip(10,45,3,4)),"a bare address is /32");
    CHECK(link_allow_parse("10.45.3.5/24",&a)&&a.network==ip(10,45,3,0),"10.45.3.5/24 means its /24, 10.45.3.0/24");
    CHECK(link_allow_parse("0.0.0.0/0",&a)&&link_allow_contains(&a,ip(192,168,1,20)),"0.0.0.0/0: every address");
    CHECK(link_allow_parse("  10.45.3.0/24  ",&a)&&link_allow_parse("10.45.3.0/24 # the cable",&a)&&a.network==ip(10,45,3,0),"spaces and a comment after the range");
    /* Anything else is refused and changes nothing. */
    const char *malformed[]={"","  ","10.45.3/24","10.45.3.0/33","10.45.3.0/","10.45.3.256/24","10.45.3.0.1/24","a.b.c.d/24","10.45.3.0/24x","10.45.3.0/-1",
        "-10.45.3.0/24","1000.1.1.1","10..3.0/24","10.45.3.0 /24","10.45.3.0/2 4","anything","any/24","10.45.3.0/0024","10,45,3,0/24","10.45.3.0\\24"};
    for(size_t i=0;i<sizeof(malformed)/sizeof(*malformed);i++){
        memset(&untouched,0x5A,sizeof(untouched));a=untouched;
        CHECK(!link_allow_parse(malformed[i],&a)&&!memcmp(&a,&untouched,sizeof(a)),"\"%s\" is refused",malformed[i]);
    }
    /* Read from a file: the range is taken; a malformed one is refused with a log line and leaves only this machine. */
    char path[512];LinkConfig c;link_config_defaults(&c,LINK_ROLE_PRIMARY);
    bool made=temp_config("port = 45399\nbind = any\nstate_hz = 30\ndiscovery = no\nallow = 10.45.3.0/24\n",path,sizeof(path));
    CHECK(made,"a link file in the temporary folder (%s)",path);
    if(made){
        CHECK(link_config_load(&c,path)&&c.allow.limited&&c.allow.network==ip(10,45,3,0)&&c.allow.mask==0xFFFFFF00u&&!c.discovery&&c.port==45399,"allow is read from the link file");
        unlink(path);
    }
    link_config_defaults(&c,LINK_ROLE_PRIMARY);
    made=temp_config("port = 45399\nallow = 10.45.3.0/33\n",path,sizeof(path));
    CHECK(made,"a malformed link file in the temporary folder (%s)",path);
    if(made){
        Capture log;char said[4096];capture_begin(&log);bool read=link_config_load(&c,path);capture_end(&log,said,sizeof(said));unlink(path);
        CHECK(read&&c.allow.limited&&link_allow_contains(&c.allow,ip(127,0,0,1))&&!link_allow_contains(&c.allow,ip(10,45,3,3))&&!link_allow_contains(&c.allow,ip(192,168,1,20)),
              "a malformed range is refused when the file is read: only this machine may connect");
        CHECK(count_lines(said,"allow = 10.45.3.0/33 is not A.B.C.D/N")==1,"and the log says so, once");
        show_lines(said,"allow =");
        link_allow_format(&c.allow,text,sizeof(text));CHECK(!strcmp(text,"127.0.0.0/8"),"the refused range reads 127.0.0.0/8 (%s)",text);
    }
}

/* LANES.md 1.1: a time limit is checked at ten times its target inside make check (up to six lanes build on
 * this Mac at once); LAB_LINK_TEST_STRICT=1 checks the target itself, on a quiet machine. */
static double time_bound(double target){const char *v=getenv("LAB_LINK_TEST_STRICT");return v&&*v&&strcmp(v,"0")?target:10*target;}
static const char *load_average(void){
    static char text[64];double load[3]={0};
    if(getloadavg(load,3)==3)snprintf(text,sizeof(text),"load average %.2f %.2f %.2f",load[0],load[1],load[2]);else snprintf(text,sizeof(text),"load average unknown");
    return text;
}
/* Publish s and wait until the second display holds its SECOND section: milliseconds, or -1 after 2 s. */
static double second_arrives_ms(const LabSnapshot *s){
    static LabSnapshot out;uint64_t sent=link_now_us();link_master_publish(s,0,-1);
    while(link_now_us()-sent<2000000u){link_secondary_frame(.001,&out);if(!memcmp(&out.second,&s->second,sizeof(s->second)))return (link_now_us()-sent)/1e3;usleep(100);}
    return -1;
}
static void test_talk_network(void){
    int port=free_port(47000+(int)(getpid()%1000));
    LinkConfig mc,sc;link_config_defaults(&mc,LINK_ROLE_PRIMARY);link_config_defaults(&sc,LINK_ROLE_SECONDARY);
    mc.port=sc.port=port;mc.discovery=sc.discovery=false;snprintf(mc.bind_host,sizeof(mc.bind_host),"127.0.0.1");snprintf(sc.master_host,sizeof(sc.master_host),"127.0.0.1");
    CHECK(link_allow_parse("10.45.3.0/24",&mc.allow),"the Pi 5's range");
    /* One STATE a second (and one every 250 ms to keep the link alive): a change that is not urgent then waits
     * about 250 ms when it comes right after a STATE, so even ten times the 20 ms target tells the two apart. */
    mc.state_hz=1;
    static LabSnapshot s,out;LinkFrame frame;LinkInfo info;
    CHECK(link_master_start(&mc),"a master with allow = 10.45.3.0/24 starts on 127.0.0.1:%d",port);
    make_state(&s,150,true,1,0,40);s.play_mode=1;make_play(&s.play);
    set_second(&s.second,LAB_SECOND_PLAYER,0,1,link_now_us(),0,1,3,26,"bot_tt");
    link_master_publish(&s,0,-1);
    CHECK(link_secondary_start(&sc)&&wait_state(3000,&out,&frame),"a loopback pair with allow = 10.45.3.0/24 still connects");
    CHECK(out.play_mode==1&&!memcmp(&out.play,&s.play,sizeof(s.play))&&!memcmp(&out.second,&s.second,sizeof(s.second)),"the player's game and the talk's fields arrive over TCP");

    /* Each change is published right after the STATE before it arrived: urgent ones go out at once. */
    double bound=time_bound(20),worst=0;int late=0,switches=0;
    for(int i=0;i<20;i++){ /* the view alone, and the companion alone after every switch to a page: neither moves the epoch */
        int want=i%2?LAB_SECOND_PLAYER:i%4?LAB_SECOND_TIMELINE:LAB_SECOND_PAGE;
        s.second.view=want;s.second.companion=want==LAB_SECOND_PAGE?16:0; /* page companions are 16 and up */
        double took=second_arrives_ms(&s);switches++;if(took<0||took>bound)late++;if(took<0||took>worst)worst=took<0?1e9:took;
        if(want==LAB_SECOND_PAGE){s.second.companion=17;took=second_arrives_ms(&s);switches++;if(took<0||took>bound)late++;if(took<0||took>worst)worst=took<0?1e9:took;}
    }
    CHECK(late==0,"a view or companion switch reaches the second display at once (worst %.2f ms; bound %.0f ms)",worst,bound);
    printf("  network: a view or companion switch reached the display after at most %.2f ms in %d switches (target 20 ms, bound here %.0f ms; %s)\n",
           worst,switches,bound,load_average());
    struct { const char *what; int kind; } urgent[]={{"a new epoch",0},{"the slide held (rate 0)",1},{"the slide running again (rate 1)",2},{"a new clock base 5 s on, same epoch",3}};
    for(int i=0;i<4;i++){
        if(urgent[i].kind==0)s.second.epoch++;
        else if(urgent[i].kind==1){s.second.rate=0;s.second.base_seconds=2;}
        else if(urgent[i].kind==2){s.second.rate=1;s.second.base_us=link_now_us();}
        else{s.second.base_seconds+=5;}
        double took=second_arrives_ms(&s);
        CHECK(took>=0&&took<=bound,"%s reaches the display at once (%.2f ms)",urgent[i].what,took);
    }

    /* Both displays agree on the slide's clock, as they do on the interlude's. */
    set_second(&s.second,LAB_SECOND_PAGE,16,s.second.epoch+1,link_now_us(),0,1,7,26,"rfid_match");
    CHECK(second_arrives_ms(&s)>=0,"a page companion's slide arrives");
    wait_ms(300);double clock_error=0;
    for(int i=0;i<20;i++){
        frame=link_secondary_frame(.016,&out);
        double error=fabs(link_second_time(&out.second,frame.master_us)-link_second_time(&s.second,link_now_us()));if(error>clock_error)clock_error=error;
        wait_ms(5);
    }
    double clock_bound=time_bound(2);
    CHECK(clock_error*1000<=clock_bound,"both displays agree on the slide clock (worst %.3f ms of 20 samples; bound %.0f ms)",clock_error*1000,clock_bound);
    printf("  network: the slide clock on the display was at most %.3f ms from the master's (target 2 ms, bound here %.0f ms; %s)\n",clock_error*1000,clock_bound,load_average());

    /* The talk loop re-bases the slide's clock every frame without moving it (talk_loop.inc): that alone must
     * not make every frame urgent. 70 frames a second for a second, running, then 35 frames held. */
    link_secondary_info(&info);unsigned before=info.states;uint64_t start=link_now_us();double base_start=s.second.base_seconds+(start-s.second.base_us)/1e6,drift=0;
    for(int i=0;i<105;i++){
        uint64_t now=link_now_us();
        if(i<70){s.second.base_us=now;s.second.base_seconds=base_start+(now-start)/1e6;}
        else{if(i==70){s.second.rate=0;second_arrives_ms(&s);}s.second.base_us=now;}
        link_master_publish(&s,0,-1);
        frame=link_secondary_frame(1.0/70,&out);double error=fabs(link_second_time(&out.second,frame.master_us)-link_second_time(&s.second,link_now_us()));
        if(i>5&&i!=70&&error>drift)drift=error;
        usleep(14286);
    }
    double elapsed=(link_now_us()-start)/1e6;link_secondary_info(&info);unsigned sent=info.states-before,allowed=(unsigned)(elapsed/.25)+4;
    CHECK(sent<=allowed,"a clock re-based every frame without moving does not flood the link (%u STATEs in %.2f s at 70 frames a second; at most %u)",sent,elapsed,allowed);
    CHECK(drift*1000<=clock_bound,"and the display's slide clock follows it (worst %.3f ms)",drift*1000);
    printf("  network: a clock re-based at every one of 105 frames: %u STATEs in %.2f s (urgent every frame would be about 105)\n",sent,elapsed);

    /* The second display says what it shows. */
    LinkStatus status={.fps=60,.ready=1,.view=LINK_SHOWN_PAGE};link_secondary_report(&status);
    bool told=false;for(int i=0;i<100&&!told;i++){wait_ms(5);link_master_info(&info);told=info.peer.view==LINK_SHOWN_PAGE;}
    CHECK(told,"STATUS tells the master which view is up");
    link_master_info(&info);CHECK(info.oversize==0&&info.refused==0&&!strncmp(info.text,"SECONDARY",9),"nothing too large, nothing refused (%s)",info.text);
    link_secondary_stop();link_master_stop();

    /* Outside the range: told why and closed at once, before a byte of it is read; the display waits 5 s before
     * it tries again. On loopback the test clears the exemption a link file's range always has for 127.0.0.0/8. */
    port=free_port(44000+(int)(getpid()%1000));mc.port=sc.port=port;mc.allow.loopback=false;
    Capture log;char said[16384];capture_begin(&log);
    bool started=link_master_start(&mc)&&link_secondary_start(&sc);
    LinkInfo seen;bool refused=false;
    for(int i=0;i<300&&!refused;i++){wait_ms(10);link_secondary_info(&seen);refused=seen.phase==LINK_REJECTED;}
    wait_ms(1000); /* it must not come back in that time */
    LinkInfo master;link_master_info(&master);link_secondary_info(&seen);
    link_secondary_stop();link_master_stop();capture_end(&log,said,sizeof(said));
    CHECK(started&&refused&&seen.phase==LINK_REJECTED&&strstr(seen.text,"MASTER REFUSED: 127.0.0.1 is not on the Ethernet cable (10.45.3.0/24)"),
          "a display outside the range is refused with the reason (%s)",seen.text);
    CHECK(master.refused==1&&master.connects==0&&master.phase!=LINK_UP,"the master closed it at once and counted it (refused %u, connects %u)",master.refused,master.connects);
    CHECK(strstr(master.text,"refused 127.0.0.1: outside allow = 10.45.3.0/24")!=NULL,"the master's summary says why (%s)",master.text);
    CHECK(count_lines(said,"refused 127.0.0.1: outside allow = 10.45.3.0/24")==1,"one log line");
    show_lines(said,"refused");show_lines(said,"master listening");
}

/* `link_test --master-conf FILE`: a master's link file must keep the link on the Ethernet cable (ruling 61):
 * no beacons, only the cable's network (and this machine), and bind on every interface. */
static int check_master_conf(const char *path){
    LinkConfig c;link_config_defaults(&c,LINK_ROLE_PRIMARY);char range[40];
    CHECK(link_config_load(&c,path),"%s is readable",path);
    link_allow_format(&c.allow,range,sizeof(range));
    CHECK(c.allow.limited&&!strcmp(range,"10.45.3.0/24"),"%s: allow = 10.45.3.0/24 (read: %s)",path,range);
    CHECK(!c.discovery,"%s: discovery = no",path);
    CHECK(!c.bind_host[0],"%s: bind = any (a fixed address that is missing at start would leave the link dead)",path);
    CHECK(link_allow_contains(&c.allow,ip(10,45,3,3))&&!link_allow_contains(&c.allow,ip(192,168,1,20))&&link_allow_contains(&c.allow,ip(127,0,0,1)),
          "%s: the Pi 3B+ on the cable may connect, Wi-Fi may not, this machine may",path);
    printf("%s: %s: allow %s, discovery %s, bind %s, port %d: %d checks, %d failures\n",failures?"FAILED":"PASSED",path,range,c.discovery?"yes":"no",
           c.bind_host[0]?c.bind_host:"any",c.port,checks,failures);
    return failures?1:0;
}

int main(int argc,char **argv){
    setvbuf(stdout,NULL,_IOLBF,0);
    if(argc==3&&!strcmp(argv[1],"--master-conf"))return check_master_conf(argv[2]);
    printf("wire encoding\n");test_wire();
    printf("messages\n");test_messages();
    printf("the talk's fields (schema %u, protocol %d.%d)\n",LAB_SNAPSHOT_VERSION,LINK_PROTO_MAJOR,LINK_PROTO_MINOR);test_talk_wire();
    printf("the bot's search tree (protocol 1.5)\n");test_tree_wire();
    printf("the slide's clock\n");test_second_clock();
    printf("the allow range\n");test_allow();
    printf("playback\n");test_playback();
    printf("network (loopback)\n");test_network();
    printf("the talk over the network (loopback, no beacons)\n");test_talk_network();
    printf("%s: %d checks, %d failures\n",failures?"FAILED":"PASSED",checks,failures);
    return failures?1:0;
}

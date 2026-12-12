/* The link's message codec: every message of LINK_PROTOCOL.txt to and from bytes, field by field
 * (link_wire.h), with no sockets and no renderer, so both programs, the replay tool and the tests
 * share it. STATE carries a LabSnapshot in sections; a peer skips a section it does not know.
 *
 * Every decoder checks every length, and brings each number a screen indexes, formats or draws by
 * into its range before any view sees it, so a corrupted message can never crash a display. */
#include "link_proto.h"
#include "link_wire.h"
#include <math.h>

uint32_t link_crc32(const uint8_t *data,size_t length){
    static const uint32_t table[16]={0x00000000,0x1DB71064,0x3B6E20C8,0x26D930AC,0x76DC4190,0x6B6B51F4,0x4DB26158,0x5005713C,
                                     0xEDB88320,0xF00F9344,0xD6D6A3E8,0xCB61B38C,0x9B64C2B0,0x86D3D2D4,0xA00AE278,0xBDBDF21C};
    uint32_t crc=0xffffffffu;
    for(size_t i=0;i<length;i++){crc^=data[i];crc=(crc>>4)^table[crc&15];crc=(crc>>4)^table[crc&15];}
    return ~crc;
}
void link_encode_header(uint8_t out[LINK_HEADER_BYTES],uint16_t type,const uint8_t *payload,uint32_t length){
    LinkWriter w;lw_init(&w,out,LINK_HEADER_BYTES);
    lw_u32(&w,LINK_MAGIC);lw_u16(&w,type);lw_u16(&w,0);lw_u32(&w,length);lw_u32(&w,link_crc32(payload,length));
}
bool link_decode_header(const uint8_t in[LINK_HEADER_BYTES],LinkHeader *h){
    LinkReader r;lr_init(&r,in,LINK_HEADER_BYTES);
    uint32_t magic=lr_u32(&r);h->type=lr_u16(&r);h->flags=lr_u16(&r);h->length=lr_u32(&r);h->crc=lr_u32(&r);
    return !r.error&&magic==LINK_MAGIC&&h->length<=LINK_MAX_PAYLOAD;
}

#define BEGIN_ENCODE LinkWriter w;lw_init(&w,out,cap)
#define END_ENCODE return w.overflow?0:w.len
#define BEGIN_DECODE LinkReader r;lr_init(&r,in,len);memset(m,0,sizeof(*m))
#define END_DECODE return !r.error

size_t link_encode_hello(const LinkHello *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u16(&w,m->major);lw_u16(&w,m->minor);lw_u32(&w,m->role);lw_u32(&w,m->schema);lw_u32(&w,m->caps);lw_u64(&w,m->instance);
    lw_u16(&w,m->width);lw_u16(&w,m->height);lw_f32(&w,m->refresh_hz);lw_str(&w,m->build,sizeof(m->build));lw_str(&w,m->host,sizeof(m->host));
    END_ENCODE;
}
bool link_decode_hello(const uint8_t *in,size_t len,LinkHello *m){
    BEGIN_DECODE;
    m->major=lr_u16(&r);m->minor=lr_u16(&r);m->role=lr_u32(&r);m->schema=lr_u32(&r);m->caps=lr_u32(&r);m->instance=lr_u64(&r);
    m->width=lr_u16(&r);m->height=lr_u16(&r);m->refresh_hz=lr_f32(&r);lr_str(&r,m->build,sizeof(m->build));lr_str(&r,m->host,sizeof(m->host));
    END_DECODE;
}
size_t link_encode_welcome(const LinkWelcome *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u16(&w,m->major);lw_u16(&w,m->minor);lw_u64(&w,m->session);lw_u32(&w,m->caps);lw_u32(&w,m->schema);
    lw_u16(&w,m->width);lw_u16(&w,m->height);lw_f32(&w,m->refresh_hz);lw_u8(&w,m->layout);lw_u8(&w,m->pointer_mode);
    lw_u16(&w,m->state_hz);lw_u64(&w,m->master_us);lw_str(&w,m->build,sizeof(m->build));lw_str(&w,m->host,sizeof(m->host));
    END_ENCODE;
}
bool link_decode_welcome(const uint8_t *in,size_t len,LinkWelcome *m){
    BEGIN_DECODE;
    m->major=lr_u16(&r);m->minor=lr_u16(&r);m->session=lr_u64(&r);m->caps=lr_u32(&r);m->schema=lr_u32(&r);
    m->width=lr_u16(&r);m->height=lr_u16(&r);m->refresh_hz=lr_f32(&r);m->layout=lr_u8(&r);m->pointer_mode=lr_u8(&r);
    m->state_hz=lr_u16(&r);m->master_us=lr_u64(&r);lr_str(&r,m->build,sizeof(m->build));lr_str(&r,m->host,sizeof(m->host));
    END_DECODE;
}
size_t link_encode_reject(const LinkReject *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;lw_u32(&w,m->code);lw_str(&w,m->reason,sizeof(m->reason));END_ENCODE;
}
bool link_decode_reject(const uint8_t *in,size_t len,LinkReject *m){
    BEGIN_DECODE;m->code=lr_u32(&r);lr_str(&r,m->reason,sizeof(m->reason));END_DECODE;
}
size_t link_encode_command(const LinkCommand *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u64(&w,m->instance);lw_u32(&w,m->seq);lw_u32(&w,m->state_seq);lw_u16(&w,m->kind);lw_i32(&w,m->a);lw_i32(&w,m->b);lw_f64(&w,m->value);
    END_ENCODE;
}
bool link_decode_command(const uint8_t *in,size_t len,LinkCommand *m){
    BEGIN_DECODE;
    m->instance=lr_u64(&r);m->seq=lr_u32(&r);m->state_seq=lr_u32(&r);m->kind=lr_u16(&r);m->a=lr_i32(&r);m->b=lr_i32(&r);m->value=lr_f64(&r);
    END_DECODE;
}
size_t link_encode_ping(const LinkPing *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;lw_u32(&w,m->id);lw_u64(&w,m->t0);lw_u64(&w,m->t1);lw_u64(&w,m->t2);END_ENCODE;
}
bool link_decode_ping(const uint8_t *in,size_t len,LinkPing *m){
    BEGIN_DECODE;m->id=lr_u32(&r);m->t0=lr_u64(&r);m->t1=lr_u64(&r);m->t2=lr_u64(&r);END_DECODE;
}
static void put_keys(LinkWriter *w,const LinkKey *keys,uint8_t count){
    if(count>LINK_MAX_KEYS)count=LINK_MAX_KEYS;
    lw_u8(w,count);for(int i=0;i<count;i++){lw_u16(w,keys[i].key);lw_u8(w,keys[i].down);}
}
static uint8_t get_keys(LinkReader *r,LinkKey *keys){
    uint8_t count=lr_u8(r),kept=0;
    for(int i=0;i<count;i++){LinkKey k={lr_u16(r),lr_u8(r)};if(kept<LINK_MAX_KEYS)keys[kept++]=k;}
    return kept;
}
size_t link_encode_input(const LinkInput *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;lw_u32(&w,m->seq);lw_f32(&w,m->dx);lw_f32(&w,m->dy);lw_f32(&w,m->wheel);lw_u8(&w,m->buttons);put_keys(&w,m->keys,m->key_count);END_ENCODE;
}
bool link_decode_input(const uint8_t *in,size_t len,LinkInput *m){
    BEGIN_DECODE;m->seq=lr_u32(&r);m->dx=lr_f32(&r);m->dy=lr_f32(&r);m->wheel=lr_f32(&r);m->buttons=lr_u8(&r);m->key_count=get_keys(&r,m->keys);END_DECODE;
}
size_t link_encode_pointer(const LinkPointer *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;lw_u32(&w,m->seq);lw_u8(&w,m->focus);lw_f32(&w,m->x);lw_f32(&w,m->y);lw_f32(&w,m->wheel);lw_u8(&w,m->buttons);put_keys(&w,m->keys,m->key_count);END_ENCODE;
}
bool link_decode_pointer(const uint8_t *in,size_t len,LinkPointer *m){
    BEGIN_DECODE;m->seq=lr_u32(&r);m->focus=lr_u8(&r);m->x=lr_f32(&r);m->y=lr_f32(&r);m->wheel=lr_f32(&r);m->buttons=lr_u8(&r);m->key_count=get_keys(&r,m->keys);END_DECODE;
}
size_t link_encode_status(const LinkStatus *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_f32(&w,m->fps);lw_f32(&w,m->frame_ms);lw_f32(&w,m->worst_ms);lw_u32(&w,m->state_age_ms);lw_u32(&w,m->rss_kb);
    lw_u32(&w,m->frames);lw_u32(&w,m->resyncs);lw_i32(&w,m->phase);lw_u8(&w,m->explorer);lw_u8(&w,m->ready);lw_str(&w,m->note,sizeof(m->note));
    lw_u8(&w,m->view);
    END_ENCODE;
}
bool link_decode_status(const uint8_t *in,size_t len,LinkStatus *m){
    BEGIN_DECODE;
    m->fps=lr_f32(&r);m->frame_ms=lr_f32(&r);m->worst_ms=lr_f32(&r);m->state_age_ms=lr_u32(&r);m->rss_kb=lr_u32(&r);
    m->frames=lr_u32(&r);m->resyncs=lr_u32(&r);m->phase=lr_i32(&r);m->explorer=lr_u8(&r);m->ready=lr_u8(&r);lr_str(&r,m->note,sizeof(m->note));
    if(lr_left(&r))m->view=lr_u8(&r); /* minor 4; a STATUS without it reads as the link screen */
    if(m->view>LINK_SHOWN_EXPLORER)m->view=LINK_SHOWN_LINK;
    END_DECODE;
}
size_t link_encode_u32(uint32_t value,uint8_t *out,size_t cap){BEGIN_ENCODE;lw_u32(&w,value);END_ENCODE;}
bool link_decode_u32(const uint8_t *in,size_t len,uint32_t *value){LinkReader r;lr_init(&r,in,len);*value=lr_u32(&r);return !r.error;}
size_t link_encode_setting(const char *text,uint8_t *out,size_t cap){BEGIN_ENCODE;lw_str(&w,text,LINK_SETTING_MAX_BYTES-4);END_ENCODE;}
bool link_decode_setting(const uint8_t *in,size_t len,char *text,size_t size){LinkReader r;lr_init(&r,in,len);lr_str(&r,text,size);return !r.error;}

size_t link_encode_vga(const LinkVgaCapture *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u64(&w,m->session);lw_u32(&w,m->id);lw_i32(&w,m->segment);lw_u16(&w,LINK_VGA_WIDTH);lw_u16(&w,LINK_VGA_ROWS);lw_u16(&w,VGA_SCOPE_SAMPLES);
    for(int c=0;c<3;c++)lw_f32(&w,m->mean_volts[c]);
    for(int c=0;c<3;c++)lw_f32(&w,m->peak_volts[c]);
    for(int c=0;c<3;c++)for(int b=0;b<6;b++)lw_f32(&w,m->duty[c][b]);
    lw_bytes(&w,m->scanline,sizeof(m->scanline));lw_bytes(&w,m->codes,sizeof(m->codes));
    END_ENCODE;
}
bool link_decode_vga(const uint8_t *in,size_t len,LinkVgaCapture *m){
    BEGIN_DECODE;
    m->session=lr_u64(&r);m->id=lr_u32(&r);m->segment=lr_i32(&r);
    uint16_t width=lr_u16(&r),rows=lr_u16(&r),samples=lr_u16(&r);
    if(r.error||width!=LINK_VGA_WIDTH||rows!=LINK_VGA_ROWS||samples!=VGA_SCOPE_SAMPLES)return false;
    for(int c=0;c<3;c++)m->mean_volts[c]=lr_f32(&r);
    for(int c=0;c<3;c++)m->peak_volts[c]=lr_f32(&r);
    for(int c=0;c<3;c++)for(int b=0;b<6;b++)m->duty[c][b]=lr_f32(&r);
    lr_bytes(&r,m->scanline,sizeof(m->scanline));lr_bytes(&r,m->codes,sizeof(m->codes));
    END_DECODE;
}

size_t link_encode_rfid_slice(const RfidSlice *m,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u16(&w,RFID_SLICE_X);lw_u16(&w,RFID_SLICE_Z);lw_u16(&w,RFID_SLICE_ARROWS);
    lw_f32(&w,m->wall_time);lw_f64(&w,m->playback);lw_f64(&w,m->physical_s);lw_f64(&w,m->peak_delta);
    for(int i=0;i<RFID_SLICE_CELLS;i++)lw_f32(&w,m->total_gradient[i]);
    for(int i=0;i<RFID_SLICE_CELLS;i++)lw_f32(&w,m->delta_gradient[i]);
    for(int i=0;i<RFID_SLICE_ARROWS;i++)lw_f32(&w,m->arrow_x[i]);
    for(int i=0;i<RFID_SLICE_ARROWS;i++)lw_f32(&w,m->arrow_z[i]);
    END_ENCODE;
}
bool link_decode_rfid_slice(const uint8_t *in,size_t len,RfidSlice *m){
    BEGIN_DECODE;
    uint16_t nx=lr_u16(&r),nz=lr_u16(&r),arrows=lr_u16(&r);
    if(r.error||nx!=RFID_SLICE_X||nz!=RFID_SLICE_Z||arrows!=RFID_SLICE_ARROWS)return false;
    m->wall_time=lr_f32(&r);m->playback=lr_f64(&r);m->physical_s=lr_f64(&r);m->peak_delta=lr_f64(&r);
    for(int i=0;i<RFID_SLICE_CELLS;i++)m->total_gradient[i]=lr_f32(&r);
    for(int i=0;i<RFID_SLICE_CELLS;i++)m->delta_gradient[i]=lr_f32(&r);
    for(int i=0;i<RFID_SLICE_ARROWS;i++)m->arrow_x[i]=lr_f32(&r);
    for(int i=0;i<RFID_SLICE_ARROWS;i++)m->arrow_z[i]=lr_f32(&r);
    m->valid=!r.error;
    END_DECODE;
}

static void put_stats(LinkWriter *w,const LabSearchStats *t){
    const uint64_t counts[11]={t->nodes_visited,t->nodes_pruned,t->leaves_visited,t->estimated_leaves_pruned,t->tt_nodes,
        t->tt_hits,t->tt_hints,t->tt_updates,t->tt_evictions,t->table_count,t->table_bytes};
    const double times[5]={t->seconds,t->iteration_seconds,t->last_iteration_seconds,t->budget_seconds,t->overrun_seconds};
    const int32_t ints[5]={t->time_ms,t->current_depth,t->completed_depth,t->budget_active,t->available};
    for(int i=0;i<11;i++)lw_u64(w,counts[i]);
    for(int i=0;i<5;i++)lw_f64(w,times[i]);
    for(int i=0;i<5;i++)lw_i32(w,ints[i]);
}
static void get_stats(LinkReader *r,LabSearchStats *t){
    t->nodes_visited=lr_u64(r);t->nodes_pruned=lr_u64(r);t->leaves_visited=lr_u64(r);t->estimated_leaves_pruned=lr_u64(r);
    t->tt_nodes=lr_u64(r);t->tt_hits=lr_u64(r);t->tt_hints=lr_u64(r);t->tt_updates=lr_u64(r);t->tt_evictions=lr_u64(r);
    t->table_count=lr_u64(r);t->table_bytes=lr_u64(r);
    t->seconds=lr_f64(r);t->iteration_seconds=lr_f64(r);t->last_iteration_seconds=lr_f64(r);t->budget_seconds=lr_f64(r);t->overrun_seconds=lr_f64(r);
    t->time_ms=lr_i32(r);t->current_depth=lr_i32(r);t->completed_depth=lr_i32(r);t->budget_active=lr_i32(r);t->available=lr_i32(r);
}
static void put_event(LinkWriter *w,const AcqEvent *e){
    lw_u64(w,e->timestamp_us);lw_u32(w,e->duration_us);lw_u8(w,e->chain);lw_u8(w,e->board);lw_u8(w,e->antenna);lw_u8(w,e->square);
    lw_u8(w,(uint8_t)e->operation);lw_u8(w,(uint8_t)e->status);lw_bytes(w,e->tx,ACQ_BYTES);lw_bytes(w,e->rx,ACQ_BYTES);lw_bytes(w,e->uid,7);
    lw_u8(w,e->tx_len);lw_u8(w,e->rx_len);lw_u8(w,e->uid_len);lw_u16(w,e->tx_bits);lw_u8(w,(uint8_t)e->piece);
}
static void get_event(LinkReader *r,AcqEvent *e){
    e->timestamp_us=lr_u64(r);e->duration_us=lr_u32(r);e->chain=lr_u8(r);e->board=lr_u8(r);e->antenna=lr_u8(r);e->square=lr_u8(r);
    e->operation=(AcqOperation)lr_u8(r);e->status=(AcqStatus)lr_u8(r);lr_bytes(r,e->tx,ACQ_BYTES);lr_bytes(r,e->rx,ACQ_BYTES);lr_bytes(r,e->uid,7);
    e->tx_len=lr_u8(r);e->rx_len=lr_u8(r);e->uid_len=lr_u8(r);e->tx_bits=lr_u16(r);e->piece=(char)lr_u8(r);
}
static size_t begin_section(LinkWriter *w,uint16_t id){lw_u16(w,id);lw_u16(w,0);return lw_reserve_u32(w);}
static void end_section(LinkWriter *w,size_t at){lw_patch_u32(w,at,(uint32_t)(w->len-at-4));}
/* inspect lane: the INSPECT section (LabInspect, presentation.h). */
static void put_inspect(LinkWriter *w,const LabInspect *v){
    const int32_t ints[19]={v->active,(int32_t)v->generation,v->kind,v->eval_view,v->ply,v->depth,v->status,v->flags,v->score,v->eval_cp,
        v->children,v->searched,v->skipped,v->side_to_move,v->move_from,v->move_to,v->depths_mask,v->exact_root,LAB_INSPECT_LINES};
    for(int i=0;i<19;i++)lw_i32(w,ints[i]);
    lw_bytes(w,v->board,64);lw_str(w,v->san,sizeof(v->san));lw_str(w,v->path,sizeof(v->path));lw_str(w,v->headline,sizeof(v->headline));
    for(int i=0;i<LAB_INSPECT_LINES;i++)lw_str(w,v->lines[i],sizeof(v->lines[i]));
}
static void get_inspect(LinkReader *r,LabInspect *v){
    v->active=lr_i32(r);v->generation=lr_u32(r);v->kind=lr_i32(r);v->eval_view=lr_i32(r);v->ply=lr_i32(r);v->depth=lr_i32(r);
    v->status=lr_i32(r);v->flags=lr_i32(r);v->score=lr_i32(r);v->eval_cp=lr_i32(r);v->children=lr_i32(r);v->searched=lr_i32(r);
    v->skipped=lr_i32(r);v->side_to_move=lr_i32(r);v->move_from=lr_i32(r);v->move_to=lr_i32(r);v->depths_mask=lr_i32(r);v->exact_root=lr_i32(r);
    int32_t lines=lr_i32(r);
    lr_bytes(r,v->board,64);lr_str(r,v->san,sizeof(v->san));lr_str(r,v->path,sizeof(v->path));lr_str(r,v->headline,sizeof(v->headline));
    for(int i=0;i<lines&&i<LAB_INSPECT_LINES&&!r->error;i++)lr_str(r,v->lines[i],sizeof(v->lines[i]));
    for(int i=LAB_INSPECT_LINES;i<lines&&!r->error;i++){char skip[LAB_INSPECT_LINE_CHARS];lr_str(r,skip,sizeof(skip));} /* a newer peer's extra lines */
    if(lines<0)r->error=true;
}

/* control board lane: the BOARDIO section (LabBoardIO, presentation.h). */
static bool board_section_wanted(const LabBoardIO *v){return v->status!=LAB_BOARD_ABSENT||v->count>0;}
static void put_board(LinkWriter *w,const LabBoardIO *v){
    uint32_t count=v->count>LAB_BOARD_EVENTS?LAB_BOARD_EVENTS:v->count;
    lw_i32(w,v->status);lw_i32(w,v->value);lw_bytes(w,v->segments,4);lw_u8(w,v->leds);lw_u8(w,v->buttons);lw_u8(w,v->enc_ab);lw_u8(w,v->expanders);
    lw_u32(w,v->i2c_writes);lw_u32(w,v->i2c_errors);lw_u32(w,v->lines);lw_u32(w,v->bad_lines);lw_f64(w,v->last_seconds);
    lw_str(w,v->firmware,sizeof(v->firmware));lw_str(w,v->port,sizeof(v->port));lw_u32(w,count);
    for(uint32_t i=0;i<count;i++){
        const LabBoardEvent *e=&v->events[i];
        lw_u32(w,e->seq);lw_u32(w,e->board_us);lw_f64(w,e->host_seconds);lw_i32(w,e->value);lw_u16(w,e->duration_us);
        lw_u8(w,e->kind);lw_u8(w,e->a);lw_u8(w,e->b);lw_u8(w,e->c);lw_bytes(w,e->data,6);lw_str(w,e->raw,sizeof(e->raw));
    }
}
static void get_board(LinkReader *r,LabBoardIO *v){
    v->status=lr_i32(r);v->value=lr_i32(r);lr_bytes(r,v->segments,4);v->leds=lr_u8(r);v->buttons=lr_u8(r);v->enc_ab=lr_u8(r);v->expanders=lr_u8(r);
    v->i2c_writes=lr_u32(r);v->i2c_errors=lr_u32(r);v->lines=lr_u32(r);v->bad_lines=lr_u32(r);v->last_seconds=lr_f64(r);
    lr_str(r,v->firmware,sizeof(v->firmware));lr_str(r,v->port,sizeof(v->port));
    uint32_t count=lr_u32(r),skip=count>LAB_BOARD_EVENTS?count-LAB_BOARD_EVENTS:0; /* a newer peer's longer list: keep its newest */
    if(count>65536)r->error=true;
    for(uint32_t i=0;i<count&&!r->error;i++){
        LabBoardEvent e;memset(&e,0,sizeof(e));
        e.seq=lr_u32(r);e.board_us=lr_u32(r);e.host_seconds=lr_f64(r);e.value=lr_i32(r);e.duration_us=lr_u16(r);
        e.kind=lr_u8(r);e.a=lr_u8(r);e.b=lr_u8(r);e.c=lr_u8(r);lr_bytes(r,e.data,6);lr_str(r,e.raw,sizeof(e.raw));
        if(i>=skip)v->events[i-skip]=e;
    }
    v->count=r->error?0:count-skip;
}

/* Minor 5: PLAY's last part, the bot's time in this game and its search tree while it thinks. Rows travel
 * only as many as there are, so a STATE outside the bot's thinking grows by 27 bytes. */
static void put_tree(LinkWriter *w,const PlayView *v){
    const PlayTree *t=&v->tree;uint8_t count=t->count>PLAY_TREE_MOVES?PLAY_TREE_MOVES:t->count;
    lw_f64(w,v->bot_total);lw_i32(w,t->depth);lw_i32(w,t->completed);lw_u8(w,count);lw_u8(w,t->more);lw_u8(w,(uint8_t)t->searching);
    lw_u32(w,t->positions);lw_u32(w,t->completed_positions);
    for(int i=0;i<count;i++){
        const PlayTreeMove *m=&t->move[i];
        lw_str(w,m->san,sizeof(m->san));lw_u16(w,(uint16_t)m->score);lw_u8(w,m->state);lw_u8(w,m->bound);lw_u8(w,m->flags);lw_u8(w,m->depth);
        lw_u8(w,m->replies);lw_u8(w,m->searched);lw_u8(w,m->cut);lw_u8(w,(uint8_t)m->best_reply);lw_u32(w,m->positions);
    }
}
/* A newer peer's extra rows are read and left out (counted in `more`); every number the view indexes or
 * draws by is brought into range: the reply counts add up, the best reply is one of the searched ones. */
static void get_tree(LinkReader *r,PlayView *v){
    PlayTree *t=&v->tree;
    v->bot_total=lr_f64(r);t->depth=lr_i32(r);t->completed=lr_i32(r);
    uint8_t count=lr_u8(r);t->more=lr_u8(r);t->searching=(int8_t)lr_u8(r);t->positions=lr_u32(r);t->completed_positions=lr_u32(r);
    for(int i=0;i<count&&!r->error;i++){
        PlayTreeMove m;memset(&m,0,sizeof(m));
        lr_str(r,m.san,sizeof(m.san));m.score=(int16_t)lr_u16(r);m.state=lr_u8(r);m.bound=lr_u8(r);m.flags=lr_u8(r);m.depth=lr_u8(r);
        m.replies=lr_u8(r);m.searched=lr_u8(r);m.cut=lr_u8(r);m.best_reply=(int8_t)lr_u8(r);m.positions=lr_u32(r);
        if(i<PLAY_TREE_MOVES)t->move[t->count++]=m;else if(t->more<255)t->more++;
    }
}
static void clamp_tree(PlayView *v){
    PlayTree *t=&v->tree;
    v->bot_total=isfinite(v->bot_total)&&v->bot_total>=0&&v->bot_total<=1e6?v->bot_total:0;
    if(t->depth<1||t->depth>99||!t->count){memset(t,0,sizeof(*t));return;}
    if(t->completed<0||t->completed>t->depth)t->completed=0;
    if(t->searching<-1||t->searching>=t->count)t->searching=-1;
    for(int i=0;i<t->count;i++){
        PlayTreeMove *m=&t->move[i];
        if(m->state>PLAY_TREE_DONE)m->state=PLAY_TREE_WAITING;
        if(m->bound>PLAY_TREE_AT_LEAST)m->bound=PLAY_TREE_EXACT;
        m->flags&=PLAY_TREE_BEST|PLAY_TREE_TABLE|PLAY_TREE_OLDER;
        if(m->depth>99)m->depth=0;
        if(m->score>32000)m->score=32000;if(m->score<-32000)m->score=-32000;
        if(m->searched>m->replies)m->searched=m->replies;
        if(m->cut>m->replies-m->searched)m->cut=(uint8_t)(m->replies-m->searched);
        if(m->best_reply<-1||m->best_reply>=m->searched)m->best_reply=-1;
        if(!m->san[0]){m->san[0]='?';m->san[1]=0;}   /* a row without its move name */
    }
}

/* The player's game: the PLAY section (PlayView, presentation.h), sent while play_mode is set (--play,
 * and always in --talk). Minor 4 appends the player view's fields and options.bot: a section shorter
 * than that is malformed, so both Pis are always rebuilt together (schema 13). Minor 5 appends the
 * bot's search tree (put_tree), read only when it is there: a 1.4 master's PLAY is a game with no tree.
 * Minor 6 appends one byte, the set-up row the dial turns; a 1.5 master's PLAY has none.
 * Minor 7 appends the bot's depth limit (options.depth) and its Elo estimate; a 1.6 master's PLAY has neither.
 * Minor 8 appends the bot's flags (no time limit; the estimate a floor) and the seconds it has thought on this
 * move; a 1.7 master's PLAY has neither (a timed bot, a plain estimate). */
static void put_play(LinkWriter *w,const PlayView *v){
    lw_i32(w,v->phase);lw_i32(w,v->options.color);lw_i32(w,v->options.clock_minutes);lw_i32(w,v->options.bot_seconds);
    lw_bytes(w,v->board,64);lw_u64(w,v->sensed);lw_u64(w,v->red);lw_u64(w,v->green);lw_u64(w,v->wrong);
    lw_i32(w,v->last_from);lw_i32(w,v->last_to);lw_str(w,v->title,sizeof(v->title));lw_str(w,v->detail,sizeof(v->detail));
    lw_u8(w,v->alert);lw_u8(w,v->timed);lw_f64(w,v->clock);lw_f64(w,v->bot_left);lw_str(w,v->moves,sizeof(v->moves));
    lw_str(w,v->seg,sizeof(v->seg));lw_u32(w,v->lamps);lw_u8(w,v->can_start);lw_u8(w,v->can_undo);
    lw_u8(w,v->input_board);lw_u8(w,v->chessboard_online);lw_i32(w,v->squares_sensed);
    /* minor 4: 107 fixed bytes and three strings */
    lw_i32(w,v->game_id);lw_i32(w,v->move_count);lw_i32(w,v->result);lw_u8(w,v->in_check);lw_u8(w,v->side_to_move);lw_u8(w,v->held);
    lw_bytes(w,v->taken,sizeof(v->taken));lw_i32(w,v->eval_source);lw_i32(w,v->eval_cp);lw_i32(w,v->eval_depth);
    lw_str(w,v->bot_name,sizeof(v->bot_name));lw_str(w,v->bot_function,sizeof(v->bot_function));
    lw_i32(w,v->bot_depth);lw_i32(w,v->bot_working);lw_i32(w,v->bot_depth_cap);lw_u64(w,v->bot_nodes);lw_u64(w,v->bot_tt_hits);
    lw_f64(w,v->bot_nps);lw_f64(w,v->bot_used);lw_str(w,v->bot_line,sizeof(v->bot_line));lw_i32(w,v->options.bot);
    put_tree(w,v);
    lw_u8(w,v->setup_row);   /* minor 6 */
    lw_i32(w,v->options.depth);lw_i32(w,v->bot_elo);   /* minor 7 */
    lw_u8(w,v->bot_flags);lw_f64(w,v->bot_elapsed);    /* minor 8 */
}
static void get_play(LinkReader *r,PlayView *v){
    v->phase=lr_i32(r);v->options.color=lr_i32(r);v->options.clock_minutes=lr_i32(r);v->options.bot_seconds=lr_i32(r);
    lr_bytes(r,v->board,64);v->sensed=lr_u64(r);v->red=lr_u64(r);v->green=lr_u64(r);v->wrong=lr_u64(r);
    v->last_from=lr_i32(r);v->last_to=lr_i32(r);lr_str(r,v->title,sizeof(v->title));lr_str(r,v->detail,sizeof(v->detail));
    v->alert=lr_u8(r);v->timed=lr_u8(r);v->clock=lr_f64(r);v->bot_left=lr_f64(r);lr_str(r,v->moves,sizeof(v->moves));
    lr_str(r,v->seg,sizeof(v->seg));v->lamps=lr_u32(r);v->can_start=lr_u8(r);v->can_undo=lr_u8(r);
    v->input_board=lr_u8(r);v->chessboard_online=lr_u8(r);v->squares_sensed=lr_i32(r);
    v->game_id=lr_i32(r);v->move_count=lr_i32(r);v->result=lr_i32(r);v->in_check=lr_u8(r);v->side_to_move=lr_u8(r);v->held=lr_u8(r);
    lr_bytes(r,v->taken,sizeof(v->taken));v->eval_source=lr_i32(r);v->eval_cp=lr_i32(r);v->eval_depth=lr_i32(r);
    lr_str(r,v->bot_name,sizeof(v->bot_name));lr_str(r,v->bot_function,sizeof(v->bot_function));
    v->bot_depth=lr_i32(r);v->bot_working=lr_i32(r);v->bot_depth_cap=lr_i32(r);v->bot_nodes=lr_u64(r);v->bot_tt_hits=lr_u64(r);
    v->bot_nps=lr_f64(r);v->bot_used=lr_f64(r);lr_str(r,v->bot_line,sizeof(v->bot_line));v->options.bot=lr_i32(r);
    if(lr_left(r)>0)get_tree(r,v);
    if(lr_left(r)>0)v->setup_row=lr_u8(r);   /* minor 6; a 1.5 PLAY has no row */
    if(lr_left(r)>=8){v->options.depth=lr_i32(r);v->bot_elo=lr_i32(r);}   /* minor 7; a 1.6 PLAY has neither */
    if(lr_left(r)>=9){v->bot_flags=lr_u8(r);v->bot_elapsed=lr_f64(r);}       /* minor 8; a 1.7 PLAY has neither */
}
/* The screens index, format and draw by these: each is brought into range (or to "not known")
 * before any of them sees it (second.md 2.2's list, with options.bot and options.color). */
static int32_t in_range(int32_t v,int32_t low,int32_t high,int32_t otherwise){return v<low||v>high?otherwise:v;}
static double finite_in(double v,double low,double high){return isfinite(v)&&v>=low&&v<=high?v:0;}
static void clamp_play(PlayView *v){
    v->phase=in_range(v->phase,PLAY_IDLE,PLAY_OVER,PLAY_IDLE);
    v->options.color=v->options.color==PLAY_BLACK?PLAY_BLACK:PLAY_WHITE;
    v->options.bot=in_range(v->options.bot,0,15,0);
    v->options.depth=in_range(v->options.depth,0,99,0);v->bot_elo=in_range(v->bot_elo,0,4000,0);
    v->bot_flags&=PLAY_BOT_UNTIMED|PLAY_BOT_ELO_FLOOR;v->bot_elapsed=finite_in(v->bot_elapsed,0,1e6);
    if(v->setup_row>PLAY_ROWS)v->setup_row=PLAY_ROW_NONE;
    v->last_from=in_range(v->last_from,-1,63,-1);v->last_to=in_range(v->last_to,-1,63,-1);
    v->clock=finite_in(v->clock,0,1e6);v->bot_left=finite_in(v->bot_left,0,1e6);
    if(v->game_id<0)v->game_id=0;
    v->move_count=in_range(v->move_count,0,4096,0);
    v->result=in_range(v->result,PLAY_RESULT_NONE,PLAY_RESULT_DRAW,PLAY_RESULT_NONE);
    v->in_check=v->in_check!=0;
    v->side_to_move=v->side_to_move==PLAY_BLACK?PLAY_BLACK:PLAY_WHITE;
    if(v->held>PLAY_HELD_INPUT_SLIDE)v->held=PLAY_HELD_NO;
    /* taken[side] lists the other side's pieces, pawn to queen (type 1-5, colour bit 3, nothing above it),
     * in the order taken. The first byte that is not one ends the list; the last byte always ends it. */
    for(int side=0;side<2;side++){
        uint8_t colour=side==PLAY_WHITE?8:0;bool ended=false;
        for(int i=0;i<PLAY_TAKEN_MAX;i++){
            uint8_t p=v->taken[side][i];int type=p&7;
            if(i==PLAY_TAKEN_MAX-1||(p&0xF0)||type<1||type>5||(p&8)!=colour)ended=true;
            if(ended)v->taken[side][i]=0;
        }
    }
    v->eval_source=in_range(v->eval_source,PLAY_EVAL_NONE,PLAY_EVAL_SEARCH,PLAY_EVAL_NONE);
    v->eval_cp=v->eval_cp>32000?32000:v->eval_cp<-32000?-32000:v->eval_cp;
    v->eval_depth=in_range(v->eval_depth,0,99,0);v->bot_depth=in_range(v->bot_depth,0,99,0);
    v->bot_working=in_range(v->bot_working,0,99,0);v->bot_depth_cap=in_range(v->bot_depth_cap,0,99,0);
    v->bot_nps=finite_in(v->bot_nps,0,1e12);v->bot_used=finite_in(v->bot_used,0,1e6);
    clamp_tree(v);
}

/* The talk: the SECOND section (LabSecond, presentation.h), sent only while second.view is not AUTO. */
static void put_second(LinkWriter *w,const LabSecond *v){
    lw_i32(w,v->view);lw_i32(w,v->companion);lw_u32(w,v->epoch);lw_u64(w,v->base_us);lw_f64(w,v->base_seconds);lw_f64(w,v->rate);
    lw_i32(w,v->slide);lw_i32(w,v->slides);lw_str(w,v->slide_id,sizeof(v->slide_id));
}
static void get_second(LinkReader *r,LabSecond *v){
    v->view=lr_i32(r);v->companion=lr_i32(r);v->epoch=lr_u32(r);v->base_us=lr_u64(r);v->base_seconds=lr_f64(r);v->rate=lr_f64(r);
    v->slide=lr_i32(r);v->slides=lr_i32(r);lr_str(r,v->slide_id,sizeof(v->slide_id));
    /* a view this build does not know reads as AUTO: the second display then does what it did before the talk */
    v->view=in_range(v->view,LAB_SECOND_AUTO,LAB_SECOND_PAGE,LAB_SECOND_AUTO);v->companion=in_range(v->companion,0,65535,0);
    v->base_seconds=finite_in(v->base_seconds,0,1e6);v->rate=finite_in(v->rate,0,100);
    v->slide=in_range(v->slide,0,9999,0);v->slides=in_range(v->slides,0,9999,0);
}

size_t link_encode_state(const LinkStateMeta *meta,const LabSnapshot *s,uint8_t *out,size_t cap){
    BEGIN_ENCODE;
    lw_u64(&w,meta->session);lw_u32(&w,meta->seq);lw_u64(&w,meta->master_us);lw_u32(&w,meta->epoch);
    lw_u32(&w,5u+(meta->show.active?1u:0u)+(s->inspect.active?1u:0u)+(board_section_wanted(&s->live_board)?1u:0u)+(s->play_mode?1u:0u)+
           (s->second.view!=LAB_SECOND_AUTO?1u:0u));
    size_t at=begin_section(&w,LINK_SEC_TIMELINE);
    lw_u32(&w,s->version);lw_i32(&w,s->phase);lw_i32(&w,s->paused);lw_f64(&w,s->time);lw_f64(&w,s->phase_time);lw_f64(&w,s->playback_rate);
    lw_f64(&w,s->tree_duration);lw_f64(&w,meta->rfid_seconds);lw_f64(&w,meta->scan_seconds);lw_f64(&w,meta->system_seconds);
    lw_u32(&w,s->navigation_generation);lw_u32(&w,s->resume_generation);lw_i32(&w,s->manual_layer);lw_i32(&w,s->inspected_board);
    lw_i32(&w,s->live_game);lw_i32(&w,s->search_waiting);lw_i32(&w,s->game_turn);lw_str(&w,s->live_status,sizeof(s->live_status));
    end_section(&w,at);
    at=begin_section(&w,LINK_SEC_SEARCH);
    lw_bytes(&w,s->root_board,64);lw_bytes(&w,s->board,64);lw_bytes(&w,s->final_board,64);lw_bytes(&w,s->pv_board,sizeof(s->pv_board));
    for(int i=0;i<10;i++)lw_str(&w,s->pv_san[i],sizeof(s->pv_san[i]));
    lw_str(&w,s->bot_white,sizeof(s->bot_white));lw_str(&w,s->bot_black,sizeof(s->bot_black));
    const int32_t ints[12]={s->search_max_depth,s->root_side,s->move_from,s->move_to,s->current_ply,s->iteration,s->score_cp,
        s->candidates,s->visited,s->cutoffs,s->root_moves,s->pv_length};
    for(int i=0;i<12;i++)lw_i32(&w,ints[i]);
    lw_str(&w,s->detected_san,sizeof(s->detected_san));lw_str(&w,s->own_move_san,sizeof(s->own_move_san));put_stats(&w,&s->stats);
    end_section(&w,at);
    at=begin_section(&w,LINK_SEC_RFID);lw_f64(&w,s->rfid_delta_reference);end_section(&w,at);
    at=begin_section(&w,LINK_SEC_ACQ);
    const AcqSnapshot *a=&s->acquisition;
    for(int i=0;i<ACQ_CHAINS;i++)put_event(&w,&a->chain[i]);
    lw_u64(&w,a->time_us);lw_u64(&w,a->duration_us);lw_u64(&w,a->revealed);
    lw_i32(&w,a->completed);lw_i32(&w,a->occupied);lw_i32(&w,a->pending);lw_i32(&w,a->batch);lw_i32(&w,a->events_seen);
    lw_f64(&w,a->batch_fraction);lw_u8(&w,a->recording);lw_u8(&w,a->modeled);lw_u8(&w,a->replay_rejected);
    lw_bytes(&w,a->pieces,64);lw_str(&w,a->source,sizeof(a->source));lw_str(&w,a->replay_error,sizeof(a->replay_error));lw_i32(&w,s->scan_index);
    end_section(&w,at);
    at=begin_section(&w,LINK_SEC_VGA);lw_u32(&w,meta->vga_capture);lw_i32(&w,meta->vga_segment);end_section(&w,at);
    if(meta->show.active){
        const LinkShow *v=&meta->show;
        at=begin_section(&w,LINK_SEC_SHOW);
        lw_u8(&w,v->active);lw_u8(&w,v->segment);lw_u8(&w,v->segments);lw_u32(&w,v->epoch);lw_u64(&w,v->base_us);
        lw_f64(&w,v->base_seconds);lw_f64(&w,v->rate);lw_f64(&w,v->black_seconds);lw_f64(&w,v->title_seconds);
        lw_f64(&w,v->video_start);lw_f64(&w,v->video_end);
        lw_str(&w,v->title,sizeof(v->title));lw_str(&w,v->line1,sizeof(v->line1));lw_str(&w,v->line2,sizeof(v->line2));
        end_section(&w,at);
    }
    if(s->inspect.active){at=begin_section(&w,LINK_SEC_INSPECT);put_inspect(&w,&s->inspect);end_section(&w,at);}
    if(board_section_wanted(&s->live_board)){at=begin_section(&w,LINK_SEC_BOARDIO);put_board(&w,&s->live_board);end_section(&w,at);}
    if(s->play_mode){at=begin_section(&w,LINK_SEC_PLAY);put_play(&w,&s->play);end_section(&w,at);}
    if(s->second.view!=LAB_SECOND_AUTO){at=begin_section(&w,LINK_SEC_SECOND);put_second(&w,&s->second);end_section(&w,at);}
    END_ENCODE;
}
bool link_decode_state(const uint8_t *in,size_t len,LinkStateMeta *meta,LabSnapshot *s){
    LinkReader r;lr_init(&r,in,len);memset(meta,0,sizeof(*meta));memset(s,0,sizeof(*s));
    meta->session=lr_u64(&r);meta->seq=lr_u32(&r);meta->master_us=lr_u64(&r);meta->epoch=lr_u32(&r);
    uint32_t sections=lr_u32(&r);bool timeline=false;
    for(uint32_t i=0;i<sections&&!r.error;i++){
        uint16_t id=lr_u16(&r);lr_u16(&r);uint32_t size=lr_u32(&r);
        if(r.error||size>lr_left(&r))return false;
        LinkReader q;lr_init(&q,r.data+r.pos,size);lr_skip(&r,size);
        if(id==LINK_SEC_TIMELINE){
            s->version=lr_u32(&q);s->phase=lr_i32(&q);s->paused=lr_i32(&q);s->time=lr_f64(&q);s->phase_time=lr_f64(&q);s->playback_rate=lr_f64(&q);
            s->tree_duration=lr_f64(&q);meta->rfid_seconds=lr_f64(&q);meta->scan_seconds=lr_f64(&q);meta->system_seconds=lr_f64(&q);
            s->navigation_generation=lr_u32(&q);s->resume_generation=lr_u32(&q);s->manual_layer=lr_i32(&q);s->inspected_board=lr_i32(&q);
            s->live_game=lr_i32(&q);s->search_waiting=lr_i32(&q);s->game_turn=lr_i32(&q);lr_str(&q,s->live_status,sizeof(s->live_status));
            timeline=!q.error;
        }else if(id==LINK_SEC_SEARCH){
            lr_bytes(&q,s->root_board,64);lr_bytes(&q,s->board,64);lr_bytes(&q,s->final_board,64);lr_bytes(&q,s->pv_board,sizeof(s->pv_board));
            for(int k=0;k<10;k++)lr_str(&q,s->pv_san[k],sizeof(s->pv_san[k]));
            lr_str(&q,s->bot_white,sizeof(s->bot_white));lr_str(&q,s->bot_black,sizeof(s->bot_black));
            s->search_max_depth=lr_i32(&q);s->root_side=lr_i32(&q);s->move_from=lr_i32(&q);s->move_to=lr_i32(&q);s->current_ply=lr_i32(&q);
            s->iteration=lr_i32(&q);s->score_cp=lr_i32(&q);s->candidates=lr_i32(&q);s->visited=lr_i32(&q);s->cutoffs=lr_i32(&q);
            s->root_moves=lr_i32(&q);s->pv_length=lr_i32(&q);
            lr_str(&q,s->detected_san,sizeof(s->detected_san));lr_str(&q,s->own_move_san,sizeof(s->own_move_san));get_stats(&q,&s->stats);
        }else if(id==LINK_SEC_RFID){
            s->rfid_delta_reference=lr_f64(&q);
        }else if(id==LINK_SEC_ACQ){
            AcqSnapshot *a=&s->acquisition;
            for(int k=0;k<ACQ_CHAINS;k++)get_event(&q,&a->chain[k]);
            a->time_us=lr_u64(&q);a->duration_us=lr_u64(&q);a->revealed=lr_u64(&q);
            a->completed=lr_i32(&q);a->occupied=lr_i32(&q);a->pending=lr_i32(&q);a->batch=lr_i32(&q);a->events_seen=lr_i32(&q);
            a->batch_fraction=lr_f64(&q);a->recording=lr_u8(&q)!=0;a->modeled=lr_u8(&q)!=0;a->replay_rejected=lr_u8(&q)!=0;
            lr_bytes(&q,a->pieces,64);lr_str(&q,a->source,sizeof(a->source));lr_str(&q,a->replay_error,sizeof(a->replay_error));s->scan_index=lr_i32(&q);
        }else if(id==LINK_SEC_VGA){
            meta->vga_capture=lr_u32(&q);meta->vga_segment=lr_i32(&q);
        }else if(id==LINK_SEC_SHOW){
            LinkShow *v=&meta->show;
            v->active=lr_u8(&q);v->segment=lr_u8(&q);v->segments=lr_u8(&q);v->epoch=lr_u32(&q);v->base_us=lr_u64(&q);
            v->base_seconds=lr_f64(&q);v->rate=lr_f64(&q);v->black_seconds=lr_f64(&q);v->title_seconds=lr_f64(&q);
            v->video_start=lr_f64(&q);v->video_end=lr_f64(&q);
            lr_str(&q,v->title,sizeof(v->title));lr_str(&q,v->line1,sizeof(v->line1));lr_str(&q,v->line2,sizeof(v->line2));
            /* Times a renderer uses must be finite and ordered before it sees them. */
            const double times[]={v->base_seconds,v->rate,v->black_seconds,v->title_seconds,v->video_start,v->video_end};
            bool sane=true;for(int k=0;k<6;k++)if(!isfinite(times[k])||times[k]<-1e6||times[k]>1e6)sane=false;
            if(!sane||v->rate<0||v->black_seconds<0||v->title_seconds<0||v->video_start<0||v->video_end<v->video_start)memset(v,0,sizeof(*v));
            v->active=v->active!=0;
        }else if(id==LINK_SEC_INSPECT){
            get_inspect(&q,&s->inspect);
            LabInspect *v=&s->inspect;v->active=v->active!=0;
            /* squares address the board: -1 (none) or 0..63 */
            if(v->move_from<-1||v->move_from>63)v->move_from=-1;if(v->move_to<-1||v->move_to>63)v->move_to=-1;
        }else if(id==LINK_SEC_BOARDIO){
            get_board(&q,&s->live_board);
            LabBoardIO *v=&s->live_board;
            /* Renderers index tables by these: an unknown status reads as no board, kinds stay in range. */
            if(v->status<LAB_BOARD_ABSENT||v->status>LAB_BOARD_LIVE)v->status=LAB_BOARD_ABSENT;
            if(v->value<-1||v->value>9999)v->value=-1;
            if(!isfinite(v->last_seconds))v->last_seconds=0;
            for(uint32_t k=0;k<v->count;k++){LabBoardEvent *e=&v->events[k];if(e->kind>LAB_BEV_SENT)e->kind=0;if(!isfinite(e->host_seconds))e->host_seconds=0;}
        }else if(id==LINK_SEC_PLAY){
            get_play(&q,&s->play);s->play_mode=1;clamp_play(&s->play);
        }else if(id==LINK_SEC_SECOND){
            get_second(&q,&s->second);
        }
        /* A known section that is shorter than this build expects is malformed;
         * extra trailing bytes from a newer minor version are simply ignored. */
        if(q.error)return false;
    }
    /* Indices used to address arrays must be in range before any renderer sees them. */
    if(s->pv_length<0)s->pv_length=0;if(s->pv_length>10)s->pv_length=10;
    if(s->current_ply<0)s->current_ply=0;if(s->current_ply>10)s->current_ply=10;
    /* -1 means "no move yet" and must survive; anything else out of range is dropped. */
    if(s->move_from<-1||s->move_from>63)s->move_from=-1;if(s->move_to<-1||s->move_to>63)s->move_to=-1;
    for(int k=0;k<ACQ_CHAINS;k++)if(s->acquisition.chain[k].square>63)s->acquisition.chain[k].square=0;
    return !r.error&&timeline&&s->phase>=LAB_PHASE_TREE&&s->phase<=LAB_PHASE_SYSTEM;
}

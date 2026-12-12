#ifndef LAB_LINK_PROTO_H
#define LAB_LINK_PROTO_H
/* Wire protocol between the Pi 5 master and the Pi 3B+ secondary display.
 * See LINK_PROTOCOL.txt. This file is transport-free and renderer-free: it
 * only converts typed messages to and from bytes, so it is unit-testable and
 * byte-identical in both device projects (tools/sync_rpi3b.py --check enforces it).
 *
 * Frame = 16-byte header + payload:
 *   u32 magic "E453" | u16 type | u16 flags | u32 payload bytes | u32 CRC-32
 * Every integer is little-endian. Unknown message types and unknown STATE
 * sections are skipped by length, which is how new modes are added without
 * breaking an older peer. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tree3d/presentation.h"
#include "../tree3d/rfid_slice.h"

#define LINK_MAGIC 0x33353445u /* 'E','4','5','3' */
#define LINK_PROTO_MAJOR 1
#define LINK_PROTO_MINOR 8   /* 1: the SHOW section (interlude: title card and video); 2: BOARDIO (the live control board); 3: PLAY;
                              * 4: the talk: the SECOND section, PLAY's player fields, STATUS.view;
                              * 5: PLAY ends with the bot's search tree and its time in the game (a 1.4 peer skips them,
                              *    and a 1.4 PLAY reads here as no tree);
                              * 6: PLAY's last byte, the set-up row the dial turns (a 1.5 PLAY reads as no row);
                              * 7: PLAY ends with the bot's depth limit and its Elo estimate (a 1.6 PLAY reads as neither);
                              * 8: PLAY ends with the bot's flags (no time limit; the estimate a floor) and the seconds it
                              *    has thought on this move (a 1.7 PLAY reads as a timed bot, a plain estimate) */
#define LINK_DEFAULT_PORT 45353
#define LINK_HEADER_BYTES 16
#define LINK_MAX_PAYLOAD (1u<<20)
/* The size of the buffers a STATE is encoded into (link_net.c, link_replay.c, the tests); a receiver
 * takes up to LINK_MAX_PAYLOAD. The largest STATE this build can make, every optional section present
 * and every text field full, is printed by make check_link, which fails if it passes three quarters of
 * this. A STATE that does not fit is never sent and never silent (LinkInfo.oversize, link_net.c). */
#ifndef LINK_STATE_MAX_BYTES   /* tests/link_oversize_test.c is built with a smaller limit */
#define LINK_STATE_MAX_BYTES 16384
#endif
#define LINK_SMALL_MAX_BYTES 512

enum { LINK_MSG_HELLO=1, LINK_MSG_WELCOME, LINK_MSG_REJECT, LINK_MSG_READY, LINK_MSG_STATE,
       LINK_MSG_VGA_CAPTURE, LINK_MSG_COMMAND, LINK_MSG_COMMAND_ACK, LINK_MSG_PING, LINK_MSG_PONG,
       LINK_MSG_INPUT, LINK_MSG_POINTER, LINK_MSG_STATUS, LINK_MSG_BYE, LINK_MSG_RESYNC, LINK_MSG_BLOB,
       LINK_MSG_RFID_SLICE, LINK_MSG_SETTING };
/* SETTING (either direction): one line of text, "name value...", for a display
 * setting the other Pi should take over: the adapter board (make swap_vga) and
 * the output curves (the CURVES window). visual_lab/output_control.c owns the
 * names. A peer that does not know the message ignores it. */
#define LINK_SETTING_MAX_BYTES 8192
/* RFID_SLICE: the companion's field section as raw samples (rfid_slice.h),
 * 32-bit floats, about 12.6 kB. Latest-wins like STATE: the display draws the
 * newest one it has, so no packet is needed per rendered frame. */
#define LINK_RFID_SLICE_MAX_BYTES (sizeof(RfidSlice)+64)
/* BLOB: a small recorded-input file the master owns and the secondary's local
 * models need (u16 kind | str name | u32 size | bytes). This is the adapter
 * path for real data: an acquisition recording or a measured rail trace reaches
 * the companion's own model code instead of being baked into either binary. */
enum { LINK_BLOB_ACQ_REPLAY=1, LINK_BLOB_POWER_TRACE=2 };
#define LINK_BLOB_MAX_BYTES (512u*1024u)
enum { LINK_ROLE_PRIMARY=1, LINK_ROLE_SECONDARY=2 };
/* Capability bits. Modes are capabilities: a future mode adds a bit, a STATE
 * section and a renderer, and is only selected when both ends advertise it. */
enum { LINK_CAP_MODE_SEARCH=1u<<0, LINK_CAP_MODE_RFID=1u<<1, LINK_CAP_MODE_BOARD=1u<<2,
       LINK_CAP_MODE_SYSTEM=1u<<3, LINK_CAP_MODE_SCOPE=1u<<4, LINK_CAP_PCB_EXPLORER=1u<<5,
       LINK_CAP_SHARED_POINTER=1u<<6, LINK_CAP_LOCAL_INPUT=1u<<7, LINK_CAP_VGA_CAPTURE=1u<<8,
       LINK_CAP_ACQ_AUTHORITATIVE=1u<<9, LINK_CAP_SHOW=1u<<10,
       LINK_CAP_TALK=1u<<11 /* the talk: the SECOND section, the player view, page companions */ };
#define LINK_CAPS_PHASE2 (LINK_CAP_MODE_SEARCH|LINK_CAP_MODE_RFID|LINK_CAP_MODE_BOARD|LINK_CAP_MODE_SYSTEM| \
    LINK_CAP_MODE_SCOPE|LINK_CAP_PCB_EXPLORER|LINK_CAP_SHARED_POINTER|LINK_CAP_LOCAL_INPUT| \
    LINK_CAP_VGA_CAPTURE|LINK_CAP_ACQ_AUTHORITATIVE|LINK_CAP_SHOW|LINK_CAP_TALK)
enum { LINK_REJECT_VERSION=1, LINK_REJECT_SCHEMA, LINK_REJECT_ROLE, LINK_REJECT_BUSY,
       LINK_REJECT_NETWORK   /* the display's address is outside the master's allow range (link.conf) */ };
enum { LINK_SEC_TIMELINE=1, LINK_SEC_SEARCH, LINK_SEC_RFID, LINK_SEC_ACQ, LINK_SEC_VGA, LINK_SEC_SHOW,
       LINK_SEC_INSPECT, /* the selected search tree node (LabInspect), sent only while one is selected */
       LINK_SEC_BOARDIO, /* the live control board (LabBoardIO), sent while a board port exists or events are held */
       LINK_SEC_PLAY,    /* the player's game (PlayView), sent while play_mode is set: --play, and always in --talk */
       LINK_SEC_SECOND   /* the talk (LabSecond): what the second display shows and the slide's clock; sent only
                          * while second.view is not LAB_SECOND_AUTO (no section = AUTO, as the old loops) */ };
/* Commands are idempotent or carry the state they were issued against, and
 * every one has a per-sender sequence number the master applies at most once. */
enum { LINK_CMD_SET_PAUSED=1, /* a = desired paused 0/1 */
       LINK_CMD_NEXT_PHASE,   /* a = phase the sender was looking at */
       LINK_CMD_RESET,
       LINK_CMD_STEP,         /* a = -1 or +1 second */
       LINK_CMD_INSPECT,      /* pause for the companion PCB explorer */
       LINK_CMD_RESUME };
enum { LINK_LAYOUT_SECONDARY_LEFT=0, LINK_LAYOUT_SECONDARY_RIGHT, LINK_LAYOUT_SECONDARY_ABOVE, LINK_LAYOUT_SECONDARY_BELOW };
enum { LINK_POINTER_NATIVE=0, LINK_POINTER_SHARED=1 };

typedef struct { uint16_t type,flags; uint32_t length,crc; } LinkHeader;
typedef struct {
    uint16_t major,minor; uint32_t role,schema,caps; uint64_t instance;
    uint16_t width,height; float refresh_hz; char build[64],host[64];
} LinkHello;
typedef struct {
    uint16_t major,minor; uint64_t session; uint32_t caps,schema;
    uint16_t width,height; float refresh_hz; uint8_t layout,pointer_mode; uint16_t state_hz;
    uint64_t master_us; char build[64],host[64];
} LinkWelcome;
typedef struct { uint32_t code; char reason[160]; } LinkReject;
/* The show's interlude between presentation loops (minor 1, LINK_CAP_SHOW):
 * black, a title card, then a part of the video, drawn by each display from
 * its own copy of the file. Sent only while active; no section = not active.
 * Interlude time = base_seconds + (master clock - base_us) / 1e6 x rate
 * (link_show_time); rate 0 while paused. */
typedef struct {
    uint8_t active,segment,segments;  /* segment 1-based, of segments */
    uint32_t epoch;                   /* increases with every interlude */
    uint64_t base_us;                 /* master clock (us) at base_seconds */
    double base_seconds,rate;
    double black_seconds,title_seconds; /* black, then the title, then the video */
    double video_start,video_end;     /* seconds of the file played (equal: no video) */
    char title[48],line1[96],line2[96];
} LinkShow;
/* Everything in STATE that is not a LabSnapshot field. */
typedef struct {
    uint64_t session; uint32_t seq; uint64_t master_us;
    uint32_t epoch;          /* increments at every timeline discontinuity */
    uint32_t vga_capture;    /* id of the raster capture the scope should use, 0 = none */
    int32_t vga_segment;
    double rfid_seconds,scan_seconds,system_seconds; /* phase durations after the tree */
    LinkShow show;           /* the interlude, when one is playing */
} LinkStateMeta;
typedef struct { uint64_t instance; uint32_t seq,state_seq; uint16_t kind; int32_t a,b; double value; } LinkCommand;
typedef struct { uint32_t id; uint64_t t0,t1,t2; } LinkPing; /* PONG echoes id,t0 and adds t1 (rx), t2 (tx) */
typedef struct { uint16_t key; uint8_t down; } LinkKey;
#define LINK_MAX_KEYS 16
/* Secondary -> master: raw local input, pointer motion in the secondary's logical pixels. */
typedef struct { uint32_t seq; float dx,dy,wheel; uint8_t buttons,key_count; LinkKey keys[LINK_MAX_KEYS]; } LinkInput;
/* Master -> secondary: the shared pointer as it applies to the secondary display. */
typedef struct { uint32_t seq; uint8_t focus; float x,y,wheel; uint8_t buttons,key_count; LinkKey keys[LINK_MAX_KEYS]; } LinkPointer;
typedef struct {
    float fps,frame_ms,worst_ms; uint32_t state_age_ms,rss_kb,frames,resyncs; int32_t phase;
    uint8_t explorer,ready; char note[96];
    uint8_t view;            /* LINK_SHOWN_*: what the second display draws now (minor 4; an older peer: LINK) */
} LinkStatus;
/* What a STATUS says the second display is drawing. A value this build does not know reads as LINK. */
enum { LINK_SHOWN_LINK=0,     /* its own link screen: no state, or the link is down */
       LINK_SHOWN_PLAYER,     /* the visitor's game */
       LINK_SHOWN_TIMELINE,   /* the old companion views, following the timeline */
       LINK_SHOWN_PAGE,       /* a page companion of the talk */
       LINK_SHOWN_INTERLUDE,  /* the show's title card and video */
       LINK_SHOWN_TEST,       /* a colour test picture */
       LINK_SHOWN_EXPLORER }; /* its local PCB explorer */
/* Sampled scanlines of the master's own frame: fifteen representative rows
 * (every 80th, as the raster model uses) of 6-bit codes, plus whole-frame
 * statistics. The secondary rebuilds the moving scope window from these at its
 * own frame rate. This is waveform telemetry, not an image of the display. */
#define LINK_VGA_ROWS 15
#define LINK_VGA_WIDTH 1600
typedef struct {
    uint64_t session; uint32_t id; int32_t segment;
    float mean_volts[3],peak_volts[3],duty[3][6];
    uint8_t scanline[3][VGA_SCOPE_SAMPLES];
    uint8_t codes[LINK_VGA_ROWS][LINK_VGA_WIDTH][3];
} LinkVgaCapture;
#define LINK_VGA_CAPTURE_MAX_BYTES (sizeof(LinkVgaCapture)+256)

uint32_t link_crc32(const uint8_t *data,size_t length);
void link_encode_header(uint8_t out[LINK_HEADER_BYTES],uint16_t type,const uint8_t *payload,uint32_t length);
/* False for a bad magic or an oversized length: the stream cannot be trusted. */
bool link_decode_header(const uint8_t in[LINK_HEADER_BYTES],LinkHeader *header);

/* Encoders return the payload size, or 0 if the buffer is too small.
 * Decoders return false for truncated or malformed payloads. */
size_t link_encode_hello(const LinkHello *m,uint8_t *out,size_t cap);
bool link_decode_hello(const uint8_t *in,size_t len,LinkHello *m);
size_t link_encode_welcome(const LinkWelcome *m,uint8_t *out,size_t cap);
bool link_decode_welcome(const uint8_t *in,size_t len,LinkWelcome *m);
size_t link_encode_reject(const LinkReject *m,uint8_t *out,size_t cap);
bool link_decode_reject(const uint8_t *in,size_t len,LinkReject *m);
size_t link_encode_command(const LinkCommand *m,uint8_t *out,size_t cap);
bool link_decode_command(const uint8_t *in,size_t len,LinkCommand *m);
size_t link_encode_ping(const LinkPing *m,uint8_t *out,size_t cap);
bool link_decode_ping(const uint8_t *in,size_t len,LinkPing *m);
size_t link_encode_input(const LinkInput *m,uint8_t *out,size_t cap);
bool link_decode_input(const uint8_t *in,size_t len,LinkInput *m);
size_t link_encode_pointer(const LinkPointer *m,uint8_t *out,size_t cap);
bool link_decode_pointer(const uint8_t *in,size_t len,LinkPointer *m);
size_t link_encode_status(const LinkStatus *m,uint8_t *out,size_t cap);
bool link_decode_status(const uint8_t *in,size_t len,LinkStatus *m);
size_t link_encode_u32(uint32_t value,uint8_t *out,size_t cap); /* COMMAND_ACK, READY, BYE, RESYNC */
size_t link_encode_setting(const char *text,uint8_t *out,size_t cap);
bool link_decode_setting(const uint8_t *in,size_t len,char *text,size_t size);
bool link_decode_u32(const uint8_t *in,size_t len,uint32_t *value);
size_t link_encode_rfid_slice(const RfidSlice *m,uint8_t *out,size_t cap);
bool link_decode_rfid_slice(const uint8_t *in,size_t len,RfidSlice *m);
size_t link_encode_vga(const LinkVgaCapture *m,uint8_t *out,size_t cap);
bool link_decode_vga(const uint8_t *in,size_t len,LinkVgaCapture *m);
/* STATE carries every LabSnapshot field except the VgaTelemetry arrays, which
 * the secondary derives from the referenced LinkVgaCapture. */
size_t link_encode_state(const LinkStateMeta *meta,const LabSnapshot *s,uint8_t *out,size_t cap);
bool link_decode_state(const uint8_t *in,size_t len,LinkStateMeta *meta,LabSnapshot *s);
#endif

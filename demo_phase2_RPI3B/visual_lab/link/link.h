#ifndef LAB_LINK_H
#define LAB_LINK_H
/* Ethernet link between the two displays. One TCP connection carries
 * everything; a background thread owns the sockets so the render thread never
 * blocks on the network. All calls here are non-blocking and thread-safe.
 *
 *   Pi 5 master    link_master_*     listens, owns the timeline, publishes STATE
 *   Pi 3B+ display link_secondary_*  connects (or discovers), renders from STATE
 *
 * Protocol and handshake: LINK_PROTOCOL.txt. */
#include "link_proto.h"
#include "link_timeline.h"

/* Presentation commands as the master loop consumes them (unchanged values). */
enum { LAB_CMD_PAUSE=1, LAB_CMD_NEXT=2, LAB_CMD_RESET=4, LAB_CMD_BACK=8, LAB_CMD_FORWARD=16,
       LAB_CMD_INSPECT=32, LAB_CMD_RESUME=64 };

/* Who may connect to the master: link.conf's "allow = A.B.C.D/N". The two Pis talk over their
 * Ethernet cable only (10.45.3.0/24 on the Pi 5): a display that reaches the master from any other
 * network is told why and closed at once. All zero = any address (the default). */
typedef struct {
    bool limited;            /* false: any address */
    uint32_t network,mask;   /* host byte order; network has no bits outside mask */
    bool loopback;           /* 127.0.0.0/8 is inside too: always set by link_allow_parse (this machine's
                              * own shows and tests); only a test clears it, to try a refusal on loopback */
} LinkAllow;
/* "A.B.C.D/N" (N 0-32; a bare address is /32) or "any". False for anything else, *out untouched. */
bool link_allow_parse(const char *text,LinkAllow *out);
/* address: an IPv4 address in host byte order. */
bool link_allow_contains(const LinkAllow *allow,uint32_t address);
/* "10.45.3.0/24", or "any". */
void link_allow_format(const LinkAllow *allow,char *out,size_t size);

typedef struct {
    int port;                /* TCP; UDP discovery beacons use the same number */
    char master_host[128];   /* secondary: empty = find the master by its beacon */
    char bind_host[64];      /* master: empty = every interface */
    int state_hz;            /* master: STATE messages per second */
    int layout,pointer_mode; /* master: LINK_LAYOUT_*, LINK_POINTER_* */
    int display_w,display_h; float refresh_hz;
    char build[64];
    bool discovery;          /* master: send beacons; secondary: listen for them */
    LinkAllow allow;         /* master: the addresses a display may connect from (default: any) */
} LinkConfig;
void link_config_defaults(LinkConfig *config,int role);
/* key=value lines; unknown keys are ignored. Returns false if unreadable. A malformed allow range is
 * refused with a log line and leaves only this machine allowed: the link never opens to every network. */
bool link_config_load(LinkConfig *config,const char *path);

typedef enum { LINK_DOWN,LINK_CONNECTING,LINK_HANDSHAKE,LINK_UP,LINK_REJECTED } LinkPhase;
typedef struct {
    LinkPhase phase;
    bool peer_ready;
    uint32_t caps;
    uint64_t session;
    int layout,pointer_mode;
    int peer_w,peer_h; float peer_hz;
    char peer_host[64],peer_build[64],peer_address[64];
    char reason[160];        /* last reject/disconnect reason */
    double rtt_ms,up_seconds,idle_seconds;
    unsigned connects,drops,states,commands,resyncs;
    unsigned oversize;       /* master: STATEs too large for LINK_STATE_MAX_BYTES, NOT sent. Must stay 0;
                              * once it is not, text says LINK ERROR until the program restarts */
    unsigned refused;        /* master: connections closed at once because they came from outside allow */
    LinkStatus peer;         /* master only: the secondary's last health report (peer.view: what it shows) */
    char text[200];          /* one-line human summary for overlays and logs */
} LinkInfo;

typedef struct { uint16_t kind; char name[64]; uint32_t size; uint8_t *data; } LinkBlob;

uint64_t link_now_us(void);  /* CLOCK_MONOTONIC */
void link_log(const char *format,...);

/* ---- master ---- */
bool link_master_start(const LinkConfig *config);
/* Call every frame with the snapshot just rendered. vga_capture is the id
 * returned by link_master_vga_capture while the scope is live, else 0. */
void link_master_publish(const LabSnapshot *snapshot,uint32_t vga_capture,int vga_segment);
uint32_t link_master_vga_capture(const LinkVgaCapture *capture);
/* The interlude as STATE carries it from now on (active 0: none). */
void link_master_show(const LinkShow *show);
/* RFID phase: the companion's field section for this frame (latest wins). */
void link_master_rfid_slice(const RfidSlice *slice);
/* Commands from the secondary as LAB_CMD_* bits, each applied at most once
 * and only if it still makes sense against the master's current state. */
unsigned link_master_commands(const LabSnapshot *current);
int link_master_take_input(LinkInput *out,int max);
void link_master_send_pointer(const LinkPointer *pointer);
void link_master_blob(int kind,const char *name,const void *data,size_t size);
void link_master_info(LinkInfo *info);
/* SETTING lines (LINK_PROTOCOL.txt): sent only while the secondary is linked;
 * take returns false when none is waiting. */
void link_master_setting(const char *text);
bool link_master_take_setting(char *out,size_t size);
void link_master_stop(void);

/* ---- secondary ---- */
typedef struct {
    bool have_state,connected,stale; double state_age; uint32_t vga_capture; int vga_segment;
    uint64_t master_us;      /* this display's estimate of the master's clock now */
    LinkShow show;           /* the interlude in the newest state (active 0: none) */
} LinkFrame;
bool link_secondary_start(const LinkConfig *config);
/* Once per frame: the snapshot to draw now, extrapolated from the newest STATE. */
LinkFrame link_secondary_frame(double dt,LabSnapshot *out);
/* Borrowed until the next link_secondary_frame; NULL if that capture has not arrived. */
const LinkVgaCapture *link_secondary_vga(uint32_t id);
/* True once per newly received field section. */
bool link_secondary_take_rfid_slice(RfidSlice *out);
void link_secondary_command(int kind,int a);
void link_secondary_input(const LinkInput *input);
int link_secondary_take_pointer(LinkPointer *out,int max);
/* Caller frees blob->data. Returns false when none is waiting. */
bool link_secondary_take_blob(LinkBlob *blob);
void link_secondary_set_ready(bool ready);
void link_secondary_report(const LinkStatus *status);
void link_secondary_info(LinkInfo *info);
void link_secondary_setting(const char *text);
bool link_secondary_take_setting(char *out,size_t size);
void link_secondary_stop(void);
#endif

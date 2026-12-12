/* Which adapter board this CRT drives and its output curves: see output_control.h.
 *
 * make swap_vga (platform/vga_swap.py) writes config/vga.conf and drops a
 * request in /dev/shm; this file applies it at once, tells the other Pi over
 * the cable link ("vga_board <its new board> <id>"), and reports what happened
 * in /dev/shm/ece453-vga-status, which the tool waits for. The boards trade
 * places, so the other Pi gets the board this one had. Every SETTING line:
 *   vga_board <board> <id>       take this board now (and keep it)
 *   vga_board_ack <board> <id>   done
 *   board_is <board>             what the sender drives (sent on every link-up)
 *   curves <bypass 0|1> <curves> master -> secondary: the secondary's curves
 *   test <seconds> <test>        master -> secondary: show this color test (test_patterns.h's
 *                                text form, e.g. "test 0.000 ramp -1 0 0 0"), begun that many
 *                                seconds ago on the master (so a cycling test stays in step,
 *                                also when it is sent again at a link-up)
 *   test off                     master -> secondary: the test is over
 *   test_end                     secondary -> master: Esc on the secondary's keyboard
 *   vga_force swapped|fitted     master -> secondary: the talk's video slide shows the boards swapped or
 *                                as fitted (the board each display had at start), in memory only
 *   vga_force end                master -> secondary: the force is over: the board as fitted again, and
 *                                its vga.conf as at start should the presenter's swap have rewritten it
 * While a color test runs a display shows the board's table without curves. On this Mac (no adapter
 * board) a display that drives a board other than the one fitted shows the colour error the real
 * mismatch makes, each level's six bits reversed, through the window's last pass, so the swap can be
 * rehearsed here. */
#include "output_control.h"
#include "display.h"
#include "link/link.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* This display's own files: in config/, as on the Pis, or in the folder LAB_DISPLAY_CONFIG_DIR
 * names (on the Mac both windows run from one project, so platform/mac_show.py gives each a
 * folder of its own under platform/generated/, which neither git nor tools/deploy.sh carries). */
static char vga_conf[600]="config/vga.conf";
#define VGA_CONF vga_conf
#define REQUEST_FILE "/dev/shm/ece453-vga-request"
#define STATUS_FILE "/dev/shm/ece453-vga-status"
/* The earlier CRT demo's colour tests on the Pi 5 (make color, make color_sweep ... in
 * ~/Desktop/ece453_demo_pi5/chess_engine) keep their own reverse_dac_bits; it follows the
 * board here so their levels stay right after a swap. No such file (the Pi 3B+): nothing. */
#define LEGACY_COLOUR_INI "Desktop/ece453_demo_pi5/chess_engine/demo/pi5/display.ini"
static char curves_file[2][600]={"config/curves.conf","config/curves_peer.conf"};

static struct {
    bool ready,master;
    int board,peer_board;char board_from[96];
    int fitted;bool fitted_file;  /* the board at start, and whether vga.conf named it (else display.ini did) */
    bool board_saved;             /* vga.conf written since start (a swap) */
    int forced;bool end_due;      /* the talk's forced board (-1: none); master: a vga_force end not yet sent */
    LabCurves curves[2];bool bypass[2];
    bool save_due[2];double changed_at[2];
    bool peer_dirty;double peer_sent_at;
    bool linked;char peer_name[64];
    char request_id[40],request_state[24];int request_peer_board;double request_at;
    double polled_at,now;
    LabTest test;bool testing;double test_started; /* a color test (lab_output_set_test) */
} oc={.peer_board=-1,.forced=-1};
static int other_board(int board){return board==LAB_BOARD_REVERSED?LAB_BOARD_CORRECTED:LAB_BOARD_REVERSED;}
static int shown_board(void){return oc.forced>=0?oc.forced:oc.board;}

static bool write_atomic(const char *path,const char *text){
    char temp[512];snprintf(temp,sizeof(temp),"%s.tmp%d",path,(int)getpid());
    FILE *f=fopen(temp,"w");if(!f)return false;
    bool ok=fputs(text,f)>=0;ok=fclose(f)==0&&ok;
    if(!ok||rename(temp,path)!=0){unlink(temp);return false;}
    return true;
}
static char *read_small(const char *path){
    FILE *f=fopen(path,"r");if(!f)return NULL;
    char *text=calloc(1,16384);size_t n=text?fread(text,1,16383,f):0;fclose(f);
    if(text)text[n]=0;
    return text;
}
static const char *value_of(const char *text,const char *key,char *out,size_t size){
    size_t k=strlen(key);out[0]=0;
    for(const char *line=text;line&&*line;){
        while(*line==' '||*line=='\t')line++;
        if(!strncmp(line,key,k)){
            const char *v=line+k;while(*v==' '||*v=='\t')v++;
            if(*v=='='||*v==':'){v++;while(*v==' '||*v=='\t')v++;size_t n=strcspn(v,"\r\n");if(n>=size)n=size-1;memcpy(out,v,n);out[n]=0;
                while(n&&(out[n-1]==' '||out[n-1]=='\t'))out[--n]=0;return out;}
        }
        line=strchr(line,'\n');if(line)line++;
    }
    return NULL;
}

static void apply(void){
    unsigned char codes[3][256],plain[3][256];LabCurves identity;lab_curves_identity(&identity);
    /* A color test shows exact levels: the board's encoding and nothing else. */
    bool straight=oc.bypass[LAB_OUTPUT_THIS]||oc.testing;
    int board=shown_board();
    lab_output_codes(straight?&identity:&oc.curves[LAB_OUTPUT_THIS],board,codes);
    lab_output_codes(&identity,board,plain);
    bool fast=board==LAB_BOARD_CORRECTED&&!memcmp(codes,plain,sizeof(codes));
    lab_display_set_output(codes,plain,fast);
#if defined(__APPLE__)
    /* A window on this Mac (display.h): an ordinary monitor, so the curves alone, as 8-bit
     * values (no board, no bit order), or a colour test's levels L, drawn as L<<2, as L*255/63
     * (the DAC's full scale is level 63); nothing at all while both are plain. While the codes
     * are for a board other than the one fitted (a swap), each value shows the level the fitted
     * board's ladder makes of its code, as on the CRT: the six bits reversed. */
    unsigned char values[3][256];
    bool curves=!straight&&!lab_curves_is_identity(&oc.curves[LAB_OUTPUT_THIS]),mismatch=board!=oc.fitted;
    for(int ch=0;ch<3;ch++)for(int v=0;v<256;v++){
        unsigned level=oc.fitted==LAB_BOARD_REVERSED?lab_reverse6(codes[ch][v]):codes[ch][v];
        values[ch][v]=(unsigned char)(mismatch||oc.testing?(level*255+31)/63:curves?lab_output_value(&oc.curves[LAB_OUTPUT_THIS],ch,v):v);
    }
    lab_display_set_window_output(values,curves||oc.testing||mismatch,oc.testing);
#endif
}
static void write_status(void){
    char text[512];
    snprintf(text,sizeof(text),"id=%s\nrequest=%s\nboard=%s\nboard_from=%s\nlinked=%d\npeer=%s\npeer_board=%s\npid=%d\n",
        oc.request_id[0]?oc.request_id:"-",oc.request_state[0]?oc.request_state:"none",lab_board_name(oc.board),oc.board_from,
        oc.linked,oc.peer_name[0]?oc.peer_name:"-",oc.peer_board<0?"unknown":lab_board_name(oc.peer_board),(int)getpid());
    write_atomic(STATUS_FILE,text);
}
static void sync_legacy_colour_tests(void){
    const char *home=getenv("HOME");if(!home||!home[0])return;
    char path[512];snprintf(path,sizeof(path),"%s/%s",home,LEGACY_COLOUR_INI);
    FILE *f=fopen(path,"r");if(!f)return;
    static char text[32768],out[32800];
    size_t n=fread(text,1,sizeof(text)-1,f);bool whole=feof(f)&&!ferror(f);fclose(f);
    if(!whole)return; /* larger than any display.ini, or unreadable: leave it alone */
    text[n]=0;
    const char *want=oc.board==LAB_BOARD_REVERSED?"yes":"no";size_t wl=strlen(want);
    for(char *line=text;*line;){
        char *end=strchr(line,'\n'),*stop=end?end:line+strlen(line),*s=line;
        while(s<stop&&(*s==' '||*s=='\t'))s++;
        if(stop-s>16&&!strncmp(s,"reverse_dac_bits",16)){
            char *v=s+16;while(v<stop&&(*v==' '||*v=='\t'))v++;
            if(v<stop&&(*v=='='||*v==':')){
                v++;while(v<stop&&(*v==' '||*v=='\t'))v++;
                char *ve=v;while(ve<stop&&*ve!=' '&&*ve!='\t'&&*ve!='#'&&*ve!=';'&&*ve!='\r')ve++;
                if((size_t)(ve-v)==wl&&!strncmp(v,want,wl))return; /* already right */
                size_t head=(size_t)(v-text),tail=n-(size_t)(ve-text);
                memcpy(out,text,head);memcpy(out+head,want,wl);memcpy(out+head+wl,ve,tail);out[head+wl+tail]=0;
                if(write_atomic(path,out))printf("Output: %s now says reverse_dac_bits = %s (make color there follows the %s board)\n",path,want,lab_board_name(oc.board));
                else printf("Output: could not update %s\n",path);
                fflush(stdout);return;
            }
        }
        if(!end)break;line=end+1;
    }
}
static void save_board(void){
    char text[600];
    snprintf(text,sizeof(text),
        "# The adapter board this Pi's CRT is plugged into. make swap_vga switches it, on both\n"
        "# Pis at once while the cable link is up; make vga_board shows it.\n"
        "#   corrected: each channel's bit 0 (lowest GPIO) drives the smallest resistor weight\n"
        "#   reversed:  the original board, the six resistor weights in the opposite order\n"
        "# Without this file the board comes from platform/display.ini (reverse_dac_bits).\n"
        "board = %s\n",lab_board_name(oc.board));
    if(!write_atomic(VGA_CONF,text))printf("Output: could not write %s: %s\n",VGA_CONF,strerror(errno));
    sync_legacy_colour_tests();
    oc.board_saved=true;
}
static void set_board(int board,const char *from){
    if(board!=LAB_BOARD_CORRECTED&&board!=LAB_BOARD_REVERSED)return;
    bool changed=board!=oc.board;oc.board=board;snprintf(oc.board_from,sizeof(oc.board_from),"%s",from);
    apply();
    printf("Output: VGA board %s (%s)%s\n",lab_board_name(board),from,changed?"":" - unchanged");fflush(stdout);
}
static void send_setting(const char *text){
    if(oc.master)link_master_setting(text);else link_secondary_setting(text);
}
static void send_board_is(void){char line[64];snprintf(line,sizeof(line),"board_is %s",lab_board_name(oc.board));send_setting(line);}
/* ---- the talk's forced swap (lab_output_force_swap) ---- */
static void send_force(void){
    send_setting(oc.forced<0?"vga_force end":oc.forced==oc.fitted?"vga_force fitted":"vga_force swapped");
    oc.end_due=false;
}
/* The board as fitted again, and vga.conf as it was at start, after a swap (SWAP BOARDS, make swap_vga)
 * changed them. True when it did. */
static bool restore_fitted(void){
    if(oc.board==oc.fitted&&!oc.board_saved)return false;
    oc.board=oc.fitted;snprintf(oc.board_from,sizeof(oc.board_from),"as fitted at start");
    if(oc.fitted_file)save_board();else{unlink(VGA_CONF);sync_legacy_colour_tests();}
    oc.board_saved=false;
    printf("Output: VGA board %s again, as fitted at start; %s %s\n",lab_board_name(oc.board),VGA_CONF,oc.fitted_file?"says so again":"removed, as at start");
    fflush(stdout);write_status();
    return true;
}
/* swapped: the other board than the one fitted; 0: the one fitted; -1: the force ends. */
static void set_force(int swapped,const char *from){
    int was=oc.forced;
    oc.forced=swapped<0?-1:swapped?other_board(oc.fitted):oc.fitted;
    bool restored=swapped<0&&restore_fitted();
    if(oc.forced!=was||restored)apply();
    if(oc.forced!=was){
        if(oc.forced>=0)printf("Output: the boards shown %s: this CRT drives the %s board's encoding, in memory only (%s)\n",
            swapped?"SWAPPED":"as fitted",lab_board_name(oc.forced),from);
        else printf("Output: the forced swap is over: this CRT drives the %s board (%s)\n",lab_board_name(oc.board),from);
        fflush(stdout);
    }
    if(restored&&oc.linked)send_board_is();
}
static void send_peer_curves(void){
    static char line[LINK_SETTING_MAX_BYTES];
    int n=snprintf(line,sizeof(line),"curves %d ",oc.bypass[LAB_OUTPUT_PEER]?1:0);
    lab_curves_format(&oc.curves[LAB_OUTPUT_PEER],line+n,sizeof(line)-(size_t)n,true);
    send_setting(line);oc.peer_sent_at=oc.now;oc.peer_dirty=false;
}
static void save_curves(int target){
    static char text[12000];
    int n=snprintf(text,sizeof(text),"# Output curves for %s (written by the CURVES window on the Pi 5).\n"
        "# Each line: name, then points x:y:in:out (0..1; modes smooth linear ease quad bezier step wave bounce),\n"
        "# bezier points also in_dx:in_dy:out_dx:out_dy. Delete this file for straight curves.\n",
        target==LAB_OUTPUT_THIS?"this CRT":"the other CRT (the Pi 3B+ keeps its own copy too)");
    lab_curves_format(&oc.curves[target],text+n,sizeof(text)-(size_t)n,false);
    if(lab_curves_is_identity(&oc.curves[target])){unlink(curves_file[target]);return;}
    if(!write_atomic(curves_file[target],text))printf("Output: could not write %s\n",curves_file[target]);
}
/* ---- color tests (lab_output_set_test) ---- */
static void send_test(void){
    char line[160];
    if(!oc.testing)snprintf(line,sizeof(line),"test off");
    else{int n=snprintf(line,sizeof(line),"test %.3f ",fmax(0,oc.now-oc.test_started));lab_test_format(&oc.test,line+n,sizeof(line)-(size_t)n);}
    send_setting(line);
}
/* ago: how long the test has already run elsewhere (the master's clock). */
static void set_test(const LabTest *test,double ago,const char *from){
    bool on=test&&test->kind>LAB_TEST_NONE&&test->kind<LAB_TEST_KINDS,was=oc.testing;
    if(!on&&!was)return;
    if(on){oc.test=*test;oc.test_started=oc.now-ago;}
    oc.testing=on;
    if(on!=was)apply(); /* the curves go while it runs and come back after */
    if(on){
        char what[96];lab_test_describe(&oc.test,ago,what,sizeof(what));
        printf("Output: color test %s on %s (%s)\n",what,!oc.master?"this CRT":oc.linked?"both CRTs":"this CRT only (the other is not linked)",from);
    }else printf("Output: color test ended (%s)\n",from);
    fflush(stdout);
}
void lab_output_set_test(const LabTest *test){
    if(!oc.ready)return;
    bool on=test&&test->kind>LAB_TEST_NONE&&test->kind<LAB_TEST_KINDS;
    if(!on&&!oc.testing)return;
    set_test(on?test:NULL,0,oc.master?"the TESTS tab":"set on this display");
    if(oc.master&&oc.linked)send_test();
}
const LabTest *lab_output_test(double *elapsed){
    if(!oc.ready||!oc.testing){if(elapsed)*elapsed=0;return NULL;}
    if(elapsed)*elapsed=fmax(0,oc.now-oc.test_started);
    return &oc.test;
}
void lab_output_request_test_end(void){
    if(!oc.ready||!oc.testing)return;
    if(oc.master){lab_output_set_test(NULL);return;}
    if(oc.linked)send_setting("test_end");  /* the master ends it on both CRTs */
    set_test(NULL,0,"Esc on this display"); /* and this one stops at once */
}
static void handle(const char *line){
    char word[32]={0},a[32]={0},b[48]={0};
    if(sscanf(line,"%31s %31s %47s",word,a,b)<1)return;
    if(!strcmp(word,"vga_board")){
        int board=lab_board_parse(a);if(board<0)return;
        set_board(board,"set from the other Pi (a swap there)");save_board();
        char reply[128];snprintf(reply,sizeof(reply),"vga_board_ack %s %s",lab_board_name(oc.board),b[0]?b:"-");send_setting(reply);
        oc.peer_board=board==LAB_BOARD_CORRECTED?LAB_BOARD_REVERSED:LAB_BOARD_CORRECTED;
        snprintf(oc.request_state,sizeof(oc.request_state),"from_peer");oc.request_at=oc.now;write_status();
    }else if(!strcmp(word,"vga_board_ack")){
        int board=lab_board_parse(a);if(board>=0)oc.peer_board=board;
        if(oc.request_id[0]&&!strcmp(b,oc.request_id)){snprintf(oc.request_state,sizeof(oc.request_state),"%s",board==oc.request_peer_board?"confirmed":"mismatch");}
        printf("Output: the other Pi now drives the %s board\n",board>=0?lab_board_name(board):"?");fflush(stdout);
        write_status();
    }else if(!strcmp(word,"board_is")){
        int board=lab_board_parse(a);if(board>=0&&board!=oc.peer_board){oc.peer_board=board;write_status();}
    }else if(!strcmp(word,"test")&&!oc.master){
        const char *rest=line+4;while(*rest==' ')rest++;
        if(!strncmp(rest,"off",3)&&(!rest[3]||rest[3]==' '||rest[3]=='\r'||rest[3]=='\n')){set_test(NULL,0,"ended on the Pi 5");return;}
        char *after=NULL;double ago=strtod(rest,&after);LabTest test;
        if(after==rest||!isfinite(ago)||ago<0||ago>1e7||!lab_test_parse(after,&test)||test.kind==LAB_TEST_NONE){
            printf("Output: ignored a color test the other Pi sent: %s\n",rest);fflush(stdout);return;
        }
        set_test(&test,ago,"from the Pi 5");
    }else if(!strcmp(word,"vga_force")&&!oc.master){
        int swapped=!strcmp(a,"swapped")?1:!strcmp(a,"fitted")?0:!strcmp(a,"end")?-1:-2;
        if(swapped>-2)set_force(swapped,"from the Pi 5");
    }else if(!strcmp(word,"test_end")&&oc.master){
        if(oc.testing){set_test(NULL,0,"Esc on the other Pi");if(oc.linked)send_test();}
    }else if(!strcmp(word,"curves")&&!oc.master){
        const char *rest=line+6;while(*rest==' ')rest++;
        bool bypass=*rest=='1';while(*rest&&*rest!=' ')rest++;
        LabCurves parsed;if(!lab_curves_parse(rest,&parsed))lab_curves_identity(&parsed);
        bool changed=!lab_curves_equal(&parsed,&oc.curves[LAB_OUTPUT_THIS])||bypass!=oc.bypass[LAB_OUTPUT_THIS];
        oc.curves[LAB_OUTPUT_THIS]=parsed;oc.bypass[LAB_OUTPUT_THIS]=bypass;
        if(changed){apply();oc.save_due[LAB_OUTPUT_THIS]=true;oc.changed_at[LAB_OUTPUT_THIS]=oc.now;}
    }
}
/* This display takes `board` (and keeps it); while linked the other one is told to take `peer`. */
static void swap_to(int board,int peer,const char *id,const char *from){
    snprintf(oc.request_id,sizeof(oc.request_id),"%s",id);oc.request_peer_board=peer;oc.request_at=oc.now;
    if(board<0){snprintf(oc.request_state,sizeof(oc.request_state),"invalid");write_status();return;}
    set_board(board,from);save_board();
    if(peer>=0&&oc.linked){
        char line[128];snprintf(line,sizeof(line),"vga_board %s %s",lab_board_name(peer),id);send_setting(line);
        snprintf(oc.request_state,sizeof(oc.request_state),"sent");
    }else snprintf(oc.request_state,sizeof(oc.request_state),peer<0?"applied":"unlinked");
    write_status();
}
static void poll_request(void){
    char *text=read_small(REQUEST_FILE);if(!text)return;
    unlink(REQUEST_FILE);
    char id[40],board[32],peer[32];
    value_of(text,"id",id,sizeof(id));value_of(text,"board",board,sizeof(board));value_of(text,"peer",peer,sizeof(peer));free(text);
    swap_to(lab_board_parse(board),lab_board_parse(peer),id,"make swap_vga on this Pi");
}
void lab_output_swap_boards(void){
    if(!oc.ready)return;
    static unsigned serial;char id[40];snprintf(id,sizeof(id),"window%u-%d",++serial,(int)getpid());
    int old=oc.board;
    swap_to(old==LAB_BOARD_REVERSED?LAB_BOARD_CORRECTED:LAB_BOARD_REVERSED,old,id,"SWAP BOARDS in the CURVES window");
}
int lab_output_peer_board(void){return oc.peer_board;}
const char *lab_output_swap_state(double *age){
    if(age)*age=oc.request_state[0]?oc.now-oc.request_at:1e9;
    return oc.request_state[0]?oc.request_state:"none";
}
static void watch_link(void){
    LinkInfo info;
    if(oc.master)link_master_info(&info);else link_secondary_info(&info);
    bool up=info.phase==LINK_UP;
    if(up!=oc.linked){
        oc.linked=up;snprintf(oc.peer_name,sizeof(oc.peer_name),"%s",up?info.peer_host:"");
        if(up){send_board_is();if(oc.master){oc.peer_dirty=true;if(oc.testing)send_test();if(oc.forced>=0||oc.end_due)send_force();}}
        else if(!oc.master&&oc.testing)set_test(NULL,0,"the link to the Pi 5 went down");
        if(!up&&!oc.master&&oc.forced>=0)set_force(-1,"the link to the Pi 5 went down");
        write_status();
    }
}

void lab_output_init(int role){
    memset(&oc,0,sizeof(oc));oc.peer_board=-1;oc.forced=-1;oc.master=role==LINK_ROLE_PRIMARY;
    const char *dir=getenv("LAB_DISPLAY_CONFIG_DIR");
    if(dir&&*dir){
        mkdir(dir,0755);
        snprintf(vga_conf,sizeof(vga_conf),"%s/vga.conf",dir);
        snprintf(curves_file[0],sizeof(curves_file[0]),"%s/curves.conf",dir);snprintf(curves_file[1],sizeof(curves_file[1]),"%s/curves_peer.conf",dir);
    }
    /* The launcher's encoding (platform/display.ini) unless config/vga.conf says otherwise. */
    const char *lut=getenv("CRT_KMS_LUT"),*reverse=getenv("CRT_REVERSE_DAC_BITS");
    oc.board=(lut&&!strcmp(lut,"reverse6"))||(reverse&&atoi(reverse))?LAB_BOARD_REVERSED:LAB_BOARD_CORRECTED;
    snprintf(oc.board_from,sizeof(oc.board_from),"platform/display.ini");
    char *text=read_small(VGA_CONF),value[32];
    if(text){int b=value_of(text,"board",value,sizeof(value))?lab_board_parse(value):-1;
        if(b>=0){oc.board=b;oc.fitted_file=true;snprintf(oc.board_from,sizeof(oc.board_from),"%s",VGA_CONF);}
        else printf("Output: %s has no valid board line; using %s\n",VGA_CONF,oc.board_from);
        free(text);}
    oc.fitted=oc.board;
    for(int t=0;t<2;t++){
        lab_curves_identity(&oc.curves[t]);
        if(t==LAB_OUTPUT_PEER&&!oc.master)continue;
        char *c=read_small(curves_file[t]);
        if(c){if(!lab_curves_parse(c,&oc.curves[t]))lab_curves_identity(&oc.curves[t]);free(c);}
    }
    oc.ready=true;apply();
    char from[620];snprintf(from,sizeof(from),"from %s",curves_file[LAB_OUTPUT_THIS]);
    printf("Output: VGA board %s (%s); curves %s%s\n",lab_board_name(oc.board),oc.board_from,
        lab_curves_is_identity(&oc.curves[LAB_OUTPUT_THIS])?"straight":from,
        lab_display_output_managed()?"":" (not applied: no direct-to-display encoding here)");
    fflush(stdout);
    unlink(REQUEST_FILE); /* a request from before this start is stale */
    write_status();
}
void lab_output_frame(double now){
    if(!oc.ready)return;
    oc.now=now;
    if(now-oc.polled_at>=.2){oc.polled_at=now;poll_request();watch_link();}
    static char line[LINK_SETTING_MAX_BYTES];
    for(int i=0;i<8;i++){bool have=oc.master?link_master_take_setting(line,sizeof(line)):link_secondary_take_setting(line,sizeof(line));if(!have)break;handle(line);}
    if(oc.master&&oc.peer_dirty&&oc.linked&&now-oc.peer_sent_at>=.066)send_peer_curves();
    for(int t=0;t<2;t++)if(oc.save_due[t]&&now-oc.changed_at[t]>=1.0){oc.save_due[t]=false;save_curves(t);}
}
void lab_output_flush(void){
    if(!oc.ready)return;
    for(int t=0;t<2;t++)if(oc.save_due[t]){oc.save_due[t]=false;save_curves(t);}
    if(oc.master&&oc.peer_dirty&&oc.linked)send_peer_curves();
}
int lab_output_board(void){return oc.board;}
const LabCurves *lab_output_curves(int target){return &oc.curves[target==LAB_OUTPUT_PEER?1:0];}
void lab_output_set_curves(int target,const LabCurves *curves){
    int t=target==LAB_OUTPUT_PEER?1:0;
    if(t==LAB_OUTPUT_PEER&&!oc.master)return;
    LabCurves next=*curves;for(int i=0;i<LAB_CURVE_COUNT;i++)lab_curve_sanitize(&next.c[i]);
    if(lab_curves_equal(&next,&oc.curves[t]))return;
    oc.curves[t]=next;oc.save_due[t]=true;oc.changed_at[t]=oc.now;
    if(t==LAB_OUTPUT_THIS)apply();else oc.peer_dirty=true;
}
void lab_output_set_bypass(int target,bool bypass){
    int t=target==LAB_OUTPUT_PEER?1:0;
    if(oc.bypass[t]==bypass)return;
    oc.bypass[t]=bypass;
    if(t==LAB_OUTPUT_THIS)apply();else oc.peer_dirty=true;
}
bool lab_output_bypass(int target){return oc.bypass[target==LAB_OUTPUT_PEER?1:0];}
bool lab_output_peer_linked(void){return oc.linked;}
const char *lab_output_peer_name(void){return oc.peer_name;}
void lab_output_force_swap(bool swapped){
    if(!oc.ready)return;
    int was=oc.forced;set_force(swapped?1:0,"the talk's video slide");
    if(oc.master&&oc.linked&&oc.forced!=was)send_force();
}
void lab_output_force_end(void){
    if(!oc.ready)return;
    bool due=oc.forced>=0||oc.board!=oc.fitted||oc.board_saved;
    set_force(-1,"the talk's video slide");
    if(oc.master&&due){if(oc.linked)send_force();else oc.end_due=true;}
}
int lab_output_shown_board(void){return shown_board();}
int lab_output_fitted_board(void){return oc.fitted;}

/* The control board's screen on the secondary display (VIEW_SENSOR, the system
 * phase's SYS_SENSOR stage). Only what the real board sent, as the primary read
 * it from the KitProg3's USB-UART (presentation.h LabBoardIO, visual_lab/board_io/
 * PROTOCOL.txt) and as this display has kept it since it started
 * (sensor_history.c). Nothing is modeled and nothing is an example: with no board
 * there is nothing to draw, and the screen says why.
 *
 *   BOARD / NOW        the four digits lit exactly as the board reports them
 *                      (segments of DS800..DS803), its three LEDs beside their
 *                      buttons, the held buttons, the encoder's A/B levels
 *   UART LINK          live / silent / no port, firmware and port, the five I2C
 *                      expanders the board found, the counters
 *   TIME HISTORY       the last 20 s as a logic analyser: encoder A/B, the three
 *                      buttons, the three LEDs, the number shown, every I2C write
 *                      by address, every UART line both ways; gaps and restarts
 *   UART LINES / LOG   the newest lines exactly as received, with the board's own
 *                      time between them; runs of heartbeats folded into one row
 *   I2C                the newest write decoded byte by byte (address byte as sent,
 *                      ACK, register, data, duration, what it means) and drawn bit
 *                      by bit on SCL and SDA from those bytes
 * One fast_lines block (secondary.fast_lines): shapes and text go to the GPU in a
 * few draw calls; nothing is allocated per frame.
 *
 * In the talk (input_live's take-over) the visitor reads this screen from a few metres,
 * so with secondary.sensor_talk_type on (the talk's default; 0: today's sizes, as the
 * old show always draws) no text is under 18 px (DECISIONS 5.8): the signal lanes are
 * 18 px apart instead of 14, the strip grows 50 px, the log keeps 9 rows, the I2C panel
 * its newest older write, the strip's address labels and the footer's statistics are
 * left out, and a sentence that would not fit has a shorter form. */
#include "secondary_sensor.h"
#include "fast_lines.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static Font body,mono;
static float mono_adv=.6f; /* a mono glyph's advance per pixel of size */
static SensorHistory history;
/* The talk's type (secondary_sensor_set_talk): no text under TALK_MIN_PX, and the layout that makes room. */
#define TALK_MIN_PX 18.f
static bool talk_type;
typedef struct { float lane_h,strip_h,low_y,low_h; bool footer; } Layout;
static const Layout show_layout={14,212,470,258,true},talk_layout={18,262,520,240,false};
static Layout L={14,212,470,258,true};
static float lane_k=1;      /* a lane's offsets scale with its height (14 px today) */
#define O(v) ((v)*lane_k)
void secondary_sensor_set_talk(bool on){talk_type=on;L=on?talk_layout:show_layout;lane_k=L.lane_h/14.f;}

/* The house palette (secondary_system.c), and the board's parts as they look. */
static const Color mint={112,246,170,255},ink={223,241,228,255},muted={125,162,139,255},faint={74,104,87,255};
static const Color edge={31,67,47,255},grid={20,44,31,255},amber={255,190,91,255},cyan={107,219,241,255};
static const Color rose={241,122,133,255},gold={255,209,115,255},panel_fill={3,11,7,255};
static const Color seg_on={255,72,50,255},seg_off={36,13,11,255},unknown_part={20,29,24,255};
static const Color led_on={255,98,66,255},led_off={50,26,22,255};

SensorHistory *secondary_sensor_history(void){return &history;}
void secondary_sensor_ingest(const LabBoardIO *board,uint64_t session,double now){sensor_history_ingest(&history,board,session,now);}
void secondary_sensor_init(Font body_font,Font mono_font){
    body=body_font;mono=mono_font;
    int i=GetGlyphIndex(mono,'0');float adv=0;
    if(mono.glyphs&&i>=0&&i<mono.glyphCount)adv=mono.glyphs[i].advanceX?(float)mono.glyphs[i].advanceX:mono.recs[i].width;
    mono_adv=mono.baseSize>0&&adv>0?adv/(float)mono.baseSize:.6f;
}

/* ---- drawing helpers (fast_lines.h: same pixels as the raylib calls) ---- */
#define SP .2f
static float type_px(float size){return talk_type&&size<TALK_MIN_PX?TALK_MIN_PX:size;}
static float text_w(size_t chars,float size){return chars?(float)chars*(mono_adv*type_px(size)+SP):0;}
static void mono_at(const char *s,float x,float y,float size,Color c){fast_text(mono,s,(Vector2){x,y},type_px(size),SP,c);}
static void body_at(const char *s,float x,float y,float size,Color c){fast_text(body,s,(Vector2){x,y},type_px(size),SP,c);}
static void mono_right(const char *s,float right,float y,float size,Color c){mono_at(s,right-text_w(strlen(s),size),y,size,c);}
/* Too wide for maxw: smaller; in the talk never under 18 px, so the end is cut instead (".."). */
static void mono_fit(const char *s,float x,float y,float maxw,float size,Color c){
    float w=text_w(strlen(s),size);
    if(w<=maxw||w<=0){mono_at(s,x,y,size,c);return;}
    if(!talk_type){mono_at(s,x,y,size*maxw/w,c);return;}
    char cut[160];float fits=maxw/(mono_adv*TALK_MIN_PX+SP);   /* characters at 18 px */
    if(!(fits>=3))return;
    size_t keep=fits<sizeof(cut)-1?(size_t)fits:sizeof(cut)-1;
    snprintf(cut,sizeof(cut),"%.*s..",(int)(keep-2),s);mono_at(cut,x,y,TALK_MIN_PX,c);
}
static void mono_center(const char *s,float cx,float y,float size,Color c){mono_at(s,cx-text_w(strlen(s),size)/2,y,size,c);}
static void rect(float x,float y,float w,float h,Color c){if(w>0&&h>0)fast_rect((Rectangle){x,y,w,h},c);}
static void vline(float x,float y0,float y1,Color c){rect(x-.75f,y0-.75f,1.5f,y1-y0+1.5f,c);}
static void hline(float x0,float x1,float y,Color c){rect(x0,y-.75f,x1-x0,1.5f,c);}
/* The panels' fill is the background clear (secondary_sensor_draw): a panel is its edge and title. */
static void panel(Rectangle r,const char *title,Color c){
    fast_rect_lines(r,1,edge);
    if(title)mono_at(title,r.x+14,r.y+10,19,c);
}
/* Black wherever no panel is: the header, the footer, the margins and the gutters. With the
 * canvas cleared to the panels' colour this is the same picture as filling each panel over
 * black, with ~450k fewer pixels drawn a frame (the Pi 3B+'s GPU pays per pixel). */
static void background(void){
    const float strip_end=248+L.strip_h,low_end=L.low_y+L.low_h;
    const Rectangle black[]={
        {0,0,1024,98},{0,98,20,140},{520,98,12,140},{1004,98,20,140},{0,238,1024,10},
        {0,248,20,L.strip_h},{1004,248,20,L.strip_h},{0,strip_end,1024,L.low_y-strip_end},
        {0,L.low_y,20,L.low_h},{580,L.low_y,12,L.low_h},{1004,L.low_y,20,L.low_h},{0,low_end,1024,768-low_end}};
    for(size_t i=0;i<sizeof(black)/sizeof(black[0]);i++)fast_rect(black[i],BLACK);
}
/* Printable ASCII only: a byte that is not is shown as '?'. */
static void sanitize(const char *in,char *out,size_t size){
    size_t i=0;for(;in[i]&&i+1<size;i++){unsigned char ch=(unsigned char)in[i];out[i]=ch>=32&&ch<127?(char)ch:'?';}out[i]=0;
}
static void duration_text(double s,char *out,size_t n){
    if(s<60)snprintf(out,n,"%.0f s",s);else if(s<3600)snprintf(out,n,"%.0f min",s/60);else snprintf(out,n,"%.1f h",s/3600);
}
static Color kind_colour(int kind){
    switch(kind){
    case LAB_BEV_HELLO:return mint;
    case LAB_BEV_HEARTBEAT:return faint;
    case LAB_BEV_ENC:return cyan;
    case LAB_BEV_DETENT:return mint;
    case LAB_BEV_BUTTON:return amber;
    case LAB_BEV_I2C:return ink;
    case LAB_BEV_LEDS:return led_on;
    case LAB_BEV_DIGITS:return seg_on;
    case LAB_BEV_ERROR:return rose;
    case LAB_BEV_SENT:return gold;
    default:return muted;
    }
}
/* The BOARDIO section was in the STATE (a port exists or events are held). */
static bool board_present(const LabBoardIO *b){return b->status!=LAB_BOARD_ABSENT||b->count>0;}

/* ---- what an I2C write means on this board ---- */
static const char *part_name(int address){
    switch(address){case 0x20:return "U700";case 0x24:return "U800";case 0x25:return "U801";case 0x26:return "U802";case 0x27:return "U803";default:return "?";}
}
static const char *register_name(int reg){return reg==0?"INPUT":reg==1?"OUTPUT":reg==2?"POLARITY":reg==3?"CONFIG":"REG";}
/* Lit segments (bit 0 a .. bit 6 g) as the character a seven-segment display shows; 0 if none. */
static char segment_char(uint8_t lit){
    static const struct { uint8_t m; char c; } shapes[]={
        {0x3F,'0'},{0x06,'1'},{0x5B,'2'},{0x4F,'3'},{0x66,'4'},{0x6D,'5'},{0x7D,'6'},{0x07,'7'},{0x27,'7'},{0x7F,'8'},
        {0x6F,'9'},{0x67,'9'},{0x40,'-'},{0x77,'A'},{0x7C,'b'},{0x39,'C'},{0x58,'c'},{0x5E,'d'},{0x79,'E'},{0x71,'F'},
        {0x76,'H'},{0x38,'L'},{0x54,'n'},{0x5C,'o'},{0x73,'P'},{0x50,'r'},{0x78,'t'},{0x3E,'U'},{0x6E,'y'}};
    lit&=0x7F;
    for(size_t i=0;i<sizeof(shapes)/sizeof(shapes[0]);i++)if(shapes[i].m==lit)return shapes[i].c;
    return 0;
}
static void segment_words(uint8_t lit,char *out,size_t n){
    size_t at=0;out[0]=0;
    for(int i=0;i<8&&at+3<n;i++)if((lit>>i)&1){out[at++]=i==7?'.':(char)('a'+i);out[at++]=' ';}
    if(at)out[at-1]=0;
}
/* One line (and a second, longer one) in words. */
static void i2c_meaning(const LabBoardEvent *e,char *head,size_t nh,char *what,size_t nw){
    int address=e->a,count=e->b,reg=count>0?e->data[0]:-1,value=count>1?e->data[1]:-1;
    if(count>=2)snprintf(head,nh,"%s (0x%02X) %s <- %02X%s",part_name(address),address,register_name(reg),value,count>2?" ...":"");
    else if(count==1)snprintf(head,nh,"%s (0x%02X) register pointer <- %02X",part_name(address),address,reg);
    else snprintf(head,nh,"%s (0x%02X) address only",part_name(address),address);
    what[0]=0;
    bool digit=address>=0x24&&address<=0x27,leds=address==0x20;
    if(!digit&&!leds){snprintf(what,nw,"not one of the board's expanders (20, 24-27)");return;}
    if(count<2)return;
    if(count>2){snprintf(what,nw,"%d data bytes",count-1);return;}
    if(reg==1&&leds)snprintf(what,nw,"D401 %s  D900 %s  D510 %s",value&0x80?"on":"off",value&0x40?"on":"off",value&0x20?"on":"off");
    else if(reg==1){
        uint8_t lit=(uint8_t)~value; /* common anode: a segment lights when its output is low */
        char c=segment_char(lit),letters[24];int ds=800+(address-0x24);
        if(!(lit&0x7F))snprintf(what,nw,"DS%d dark%s",ds,lit&0x80?" but its point":"");
        else if(c)snprintf(what,nw,"DS%d shows %c%s",ds,c,lit&0x80?" with its point":"");
        else{segment_words(lit,letters,sizeof(letters));snprintf(what,nw,"DS%d segments %s",ds,letters);}
    }else if(reg==3){
        uint8_t outputs=(uint8_t)~value;
        if(outputs==0xFF)snprintf(what,nw,"all eight pins outputs");
        else if(!outputs)snprintf(what,nw,"all eight pins inputs");
        else{char pins[40];size_t at=0;pins[0]=0;for(int i=0;i<8;i++)if((outputs>>i)&1)at+=(size_t)snprintf(pins+at,sizeof(pins)-at,"P%d ",i);
             if(at)pins[at-1]=0;
             snprintf(what,nw,"outputs %s%s",pins,leds&&outputs==0xE0?" (the LEDs)":"");}
    }else if(reg==2)snprintf(what,nw,"input polarity %02X",value);
    else if(reg==0)snprintf(what,nw,"input register (read only)");
}
static void i2c_short(const LabBoardEvent *e,char *out,size_t n){
    char head[64],what[64];i2c_meaning(e,head,sizeof(head),what,sizeof(what));
    if(e->b>=2)snprintf(out,n,"%02X %s<-%02X %s",e->a,register_name(e->data[0]),e->data[1],what);
    else snprintf(out,n,"%02X %s",e->a,head);
}

/* ---- header, footer ---- */
static void header(const LabSnapshot *s,const char *status,Color accent){
    double progress=s->phase_time/LAB_SYSTEM_SECONDS;progress=progress<0?0:progress>1?1:progress;
    mono_at("SENSOR CONTROL / LIVE BOARD",20,15,25,mint);
    body_at("PSoC 6 U300 > KitProg3 USB-UART > Pi 5 > this display",20,51,21,ink);
    mono_fit(status,600,54,402,18,accent);
    rect(20,85,984,3,edge);rect(20,85,(float)(984*progress),3,mint);
}
static void footer(void){
    if(!L.footer)return;   /* the talk: the counters are the engineer's, the panels say the rest */
    rect(20,734,984,1,edge);
    char up[24],left[200];duration_text(history.started?history.now-history.first_now:0,up,sizeof(up));
    snprintf(left,sizeof(left),"Since this display started (%s): %llu events, %u presses, %u detents, %u gaps (%llu missed), %u restarts",
        up,(unsigned long long)history.events,history.presses[0]+history.presses[1]+history.presses[2],
        history.detents_up+history.detents_down,history.gaps,(unsigned long long)history.missed,history.restarts);
    mono_fit(left,20,741,780,15,muted);
    mono_right("REAL DATA ONLY",1004,741,16,mint);
}

/* ---- BOARD / NOW ---- */
static void seven_segment(float x,float y,float w,float h,float t,uint8_t lit,bool known){
    float vy=(h-3*t-4)/2,hx=w-2*t-2;
    const Rectangle s[8]={
        {x+t+1,y,hx,t},{x+w-t,y+t+1,t,vy},{x+w-t,y+2*t+vy+3,t,vy},{x+t+1,y+h-t,hx,t},
        {x,y+2*t+vy+3,t,vy},{x,y+t+1,t,vy},{x+t+1,y+t+vy+2,hx,t},{x+w+t*.6f,y+h-t,t,t}};
    for(int i=0;i<8;i++){ /* the glow of lit segments first, so dark neighbours stay dark */
        if(known&&((lit>>i)&1))fast_rect((Rectangle){s[i].x-2,s[i].y-2,s[i].width+4,s[i].height+4},Fade(seg_on,.15f));
    }
    for(int i=0;i<8;i++)fast_rect(s[i],!known?unknown_part:((lit>>i)&1)?seg_on:seg_off);
}
static void led(float cx,float cy,bool on,bool known){
    if(on)fast_circle((Vector2){cx,cy},11,Fade(led_on,.25f));
    fast_circle((Vector2){cx,cy},7,on?led_on:known?led_off:unknown_part);
}
static void draw_board(const LabBoardIO *b){
    Rectangle r={20,98,500,140};panel(r,"BOARD / NOW",mint);
    bool present=board_present(b),known=present&&b->lines>0;
    bool value_known=present&&b->value>=0;
    /* All four dark is not a number 0-9999: segments are known once one is lit. */
    bool segments_known=present&&(b->segments[0]|b->segments[1]|b->segments[2]|b->segments[3]);
    char line[64];
    /* not LIVE: what the board said last, not what it shows now */
    const char *when=present&&b->status!=LAB_BOARD_LIVE&&known?"last reported: ":"";
    if(value_known&&segments_known)snprintf(line,sizeof(line),"%snumber %d",when,b->value);
    else if(value_known)snprintf(line,sizeof(line),talk_type?"%s%d, no digits":"%snumber %d (digits not reported)",when,b->value);
    else snprintf(line,sizeof(line),"number --");
    /* the talk: 30 characters at 18 px from x 170, right of the panel's title ("last reported: 1248, no digits") */
    if(talk_type)mono_fit(line,170,r.y+12,336,16,value_known?(*when?amber:ink):muted);
    else mono_fit(line,206,r.y+12,300,16,value_known?(*when?amber:ink):muted);
    for(int i=0;i<4;i++){ /* left to right as on the board: DS800 at x 47 mm .. DS803 at 85.5 mm */
        float x=34+i*60.f;char name[8];
        seven_segment(x,135,42,76,8,b->segments[i],segments_known);
        snprintf(name,sizeof(name),"DS80%d",i);mono_center(name,x+21,216,13,segments_known?muted:faint);
    }
    static const char *const buttons[3]={"SW400","SW900","DIAL"},*const leds[3]={"D401","D900","D510"};
    static const int button_bit[3]={LAB_BOARD_BTN_S400,LAB_BOARD_BTN_S900,LAB_BOARD_BTN_DIAL};
    for(int k=0;k<3;k++){
        float y=134+k*24.f;
        bool held=known&&((b->buttons>>button_bit[k])&1),lit=known&&((b->leds>>k)&1);
        if(held)rect(284,y,18,18,amber);else fast_rect_lines((Rectangle){284,y,18,18},1.5f,known?muted:edge);
        mono_at(buttons[k],310,y+1,16,held?amber:known?ink:faint);
        led(390,y+9,lit,known);
        mono_at(leds[k],406,y+1,16,lit?led_on:known?ink:faint);
        if(held)mono_at("held",458,y+2,14,amber);
    }
    float y=134+3*24.f;
    mono_at("S500",284,y+1,16,known?ink:faint);
    for(int k=0;k<2;k++){ /* the encoder's two contacts, as levels */
        int level=k?b->enc_ab&1:(b->enc_ab>>1)&1;float x=340+k*62.f;
        char label[8];snprintf(label,sizeof(label),"%c",k?'B':'A');
        mono_at(label,x,y+1,16,known?cyan:faint);
        fast_rect_lines((Rectangle){x+14,y,26,18},1,known?edge:unknown_part);
        if(known)hline(x+17,x+37,level?y+4:y+14,cyan);
        if(known){snprintf(label,sizeof(label),"%d",level);mono_at(label,x+44,y+1,16,ink);}
    }
}

/* ---- UART LINK ---- */
static void draw_link(const LabBoardIO *b){
    Rectangle r={532,98,472,140};panel(r,"UART LINK",cyan);
    bool present=board_present(b);int status=present?b->status:LAB_BOARD_ABSENT;
    double age=sensor_history_line_age(&history);
    const char *word=status==LAB_BOARD_LIVE?"LIVE":status==LAB_BOARD_PORT?"SILENT":"NO PORT";
    Color c=status==LAB_BOARD_LIVE?mint:status==LAB_BOARD_PORT?rose:amber;
    mono_at(word,546,127,30,c);
    float x=546+text_w(strlen(word),30)+16;
    if(status==LAB_BOARD_LIVE){ /* lights for each line as it arrives */
        bool beat=age>=0&&age<.12;fast_circle((Vector2){x+4,146},6,beat?mint:Fade(mint,.22f));x+=20;
    }
    char line[112];
    if(status==LAB_BOARD_LIVE&&age>=0)snprintf(line,sizeof(line),"last line %.1f s ago",age);
    else if(status==LAB_BOARD_LIVE)snprintf(line,sizeof(line),"lines arriving");
    else if(status==LAB_BOARD_PORT&&age>=0)snprintf(line,sizeof(line),"no line for %.0f s",age);
    else if(status==LAB_BOARD_PORT)snprintf(line,sizeof(line),"no line from the board yet");
    else snprintf(line,sizeof(line),"on the Pi 5");
    mono_fit(line,x,137,r.x+r.width-14-x,16,status==LAB_BOARD_LIVE?ink:c);
    if(status==LAB_BOARD_LIVE)snprintf(line,sizeof(line),"%s on %s",b->firmware[0]?b->firmware:"firmware not named",b->port[0]?b->port:"the port");
    else if(status==LAB_BOARD_PORT&&talk_type)snprintf(line,sizeof(line),"Port open. Is the board powered?");
    else if(status==LAB_BOARD_PORT)snprintf(line,sizeof(line),"%s is open. Is the board powered?",b->port[0]?b->port:"The port");
    else snprintf(line,sizeof(line),talk_type?"No KitProg3 port. Is its USB plugged in?":"No KitProg3 serial port. Is its USB plugged in?");
    mono_fit(line,546,166,444,16,status==LAB_BOARD_LIVE?ink:c);
    mono_at("I2C",546,193,15,muted);
    bool reported=present&&(b->expanders||b->firmware[0]);
    static const int address[5]={0x20,0x24,0x25,0x26,0x27};
    for(int i=0;i<5;i++){
        float bx=582+i*42.f;bool found=reported&&((b->expanders>>(address[i]-0x20))&1);
        Color k=!reported?edge:found?mint:rose;
        if(found)rect(bx,190,36,20,Fade(mint,.14f));
        fast_rect_lines((Rectangle){bx,190,36,20},1,k);
        char a[4];snprintf(a,sizeof(a),"%02X",address[i]);mono_center(a,bx+18,192,14,reported?k:faint);
    }
    if(!reported)snprintf(line,sizeof(line),talk_type?"not reported":"expanders: not reported");
    else if(b->expanders==0xF1)snprintf(line,sizeof(line),"all five answered");
    else snprintf(line,sizeof(line),talk_type?"found %02X, not F1":"found %02X, expected F1",b->expanders);
    mono_fit(line,798,193,192,14,!reported?faint:b->expanders==0xF1?mint:rose);
    if(present){
        snprintf(line,sizeof(line),talk_type?"lines %u  bad %u  writes %u  errors %u":"lines %u  bad %u   I2C writes %u  errors %u",
                 b->lines,b->bad_lines,b->i2c_writes,b->i2c_errors);
        mono_fit(line,546,215,444,15,b->bad_lines||b->i2c_errors?amber:ink);
    }else mono_fit("no board section in the Pi 5's state",546,215,444,15,faint);
}

/* ---- TIME HISTORY: a logic analyser; the last 20 s, and the last burst on the board's clock ---- */
#define WINDOW 20.0
#define BURST_GAP .15        /* board lines closer than this belong to one burst */
#define BURST_LONGEST .6     /* the zoom shows at most the last 0.6 s of a long burst (a few detents) */
enum { L_ENC_A,L_ENC_B,L_DIAL,L_S400,L_S900,L_D401,L_D900,L_D510,L_NUMBER,L_I2C,L_UART,LANES };
enum { SY0=284 };   /* the first lane's top; a lane is L.lane_h tall (14 px; the talk's 18) */
static const float SX0=112,SX1=690,ZX0=718,ZX1=990;
static const Color hb_tick={96,132,112,255},zoom_fill={5,17,11,255},lane_rule={11,26,18,255};
/* A lane's signal: high at its top + 3, low at its top + 10, two pixels thick. */
static float lane_y(int lane){return SY0+lane*L.lane_h;}
static void level_line(float x0,float x1,int lane,int level,Color c){if(x1>x0)rect(x0,lane_y(lane)+(level?O(3.f):O(10.f)),x1-x0,2,c);}
static Color lane_colour(int lane){
    return lane<=L_ENC_B?cyan:lane<=L_S900?amber:lane<=L_D510?led_on:lane==L_NUMBER?ink:lane==L_I2C?mint:muted;
}
typedef struct { int level; float x,edge; } Track;
static void track_draw(const Track *k,float x,int lane){
    if(k->level<0||x<=k->x)return;
    Color c=lane_colour(lane);
    if(lane>=L_DIAL&&k->level)rect(k->x,lane_y(lane)+O(3),x-k->x,O(9),Fade(c,.16f)); /* held, lit */
    level_line(k->x,x,lane,k->level,c);
}
/* draw: inside the plot (before it, the levels are only being learned). */
static void track_set(Track *k,float x,int level,int lane,bool draw){
    if(level==k->level)return;
    track_draw(k,x,lane);
    if(draw&&k->level>=0&&level>=0&&x-k->edge>=2){rect(x,lane_y(lane)+O(3),2,O(9),lane_colour(lane));k->edge=x;}
    k->level=level;k->x=x;
}
typedef struct { int value; float x,edge; } Bus;
static void bus_draw(const Bus *k,float x){
    if(k->value<0)return;
    float a=k->x+3,b=x-3,top=lane_y(L_NUMBER)+O(3),bottom=lane_y(L_NUMBER)+O(11);
    if(b<=a)return;
    char v[16];snprintf(v,sizeof(v),"%d",k->value);float w=text_w(strlen(v),11);
    if(b-a>w+10){ /* the number, with the bus's two lines on either side of it */
        float l=(a+b-w)/2-3,rt=(a+b+w)/2+3;
        rect(a,top,l-a,1,ink);rect(a,bottom,l-a,1,ink);rect(rt,top,b-rt,1,ink);rect(rt,bottom,b-rt,1,ink);
        mono_at(v,(a+b-w)/2,lane_y(L_NUMBER)+(talk_type?0:1),11,ink);
    }else{rect(a,top,b-a,1,ink);rect(a,bottom,b-a,1,ink);}
}
static void bus_set(Bus *k,float x,int value,bool draw){
    if(value==k->value||value<0)return;
    bus_draw(k,x);
    if(draw&&k->value>=0&&x-k->edge>=2){
        float top=lane_y(L_NUMBER)+O(3),bottom=lane_y(L_NUMBER)+O(12);
        fast_line((Vector2){x-3,top},(Vector2){x+3,bottom},1.2f,ink);fast_line((Vector2){x-3,bottom},(Vector2){x+3,top},1.2f,ink);
        k->edge=x;
    }
    k->value=value;k->x=x;
}
/* One event's effect on the level lanes. */
static void apply(const LabBoardEvent *e,float x,bool draw,Track *tracks,Bus *bus){
    int ab=-1,buttons=-1,leds=-1;
    switch(e->kind){
    case LAB_BEV_ENC:ab=e->a;break;
    case LAB_BEV_HEARTBEAT:ab=e->c;buttons=e->b;leds=e->a;bus_set(bus,x,e->value,draw);break;
    case LAB_BEV_BUTTON:{
        int lane=e->a==LAB_BOARD_BTN_DIAL?L_DIAL:e->a==LAB_BOARD_BTN_S400?L_S400:e->a==LAB_BOARD_BTN_S900?L_S900:-1;
        if(lane>=0)track_set(&tracks[lane],x,e->b?1:0,lane,draw);
        break;}
    case LAB_BEV_LEDS:leds=e->a;break;
    case LAB_BEV_DETENT:case LAB_BEV_DIGITS:case LAB_BEV_HELLO:bus_set(bus,x,e->value,draw);break;
    default:break;
    }
    if(ab>=0){track_set(&tracks[L_ENC_A],x,(ab>>1)&1,L_ENC_A,draw);track_set(&tracks[L_ENC_B],x,ab&1,L_ENC_B,draw);}
    if(buttons>=0){
        track_set(&tracks[L_DIAL],x,buttons&1,L_DIAL,draw);
        track_set(&tracks[L_S400],x,(buttons>>1)&1,L_S400,draw);
        track_set(&tracks[L_S900],x,(buttons>>2)&1,L_S900,draw);
    }
    if(leds>=0){
        track_set(&tracks[L_D401],x,leds&1,L_D401,draw);
        track_set(&tracks[L_D900],x,(leds>>1)&1,L_D900,draw);
        track_set(&tracks[L_D510],x,(leds>>2)&1,L_D510,draw);
    }
}
/* A plot: this display's clock over the last 20 s, or the board's own clock around one
 * burst (board: times relative to ref_us; a command from the Pi has no board time). */
typedef struct { float x0,x1; bool board; double lo,hi; uint32_t ref_us; } Plot;
static float plot_x(const Plot *p,double v){return floorf(p->x0+(float)((v-p->lo)/(p->hi-p->lo))*(p->x1-p->x0));}
/* -1 before the plot, 0 inside (*px set), 1 after it, 2 not on this plot. */
static int plot_at(const Plot *p,const SensorEntry *x,float *px){
    double v;
    if(p->board){if(x->mark||x->e.kind==LAB_BEV_SENT)return 2;v=(int32_t)(x->e.board_us-p->ref_us)/1e6;}
    else{if(!sensor_t_known(x->t))return 2;v=x->t;}
    if(v<p->lo)return -1;
    if(v>p->hi)return 1;
    *px=plot_x(p,v);return 0;
}
static void plot_levels(const Plot *p,uint32_t from,uint32_t to,float x_end){
    Track tracks[L_NUMBER];for(int k=0;k<L_NUMBER;k++)tracks[k]=(Track){-1,p->x0,-1e9f};
    Bus bus={-1,p->x0,-1e9f};
    for(uint32_t i=from;i<to;i++){
        const SensorEntry *x=sensor_history_at(&history,i);float px=p->x0;
        int where=plot_at(p,x,&px);
        if(where==2)continue;
        if(where>0)break;
        if(where<0)px=p->x0;
        if(x->mark){
            if(x->mark==SENSOR_RESTART){ /* a new process: the board's state is learned anew */
                for(int k=0;k<L_NUMBER;k++){track_draw(&tracks[k],px,k);tracks[k].level=-1;tracks[k].x=px;}
                bus_draw(&bus,px);bus.value=-1;bus.x=px;
            }
            continue;
        }
        apply(&x->e,px,where==0,tracks,&bus);
    }
    for(int k=0;k<L_NUMBER;k++)track_draw(&tracks[k],x_end,k);
    bus_draw(&bus,x_end);
}
/* I2C writes (green; red: not every byte acknowledged) and UART lines (up: from the board,
 * down: from the Pi; heartbeats dim), at most one mark a pixel; on the board's clock each
 * write is as long as it was on the bus. Then the addresses where there is room, newest
 * first; a run of writes within a few pixels is one label ("24-27"). */
static void plot_ticks(const Plot *p,uint32_t from,uint32_t to){
    float i2c_x=-1e9f,rx_x=-1e9f,tx_x=-1e9f,yi=lane_y(L_I2C),yu=lane_y(L_UART);int rx_kind=-1;
    for(uint32_t i=from;i<to;i++){
        const SensorEntry *x=sensor_history_at(&history,i);float px;
        if(x->mark)continue;
        int where=plot_at(p,x,&px);
        if(where==1&&p->board)break;
        if(where)continue;
        const LabBoardEvent *e=&x->e;
        if(e->kind==LAB_BEV_I2C){
            Color c=e->c?mint:rose;
            if(p->board){
                float end=plot_x(p,(int32_t)(e->board_us-p->ref_us)/1e6+e->duration_us*1e-6);if(end>p->x1)end=p->x1;
                if(end-px<2)end=px+2;
                rect(px,yi+O(2),end-px,O(10),Fade(c,.3f));rect(px,yi+O(2),2,O(10),c);
            }else if(px-i2c_x>=2){rect(px,yi+O(2),2,O(10),c);i2c_x=px;}
        }
        if(e->kind==LAB_BEV_SENT){if(px-tx_x>=2){rect(px,yu+O(8),2,O(5),gold);tx_x=px;}}
        else if(px-rx_x>=2||(rx_kind==LAB_BEV_HEARTBEAT&&e->kind!=LAB_BEV_HEARTBEAT)){
            rect(px,yu+O(2),2,O(5),e->kind==LAB_BEV_HEARTBEAT?hb_tick:e->kind==LAB_BEV_ERROR?rose:ink);rx_x=px;rx_kind=e->kind;
        }
    }
    if(talk_type)return;   /* the talk: no address labels (at 18 px they would cover the UART lane) */
    float limit=p->x1+30;
    for(uint32_t i=to;i-->from;){
        const SensorEntry *x=sensor_history_at(&history,i);float px,py;
        if(x->mark||x->e.kind!=LAB_BEV_I2C||plot_at(p,x,&px))continue;
        int lo=x->e.a,hi=x->e.a;
        while(i>from){
            const SensorEntry *y=sensor_history_at(&history,i-1);int where=plot_at(p,y,&py);
            if(y->mark||where==-1||(where==0&&py<px-3))break;
            if(where==0&&y->e.kind==LAB_BEV_I2C){lo=y->e.a<lo?y->e.a:lo;hi=y->e.a>hi?y->e.a:hi;}
            i--;
        }
        char label[8];
        if(lo==hi)snprintf(label,sizeof(label),"%02X",lo);else snprintf(label,sizeof(label),"%02X-%02X",lo,hi);
        float w=text_w(strlen(label),11),at=px+4;
        if(p->board){float end=plot_x(p,(int32_t)(x->e.board_us-p->ref_us)/1e6+x->e.duration_us*1e-6);if(end+3>at)at=end+3;} /* after the write */
        if(at+w<=limit-4&&at+w<=p->x1+28){mono_at(label,at,yi+1,11,mint);limit=px-1;}
    }
}
/* Gaps, restarts and a late join, as dashed lines across every lane. */
static void plot_marks(const Plot *p,uint32_t from,uint32_t to){
    float bottom=lane_y(LANES);
    for(uint32_t i=from;i<to;i++){
        const SensorEntry *x=sensor_history_at(&history,i);float px;
        if(!x->mark||plot_at(p,x,&px))continue;
        Color c=x->mark==SENSOR_GAP?amber:x->mark==SENSOR_RESTART?rose:muted;
        for(float y=SY0;y<bottom;y+=8)rect(px,y,2,4,c);
        char label[40];
        if(x->mark==SENSOR_GAP)snprintf(label,sizeof(label),"%u missed",x->missed);
        else snprintf(label,sizeof(label),"%s",x->mark==SENSOR_RESTART?"primary restarted":"joined");
        float w=text_w(strlen(label),11),lx=px+5+w>p->x1?px-3-w:px+5;
        rect(lx-2,SY0+1,w+4,type_px(11)+1,(Color){2,8,5,230});mono_at(label,lx,SY0+1,11,c);
    }
}
static void overlay(const char *text,const char *second,float x0,float x1,float cy){
    float w=text_w(strlen(text),17),w2=second?text_w(strlen(second),14):0,wide=w>w2?w:w2,cx=(x0+x1)/2;
    rect(cx-wide/2-16,cy-8,wide+32,second?50:32,(Color){2,8,5,236});
    fast_rect_lines((Rectangle){cx-wide/2-16,cy-8,wide+32,second?50:32},1,edge);
    mono_at(text,cx-w/2,cy,17,ink);
    if(second)mono_at(second,cx-w2/2,cy+23,14,muted);
}
/* The newest burst: the newest input (dial, button), else the newest write or display
 * change, and every board line around it less than BURST_GAP apart on the board's clock. */
typedef struct { bool found; uint32_t first,last,anchor,ref_us; double lo,hi; } Burst;
static bool board_line(const SensorEntry *x){return !x->mark&&x->e.kind!=LAB_BEV_SENT;}
static bool joins_burst(const SensorEntry *x){return board_line(x)&&x->e.kind!=LAB_BEV_HEARTBEAT&&x->e.kind!=LAB_BEV_HELLO;}
static Burst find_burst(void){
    Burst b={0};uint32_t n=history.count;int64_t anchor=-1;
    for(int pass=0;pass<2&&anchor<0;pass++)
        for(uint32_t i=n;i-->0;){
            const SensorEntry *x=sensor_history_at(&history,i);
            if(x->mark==SENSOR_RESTART)break;
            int k=x->e.kind;
            if(joins_burst(x)&&(pass||k==LAB_BEV_ENC||k==LAB_BEV_DETENT||k==LAB_BEV_BUTTON)){anchor=i;break;}
        }
    if(anchor<0)return b;
    uint32_t ref=sensor_history_at(&history,(uint32_t)anchor)->e.board_us,edge_us=ref;
    b.first=b.last=(uint32_t)anchor;
    for(uint32_t i=(uint32_t)anchor;i-->0;){
        const SensorEntry *x=sensor_history_at(&history,i);
        if(x->mark)break;
        if(!joins_burst(x))continue;
        double gap=(int32_t)(edge_us-x->e.board_us)/1e6;
        if(gap<-.05||gap>BURST_GAP)break;
        b.first=i;if(gap>0)edge_us=x->e.board_us;
    }
    edge_us=ref;
    for(uint32_t i=(uint32_t)anchor+1;i<n;i++){
        const SensorEntry *x=sensor_history_at(&history,i);
        if(x->mark)break;
        if(!joins_burst(x))continue;
        double gap=(int32_t)(x->e.board_us-edge_us)/1e6;
        if(gap<-.05||gap>BURST_GAP)break;
        b.last=i;if(gap>0)edge_us=x->e.board_us;
    }
    double lo=1e9,hi=-1e9;
    for(uint32_t i=b.first;i<=b.last;i++){
        const SensorEntry *x=sensor_history_at(&history,i);
        if(!joins_burst(x))continue;
        double v=(int32_t)(x->e.board_us-ref)/1e6,end=v+(x->e.kind==LAB_BEV_I2C?x->e.duration_us*1e-6:0);
        if(v<lo)lo=v;
        if(end>hi)hi=end;
    }
    if(hi-lo>BURST_LONGEST)lo=hi-BURST_LONGEST;
    double span=hi-lo;if(span<.002){double mid=(lo+hi)/2;lo=mid-.001;hi=mid+.001;span=.002;}
    b.lo=lo-span*.05;b.hi=hi+span*.05;b.anchor=(uint32_t)anchor;b.ref_us=ref;b.found=true;
    return b;
}
static void span_text(double s,char *out,size_t n){
    if(s<.0095)snprintf(out,n,"+%.1f ms",s*1e3);else if(s<1)snprintf(out,n,"+%.0f ms",s*1e3);else snprintf(out,n,"+%.2f s",s);
}
static void draw_strip(const LabBoardIO *b){
    Rectangle r={20,248,984,L.strip_h};panel(r,"TIME HISTORY / LAST 20 s",mint);
    static const char *const names[LANES]={"ENC A","ENC B","DIAL","SW400","SW900","D401","D900","D510","NUMBER","I2C","UART"};
    float bottom=lane_y(LANES);
    rect(ZX0-8,SY0,ZX1-ZX0+16,LANES*L.lane_h,zoom_fill);
    rect(704,r.y+8,1,r.height-16,edge);
    for(int k=0;k<=4;k++)rect(SX0+(SX1-SX0)*k/4,SY0,1,LANES*L.lane_h,grid);
    for(int k=0;k<LANES;k++){
        mono_at(names[k],30,lane_y(k)+(talk_type?0:.5f),13,lane_colour(k));
        rect(SX0,lane_y(k+1)-1,SX1-SX0,1,lane_rule);rect(ZX0,lane_y(k+1)-1,ZX1-ZX0,1,lane_rule);
    }
    static const char *const ticks[5]={"-20 s","-15 s","-10 s","-5 s","now"};
    for(int k=0;k<5;k++){float x=SX0+(SX1-SX0)*k/4,w=text_w(strlen(ticks[k]),12);mono_at(ticks[k],k==4?x-w:k?x-w/2:x,bottom+3,12,muted);}
    double now=history.now;
    int status=board_present(b)?b->status:LAB_BOARD_ABSENT;
    uint32_t n=history.count;
    /* the last 20 s: the entries placed then, and before them back to a heartbeat (it
     * carries every level) for the levels the window starts with */
    Plot p={SX0,SX1,false,now-WINDOW,now,0};
    uint32_t first=n,from;
    for(uint32_t i=n;i-->0;){const SensorEntry *x=sensor_history_at(&history,i);if(sensor_t_known(x->t)&&x->t<p.lo)break;first=i;}
    from=first;
    for(uint32_t back=0;from>0&&back<800;back++){
        const SensorEntry *x=sensor_history_at(&history,--from);
        if(x->mark==SENSOR_RESTART||(!x->mark&&x->e.kind==LAB_BEV_HEARTBEAT&&sensor_t_known(x->t)))break;
    }
    int inputs=0,lines=0;double last_board_t=-1e300;
    for(uint32_t i=first;i<n;i++){
        const SensorEntry *x=sensor_history_at(&history,i);
        if(x->mark||!sensor_t_known(x->t))continue;
        if(x->e.kind!=LAB_BEV_SENT){last_board_t=x->t;lines++;}
        if(x->e.kind==LAB_BEV_ENC||x->e.kind==LAB_BEV_DETENT||x->e.kind==LAB_BEV_BUTTON)inputs++;
    }
    /* The levels hold to now while the board reports (a heartbeat every 0.5 s); once it
     * is quiet, to just after its last line. */
    double t_end=status==LAB_BOARD_LIVE?now:last_board_t+.6;if(t_end>now)t_end=now;
    plot_levels(&p,from,n,t_end>p.lo?plot_x(&p,t_end):p.x0);
    plot_marks(&p,first,n);
    plot_ticks(&p,first,n);
    if(!inputs){
        double age=sensor_history_line_age(&history);char line[96];
        float cy=lane_y(2)+4;
        if(status==LAB_BOARD_LIVE)overlay("Turn the dial or press a button",lines?"The board is live: only its heartbeat so far.":NULL,SX0,SX1,cy);
        else if(status==LAB_BOARD_PORT){
            if(age>=0)snprintf(line,sizeof(line),"The board is silent: no line for %.0f s",age);else snprintf(line,sizeof(line),"The board has not answered the Pi 5");
            overlay(line,"Is the control board powered?",SX0,SX1,cy);
        }else overlay("No control board port on the Pi 5","The KitProg3's USB-UART is not plugged in.",SX0,SX1,cy);
    }
    /* the newest burst on the board's own clock */
    Burst z=find_burst();
    mono_at("LAST BURST",ZX0-6,r.y+10,19,mint);
    if(!z.found){
        mono_center("no input yet",(ZX0+ZX1)/2,lane_y(4)+2,15,faint);
        mono_center(talk_type?"every edge and write":"each edge, write and press",(ZX0+ZX1)/2,lane_y(5)+6,13,faint);
        mono_center("on the board's own clock",(ZX0+ZX1)/2,lane_y(6)+8,13,faint);
        return;
    }
    Plot zp={ZX0,ZX1,true,z.lo,z.hi,z.ref_us};
    const SensorEntry *anchor=sensor_history_at(&history,z.anchor);
    char text[48];
    if(sensor_t_known(anchor->t)&&now-anchor->t>=0)snprintf(text,sizeof(text),now-anchor->t<60?"%.1f s ago":"%.0f s ago",now-anchor->t);
    else snprintf(text,sizeof(text),"#%u",anchor->e.seq);
    mono_right(text,ZX1+6,r.y+13,14,muted);
    uint32_t zfrom=z.first;
    for(uint32_t back=0;zfrom>0&&back<400;back++){
        const SensorEntry *x=sensor_history_at(&history,--zfrom);
        if(x->mark||(x->e.kind==LAB_BEV_HEARTBEAT))break;
    }
    if(sensor_history_at(&history,zfrom)->mark)zfrom++;
    plot_levels(&zp,zfrom,z.last+1,ZX1);
    plot_ticks(&zp,z.first,z.last+1);
    char a[24];span_text(z.hi-z.lo,a,sizeof(a));
    mono_at("0",ZX0,bottom+3,12,muted);mono_right(a,ZX1,bottom+3,12,muted);
    if(!talk_type)mono_center("board clock",(ZX0+ZX1)/2,bottom+3,12,faint);   /* at 18 px it would meet the span */
}

/* ---- UART LINES / LOG ---- */
#define LOG_ROWS 13       /* the talk's type: 9 rows of 21 px */
static void delta_text(const SensorEntry *x,const SensorEntry *previous,char *out,size_t n){
    out[0]=0;
    if(!previous||previous->mark||x->mark)return;
    const LabBoardEvent *a=&previous->e,*b=&x->e;
    double d=b->host_seconds-a->host_seconds;
    if(a->kind!=LAB_BEV_SENT&&b->kind!=LAB_BEV_SENT){ /* the board's own clock, when it agrees */
        double board=(uint32_t)(b->board_us-a->board_us)/1e6;
        if(fabs(board-d)<.5)d=board;
    }
    if(d<0)d=0;
    if(d<1e-3)snprintf(out,n,"+%.0fus",d*1e6);
    else if(d<.01)snprintf(out,n,"+%.2fms",d*1e3);
    else if(d<1)snprintf(out,n,"+%.0fms",d*1e3);
    else if(d<100)snprintf(out,n,"+%.1fs",d);
    else snprintf(out,n,"+%.0fs",d);
}
static void draw_log(const LabBoardIO *b){
    Rectangle r={20,L.low_y,560,L.low_h};panel(r,"UART LINES / LOG",cyan);
    const int rows_max=talk_type?9:LOG_ROWS;const float pitch=talk_type?21.f:16.4f;
    char text[160];
    if(history.count<SENSOR_HISTORY_CAP)snprintf(text,sizeof(text),"%llu since start",(unsigned long long)history.events);
    else if(talk_type)snprintf(text,sizeof(text),"%llu since start",(unsigned long long)history.events); /* 18 px: beside the title */
    else snprintf(text,sizeof(text),"%llu since start, newest %d kept",(unsigned long long)history.events,SENSOR_HISTORY_CAP);
    mono_right(text,r.x+r.width-14,r.y+13,14,muted);
    int status=board_present(b)?b->status:LAB_BOARD_ABSENT;
    if(!history.count){
        const char *first=status==LAB_BOARD_ABSENT?"Nothing received: the Pi 5 has no board port.":"Nothing received from the board yet.";
        const char *second=status==LAB_BOARD_PORT?(talk_type?"The port is open; the board has not answered.":"The Pi 5 has the port open; the board has not answered."):
                           status==LAB_BOARD_LIVE?"Lines are arriving; the first is on its way.":"Each line the board sends will appear here.";
        mono_fit(first,34,r.y+50,r.width-28,16,ink);mono_fit(second,34,r.y+76,r.width-28,14,muted);
        return;
    }
    struct { uint32_t i; int repeat; } rows[LOG_ROWS];int count=0;
    for(uint32_t i=history.count;i-->0&&count<=rows_max;){
        const SensorEntry *x=sensor_history_at(&history,i);
        if(count&&!x->mark){ /* fold a run of heartbeats (or of one repeated command) into its newest row */
            const SensorEntry *newer=sensor_history_at(&history,rows[count-1].i);
            if(!newer->mark&&newer->e.kind==x->e.kind&&(x->e.kind==LAB_BEV_HEARTBEAT||(x->e.kind==LAB_BEV_SENT&&!strcmp(newer->e.raw,x->e.raw)))){
                rows[count-1].repeat++;continue;
            }
        }
        if(count==rows_max)break;
        rows[count].i=i;rows[count].repeat=1;count++;
    }
    float x_seq=34,x_delta=34+text_w(7,14),x_raw=34+text_w(16,14);
    double newest_seen=sensor_history_at(&history,history.count-1)->seen,fresh=history.now-newest_seen;
    for(int k=count;k-->0;){
        const SensorEntry *x=sensor_history_at(&history,rows[k].i);
        float y=r.y+35+(count-1-k)*pitch;
        /* the lines of the newest delivery light up briefly */
        if(x->seen==newest_seen&&fresh>=0&&fresh<.3)rect(r.x+4,y-1,r.width-8,talk_type?20:16,Fade(mint,(float)(.15*(1-fresh/.3))));
        if(x->mark){
            if(x->mark==SENSOR_GAP)snprintf(text,sizeof(text),talk_type?"--- %u events missed (#%u-#%u) ---":"--- %u events never reached this display (#%u-#%u) ---",
                                            x->missed,x->e.seq-x->missed,x->e.seq-1);
            else if(x->mark==SENSOR_RESTART&&talk_type)snprintf(text,sizeof(text),x->missed?"=== primary restarted (%u missed) ===":"=== primary restarted ===",x->missed);
            else if(x->mark==SENSOR_RESTART)snprintf(text,sizeof(text),x->missed?"=== primary restarted: numbering starts again (%u missed) ===":"=== primary restarted: numbering starts again ===",x->missed);
            else snprintf(text,sizeof(text),talk_type?"--- joined at #%u (%u earlier not here) ---":"--- this display joined at #%u (%u earlier events not here) ---",x->e.seq,x->missed);
            mono_fit(text,x_seq,y,r.width-28,14,x->mark==SENSOR_GAP?amber:x->mark==SENSOR_RESTART?rose:muted);
            continue;
        }
        char seq[16],delta[16],raw[48];
        snprintf(seq,sizeof(seq),"%6u",x->e.seq%1000000u);mono_at(seq,x_seq,y,14,faint);
        if(rows[k].repeat>1)snprintf(delta,sizeof(delta),"x%d",rows[k].repeat);
        else delta_text(x,rows[k].i?sensor_history_at(&history,rows[k].i-1):NULL,delta,sizeof(delta));
        mono_at(delta,x_delta,y,14,muted);
        sanitize(x->e.raw,raw,sizeof(raw));
        if(x->e.kind==LAB_BEV_SENT){snprintf(text,sizeof(text),"Pi> %s",raw);mono_fit(text,x_raw,y,r.x+r.width-10-x_raw,14,gold);}
        else mono_fit(raw,x_raw,y,r.x+r.width-10-x_raw,14,kind_colour(x->e.kind));
    }
}

/* ---- I2C: the newest write, byte by byte and bit by bit ---- */
typedef struct { float a,b; int level; } Span;
static void wave(const LabBoardEvent *e,float x0,float x1,float y_scl,float y_sda,float amp){
    uint8_t bytes[7];int n=0;bytes[n++]=(uint8_t)(e->a<<1); /* the address byte as sent: 7-bit address, then W (0) */
    for(int i=0;i<e->b&&i<6;i++)bytes[n++]=e->data[i];
    float u=(x1-x0)/(3.2f+9.f*n),xs=x0+.6f*u,xb=xs+u,xp=xb+9.f*n*u;
    /* the decode above the lines, aligned with the bits */
    float box_h=talk_type?22:18,yd=y_scl-7-box_h;
    #define BOX(a,b,label,colour) do{float bw=(b)-(a)-2;fast_rect_lines((Rectangle){(a)+1,yd,bw,box_h},1,colour);\
        float tw=text_w(strlen(label),13);if(tw<=bw-2||(talk_type&&strlen(label)==1))mono_at(label,(a)+1+(bw-tw)/2,yd+2,13,colour);}while(0)
    BOX(xs,xs+u,"S",amber);
    for(int j=0;j<n;j++){
        char hex[4];snprintf(hex,sizeof(hex),"%02X",bytes[j]);
        float a=xb+9.f*j*u;BOX(a,a+8*u,hex,j==0?cyan:j==1?mint:ink);
        BOX(a+8*u,a+9*u,e->c?"A":"?",e->c?mint:rose);
        const char *name=j==0?"addr+W":j==1?"register":"data";char label[16];
        if(j==0)snprintf(label,sizeof(label),"0x%02X+W",e->a);else snprintf(label,sizeof(label),"%s",name);
        float lw=text_w(strlen(label),11);if(lw<=8*u)mono_at(label,a+4*u-lw/2,y_sda+amp+5,11,muted);
    }
    BOX(xp,xp+u,"P",amber);
    #undef BOX
    /* SCL: high through START; each bit low then high; low, then high for STOP. */
    float hi=y_scl,lo=y_scl+amp;
    hline(x0,xb,hi,mint);
    for(int k=0;k<9*n;k++){float a=xb+k*u;vline(a,hi,lo,mint);hline(a,a+.5f*u,lo,mint);vline(a+.5f*u,hi,lo,mint);hline(a+.5f*u,a+u,hi,mint);}
    vline(xp,hi,lo,mint);hline(xp,xp+.4f*u,lo,mint);vline(xp+.4f*u,hi,lo,mint);hline(xp+.4f*u,x1,hi,mint);
    /* SDA: falls under a high SCL (START), changes while SCL is low, rises under a high
     * SCL (STOP). An acknowledge the board did not report bit by bit is drawn unknown. */
    Span spans[72];int ns=0;
    #define SPAN(a_,b_,l_) do{if(ns&&spans[ns-1].level==(l_)&&(l_)>=0)spans[ns-1].b=(b_);else if(ns<72)spans[ns++]=(Span){(a_),(b_),(l_)};}while(0)
    SPAN(x0,xs+.5f*u,1);SPAN(xs+.5f*u,xb+.12f*u,0);
    for(int k=0;k<9*n;k++){int j=k/9,bit=k%9;int level=bit<8?(bytes[j]>>(7-bit))&1:e->c?0:-1;SPAN(xb+k*u+.12f*u,xb+(k+1)*u+.12f*u,level);}
    SPAN(xp+.12f*u,xp+.7f*u,0);SPAN(xp+.7f*u,x1,1);
    #undef SPAN
    float dhi=y_sda,dlo=y_sda+amp;
    for(int i=0;i<ns;i++){
        Span s=spans[i];
        if(s.level<0){rect(s.a,dhi,s.b-s.a,dlo-dhi,Fade(rose,.28f));hline(s.a,s.b,dhi,rose);hline(s.a,s.b,dlo,rose);}
        else hline(s.a,s.b,s.level?dhi:dlo,cyan);
        if(i&&spans[i-1].level>=0&&s.level>=0&&spans[i-1].level!=s.level)vline(s.a,dhi,dlo,cyan);
    }
}
/* Rows of the I2C panel, below its top: today's (the panel at y 470), and the talk's for 18 px type. */
typedef struct { float head,what,scl,sda,bus,older,older_pitch;int older_max;float empty[4]; } I2cRows;
static const I2cRows i2c_show={33,53,98,130,168,194,19,3,{44,74,94,114}},i2c_talk={34,57,110,142,186,212,21,1,{44,76,98,120}};
static void draw_i2c(const LabBoardIO *b){
    Rectangle r={592,L.low_y,412,L.low_h};panel(r,"I2C / SCB6 100 kHz",mint);
    const I2cRows *w=talk_type?&i2c_talk:&i2c_show;
    const SensorEntry *found[4];int count=0;
    for(uint32_t i=history.count;i-->0&&count<4;){const SensorEntry *x=sensor_history_at(&history,i);if(!x->mark&&x->e.kind==LAB_BEV_I2C)found[count++]=x;}
    if(!count){
        int status=board_present(b)?b->status:LAB_BOARD_ABSENT;
        /* the talk's lines are shorter: at 18 px the panel holds about 34 characters */
        static const char *const live[2][3]={{"The board writes its five expanders when","a digit or an LED changes: turn the dial,","or press SW400 or SW900."},
                                             {"It writes its five expanders","when a digit or an LED changes:","turn the dial, or press a button."}};
        static const char *const waiting[2][3]={{"Once the board talks, every write it makes","to its expanders (digits, LEDs) is shown","here, decoded bit by bit."},
                                                {"Once the board talks, each write","to its expanders (digits, LEDs)","is shown here, bit by bit."}};
        const char *const *lines=status==LAB_BOARD_LIVE?live[talk_type]:waiting[talk_type];
        mono_fit("No I2C write seen yet.",606,r.y+w->empty[0],r.width-28,16,ink);
        for(int k=0;k<3;k++)mono_fit(lines[k],606,r.y+w->empty[k+1],r.width-28,14,muted);
        return;
    }
    const LabBoardEvent *e=&found[0]->e;
    char head[72],what[72],line[160];
    if(sensor_t_known(found[0]->t)){
        double ago=history.now-found[0]->t;
        if(ago<60)snprintf(line,sizeof(line),"#%u  %.1f s ago",e->seq,ago<0?0:ago);else snprintf(line,sizeof(line),"#%u",e->seq);
    }else snprintf(line,sizeof(line),"#%u",e->seq);
    mono_right(line,r.x+r.width-14,r.y+13,14,muted);
    i2c_meaning(e,head,sizeof(head),what,sizeof(what));
    mono_fit(head,606,r.y+w->head,r.width-28,16,ink);
    mono_fit(what[0]?what:" ",606,r.y+w->what,r.width-28,16,e->c?mint:rose);
    mono_at("SCL",606,r.y+w->scl+3,13,mint);mono_at("SDA",606,r.y+w->sda+3,13,cyan);
    wave(e,640,992,r.y+w->scl,r.y+w->sda,16);
    int bits=(e->b<6?e->b:6)+1;
    if(talk_type)snprintf(line,sizeof(line),"%u us on the bus (%d bits)%s",e->duration_us,9*bits+2,e->c?"":"  NAK");
    else snprintf(line,sizeof(line),"%u us on the bus   (%d bits: %d us at 100 kHz)%s",e->duration_us,9*bits+2,(9*bits+2)*10,e->c?"":"  NAK");
    mono_fit(line,606,r.y+w->bus,r.width-28,14,e->c?ink:rose);
    for(int k=1;k<count&&k<=w->older_max;k++){
        char shortform[96];i2c_short(&found[k]->e,shortform,sizeof(shortform));
        snprintf(line,sizeof(line),"#%u %s",found[k]->e.seq,shortform);
        mono_fit(line,606,r.y+w->older+(k-1)*w->older_pitch,r.width-28,14,found[k]->e.c?muted:rose);
    }
}

void secondary_sensor_draw(const LabSnapshot *s,int width,int height){
    (void)width;(void)height;
    const LabBoardIO *b=&s->live_board;
    bool present=board_present(b);int status=present?b->status:LAB_BOARD_ABSENT;
    char status_text[80];
    if(status==LAB_BOARD_LIVE)snprintf(status_text,sizeof(status_text),"LIVE / %s",b->firmware[0]?b->firmware:"BOARD TALKING");
    else snprintf(status_text,sizeof(status_text),"%s",status==LAB_BOARD_PORT?"PORT OPEN / BOARD SILENT":"NO BOARD PORT ON THE PI 5");
    ClearBackground(panel_fill);
    fast_lines_begin();
    background();
    header(s,status_text,status==LAB_BOARD_LIVE?mint:status==LAB_BOARD_PORT?rose:amber);
    draw_board(b);
    draw_link(b);
    draw_strip(b);
    draw_log(b);
    draw_i2c(b);
    footer();
    fast_lines_end();
}

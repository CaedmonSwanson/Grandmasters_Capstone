// The TREE DETAIL panel (tree_ui.h): a DETAIL button in the search tree's header and a
// panel at the left of the tree, built from whatever sliders the renderer describes
// (tree_detail.h): name, value and unit, a one-line help, a wide track with a big knob.
// RESET ALL, and a read-out of what the last tree frame drew. The values live in the
// renderer; this file shows them, changes them with tree_detail_set_value and keeps them
// in config/tree.conf.
#include "tree_ui.h"
#include "tree_detail.h"
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* This file reads raylib's own input. Renderer sources are compiled with
 * lab_input_redirect.h force-included; its renames must not apply here, because
 * main.c hides the shim's mouse from the presentation on the frames this panel
 * owns it (as for curves_ui.c). */
#undef IsMouseButtonPressed
#undef IsMouseButtonDown
#undef IsMouseButtonReleased
#undef GetMouseWheelMove
#undef IsKeyPressed
#undef IsKeyDown
#undef lab_display_mouse
#undef lab_display_delta
/* raylib.h was read with those renames in force, so its own declarations of these
 * became the shim's; declare raylib's again. */
bool IsMouseButtonPressed(int button);
bool IsMouseButtonDown(int button);
bool IsKeyDown(int key);
float GetMouseWheelMove(void);
#ifdef TREE_UI_TEST /* the development harness scripts the input and the clock */
bool tree_test_button_pressed(int button);
bool tree_test_button_down(int button);
bool tree_test_key_down(int key);
float tree_test_wheel(void);
double tree_test_time(void);
#define UI_PRESSED tree_test_button_pressed
#define UI_DOWN tree_test_button_down
#define UI_KEY_DOWN tree_test_key_down
#define UI_WHEEL tree_test_wheel
#define UI_TIME tree_test_time
#else
#define UI_PRESSED IsMouseButtonPressed
#define UI_DOWN IsMouseButtonDown
#define UI_KEY_DOWN IsKeyDown
#define UI_WHEEL GetMouseWheelMove
#define UI_TIME GetTime
#endif

/* Canvas layout. The panel hangs at the left of the tree, aligned with the tree's own
 * boxes (their left edge is x 28): under its route box (canvas y 120-214) and above its
 * BEST LINE bar (y 1026-1103), as many slider rows as the renderer has. Six rows do not
 * fit there at full size: rows get smaller, and below ROW_MIN the panel grows upwards.
 * Text sizes are the code font's, drawn at size*1.38 px as main.c and curves_ui.c do;
 * the help lines are the body font's, in pixels. */
#define PANEL_X 28
#define PANEL_W 560
#define PANEL_TOP 226      /* preferred top: 12 px under the tree's route box */
#define PANEL_TOP_MIN 104  /* at most up to just under the header */
#define PANEL_BOTTOM 1014  /* 12 px above the tree's BEST LINE bar */
#define TITLE_H 52
#define NOTE_H 28
#define RESET_H 54
#define STATS_H 132
#define ROW_MAX 130        /* four rows fill the room under the route box exactly */
#define ROW_ROOMY 124      /* rows this tall show the scale's labels under the track and two help lines */
#define ROW_TWO 100        /* ...this tall two help lines without the labels; below, one */
#define ROW_MIN 86
#define TRACK_INSET 24     /* the track's ends from the panel's sides */
#define KNOB_W 24
#define S_TITLE 18
#define S_NAME 18
#define S_VALUE 22
#define S_UNIT 14
#define S_LABEL 13
#define S_STAT 16
#define S_SMALL 12
#define HELP_PX 19         /* the help, body font, on up to two lines; shrunk to fit down to HELP_MIN_PX, then cut */
#define HELP_MIN_PX 15
#define DOUBLE_CLICK_S .50 /* two presses on one slider this close: back to its default (the usual desktop setting) */
#define DOUBLE_CLICK_PX 12
#define FINE .1f           /* Shift held while dragging: the knob moves this much of the pointer's way */
#define NOTCHES 40         /* a linear slider's range in wheel notches (at least one shown digit each) */
#define NOTCH_RATIO 1.189207115f /* a log slider's wheel notch: 2^(1/4), four notches double it */
#define SAVE_AFTER_S 1.0
#define STATS_PERIOD_S .2  /* the read-out's figures change this often (every frame while a slider moves) */

static const Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255};
static const Color panel_bg={5,18,13,250},title_bar={9,25,19,255},outline={33,66,49,255},well={2,8,6,255},tick={52,92,72,255};
static const Color chip_on={24,65,45,255},chip_over={19,42,32,255},chip_off={9,25,19,255},row_over={12,32,24,255};

enum { DRAG_NONE, DRAG_CAPTURE, DRAG_SLIDER };
static struct {
    Font body,code;bool fonts;
    bool open,visible;Rectangle button;
    int drag,drag_index;bool drag_fine;
    float drag_t,grab_dx,anchor_x,anchor_t; /* the knob's place along the track (0-1, before rounding); grab offset; Shift anchor */
    double last_press;int last_row;Vector2 last_pos; /* for a double-click */
    float wheel_acc;int wheel_row;
    bool blocked;                      /* the CURVES window had the mouse on the last update */
    /* config/tree.conf */
    char path[512];bool dirty,save_failed;double changed_at,saved_at;
    /* the read-out: figures shown, refreshed every STATS_PERIOD_S (or on a change) */
    TreeDetailStats shown;float shown_ms,frame_ms,worst_ms;bool have_shown,stats_due;
    float shown_asked; /* slider 0 when the shown stats were taken: the value that frame used */
    double shown_at,last_update;double ms_sum;int ms_n;
    /* the frame intervals of the last second (the FPS and the worst frame) */
    float ring_dt[256];double ring_t[256];int ring_i;
} ui={.button={596,28,96,42},.visible=true,.drag_index=-1,.last_press=-1,.last_row=-1,.wheel_row=-1,
      .path="config/tree.conf",.saved_at=-1e9,.shown_at=-1e9,.last_update=-1};

/* ---- the sliders' arithmetic ---- */
static int count(void){int n=tree_detail_slider_count();return n<0?0:n>TREE_DETAIL_SLIDERS?TREE_DETAIL_SLIDERS:n;}
static int digits(const TreeDetailSlider *s){return s->decimals<0?0:s->decimals>6?6:s->decimals;}
static float scale10(int d){float p=1;while(d-->0)p*=10;return p;}
static bool ratio_scale(const TreeDetailSlider *s){return s->log&&s->min>0&&s->max>s->min;}
static float clampf(float v,float lo,float hi){return v<lo?lo:v>hi?hi:v;}
/* A value rounded to the digits shown, so the value used is the value read. The ends of
 * the range are always reachable exactly. */
static float snap(const TreeDetailSlider *s,float v){
    if(!(v>s->min))return s->min;
    if(!(v<s->max))return s->max;
    float p=scale10(digits(s));return clampf(roundf(v*p)/p,s->min,s->max);
}
static float to_t(const TreeDetailSlider *s,float v){
    if(!(s->max>s->min))return 0;
    float t=ratio_scale(s)?logf(fmaxf(v,s->min)/s->min)/logf(s->max/s->min):(v-s->min)/(s->max-s->min);
    return t>0?(t<1?t:1):0;
}
static float from_t(const TreeDetailSlider *s,float t){
    if(!(t>0))return s->min;
    if(t>=1)return s->max;
    return snap(s,ratio_scale(s)?s->min*powf(s->max/s->min,t):s->min+(s->max-s->min)*t);
}
static void format_value(const TreeDetailSlider *s,float v,char *out,size_t size){
    int d=digits(s);if(fabsf(v)<.5f/scale10(d))v=0; /* no "-0.0" */
    snprintf(out,size,"%.*f",d,v);
}
static bool at_default(const TreeDetailSlider *s){
    char a[32],b[32];format_value(s,s->value,a,sizeof(a));format_value(s,s->initial,b,sizeof(b));return !strcmp(a,b);
}
/* The value a wheel moves to: a notch is a ratio on a log slider, 1/NOTCHES of the
 * range on a linear one; at least one shown digit either way. */
static float nudged(const TreeDetailSlider *s,int notches){
    float v=s->value,quantum=1/scale10(digits(s));
    if(ratio_scale(s))v=s->value*powf(NOTCH_RATIO,(float)notches);
    else{float step=roundf((s->max-s->min)/NOTCHES/quantum)*quantum;if(step<quantum)step=quantum;v=s->value+notches*step;}
    float next=snap(s,v);
    if(next==s->value&&notches)next=snap(s,s->value+(notches>0?quantum:-quantum)); /* rounding ate the step */
    return next;
}
static bool set_value(int i,float v,double now){
    TreeDetailSlider s=tree_detail_slider(i);
    v=clampf(v,s.min,s.max);if(!isfinite(v)||v==s.value)return false;
    tree_detail_set_value(i,v);
    ui.dirty=true;ui.changed_at=now;ui.stats_due=true;
    return true;
}
static int changed_count(void){
    int n=0;for(int i=0;i<count();i++){TreeDetailSlider s=tree_detail_slider(i);if(!at_default(&s))n++;}return n;
}

/* ---- config/tree.conf ---- */
static bool same_name(const char *a,const char *b){
    for(;*a&&*b;a++,b++){char x=*a>='a'&&*a<='z'?*a-32:*a,y=*b>='a'&&*b<='z'?*b-32:*b;if(x!=y)return false;}
    return !*a&&!*b;
}
static char *trim(char *s){
    while(*s==' '||*s=='\t')s++;
    size_t n=strlen(s);while(n&&(s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r'||s[n-1]=='\n'))s[--n]=0;
    return s;
}
static size_t append(char *out,size_t used,size_t size,const char *format,...) __attribute__((format(printf,4,5)));
static size_t append(char *out,size_t used,size_t size,const char *format,...){
    if(used>=size)return used;
    va_list a;va_start(a,format);int n=vsnprintf(out+used,size-used,format,a);va_end(a);
    return n<0?used:used+(size_t)n;
}
/* A number in its shortest form with at most the slider's digits: 0.25, 4, 4000. */
static void compact(const TreeDetailSlider *s,float v,char *out,size_t size){
    format_value(s,v,out,size);
    if(strchr(out,'.')){size_t n=strlen(out);while(n&&out[n-1]=='0')out[--n]=0;if(n&&out[n-1]=='.')out[--n]=0;}
}
/* The values now in force, for the log: "DETAIL 2.0 px, REACH 8 plies". */
static void describe(char *out,size_t size){
    size_t used=0;out[0]=0;
    for(int i=0;i<count();i++){
        TreeDetailSlider s=tree_detail_slider(i);char v[32];format_value(&s,s.value,v,sizeof(v));
        used=append(out,used,size,"%s%s %s%s%s%s",i?", ":"",s.name,v,s.unit&&*s.unit?" ":"",s.unit?s.unit:"",at_default(&s)?"":" *");
    }
}
void tree_ui_load(const char *path){
    if(path&&*path)snprintf(ui.path,sizeof(ui.path),"%s",path);
    FILE *f=fopen(ui.path,"r");
    if(!f){printf("Tree detail: no %s; the renderer's defaults\n",ui.path);fflush(stdout);return;}
    char line[512],notes[512]="";size_t noted=0;int applied=0,number=0;
    while(fgets(line,sizeof(line),f)){
        number++;
        char *hash=strpbrk(line,"#;");if(hash)*hash=0;
        char *s=trim(line);if(!*s)continue;
        char *eq=strchr(s,'=');
        if(!eq){noted=append(notes,noted,sizeof(notes),"; line %d not NAME = value",number);continue;}
        *eq=0;char *name=trim(s),*value=trim(eq+1),*end;
        float v=strtof(value,&end);
        int index=-1;for(int i=0;i<count()&&index<0;i++){TreeDetailSlider d=tree_detail_slider(i);if(d.name&&same_name(d.name,name))index=i;}
        if(index<0){noted=append(notes,noted,sizeof(notes),"; %s not in this panel (kept for the other tree.detail mode, or unknown)",name);continue;}
        if(end==value||!isfinite(v)){noted=append(notes,noted,sizeof(notes),"; %s: \"%s\" is not a number",name,value);continue;}
        TreeDetailSlider d=tree_detail_slider(index);float c=clampf(v,d.min,d.max);
        if(c!=v){char lo[32],hi[32];compact(&d,d.min,lo,sizeof(lo));compact(&d,d.max,hi,sizeof(hi));
            noted=append(notes,noted,sizeof(notes),"; %s %s clamped to %s-%s",d.name,value,lo,hi);}
        tree_detail_set_value(index,c);applied++;
    }
    fclose(f);
    char now[512];describe(now,sizeof(now));
    printf("Tree detail: %s, %d value%s read%s: %s\n",ui.path,applied,applied==1?"":"s",notes,now[0]?now:"(the renderer has no sliders)");fflush(stdout);
}
static bool write_atomic(const char *path,const char *text){
    char temp[600];snprintf(temp,sizeof(temp),"%s.tmp%d",path,(int)getpid());
    FILE *f=fopen(temp,"w");if(!f)return false;
    bool ok=fputs(text,f)>=0;ok=fclose(f)==0&&ok;
    if(!ok||rename(temp,path)!=0){unlink(temp);return false;}
    return true;
}
static void save(double now){
    static char text[8192];size_t used=0;
    used=append(text,used,sizeof(text),
        "# TREE DETAIL: the search tree's level of detail, the sliders of the DETAIL panel\n"
        "# (the DETAIL button in the tree's header). The program writes this file about a\n"
        "# second after a slider moves and reads it once when it starts.\n"
        "#\n"
        "# One \"NAME = value\" per line. A slider at its default is written as a comment, so it\n"
        "# follows the renderer's default; delete a line (or the file) to go back to it. A name\n"
        "# the program does not know is ignored and a value outside a range is clamped. Which\n"
        "# sliders exist and what they do: visual_lab/tree3d/tree_detail.h and the renderer.\n");
    for(int i=0;i<count();i++){
        TreeDetailSlider s=tree_detail_slider(i);if(!s.name||!*s.name)continue;
        char lo[32],hi[32],def[32],v[32];compact(&s,s.min,lo,sizeof(lo));compact(&s,s.max,hi,sizeof(hi));
        format_value(&s,s.initial,def,sizeof(def));format_value(&s,s.value,v,sizeof(v));
        used=append(text,used,sizeof(text),"\n# %s%s%s: %s to %s%s, default %s\n",s.name,s.unit&&*s.unit?", ":"",s.unit?s.unit:"",lo,hi,ratio_scale(&s)?" (moves by ratios)":"",def);
        if(s.help&&*s.help)used=append(text,used,sizeof(text),"#   %s\n",s.help);
        used=append(text,used,sizeof(text),"%s%s = %s\n",at_default(&s)?"# ":"",s.name,v);
    }
    /* Values of sliders this panel does not show now (another tree.detail mode's: DETAIL and the
     * rest, or MAX_EDGES and FADE) are carried over as they were, so a mode keeps its settings. */
    FILE *old=fopen(ui.path,"r");
    if(old){
        char line[512];bool header=false;
        while(fgets(line,sizeof(line),old)){
            char *hash=strpbrk(line,"#;");if(hash)*hash=0;
            char *s=trim(line),*eq=s?strchr(s,'='):NULL;if(!eq)continue;
            *eq=0;char *name=trim(s),*value=trim(eq+1);if(!*name||!*value)continue;
            bool shown_now=false;for(int i=0;i<count()&&!shown_now;i++){TreeDetailSlider d=tree_detail_slider(i);if(d.name&&same_name(d.name,name))shown_now=true;}
            if(shown_now)continue;
            if(!header){used=append(text,used,sizeof(text),"\n# Kept for the other tree.detail mode (config/quality.conf); not in this panel now:\n");header=true;}
            used=append(text,used,sizeof(text),"%s = %s\n",name,value);
        }
        fclose(old);
    }
    /* config/ normally exists; a path of one's own may need its folder */
    char folder[512];snprintf(folder,sizeof(folder),"%s",ui.path);char *slash=strrchr(folder,'/');
    if(slash&&slash!=folder){*slash=0;mkdir(folder,0755);}
    ui.dirty=false;
    if(used>=sizeof(text)||!write_atomic(ui.path,text)){
        if(!ui.save_failed){printf("Tree detail: could not write %s: %s\n",ui.path,strerror(errno));fflush(stdout);}
        ui.save_failed=true;
        ui.dirty=true;ui.changed_at=now+4; /* tried again about 5 s later, and by tree_ui_flush at exit */
        return;
    }
    ui.save_failed=false;ui.saved_at=now;
    char values[512];describe(values,sizeof(values));
    printf("Tree detail: saved %s: %s\n",ui.path,values);fflush(stdout);
}
void tree_ui_flush(void){if(ui.dirty)save(UI_TIME());}

/* ---- geometry (canvas) ---- */
typedef struct { float top,row_h;int n;bool roomy; } Layout;
static Layout layout(void){
    Layout l={.n=count()};
    float fixed=TITLE_H+NOTE_H+RESET_H+STATS_H;
    l.row_h=l.n?floorf((PANEL_BOTTOM-PANEL_TOP-fixed)/l.n):ROW_MAX;
    l.row_h=clampf(l.row_h,ROW_MIN,ROW_MAX);l.roomy=l.row_h>=ROW_ROOMY;
    l.top=fminf(PANEL_TOP,PANEL_BOTTOM-(fixed+l.n*l.row_h));if(l.top<PANEL_TOP_MIN)l.top=PANEL_TOP_MIN;
    return l;
}
/* Inside a slider's row (from its top): the NAME/value line, the track, the scale's
 * labels (roomy rows only) and the help. */
typedef struct { float value_y,name_y,unit_y,track_cy,knob_h,labels_y,help_y,help_px;int help_lines;bool labels; } RowGeom;
static RowGeom row_geom(const Layout *l){
    if(l->roomy)return (RowGeom){.value_y=2,.name_y=7,.unit_y=11,.track_cy=53,.knob_h=40,.labels=true,.labels_y=63,.help_y=85,.help_px=HELP_PX,.help_lines=2};
    return (RowGeom){.value_y=0,.name_y=4,.unit_y=9,.track_cy=44,.knob_h=34,.help_y=63,.help_px=HELP_PX-2,.help_lines=l->row_h>=ROW_TWO?2:1};
}
static float panel_height(const Layout *l){return TITLE_H+NOTE_H+l->n*l->row_h+RESET_H+STATS_H;}
static Rectangle panel_rect(void){Layout l=layout();return (Rectangle){PANEL_X,l.top,PANEL_W,panel_height(&l)};}
static Rectangle close_rect(void){Layout l=layout();return (Rectangle){PANEL_X+PANEL_W-60,l.top+6,48,40};}
static Rectangle row_rect(int i){Layout l=layout();return (Rectangle){PANEL_X,l.top+TITLE_H+NOTE_H+i*l.row_h,PANEL_W,l.row_h};}
static float track_centre(int i){Layout l=layout();return row_rect(i).y+row_geom(&l).track_cy;}
static Rectangle track_rect(int i){return (Rectangle){PANEL_X+TRACK_INSET,track_centre(i)-5,PANEL_W-2*TRACK_INSET,10};}
/* Where a press takes the slider: the track and a band around it, past both ends. */
static Rectangle track_band(int i){Rectangle t=track_rect(i);return (Rectangle){t.x-18,track_centre(i)-24,t.width+36,48};}
static Rectangle knob_rect(int i,float t){Layout l=layout();Rectangle tr=track_rect(i);float h=row_geom(&l).knob_h;return (Rectangle){tr.x+t*tr.width-KNOB_W/2.0f,track_centre(i)-h/2,KNOB_W,h};}
static Rectangle reset_row(void){Layout l=layout();return (Rectangle){PANEL_X,l.top+TITLE_H+NOTE_H+l.n*l.row_h,PANEL_W,RESET_H};}
static Rectangle reset_all_rect(void){Rectangle r=reset_row();return (Rectangle){r.x+16,r.y+6,190,42};}
static bool inside(Vector2 m,Rectangle r){return m.x>=r.x&&m.y>=r.y&&m.x<r.x+r.width&&m.y<r.y+r.height;}
static bool shown(void){return ui.open&&ui.visible;}
static int row_at(Vector2 m){for(int i=0;i<count();i++)if(inside(m,row_rect(i)))return i;return -1;}

/* ---- input ---- */
static void begin_drag(int i,Vector2 m,double now){
    TreeDetailSlider s=tree_detail_slider(i);Rectangle tr=track_rect(i);
    float t=to_t(&s,s.value);Rectangle k=knob_rect(i,t);k.x-=8;k.y-=8;k.width+=16;k.height+=16;
    if(inside(m,k))ui.grab_dx=m.x-(tr.x+t*tr.width); /* taken by the knob: it stays under the pointer where it was taken */
    else{ui.grab_dx=0;t=clampf((m.x-tr.x)/tr.width,0,1);set_value(i,from_t(&s,t),now);} /* the track: the knob jumps there */
    ui.drag=DRAG_SLIDER;ui.drag_index=i;ui.drag_t=t;
    ui.drag_fine=UI_KEY_DOWN(KEY_LEFT_SHIFT)||UI_KEY_DOWN(KEY_RIGHT_SHIFT);ui.anchor_x=m.x;ui.anchor_t=t;
}
static void drag_to(Vector2 m,double now){
    int i=ui.drag_index;if(i<0||i>=count()){ui.drag=DRAG_CAPTURE;return;}
    TreeDetailSlider s=tree_detail_slider(i);Rectangle tr=track_rect(i);
    bool fine=UI_KEY_DOWN(KEY_LEFT_SHIFT)||UI_KEY_DOWN(KEY_RIGHT_SHIFT);
    if(fine!=ui.drag_fine){ /* Shift pressed or let go: carry on from where the knob is, no jump */
        ui.drag_fine=fine;ui.anchor_x=m.x;ui.anchor_t=ui.drag_t;ui.grab_dx=m.x-(tr.x+ui.drag_t*tr.width);
    }
    float t=fine?ui.anchor_t+(m.x-ui.anchor_x)/tr.width*FINE:(m.x-ui.grab_dx-tr.x)/tr.width;
    ui.drag_t=clampf(t,0,1);
    if(fine&&(t<0||t>1)){ui.anchor_t=ui.drag_t;ui.anchor_x=m.x;} /* past an end: coming back moves it at once */
    set_value(i,from_t(&s,ui.drag_t),now);ui.stats_due=true;
}
static void reset_one(int i,double now){TreeDetailSlider s=tree_detail_slider(i);set_value(i,s.initial,now);}
static void press_panel(Vector2 m,double now){
    ui.drag=DRAG_CAPTURE; /* the press is the panel's until the button is released */
    if(inside(m,close_rect())){ui.open=false;return;}
    if(inside(m,reset_all_rect())){for(int i=0;i<count();i++)reset_one(i,now);ui.last_press=-1;return;}
    int i=row_at(m);if(i<0)return;
    bool twice=i==ui.last_row&&now-ui.last_press<DOUBLE_CLICK_S&&fabsf(m.x-ui.last_pos.x)<=DOUBLE_CLICK_PX&&fabsf(m.y-ui.last_pos.y)<=DOUBLE_CLICK_PX;
    ui.last_row=i;ui.last_pos=m;ui.last_press=twice?-1:now; /* a third press starts again */
    if(twice){reset_one(i,now);return;}
    if(inside(m,track_band(i)))begin_drag(i,m,now);
}
static void read_out(double now);
bool tree_ui_update(Vector2 mouse,bool blocked){
    double now=UI_TIME();
    if(ui.dirty&&now-ui.changed_at>=SAVE_AFTER_S)save(now);
    read_out(now);
    bool pressed=UI_PRESSED(MOUSE_BUTTON_LEFT),down=UI_DOWN(MOUSE_BUTTON_LEFT);
    ui.blocked=blocked;
    if(ui.drag!=DRAG_NONE){ /* a press that began here: the panel's until released, wherever the pointer goes */
        if(!down){ui.drag=DRAG_NONE;ui.drag_index=-1;return true;} /* the release is the panel's too */
        if(ui.drag==DRAG_SLIDER)drag_to(mouse,now);
        return true;
    }
    if(blocked){ui.wheel_row=-1;return false;}
    bool over_panel=shown()&&inside(mouse,panel_rect()),over_button=ui.visible&&!over_panel&&inside(mouse,ui.button);
    if(pressed&&over_button){ui.open=!ui.open;ui.drag=DRAG_CAPTURE;ui.wheel_row=-1;return true;}
    if(!over_panel){ui.wheel_row=-1;return over_button;}
    int row=row_at(mouse);
    if(row!=ui.wheel_row){ui.wheel_row=row;ui.wheel_acc=0;}
    float wheel=UI_WHEEL();
    if(row>=0&&wheel!=0){ /* whole notches; a touchpad's small steps add up */
        ui.wheel_acc+=wheel;int notches=(int)ui.wheel_acc;ui.wheel_acc-=notches;
        if(notches){TreeDetailSlider s=tree_detail_slider(row);set_value(row,nudged(&s,notches),now);}
    }
    if(pressed)press_panel(mouse,now);
    return true;
}
bool tree_ui_escape(void){
    if(!shown())return false;
    ui.open=false;
    if(ui.drag!=DRAG_NONE)ui.drag=DRAG_CAPTURE; /* a button still held stays the panel's until released */
    return true;
}
void tree_ui_set_button(Rectangle where,bool visible){
    ui.button=where;ui.visible=visible;
    if(!visible&&ui.open){ui.open=false;if(ui.drag!=DRAG_NONE)ui.drag=DRAG_CAPTURE;}
}
bool tree_ui_open(void){return shown();}
void tree_ui_set_open(bool open){ui.open=open;}
void tree_ui_init(Font body,Font code){ui.body=body;ui.code=code;ui.fonts=true;}

/* ---- the read-out ---- */
/* Sampled every update while the panel shows: the figures change every STATS_PERIOD_S so
 * they can be read (at once while a slider moves); the milliseconds are means over that
 * time; the frame time is measured between updates (main.c calls this once a frame). */
static void read_out(double now){
    double dt=ui.last_update>=0?now-ui.last_update:0;ui.last_update=now;
    if(!shown()){
        if(ui.have_shown)memset(ui.ring_t,0,sizeof(ui.ring_t)); /* the next opening measures afresh */
        ui.have_shown=false;ui.ms_sum=0;ui.ms_n=0;ui.frame_ms=ui.worst_ms=0;return;
    }
    TreeDetailStats s=tree_detail_stats();
    ui.ms_sum+=s.cpu_ms;ui.ms_n++;
    if(dt>0&&dt<1){ui.ring_dt[ui.ring_i]=(float)dt;ui.ring_t[ui.ring_i]=now;ui.ring_i=(ui.ring_i+1)%256;}
    if(ui.have_shown&&!ui.stats_due&&now-ui.shown_at<STATS_PERIOD_S&&!(ui.frame_ms<=0&&dt>0))return; /* the frame time as soon as there is one */
    float worst=0;double sum=0;int n=0;
    for(int k=0;k<256;k++)if(ui.ring_t[k]>0&&now-ui.ring_t[k]<=1.0){worst=fmaxf(worst,ui.ring_dt[k]);sum+=ui.ring_dt[k];n++;}
    ui.shown=s;ui.shown_ms=(float)(ui.ms_sum/ui.ms_n);
    ui.shown_asked=count()?tree_detail_slider(0).value:0; /* read before this frame's input moves it */
    if(n){ui.frame_ms=(float)(1000*sum/n);ui.worst_ms=1000*worst;}
    ui.ms_sum=0;ui.ms_n=0;ui.shown_at=now;ui.have_shown=true;ui.stats_due=false;
}

/* ---- drawing (canvas coordinates, in the canvas pass) ---- */
static Vector2 measure(const char *s,float size){return MeasureTextEx(ui.code,s,size*1.38f,.5f);}
static void text(const char *s,float x,float y,float size,Color c){DrawTextEx(ui.code,s,(Vector2){x,y},size*1.38f,.5f,c);}
static void text_right(const char *s,float right,float y,float size,Color c){text(s,right-measure(s,size).x,y,size,c);}
static void text_centred(const char *s,Rectangle r,float size,Color c){Vector2 m=measure(s,size);text(s,r.x+(r.width-m.x)/2,r.y+(r.height-m.y)/2,size,c);}
static Color fade(Color c,float a){c.a=(unsigned char)(c.a*a);return c;}
static void chip(Rectangle r,const char *label,bool active,Vector2 mouse,float size){
    bool over=!ui.blocked&&ui.drag==DRAG_NONE&&inside(mouse,r);
    DrawRectangleRec(r,active?chip_on:over?chip_over:chip_off);
    DrawRectangleLinesEx(r,active?2:1,active?mint:over?fade(mint,.7f):outline);
    text_centred(label,r,size,active?mint:over?ink:fade(ink,.88f));
}
void tree_ui_draw_button(Vector2 mouse,bool idle){
    if(!ui.fonts)return;
    Rectangle r=ui.button;bool open=!idle&&shown(),over=!idle&&!ui.blocked&&inside(mouse,r);
    DrawRectangleRec(r,open?chip_on:over?chip_over:chip_off);
    DrawRectangleLinesEx(r,1,open?mint:outline);
    text_centred("DETAIL",r,15,open?mint:ink);
    if(changed_count())DrawCircleV((Vector2){r.x+r.width-9,r.y+9},4.5f,gold); /* some slider is off its default */
}
/* The help in the body font on up to `lines` lines, broken between words: at px, else
 * smaller down to HELP_MIN_PX, where the last line is cut short with "..." if even that
 * is not enough. Laid out once per slider and kept (measuring every frame would cost
 * milliseconds); drawn from the cache. */
#define HELP_LINES 2
typedef struct { const char *help;char key[200];float width,px;int lines; float size;int count;char text[HELP_LINES][160]; } HelpLayout;
static HelpLayout help_cache[TREE_DETAIL_SLIDERS];
static float body_width(const char *s,size_t n,float px){
    char b[192];if(n>=sizeof(b))n=sizeof(b)-1;memcpy(b,s,n);b[n]=0;return MeasureTextEx(ui.body,b,px,.5f).x;
}
/* How many characters of s go on a line: up to the last word that fits, else (one long
 * word) as many characters as fit. */
static size_t fit(const char *s,float width,float px){
    size_t n=strlen(s);if(body_width(s,n,px)<=width)return n;
    size_t word=0,i=1;
    for(;i<n&&body_width(s,i,px)<=width;i++)if(s[i]==' ')word=i;
    return word?word:i-1>0?i-1:1;
}
static const HelpLayout *help_layout(int index,const char *help,float width,float px,int lines){
    HelpLayout *h=&help_cache[index<0?0:index%TREE_DETAIL_SLIDERS];
    if(h->help==help&&h->width==width&&h->px==px&&h->lines==lines&&(!help||!strncmp(h->key,help,sizeof(h->key)-1)))return h;
    *h=(HelpLayout){.help=help,.width=width,.px=px,.lines=lines};
    if(!help||!*help)return h;
    snprintf(h->key,sizeof(h->key),"%s",help); /* the text too: a renderer may reuse a buffer */
    if(lines>HELP_LINES)lines=HELP_LINES;
    for(float size=px;size>=HELP_MIN_PX;size-=1){
        const char *p=help;int used=0;
        while(*p&&used<lines){
            while(*p==' ')p++;
            if(!*p)break;
            size_t n=fit(p,width,size);if(n>=sizeof(h->text[0]))n=sizeof(h->text[0])-1;
            memcpy(h->text[used],p,n);h->text[used][n]=0;used++;p+=n;
        }
        while(*p==' ')p++;
        h->size=size;h->count=used;
        if(!*p)return h;               /* all of it fits at this size */
        if(size-1>=HELP_MIN_PX)continue;
        /* the smallest size and still too long: the last line ends in "..." */
        char *last=h->text[used-1],tried[sizeof(h->text[0])]="...";
        for(size_t n=strlen(last);n>0;n--){
            if(n>sizeof(tried)-4)n=sizeof(tried)-4;
            memcpy(tried,last,n);memcpy(tried+n,"...",4);
            if(body_width(tried,strlen(tried),size)<=width)break;
        }
        memcpy(last,tried,strlen(tried)+1);
        return h;
    }
    return h;
}
static void help_block(int index,const char *help,float x,float y,float width,float px,int lines,Color c){
    const HelpLayout *h=help_layout(index,help,width,px,lines);
    for(int k=0;k<h->count;k++)DrawTextEx(ui.body,h->text[k],(Vector2){x,y+k*(px+1)+(px-h->size)/2},h->size,.5f,c);
}
/* The scale under a track: a log slider's doublings when its ends are a power of two apart
 * (1 2 4 .. 64), else 1-2-5 steps (20 50 100 .. 2000); a linear slider's whole numbers or
 * round steps. Labels where they fit; the ends always. */
static int scale_marks(const TreeDetailSlider *s,float *mark,int most){
    int n=0;
    if(ratio_scale(s)){
        float doublings=log2f(s->max/s->min);
        if(fabsf(doublings-roundf(doublings))<.01f&&doublings<=12){for(int k=0;k<=(int)roundf(doublings)&&n<most;k++)mark[n++]=s->min*powf(2,(float)k);}
        else for(int e=(int)floorf(log10f(s->min));e<=(int)ceilf(log10f(s->max))&&n<most;e++){
            static const float steps[3]={1,2,5};
            for(int k=0;k<3&&n<most;k++){float v=steps[k]*powf(10,(float)e);if(v>=s->min*.999f&&v<=s->max*1.001f)mark[n++]=v;}
        }
    }else{
        float range=s->max-s->min,step=1;
        if(digits(s)>0||range>24){static const float nice[3]={1,2,5};step=0;
            for(int e=-6;e<=9&&!step;e++)for(int k=0;k<3&&!step;k++){float c=nice[k]*powf(10,(float)e);if(range/c<=10)step=c;}}
        if(step<=0)step=range;
        for(float v=ceilf(s->min/step-1e-4f)*step;v<=s->max+step*1e-4f&&n<most;v+=step)mark[n++]=v;
    }
    return n;
}
static void draw_scale(int i,const TreeDetailSlider *s,bool labels){
    Rectangle tr=track_rect(i);float mark[48];int n=scale_marks(s,mark,48);
    for(int k=0;k<n;k++){ /* tick marks across the track */
        float x=tr.x+to_t(s,mark[k])*tr.width;
        DrawRectangleRec((Rectangle){roundf(x)-1,tr.y+2,2,tr.height-4},tick);
    }
    if(!labels)return;
    char lo[32],hi[32];compact(s,s->min,lo,sizeof(lo));compact(s,s->max,hi,sizeof(hi));
    float y=tr.y+tr.height+5,right_end=tr.x+tr.width+4,hi_left=right_end-measure(hi,S_SMALL).x;
    text(lo,tr.x-4,y,S_SMALL,muted);text(hi,hi_left,y,S_SMALL,muted);
    float taken=tr.x-4+measure(lo,S_SMALL).x;
    for(int k=0;k<n;k++){
        char label[32];compact(s,mark[k],label,sizeof(label));
        float w=measure(label,S_SMALL).x,x=tr.x+to_t(s,mark[k])*tr.width-w/2;
        if(x<taken+14||x+w>hi_left-14)continue; /* would touch a label already there, or the end's */
        text(label,x,y,S_SMALL,fade(muted,.85f));taken=x+w;
    }
}
/* The renderer used a coarser DETAIL than slider 0 asks (its budget raised it): slider 0 is
 * the distance rule in pixels and the last frame's threshold is above it. */
static bool detail_raised(float *used){
    if(!count()||!ui.have_shown||ui.shown.edges_loaded<=0)return false;
    TreeDetailSlider d=tree_detail_slider(0);
    /* against the value that frame asked for, not the slider now: dragging DETAIL left is not the budget */
    if(!d.unit||strcmp(d.unit,"px")||!(ui.shown.detail_px>ui.shown_asked*1.02f+.01f))return false;
    if(used)*used=ui.shown.detail_px;
    return true;
}
static void draw_slider(int i,Vector2 mouse){
    Layout l=layout();RowGeom g=row_geom(&l);TreeDetailSlider s=tree_detail_slider(i);
    Rectangle row=row_rect(i),tr=track_rect(i);
    bool active=ui.drag==DRAG_SLIDER&&ui.drag_index==i,idle=ui.drag==DRAG_NONE&&!ui.blocked;
    bool hot=idle&&inside(mouse,row),changed=!at_default(&s);
    if(active||hot)DrawRectangleRec((Rectangle){row.x+1,row.y,row.width-2,row.height},row_over);
    /* NAME at the left; the value (gold while off its default) and the unit at the right */
    float right=row.x+row.width-16;
    text(s.name?s.name:"?",row.x+16,row.y+g.name_y,S_NAME,active?gold:mint);
    char value[32];format_value(&s,s.value,value,sizeof(value));
    float unit_w=s.unit&&*s.unit?measure(s.unit,S_UNIT).x+8:0;
    if(unit_w)text(s.unit,right-unit_w+8,row.y+g.unit_y,S_UNIT,muted);
    text_right(value,right-unit_w,row.y+g.value_y,S_VALUE,changed?gold:ink);
    /* the track: the part up to the knob lit, the scale, the default marked above it */
    float t=to_t(&s,s.value),x=tr.x+t*tr.width;
    DrawRectangleRec(tr,well);
    DrawRectangleRec((Rectangle){tr.x,tr.y,x-tr.x,tr.height},fade(mint,active?.62f:.42f));
    float used;
    if(i==0&&detail_raised(&used)){ /* how far the budget pushed DETAIL this frame: from the knob to the value used */
        float u=tr.x+to_t(&s,used)*tr.width;
        DrawRectangleRec((Rectangle){x,tr.y,fmaxf(u-x,2),tr.height},fade(gold,.55f));
        DrawRectangleRec((Rectangle){roundf(u)-1,tr.y-4,3,tr.height+8},gold);
    }
    draw_scale(i,&s,g.labels);
    DrawRectangleLinesEx(tr,1,outline);
    float d=tr.x+to_t(&s,s.initial)*tr.width,dy=tr.y-3,dh=g.labels?8:6;
    DrawTriangle((Vector2){d,dy},(Vector2){d+dh*.75f,dy-dh},(Vector2){d-dh*.75f,dy-dh},changed?ink:fade(muted,.9f)); /* the default: where RESET goes */
    /* the knob */
    Rectangle k=knob_rect(i,t);bool grab=idle&&inside(mouse,(Rectangle){k.x-8,k.y-8,k.width+16,k.height+16});
    DrawRectangleRounded((Rectangle){k.x-2,k.y-2,k.width+4,k.height+4},.35f,6,well);
    DrawRectangleRounded(k,.35f,6,active?gold:grab||hot?mint:ink);
    DrawRectangleRec((Rectangle){roundf(x)-1,k.y+8,2,k.height-16},fade(well,.8f));
    help_block(i,s.help,row.x+16,row.y+g.help_y,row.width-32,g.help_px,g.help_lines,active||hot?ink:muted);
}
/* 1234567 -> "1,234,567" */
static void grouped(long v,char *out,size_t size){
    char digits_text[32];snprintf(digits_text,sizeof(digits_text),"%ld",v<0?-v:v);
    size_t n=strlen(digits_text),o=0;if(v<0&&o+1<size)out[o++]='-';
    for(size_t k=0;k<n&&o+2<size;k++){out[o++]=digits_text[k];if((n-k-1)%3==0&&k+1<n)out[o++]=',';}
    out[o]=0;
}
/* "LABEL value" with the label in small muted letters on the value's line */
static float stat_pair(const char *label,const char *value,float x,float y,Color colour){
    text(label,x,y+4,S_LABEL,muted);float vx=x+measure(label,S_LABEL).x+10;text(value,vx,y,S_STAT,colour);
    return vx+measure(value,S_STAT).x;
}
static void draw_read_out(Rectangle area){
    float x=area.x+16,y=area.y,right=area.x+area.width-16;
    DrawRectangleRec((Rectangle){area.x+12,y,area.width-24,1},outline);
    text("LAST TREE FRAME",x,y+9,S_SMALL,muted);
    if(!ui.have_shown||ui.shown.edges_loaded<=0){
        text("No figures from the renderer: no tree",x,y+36,S_STAT,muted);
        text("drawn yet, or its level of detail is off.",x,y+64,S_STAT,muted);return;
    }
    const TreeDetailStats *s=&ui.shown;
    if(s->mode==2||s->mode==3){ /* MAX_EDGES: lines drawn of those in view, what MAX_EDGES allows of all loaded, where the cut is (3: thinned by coverage) */
        char drawn[32],view[32],total[32],budget[32],line[128];
        grouped(s->edges_drawn,drawn,sizeof(drawn));grouped(s->edges_in_view,view,sizeof(view));
        grouped(s->edges_loaded,total,sizeof(total));grouped(s->edges_budget,budget,sizeof(budget));
        snprintf(line,sizeof(line),"MAX %s OF %s LOADED",budget,total);text_right(line,right,y+9,S_SMALL,muted);
        snprintf(line,sizeof(line),"%s of %s in view",drawn,view);stat_pair("EDGES",line,x,y+31,ink);
        float share=s->edges_in_view>0?(float)s->edges_drawn/(float)s->edges_in_view:1;share=clampf(share,0,1);
        bool cut=s->mode==3?s->edges_drawn<s->edges_in_view:s->cut_share<.999f; /* (the bar turns gold while lines are left out) */
        snprintf(line,sizeof(line),"%.0f%%",100*share);text_right(line,right,y+35,S_LABEL,muted);
        Rectangle bar={x,y+60,right-x,6};DrawRectangleRec(bar,well);
        DrawRectangleRec((Rectangle){bar.x,bar.y,bar.width*share,bar.height},cut?gold:fade(mint,.7f));
        float col=area.x+284;
        snprintf(line,sizeof(line),"%d",s->deepest_ply);stat_pair("DEEPEST PLY",line,x,y+74,ink);
        if(s->mode==3){bool thinned=s->edges_drawn<s->edges_in_view;stat_pair("THINNED",thinned?"WHERE DENSE":"NONE",col,y+74,thinned?gold:ink);}
        else{
            if(cut)snprintf(line,sizeof(line),"%.0f%% INTO VIEW",100*s->cut_share);else snprintf(line,sizeof(line),"NONE");
            stat_pair("CUT",line,col,y+74,cut?gold:ink);
        }
        snprintf(line,sizeof(line),"%.2f ms",ui.shown_ms);stat_pair("PLAN",line,x,y+101,ink);
        if(ui.frame_ms>0){
            snprintf(line,sizeof(line),"%.0f",1000/ui.frame_ms);float end=stat_pair("FPS",line,col,y+101,ink);
            snprintf(line,sizeof(line),ui.worst_ms<99.95f?"%.1f ms":"%.0f ms",ui.worst_ms);
            stat_pair("WORST",line,end+16,y+101,ui.worst_ms>1.5f*ui.frame_ms?gold:ink);
        }
        return;
    }
    /* The budget raised the detail threshold above slider 0's (the distance rule's) value. */
    bool raised=detail_raised(NULL);
    if(raised)text_right("THE BUDGET RAISED THE DETAIL",right,y+9,S_SMALL,gold);
    char drawn[32],loaded[32],line[96];grouped(s->edges_drawn,drawn,sizeof(drawn));grouped(s->edges_loaded,loaded,sizeof(loaded));
    snprintf(line,sizeof(line),"%s of %s",drawn,loaded);stat_pair("EDGES",line,x,y+31,ink);
    float share=s->edges_loaded>0?(float)s->edges_drawn/(float)s->edges_loaded:0;share=clampf(share,0,1);
    snprintf(line,sizeof(line),"%.0f%%",100*share);text_right(line,right,y+35,S_LABEL,muted);
    Rectangle bar={x,y+60,right-x,6};DrawRectangleRec(bar,well);
    DrawRectangleRec((Rectangle){bar.x,bar.y,bar.width*share,bar.height},raised?gold:fade(mint,.7f));
    float col=area.x+284;
    snprintf(line,sizeof(line),"%d",s->deepest_ply);stat_pair("DEEPEST PLY",line,x,y+74,ink);
    snprintf(line,sizeof(line),"%.1f px",s->detail_px);stat_pair("DETAIL USED",line,col,y+74,raised?gold:ink);
    snprintf(line,sizeof(line),"%.2f ms",ui.shown_ms);stat_pair("LOD PLAN",line,x,y+101,ink);
    if(ui.frame_ms>0){ /* over the last second: frames a second, and the longest frame (gold: a hitch, half again the mean) */
        snprintf(line,sizeof(line),"%.0f",1000/ui.frame_ms);float end=stat_pair("FPS",line,col,y+101,ink);
        snprintf(line,sizeof(line),ui.worst_ms<99.95f?"%.1f ms":"%.0f ms",ui.worst_ms);
        stat_pair("WORST",line,end+16,y+101,ui.worst_ms>1.5f*ui.frame_ms?gold:ink);
    }
}
void tree_ui_draw_panel(Vector2 mouse){
    if(!ui.fonts||!shown())return;
    Layout l=layout();Rectangle p=panel_rect();
    DrawRectangleRec(p,panel_bg);
    DrawRectangleRec((Rectangle){p.x,p.y,p.width,TITLE_H},title_bar);
    DrawRectangleLinesEx(p,1,outline);DrawRectangleRec((Rectangle){p.x,p.y+TITLE_H,p.width,1},outline);
    text("TREE DETAIL",p.x+16,p.y+(TITLE_H-measure("TREE DETAIL",S_TITLE).y)/2,S_TITLE,mint);
    int changed=changed_count();char note[48];
    if(changed)snprintf(note,sizeof(note),"%d OFF DEFAULT",changed);else snprintf(note,sizeof(note),"ALL AT DEFAULT");
    text_right(note,close_rect().x-14,p.y+(TITLE_H-measure(note,S_SMALL).y)/2,S_SMALL,changed?gold:muted);
    chip(close_rect(),"X",false,mouse,S_TITLE);
    text("DRAG OR WHEEL  SHIFT: FINE  DOUBLE-CLICK: DEFAULT",p.x+16,p.y+TITLE_H+6,S_SMALL,muted);
    if(!l.n)text("The renderer offers no sliders.",p.x+16,p.y+TITLE_H+NOTE_H+10,S_STAT,muted);
    for(int i=0;i<l.n;i++)draw_slider(i,mouse);
    Rectangle r=reset_row();
    chip(reset_all_rect(),"RESET ALL",false,mouse,15);
    double now=UI_TIME();const char *state;Color colour=muted;char saved[600];
    if(ui.save_failed){snprintf(saved,sizeof(saved),"COULD NOT SAVE %s",ui.path);state=saved;colour=gold;}
    else if(ui.dirty){state="SAVES IN A MOMENT";colour=fade(gold,.8f);}
    else if(now-ui.saved_at<4){snprintf(saved,sizeof(saved),"SAVED IN %s",ui.path);state=saved;colour=mint;}
    else{snprintf(saved,sizeof(saved),"KEPT IN %s",ui.path);state=saved;}
    /* a long path of one's own: the file's name only, then just the word */
    float sx=reset_all_rect().x+reset_all_rect().width+18,room=r.x+r.width-16-sx;
    if(measure(state,S_LABEL).x>room){const char *base=strrchr(ui.path,'/');base=base?base+1:ui.path;
        snprintf(saved,sizeof(saved),"%s %s",ui.save_failed?"COULD NOT SAVE":ui.dirty?"SAVES IN A MOMENT":now-ui.saved_at<4?"SAVED IN":"KEPT IN",base);state=saved;}
    if(measure(state,S_LABEL).x>room)state=ui.save_failed?"NOT SAVED":ui.dirty?"SAVING":now-ui.saved_at<4?"SAVED":"KEPT";
    text(state,sx,r.y+6+(42-measure(state,S_LABEL).y)/2,S_LABEL,colour);
    draw_read_out((Rectangle){p.x,r.y+RESET_H,p.width,STATS_H});
}

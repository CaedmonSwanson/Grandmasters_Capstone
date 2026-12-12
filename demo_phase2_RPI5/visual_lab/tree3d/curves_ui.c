// The CURVES tool (curves_ui.h). A button (the header's, or the interlude bar's; the talk
// labels it COLOR with curves_ui_set_button_label) opens a window over the right half of the
// screen with two pages:
//   CURVES       the master/red/green/blue output curves of either CRT and the VGA
//                adapter boards (SWAP BOARDS);
//   COLOR TESTS  the earlier demo's make color tests (test_patterns.h) on both CRTs.
// The curves live in visual_lab/output_control.c, which applies them, sends the other
// display's over the link and saves them; this file edits a copy and hands every change
// back at once. A test starts with lab_output_set_test; main.c shows it until Esc.
#include "curves_ui.h"
#include "../output_control.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* This file reads raylib's own input. Renderer sources are compiled with
 * lab_input_redirect.h force-included; its renames must not apply here,
 * because main.c hides the shim's mouse and keys from the presentation on the
 * frames this tool owns them. */
#undef IsMouseButtonPressed
#undef IsMouseButtonDown
#undef IsMouseButtonReleased
#undef GetMouseWheelMove
#undef IsKeyPressed
#undef IsKeyDown
#undef lab_display_mouse
#undef lab_display_delta
/* raylib.h was read with those renames in force, so its own declarations of
 * these became the shim's; declare raylib's again. */
bool IsMouseButtonPressed(int button);
bool IsMouseButtonDown(int button);
bool IsKeyPressed(int key);
float GetMouseWheelMove(void);
#ifdef CURVES_UI_TEST /* the development harness scripts the input */
bool curves_test_button_pressed(int button);
bool curves_test_button_down(int button);
bool curves_test_key_pressed(int key);
float curves_test_wheel(void);
#define UI_PRESSED curves_test_button_pressed
#define UI_DOWN curves_test_button_down
#define UI_KEY curves_test_key_pressed
#define UI_KEY_REPEAT curves_test_key_pressed
#define UI_WHEEL curves_test_wheel
#else
#define UI_PRESSED IsMouseButtonPressed
#define UI_DOWN IsMouseButtonDown
#define UI_KEY IsKeyPressed
#define UI_KEY_REPEAT(k) (IsKeyPressed(k)||IsKeyPressedRepeat(k))
#define UI_WHEEL GetMouseWheelMove
#endif

/* Canvas layout: the window is the right half of the screen above the footer (the
 * time bar and its buttons stay usable). Everything inside it is placed relative to
 * its corner. Text sizes are the code font's, drawn at size*1.38 px as main.c does. */
#define WIN_X 800
#define WIN_Y 0
#define WIN_W 800
#define WIN_H 1126
#define S_TITLE 18
#define S_LABEL 16
#define S_BODY 15
#define S_NOTE 14
#define S_SMALL 12
#define BAR_H 72        /* title bar: the two pages and close */
#define ROW_NOTE 82     /* what just happened / the keys */
#define ROW_H 48
#define ROW_VGA 116     /* CURVES page rows, window-local */
#define ROW_CRT 176
#define ROW_CH 236
#define G_X 96          /* the graph */
#define G_Y 316
#define G_S 560
#define ROW_READ 934    /* the read-out under the graph */
#define CHIP_X 80       /* mode chips: 8 per row */
#define CHIP_STEP 88
#define CHIP_W 82
#define ROW_IN 988
#define ROW_OUT 1034
#define ROW_BOTTOM 1080
#define GRAB 20         /* how near a point (canvas pixels) a press takes it */
#define T_HEAD 116      /* COLOR TESTS page rows */
#define T_PATTERN 156
#define T_PATTERN_H 80
#define T_PATTERN_STEP 90
#define ROW_CHANNEL 432
#define ROW_SOLID 512
#define ROW_FIELDS 554
#define ROW_PRESETS 644
#define ROW_SHOW 704
#define ROW_HELP 806
_Static_assert(WIN_W<=CURVES_UI_MAX_W&&WIN_H<=CURVES_UI_MAX_H,"the CURVES window must fit main.c's overlay target");

static const Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255},cyan={104,220,238,255};
static const Color panel={5,18,13,255},title_bar={9,25,19,255},outline={33,66,49,255},graph_bg={2,8,6,255},grid={22,44,33,255};
static const Color chip_on={24,65,45,255},chip_over={19,42,32,255},chip_off={9,25,19,255};
static const Color curve_colour[LAB_CURVE_COUNT]={{230,240,234,255},{255,96,96,255},{96,240,120,255},{110,150,255,255}};
static const char *const tab_names[LAB_CURVE_COUNT]={"RGB","R","G","B"};
static const char *const mode_labels[LAB_SEG_COUNT]={"SMOOTH","LINEAR","EASE","QUAD","BEZIER","STEP","WAVE","BOUNCE"};
static const int pattern_kinds[3]={LAB_TEST_RAMP,LAB_TEST_SWEEP,LAB_TEST_BARS};
static const char *const pattern_notes[3]={
    "0,1,2 ... 63 on each pixel column, repeating   make color_ramp",
    "0,1,0,2 ... 0,63 on each pixel column          make color_sweep",
    "8 bars, 64 grey steps, grid, border, motion    make color_bars"};
static const char *const channel_names[5]={"CYCLE","RED","GREEN","BLUE","ALL"}; /* LAB_TEST_CYCLE.. LAB_TEST_ALL */
static const struct {const char *name;int level[3];} presets[]={
    {"BLACK",{0,0,0}},{"WHITE",{63,63,63}},{"HALF",{32,32,32}},{"RED",{63,0,0}},{"GREEN",{0,63,0}},{"BLUE",{0,0,63}}};
enum { PRESETS=sizeof(presets)/sizeof(presets[0]) };

enum { PAGE_CURVES, PAGE_TESTS };
enum { DRAG_NONE, DRAG_CAPTURE, DRAG_POINT, DRAG_HANDLE_IN, DRAG_HANDLE_OUT };
static struct {
    Font body,code;
    bool open,button_visible;Rectangle button;
    int page,target,tab,selected,drag,drag_index;
    Vector2 grab;               /* point minus pointer where a point drag began (curve units) */
    int overlay_kind;           /* what the last curves_ui_overlay_rect chose: 0 none, 1 window, 2 button */
    float ox,oy;                /* drawing offset: the overlay target's corner in canvas coordinates */
    /* Identity of each target's curves, recomputed only when they change (4 x 256 evaluations). */
    struct { LabCurves seen; bool valid,all,channel[LAB_CURVE_COUNT]; } id[2];
    /* COLOR TESTS: the solid colour's levels, the box that has the keyboard (-1 none) */
    int level[3],focus,test_channel;bool typed;
    LabTest last;bool have_last;
    char label[24];float label_size; /* the button's label: the old show's CURVES at 15, the talk's COLOR at 16 */
} ui={.button={700,28,92,42},.button_visible=true,.selected=-1,.drag_index=-1,.level={0,63,0},.focus=-1,.test_channel=LAB_TEST_CYCLE,
      .label="CURVES",.label_size=15};

/* ---- geometry ---- */
static Rectangle win_rect(void){return (Rectangle){WIN_X,WIN_Y,WIN_W,WIN_H};}
static Rectangle local(float x,float y,float w,float h){return (Rectangle){WIN_X+x,WIN_Y+y,w,h};}
static Rectangle page_rect(int p){return p==PAGE_CURVES?local(16,12,180,48):local(206,12,270,48);}
static Rectangle close_rect(void){return local(WIN_W-76,12,60,48);}
static Rectangle swap_rect(void){return local(WIN_W-236,ROW_VGA,220,ROW_H);}
static Rectangle target_rect(int t){return t?local(234,ROW_CRT,lab_output_peer_linked()?170:300,ROW_H):local(84,ROW_CRT,140,ROW_H);}
static Rectangle bypass_rect(void){return local(WIN_W-206,ROW_CRT,190,ROW_H);}
static Rectangle tab_rect(int i){return i==0?local(84,ROW_CH,110,ROW_H):local(204+(i-1)*80,ROW_CH,70,ROW_H);}
static Rectangle graph_rect(void){return local(G_X,G_Y,G_S,G_S);}
static Rectangle chip_rect(bool out,int mode){return local(CHIP_X+mode*CHIP_STEP,out?ROW_OUT:ROW_IN,CHIP_W,40);}
static Rectangle reset_channel_rect(void){return local(16,ROW_BOTTOM,180,40);}
static Rectangle reset_all_rect(void){return local(206,ROW_BOTTOM,190,40);}
static Rectangle copy_rect(void){return local(406,ROW_BOTTOM,270,40);}
static Rectangle pattern_rect(int i){return local(16,T_PATTERN+i*T_PATTERN_STEP,WIN_W-32,T_PATTERN_H);}
static Rectangle channel_rect(int c){ /* c: LAB_TEST_CYCLE..LAB_TEST_ALL */
    static const float x[5]={150,310,420,550,670},w[5]={150,100,120,110,100};
    return local(x[c+1],ROW_CHANNEL,w[c+1],ROW_H);
}
static Rectangle minus_rect(int c){return local(16+c*256+34,ROW_FIELDS,52,76);}
static Rectangle field_rect(int c){return local(16+c*256+92,ROW_FIELDS,108,76);}
static Rectangle plus_rect(int c){return local(16+c*256+206,ROW_FIELDS,46,76);}
static Rectangle preset_rect(int i){return local(16+i*128,ROW_PRESETS,118,44);}
static Rectangle show_rect(void){return local(16,ROW_SHOW,520,76);}
static Rectangle swatch_rect(void){return local(552,ROW_SHOW,232,76);}
static Vector2 to_screen(float x,float y){return (Vector2){WIN_X+G_X+x*G_S,WIN_Y+G_Y+(1-y)*G_S};}
static Vector2 to_curve(Vector2 m){return (Vector2){(m.x-(WIN_X+G_X))/G_S,1-(m.y-(WIN_Y+G_Y))/G_S};}
static bool inside(Vector2 m,Rectangle r){return m.x>=r.x&&m.y>=r.y&&m.x<r.x+r.width&&m.y<r.y+r.height;}
static float distance(Vector2 a,Vector2 b){return hypotf(a.x-b.x,a.y-b.y);}
static float clamp01(float v){return v<0?0:v>1?1:v;}

/* ---- the curves being edited ---- */
static void refresh_identity(int t){
    const LabCurves *c=lab_output_curves(t);
    if(ui.id[t].valid&&lab_curves_equal(&ui.id[t].seen,c))return;
    ui.id[t].seen=*c;ui.id[t].valid=true;ui.id[t].all=true;
    for(int i=0;i<LAB_CURVE_COUNT;i++){ui.id[t].channel[i]=lab_curve_is_identity(&c->c[i]);ui.id[t].all&=ui.id[t].channel[i];}
}
static bool target_identity(int t){refresh_identity(t);return ui.id[t].all;}
static LabCurves current(void){return *lab_output_curves(ui.target);}
static void commit(const LabCurves *edited){
    if(!lab_curves_equal(edited,lab_output_curves(ui.target)))lab_output_set_curves(ui.target,edited);
}
static int point_at(const LabCurve *c,Vector2 m){
    int best=-1;float best_d=GRAB;
    for(int i=0;i<c->count;i++){float d=distance(m,to_screen(c->p[i].x,c->p[i].y));if(d<best_d){best_d=d;best=i;}}
    return best;
}
/* A BEZIER side's handle as drawn: within the graph, so it can always be reached. */
static Vector2 handle_screen(const LabCurve *c,int i,bool out){
    float dx,dy;lab_curve_handle(c,i,out,&dx,&dy);
    return to_screen(clamp01(c->p[i].x+dx),clamp01(c->p[i].y+dy));
}
static bool handle_at(const LabCurve *c,Vector2 m,int *index,bool *out){
    for(int i=0;i<c->count;i++)for(int s=0;s<2;s++){
        bool side=s==1;
        if((side?c->p[i].out:c->p[i].in)!=LAB_SEG_BEZIER||(side&&i==c->count-1)||(!side&&i==0))continue;
        if(distance(m,handle_screen(c,i,side))<=14){*index=i;*out=side;return true;}
    }
    return false;
}
static void select_none(void){ui.selected=-1;}
static void remove_point(int i){
    LabCurves k=current();
    if(lab_curve_remove(&k.c[ui.tab],i)){commit(&k);if(ui.selected==i)select_none();else if(ui.selected>i)ui.selected--;}
}
/* SWAP BOARDS rests a second after any swap, and while the other Pi has not answered. */
static bool swap_ready(void){
    double age;const char *state=lab_output_swap_state(&age);
    return age>=1.0&&!(!strcmp(state,"sent")&&age<4);
}

/* ---- COLOR TESTS ---- */
static void set_level(int c,int v){ui.level[c]=v<0?0:v>63?63:v;}
static void run_test(int kind){
    LabTest t={.kind=kind,.channel=kind==LAB_TEST_SOLID?0:ui.test_channel,.level={ui.level[0],ui.level[1],ui.level[2]}};
    ui.focus=-1;ui.last=t;ui.have_last=true;
    lab_output_set_test(&t); /* main.c shows it from the next frame, until Esc */
}
/* The box that has the keyboard: digits type a level (a third digit starts again), Up/Down
 * step it, Left/Right/Tab move between boxes, Enter shows the colour. */
static void keys_tests(void){
    if(ui.focus<0)return;
    int *v=&ui.level[ui.focus];
    for(int d=0;d<10;d++)if(UI_KEY(KEY_ZERO+d)||UI_KEY(KEY_KP_0+d)){
        set_level(ui.focus,ui.typed&&*v<10?*v*10+d:d);ui.typed=true;
    }
    if(UI_KEY_REPEAT(KEY_BACKSPACE)){*v/=10;ui.typed=true;}
    if(UI_KEY_REPEAT(KEY_UP)){set_level(ui.focus,*v+1);ui.typed=false;}
    if(UI_KEY_REPEAT(KEY_DOWN)){set_level(ui.focus,*v-1);ui.typed=false;}
    if(UI_KEY(KEY_TAB)||UI_KEY(KEY_RIGHT)){ui.focus=(ui.focus+1)%3;ui.typed=false;}
    else if(UI_KEY(KEY_LEFT)){ui.focus=(ui.focus+2)%3;ui.typed=false;}
    if(UI_KEY(KEY_ENTER)||UI_KEY(KEY_KP_ENTER))run_test(LAB_TEST_SOLID);
}
static void press_tests(Vector2 m){
    for(int i=0;i<3;i++)if(inside(m,pattern_rect(i))){run_test(pattern_kinds[i]);return;}
    for(int c=LAB_TEST_CYCLE;c<=LAB_TEST_ALL;c++)if(inside(m,channel_rect(c))){ui.test_channel=c;return;}
    for(int c=0;c<3;c++){
        if(inside(m,minus_rect(c))){set_level(c,ui.level[c]-1);ui.typed=false;return;}
        if(inside(m,plus_rect(c))){set_level(c,ui.level[c]+1);ui.typed=false;return;}
        if(inside(m,field_rect(c))){ui.focus=c;ui.typed=false;return;}
    }
    for(int i=0;i<PRESETS;i++)if(inside(m,preset_rect(i))){for(int c=0;c<3;c++)ui.level[c]=presets[i].level[c];ui.typed=false;return;}
    if(inside(m,show_rect())||inside(m,swatch_rect())){run_test(LAB_TEST_SOLID);return;}
    ui.focus=-1; /* a click anywhere else in the page: the boxes let go of the keyboard */
}

/* ---- input ---- */
static void drag_to(Vector2 m){
    LabCurves k=current();LabCurve *c=&k.c[ui.tab];int i=ui.drag_index;
    if(i<0||i>=c->count){ui.drag=DRAG_CAPTURE;return;}
    Vector2 v=to_curve(m);LabCurvePoint *p=&c->p[i];
    /* A point goes wherever the pointer takes it, past its neighbours too (the curve re-sorts). */
    if(ui.drag==DRAG_POINT)ui.drag_index=ui.selected=lab_curve_drag(c,i,v.x+ui.grab.x,v.y+ui.grab.y);
    else if(ui.drag==DRAG_HANDLE_OUT){p->out_dx=fminf(1,fmaxf(0,v.x-p->x));p->out_dy=v.y-p->y;}
    else{p->in_dx=fmaxf(-1,fminf(0,v.x-p->x));p->in_dy=v.y-p->y;}
    commit(&k);
}
static void press_graph(Vector2 m){
    LabCurves k=current();LabCurve *c=&k.c[ui.tab];
    int index;bool out;ui.grab=(Vector2){0,0};
    if(handle_at(c,m,&index,&out)){ui.selected=index;ui.drag=out?DRAG_HANDLE_OUT:DRAG_HANDLE_IN;ui.drag_index=index;return;}
    int i=point_at(c,m);
    if(i>=0){ /* keep where on the point it was taken, so it does not jump to the pointer */
        Vector2 v=to_curve(m);ui.grab=(Vector2){c->p[i].x-v.x,c->p[i].y-v.y};
        ui.selected=i;ui.drag=DRAG_POINT;ui.drag_index=i;return;
    }
    if(!inside(m,graph_rect()))return;
    Vector2 v=to_curve(m);
    i=lab_curve_insert(c,v.x,v.y); /* anywhere, a step beside a point already at that input */
    if(i<0){ /* the curve is full: the nearest point comes here instead */
        float best=1e9f;for(int n=0;n<c->count;n++){float d=distance(m,to_screen(c->p[n].x,c->p[n].y));if(d<best){best=d;i=n;}}
        if(i<0)return;
        i=lab_curve_drag(c,i,v.x,v.y);
    }
    commit(&k);ui.selected=i;ui.drag=DRAG_POINT;ui.drag_index=i;
}
static void press_curves(Vector2 m){
    if(inside(m,swap_rect())){if(swap_ready())lab_output_swap_boards();return;}
    for(int t=0;t<2;t++)if(inside(m,target_rect(t))){if(ui.target!=t){ui.target=t;select_none();}return;}
    if(inside(m,bypass_rect())){lab_output_set_bypass(ui.target,!lab_output_bypass(ui.target));return;}
    for(int i=0;i<LAB_CURVE_COUNT;i++)if(inside(m,tab_rect(i))){if(ui.tab!=i){ui.tab=i;select_none();}return;}
    if(inside(m,reset_channel_rect())){LabCurves k=current();lab_curve_identity(&k.c[ui.tab]);commit(&k);select_none();return;}
    if(inside(m,reset_all_rect())){LabCurves k;lab_curves_identity(&k);commit(&k);select_none();return;}
    if(inside(m,copy_rect())){lab_output_set_curves(1-ui.target,lab_output_curves(ui.target));return;}
    LabCurves k=current();LabCurve *c=&k.c[ui.tab];
    if(ui.selected>=0&&ui.selected<c->count)for(int s=0;s<2;s++){
        bool out=s==1;
        if((out&&ui.selected==c->count-1)||(!out&&ui.selected==0))continue; /* an end point has one side */
        for(int mode=0;mode<LAB_SEG_COUNT;mode++)if(inside(m,chip_rect(out,mode))){
            lab_curve_set_mode(c,ui.selected,out,mode);commit(&k);return;
        }
    }
    Rectangle g=graph_rect();g.x-=GRAB;g.y-=GRAB;g.width+=2*GRAB;g.height+=2*GRAB; /* points sit on the graph's edges */
    if(inside(m,g))press_graph(m);
}
static void press_window(Vector2 m){
    ui.drag=DRAG_CAPTURE; /* the press belongs to the tool until the button is released */
    if(inside(m,close_rect())){ui.open=false;ui.focus=-1;return;}
    for(int p=PAGE_CURVES;p<=PAGE_TESTS;p++)if(inside(m,page_rect(p))){if(ui.page!=p){ui.page=p;ui.focus=-1;select_none();}return;}
    if(ui.page==PAGE_TESTS)press_tests(m);else press_curves(m);
}
bool curves_ui_update(Vector2 mouse){
    bool pressed=UI_PRESSED(MOUSE_BUTTON_LEFT),down=UI_DOWN(MOUSE_BUTTON_LEFT),right=UI_PRESSED(MOUSE_BUTTON_RIGHT);
    bool over_window=ui.open&&inside(mouse,win_rect()),over_button=ui.button_visible&&!over_window&&inside(mouse,ui.button);
    if(ui.drag!=DRAG_NONE){
        if(!down){ui.drag=DRAG_NONE;ui.drag_index=-1;return true;} /* the release is the tool's too */
        if(ui.drag!=DRAG_CAPTURE)drag_to(mouse);
        return true;
    }
    if(pressed&&over_button){ui.open=!ui.open;ui.focus=-1;ui.drag=DRAG_CAPTURE;return true;}
    if(!ui.open)return over_button;
    if(ui.page==PAGE_TESTS)keys_tests();
    else{
        const LabCurve *c=&lab_output_curves(ui.target)->c[ui.tab];
        if(ui.selected>=c->count)select_none();
        if(ui.selected>=0&&c->count>2&&(UI_KEY(KEY_DELETE)||UI_KEY(KEY_BACKSPACE)))remove_point(ui.selected);
    }
    if(!over_window){if(pressed||right)ui.focus=-1;return over_button;}
    if(ui.page==PAGE_TESTS){ /* the wheel over a box steps its level */
        float wheel=UI_WHEEL();
        if(wheel!=0)for(int c=0;c<3;c++)if(inside(mouse,field_rect(c))){set_level(c,ui.level[c]+(wheel>0?1:-1));ui.typed=false;}
    }else if(right){
        const LabCurve *c=&lab_output_curves(ui.target)->c[ui.tab];
        int i=point_at(c,mouse);if(i>=0&&c->count>2)remove_point(i);
        return true;
    }
    if(pressed)press_window(mouse);
    return true;
}
bool curves_ui_escape(void){
    if(!ui.open)return false;
    if(ui.focus>=0){ui.focus=-1;return true;} /* first the number box lets go of the keyboard */
    ui.open=false;select_none();ui.drag_index=-1;
    if(ui.drag!=DRAG_NONE)ui.drag=DRAG_CAPTURE; /* a button still held stays the tool's until released */
    return true;
}
void curves_ui_set_open(bool open){
    if(open==ui.open)return;
    ui.open=open;ui.focus=-1; /* as the button: a fresh window with no box holding the keyboard */
    if(!open){select_none();ui.drag_index=-1;} /* as Esc closes it */
}
bool curves_ui_wants_keys(void){return ui.open&&ui.page==PAGE_TESTS&&ui.focus>=0;}
void curves_ui_set_button(Rectangle where,bool visible){ui.button=where;ui.button_visible=visible;}
void curves_ui_set_button_label(const char *label,float size){
    snprintf(ui.label,sizeof(ui.label),"%s",label&&*label?label:"CURVES");
    ui.label_size=size>0?size:15;
}
Rectangle curves_ui_button_rect(void){return ui.button;}
bool curves_ui_open(void){return ui.open;}
void curves_ui_init(Font body,Font code){ui.body=body;ui.code=code;}

/* ---- drawing (canvas coordinates; ui.ox/oy shift them into the overlay target) ---- */
static Vector2 shift(Vector2 p){return (Vector2){p.x-ui.ox,p.y-ui.oy};}
static Rectangle shift_rect(Rectangle r){r.x-=ui.ox;r.y-=ui.oy;return r;}
static void fill(Rectangle r,Color c){DrawRectangleRec(shift_rect(r),c);}
static void frame(Rectangle r,Color c){DrawRectangleLinesEx(shift_rect(r),1,c);}
static void frame_thick(Rectangle r,float thick,Color c){DrawRectangleLinesEx(shift_rect(r),thick,c);}
static void segment(Vector2 a,Vector2 b,float thick,Color c){DrawLineEx(shift(a),shift(b),thick,c);}
static Vector2 measure(const char *s,float size){return MeasureTextEx(ui.code,s,size*1.38f,.5f);}
static void text(const char *s,float x,float y,float size,Color c){DrawTextEx(ui.code,s,(Vector2){x-ui.ox,y-ui.oy},size*1.38f,.5f,c);}
static void text_centred(const char *s,Rectangle r,float size,Color c){Vector2 m=measure(s,size);text(s,r.x+(r.width-m.x)/2,r.y+(r.height-m.y)/2,size,c);}
static Color fade(Color c,float a){c.a=(unsigned char)(c.a*a);return c;}
static void chip(Rectangle r,const char *label,bool active,Color accent,Vector2 mouse,float size,bool enabled){
    bool over=enabled&&inside(mouse,r);
    fill(r,active?chip_on:over?chip_over:chip_off);
    frame_thick(r,active?2:1,active?accent:over?fade(accent,.7f):outline);
    text_centred(label,r,size,!enabled?muted:active?accent:over?ink:fade(ink,.85f));
}
static void dot(Rectangle r,float opacity){DrawCircleV(shift((Vector2){r.x+r.width-9,r.y+9}),4.5f,fade(gold,opacity));}
static void button_face(Vector2 mouse,float opacity){
    Rectangle r=ui.button;bool over=ui.button_visible&&inside(mouse,r);
    fill(r,fade(ui.open?chip_on:over?chip_over:chip_off,opacity));
    frame(r,fade(ui.open?mint:outline,opacity));
    text_centred(ui.label,r,ui.label_size,fade(ui.open?mint:ink,opacity));
    if(!target_identity(LAB_OUTPUT_THIS)||!target_identity(LAB_OUTPUT_PEER))dot(r,opacity);
}
void curves_ui_draw_button(Vector2 mouse,float opacity){
    float ox=ui.ox,oy=ui.oy;ui.ox=ui.oy=0;button_face(mouse,opacity);ui.ox=ox;ui.oy=oy;
}
static void draw_curve(const LabCurve *c,Color colour,float thick){
    const int steps=G_S/2;Vector2 previous=to_screen(0,lab_curve_eval(c,0));
    for(int i=1;i<=steps;i++){float x=(float)i/steps;Vector2 p=to_screen(x,lab_curve_eval(c,x));segment(previous,p,thick,colour);previous=p;}
}
static void draw_graph(const LabCurves *k,Vector2 mouse){
    Rectangle g=graph_rect();
    fill(g,graph_bg);
    for(int i=1;i<4;i++){
        float f=i/4.0f;
        segment(to_screen(f,0),to_screen(f,1),1,grid);segment(to_screen(0,f),to_screen(1,f),1,grid);
    }
    segment(to_screen(0,0),to_screen(1,1),1.5f,(Color){44,78,61,255}); /* identity */
    frame(g,outline);
    /* Axes: 8-bit values in and out, and the 6-bit DAC level the board receives on the right. */
    static const int values[5]={0,64,128,192,255};
    for(int i=0;i<5;i++){
        char label[8];snprintf(label,sizeof(label),"%d",values[i]);Vector2 m=measure(label,S_SMALL);
        Vector2 x=to_screen(values[i]/255.0f,0),y=to_screen(0,values[i]/255.0f);
        text(label,x.x-m.x/2,g.y+g.height+6,S_SMALL,muted);
        text(label,g.x-8-m.x,y.y-m.y/2,S_SMALL,muted);
    }
    static const int levels[5]={0,16,32,48,63};
    for(int i=0;i<5;i++){
        Vector2 y=to_screen(1,levels[i]*4/255.0f);char label[8];snprintf(label,sizeof(label),"%d",levels[i]);Vector2 m=measure(label,S_SMALL);
        segment(y,(Vector2){y.x+6,y.y},1.5f,muted);text(label,y.x+10,y.y-m.y/2,S_SMALL,muted);
    }
    text("OUT",WIN_X+16,WIN_Y+G_Y-30,S_SMALL,muted);text("DAC",g.x+g.width+8,WIN_Y+G_Y-30,S_SMALL,muted);
    Vector2 m=measure("IN 0-255 (888 COLOR)",S_SMALL);text("IN 0-255 (888 COLOR)",g.x+(g.width-m.x)/2,g.y+g.height+30,S_SMALL,muted);
    /* The other curves faint, the one being edited on top. */
    for(int i=0;i<LAB_CURVE_COUNT;i++)if(i!=ui.tab)draw_curve(&k->c[i],fade(curve_colour[i],.38f),1.8f);
    const LabCurve *c=&k->c[ui.tab];Color colour=curve_colour[ui.tab];
    draw_curve(c,colour,3.5f);
    for(int i=0;i<c->count;i++)for(int s=0;s<2;s++){ /* BEZIER handles */
        bool out=s==1;
        if((out?c->p[i].out:c->p[i].in)!=LAB_SEG_BEZIER||(out&&i==c->count-1)||(!out&&i==0))continue;
        Vector2 p=to_screen(c->p[i].x,c->p[i].y),h=handle_screen(c,i,out);
        segment(p,h,1.5f,cyan);
        Rectangle box={h.x-6,h.y-6,12,12};bool hot=inside(mouse,(Rectangle){h.x-14,h.y-14,28,28});
        fill(box,hot?cyan:graph_bg);frame(box,cyan);
    }
    int hover=ui.drag==DRAG_NONE&&inside(mouse,win_rect())?point_at(c,mouse):-1;
    for(int i=0;i<c->count;i++){
        Vector2 p=shift(to_screen(c->p[i].x,c->p[i].y));
        bool selected=i==ui.selected,hot=i==hover;
        DrawCircleV(p,selected?10.5f:9,graph_bg);
        DrawCircleV(p,selected?8:hot?8:6.5f,selected?gold:hot?ink:colour);
        if(selected||hot)DrawCircleLinesV(p,selected?12:GRAB-5,selected?gold:fade(ink,.5f));
    }
}
static void draw_readout(const LabCurves *k,Vector2 mouse){
    const LabCurve *c=&k->c[ui.tab];
    char line[160]="",composite[160]="";int in=-1;
    Rectangle g=graph_rect();
    if(ui.drag!=DRAG_POINT&&inside(mouse,g)){ /* what the edited curve does where the mouse is */
        float x=clamp01(to_curve(mouse).x);in=(int)lroundf(x*255);
        float y=lab_curve_eval(c,in/255.0f);int out=(int)lroundf(y*255);
        snprintf(line,sizeof(line),"IN %d -> OUT %d  (DAC %d)",in,out,out>>2);
        Vector2 at=shift(to_screen(in/255.0f,y));DrawCircleV(at,4.5f,ink);
    }else if(ui.selected>=0&&ui.selected<c->count){
        const LabCurvePoint *p=&c->p[ui.selected];in=(int)lroundf(p->x*255);int out=(int)lroundf(p->y*255);
        snprintf(line,sizeof(line),"POINT %d  IN %d -> OUT %d  (DAC %d)",ui.selected+1,in,out,out>>2);
    }else snprintf(line,sizeof(line),"Click adds a point, drag moves it, right-click removes it.");
    if(in>=0){
        int r=lab_output_value(k,0,in),gr=lab_output_value(k,1,in),b=lab_output_value(k,2,in);
        snprintf(composite,sizeof(composite),"THE CRT GETS FOR %d:  R %d  G %d  B %d   (DAC %d %d %d)",in,r,gr,b,r>>2,gr>>2,b>>2);
    }
    text(line,WIN_X+16,WIN_Y+ROW_READ,S_BODY,in>=0?ink:muted);
    if(composite[0])text(composite,WIN_X+16,WIN_Y+ROW_READ+26,13,muted);
}
static void draw_modes(const LabCurve *c,Vector2 mouse){
    for(int s=0;s<2;s++){
        bool out=s==1;float y=WIN_Y+(out?ROW_OUT:ROW_IN);
        text(out?"OUT":"IN",WIN_X+16,y+10,S_NOTE,muted);
        if(ui.selected<0||ui.selected>=c->count){
            text(out?"comes in to it and goes out of it.":"Select a point to set how the curve",WIN_X+CHIP_X,y+10,S_NOTE,fade(muted,.8f));
            continue;
        }
        if((out&&ui.selected==c->count-1)||(!out&&ui.selected==0)){
            text(out?"(the last point has no OUT side)":"(the first point has no IN side)",WIN_X+CHIP_X,y+10,S_NOTE,fade(muted,.8f));continue;
        }
        int mode=out?c->p[ui.selected].out:c->p[ui.selected].in;
        for(int m=0;m<LAB_SEG_COUNT;m++)chip(chip_rect(out,m),mode_labels[m],m==mode,gold,mouse,S_SMALL,true);
    }
}
static const char *board_word(int board){return board==LAB_BOARD_REVERSED?"REVERSED":"CORRECTED";}
/* The VGA row: each CRT's adapter board and SWAP BOARDS (what make swap_vga does). */
static void draw_boards(Vector2 mouse){
    float y=WIN_Y+ROW_VGA+12,x=WIN_X+84;
    text("VGA",WIN_X+16,y,S_LABEL,muted);
    double age;const char *state=lab_output_swap_state(&age);
    bool fresh=age<6&&strcmp(state,"none")&&strcmp(state,"sent");
    const char *mine=board_word(lab_output_board());
    text("PI 5",x,y,S_BODY,muted);x+=measure("PI 5 ",S_BODY).x;text(mine,x,y,S_BODY,fresh?mint:ink);x+=measure(mine,S_BODY).x+28;
    int peer=lab_output_peer_board();bool linked=lab_output_peer_linked();
    const char *theirs=!linked?"NOT LINKED":peer<0?"?":board_word(peer);
    text("PI 3B+",x,y,S_BODY,muted);x+=measure("PI 3B+ ",S_BODY).x;text(theirs,x,y,S_BODY,!linked||peer<0?muted:fresh?mint:ink);
    bool ready=swap_ready();
    chip(swap_rect(),ready?"SWAP BOARDS":"SWITCHING",false,gold,mouse,S_LABEL,ready);
}
/* The row under the title bar: what just happened for a few seconds, otherwise the keys. */
static void draw_note(void){
    const char *note="ESC CLOSES THE WINDOW";Color colour=muted;
    if(ui.page==PAGE_TESTS){
        if(!lab_output_peer_linked()){note="PI 3B+ NOT LINKED: A TEST SHOWS ON THE PI 5 ONLY";colour=gold;}
        else note=ui.focus>=0?"TYPE 0-63   UP/DOWN STEP   ENTER SHOWS IT   ESC LETS GO":"BOTH CRTS SHOW A TEST   ESC ENDS IT";
    }else{
        double age;const char *state=lab_output_swap_state(&age);
        if(!strcmp(state,"sent")){if(age<4){note="SWITCHING... WAITING FOR THE PI 3B+";colour=gold;}else if(age<12){note="THE PI 3B+ DID NOT ANSWER: make vga_board";colour=gold;}}
        else if(age<8){
            if(!strcmp(state,"confirmed")){note="BOARDS SWAPPED ON BOTH PIS";colour=mint;}
            else if(!strcmp(state,"from_peer")){note="SWAPPED FROM THE PI 3B+";colour=mint;}
            else if(!strcmp(state,"applied")){note="THIS PI SWITCHED";colour=mint;}
            else if(!strcmp(state,"unlinked")){note="NOT LINKED: ONLY THE PI 5 SWITCHED";colour=gold;}
            else if(!strcmp(state,"mismatch")){note="THE PI 3B+ DISAGREES: make vga_board";colour=gold;}
        }
    }
    text(note,WIN_X+16,WIN_Y+ROW_NOTE,S_NOTE,colour);
}
static void draw_curves_page(Vector2 mouse){
    const LabCurves *k=lab_output_curves(ui.target);
    draw_boards(mouse);
    /* Which CRT, bypass, which curve */
    text("CRT",WIN_X+16,WIN_Y+ROW_CRT+12,S_LABEL,muted);
    bool linked=lab_output_peer_linked();
    chip(target_rect(0),"PI 5",ui.target==0,mint,mouse,S_LABEL,true);
    chip(target_rect(1),linked?"PI 3B+":"PI 3B+ (NOT LINKED)",ui.target==1,mint,mouse,S_LABEL,linked);
    for(int t=0;t<2;t++)if(!ui.id[t].all)dot(target_rect(t),1);
    bool bypass=lab_output_bypass(ui.target);
    chip(bypass_rect(),bypass?"BYPASSED":"BYPASS",bypass,gold,mouse,S_LABEL,true);
    text("CH",WIN_X+16,WIN_Y+ROW_CH+12,S_LABEL,muted);
    for(int i=0;i<LAB_CURVE_COUNT;i++){
        Rectangle r=tab_rect(i);chip(r,tab_names[i],ui.tab==i,curve_colour[i],mouse,S_LABEL,true);
        if(!ui.id[ui.target].channel[i])dot(r,1);
    }
    draw_graph(k,mouse);
    draw_readout(k,mouse);
    draw_modes(&k->c[ui.tab],mouse);
    chip(reset_channel_rect(),"RESET CH",false,mint,mouse,S_NOTE,true);
    chip(reset_all_rect(),"RESET ALL",false,mint,mouse,S_NOTE,true);
    chip(copy_rect(),ui.target?"COPY TO PI 5":"COPY TO PI 3B+",false,mint,mouse,S_NOTE,true);
}
static void draw_tests_page(Vector2 mouse){
    text("PATTERNS",WIN_X+16,WIN_Y+T_HEAD+6,S_LABEL,muted);
    for(int i=0;i<3;i++){
        Rectangle r=pattern_rect(i);bool over=inside(mouse,r);
        fill(r,over?chip_over:chip_off);frame_thick(r,over?2:1,over?mint:outline);
        text(lab_test_title(pattern_kinds[i]),r.x+20,r.y+12,S_TITLE+1,over?mint:ink);
        text(pattern_notes[i],r.x+20,r.y+50,13,muted);
    }
    text("CHANNEL",WIN_X+16,WIN_Y+ROW_CHANNEL+12,S_BODY,muted);
    static const Color channel_colour[5]={{108,247,172,255},{255,96,96,255},{96,240,120,255},{110,150,255,255},{230,240,234,255}};
    for(int c=LAB_TEST_CYCLE;c<=LAB_TEST_ALL;c++)chip(channel_rect(c),channel_names[c+1],ui.test_channel==c,channel_colour[c+1],mouse,S_LABEL,true);
    text("RAMP AND SWEEP. CYCLE: RED, GREEN, BLUE, ALL, 5 S EACH",WIN_X+16,WIN_Y+ROW_CHANNEL+ROW_H+8,12,fade(muted,.85f));
    text("SOLID COLOR   levels 0-63   make color R,G,B",WIN_X+16,WIN_Y+ROW_SOLID,S_LABEL,muted);
    static const char *const letters[3]={"R","G","B"};
    for(int c=0;c<3;c++){
        Rectangle f=field_rect(c);bool focused=ui.focus==c,over=inside(mouse,f);
        text(letters[c],WIN_X+16+c*256+4,WIN_Y+ROW_FIELDS+20,S_TITLE+4,curve_colour[c+1]);
        chip(minus_rect(c),"-",false,mint,mouse,S_TITLE+4,true);
        fill(f,graph_bg);frame_thick(f,focused?3:over?2:1,focused?gold:over?mint:outline);
        char value[8];snprintf(value,sizeof(value),"%d",ui.level[c]);
        text_centred(value,f,26,focused?gold:ink);
        if(focused&&fmod(GetTime(),1.0)<.6){ /* a caret after the digits */
            Vector2 m=measure(value,26);float cx=f.x+(f.width+m.x)/2+4;
            segment((Vector2){cx,f.y+16},(Vector2){cx,f.y+f.height-16},2,gold);
        }
        chip(plus_rect(c),"+",false,mint,mouse,S_TITLE+4,true);
    }
    for(int i=0;i<PRESETS;i++){
        bool same=ui.level[0]==presets[i].level[0]&&ui.level[1]==presets[i].level[1]&&ui.level[2]==presets[i].level[2];
        chip(preset_rect(i),presets[i].name,same,mint,mouse,S_NOTE,true);
    }
    char show[64];snprintf(show,sizeof(show),"SHOW %d,%d,%d",ui.level[0],ui.level[1],ui.level[2]);
    Rectangle s=show_rect();bool over=inside(mouse,s)||inside(mouse,swatch_rect());
    fill(s,over?chip_on:chip_off);frame_thick(s,2,over?mint:fade(mint,.6f));text_centred(show,s,S_TITLE+2,over?mint:ink);
    /* The colour itself: the window is shown through the board's encoding without curves,
     * so this is the level the test puts out, on this CRT. */
    Rectangle w=swatch_rect();fill(w,(Color){(unsigned char)(ui.level[0]<<2),(unsigned char)(ui.level[1]<<2),(unsigned char)(ui.level[2]<<2),255});frame(w,outline);
    static const char *const help[]={
        "A test fills both CRTs with exact DAC levels: no curves,",
        "no window, no pointer. ESC ends it on both (right-click too)",
        "and the show carries on where it was.",
        "",
        "A box: click it and type 0-63, Up/Down step it,",
        "Enter shows the colour. Or + and -, or the mouse wheel."};
    for(int i=0;i<(int)(sizeof(help)/sizeof(help[0]));i++)text(help[i],WIN_X+16,WIN_Y+ROW_HELP+i*26,S_NOTE,muted);
    if(ui.have_last){char d[96],line[128];lab_test_describe(&ui.last,0,d,sizeof(d));snprintf(line,sizeof(line),"LAST TEST: %s",d);text(line,WIN_X+16,WIN_Y+ROW_HELP+6*26+18,S_NOTE,fade(mint,.8f));}
}
static void draw_window(Vector2 mouse){
    refresh_identity(0);refresh_identity(1);
    Rectangle w=win_rect();
    fill(w,panel); /* opaque: the final pass shows this target as it is */
    fill(local(0,0,WIN_W,BAR_H),title_bar);frame(w,outline);segment((Vector2){w.x,w.y+BAR_H},(Vector2){w.x+w.width,w.y+BAR_H},1,outline);
    chip(page_rect(PAGE_CURVES),"CURVES",ui.page==PAGE_CURVES,mint,mouse,S_TITLE,true);
    if(!ui.id[0].all||!ui.id[1].all)dot(page_rect(PAGE_CURVES),1);
    chip(page_rect(PAGE_TESTS),"COLOR TESTS",ui.page==PAGE_TESTS,mint,mouse,S_TITLE,true);
    chip(close_rect(),"X",false,mint,mouse,S_TITLE,true);
    draw_note();
    if(ui.page==PAGE_TESTS)draw_tests_page(mouse);else draw_curves_page(mouse);
}
Rectangle curves_ui_overlay_rect(bool button_visible){
    if(ui.open){ui.overlay_kind=1;return win_rect();}
    if(button_visible&&ui.button_visible&&!target_identity(LAB_OUTPUT_THIS)&&!lab_output_bypass(LAB_OUTPUT_THIS)){ui.overlay_kind=2;return ui.button;}
    ui.overlay_kind=0;return (Rectangle){0};
}
unsigned curves_ui_overlay_key(Vector2 mouse){
    if(ui.overlay_kind!=2)return 0; /* the window (or nothing): drawn every frame */
    bool over=ui.button_visible&&inside(mouse,ui.button);
    unsigned key=2166136261u;const int parts[5]={(int)ui.button.x,(int)ui.button.y,(int)ui.button.width,(int)ui.button.height,over};
    for(int i=0;i<5;i++)key=(key^(unsigned)parts[i])*16777619u;
    return key?key:1;
}
void curves_ui_draw_overlay(Vector2 mouse){
    if(ui.overlay_kind==1){ui.ox=WIN_X;ui.oy=WIN_Y;draw_window(mouse);}
    else if(ui.overlay_kind==2){ui.ox=ui.button.x;ui.oy=ui.button.y;button_face(mouse,1);}
    ui.ox=ui.oy=0;
}

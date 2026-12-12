/* The handwritten engine's static evaluation, term by term (eval_view.h). lab_eval_compute is
 * exact (the engine's own tables); lab_eval_draw explains those same terms in ten seconds. */
#include "eval_view.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* piece_tables.c (linked, never edited): its tables are not declared in its header, and its
 * header pulls in chess.h, whose WHITE/BLACK clash with raylib's colours, so the few names
 * used here are declared directly, with chess.h's values. */
void init_piece_tables();
extern int mg_table[12][64];
extern int eg_table[12][64];
extern int gamephaseInc[12];
extern int mg_value[6];
extern int eg_value[6];
enum { LAB_EVAL_EMPTY=0, LAB_EVAL_PAWN=1, LAB_EVAL_KNIGHT, LAB_EVAL_BISHOP, LAB_EVAL_ROOK, LAB_EVAL_QUEEN, LAB_EVAL_KING };
enum { LAB_EVAL_WHITE=0, LAB_EVAL_BLACK=1 };

static int lab_eval_type(char c){
    switch(c){case 'P':case 'p':return LAB_EVAL_PAWN;case 'N':case 'n':return LAB_EVAL_KNIGHT;case 'B':case 'b':return LAB_EVAL_BISHOP;
              case 'R':case 'r':return LAB_EVAL_ROOK;case 'Q':case 'q':return LAB_EVAL_QUEEN;case 'K':case 'k':return LAB_EVAL_KING;default:return LAB_EVAL_EMPTY;}
}
static int lab_eval_side(char c){return c>='a'&&c<='z'?LAB_EVAL_BLACK:LAB_EVAL_WHITE;}
static void lab_eval_tables(void){static bool ready;if(!ready){init_piece_tables();ready=true;}}

void lab_eval_compute(const char board[64],LabEvalBreakdown *out){
    lab_eval_tables();
    memset(out,0,sizeof(*out));out->valid=true;
    for(int sq=0;sq<64;sq++){
        char c=board[sq];if(c==' '||c==0)continue;
        int type=lab_eval_type(c);if(type==LAB_EVAL_EMPTY){out->valid=false;continue;}
        int side=lab_eval_side(c);
        int index=2*(type-1)+side; /* piece_table_eval: 2 * ((piece & 7) - 1) + (piece >> 3) */
        out->mg[sq]=mg_table[index][sq];out->eg[sq]=eg_table[index][sq];out->phase_inc[sq]=gamephaseInc[index];
        out->mg_side[side]+=out->mg[sq];out->eg_side[side]+=out->eg[sq];out->phase_raw+=out->phase_inc[sq];
    }
    out->mg_score=out->mg_side[LAB_EVAL_WHITE]-out->mg_side[LAB_EVAL_BLACK];out->eg_score=out->eg_side[LAB_EVAL_WHITE]-out->eg_side[LAB_EVAL_BLACK];
    out->phase=out->phase_raw>24?24:out->phase_raw;
    out->score=(out->mg_score*out->phase+out->eg_score*(24-out->phase))/24;
}

/* ==== The animation ====================================================================
 * Seconds from its start (LAB_EVAL_SECONDS in all; past the end the last frame holds):
 *   0.0  POSITION       the squares, then the pieces, appear; the ledger's frame
 *   1.0  SQUARE TABLES  one group per piece type and side present (pawns first, White before
 *                       Black), sharing 1.0-6.4 s. The board is tinted with the group's table
 *                       (where that piece wants to stand; Black's is White's mirrored, shown as
 *                       a flip); each piece's square shows base + square bonus, which become its
 *                       middlegame (top, gold) and endgame (bottom, cyan) values and fly into the
 *                       per-side sums; knights, bishops, rooks and queens fill the phase meter
 *   6.7  SUMS           White minus Black, middlegame and endgame
 *   7.4  PHASE + TAPER  the meter becomes the two weights; the blend is written out, each
 *                       number flying in from where it was made
 *   8.7  SCORE          the White-relative result; each piece keeps its own bonus as its tint
 * Tints and the score use the tree's colours: green helps White, orange helps Black. Every
 * number drawn is the engine's: its base values, table entries and phase increments, sums of
 * them in the order shown, and piece_table_eval's own intermediate terms.
 * A frame is a display list (shapes, piece sprites, then each font's text): a handful of GPU
 * draws and no allocation, whatever the position. */
#define EV_TALLY0 1.0f
#define EV_TALLY1 6.4f
#define EV_SUMS 6.7f
#define EV_TAPER 7.4f
#define EV_SCORE 8.7f
#define EV_FLY .42f /* a number's flight from one part of the picture to another */

static const Color ev_bg={4,13,11,255},ev_ink={203,235,219,255},ev_muted={104,148,127,255},ev_mint={108,247,172,255},
    ev_gold={255,209,115,255},ev_cyan={104,220,238,255},ev_line={36,73,53,255},ev_band={18,48,35,255},
    ev_green={46,222,116,255},ev_orange={255,133,30,255},ev_neutral={180,207,65,255},ev_alarm={255,92,60,255},
    ev_light={47,56,53,255},ev_dark={28,35,33,255},ev_shadow={0,5,3,255},ev_cell_off={14,33,25,255},ev_plate={4,11,9,255};

static float ev_sat(float x){return x<0?0:x>1?1:x;}
static float ev_ramp(float t,float start,float length){return length<=0?(t>=start?1.f:0.f):ev_sat((t-start)/length);}
static float ev_smooth(float x){x=ev_sat(x);return x*x*(3-2*x);}
static float ev_out(float x){x=ev_sat(x);float u=1-x;return 1-u*u*u;}
static float ev_inout(float x){x=ev_sat(x);return x<.5f?4*x*x*x:1-(-2*x+2)*(-2*x+2)*(-2*x+2)/2;}
static float ev_lerp(float a,float b,float t){return a+(b-a)*t;}
/* A flight's path: a curve from a to b that rises by lift times their distance midway. */
static Vector2 ev_arc(Vector2 a,Vector2 b,float p,float lift){
    Vector2 m={(a.x+b.x)/2,(a.y+b.y)/2-lift*hypotf(b.x-a.x,b.y-a.y)};float u=1-p;
    return (Vector2){u*u*a.x+2*u*p*m.x+p*p*b.x,u*u*a.y+2*u*p*m.y+p*p*b.y};
}
static Color ev_fade(Color c,float a){c.a=(unsigned char)(c.a*ev_sat(a)+.5f);return c;}
static Color ev_mix(Color a,Color b,float t){t=ev_sat(t);
    return (Color){(unsigned char)(a.r+(b.r-a.r)*t),(unsigned char)(a.g+(b.g-a.g)*t),(unsigned char)(a.b+(b.b-a.b)*t),(unsigned char)(a.a+(b.a-a.a)*t)};}
/* The tree's edge colours for a White-relative score (tree_branch_color). */
static Color ev_score_colour(float cp){return ev_mix(ev_neutral,cp<0?ev_orange:ev_green,tanhf(fabsf(cp)/150.f));}
static Color ev_sign_colour(float v){return v>0?ev_green:v<0?ev_orange:ev_ink;}

/* ---- display list ----
 * Drawn in this order: base shapes, piece sprites, plates (shapes over the pieces, under the
 * numbers), base text by font, then the top layer's shapes and text (numbers in flight). */
enum { EV_CODE, EV_BODY, EV_BIG }; /* EV_BIG: the score's digits (ev_big_load), else the code font */
enum { EV_BASE, EV_TOP, EV_PLATE };
enum { EV_LEFT, EV_RIGHT, EV_CENTRE };
#define EV_BOXES 1600
#define EV_SPRITES 96
#define EV_TEXTS 1100
#define EV_POOL 26000
typedef struct { Rectangle r; Color c; unsigned char layer; } EvBox;
typedef struct { Rectangle src,dst; Color tint; } EvSprite;
typedef struct { float x,y,size; Color c; int at; unsigned char font,layer; } EvText;
typedef struct { float x,y,r; Color c; } EvGlow;
#define EV_GLOWS 64
static EvBox ev_boxv[EV_BOXES];static int ev_boxn;
static EvGlow ev_glowv[EV_GLOWS];static int ev_glown;
static EvSprite ev_sprv[EV_SPRITES];static int ev_sprn;
static EvText ev_txtv[EV_TEXTS];static int ev_txtn;
static char ev_pool[EV_POOL];static int ev_pooln;
static Font ev_font[3];
static float ev_shadow_px=1; /* text shadow offset, set with the layout */
static bool ev_large;        /* lab_eval_draw_large: the second CRT's talk companion (the big layout) */
static float ev_alpha=1;     /* the big layout's pages cross-fade: every shape, sprite and text times this */

static float ev_spacing(int font,float size){return size*(font==EV_BODY?.02f:.04f);}
static float ev_width(int font,const char *s,float size){return s&&*s?MeasureTextEx(ev_font[font],s,size,ev_spacing(font,size)).x:0;}
static void ev_box(Rectangle r,Color c,int layer){
    if(ev_alpha<1)c=ev_fade(c,ev_alpha);
    if(c.a==0||r.width<=0||r.height<=0||ev_boxn>=EV_BOXES)return;
    ev_boxv[ev_boxn++]=(EvBox){r,c,(unsigned char)layer};
}
static void ev_frame(Rectangle r,float w,Color c,int layer){
    ev_box((Rectangle){r.x,r.y,r.width,w},c,layer);ev_box((Rectangle){r.x,r.y+r.height-w,r.width,w},c,layer);
    ev_box((Rectangle){r.x,r.y+w,w,r.height-2*w},c,layer);ev_box((Rectangle){r.x+r.width-w,r.y+w,w,r.height-2*w},c,layer);
}
/* Queues a string (copied); returns its width. align: x is its left, right or centre. */
static float ev_text(int font,const char *s,float x,float y,float size,Color c,int align,int layer){
    if(!s||!*s)return 0;
    float w=ev_width(font,s,size);
    if(ev_alpha<1)c=ev_fade(c,ev_alpha);
    if(c.a==0)return w;
    if(align==EV_RIGHT)x-=w;else if(align==EV_CENTRE)x-=w/2;
    int n=(int)strlen(s)+1;
    if(ev_txtn>=EV_TEXTS||ev_pooln+n>EV_POOL)return w;
    memcpy(ev_pool+ev_pooln,s,(size_t)n);
    ev_txtv[ev_txtn++]=(EvText){roundf(x),roundf(y),size,c,ev_pooln,(unsigned char)font,(unsigned char)layer};ev_pooln+=n;
    return w;
}
/* The same with a dark shadow under it: numbers on tinted squares and in flight. */
static float ev_text_sh(int font,const char *s,float x,float y,float size,Color c,int align,int layer){
    ev_text(font,s,x+ev_shadow_px,y+ev_shadow_px,size,ev_fade(ev_shadow,c.a/255.f*.9f),align,layer);
    return ev_text(font,s,x,y,size,c,align,layer);
}

/* ---- pieces: pieces.c's art (the secondary board's pieces), as one texture ----
 * pieces.c paints straight to the screen, one rectangle per art pixel; this needs the bits, so
 * the six 12 x 14 sprites are repeated here, row for row. Scales 1-6 are painted once into an
 * atlas (outline, then fill, as pieces.c does) and drawn 1:1 with point sampling. */
static const unsigned short ev_art[6][14]={
    {0x000,0x060,0x0f0,0x0f0,0x060,0x060,0x0f0,0x0f0,0x0f0,0x1f8,0x1f8,0x3fc,0x3fc,0},  /* pawn */
    {0x020,0x070,0x1f0,0x3d8,0x7f8,0x7f8,0x338,0x078,0x0f0,0x1f0,0x1f8,0x3fc,0x3fc,0},  /* knight */
    {0x060,0x0f0,0x0d0,0x1b8,0x178,0x1f8,0x0f0,0x060,0x0f0,0x1f8,0x1f8,0x3fc,0x3fc,0},  /* bishop */
    {0x000,0x294,0x3fc,0x3fc,0x1f8,0x0f0,0x0f0,0x0f0,0x0f0,0x1f8,0x1f8,0x3fc,0x3fc,0},  /* rook */
    {0x040,0x150,0x554,0x554,0x2a8,0x3f8,0x1f0,0x0e0,0x040,0x0e0,0x1f0,0x3f8,0x7fc,0},  /* queen */
    {0x060,0x0f0,0x060,0x1f8,0x1f8,0x0f0,0x0f0,0x0f0,0x0f0,0x1f8,0x1f8,0x3fc,0x3fc,0}}; /* king */
#define EV_SCALES 6
static Texture2D ev_atlas;
static bool ev_atlas_ready,ev_atlas_tried;
static int ev_atlas_row[EV_SCALES+1];
static int ev_outline(int k){return k>=4?2:1;}
static void ev_atlas_build(void){
    ev_atlas_tried=true;
    Image image=GenImageColor(1024,512,BLANK);
    if(!image.data)return;
    int y=0;
    for(int k=1;k<=EV_SCALES;k++){
        int o=ev_outline(k),cw=12*k+2*o;ev_atlas_row[k]=y;
        for(int cell=0;cell<12;cell++){
            int type=cell%6,side=cell/6,x0=cell*cw;
            Color fill=side?(Color){23,47,32,255}:(Color){222,241,210,255},edge=side?(Color){127,209,119,255}:(Color){5,15,9,255};
            for(int pass=0;pass<2;pass++)for(int row=0;row<14;row++)for(int col=0;col<12;col++){
                if(!(ev_art[type][row]&(1u<<(11-col))))continue;
                int px=x0+o+col*k,py=y+o+row*k;
                if(pass==0)ImageDrawRectangle(&image,px-o,py-o,k+2*o,k+2*o,edge);else ImageDrawRectangle(&image,px,py,k,k,fill);
            }
        }
        y+=14*k+2*o;
    }
    ev_atlas=LoadTextureFromImage(image);UnloadImage(image);
    if(ev_atlas.id){SetTextureFilter(ev_atlas,TEXTURE_FILTER_POINT);ev_atlas_ready=true;}
}
/* The score's digits: the code font again (the show's JetBrains Mono, same file and order of
 * fallbacks as main.c), rasterised at 112 px for just these characters, so the result is drawn
 * sharp at 50-100 px instead of enlarged from the 48 px atlas. Loaded on the first draw, when the
 * view is just appearing; without the file the caller's code font is used. */
static Font ev_big;
static bool ev_big_ready,ev_big_tried;
static void ev_big_load(void){
    ev_big_tried=true;
    static int glyphs[]={'+','-','0','1','2','3','4','5','6','7','8','9','(',')',' '};
    const char *paths[]={"visual_lab/assets/fonts/JetBrainsMono-Regular.ttf","/System/Library/Fonts/Monaco.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",NULL};
    for(int i=0;paths[i];i++)if(FileExists(paths[i])){
        Font f=LoadFontEx(paths[i],112,glyphs,(int)(sizeof glyphs/sizeof glyphs[0]));
        if(f.glyphCount>0&&f.texture.id){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);ev_big=f;ev_big_ready=true;return;}
    }
}
/* (x, y): the top-left of the art's 12k x 14k box. */
static void ev_sprite(int type,int side,int k,float x,float y,float alpha){
    if(ev_alpha<1)alpha*=ev_alpha;
    if(type<LAB_EVAL_PAWN||type>LAB_EVAL_KING||!ev_atlas_ready||alpha<=0||ev_sprn>=EV_SPRITES)return;
    if(k<1)k=1;if(k>EV_SCALES)k=EV_SCALES;
    int o=ev_outline(k),cw=12*k+2*o,ch=14*k+2*o,cell=side*6+type-1;
    ev_sprv[ev_sprn++]=(EvSprite){{(float)(cell*cw),(float)ev_atlas_row[k],(float)cw,(float)ch},
        {roundf(x)-o,roundf(y)-o,(float)cw,(float)ch},ev_fade(WHITE,alpha)};
}

static void ev_flush(void){
    for(int layer=EV_BASE;layer<=EV_TOP;layer++){
        for(int i=0;i<ev_boxn;i++)if(ev_boxv[i].layer==layer)DrawRectangleRec(ev_boxv[i].r,ev_boxv[i].c);
        if(layer==EV_BASE){
            for(int i=0;i<ev_glown;i++)DrawCircleGradient((int)roundf(ev_glowv[i].x),(int)roundf(ev_glowv[i].y),ev_glowv[i].r,ev_glowv[i].c,ev_fade(ev_glowv[i].c,0));
            for(int i=0;i<ev_sprn;i++)DrawTexturePro(ev_atlas,ev_sprv[i].src,ev_sprv[i].dst,(Vector2){0,0},0,ev_sprv[i].tint);
            for(int i=0;i<ev_boxn;i++)if(ev_boxv[i].layer==EV_PLATE)DrawRectangleRec(ev_boxv[i].r,ev_boxv[i].c);
        }
        for(int f=EV_CODE;f<=EV_BIG;f++)for(int i=0;i<ev_txtn;i++){
            const EvText *t=&ev_txtv[i];
            if(t->layer==layer&&t->font==f)DrawTextEx(ev_font[f],ev_pool+t->at,(Vector2){t->x,t->y},t->size,ev_spacing(f,t->size),t->c);
        }
    }
    ev_boxn=ev_sprn=ev_txtn=ev_pooln=ev_glown=0;
}

/* ---- the position's plan: who is counted when ---- */
typedef struct { int sq,type,side,inc,mg,eg,mg_base,eg_base; float lit,formed,depart,land; } EvPiece;
typedef struct { int type,side,first,count,mg,eg,mg_base,eg_base,mg_bonus,eg_bonus,inc; float t0,d; } EvGroup;
typedef struct {
    EvPiece p[64];int n;
    EvGroup g[12];int groups;
    int group_of[7][2]; /* -1: none of that type and side */
    float d;            /* each group's share of the tally */
    bool valid;         /* false: the board cannot be evaluated (nothing is counted) */
} EvPlan;
/* Groups: pawns, knights, bishops, rooks, queens, king; White then Black; in a group, file by
 * file from a to h, nearest its own side first. A group's pieces light one after another in
 * its first third; each shows base + bonus for a moment, then its two values fly to the sums. */
static void ev_plan(const char board[64],const LabEvalBreakdown *b,EvPlan *P){
    memset(P,0,sizeof(*P));memset(P->group_of,-1,sizeof(P->group_of));P->valid=true;
    for(int type=LAB_EVAL_PAWN;type<=LAB_EVAL_KING;type++)for(int side=0;side<2;side++){
        int first=P->n;
        for(int file=0;file<8;file++)for(int r=0;r<8;r++){
            int sq=(side==LAB_EVAL_WHITE?r:7-r)*8+file;char c=board[sq];
            if(lab_eval_type(c)!=type||lab_eval_side(c)!=side)continue;
            EvPiece *e=&P->p[P->n++];
            *e=(EvPiece){sq,type,side,b->phase_inc[sq],b->mg[sq],b->eg[sq],mg_value[type-1],eg_value[type-1],0,0,0,0};
        }
        if(P->n>first){P->group_of[type][side]=P->groups;P->g[P->groups++]=(EvGroup){type,side,first,P->n-first,0,0,mg_value[type-1],eg_value[type-1],0,0,0,0,0};}
    }
    P->d=(EV_TALLY1-EV_TALLY0)/(float)(P->groups?P->groups:1);
    /* base + bonus shows for at least 0.14 s, then the value fades in (0.16 s) and flies once it
     * is mostly there; with any number of groups every value has landed by 6.67 s, before the sums */
    float d=P->d,morph=fminf(fmaxf(.3f*d,.14f),.6f),flight=fminf(fmaxf(.45f*d,.22f),.7f);
    for(int i=0;i<P->groups;i++){
        EvGroup *g=&P->g[i];g->t0=EV_TALLY0+i*d;g->d=d;
        for(int j=0;j<g->count;j++){
            EvPiece *e=&P->p[g->first+j];
            e->lit=g->t0+d*(.06f+.30f*(g->count>1?(float)j/(float)(g->count-1):0));e->formed=e->lit+morph;e->depart=e->formed+.12f;e->land=e->depart+flight;
            if(e->land>EV_SUMS-.03f){e->land=EV_SUMS-.03f;e->depart=fminf(e->depart,e->land-.15f);} /* (a guard: the times above never need it) */
            g->mg+=e->mg;g->eg+=e->eg;g->mg_bonus+=e->mg-e->mg_base;g->eg_bonus+=e->eg-e->eg_base;g->inc+=e->inc;
        }
    }
}
/* The group on stage at t (-1 before the tally or with no pieces). */
static int ev_group_at(const EvPlan *P,float t){
    if(!P->groups||t<EV_TALLY0)return -1;
    int i=(int)((t-EV_TALLY0)/P->d);return i<0?0:i>=P->groups?P->groups-1:i;
}
/* What has landed in the sums by t. */
typedef struct { int mg[7][2],eg[7][2],n[7][2],mg_side[2],eg_side[2],phase_cells; float flash[7][2]; } EvTally;
static void ev_tally(const EvPlan *P,float t,EvTally *T){
    memset(T,0,sizeof(*T));
    for(int i=0;i<P->n;i++){
        const EvPiece *e=&P->p[i];if(t<e->land)continue;
        T->mg[e->type][e->side]+=e->mg;T->eg[e->type][e->side]+=e->eg;T->n[e->type][e->side]++;
        T->mg_side[e->side]+=e->mg;T->eg_side[e->side]+=e->eg;T->phase_cells+=e->inc;
        float since=t-e->land;if(since<.35f)T->flash[e->type][e->side]=fmaxf(T->flash[e->type][e->side],1-since/.35f);
    }
}

/* ---- tints: a table's bonus for every square, or each piece's own ----
 * The tint is the bonus at this position's game phase, (mg * phase + eg * (24 - phase)) / 24,
 * White-relative (a Black piece's bonus counts against White). Colour only: no number is
 * drawn from it. */
static float ev_table_bonus(int type,int side,int sq,int phase){
    int index=2*(type-1)+side;
    float mg=(float)(mg_table[index][sq]-mg_value[type-1]),eg=(float)(eg_table[index][sq]-eg_value[type-1]);
    float v=(mg*phase+eg*(24-phase))/24.f;return side==LAB_EVAL_WHITE?v:-v;
}
enum { EV_HEAT_NONE=0, EV_HEAT_OWN=-1 }; /* else a piece type, with a side */
typedef struct { int a_type,a_side,b_type,b_side; float e; bool flip; } EvHeat;
static float ev_heat_value(int type,int side,const char board[64],int sq,int phase){
    if(type==EV_HEAT_NONE)return 0;
    if(type==EV_HEAT_OWN){int own=lab_eval_type(board[sq]);return own?ev_table_bonus(own,lab_eval_side(board[sq]),sq,phase):0;}
    return ev_table_bonus(type,side,sq,phase);
}
static EvHeat ev_heat_at(const EvPlan *P,float t){
    EvHeat h={EV_HEAT_NONE,0,EV_HEAT_NONE,0,1,false};
    if(t>=EV_TALLY1){
        if(P->groups){const EvGroup *g=&P->g[P->groups-1];h.a_type=g->type;h.a_side=g->side;}
        h.b_type=EV_HEAT_OWN;h.e=ev_smooth((t-EV_TALLY1)/.5f);return h;
    }
    int i=ev_group_at(P,t+.15f);if(i<0)return h;
    const EvGroup *g=&P->g[i];h.b_type=g->type;h.b_side=g->side;
    float change=fminf(.32f,.45f*g->d);
    if(i==0){h.e=ev_smooth((t-(EV_TALLY0-.15f))/(change+.15f));return h;}
    const EvGroup *q=&P->g[i-1];h.a_type=q->type;h.a_side=q->side;h.flip=q->type==g->type;
    h.e=h.flip?ev_inout((t-g->t0)/change):ev_smooth((t-g->t0)/change);
    return h;
}

/* ---- layout ----
 * Three arrangements, drawn at a scale s of their design size and centred in the area:
 *   wide (1600 x 1030, the primary's tree view; areas 1.42:1 and wider): board left, one tall
 *        column right (ledger, narration/sums, phase, taper, score), legend under the board;
 *   boxy (1024 x 768, the secondary's canvas; narrower areas): board left, ledger and
 *        narration/sums right, phase / taper / score in a band along the bottom;
 *   big (1024 x 680, lab_eval_draw_large: the talk's companion under the second CRT's house
 *        header; the user's round 4, 2026-12-09: "the resolution on that display is too low, you
 *        need to simplify what is shown and increase the size of the text"): no text under 24 px,
 *        headings 26 and up. Board left, without the numbers on its squares (the values still fly
 *        from each square into the sums); one column right that shows two pages in turn: the
 *        ledger, the narration and the sums and the phase meter until the taper (EV_TAPER), then
 *        the sums, the phase with its weights, the taper and the score; the stages as five numbered
 *        pills beside the title, the stage's name before its line; the legend one line under the
 *        board. Left out: the line naming piece_table_eval (the house header names the tables),
 *        the taper's formula in words, and the score's unit note (the number says cp). */
typedef struct {
    bool wide,big;float s,x0,y0;
    float title_x,title_y,title_px,title_w,sub_y,sub_px,say_y,say_px,pill_right,pill_y,pill_h,pill_px;
    float bx,by,cell,num_px,coord_px;int k;bool corner;
    Rectangle legend;float legend_px;
    Rectangle ledger;float l_title_y,l_head_y,l_sub_y,l_row0,l_row_h,l_total_y,l_total_h;
    float l_label_x,l_icon_x[2],l_mg_r[2],l_eg_r[2];
    float l_title_px,l_head_px,l_sub_px,l_num_px,l_small_px,l_label_px,l_total_px;int k_icon;bool l_detail;
    Rectangle mid,phase,taper,score;
    Rectangle mid2,phase2; /* big: the second page's sums and phase (mid and phase are the first page's) */
    float sec_title_px,sec_px,sec_big_px,score_px,note_px;
} EvLayout;
static void ev_layout(EvLayout *L,Rectangle area){
    memset(L,0,sizeof(*L));
    L->big=ev_large;
    L->wide=!L->big&&area.width>=1.42f*area.height;
    float dw=L->wide?1600:1024,dh=L->wide?1030:L->big?680:768,s=fminf(area.width/dw,area.height/dh);
    L->s=s;L->x0=area.x+(area.width-dw*s)/2;L->y0=area.y+(area.height-dh*s)/2;
#define EVX(v) (L->x0+(v)*s)
#define EVY(v) (L->y0+(v)*s)
#define EVR(x,y,w,h) ((Rectangle){EVX(x),EVY(y),(w)*s,(h)*s})
    if(L->wide){
        L->title_x=EVX(28);L->sub_y=EVY(8);L->sub_px=14*s;L->title_y=EVY(26);L->title_px=29*s;L->say_y=EVY(63);L->say_px=19*s;
        L->pill_right=EVX(1572);L->pill_y=EVY(18);L->pill_h=38*s;L->pill_px=15*s;L->title_w=840*s;
        L->bx=EVX(64);L->by=EVY(94);L->cell=104*s;L->coord_px=17*s;
        L->legend=EVR(64,958,832,56);L->legend_px=15*s;
        float px=936;L->ledger=EVR(px,94,636,410);
        L->l_title_y=EVY(94);L->l_head_y=EVY(120);L->l_sub_y=EVY(150);L->l_row0=EVY(170);L->l_row_h=46*s;L->l_total_y=EVY(170+6*46+4);L->l_total_h=50*s;
        L->l_label_x=EVX(px);L->l_icon_x[0]=EVX(px+92);L->l_mg_r[0]=EVX(px+254);L->l_eg_r[0]=EVX(px+350);
        L->l_icon_x[1]=EVX(px+380);L->l_mg_r[1]=EVX(px+542);L->l_eg_r[1]=EVX(px+636);
        L->l_title_px=15*s;L->l_head_px=21*s;L->l_sub_px=14*s;L->l_num_px=24*s;L->l_small_px=14*s;L->l_label_px=19*s;L->l_total_px=27*s;
        L->mid=EVR(px,522,636,120);L->phase=EVR(px,660,636,98);L->taper=EVR(px,772,636,112);L->score=EVR(px,898,636,104);
        L->sec_title_px=15*s;L->sec_px=21*s;L->sec_big_px=25*s;L->score_px=66*s;L->note_px=15*s;
    }else if(L->big){
        /* title and pills on one row, the stage's line under them; board 8 x 64 at (36,84); the column
         * from x 572 (436 wide): page 1 ledger 330, narration/sums 120, phase 92; page 2 sums 100,
         * phase 92, taper 96, score 140 */
        L->title_x=EVX(16);L->sub_y=EVY(0);L->sub_px=0;L->title_y=EVY(7);L->title_px=26*s;L->say_y=EVY(49);L->say_px=24*s;
        L->pill_right=EVX(1008);L->pill_y=EVY(5);L->pill_h=36*s;L->pill_px=24*s;L->title_w=740*s;
        L->bx=EVX(36);L->by=EVY(84);L->cell=64*s;L->coord_px=24*s;
        L->legend=EVR(16,648,992,28);L->legend_px=24*s;
        float px=572,py=84;L->ledger=EVR(px,py,436,330);
        L->l_title_y=EVY(py);L->l_head_y=EVY(py+34);L->l_sub_y=EVY(py+68);L->l_row0=EVY(py+96);L->l_row_h=32*s;L->l_total_y=EVY(py+96+6*32+4);L->l_total_h=36*s;
        L->l_label_x=EVX(px);L->l_icon_x[0]=EVX(px);L->l_mg_r[0]=EVX(px+140);L->l_eg_r[0]=EVX(px+208);
        L->l_icon_x[1]=EVX(px+228);L->l_mg_r[1]=EVX(px+368);L->l_eg_r[1]=EVX(px+436);
        L->l_title_px=26*s;L->l_head_px=26*s;L->l_sub_px=24*s;L->l_num_px=24*s;L->l_small_px=24*s;L->l_label_px=24*s;L->l_total_px=28*s;
        L->mid=EVR(px,py+340,436,120);L->phase=EVR(px,py+470,436,92);
        L->mid2=EVR(px,py,436,100);L->phase2=EVR(px,py+116,436,92);L->taper=EVR(px,py+226,436,96);L->score=EVR(px,py+340,436,140);
        L->sec_title_px=26*s;L->sec_px=24*s;L->sec_big_px=26*s;L->score_px=60*s;L->note_px=24*s;
    }else{
        L->title_x=EVX(16);L->sub_y=EVY(5);L->sub_px=11*s;L->title_y=EVY(19);L->title_px=21*s;L->say_y=EVY(43);L->say_px=14*s;
        L->pill_right=EVX(1008);L->pill_y=EVY(12);L->pill_h=28*s;L->pill_px=12*s;L->title_w=560*s;
        L->bx=EVX(40);L->by=EVY(62);L->cell=64*s;L->coord_px=13*s;
        L->legend=(Rectangle){0};L->legend_px=12*s;
        float px=576;L->ledger=EVR(px,62,432,300);
        L->l_title_y=EVY(62);L->l_head_y=EVY(80);L->l_sub_y=EVY(101);L->l_row0=EVY(116);L->l_row_h=34*s;L->l_total_y=EVY(116+6*34+2);L->l_total_h=38*s;
        L->l_label_x=EVX(px);L->l_icon_x[0]=EVX(px);L->l_mg_r[0]=EVX(px+132);L->l_eg_r[0]=EVX(px+200);
        L->l_icon_x[1]=EVX(px+232);L->l_mg_r[1]=EVX(px+364);L->l_eg_r[1]=EVX(px+432);
        L->l_title_px=12*s;L->l_head_px=16*s;L->l_sub_px=12*s;L->l_num_px=17*s;L->l_small_px=12*s;L->l_label_px=14*s;L->l_total_px=19*s;
        L->mid=EVR(px,374,432,200);L->phase=EVR(16,606,326,150);L->taper=EVR(360,606,330,150);L->score=EVR(708,606,300,150);
        L->sec_title_px=12*s;L->sec_px=16*s;L->sec_big_px=18*s;L->score_px=48*s;L->note_px=12*s;
    }
#undef EVX
#undef EVY
#undef EVR
    /* the values above and below the piece on big squares; in corners, over the piece's own
     * corners, on small ones (the piece then keeps a size it can be recognised at) */
    L->corner=L->cell<88;
    L->num_px=roundf(L->cell*(L->corner?.2f:.185f));
    int k=(int)floorf((L->cell-(L->corner?1.0f:2.1f)*L->num_px)/13.f);L->k=k<1?1:k>EV_SCALES?EV_SCALES:k;
    int ki=(int)floorf(L->l_row_h*.62f/14.f);L->k_icon=ki<1?1:ki>3?3:ki;
    if(L->big){ /* no numbers on the squares: the pieces take the square; a value in flight starts at 24 px */
        L->num_px=roundf(24*s);
        k=(int)floorf((L->cell-8*s)/13.f);L->k=k<1?1:k>EV_SCALES?EV_SCALES:k;
        ki=(int)floorf(L->l_row_h*.9f/14.f);L->k_icon=ki<1?1:ki>3?3:ki;
    }
    L->l_detail=L->wide&&L->l_row_h>=36;
    ev_shadow_px=fmaxf(1,roundf(1.4f*s));
}

/* ---- header: what this is, the position's name, a line saying what the stage does, and the
 * five stages ---- */
static const char *const ev_stage_wide[5]={"1 POSITION","2 SQUARE TABLES","3 SUMS","4 PHASE + TAPER","5 SCORE"};
static const char *const ev_stage_boxy[5]={"1 POSITION","2 TABLES","3 SUMS","4 TAPER","5 SCORE"};
static const char *const ev_say_wide[5]={
    "How the engine scores a position where its search stops: piece_table_eval, term by term.",
    "Each piece: a base value plus its square's bonus, in a middlegame and an endgame version.",
    "White's sums minus Black's: one score for the middlegame, one for the endgame.",
    "The pieces left set the game phase (24: all of them on); it weights the two scores.",
    "The evaluation, in hundredths of a pawn: positive is good for White, negative for Black."};
static const char *const ev_say_boxy[5]={
    "How the engine scores a position: piece_table_eval, term by term.",
    "Each piece: base value + square bonus, middlegame and endgame.",
    "White minus Black, for the middlegame and for the endgame.",
    "Pieces left set the phase (24 = all on); it weights the two scores.",
    "Hundredths of a pawn: + is good for White, - for Black."};
static const float ev_stage_t[6]={0,EV_TALLY0,EV_SUMS,EV_TAPER,EV_SCORE,LAB_EVAL_SECONDS-.3f};
static const char *const ev_stage_big[5]={"POSITION","TABLES","SUMS","TAPER","SCORE"};
static const char *const ev_pill_big[5]={"1","2","3","4","5"};
/* The big layout's header: the title (shortened at the end, never smaller than its size), five numbered
 * pills right of it, and under them the stage's name and its line. */
static void ev_draw_header_big(const EvLayout *L,const char *title,float t,bool valid){
    float a=ev_ramp(t,0,.4f);
    int stage=0;while(valid&&stage<4&&t>=ev_stage_t[stage+1])stage++;
    /* the pills, from the right */
    float pad=L->pill_px*.5f,gap=L->pill_px*.3f,x=L->pill_right;
    for(int i=4;i>=0;i--){
        float w=ev_width(EV_CODE,ev_pill_big[i],L->pill_px)+2*pad;if(w<L->pill_h)w=L->pill_h;x-=w;
        Rectangle r={roundf(x),roundf(L->pill_y),roundf(w),roundf(L->pill_h)};
        bool on=i==stage,done=i<stage;
        ev_box(r,ev_fade(on?(Color){24,65,45,255}:(Color){9,25,19,255},a),EV_BASE);
        ev_frame(r,1,ev_fade(on?ev_mint:(Color){33,66,49,255},a),EV_BASE);
        if(on){float p=ev_sat((t-ev_stage_t[i])/(ev_stage_t[i+1]-ev_stage_t[i]));ev_box((Rectangle){r.x,r.y+r.height-3*L->s,r.width*p,3*L->s},ev_fade(ev_mint,a),EV_BASE);}
        ev_text(EV_CODE,ev_pill_big[i],r.x+r.width/2,r.y+(r.height-L->pill_px)/2,L->pill_px,ev_fade(on?ev_mint:done?ev_ink:ev_muted,a),EV_CENTRE,EV_BASE);
        x-=gap;
    }
    /* the title, in the room the pills leave */
    char name[160];snprintf(name,sizeof name,"%s",title&&*title?title:"Static evaluation");
    float room=x-gap-L->title_x;
    for(size_t n=strlen(name);n>4&&ev_width(EV_BODY,name,L->title_px)>room;n--)memcpy(name+n-4,"...",4);
    ev_text(EV_BODY,name,L->title_x,L->title_y,L->title_px,ev_fade(ev_ink,a),EV_LEFT,EV_BASE);
    /* the stage's name, then its line: the last one fades out, then this one in */
    static const char *const say_invalid[5]={"Not a position the engine can evaluate."};
    const char *const *say=!valid?say_invalid:ev_say_boxy;
    float since=t-ev_stage_t[stage];
    for(int i=stage>0?stage-1:0;i<=stage;i++){
        float alpha=i==stage?ev_ramp(since,stage?.12f:.25f,.3f):1-ev_ramp(since,0,.12f);
        if(alpha<=0){if(i==stage)break;continue;}
        float w=valid?ev_text(EV_CODE,ev_stage_big[i],L->title_x,L->say_y,L->say_px,ev_fade(ev_mint,alpha),EV_LEFT,EV_BASE)+L->say_px:0;
        if(say[i])ev_text(EV_BODY,say[i],L->title_x+w,L->say_y,L->say_px,ev_fade(ev_mix(ev_ink,ev_muted,.25f),alpha),EV_LEFT,EV_BASE);
        if(i==stage)break;
    }
}
static void ev_draw_header(const EvLayout *L,const char *title,float t,bool valid){
    if(L->big){ev_draw_header_big(L,title,t,valid);return;}
    float a=ev_ramp(t,0,.4f);
    const char *name=title&&*title?title:"Static evaluation";
    float size=L->title_px,w=ev_width(EV_BODY,name,size);if(w>L->title_w)size*=L->title_w/w;
    ev_text(EV_BODY,name,L->title_x,L->title_y,size,ev_fade(ev_ink,a),EV_LEFT,EV_BASE);
    ev_text(EV_CODE,L->wide?"STATIC EVALUATION / PeSTO PIECE-SQUARE TABLES / piece_table_eval":"STATIC EVALUATION / piece_table_eval",
            L->title_x,L->sub_y,L->sub_px,ev_fade(ev_mint,a),EV_LEFT,EV_BASE);
    const char *const *names=L->wide?ev_stage_wide:ev_stage_boxy;
    int stage=0;while(valid&&stage<4&&t>=ev_stage_t[stage+1])stage++;
    /* the stage's line: the last one fades out, then this one in */
    static const char *const say_invalid[5]={"Not a position the engine can evaluate."};
    const char *const *say=!valid?say_invalid:L->wide?ev_say_wide:ev_say_boxy;
    float since=t-ev_stage_t[stage];
    for(int i=stage>0?stage-1:0;i<=stage;i++){
        float alpha=i==stage?ev_ramp(since,stage?.12f:.25f,.3f):1-ev_ramp(since,0,.12f);
        float px=L->say_px,sw=ev_width(EV_BODY,say[i],px);if(sw>L->title_w)px*=L->title_w/sw;
        if(alpha>0)ev_text(EV_BODY,say[i],L->title_x,L->say_y,px,ev_fade(ev_mix(ev_ink,ev_muted,.25f),alpha),EV_LEFT,EV_BASE);
        if(i==stage)break;
    }
    float pad=L->pill_px*.95f,gap=L->pill_px*.55f,x=L->pill_right;
    for(int i=4;i>=0;i--){
        float w=ev_width(EV_CODE,names[i],L->pill_px)+2*pad;x-=w;
        Rectangle r={roundf(x),roundf(L->pill_y),roundf(w),roundf(L->pill_h)};
        bool on=i==stage,done=i<stage;
        ev_box(r,ev_fade(on?(Color){24,65,45,255}:(Color){9,25,19,255},a),EV_BASE);
        ev_frame(r,1,ev_fade(on?ev_mint:(Color){33,66,49,255},a),EV_BASE);
        if(on){float p=ev_sat((t-ev_stage_t[i])/(ev_stage_t[i+1]-ev_stage_t[i]));ev_box((Rectangle){r.x,r.y+r.height-3*L->s,r.width*p,3*L->s},ev_fade(ev_mint,a),EV_BASE);}
        ev_text(EV_CODE,names[i],r.x+r.width/2,r.y+(r.height-L->pill_px)/2,L->pill_px,ev_fade(on?ev_mint:done?ev_ink:ev_muted,a),EV_CENTRE,EV_BASE);
        x-=gap;
    }
}

/* ---- the board ---- */
static Rectangle ev_square(const EvLayout *L,int sq){return (Rectangle){L->bx+(sq%8)*L->cell,L->by+(7-sq/8)*L->cell,L->cell,L->cell};}
/* Where a piece's two values sit on its square: middlegame above the piece, endgame below,
 * centred on big squares and in opposite corners on small ones. align: EV_CENTRE / LEFT / RIGHT. */
static Vector2 ev_num_at(const EvLayout *L,Rectangle r,bool eg,int *align){
    float pad=fmaxf(2,r.width*.04f),y=eg?r.y+r.height-pad*.7f-L->num_px:r.y+pad*.7f;
    if(!L->corner){*align=EV_CENTRE;return (Vector2){r.x+r.width/2,y};}
    *align=eg?EV_RIGHT:EV_LEFT;return (Vector2){eg?r.x+r.width-pad:r.x+pad,y};
}
/* A piece's value on its square, on a dark plate: base + bonus while the piece is counted,
 * then (the first fading out before the second fades in) the value itself. */
static void ev_value_line(const EvLayout *L,Rectangle r,bool eg,int base,int value,float bonus_sign,float morph,float alpha){
    if(alpha<=0)return;
    int align;Vector2 at=ev_num_at(L,r,eg,&align);
    char a[16],b[16],v[16];
    if(base){snprintf(a,sizeof a,"%d",base);snprintf(b,sizeof b,"%+d",value-base);}else{a[0]=0;snprintf(b,sizeof b,"%+d",value);}
    snprintf(v,sizeof v,"%d",value);
    float px=L->num_px,wa=ev_width(EV_CODE,a,px),wb=ev_width(EV_CODE,b,px),wv=ev_width(EV_CODE,v,px);
    float old=alpha*(1-ev_smooth(morph*2)),now=alpha*ev_smooth(morph*2-1),w=ev_lerp(wa+wb,wv,ev_smooth(morph));
    float left=align==EV_CENTRE?at.x-w/2:align==EV_RIGHT?at.x-w:at.x,pad=fmaxf(2,px*.22f);
    ev_box((Rectangle){roundf(left-pad),roundf(at.y-pad*.45f),roundf(w+2*pad),roundf(px+pad*.9f)},ev_fade(ev_plate,.8f*alpha),EV_PLATE);
    if(old>0){
        float x=align==EV_CENTRE?at.x-(wa+wb)/2:align==EV_RIGHT?at.x-wa-wb:at.x;
        ev_text(EV_CODE,a,x,at.y,px,ev_fade(ev_ink,old),EV_LEFT,EV_BASE);
        ev_text(EV_CODE,b,x+wa,at.y,px,ev_fade(ev_sign_colour(bonus_sign*(float)(value-base)),old),EV_LEFT,EV_BASE);
    }
    if(now>0)ev_text(EV_CODE,v,at.x,at.y,px,ev_fade(eg?ev_cyan:ev_gold,now),align,EV_BASE);
}
static void ev_draw_board(const EvLayout *L,const char board[64],const LabEvalBreakdown *b,const EvPlan *P,float t){
    float c=L->cell,s=L->s;int phase=b?b->phase:0;
    float frame_a=ev_ramp(t,0,.35f);
    Rectangle whole={L->bx,L->by,8*c,8*c};
    ev_frame((Rectangle){whole.x-4*s,whole.y-4*s,whole.width+8*s,whole.height+8*s},2*s,ev_fade(ev_line,frame_a),EV_BASE);
    for(int sq=0;sq<64;sq++){
        int file=sq%8,rank=sq/8;
        float a=ev_smooth((t-.028f*(file+7-rank))/.25f);
        ev_box(ev_square(L,sq),ev_fade((rank+file)&1?ev_light:ev_dark,a),EV_BASE);
    }
    /* the bonuses as lights: one under each square, its size and brightness the bonus's size,
     * green or orange as it helps White or Black. A flip (the same table for the other side)
     * folds the lights into the board's middle line and out again, mirrored. */
    EvHeat h=ev_heat_at(P,t);
    if(b&&b->valid&&(h.a_type!=EV_HEAT_NONE||h.b_type!=EV_HEAT_NONE)){
        float squash=h.flip?fabsf(cosf(PI*h.e)):1,mid=L->by+4*c;
        /* a piece covers its light's bright middle: each piece's own light reaches a little
         * further and brighter, so a ring shows around the piece */
        float own=h.b_type==EV_HEAT_OWN?h.e:h.a_type==EV_HEAT_OWN?1-h.e:0;
        for(int sq=0;sq<64&&ev_glown<EV_GLOWS;sq++){
            Rectangle r=ev_square(L,sq);
            float va=ev_heat_value(h.a_type,h.a_side,board,sq,phase),vb=ev_heat_value(h.b_type,h.b_side,board,sq,phase),v;
            float cy=r.y+c/2;
            if(h.flip){v=h.e<.5f?va:vb;cy=mid+(cy-mid)*squash;}else v=ev_lerp(va,vb,h.e);
            float m=1-expf(-fabsf(v)/38.f);if(m<.02f)continue;
            Color colour=ev_fade(v>=0?ev_green:ev_orange,fminf(1,.25f+.12f*own+.7f*m)*(h.flip?.4f+.6f*squash:1));
            ev_glowv[ev_glown++]=(EvGlow){r.x+c/2,cy,c*fminf(.56f,.14f+.08f*own+.36f*sqrtf(m))*(h.flip?squash:1),colour};
        }
        if(h.flip){float glow=sinf(PI*ev_sat(h.e));ev_box((Rectangle){whole.x,mid-1.5f*s,whole.width,3*s},ev_fade(ev_mint,.7f*glow),EV_BASE);}
    }
    /* coordinates */
    float ca=ev_ramp(t,.2f,.4f);char label[4];
    for(int i=0;i<8;i++){
        snprintf(label,sizeof label,"%c",'a'+i);
        ev_text(EV_CODE,label,L->bx+(i+.5f)*c,L->by+8*c+8*s,L->coord_px,ev_fade(ev_muted,ca),EV_CENTRE,EV_BASE);
        snprintf(label,sizeof label,"%d",8-i);
        ev_text(EV_CODE,label,L->bx-14*s,L->by+(i+.5f)*c-L->coord_px/2,L->coord_px,ev_fade(ev_muted,ca),EV_CENTRE,EV_BASE);
    }
    /* the group on stage: its pieces' squares framed; a flash as each one lights */
    int on=t<EV_TALLY1+.15f?ev_group_at(P,t):-1;
    for(int i=0;i<P->n;i++){
        const EvPiece *e=&P->p[i];if(t<e->lit)continue;
        Rectangle r=ev_square(L,e->sq);
        float flash=1-ev_sat((t-e->lit)/.45f);
        bool current=on>=0&&P->g[on].first<=i&&i<P->g[on].first+P->g[on].count;
        float frame=0;
        if(current){float end=on==P->groups-1?EV_TALLY1+.15f:P->g[on].t0+P->g[on].d;frame=ev_ramp(t,e->lit,.12f)*(1-ev_ramp(t,end-.1f,.1f));}
        if(flash>0)ev_box(r,ev_fade(ev_mint,.28f*flash),EV_BASE);
        if(frame>0)ev_frame((Rectangle){r.x+2*s,r.y+2*s,r.width-4*s,r.height-4*s},fmaxf(2,3*s),ev_fade(ev_mint,.9f*frame),EV_BASE);
    }
    /* pieces */
    int k=L->k;float aw=12.f*k,ah=13.f*k;
    for(int sq=0;sq<64;sq++){
        int type=lab_eval_type(board[sq]);
        Rectangle r=ev_square(L,sq);
        if(!type){
            if(board[sq]&&board[sq]!=' '){char q[2]={board[sq],0};ev_text(EV_CODE,q,r.x+c/2,r.y+(c-L->num_px*1.6f)/2,L->num_px*1.6f,ev_alarm,EV_CENTRE,EV_BASE);}
            continue;
        }
        int file=sq%8,rank=sq/8;
        float p=ev_out((t-(.25f+.022f*(file+7-rank)))/.3f);
        ev_sprite(type,lab_eval_side(board[sq]),k,r.x+(c-aw)/2,r.y+(c-ah)/2-(1-p)*.3f*c,p);
    }
    /* values on the squares (not in the big layout: they do not fit a square at 24 px) */
    if(!(b&&b->valid)||L->big)return;
    for(int i=0;i<P->n;i++){
        const EvPiece *e=&P->p[i];if(t<e->lit)continue;
        Rectangle r=ev_square(L,e->sq);
        float alpha=ev_out((t-e->lit)/.08f),morph=ev_sat((t-e->formed)/.16f),sign=e->side==LAB_EVAL_WHITE?1.f:-1.f;
        ev_value_line(L,r,false,e->mg_base,e->mg,sign,morph,alpha);
        ev_value_line(L,r,true,e->eg_base,e->eg,sign,morph,alpha);
    }
}

/* ---- the ledger: per type and side, middlegame and endgame sums ---- */
static const char *const ev_type_name[7]={"","Pawns","Knights","Bishops","Rooks","Queens","King"};
static const char *const ev_type_word[7][2]={{"",""},{"PAWN","PAWNS"},{"KNIGHT","KNIGHTS"},{"BISHOP","BISHOPS"},{"ROOK","ROOKS"},{"QUEEN","QUEENS"},{"KING","KINGS"}};
static float ev_row_y(const EvLayout *L,int type){return L->l_row0+(type-1)*L->l_row_h;}
/* Where a sum's number sits: its right edge and top. */
static Vector2 ev_cell_at(const EvLayout *L,int type,int side,bool eg){
    float y=type>0?ev_row_y(L,type)+(L->l_detail?L->l_row_h*.08f:(L->l_row_h-L->l_num_px)/2)
                  :L->l_total_y+(L->l_detail?L->l_total_h*.02f:(L->l_total_h-L->l_total_px)/2);
    return (Vector2){eg?L->l_eg_r[side]:L->l_mg_r[side],y};
}
static void ev_draw_ledger(const EvLayout *L,const EvPlan *P,const EvTally *T,float t){
    float a=ev_ramp(t,.3f,.5f),s=L->s;char text[48];
    Rectangle box=L->ledger;
    ev_text(EV_CODE,"PIECE-SQUARE SUMS",box.x,L->l_title_y,L->l_title_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    if(L->wide)ev_text(EV_CODE,"EACH PIECE: BASE VALUE + ITS SQUARE'S BONUS",box.x+box.width,L->l_title_y,L->l_title_px*.92f,ev_fade(ev_muted,a),EV_RIGHT,EV_BASE);
    for(int side=0;side<2;side++){
        float left=L->l_icon_x[side],right=L->l_eg_r[side];
        ev_text(EV_BODY,side?"BLACK":"WHITE",(left+right)/2,L->l_head_y,L->l_head_px,ev_fade(ev_ink,a),EV_CENTRE,EV_BASE);
        ev_box((Rectangle){left,L->l_head_y+L->l_head_px*1.15f,right-left,fmaxf(1,s)},ev_fade(ev_line,a),EV_BASE);
        ev_text(EV_CODE,L->wide?"MIDDLEGAME":"MG",L->l_mg_r[side],L->l_sub_y,L->l_sub_px,ev_fade(ev_gold,a),EV_RIGHT,EV_BASE);
        ev_text(EV_CODE,L->wide?"ENDGAME":"EG",L->l_eg_r[side],L->l_sub_y,L->l_sub_px,ev_fade(ev_cyan,a),EV_RIGHT,EV_BASE);
    }
    int on=t<EV_TALLY1+.2f?ev_group_at(P,t):-1;
    for(int type=LAB_EVAL_PAWN;type<=LAB_EVAL_KING;type++){
        float y=ev_row_y(L,type),h=L->l_row_h;
        if(on>=0&&P->g[on].type==type){
            const EvGroup *g=&P->g[on];
            float in=ev_ramp(t,g->t0,.15f),out=on==P->groups-1?1-ev_ramp(t,EV_TALLY1,.2f):1;
            ev_box((Rectangle){box.x-6*s,y+1,box.width+12*s,h-2},ev_fade(ev_band,in*out*.75f),EV_BASE);
            float left=L->l_icon_x[g->side]-6*s,right=L->l_eg_r[g->side]+6*s;
            ev_box((Rectangle){left,y+1,right-left,h-2},ev_fade(ev_band,in*out),EV_BASE);
        }
        if(L->wide){
            bool any=P->group_of[type][0]>=0||P->group_of[type][1]>=0;
            ev_text(EV_BODY,ev_type_name[type],L->l_label_x,y+(h-L->l_label_px)/2,L->l_label_px,ev_fade(any?ev_ink:ev_muted,a),EV_LEFT,EV_BASE);
        }
        for(int side=0;side<2;side++){
            int gi=P->group_of[type][side],count=gi>=0?P->g[gi].count:0;
            float ix=L->l_icon_x[side],iy=y+(h-13.f*L->k_icon)/2;
            ev_sprite(type,side,L->k_icon,ix,iy,a*(count?1:.22f));
            snprintf(text,sizeof text,count?"x%d":"-",count);
            ev_text(EV_CODE,text,ix+12.f*L->k_icon+5*s,y+(h-L->l_small_px)/2,L->l_small_px,ev_fade(count?ev_ink:ev_muted,a),EV_LEFT,EV_BASE);
            if(!T->n[type][side])continue;
            float flash=T->flash[type][side];
            for(int eg=0;eg<2;eg++){
                Vector2 at=ev_cell_at(L,type,side,eg);
                int value=eg?T->eg[type][side]:T->mg[type][side];
                snprintf(text,sizeof text,"%d",value);
                if(flash>0){float w=ev_width(EV_CODE,text,L->l_num_px);ev_box((Rectangle){at.x-w-4*s,at.y-2*s,w+8*s,L->l_num_px+4*s},ev_fade(eg?ev_cyan:ev_gold,.3f*flash),EV_BASE);}
                ev_text(EV_CODE,text,at.x,at.y,L->l_num_px,ev_mix(eg?ev_cyan:ev_gold,WHITE,.5f*flash),EV_RIGHT,EV_BASE);
                if(L->l_detail&&T->n[type][side]==count){ /* (a king's base is 0) */
                    const EvGroup *g=&P->g[gi];
                    int bonus=eg?g->eg_bonus:g->mg_bonus,base=(eg?g->eg:g->mg)-bonus;
                    snprintf(text,sizeof text,"%d %c %d",base,bonus<0?'-':'+',bonus<0?-bonus:bonus);
                    ev_text(EV_CODE,text,at.x,y+h*.58f,L->l_small_px,ev_fade(ev_muted,ev_ramp(t,P->p[g->first+g->count-1].land,.3f)),EV_RIGHT,EV_BASE);
                }
            }
        }
    }
    /* totals */
    float ty=L->l_total_y,sums=ev_ramp(t,EV_SUMS,.3f),pulse=sums*(1-ev_ramp(t,EV_SUMS+.35f,.6f));
    ev_box((Rectangle){box.x,ty-3*s,box.width,fmaxf(1,1.5f*s)},ev_fade(ev_line,a),EV_BASE);
    if(pulse>0)ev_box((Rectangle){box.x-6*s,ty,box.width+12*s,L->l_total_h},ev_fade(ev_band,pulse),EV_BASE);
    if(L->wide)ev_text(EV_BODY,"Total",L->l_label_x,ev_cell_at(L,0,0,false).y+(L->l_total_px-L->l_label_px)/2,L->l_label_px,ev_fade(ev_ink,a),EV_LEFT,EV_BASE);
    else ev_text(EV_CODE,"TOTAL",L->l_icon_x[0],ty+(L->l_total_h-L->l_small_px)/2,L->l_small_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    bool started=false;for(int side=0;side<2;side++)for(int type=1;type<=6;type++)if(T->n[type][side])started=true;
    if(!P->valid||(!started&&t<EV_SUMS))return;
    /* once every piece has landed, each total splits as the rows do: material (the base
     * values) + squares (the bonuses) */
    float last=0;for(int i=0;i<P->n;i++)last=fmaxf(last,P->p[i].land);
    float split=L->l_detail&&P->n?ev_ramp(t,last,.3f):0;
    for(int side=0;side<2;side++)for(int eg=0;eg<2;eg++){
        Vector2 at=ev_cell_at(L,0,side,eg);
        snprintf(text,sizeof text,"%d",eg?T->eg_side[side]:T->mg_side[side]);
        ev_text(EV_CODE,text,at.x,at.y,L->l_total_px,ev_mix(eg?ev_cyan:ev_gold,WHITE,.45f*pulse),EV_RIGHT,EV_BASE);
        if(split<=0)continue;
        int bonus=0,total=eg?T->eg_side[side]:T->mg_side[side];
        for(int g=0;g<P->groups;g++)if(P->g[g].side==side)bonus+=eg?P->g[g].eg_bonus:P->g[g].mg_bonus;
        snprintf(text,sizeof text,"%d %c %d",total-bonus,bonus<0?'-':'+',bonus<0?-bonus:bonus);
        ev_text(EV_CODE,text,at.x,ty+L->l_total_h*.64f,L->l_small_px,ev_fade(ev_muted,split),EV_RIGHT,EV_BASE);
    }
    if(split>0)ev_text(EV_CODE,"MATERIAL + SQUARES",L->l_label_x,ty+L->l_total_h*.64f,L->l_small_px*.92f,ev_fade(ev_muted,split),EV_LEFT,EV_BASE);
}

/* ---- text runs: a line of differently coloured parts, whose places other parts fly to ---- */
#define EV_RUN 12
typedef struct { const char *s[EV_RUN]; Color c[EV_RUN]; float x[EV_RUN],w[EV_RUN]; int n,font; float y,size,width; } EvRun; /* font: EV_CODE (0) or EV_BIG */
static void ev_run_layout(EvRun *R,float x,float y,float size,float max_width){
    R->y=y;R->size=size;
    for(int pass=0;pass<2;pass++){
        float cx=x;for(int i=0;i<R->n;i++){R->x[i]=cx;R->w[i]=ev_width(R->font,R->s[i],R->size);cx+=R->w[i];}
        R->width=cx-x;
        if(pass==0&&max_width>0&&R->width>max_width)R->size*=max_width/R->width;else break;
    }
}
static void ev_run_part(const EvRun *R,int i,float alpha,int layer){
    if(alpha>0)ev_text_sh(R->font,R->s[i],R->x[i],R->y,R->size,ev_fade(R->c[i],alpha),EV_LEFT,layer);
}
/* A number on its way: from one run's part to another's, growing or shrinking. */
static void ev_fly(const EvRun *from,int i,const EvRun *to,int j,float t,float start){
    if(t<=start||t>=start+EV_FLY)return;
    float p=ev_inout((t-start)/EV_FLY),size=ev_lerp(from->size,to->size,p);
    Vector2 at=ev_arc((Vector2){from->x[i]+from->w[i]/2,from->y+from->size/2},(Vector2){to->x[j]+to->w[j]/2,to->y+to->size/2},p,.22f);
    ev_text_sh(EV_CODE,to->s[j],at.x,at.y-size/2,size,to->c[j],EV_CENTRE,EV_TOP);
}

/* The numbers of the sums, the weights, the blend and the score, laid out once a frame. */
typedef struct {
    char mg_w[16],mg_b[16],mg_d[16],eg_w[16],eg_b[16],eg_d[16];
    char f_mg[16],f_ph[16],f_eg[16],f_eph[16],f_num[24],f_score[16],w_mg[16],w_eg[16],score[16];
    EvRun sum_mg,sum_eg,formula,result,weight_mg,weight_eg,big;
} EvLines;
static void ev_lines(const EvLayout *L,const LabEvalBreakdown *b,EvLines *X){
    memset(X,0,sizeof(*X));
    float s=L->s,label=L->wide?150*s:96*s;
    /* a negative number after an operator is bracketed: 6305 - (-28) */
    snprintf(X->mg_w,16,"%d",b->mg_side[0]);snprintf(X->mg_b,16,b->mg_side[1]<0?"(%d)":"%d",b->mg_side[1]);snprintf(X->mg_d,16,"%+d",b->mg_score);
    snprintf(X->eg_w,16,"%d",b->eg_side[0]);snprintf(X->eg_b,16,b->eg_side[1]<0?"(%d)":"%d",b->eg_side[1]);snprintf(X->eg_d,16,"%+d",b->eg_score);
    EvRun *R=&X->sum_mg;
    R->n=5;R->s[0]=X->mg_w;R->s[1]=" - ";R->s[2]=X->mg_b;R->s[3]=" = ";R->s[4]=X->mg_d;
    for(int i=0;i<5;i++)R->c[i]=i&1?ev_muted:ev_gold;
    float sy=L->mid.y+(L->wide?30:26)*s;
    ev_run_layout(R,L->mid.x+label,sy,L->sec_big_px,L->mid.width-label);
    X->sum_eg=X->sum_mg;R=&X->sum_eg;R->s[0]=X->eg_w;R->s[2]=X->eg_b;R->s[4]=X->eg_d;
    for(int i=0;i<5;i++)R->c[i]=i&1?ev_muted:ev_cyan;
    ev_run_layout(R,L->mid.x+label,sy+(L->wide?40:L->big?34:32)*s,L->sec_big_px,L->mid.width-label);
    /* phase weights, under the meter */
    snprintf(X->w_mg,16,"%d",b->phase);snprintf(X->w_eg,16,"%d",24-b->phase);
    Rectangle ph=L->phase;float wy=ph.y+(L->wide?70:L->big?64:62)*s;
    R=&X->weight_mg;R->n=2;R->s[0]=L->wide?"MIDDLEGAME WEIGHT ":"MG WEIGHT ";R->s[1]=X->w_mg;R->c[0]=ev_muted;R->c[1]=ev_gold;
    ev_run_layout(R,ph.x,wy,L->sec_px,0);
    R=&X->weight_eg;R->n=2;R->s[0]=L->wide?"ENDGAME WEIGHT ":"EG WEIGHT ";R->s[1]=X->w_eg;R->c[0]=ev_muted;R->c[1]=ev_cyan;
    if(L->wide||L->big){ /* right-aligned on the same line */
        ev_run_layout(R,0,wy,L->sec_px,0);
        for(int i=0;i<2;i++)R->x[i]+=ph.x+ph.width-R->width;
    }else ev_run_layout(R,ph.x,wy+L->sec_px*1.35f,L->sec_px,0); /* boxy: under the first */
    /* the blend */
    snprintf(X->f_mg,16,"%d",b->mg_score);snprintf(X->f_ph,16,"%d",b->phase);snprintf(X->f_eg,16,b->eg_score<0?"(%d)":"%d",b->eg_score);snprintf(X->f_eph,16,"%d",24-b->phase);
    snprintf(X->f_num,24,"%d",b->mg_score*b->phase+b->eg_score*(24-b->phase));snprintf(X->f_score,16,"%+d",b->score);
    Rectangle tp=L->taper;
    R=&X->formula;R->n=9;
    const char *parts[9]={"(",X->f_mg," x ",X->f_ph," + ",X->f_eg," x ",X->f_eph,") / 24"};
    const Color colours[9]={ev_muted,ev_gold,ev_muted,ev_gold,ev_muted,ev_cyan,ev_muted,ev_cyan,ev_muted};
    for(int i=0;i<9;i++){R->s[i]=parts[i];R->c[i]=colours[i];}
    ev_run_layout(R,tp.x,tp.y+(L->wide?46:L->big?32:42)*s,L->sec_big_px,tp.width);
    R=&X->result;R->n=4;R->s[0]="= ";R->s[1]=X->f_num;R->s[2]=" / 24 = ";R->s[3]=X->f_score;
    R->c[0]=ev_muted;R->c[1]=ev_ink;R->c[2]=ev_muted;R->c[3]=ev_score_colour((float)b->score);
    ev_run_layout(R,tp.x,tp.y+(L->wide?80:L->big?66:74)*s,L->sec_big_px,tp.width);
    /* the score */
    snprintf(X->score,16,"%+d",b->score);
    R=&X->big;R->n=1;R->font=EV_BIG;R->s[0]=X->score;R->c[0]=ev_score_colour((float)b->score);
    ev_run_layout(R,L->score.x,L->score.y+(L->wide?22:L->big?30:20)*s,L->score_px,L->score.width*.5f);
}

/* ---- narration (during the tally) and the sums (after it), in the same place ---- */
static void ev_bonus_text(char *out,size_t size,int count,int base,int bonus,int total){
    if(count==1)snprintf(out,size,"%d %c %d = %d",base,bonus<0?'-':'+',bonus<0?-bonus:bonus,total); /* a king's base is 0 */
    else snprintf(out,size,"%d x %d %c %d = %d",count,base,bonus<0?'-':'+',bonus<0?-bonus:bonus,total);
}
static void ev_draw_mid(const EvLayout *L,const EvPlan *P,const LabEvalBreakdown *b,const EvLines *X,float t){
    Rectangle r=L->mid;float s=L->s;char text[64];
    float lh=L->wide||L->big?30*s:24*s,label=L->wide?150*s:96*s;
    /* during the tally: the group on stage */
    int on=ev_group_at(P,t);
    if(on>=0&&t<EV_TALLY1+.25f){
        const EvGroup *g=&P->g[on];
        float a=ev_ramp(t,g->t0,.12f)*(1-ev_ramp(t,EV_TALLY1,.25f));
        int k=L->k_icon;
        ev_sprite(g->type,g->side,k,r.x,r.y+2*s,a);
        snprintf(text,sizeof text,"%s %s",g->side?"BLACK":"WHITE",ev_type_word[g->type][g->count>1]);
        float x=r.x+12.f*k+10*s;
        float w=ev_text(EV_BODY,text,x,r.y+2*s+(13.f*k-L->sec_px)/2,L->sec_px,ev_fade(ev_ink,a),EV_LEFT,EV_BASE);
        if(g->count<=4){
            char squares[32]="";int used=0;
            for(int j=0;j<g->count;j++){int sq=P->p[g->first+j].sq;used+=snprintf(squares+used,sizeof squares-used,"%s%c%d",j?" ":"",'a'+sq%8,1+sq/8);}
            ev_text(EV_CODE,squares,x+w+12*s,r.y+2*s+(13.f*k-L->note_px)/2,L->note_px*1.15f,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
        }
        float y=r.y+(L->wide?40:34)*s;
        ev_text(EV_CODE,L->wide?"MIDDLEGAME":"MG",r.x,y+(L->sec_px-L->note_px)/2,L->note_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
        ev_bonus_text(text,sizeof text,g->count,g->mg_base,g->mg_bonus,g->mg);
        ev_text_sh(EV_CODE,text,r.x+label,y,L->sec_px,ev_fade(ev_gold,a),EV_LEFT,EV_BASE);
        y+=lh;
        ev_text(EV_CODE,L->wide?"ENDGAME":"EG",r.x,y+(L->sec_px-L->note_px)/2,L->note_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
        ev_bonus_text(text,sizeof text,g->count,g->eg_base,g->eg_bonus,g->eg);
        ev_text_sh(EV_CODE,text,r.x+label,y,L->sec_px,ev_fade(ev_cyan,a),EV_LEFT,EV_BASE);
        y+=lh;
        ev_text(EV_CODE,"PHASE",r.x,y+(L->sec_px-L->note_px)/2,L->note_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
        snprintf(text,sizeof text,"%+d",g->inc);
        float pw=ev_text(EV_CODE,text,r.x+label,y,L->sec_px,ev_fade(g->inc?ev_mint:ev_muted,a),EV_LEFT,EV_BASE);
        static const char *const why[7]={"","pawns do not count","1 each","1 each","2 each","4 each","kings do not count"};
        ev_text(EV_CODE,why[g->type],r.x+label+pw+12*s,y+(L->sec_px-L->note_px)/2,L->note_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    }else if(!P->groups&&t>=EV_TALLY0&&t<EV_TALLY1+.25f&&b){
        float a=ev_ramp(t,EV_TALLY0,.2f)*(1-ev_ramp(t,EV_TALLY1,.25f));
        ev_text(EV_BODY,"No pieces on the board: every sum is zero.",r.x,r.y+4*s,L->sec_px,ev_fade(ev_ink,a),EV_LEFT,EV_BASE);
    }
    /* the sums: White minus Black */
    if(t<EV_SUMS||!b)return;
    float a=ev_ramp(t,EV_SUMS,.25f);
    ev_text(EV_CODE,"WHITE - BLACK",r.x,r.y,L->sec_title_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    const EvRun *runs[2]={&X->sum_mg,&X->sum_eg};
    for(int line=0;line<2;line++){
        const EvRun *R=runs[line];float start=EV_SUMS+.15f*line;
        ev_text(EV_CODE,line?(L->wide?"ENDGAME":"EG"):(L->wide?"MIDDLEGAME":"MG"),r.x,R->y+(R->size-L->note_px)/2,L->note_px,ev_fade(ev_muted,ev_ramp(t,start,.2f)),EV_LEFT,EV_BASE);
        for(int i=0;i<R->n;i++)ev_run_part(R,i,ev_ramp(t,start+(i<4?.06f*i:.36f),.18f),EV_BASE);
    }
    if(!L->wide&&!L->big){ /* boxy: the legend lives here once the sums are shown */
        float la=ev_ramp(t,EV_SUMS+.3f,.4f),y=X->sum_eg.y+X->sum_eg.size*2.2f;
        ev_text(EV_CODE,"SQUARES: MIDDLEGAME VALUE (TOP), ENDGAME (BOTTOM)",r.x,y,L->legend_px,ev_fade(ev_muted,la),EV_LEFT,EV_BASE);
        ev_text(EV_CODE,"LIGHTS: SQUARE BONUS AT THIS PHASE",r.x,y+L->legend_px*1.5f,L->legend_px,ev_fade(ev_muted,la),EV_LEFT,EV_BASE);
        float w=ev_text(EV_CODE,"GREEN HELPS WHITE",r.x,y+L->legend_px*3,L->legend_px,ev_fade(ev_green,la),EV_LEFT,EV_BASE);
        ev_text(EV_CODE," / ORANGE HELPS BLACK",r.x+w,y+L->legend_px*3,L->legend_px,ev_fade(ev_orange,la),EV_LEFT,EV_BASE);
    }
}

/* ---- the game phase: a meter of 24 that becomes the two weights ---- */
static void ev_draw_phase(const EvLayout *L,const EvPlan *P,const LabEvalBreakdown *b,const EvTally *T,const EvLines *X,float t){
    Rectangle r=L->phase;float s=L->s,a=ev_ramp(t,.4f,.5f);char text[48];
    ev_text(EV_CODE,"GAME PHASE",r.x,r.y,L->sec_title_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    int raw=b?b->phase_raw:0,filled=t>=EV_TALLY1+.3f?raw:T->phase_cells;
    bool capped=raw>24;
    if(t>=EV_TALLY0&&b){
        if(filled>24)snprintf(text,sizeof text,"%d > 24: CAPPED",filled);else snprintf(text,sizeof text,"%d / 24",filled);
        ev_text(EV_CODE,text,r.x+r.width,r.y-(L->sec_px-L->sec_title_px)*.6f,L->sec_px,ev_fade(filled>24?ev_alarm:ev_mint,a),EV_RIGHT,EV_BASE);
    }
    /* cells: 24, plus any beyond the cap after a gap */
    int extra=capped?raw-24:0,slots=24+extra;if(slots>64)slots=64; /* (only a made-up board has more) */
    float gap=fmaxf(1,2*s),cap_gap=capped?10*s:0,cw=(r.width-cap_gap-gap*(slots-1))/slots,ch=(L->wide||L->big?26:22)*s,y=r.y+(L->wide?28:L->big?32:24)*s;
    if(cw<2)cw=2;
    float weights=ev_ramp(t,EV_TAPER,.35f);
    /* each piece's increment lands with its values */
    int cell=0;float lit[64];for(int i=0;i<64;i++)lit[i]=1e9f;
    for(int i=0;i<P->n&&cell<64;i++)for(int j=0;j<P->p[i].inc&&cell<64;j++)lit[cell++]=P->p[i].land;
    for(int i=0;i<slots;i++){
        float x=r.x+i*(cw+gap)+(i>=24?cap_gap:0);
        Rectangle c={roundf(x),roundf(y),roundf(x+cw)-roundf(x),roundf(ch)};
        bool on=i<filled&&t>=lit[i<64?i:63];
        if(i<24){
            Color off=ev_mix(ev_cell_off,(Color){20,58,66,255},weights),full=ev_mix(ev_mint,ev_gold,weights);
            ev_box(c,ev_fade(on?full:off,a),EV_BASE);
            float flash=on?1-ev_sat((t-lit[i])/.4f):0;if(flash>0)ev_box(c,ev_fade(WHITE,.55f*flash),EV_BASE);
        }else if(on){
            ev_box(c,ev_fade(ev_alarm,a*.85f),EV_BASE);
        }else ev_frame(c,1,ev_fade(ev_line,a),EV_BASE);
    }
    if(capped&&filled>24){
        float x=r.x+24*(cw+gap)-gap+cap_gap/2;
        ev_box((Rectangle){x-1.5f*s,y-6*s,3*s,ch+12*s},ev_fade(ev_alarm,a),EV_BASE);
    }
    /* below: what counts, then the two weights */
    float legend=a*(1-weights);
    if(legend>0)ev_text(EV_CODE,L->wide?"KNIGHT, BISHOP +1   ROOK +2   QUEEN +4   PAWN, KING 0   (24 = ALL OF THEM)":L->big?"N B +1  R +2  Q +4  P K 0":"N, B +1   R +2   Q +4   P, K 0",
            r.x,X->weight_mg.y+(X->weight_mg.size-L->note_px)/2,L->note_px,ev_fade(ev_muted,legend),EV_LEFT,EV_BASE);
    if(weights>0&&b){
        for(int i=0;i<2;i++){ev_run_part(&X->weight_mg,i,weights,EV_BASE);ev_run_part(&X->weight_eg,i,weights,EV_BASE);}
    }
}

/* ---- the taper: the blend written out ---- */
static void ev_draw_taper(const EvLayout *L,const LabEvalBreakdown *b,const EvLines *X,float t){
    Rectangle r=L->taper;float a=ev_ramp(t,.45f,.5f);
    ev_text(EV_CODE,"TAPER",r.x,r.y,L->sec_title_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    if(!L->big)ev_text(EV_CODE,L->wide?"(MIDDLEGAME x PHASE + ENDGAME x (24 - PHASE)) / 24":"(MG x PHASE + EG x (24 - PHASE)) / 24",
            r.x,r.y+(L->wide?22:20)*L->s,L->note_px,ev_fade(ev_muted,a*.9f),EV_LEFT,EV_BASE);
    if(!b||t<EV_TAPER)return;
    const EvRun *F=&X->formula,*R=&X->result;
    /* brackets and operators first; each number when it lands */
    static const float lands[9]={0,EV_TAPER+.05f,0,EV_TAPER+.25f,0,EV_TAPER+.45f,0,EV_TAPER+.65f,0};
    for(int i=0;i<F->n;i++)ev_run_part(F,i,lands[i]>0?ev_ramp(t,lands[i]+EV_FLY,.06f):ev_ramp(t,EV_TAPER,.25f),EV_BASE);
    ev_fly(&X->sum_mg,4,F,1,t,lands[1]);
    ev_fly(&X->weight_mg,1,F,3,t,lands[3]);
    ev_fly(&X->sum_eg,4,F,5,t,lands[5]);
    ev_fly(&X->weight_eg,1,F,7,t,lands[7]);
    float tn=EV_TAPER+1.0f,ts=EV_TAPER+1.2f;
    ev_run_part(R,0,ev_ramp(t,tn,.15f),EV_BASE);ev_run_part(R,1,ev_ramp(t,tn,.15f),EV_BASE);
    ev_run_part(R,2,ev_ramp(t,ts,.15f),EV_BASE);ev_run_part(R,3,ev_ramp(t,ts,.15f),EV_BASE);
}

/* ---- the score ---- */
static float ev_bar_at(float cp){float v=fminf(1,fabsf(cp)/1000.f);return (cp<0?-1:1)*sqrtf(v);} /* signed square root of up to ten pawns */
static void ev_draw_score(const EvLayout *L,const LabEvalBreakdown *b,const EvLines *X,float t){
    Rectangle r=L->score;float s=L->s,a=ev_ramp(t,.5f,.5f);
    ev_text(EV_CODE,"EVALUATION",r.x,r.y,L->sec_title_px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    if(!L->big)ev_text(EV_CODE,L->wide?"WHITE-RELATIVE CENTIPAWNS (100 = A PAWN)":"CENTIPAWNS, WHITE",r.x+r.width,r.y,L->note_px,ev_fade(ev_muted,a),EV_RIGHT,EV_BASE);
    /* the bar: -10 .. +10 pawns on a square-root scale, Black's end left, White's right */
    float bx,bw,by,bh=(L->wide?14:10)*s,side=ev_width(EV_CODE,"BLACK",L->note_px)+10*s;
    if(L->wide){bx=r.x+300*s+side;bw=r.x+r.width-side-bx;by=r.y+48*s;}
    else if(L->big){bx=r.x+side;bw=r.width-2*side;by=r.y+(30+L->score_px/s+12)*s;}
    else{bx=r.x+side;bw=r.width-2*side;by=r.y+(20+L->score_px/s+14)*s;}
    float centre=bx+bw/2;
    ev_box((Rectangle){bx,by,bw,bh},ev_fade(ev_cell_off,a),EV_BASE);
    ev_text(EV_CODE,"BLACK",bx-8*s,by+(bh-L->note_px)/2,L->note_px,ev_fade(ev_orange,a),EV_RIGHT,EV_BASE);
    ev_text(EV_CODE,"WHITE",bx+bw+8*s,by+(bh-L->note_px)/2,L->note_px,ev_fade(ev_green,a),EV_LEFT,EV_BASE);
    static const int ticks[7]={-1000,-400,-100,0,100,400,1000};static const char *const tick_names[7]={"-10","-4","-1","0","+1","+4","+10"};
    for(int i=0;i<7;i++){
        float x=centre+ev_bar_at((float)ticks[i])*bw/2;
        ev_box((Rectangle){roundf(x)-(i==3?1:0)*s-fmaxf(1,.5f*s),by-(i==3?5:2)*s,fmaxf(1,s)*(i==3?2:1),bh+(i==3?10:4)*s},ev_fade(i==3?ev_ink:ev_line,a),EV_BASE);
        ev_text(EV_CODE,tick_names[i],x,by+bh+5*s,L->note_px,ev_fade(ev_muted,a),EV_CENTRE,EV_BASE);
    }
    if(!b||t<EV_SCORE)return;
    float fill=ev_out((t-(EV_SCORE+.3f))/.6f),end=ev_bar_at((float)b->score)*bw/2*fill;
    Color colour=ev_score_colour((float)b->score);
    if(fabsf(end)>.5f)ev_box((Rectangle){end<0?centre+end:centre,by,fabsf(end),bh},colour,EV_BASE);
    ev_box((Rectangle){centre+end-1.5f*s,by-6*s,3*s,bh+12*s},ev_fade(ev_gold,fill),EV_BASE);
    /* the number lands from the formula */
    const EvRun *B=&X->big;
    if(t>=EV_SCORE+EV_FLY){
        float settle=ev_out((t-(EV_SCORE+EV_FLY))/.35f);
        ev_run_part(B,0,1,EV_BASE);
        float glow=1-settle;if(glow>0)ev_text(B->font,B->s[0],B->x[0],B->y,B->size,ev_fade(WHITE,.35f*glow),EV_LEFT,EV_TOP);
        ev_text(EV_CODE,"cp",B->x[0]+B->w[0]+6*s,B->y+B->size-L->sec_px*1.25f,L->sec_px,ev_fade(ev_muted,settle),EV_LEFT,EV_BASE);
    }else ev_fly(&X->result,3,B,0,t,EV_SCORE);
}

static void ev_draw_legend(const EvLayout *L,float t){
    if(L->big){ /* one line under the board: what the lights mean */
        float a=ev_ramp(t,EV_TALLY0,.5f),x=L->legend.x,y=L->legend.y,px=L->legend_px;
        float w=ev_text(EV_CODE,"LIGHTS: ",x,y,px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
        w+=ev_text(EV_CODE,"GREEN HELPS WHITE",x+w,y,px,ev_fade(ev_green,a),EV_LEFT,EV_BASE);
        ev_text(EV_CODE,"   ORANGE HELPS BLACK",x+w,y,px,ev_fade(ev_orange,a),EV_LEFT,EV_BASE);
        return;
    }
    if(!L->wide)return;
    float a=ev_ramp(t,EV_TALLY0,.5f),s=L->s,x=L->legend.x,y=L->legend.y,px=L->legend_px;
    float w=ev_text(EV_CODE,"ON EACH PIECE: ",x,y,px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    w+=ev_text(EV_CODE,"MIDDLEGAME VALUE",x+w,y,px,ev_fade(ev_gold,a),EV_LEFT,EV_BASE);
    w+=ev_text(EV_CODE," (TOP)   ",x+w,y,px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    w+=ev_text(EV_CODE,"ENDGAME VALUE",x+w,y,px,ev_fade(ev_cyan,a),EV_LEFT,EV_BASE);
    ev_text(EV_CODE," (BOTTOM)",x+w,y,px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    y+=px*1.7f;
    w=ev_text(EV_CODE,"LIGHTS: SQUARE BONUS AT THIS GAME PHASE   ",x,y,px,ev_fade(ev_muted,a),EV_LEFT,EV_BASE);
    w+=ev_text(EV_CODE,"GREEN HELPS WHITE",x+w,y,px,ev_fade(ev_green,a),EV_LEFT,EV_BASE);
    ev_text(EV_CODE,"   ORANGE HELPS BLACK",x+w,y,px,ev_fade(ev_orange,a),EV_LEFT,EV_BASE);
    (void)s;
}

/* Values on their way from the squares to the sums. */
static void ev_draw_chips(const EvLayout *L,const EvPlan *P,float t){
    char text[16];
    for(int i=0;i<P->n;i++){
        const EvPiece *e=&P->p[i];if(t<e->depart||t>=e->land)continue;
        float p=ev_inout((t-e->depart)/(e->land-e->depart)),size=ev_lerp(L->num_px,L->l_num_px,p);
        Rectangle r=ev_square(L,e->sq);
        for(int eg=0;eg<2;eg++){
            snprintf(text,sizeof text,"%d",eg?e->eg:e->mg);
            int align;Vector2 from=ev_num_at(L,r,eg,&align),to=ev_cell_at(L,e->type,e->side,eg);
            float w0=ev_width(EV_CODE,text,L->num_px),w1=ev_width(EV_CODE,text,L->l_num_px);
            float x0=align==EV_CENTRE?from.x:align==EV_RIGHT?from.x-w0/2:from.x+w0/2;
            Vector2 at=ev_arc((Vector2){x0,from.y},(Vector2){to.x-w1/2,to.y},p,.16f);
            ev_text_sh(EV_CODE,text,at.x,at.y,size,ev_fade(eg?ev_cyan:ev_gold,1-.3f*ev_ramp(p,.85f,.15f)),EV_CENTRE,EV_TOP);
        }
    }
}

static void ev_draw_view(const char board[64],const LabEvalBreakdown *b,float t,Rectangle area,Font body,Font code,const char *title){
    if(!board||area.width<=0||area.height<=0)return;
    lab_eval_tables();
    if(!ev_atlas_tried)ev_atlas_build();
    if(!ev_big_tried)ev_big_load();
    ev_font[EV_CODE]=code;ev_font[EV_BODY]=body;ev_font[EV_BIG]=ev_big_ready?ev_big:code;
    if(!(t>=0))t=0;if(t>LAB_EVAL_SECONDS)t=LAB_EVAL_SECONDS;
    bool valid=b&&b->valid;
    EvLayout L;ev_layout(&L,area);
    EvPlan P;
    if(valid)ev_plan(board,b,&P);else{memset(&P,0,sizeof P);memset(P.group_of,-1,sizeof P.group_of);P.d=1;P.valid=false;}
    EvTally T;ev_tally(&P,t,&T);
    ev_box(area,ev_bg,EV_BASE);
    ev_draw_header(&L,title,t,valid);
    ev_draw_board(&L,board,valid?b:NULL,&P,t);
    /* the big layout's column shows its second page from the taper on: the first fades out in the 0.3 s
     * before it, the second in over the 0.3 s after */
    float second=L.big&&valid?ev_ramp(t,EV_TAPER,.3f):0,first=L.big&&valid?1-ev_ramp(t,EV_TAPER-.3f,.3f):1;
    ev_alpha=first;
    if(ev_alpha>0)ev_draw_ledger(&L,&P,&T,t);
    if(valid){
        EvLines X;ev_lines(&L,b,&X);
        if(ev_alpha>0){ev_draw_mid(&L,&P,b,&X,t);ev_draw_phase(&L,&P,b,&T,&X,t);}
        if(L.big){
            EvLayout L2=L;L2.mid=L.mid2;L2.phase=L.phase2;
            EvLines X2;ev_lines(&L2,b,&X2);
            ev_alpha=second;
            if(ev_alpha>0){ev_draw_mid(&L2,&P,b,&X2,t);ev_draw_phase(&L2,&P,b,&T,&X2,t);ev_draw_taper(&L2,b,&X2,t);ev_draw_score(&L2,b,&X2,t);}
        }else{ev_draw_taper(&L,b,&X,t);ev_draw_score(&L,b,&X,t);}
        ev_alpha=1;
        ev_draw_legend(&L,t);ev_draw_chips(&L,&P,t);
    }else{
        float a=ev_ramp(t,.3f,.4f);
        if(L.big){ /* the column is narrower than the line at 24 px */
            ev_text(EV_BODY,"This board holds a square that",L.mid.x,L.mid.y,L.sec_px,ev_fade(ev_alarm,a),EV_LEFT,EV_BASE);
            ev_text(EV_BODY,"is not a piece letter: the",L.mid.x,L.mid.y+L.sec_px*1.4f,L.sec_px,ev_fade(ev_alarm,a),EV_LEFT,EV_BASE);
            ev_text(EV_BODY,"evaluation cannot read it.",L.mid.x,L.mid.y+L.sec_px*2.8f,L.sec_px,ev_fade(ev_alarm,a),EV_LEFT,EV_BASE);
        }else{
        ev_text(EV_BODY,"This board holds a square that is not a piece letter:",L.mid.x,L.mid.y,L.sec_px,ev_fade(ev_alarm,a),EV_LEFT,EV_BASE);
        ev_text(EV_BODY,"the evaluation cannot read it.",L.mid.x,L.mid.y+L.sec_px*1.4f,L.sec_px,ev_fade(ev_alarm,a),EV_LEFT,EV_BASE);
        }
    }
    ev_alpha=1;
    ev_flush();
}

void lab_eval_draw(const char board[64],const LabEvalBreakdown *b,float t,Rectangle area,Font body,Font code,const char *title){
    ev_large=false;
    ev_draw_view(board,b,t,area,body,code,title);
}

void lab_eval_draw_large(const char board[64],const LabEvalBreakdown *b,float t,Rectangle area,Font body,Font code,const char *title){
    ev_large=true;
    ev_draw_view(board,b,t,area,body,code,title);
    ev_large=false;
}

void lab_eval_release(void){
    if(ev_atlas_ready)UnloadTexture(ev_atlas);
    ev_atlas=(Texture2D){0};ev_atlas_ready=ev_atlas_tried=false;
    if(ev_big_ready)UnloadFont(ev_big);
    ev_big=(Font){0};ev_big_ready=ev_big_tried=false;
}

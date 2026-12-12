/* The secondary chess screen deliberately reuses the existing chess lab look.
 * Board/evaluation/stats layout is adapted from ui.c; pieces are drawn by the
 * unmodified pieces.c used by make run and make botfight. No engine code links
 * into this presentation view. */
#include "secondary_board.h"
#include "acquisition_model.h"
#include "piece_atlas.h"
#include "../../pieces.h"
#include "../quality.h"
#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { TILE_SIZE=64, BOARD_LEFT=64, BOARD_TOP=118, BOARD_EXTENT=512,
       PANEL_LEFT=592, PANEL_TOP=118, PANEL_EXTENT=416, PANEL_BOTTOM=748 };
/* Exact existing ui.c palette. */
static const Color background={9,17,13,255},ink={221,239,213,255},accent={124,215,128,255},
    muted={126,151,131,255},warning={238,184,95,255},panel={16,29,21,255},edge={48,76,54,255};

static unsigned char piece_byte(char p){
    const char *types=" PNBRQK",*found=strchr(types,toupper((unsigned char)p));
    if(!found||p==' '||!p)return 0;
    return (unsigned char)((found-types)|(islower((unsigned char)p)?8:0));
}
/* secondary.piece_sprites (original 0): pieces.c paints a piece as up to ~140
 * one-pixel-grid rectangles (outline, then fill), so a full board was ~4,500
 * rectangles a frame. Each of the
 * twelve pieces is painted once, by that same code, into a cell of an atlas
 * (piece_atlas.c, one row of 64 px cells at draw_piece's own scale for a 64 px
 * square: 64 / 16, at most 3); a square then takes one textured quad. Same
 * pixels: the art is opaque axis-aligned rectangles on whole pixels, the atlas
 * is copied 1:1 with point sampling, and its empty texels (alpha 0) leave the
 * square untouched. */
static PieceAtlas sprites;
static bool sprites_ready;
static void build_sprites(void){
    static const int cell[1]={TILE_SIZE},scale[1]={3};
    sprites_ready=piece_atlas_build(&sprites,cell,scale,NULL,1);   /* NULL: pieces.c's own outline */
}
static bool use_sprites;
static void piece(unsigned char p,int x,int y){
    int type=p&7;
    if(type<1||type>6)return;
    if(!use_sprites){draw_piece(p,x,y,TILE_SIZE);return;}
    DrawTextureRec(sprites.target.texture,piece_atlas_source(&sprites,0,p),(Vector2){(float)x,(float)y},WHITE);
}
static void fit_text(const char *text,int x,int y,int size,int width,Color color){
    while(size>10&&MeasureText(text,size)>width)size--;
    DrawText(text,x,y,size,color);
}
static void count_text(uint64_t count,char result[32]){
    char plain[24];snprintf(plain,sizeof(plain),"%" PRIu64,count);
    int length=(int)strlen(plain),out=0;
    for(int i=0;i<length;i++){if(i>0&&(length-i)%3==0)result[out++]=',';result[out++]=plain[i];}result[out]=0;
}
static void counter(const char *label,uint64_t value,int x,int y,int width,bool available){
    char number[32];if(available)count_text(value,number);else snprintf(number,sizeof(number),"--");
    DrawText(label,x,y,12,muted);fit_text(number,x,y+16,18,width,ink);
}
static void evaluation(int centipawns){
    /* Identical linear +/-10 pawn scale to ui_evaluation(). */
    float clipped=fminf(1000,fmaxf(-1000,(float)centipawns));
    float white_share=.5f+clipped/2000;
    int split=BOARD_TOP+(int)((1-white_share)*BOARD_EXTENT),x=14,width=14;
    DrawRectangle(x,BOARD_TOP,width,BOARD_EXTENT,panel);
    DrawRectangle(x,split,width,BOARD_TOP+BOARD_EXTENT-split,ink);
    DrawRectangleLines(x,BOARD_TOP,width,BOARD_EXTENT,accent);
    DrawLine(x-3,split,x+width+3,split,warning);
    DrawText("EVAL",5,BOARD_TOP+BOARD_EXTENT+10,14,muted);
    const char *label=centipawns>=30000?"+MATE":centipawns<=-30000?"-MATE":TextFormat("%+.2f",centipawns/100.0);
    DrawText(label,4,BOARD_TOP-24,15,warning);
}
static void side_names(const LabSnapshot *s){
    const char *black=TextFormat("BLACK / %s",s->bot_black);
    fit_text(black,BOARD_LEFT,BOARD_TOP-32,17,BOARD_EXTENT,ink);
    const char *white=TextFormat("WHITE / %s",s->bot_white);
    fit_text(white,BOARD_LEFT,BOARD_TOP+BOARD_EXTENT+45,17,BOARD_EXTENT,ink);
    int own_y=s->root_side?BOARD_TOP-48:BOARD_TOP+BOARD_EXTENT+69;
    /* As in botfight's orange side arrow: board orientation stays fixed. */
    DrawText("> YOUR BOT",BOARD_LEFT,own_y,15,warning);
}
static void board(const LabSnapshot *s,bool scan){
    int from=-1,to=-1;
    bool moved=s->move_from>=0;   /* the talk's live board has no move (move_from -1) */
    if(scan&&moved){from=s->move_from;to=s->move_to;}
    else if(s->current_ply>0){
        const char *before=s->pv_board[s->current_ply-1],*after=s->pv_board[s->current_ply];
        for(int i=0;i<64;i++)if(before[i]!=after[i]){if(after[i]==' ')from=i;else to=i;}
    }
    /* Three passes over the squares (tiles, pieces, marks) instead of one, so
     * that the pieces share one texture and go to the GPU as one draw. Every
     * pixel still receives the same layers in the same order: a piece stays
     * inside its square (columns 13-50, rows 10-50 of 64), the scan frame keeps
     * to the 3-pixel band inset 2 from the edge, and the dot marks an empty square. */
    bool last_move=!scan?s->current_ply>0:s->phase_time>=20;
    use_sprites=sprites_ready&&lab_quality("secondary.piece_sprites",0)>.5f;
    for(int pass=0;pass<3;pass++)for(int rank=0;rank<8;rank++)for(int file=0;file<8;file++){
        int square=rank*8+file;
        int x=BOARD_LEFT+file*TILE_SIZE,y=BOARD_TOP+(7-rank)*TILE_SIZE;
        bool known=!scan||(s->acquisition.revealed&(UINT64_C(1)<<square))||(moved&&s->phase_time>=2&&square==s->move_to);
        if(pass==0){
            Color tile=(rank+file)%2==0?(Color){22,41,30,255}:(Color){49,73,49,255};
            DrawRectangle(x,y,TILE_SIZE,TILE_SIZE,tile);
            if(last_move&&(square==from||square==to))DrawRectangle(x,y,TILE_SIZE,TILE_SIZE,(Color){133,177,83,45});
        }else if(pass==1){
            if(known)piece(piece_byte(scan?(square==s->move_to?s->final_board[square]:s->acquisition.pieces[square]):s->board[square]),x,y);
        }else{
            if(!known)DrawCircle(x+TILE_SIZE/2,y+TILE_SIZE/2,1,edge);
            bool active_scan=false;for(int chain=0;chain<4;chain++)if(scan&&s->phase_time>=5&&s->phase_time<20&&square==s->acquisition.chain[chain].square)active_scan=true;
            bool selected=scan&&moved&&square==s->move_to&&s->phase_time>=20;
            if(active_scan||selected)DrawRectangleLinesEx((Rectangle){x+2,y+2,TILE_SIZE-4,TILE_SIZE-4},3,selected?warning:accent);
        }
    }
    DrawRectangleLines(BOARD_LEFT-1,BOARD_TOP-1,BOARD_EXTENT+2,BOARD_EXTENT+2,edge);
    for(int i=0;i<8;i++){
        DrawText(TextFormat("%c",'A'+i),BOARD_LEFT+i*TILE_SIZE+26,BOARD_TOP+BOARD_EXTENT+10,18,muted);
        DrawText(TextFormat("%d",8-i),BOARD_LEFT-22,BOARD_TOP+i*TILE_SIZE+23,18,muted);
    }
    if(!scan||moved){evaluation(s->score_cp);side_names(s);}   /* the stored search's score and bots: not of a live board */
}
static void statistics(const LabSnapshot *s){
    const LabSearchStats *st=&s->stats;
    bool have=st->available!=0;
    int x=PANEL_LEFT+16,width=PANEL_EXTENT-32,column=(width-20)/2,right=x+column+20;
    DrawRectangle(PANEL_LEFT,PANEL_TOP,PANEL_EXTENT,PANEL_BOTTOM-PANEL_TOP,panel);
    DrawRectangleLines(PANEL_LEFT,PANEL_TOP,PANEL_EXTENT,PANEL_BOTTOM-PANEL_TOP,edge);
    DrawText("ITERATION STATISTICS",x,134,21,accent);
    fit_text(s->root_side?s->bot_black:s->bot_white,x,164,15,width,muted);
    DrawText("ITERATIVE DEEPENING",x,192,15,accent);
    int current=have?st->current_depth:s->iteration,completed=have?st->completed_depth:s->iteration;
    int maximum=s->search_max_depth>0?s->search_max_depth:(s->live_game?10:8);
    DrawText(TextFormat("Depth %d / max %d   done %d",current,maximum,completed),x,215,17,ink);
    if(have){
        DrawText(TextFormat("Iteration %.3fs / last %.3fs",st->iteration_seconds,st->last_iteration_seconds),x,242,14,muted);
        DrawText(TextFormat("Total search time  %.3fs",st->seconds),x,266,17,ink);
    }else{
        DrawText("Iteration -- / last --",x,242,14,muted);DrawText("Total search time  --",x,266,17,ink);
    }
    double budget=have?st->time_ms/1000.0:0;
    double fraction=have&&budget>0&&st->budget_active?st->budget_seconds/budget:0;
    DrawText(!have?"BUDGET --":budget>0?TextFormat("BUDGET %.3fs / %.1f%%",budget,fraction*100):"BUDGET UNLIMITED",x,296,15,muted);
    DrawRectangle(x,318,width,10,edge);
    DrawRectangle(x,318,(int)(fmin(1,fmax(0,fraction))*width),10,fraction>1?warning:accent);
    const char *overrun=!have?"Overshoot --":st->budget_active
        ?TextFormat("Overshoot +%.3fs / +%.1f%%",st->overrun_seconds,budget>0?st->overrun_seconds/budget*100:0)
        :budget>0?"Budget not active / bot may ignore it":"Overshoot -- / no time limit";
    fit_text(overrun,x,337,13,width,have&&st->overrun_seconds>0?warning:muted);
    DrawLine(x,378,x+width,378,edge);
    long double total=powl(30.0L,maximum);
    DrawText(TextFormat("EST. LEAVES / 30^MAX: %.3Lg",total),x,391,13,muted);
    long double coverage=have?((long double)st->leaves_visited+st->estimated_leaves_pruned)/total:0;
    DrawRectangle(x,413,width,8,edge);DrawRectangle(x,413,(int)(fminl(1,fmaxl(0,coverage))*width),8,accent);
    fit_text(have?TextFormat("%.2f%% / cumulative counts, rough estimate",(double)coverage*100):"Coverage -- / leaf counters not recorded",x,429,12,width,muted);
    DrawText("SEARCH COUNTS",x,453,15,accent);DrawText("TRANSPOSITION TABLE",right,453,15,accent);
    counter("NODES VISITED",st->nodes_visited,x,477,column,have);
    counter("SKIPPED CHILDREN",st->nodes_pruned,x,515,column,have);
    counter("LEAVES VISITED",st->leaves_visited,x,553,column,have);
    counter("EST. LEAVES PRUNED",st->estimated_leaves_pruned,x,591,column,have);
    counter("TRACE CANDIDATES",(uint64_t)s->candidates,x,629,column,true);
    counter("TT NODES / NEW SLOTS",st->tt_nodes,right,477,column,have);
    counter("TT HITS",st->tt_hits,right,515,column,have);
    counter("TT UPDATES",st->tt_updates,right,553,column,have);
    counter("TT EVICTIONS",st->tt_evictions,right,591,column,have);
    counter("TT MOVE HINTS",st->tt_hints,right,629,column,have);
    DrawLine(x,671,x+width,671,edge);
    char slots[32];count_text(st->table_count,slots);
    fit_text(have?TextFormat("TT capacity %s slots / %.1f MiB",slots,st->table_bytes/1048576.0):"TT capacity -- / not recorded",x,679,12,width,muted);
    double rate=have&&st->seconds>0?st->nodes_visited/st->seconds:0;
    double micros=have&&st->nodes_visited?st->seconds*1e6/st->nodes_visited:0;
    fit_text(have?TextFormat("%.0f nodes/s / %.3f us/node",rate,micros):"-- nodes/s / -- us/node",x,699,15,width,ink);
    DrawText("Counters / evaluation: completed iterations",x,727,11,muted);
}
static void scan_statistics(const LabSnapshot *s){
    int x=PANEL_LEFT+20,width=PANEL_EXTENT-40;
    DrawRectangle(PANEL_LEFT,PANEL_TOP,PANEL_EXTENT,PANEL_BOTTOM-PANEL_TOP,panel);
    DrawRectangleLines(PANEL_LEFT,PANEL_TOP,PANEL_EXTENT,PANEL_BOTTOM-PANEL_TOP,edge);
    const char *stage=s->phase_time<2?"IDENTIFY TAG":s->phase_time<5?"EXPAND ARRAY":s->phase_time<20?"SCANNING BOARD":"POSITION COMPLETE";
    DrawText(stage,x,138,21,accent);
    DrawText(TextFormat("%d / 64 squares read",s->scan_index),x,179,23,ink);
    DrawRectangle(x,219,width,10,edge);DrawRectangle(x,219,(int)(width*s->scan_index/64.f),10,accent);
    DrawText("16 ANTENNA BOARDS",x,257,16,accent);
    for(int row=0;row<4;row++)for(int col=0;col<4;col++){
        int done=0;for(int dy=0;dy<2;dy++)for(int dx=0;dx<2;dx++)done+=(s->acquisition.revealed>>( (row*2+dy)*8+col*2+dx))&1;
        Rectangle r={x+col*91,290+row*43,81,32};
        DrawRectangleRec(r,done==4?(Color){35,61,40,255}:panel);DrawRectangleLinesEx(r,1,done?accent:edge);
        DrawText(TextFormat("%02d / %d",row*4+col+1,done),(int)r.x+11,(int)r.y+9,14,done?accent:muted);
    }
    DrawLine(x,485,x+width,485,edge);
    if(s->scan_index>=64&&s->phase_time>=20&&s->move_from<0){   /* the talk's live board: no move */
        DrawText("BOARD READ",x,507,16,accent);
        DrawText(TextFormat("%d pieces",s->acquisition.occupied),x,541,29,warning);
    }else if(s->scan_index>=64&&s->phase_time>=20){
        DrawText("DETECTED MOVE",x,507,16,accent);
        DrawText(s->detected_san[0]?s->detected_san:s->pv_san[0],x,541,29,warning);
        DrawText(TextFormat("%c%d -> %c%d",'A'+s->move_from%8,1+s->move_from/8,'A'+s->move_to%8,1+s->move_to/8),x+130,550,18,ink);
    }else{
        DrawText("COLLECTING BOARD STATE",x,507,16,accent);
        if(s->move_from>=0)DrawText("Move detection: scan incomplete",x,550,17,muted);   /* a live board looks for no move */
    }
    DrawText("FOUR CHAIN SCHEDULER",x,635,14,accent);
    /* paced (scan.board_ms_per_s): a chain switching its antenna or holding the field on says so, not "OK" */
    bool paced=s->acquisition.modeled&&!s->acquisition.recording&&acq_board_ms_per_s()>0;
    for(int chain=0;chain<4;chain++){
        const AcqEvent *e=&s->acquisition.chain[chain];
        bool step=paced&&(e->operation==ACQ_MUX||e->operation==ACQ_FIELD);
        DrawText(TextFormat("C%d  %c%d  %s",chain+1,'A'+e->square%8,1+e->square/8,step?acq_operation_name(e->operation):acq_status_name(e->status)),x,658+chain*17,14,ink);
    }
    if(s->acquisition.replay_rejected)fit_text(s->acquisition.source,x,724,14,width,warning);
    else if(paced)DrawText("Modeled reads / the firmware's timing",x,724,14,muted);   /* scan.board_ms_per_s */
    else DrawText(s->acquisition.modeled?"Modeled NFC-A inventory / 15 s replay":"Recorded NFC-A events / 15 s replay",x,724,14,muted);
}
/* inspect lane: any position in the board view's style (secondary_inspect.c): 512 x 512 at
 * left,top, the move from -> to tinted as the PV board tints it (-1: none), coordinates. */
void secondary_board_position(const char cells[64],int from,int to,int left,int top){
    use_sprites=sprites_ready&&lab_quality("secondary.piece_sprites",0)>.5f;
    for(int pass=0;pass<2;pass++)for(int rank=0;rank<8;rank++)for(int file=0;file<8;file++){
        int square=rank*8+file,x=left+file*TILE_SIZE,y=top+(7-rank)*TILE_SIZE;
        if(pass==0){
            DrawRectangle(x,y,TILE_SIZE,TILE_SIZE,(rank+file)%2==0?(Color){22,41,30,255}:(Color){49,73,49,255});
            if(square==from||square==to)DrawRectangle(x,y,TILE_SIZE,TILE_SIZE,(Color){133,177,83,45});
            if(square==to)DrawRectangleLinesEx((Rectangle){x+2,y+2,TILE_SIZE-4,TILE_SIZE-4},3,warning);
        }else piece(piece_byte(cells[square]),x,y);
    }
    DrawRectangleLines(left-1,top-1,BOARD_EXTENT+2,BOARD_EXTENT+2,edge);
    for(int i=0;i<8;i++){
        DrawText(TextFormat("%c",'A'+i),left+i*TILE_SIZE+26,top+BOARD_EXTENT+8,18,muted);
        DrawText(TextFormat("%d",8-i),left-22,top+i*TILE_SIZE+23,18,muted);
    }
}
bool secondary_board_init(Font body,Font mono){(void)body;(void)mono;build_sprites();return true;}
void secondary_board_draw(const LabSnapshot *s,int width,int height){
    (void)width;(void)height;if(!s)return;
    ClearBackground(background);bool scan=s->phase==LAB_PHASE_SCAN;
    DrawText(scan?"ECE453 / BOARD SCAN":"ECE453 / CHESS SEARCH",24,20,24,accent);
    DrawText(scan?"Four chains / four active antennas":s->live_game?"Live game / iteration playback":"Recorded search",24,52,15,muted);
    board(s,scan);
    if(scan)scan_statistics(s);else statistics(s);
    if(scan){
        DrawText("16 boards / 64 squares",BOARD_LEFT,733,15,muted);
    }else{
        int x=BOARD_LEFT;DrawText("PV",x,733,15,accent);x+=34;
        int size=15,total=0;
        do{
            total=0;for(int i=0;i<s->pv_length;i++)total+=MeasureText(s->pv_san[i],size)+12;
            if(total<=BOARD_EXTENT-34||size<=10)break;
            size--;
        }while(size>10);
        BeginScissorMode(BOARD_LEFT+34,730,BOARD_EXTENT-34,23);
        for(int i=0;i<s->pv_length;i++){
            DrawText(s->pv_san[i],x,733,size,i+1==s->current_ply?warning:muted);
            x+=MeasureText(s->pv_san[i],size)+12;
        }
        EndScissorMode();
    }
}
void secondary_board_close(void){piece_atlas_free(&sprites);sprites_ready=false;}

/* The second display's search tree inspector (inspect lane; see secondary_inspect.h).
 * Everything shown arrives in LabSnapshot.inspect (the primary derives it from the recorded
 * search, inspect_position.c); this file only draws it, in the board view's style. */
#include "secondary_inspect.h"
#include "secondary_board.h"
#include "eval_view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Color background={9,17,13,255},ink={221,239,213,255},accent={124,215,128,255},
    muted={126,151,131,255},warning={238,184,95,255},panel={16,29,21,255},edge={48,76,54,255};
static Font body_font,code_font;
static struct {
    uint32_t generation;double started;   /* the selection on screen and when it appeared */
    char board[64],path[LAB_INSPECT_PATH_CHARS];int ply,depth; /* ...and what it was: the primary's generation restarts at 1 with every run */
    LabEvalBreakdown eval;bool eval_ready;
    uint32_t captured_generation;int captures_done;
} view;

void secondary_inspect_init(Font body,Font code){body_font=body;code_font=code;}
bool secondary_inspect_active(const LabSnapshot *s){return s&&s->phase==LAB_PHASE_TREE&&s->inspect.active;}

static const char *kind_word(int kind){
    switch(kind){
    case LAB_INSPECT_ROOT:return "ROOT";case LAB_INSPECT_SEARCHED:return "SEARCHED";case LAB_INSPECT_PRUNED:return "PRUNED";
    case LAB_INSPECT_TT:return "TRANSPOSITION TABLE HIT";case LAB_INSPECT_LEAF:return "LEAF / FINAL POSITION";
    case LAB_INSPECT_QUIESCENCE:return "QUIESCENCE";case LAB_INSPECT_UNKNOWN:return "VERDICT NOT RECORDED";
    case LAB_INSPECT_TERMINAL:return "GAME OVER IN THIS LINE";case LAB_INSPECT_ABORTED:return "ABORTED";default:return "NODE";
    }
}
static Color kind_color(int kind){
    switch(kind){
    case LAB_INSPECT_PRUNED:return (Color){255,96,96,255};case LAB_INSPECT_TT:return (Color){109,175,255,255};
    case LAB_INSPECT_QUIESCENCE:return (Color){104,220,238,255};case LAB_INSPECT_LEAF:return (Color){255,209,115,255};
    case LAB_INSPECT_UNKNOWN:return (Color){170,180,176,255};case LAB_INSPECT_TERMINAL:return warning;default:return accent;
    }
}
static void score_text(int cp,char out[40]){
    if(cp==40000)snprintf(out,40,"no score");
    else if(cp>=32500||cp<=-32500)snprintf(out,40,"%s",cp>0?"+inf":"-inf");
    else if(cp>=31000||cp<=-31000)snprintf(out,40,"%s mates (ply %d)",cp>0?"White":"Black",32000-abs(cp));
    else snprintf(out,40,"%+.2f",cp/100.0);
}
static Color score_color(int cp){return cp==40000?muted:cp>15?(Color){108,247,172,255}:cp<-15?(Color){255,153,60,255}:(Color){200,224,96,255};}
/* Word-wrapped text in the default font; returns the y after it. */
static int wrap(const char *text,int x,int y,int size,int width,int line_h,int bottom,Color c){
    char line[256]="";int used=0;const char *p=text;
    while(*p&&y+line_h<=bottom+line_h/2){
        while(*p==' ')p++;
        const char *word_end=p;while(*word_end&&*word_end!=' ')word_end++;
        int word=(int)(word_end-p);char trial[256];
        snprintf(trial,sizeof(trial),"%.*s%s%.*s",used,line,used?" ":"",word,p);
        if(used&&MeasureText(trial,size)>width){DrawText(line,x,y,size,c);y+=line_h;used=0;continue;}
        snprintf(line,sizeof(line),"%s",trial);used=(int)strlen(line);p=word_end;
    }
    if(used&&y+line_h<=bottom+line_h/2){DrawText(line,x,y,size,c);y+=line_h;}
    return y;
}
static void depth_list(int mask,char *out,size_t size){
    size_t at=0;out[0]=0;
    for(int d=1;d<31&&at+8<size;d++){
        if(!(mask>>d&1))continue;
        int e=d;while(e+1<31&&(mask>>(e+1)&1))e++;
        if(e>=d+2)at+=(size_t)snprintf(out+at,size-at,"%s%d-%d",at?",":"",d,e);
        else{at+=(size_t)snprintf(out+at,size-at,"%s%d",at?",":"",d);e=d;}
        d=e;
    }
}
static const char *bound_word(const LabInspect *v){
    if(v->flags&4)return "lower bound (fail high)";
    if(v->flags&8)return "upper bound (fail low)";
    return v->score!=40000&&v->status==2?"exact":"";
}
static void header(const LabInspect *v){
    DrawText("ECE453 / SEARCH INSPECTOR",24,20,24,accent);
    char sub[200];snprintf(sub,sizeof(sub),"Selected on the search tree  /  ply %d  /  depth %d  /  %s to move  /  show paused",v->ply,v->depth,v->side_to_move?"Black":"White");
    DrawText(sub,24,52,15,muted);
}
static void board_layout(const LabInspect *v){
    header(v);
    secondary_board_position(v->board,v->move_from,v->move_to,64,118);
    /* the path from the root, under the board */
    DrawText("PATH",24,668,15,accent);
    wrap(v->path[0]?v->path:"(the root position)",72,668,15,504,19,748,v->path[0]?ink:muted);
    /* the panel */
    int x=608,width=384,y=134;
    DrawRectangle(592,118,416,630,panel);DrawRectangleLines(592,118,416,630,edge);
    Color kc=kind_color(v->kind);DrawText(kind_word(v->kind),x,y,21,kc);y+=32;
    DrawText(v->san[0]?v->san:"ROOT",x,y,34,ink);
    DrawText(TextFormat("ply %d  /  depth %d",v->ply,v->depth),x+MeasureText(v->san[0]?v->san:"ROOT",34)+18,y+14,15,muted);y+=46;
    char sc[40],ev[40],depths[64];score_text(v->score,sc);score_text(v->eval_cp,ev);depth_list(v->depths_mask,depths,sizeof(depths));
    const int value_x=x+118;
    DrawText("SCORE",x,y,13,muted);DrawText(TextFormat("%s (White)",sc),value_x,y-2,18,score_color(v->score));
    const char *bound=bound_word(v);if(*bound)DrawText(bound,value_x,y+20,13,muted);y+=bound[0]?44:28;
    DrawText("STATIC EVAL",x,y,13,muted);DrawText(ev,value_x,y-2,18,score_color(v->eval_cp));y+=28;
    DrawText("CHILDREN",x,y,13,muted);
    DrawText(v->children?TextFormat("%d recorded: %d searched, %d pruned",v->children,v->searched,v->skipped):"none recorded",value_x,y,15,ink);y+=24;
    DrawText("DEPTHS",x,y,13,muted);DrawText(TextFormat("recorded at %s%s",depths,(v->flags&16)?"   /   on the PV":""),value_x,y,15,ink);y+=26;
    DrawLine(x,y,x+width,y,edge);y+=12;
    DrawText("WHY",x,y,15,accent);y+=24;
    y=wrap(v->headline,x,y,17,width,21,736,ink)+6;
    for(int i=0;i<LAB_INSPECT_LINES&&v->lines[i][0]&&y<736;i++)y=wrap(v->lines[i],x,y,14,width,18,736,i==0?ink:(Color){190,212,186,255})+4;
}
/* A final position: the evaluation's own animated breakdown on the whole canvas (EVAL_VIEW.txt: its
 * boxy layout at full size, the fine print readable), the selection named in its title. */
static void eval_layout(const LabInspect *v,double t,int width,int height){
    /* (one line left of the stage tabs: about 62 characters at 1024 px) */
    char title[200];size_t n=strlen(v->path);const char *tail=n>34?v->path+n-34:v->path;
    if(n>34){const char *space=strchr(tail,' ');if(space)tail=space+1;} /* whole moves */
    snprintf(title,sizeof(title),"%s, depth %d ply %d: %s%s",v->kind==LAB_INSPECT_LEAF?"Final position":"Quiescence end",v->depth,v->ply,n>34?"... ":"",tail);
    if(!view.eval_ready){lab_eval_compute(v->board,&view.eval);view.eval_ready=true;}
    lab_eval_draw(v->board,&view.eval,(float)t,(Rectangle){0,0,(float)width,(float)height},body_font,code_font,title);
}
void secondary_inspect_draw(const LabSnapshot *s,int width,int height){
    if(!secondary_inspect_active(s))return;
    const LabInspect *v=&s->inspect;
    if(v->generation!=view.generation||memcmp(view.board,v->board,64)||strcmp(view.path,v->path)||view.ply!=v->ply||view.depth!=v->depth){
        view.generation=v->generation;view.started=GetTime();view.eval_ready=false;
        memcpy(view.board,v->board,64);snprintf(view.path,sizeof(view.path),"%s",v->path);view.ply=v->ply;view.depth=v->depth;
    }
    ClearBackground(background);
    if(v->eval_view)eval_layout(v,GetTime()-view.started,width>0?width:1024,height>0?height:768);else board_layout(v);
}
/* ---- measurement captures (LAB_INSPECT_CAPTURES) ---- */
static double capture_at(const LabSnapshot *s,int index){
    if(index==0)return .8;
    return s->inspect.eval_view?LAB_EVAL_SECONDS+1.0:3.0;
}
bool secondary_inspect_capture_due(const LabSnapshot *s){
    const char *dir=getenv("LAB_INSPECT_CAPTURES");
    if(!dir||!*dir||!secondary_inspect_active(s)||s->inspect.generation!=view.generation)return false;
    if(view.captured_generation!=view.generation){view.captured_generation=view.generation;view.captures_done=0;}
    return view.captures_done<2&&GetTime()-view.started>=capture_at(s,view.captures_done);
}
void secondary_inspect_capture(RenderTexture2D canvas,const LabSnapshot *s){
    if(!secondary_inspect_capture_due(s))return;
    const char *dir=getenv("LAB_INSPECT_CAPTURES");char path[1024];
    snprintf(path,sizeof(path),"%s/secondary_inspect_g%u_%s_%d.png",dir,s->inspect.generation,
             s->inspect.eval_view?"eval":s->inspect.kind==LAB_INSPECT_PRUNED?"pruned":"board",view.captures_done);
    Image im=LoadImageFromTexture(canvas.texture);ImageFlipVertical(&im);bool ok=ExportImage(im,path);UnloadImage(im);
    printf("Secondary inspect capture: %s %s\n",path,ok?"saved":"FAILED");fflush(stdout);
    view.captures_done++;
}

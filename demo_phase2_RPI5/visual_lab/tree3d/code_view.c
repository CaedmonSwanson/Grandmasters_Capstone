/* code_view.c - the SOURCE CODE window (code_view.h; design code.md 2.6-2.10), drawn on the pure
 * model of code_view_model.c (the manifest, the path resolver, the folder tree, a file's text).
 *
 * The window is {24,104,1552,1014} on the 1600x1200 canvas: a title bar, the explorer (a collapsible
 * tree of the eight top folders, a filter box, the legend), the pane (a file's code under a band with
 * its description, or a folder's page) and a status bar. Long lines scroll sideways in whole columns,
 * never cut silently: an amber mark at the right of a line that goes on, blue marks on the left of
 * lines with hidden text. Everything is drawn in three passes over one layout (all rectangles, then
 * all triangles and strokes, then all text) with opaque colours only, in whole rows and whole columns
 * (no scissor): a translucent pixel would reach the CRT darker than drawn. */
#include "code_view.h"
#include "code_view_model.h"
#include "../quality.h"
#include "rlgl.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* This file reads raylib's own input (see tree_ui.c): undo lab_input_redirect.h. */
#undef IsMouseButtonPressed
#undef IsMouseButtonDown
#undef IsMouseButtonReleased
#undef GetMouseWheelMove
#undef IsKeyPressed
#undef IsKeyDown
#undef lab_display_mouse
#undef lab_display_delta
bool IsMouseButtonPressed(int button);
bool IsMouseButtonDown(int button);
bool IsMouseButtonReleased(int button);
bool IsKeyPressed(int key);
bool IsKeyDown(int key);
float GetMouseWheelMove(void);

/* ---- sizes and colours (code.md 2.7) ---- */
#define FS 24                 /* the window's own text: JetBrains Mono, loaded at the size it is drawn */
#define ROW_H 33
#define UI_LINE 30
static const int zoom_fs[3] = { 24, 30, 36 }, zoom_line[3] = { 30, 38, 45 };
static const char *manifest_default = "visual_lab/software/manifest.tsv";
/* VS Code's Dark+; every colour opaque */
static const Color c_window = {30,30,30,255}, c_side = {37,37,38,255}, c_title = {50,50,51,255}, c_tabs = {37,37,38,255},
    c_tab_on = {30,30,30,255}, c_border = {62,62,66,255}, c_text = {204,204,204,255}, c_dim = {133,133,133,255},
    c_status = {0,122,204,255}, c_accent = {0,122,204,255}, c_ours = {226,192,141,255}, c_hand = {115,201,145,255},
    c_team = {141,185,226,255}, c_select = {55,55,61,255}, c_select_on = {4,57,94,255}, c_hover = {42,45,46,255},
    c_top = {45,45,46,255}, c_gold = {255,209,115,255}, c_mark = {58,52,32,255}, c_mark_flash = {120,96,40,255},
    c_match = {97,74,20,255}, c_match_on = {150,100,10,255}, c_note = {170,60,40,255}, c_guide = {60,60,60,255},
    c_thumb = {80,80,80,255}, c_thumb_hot = {110,110,110,255}, c_chip = {64,50,16,255}, c_close_hot = {232,17,35,255},
    c_white = {255,255,255,255};
enum { K_PLAIN, K_KEYWORD, K_CONTROL, K_TYPE, K_PRE, K_COMMENT, K_STRING, K_NUMBER, K_FUNC, K_COUNT };
static const Color k_colour[K_COUNT] = { {212,212,212,255}, {86,156,214,255}, {197,134,192,255}, {78,201,176,255},
    {197,134,192,255}, {106,153,85,255}, {206,145,120,255}, {181,206,168,255}, {220,220,170,255} };
enum { L_PLAIN, L_C, L_PY, L_SH };
typedef struct { int start, count; } LineSpans;
typedef struct { unsigned short start, len; unsigned char kind; } Span;
enum { FOCUS_LIST, FOCUS_PANE };
enum { DRAG_NONE, DRAG_VBAR, DRAG_HBAR, DRAG_PAN };
enum { TYPE_NONE, TYPE_FILTER, TYPE_FIND };

static struct {
    Font ui, font[3], big; bool fonts; float cw[3];
    CodeViewManifest man; CodeViewTree tree; bool have_manifest; char manifest_path[512]; long long mtime;
    Rectangle button; bool button_visible, open, pressed_in, blocked;
    char scene[24];
    float list_scroll, page_scroll;
    int sel;                  /* the selected node: a file (its code shows) or a folder (its page) */
    int file;                 /* the manifest index of the open text, -1 none */
    CodeViewText txt; LineSpans *line_spans; Span *spans; int span_count, span_cap, lang;
    float scroll; int hscroll;
    int zoom; bool wide, about, still;
    char about_lines[6][160]; int about_count;
    int focus, drag; float grab, grab2;
    int mark_line; double mark_time;      /* the line a slide asked for (from 0), -1 none */
    char filter[40], find[64]; int typing;
    int match_count, match_index, find_line, find_col;
    char note[200];                       /* a broken link, shown in the status bar */
    char link[240]; int link_line, link_file;   /* the slide's link (THIS SLIDE) */
    bool pending, want_open; char want_file[240], want_select[160], want_expand[400]; int want_line, want_col;
    int n_shapes, n_text, n_glyph, frames; double draw_seconds;   /* LAB_CODE_VIEW_STATS */
} cv = { .file = -1, .mark_line = -1, .about = true, .focus = FOCUS_LIST, .find_line = -1, .link_file = -1 };

/* ---- the open file: colour spans, made once ---- */
static void add_span(int start, int len, int kind){
    if(len<=0)return;
    Span *last=cv.span_count?&cv.spans[cv.span_count-1]:NULL;
    if(last&&last->kind==kind&&last->start+last->len==start){last->len+=(unsigned short)len;return;}
    if(cv.span_count==cv.span_cap){int cap=cv.span_cap?cv.span_cap*2:4096;Span *g=realloc(cv.spans,(size_t)cap*sizeof(*g));if(!g)return;cv.spans=g;cv.span_cap=cap;}
    cv.spans[cv.span_count++]=(Span){(unsigned short)start,(unsigned short)len,(unsigned char)kind};
}
static bool word_in(const char *w, int n, const char *const *list){
    for(int i=0;list[i];i++)if((int)strlen(list[i])==n&&!strncmp(list[i],w,(size_t)n))return true;
    return false;
}
static const char *const c_control[]={"if","else","for","while","do","switch","case","default","break","continue","return","goto",NULL};
static const char *const c_keywords[]={"static","extern","const","volatile","inline","register","restrict","typedef","struct","union","enum","sizeof","true","false","NULL","__attribute__",NULL};
static const char *const c_types[]={"void","char","short","int","long","float","double","signed","unsigned","bool","_Bool","size_t","ssize_t","uint8_t","uint16_t","uint32_t","uint64_t",
    "int8_t","int16_t","int32_t","int64_t","uintptr_t","intptr_t","FILE","Color","Vector2","Vector3","Rectangle","Font","Texture2D","RenderTexture2D","Image","Camera3D",NULL};
static const char *const py_keywords[]={"def","class","if","elif","else","for","while","return","import","from","as","with","try","except","finally","raise","pass","break","continue",
    "lambda","yield","in","is","not","and","or","None","True","False","global","nonlocal","assert","del","async","await",NULL};
static const char *const sh_keywords[]={"if","then","else","elif","fi","for","in","do","done","while","until","case","esac","function","return","export","local","exit","set","shift","source",NULL};
static bool ident_start(char c){return isalpha((unsigned char)c)||c=='_';}
static bool ident_char(char c){return isalnum((unsigned char)c)||c=='_';}
/* One line into spans; *state carries a C block comment (1) or a Python triple quote (2: ", 3: ') to the next line. */
static void colour_line(const char *s, int n, int *state){
    int i=0;
    if(cv.lang==L_PLAIN){add_span(0,n,K_PLAIN);return;}
    if(cv.lang==L_C&&*state==1){
        int e=-1;for(int j=0;j+1<n;j++)if(s[j]=='*'&&s[j+1]=='/'){e=j;break;}
        if(e<0){add_span(0,n,K_COMMENT);return;}
        i=e+2;add_span(0,i,K_COMMENT);*state=0;
    }
    if(cv.lang==L_PY&&*state>=2){
        char q=*state==2?'"':'\'';int j=0;bool closed=false;
        for(;j+2<n;j++)if(s[j]==q&&s[j+1]==q&&s[j+2]==q){closed=true;break;}
        if(!closed){add_span(0,n,K_STRING);return;}
        i=j+3;add_span(0,i,K_STRING);*state=0;
    }
    bool pre=false;
    if(cv.lang==L_C){int j=0;while(j<n&&s[j]==' ')j++;pre=j<n&&s[j]=='#';}
    while(i<n){
        char c=s[i];int j=i+1;
        if(cv.lang==L_C&&c=='/'&&i+1<n&&s[i+1]=='/'){add_span(i,n-i,K_COMMENT);return;}
        if(cv.lang==L_C&&c=='/'&&i+1<n&&s[i+1]=='*'){
            int e=-1;for(int k=i+2;k+1<n;k++)if(s[k]=='*'&&s[k+1]=='/'){e=k;break;}
            if(e<0){add_span(i,n-i,K_COMMENT);*state=1;return;}
            add_span(i,e+2-i,K_COMMENT);i=e+2;continue;
        }
        if((cv.lang==L_PY||cv.lang==L_SH)&&c=='#'&&(cv.lang==L_PY||i==0||s[i-1]==' ')){add_span(i,n-i,K_COMMENT);return;}
        if(cv.lang==L_PY&&(c=='"'||c=='\'')&&i+2<n&&s[i+1]==c&&s[i+2]==c){
            int k=i+3;bool closed=false;for(;k+2<n;k++)if(s[k]==c&&s[k+1]==c&&s[k+2]==c){closed=true;break;}
            if(!closed){add_span(i,n-i,K_STRING);*state=c=='"'?2:3;return;}
            add_span(i,k+3-i,K_STRING);i=k+3;continue;
        }
        if(c=='"'||c=='\''){
            while(j<n&&s[j]!=c){if(s[j]=='\\'&&j+1<n)j++;j++;}
            if(j<n)j++;
            add_span(i,j-i,K_STRING);i=j;continue;
        }
        if(cv.lang==L_C&&pre&&c=='<'){ /* #include <file.h> */
            int k=i+1;while(k<n&&s[k]!='>')k++;
            if(k<n){add_span(i,k+1-i,K_STRING);i=k+1;continue;}
        }
        if(isdigit((unsigned char)c)&&(i==0||!ident_char(s[i-1]))){
            while(j<n&&(isalnum((unsigned char)s[j])||s[j]=='.'||s[j]=='_'))j++;
            add_span(i,j-i,K_NUMBER);i=j;continue;
        }
        if(ident_start(c)){
            while(j<n&&ident_char(s[j]))j++;
            int len=j-i,kind=K_PLAIN;const char *w=s+i;
            if(cv.lang==L_C){
                if(pre)kind=K_PRE;
                else if(word_in(w,len,c_control))kind=K_CONTROL;
                else if(word_in(w,len,c_keywords))kind=K_KEYWORD;
                else if(word_in(w,len,c_types)||(len>2&&w[len-2]=='_'&&w[len-1]=='t'))kind=K_TYPE;
            }else if(cv.lang==L_PY){if(word_in(w,len,py_keywords))kind=K_KEYWORD;}
            else if(word_in(w,len,sh_keywords))kind=K_KEYWORD;
            if(kind==K_PLAIN){int k=j;while(k<n&&s[k]==' ')k++;if(k<n&&s[k]=='(')kind=K_FUNC;}
            add_span(i,len,kind);i=j;continue;
        }
        add_span(i,1,pre?K_PRE:K_PLAIN);i=j;
    }
}
static const char *file_name(const char *path){const char *slash=strrchr(path,'/');return slash?slash+1:path;}
static int language(const char *path){
    const char *dot=strrchr(file_name(path),'.');
    if(dot&&(!strcmp(dot,".c")||!strcmp(dot,".h")||!strcmp(dot,".inc")||!strcmp(dot,".m")||!strcmp(dot,".cpp")))return L_C;
    if(dot&&!strcmp(dot,".py"))return L_PY;
    if(dot&&(!strcmp(dot,".sh")||!strcmp(dot,".mk")||!strcmp(dot,".conf")||!strcmp(dot,".talk")))return L_SH;
    if(!strcmp(file_name(path),"Makefile"))return L_SH;
    return L_PLAIN;
}
static const char *language_name(const char *path){
    const char *name=file_name(path),*dot=strrchr(name,'.');
    if(!strcmp(name,"Makefile")||(dot&&!strcmp(dot,".mk")))return "Makefile";
    if(!dot)return "Plain Text";
    static const char *const names[][2]={{".c","C"},{".h","C Header"},{".inc","C (included)"},{".m","Objective-C"},{".py","Python"},
        {".sh","Shell Script"},{".ld","Linker Script"},{".md","Markdown"},{".conf","Config"},{".ini","Config"},{".talk","Talk Script"}};
    for(size_t i=0;i<sizeof names/sizeof names[0];i++)if(!strcmp(dot,names[i][0]))return names[i][1];
    return "Plain Text";
}

/* ---- the manifest and the open file ---- */
static long long file_mtime(const char *path){return FileExists(path)?(long long)GetFileModTime(path):-1;}
static void close_file(void){
    code_view_text_free(&cv.txt);free(cv.line_spans);cv.line_spans=NULL;cv.span_count=0;
    cv.file=-1;cv.scroll=0;cv.hscroll=0;cv.mark_line=-1;cv.match_count=0;cv.match_index=0;cv.find_line=-1;cv.about_count=0;
}
static void load_manifest(void){
    long long t=file_mtime(cv.manifest_path);
    if(cv.have_manifest&&t==cv.mtime)return;
    close_file();code_view_manifest_free(&cv.man);cv.have_manifest=false;cv.mtime=t;cv.sel=0;
    cv.link[0]=0;cv.link_file=-1;   /* the slide's link is found again in the new manifest */
    char *text=t<0?NULL:LoadFileText(cv.manifest_path);
    if(!text){printf("Code view: no manifest at %s\n",cv.manifest_path);code_view_tree_build(&cv.tree,&cv.man);return;}
    code_view_parse(text,&cv.man);UnloadFileText(text);cv.have_manifest=true;
    code_view_tree_build(&cv.tree,&cv.man);code_view_tree_rows(&cv.tree,cv.filter);cv.list_scroll=0;
    printf("Code view: %s: version %d, %d files, %d folders, %d skipped lines\n",cv.manifest_path,cv.man.version,cv.man.file_count,cv.man.folder_count,cv.man.skipped);
}
static void open_file(int file){
    double t0=GetTime();
    close_file();
    if(file<0||file>=cv.man.file_count)return;
    const CodeViewFile *f=&cv.man.files[file];
    cv.file=file;cv.lang=language(f->id);
    int size=0;unsigned char *raw=FileExists(f->source)?LoadFileData(f->source,&size):NULL;
    bool ok;
    if(raw&&size<(4<<20))ok=code_view_text_set(&cv.txt,(const char *)raw,size);
    else{const char *msg=TextFormat("(this file is not in the program's folder: %s)",f->source);cv.lang=L_PLAIN;ok=code_view_text_set(&cv.txt,msg,(long)strlen(msg));}
    if(raw)UnloadFileData(raw);
    cv.line_spans=ok?malloc(sizeof(LineSpans)*(size_t)cv.txt.lines):NULL;
    if(!cv.line_spans){close_file();return;}
    int state=0;
    for(int l=0;l<cv.txt.lines;l++){
        int first=cv.span_count,n=cv.txt.length[l]>65000?65000:cv.txt.length[l];
        colour_line(cv.txt.text+cv.txt.start[l],n,&state);
        cv.line_spans[l]=(LineSpans){first,cv.span_count-first};
    }
    printf("Code view: opened %s: %d lines, longest %d columns, %.2f ms\n",f->id,cv.txt.lines,cv.txt.longest,1000.0*(GetTime()-t0));
}

/* ---- geometry (canvas pixels, code.md 2.7) ---- */
static const Rectangle win={24,104,1552,1014};
#define TITLE_H 48
#define STATUS_H 36
#define SIDE_W 560
#define SIDE_HEAD 96          /* the EXPLORER row and the filter row */
#define LEGEND_H 114
#define TABSTRIP_H 51
#define CRUMB_H 36
#define HBAR_H 18
#define VBAR_W 21
#define PAGE_ROW 66
static bool inside(Vector2 m, Rectangle r){return m.x>=r.x&&m.x<r.x+r.width&&m.y>=r.y&&m.y<r.y+r.height;}
static float clampf(float v,float a,float b){return v<a?a:v>b?b:v;}
static float cwz(void){return cv.cw[cv.zoom];}
static Rectangle side_rect(void){return (Rectangle){win.x,win.y+TITLE_H,SIDE_W,win.height-TITLE_H-STATUS_H};}
static Rectangle list_rect(void){Rectangle s=side_rect();return (Rectangle){s.x,s.y+SIDE_HEAD,s.width,s.height-SIDE_HEAD-LEGEND_H};}
static Rectangle filter_rect(void){Rectangle s=side_rect();return (Rectangle){s.x+18,s.y+48,s.width-36,39};}
static Rectangle hide_rect(void){Rectangle s=side_rect();return (Rectangle){s.x+s.width-8-39,s.y+3,39,39};}
static Rectangle pane_rect(void){float x=win.x+(cv.wide?0:SIDE_W+1);return (Rectangle){x,win.y+TITLE_H,win.x+win.width-x,win.height-TITLE_H-STATUS_H};}
static Rectangle close_rect(void){return (Rectangle){win.x+win.width-69,win.y,69,TITLE_H};}
static Rectangle wide_rect(void){Rectangle p=pane_rect();return (Rectangle){p.x+p.width-8-45,p.y+6,45,39};}
static Rectangle plus_rect(void){Rectangle r=wide_rect();r.x-=49;return r;}
static Rectangle minus_rect(void){Rectangle r=plus_rect();r.x-=49;return r;}
static Rectangle info_rect(void){Rectangle r=minus_rect();r.x-=49;return r;}
static Rectangle find_rect(void){Rectangle r=info_rect();return (Rectangle){r.x-8-280,r.y,280,39};}
static Rectangle show_rect(void){Rectangle p=pane_rect();return (Rectangle){p.x+6,p.y+6,39,39};}   /* explorer hidden: brings it back */
static Rectangle body_rect(void){Rectangle p=pane_rect();return (Rectangle){p.x,p.y+TABSTRIP_H+CRUMB_H,p.width,p.height-TABSTRIP_H-CRUMB_H};}
static bool showing_file(void){return cv.sel>0&&!cv.tree.node[cv.sel].dir&&cv.file>=0;}
static float about_h(void){return (showing_file()&&cv.about&&cv.about_count)?(float)(cv.about_count*UI_LINE+18):0;}
static int digits(void){return cv.txt.lines>=10000?5:cv.txt.lines>=1000?4:3;}
static float gutter(void){return (digits()+3)*cwz();}
static int code_cols(void){return code_view_columns(body_rect().width,cv.txt.lines,cwz());}
static bool need_hbar(void){return cv.txt.longest>code_cols();}
static Rectangle code_rect(void){Rectangle b=body_rect();float a=about_h();return (Rectangle){b.x,b.y+a,b.width,b.height-a-(need_hbar()?HBAR_H:0)};}
static int visible_lines(void){return (int)(code_rect().height/zoom_line[cv.zoom]);}
static float max_scroll(void){int v=visible_lines();return cv.txt.lines>v?(float)(cv.txt.lines-v):0;}
static int max_hscroll(void){int over=cv.txt.longest-code_cols();return over>0?over:0;}
static float max_list_scroll(void){Rectangle l=list_rect();float over=cv.tree.rows*ROW_H-l.height;return over>0?over:0;}
static Rectangle vbar_rect(void){Rectangle c=code_rect();return (Rectangle){c.x+c.width-VBAR_W,c.y,VBAR_W,c.height};}
static Rectangle vthumb_rect(void){
    Rectangle b=vbar_rect();int v=visible_lines();float h=b.height*v/(float)(cv.txt.lines>v?cv.txt.lines:v);if(h<45)h=45;float ms=max_scroll();
    return (Rectangle){b.x+3,b.y+(ms>0?(b.height-h)*cv.scroll/ms:0),b.width-6,h};
}
static Rectangle hbar_rect(void){Rectangle c=code_rect();return (Rectangle){c.x+gutter(),c.y+c.height,c.width-gutter()-VBAR_W,HBAR_H};}
static Rectangle hthumb_rect(void){
    Rectangle b=hbar_rect();int cols=code_cols();float w=b.width*cols/(float)(cv.txt.longest>cols?cv.txt.longest:cols);if(w<45)w=45;int mh=max_hscroll();
    return (Rectangle){b.x+(mh>0?(b.width-w)*cv.hscroll/mh:0),b.y+3,w,b.height-6};
}
/* THIS SLIDE: shown while the slide's link is not what the pane shows */
static bool link_differs(void){return cv.link_file>=0&&(cv.link_file!=cv.file||!showing_file()||(cv.link_line>0&&cv.link_line-1!=cv.mark_line));}
static const char *link_label(void){
    const char *name=file_name(cv.man.files[cv.link_file].id);
    return cv.link_line>0?TextFormat("THIS SLIDE  %s:%d",name,cv.link_line):TextFormat("THIS SLIDE  %s",name);
}
static Rectangle chip_rect(void){float w=(float)strlen(link_label())*cv.cw[0]+36;return (Rectangle){800-w/2,win.y+6,w,36};}

/* ---- words into lines ---- */
static int wrap(const char *s, int width, char out[][160], int max){
    int count=0;if(width>158)width=158;
    while(*s&&count<max){
        while(*s==' ')s++;
        int n=(int)strlen(s);if(n<=width){snprintf(out[count++],160,"%s",s);break;}
        int cut=width;while(cut>0&&s[cut]!=' ')cut--;if(cut==0)cut=width;
        snprintf(out[count++],160,"%.*s",cut,s);s+=cut;
    }
    return count;
}
/* whose words the band shows */
static const char *about_tag(const CodeViewFile *f){
    if(f->kind=='w')return "SUMMARY";
    if(f->kind=='s'){static char tag[120];snprintf(tag,sizeof tag,"FROM %s",file_name(f->id));char *dot=strrchr(tag,'.');if(dot)snprintf(dot,sizeof(tag)-(size_t)(dot-tag),".h");return tag;}
    return "FROM THE FILE";
}
static void layout_about(void){
    cv.about_count=0;if(cv.file<0)return;
    const CodeViewFile *f=&cv.man.files[cv.file];if(!f->text[0])return;
    char whole[900];snprintf(whole,sizeof whole,"%s  %s",about_tag(f),f->text);
    cv.about_count=wrap(whole,(int)((pane_rect().width-60)/cv.cw[0]),cv.about_lines,4);
}
static const char *fmt_int(int v){
    static char buf[4][24];static int at;char *b=buf[at=(at+1)%4];
    if(v>=1000000)snprintf(b,24,"%d,%03d,%03d",v/1000000,v/1000%1000,v%1000);
    else if(v>=1000)snprintf(b,24,"%d,%03d",v/1000,v%1000);else snprintf(b,24,"%d",v);
    return b;
}
static const char *node_label(int node){
    const CodeViewNode *d=&cv.tree.node[node];
    if(node==0)return "ALL SOFTWARE";
    if(d->dir&&d->depth==0&&d->folder>=0)return cv.man.folders[d->folder].label;   /* top folders show their label */
    return d->name;
}

/* ---- selecting ---- */
static void rows_rebuild(void){code_view_tree_rows(&cv.tree,cv.filter);}
static void show_row(int row){
    Rectangle l=list_rect();float y=row*ROW_H;
    if(y<cv.list_scroll)cv.list_scroll=y;
    if(y+ROW_H>cv.list_scroll+l.height)cv.list_scroll=y+ROW_H-l.height+(float)((int)l.height%ROW_H);
    cv.list_scroll=clampf(cv.list_scroll,0,max_list_scroll());
}
static void select_node(int node){
    if(node<0||node>=cv.tree.count)return;
    code_view_tree_reveal(&cv.tree,node);
    cv.sel=node;rows_rebuild();
    int row=code_view_tree_row_of(&cv.tree,node);if(row>=0)show_row(row);
    if(!cv.tree.node[node].dir){if(cv.tree.node[node].file!=cv.file)open_file(cv.tree.node[node].file);layout_about();}
    else cv.page_scroll=0;
}
static void goto_line(int line, bool mark){
    if(cv.file<0)return;
    if(line>=cv.txt.lines)line=cv.txt.lines-1;if(line<0)line=0;
    int v=visible_lines();cv.scroll=clampf((float)(line-v/3),0,max_scroll());cv.hscroll=0;
    if(mark){cv.mark_line=line;cv.mark_time=GetTime();}
}
void code_view_set_open(bool open){
    if(open==cv.open)return;
    cv.open=open;cv.drag=DRAG_NONE;cv.typing=TYPE_NONE;
    if(!open)return;
    load_manifest();
    /* the old show: the first opening shows the scene's own file (its S line) */
    const CodeViewScene *s=code_view_scene(&cv.man,cv.scene);
    if(cv.sel==0&&cv.file<0&&s){int f=code_view_find(&cv.man,s->file);if(f>=0)select_node(code_view_tree_file(&cv.tree,f));}
}
static int open_link(const char *path){
    code_view_set_open(true);
    int file=code_view_find(&cv.man,path);
    if(file<0){
        snprintf(cv.note,sizeof cv.note,"source link %s: %s",file==-2?"fits more than one file":"not found",path?path:"");
        printf("Code view: %s\n",cv.note);cv.filter[0]=0;select_node(0);return -1;
    }
    cv.note[0]=0;cv.filter[0]=0;cv.typing=TYPE_NONE;
    select_node(code_view_tree_file(&cv.tree,file));cv.focus=FOCUS_PANE;
    return file;
}
bool code_view_open_at(const char *path, int line){
    if(open_link(path)<0)return false;
    if(line>0)goto_line(line-1,true);else goto_line(0,false);
    return true;
}
bool code_view_open_text(const char *path, const char *text){
    int file=open_link(path);
    if(file<0)return false;
    int line=code_view_text_line_of(&cv.txt,text);
    if(line<0){snprintf(cv.note,sizeof cv.note,"source link: \"%s\" is not in %s",text?text:"",cv.man.files[file].id);goto_line(0,false);return false;}
    goto_line(line,true);
    return true;
}
void code_view_set_link(const char *path, int line){
    if(!path){cv.link[0]=0;cv.link_file=-1;return;}
    if(strcmp(path,cv.link)){snprintf(cv.link,sizeof cv.link,"%s",path);cv.link_file=cv.have_manifest?code_view_find(&cv.man,path):-1;}
    cv.link_line=line;
}

/* ---- find ---- */
static void find_recount(void){
    cv.match_count=0;cv.match_index=0;
    if(cv.file<0||!cv.find[0]||cv.find[0]==':')return;
    cv.match_count=code_view_text_count(&cv.txt,cv.find);
    for(int l=0;l<=cv.find_line&&l<cv.txt.lines;l++)
        for(int c=code_view_match_at(cv.txt.text+cv.txt.start[l],cv.txt.length[l],0,cv.find);c>=0&&(l<cv.find_line||c<=cv.find_col);
            c=code_view_match_at(cv.txt.text+cv.txt.start[l],cv.txt.length[l],c+1,cv.find))cv.match_index++;
}
static void find_step(int dir){
    if(cv.file<0||!cv.find[0])return;
    if(cv.find[0]==':'){goto_line(atoi(cv.find+1)-1,true);return;}
    int col=-1,line=code_view_text_find(&cv.txt,cv.find,cv.find_line<0?(int)cv.scroll:cv.find_line,cv.find_line<0?-1:cv.find_col,dir,&col);
    if(line<0){cv.find_line=-1;find_recount();return;}
    cv.find_line=line;cv.find_col=col;
    int v=visible_lines();if(line<(int)cv.scroll||line>=(int)cv.scroll+v)cv.scroll=clampf((float)(line-v/3),0,max_scroll());
    int cols=code_cols(),n=(int)strlen(cv.find);
    if(col<cv.hscroll||col+n>cv.hscroll+cols){cv.hscroll=col-cols/3;if(cv.hscroll<0)cv.hscroll=0;if(cv.hscroll>max_hscroll())cv.hscroll=max_hscroll();}
    find_recount();
}

/* ---- the start-up variables (applied on the first scene, once the manifest is read) ---- */
static void apply_pending(void){
    cv.pending=false;load_manifest();
    for(char *p=cv.want_expand;*p;){
        char *e=strchr(p,',');char id[160];snprintf(id,sizeof id,"%.*s",(int)(e?e-p:(long)strlen(p)),p);
        int node=code_view_tree_folder(&cv.tree,&cv.man,id);if(node>=0){code_view_tree_reveal(&cv.tree,node);cv.tree.node[node].open=true;}
        if(!e)break;p=e+1;
    }
    rows_rebuild();
    if(cv.want_select[0]){int node=code_view_tree_folder(&cv.tree,&cv.man,cv.want_select);if(node>=0){select_node(node);cv.tree.node[node].open=true;rows_rebuild();}}
    if(cv.want_file[0]){bool was=cv.open;cv.open=true;code_view_open_at(cv.want_file,cv.want_line);cv.open=was;cv.hscroll=cv.want_col>max_hscroll()?max_hscroll():cv.want_col;}
    if(cv.find[0])find_step(1);
    if(cv.filter[0])rows_rebuild();
    cv.open=cv.want_open;
    if(cv.open||cv.want_file[0]){char line[400];code_view_state(line,sizeof line);printf("Code view state: %s\n",line);}
}
void code_view_state(char *out, size_t size){
    if(!cv.tree.count){snprintf(out,size,"open=%d",cv.open);return;}
    const CodeViewNode *s=&cv.tree.node[cv.sel];
    const char *sel=cv.sel==0?".":s->dir&&s->folder>=0?cv.man.folders[s->folder].id:cv.file>=0?cv.man.files[cv.file].id:"-";
    snprintf(out,size,"open=%d file=%s sel=%s top=%d col=%d cols=%d lines=%d longest=%d zoom=%d wide=%d rows=%d focus=%s typing=%d mark=%d",
        cv.open,cv.file>=0?cv.man.files[cv.file].id:"-",sel,(int)cv.scroll+1,cv.hscroll,code_cols(),visible_lines(),cv.txt.longest,
        cv.zoom,cv.wide,cv.tree.rows,cv.focus==FOCUS_LIST?"list":"pane",cv.typing,cv.mark_line+1);
}
void code_view_set_button(Rectangle where, bool visible){cv.button=where;cv.button_visible=visible;}
void code_view_set_scene(const char *scene){
    if(strcmp(scene,cv.scene))snprintf(cv.scene,sizeof cv.scene,"%s",scene);
    if(cv.pending)apply_pending();
}
bool code_view_is_open(void){return cv.open;}
bool code_view_typing(void){return cv.open&&cv.typing!=TYPE_NONE;}
bool code_view_escape(void){
    if(!cv.open)return false;
    if(cv.typing==TYPE_FILTER){cv.typing=TYPE_NONE;cv.filter[0]=0;rows_rebuild();return true;}
    if(cv.typing==TYPE_FIND){cv.typing=TYPE_NONE;cv.find[0]=0;cv.match_count=0;cv.find_line=-1;return true;}
    cv.open=false;cv.drag=DRAG_NONE;return true;
}
bool code_view_wants_keys(void){return cv.open;}
bool code_view_space(void){return cv.open&&cv.typing==TYPE_NONE&&IsKeyPressed(KEY_SPACE);}

/* ---- input ---- */
static void scroll_by(float lines){cv.scroll=clampf(cv.scroll+lines,0,max_scroll());}
static void hscroll_by(int cols){cv.hscroll+=cols;if(cv.hscroll>max_hscroll())cv.hscroll=max_hscroll();if(cv.hscroll<0)cv.hscroll=0;}
static void set_zoom(int z){
    if(z<0)z=0;if(z>2)z=2;if(z==cv.zoom)return;
    int v=visible_lines();float middle=cv.scroll+v/2;cv.zoom=z;v=visible_lines();
    cv.scroll=clampf(middle-v/2,0,max_scroll());hscroll_by(0);
}
static void set_wide(bool wide){cv.wide=wide;layout_about();hscroll_by(0);if(wide)cv.focus=FOCUS_PANE;}
static bool shift_down(void){return IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT);}
static bool key_now(int key){return IsKeyPressed(key)||IsKeyPressedRepeat(key);}
/* Characters from key codes, not raylib's character queue (the Pis' queue knows no Shift; code.md 2.10). */
static void typed(char *buf, size_t cap){
    static const struct { int key; char plain, shifted; } keys[]={
        {KEY_MINUS,'-','_'},{KEY_EQUAL,'=','+'},{KEY_LEFT_BRACKET,'[','{'},{KEY_RIGHT_BRACKET,']','}'},{KEY_BACKSLASH,'\\','|'},
        {KEY_SEMICOLON,';',':'},{KEY_APOSTROPHE,'\'','"'},{KEY_COMMA,',','<'},{KEY_PERIOD,'.','>'},{KEY_SLASH,'/','?'},{KEY_SPACE,' ',' '},
        {KEY_ONE,'1','!'},{KEY_TWO,'2','@'},{KEY_THREE,'3','#'},{KEY_FOUR,'4','$'},{KEY_FIVE,'5','%'},{KEY_SIX,'6','^'},
        {KEY_SEVEN,'7','&'},{KEY_EIGHT,'8','*'},{KEY_NINE,'9','('},{KEY_ZERO,'0',')'}};
    bool shift=shift_down();
    for(int k=KEY_A;k<=KEY_Z;k++)if(key_now(k)){size_t n=strlen(buf);if(n+1<cap){buf[n]=(char)('a'+k-KEY_A);buf[n+1]=0;}}
    for(size_t i=0;i<sizeof keys/sizeof keys[0];i++)if(key_now(keys[i].key)){size_t n=strlen(buf);if(n+1<cap){buf[n]=shift?keys[i].shifted:keys[i].plain;buf[n+1]=0;}}
    if(key_now(KEY_BACKSPACE)){size_t n=strlen(buf);if(n)buf[n-1]=0;}
    while(GetCharPressed()>0){}
}
static void keys(void){
    if(cv.typing==TYPE_FILTER){
        char before[40];snprintf(before,sizeof before,"%s",cv.filter);typed(cv.filter,sizeof cv.filter);
        if(strcmp(before,cv.filter)){rows_rebuild();cv.list_scroll=0;}
        if(IsKeyPressed(KEY_ENTER)){cv.typing=TYPE_NONE;for(int i=0;i<cv.tree.rows;i++)if(!cv.tree.node[cv.tree.row[i]].dir){select_node(cv.tree.row[i]);break;}}
        return;
    }
    if(cv.typing==TYPE_FIND){
        char before[64];snprintf(before,sizeof before,"%s",cv.find);typed(cv.find,sizeof cv.find);
        if(strcmp(before,cv.find)){cv.find_line=-1;find_recount();if(cv.find[0]&&cv.find[0]!=':')find_step(1);}
        if(IsKeyPressed(KEY_ENTER))find_step(shift_down()?-1:1);
        return;
    }
    if(IsKeyPressed(KEY_MINUS))set_zoom(cv.zoom-1);
    if(IsKeyPressed(KEY_EQUAL))set_zoom(cv.zoom+1);
    if(IsKeyPressed(KEY_SLASH)){if(cv.focus==FOCUS_LIST&&!cv.wide)cv.typing=TYPE_FILTER;else if(showing_file())cv.typing=TYPE_FIND;return;}
    if(cv.focus==FOCUS_PANE){
        if(showing_file()){
            int page=visible_lines()-2;
            if(IsKeyPressed(KEY_PAGE_DOWN))scroll_by((float)page);
            if(IsKeyPressed(KEY_PAGE_UP))scroll_by((float)-page);
            if(IsKeyPressed(KEY_HOME)){cv.scroll=0;cv.hscroll=0;}
            if(IsKeyPressed(KEY_END))cv.scroll=max_scroll();
            if(key_now(KEY_DOWN))scroll_by(1);
            if(key_now(KEY_UP))scroll_by(-1);
            if(key_now(KEY_RIGHT))hscroll_by(8);
            if(key_now(KEY_LEFT)){if(cv.hscroll>0)hscroll_by(-8);else if(!cv.wide)cv.focus=FOCUS_LIST;}
        }else{
            if(key_now(KEY_DOWN))cv.page_scroll+=1;
            if(key_now(KEY_UP))cv.page_scroll=cv.page_scroll>0?cv.page_scroll-1:0;
            if(IsKeyPressed(KEY_HOME))cv.page_scroll=0;
            if(IsKeyPressed(KEY_LEFT)&&!cv.wide)cv.focus=FOCUS_LIST;
        }
        return;
    }
    int row=code_view_tree_row_of(&cv.tree,cv.sel),rows=(int)(list_rect().height/ROW_H),to=row;
    if(key_now(KEY_DOWN))to=row+1;
    if(key_now(KEY_UP))to=row<0?0:row-1;
    if(IsKeyPressed(KEY_PAGE_DOWN))to=row+rows-1;
    if(IsKeyPressed(KEY_PAGE_UP))to=row-rows+1;
    if(IsKeyPressed(KEY_HOME))to=0;
    if(IsKeyPressed(KEY_END))to=cv.tree.rows-1;
    if(to!=row&&cv.tree.rows){if(to<0)to=0;if(to>=cv.tree.rows)to=cv.tree.rows-1;select_node(cv.tree.row[to]);return;}
    if(cv.sel<=0)return;
    CodeViewNode *d=&cv.tree.node[cv.sel];
    if(IsKeyPressed(KEY_RIGHT)||IsKeyPressed(KEY_ENTER)){
        if(!d->dir)cv.focus=FOCUS_PANE;
        else if(!d->open||IsKeyPressed(KEY_ENTER)){d->open=!d->open;rows_rebuild();}
        else if(d->first>=0&&row+1<cv.tree.rows)select_node(cv.tree.row[row+1]);
    }
    if(IsKeyPressed(KEY_LEFT)){
        if(d->dir&&d->open){d->open=false;rows_rebuild();}
        else if(d->parent>0)select_node(d->parent);
    }
}
static void wheel(Vector2 mouse, bool over){
    Vector2 w=GetMouseWheelMoveV();if(!over||(w.x==0&&w.y==0))return;
    if(!cv.wide&&inside(mouse,side_rect())){cv.list_scroll=clampf(cv.list_scroll-w.y*3*ROW_H,0,max_list_scroll());return;}
    if(!showing_file()){cv.page_scroll=cv.page_scroll-w.y;if(cv.page_scroll<0)cv.page_scroll=0;return;}
    if(shift_down())hscroll_by((int)(-(w.y!=0?w.y:w.x)*8));
    else{scroll_by(-w.y*3);if(w.x!=0)hscroll_by((int)(-w.x*8));}
}
/* the folder page's rows: the selected folder's children, folders first */
static int page_children(int *out, int cap){
    int n=0;const CodeViewNode *d=&cv.tree.node[cv.sel];
    for(int pass=0;pass<2;pass++)for(int c=d->first;c>=0&&n<cap;c=cv.tree.node[c].next)if(cv.tree.node[c].dir==(pass==0))out[n++]=c;
    return n;
}
static float page_list_y(char lines[][160], int *count);
/* the crumb's parts, as drawn: ALL SOFTWARE, then each folder down to the selection; -1: none */
static int crumb_hit(Vector2 mouse){
    Rectangle p=pane_rect();float x=p.x+24,y=p.y+TABSTRIP_H;
    if(mouse.y<y||mouse.y>=y+CRUMB_H)return -1;
    int chain[8],n=0;for(int q=cv.sel;q>0&&n<8;q=cv.tree.node[q].parent)chain[n++]=q;
    if(mouse.x>=x&&mouse.x<x+12*cv.cw[0])return 0;
    x+=12*cv.cw[0];
    for(int i=n-1;i>=0;i--){x+=3*cv.cw[0];float w=(float)strlen(node_label(chain[i]))*cv.cw[0];if(mouse.x>=x&&mouse.x<x+w)return chain[i];x+=w;}
    return -1;
}
static void click(Vector2 mouse){
    if(inside(mouse,close_rect())){cv.open=false;return;}
    if(link_differs()&&inside(mouse,chip_rect())){code_view_open_at(cv.link,cv.link_line);return;}
    cv.typing=TYPE_NONE;
    if(!cv.wide){
        if(inside(mouse,hide_rect())){set_wide(true);return;}
        if(inside(mouse,filter_rect())){cv.typing=TYPE_FILTER;cv.focus=FOCUS_LIST;return;}
        Rectangle l=list_rect();
        if(inside(mouse,l)){
            cv.focus=FOCUS_LIST;
            int row=(int)((mouse.y-l.y+cv.list_scroll)/ROW_H);
            if(row>=0&&row<cv.tree.rows){
                int node=cv.tree.row[row];
                if(cv.tree.node[node].dir){bool open=!cv.tree.node[node].open;select_node(node);cv.tree.node[node].open=open;rows_rebuild();}
                else select_node(node);
            }
            return;
        }
        if(inside(mouse,side_rect()))return;
    }else if(inside(mouse,show_rect())){set_wide(false);return;}
    if(inside(mouse,wide_rect())){set_wide(!cv.wide);return;}
    if(inside(mouse,plus_rect())){set_zoom(cv.zoom+1);return;}
    if(inside(mouse,minus_rect())){set_zoom(cv.zoom-1);return;}
    if(inside(mouse,info_rect())){cv.about=!cv.about;return;}
    if(inside(mouse,find_rect())&&showing_file()){cv.typing=TYPE_FIND;cv.focus=FOCUS_PANE;return;}
    {int node=crumb_hit(mouse);if(node>=0){select_node(node);return;}}
    Rectangle b=body_rect();
    if(!inside(mouse,b))return;
    cv.focus=FOCUS_PANE;
    if(!showing_file()){
        char lines[8][160];int count;float y0=page_list_y(lines,&count);
        int kids[256];int n=page_children(kids,256);
        int i=(int)floorf((mouse.y-y0)/PAGE_ROW+cv.page_scroll);
        if(mouse.y>=y0&&i>=0&&i<n){int node=kids[i];select_node(node);if(cv.tree.node[node].dir){cv.tree.node[node].open=true;rows_rebuild();}}
        return;
    }
    Rectangle vb=vbar_rect();
    if(inside(mouse,vb)&&max_scroll()>0){
        Rectangle t=vthumb_rect();
        if(!inside(mouse,t)){cv.scroll=clampf((mouse.y-vb.y-t.height/2)/(vb.height-t.height)*max_scroll(),0,max_scroll());t=vthumb_rect();}
        cv.drag=DRAG_VBAR;cv.grab=mouse.y-t.y;return;
    }
    if(need_hbar()&&inside(mouse,hbar_rect())){
        Rectangle hb=hbar_rect(),t=hthumb_rect();
        if(!inside(mouse,t)){cv.hscroll=(int)clampf((mouse.x-hb.x-t.width/2)/(hb.width-t.width)*max_hscroll(),0,(float)max_hscroll());t=hthumb_rect();}
        cv.drag=DRAG_HBAR;cv.grab=mouse.x-t.x;return;
    }
    if(inside(mouse,code_rect())){cv.drag=DRAG_PAN;cv.grab=mouse.y+cv.scroll*zoom_line[cv.zoom];cv.grab2=mouse.x+cv.hscroll*cwz();}
}
static void cache_prepare(Vector2 mouse);
bool code_view_update(Vector2 mouse, bool blocked){
    cv.blocked=blocked;
    bool press=IsMouseButtonPressed(MOUSE_BUTTON_LEFT),held=IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    bool on_button=cv.button_visible&&inside(mouse,cv.button);
    if(blocked){if(!held){cv.pressed_in=false;cv.drag=DRAG_NONE;}return cv.pressed_in&&held;}
    if(press&&on_button){code_view_set_open(!cv.open);cv.pressed_in=true;return true;}
    if(!cv.open){if(!held)cv.pressed_in=false;return on_button||(cv.pressed_in&&held);}
    bool over=inside(mouse,win);
    if(press)cv.pressed_in=over;
    if(!held){cv.pressed_in=false;cv.drag=DRAG_NONE;}
    if(cv.drag==DRAG_VBAR){Rectangle b=vbar_rect(),t=vthumb_rect();float travel=b.height-t.height;
        if(travel>0)cv.scroll=clampf((mouse.y-cv.grab-b.y)/travel*max_scroll(),0,max_scroll());return true;}
    if(cv.drag==DRAG_HBAR){Rectangle b=hbar_rect(),t=hthumb_rect();float travel=b.width-t.width;
        if(travel>0)cv.hscroll=(int)clampf((mouse.x-cv.grab-b.x)/travel*max_hscroll()+.5f,0,(float)max_hscroll());return true;}
    if(cv.drag==DRAG_PAN){
        cv.scroll=clampf((cv.grab-mouse.y)/zoom_line[cv.zoom],0,max_scroll());
        cv.hscroll=(int)clampf((cv.grab2-mouse.x)/cwz()+.5f,0,(float)max_hscroll());return true;}
    keys();
    wheel(mouse,over);
    if(press&&over)click(mouse);
    if(!showing_file()){   /* a folder page scrolls no further than its last row */
        char lines[8][160];int count,kids[256],n=page_children(kids,256);
        Rectangle b=body_rect();int fit=(int)((b.y+b.height-page_list_y(lines,&count))/PAGE_ROW),most=n-fit>0?n-fit:0;
        if(cv.page_scroll>most)cv.page_scroll=(float)most;
    }
    cache_prepare(mouse);
    return over||on_button||(cv.pressed_in&&held);
}

/* ---- drawing: three passes over one layout (0 rectangles, 1 triangles and strokes, 2 text) ---- */
static int pass;
static void rect(float x,float y,float w,float h,Color c){if(pass!=0)return;DrawRectangle((int)x,(int)y,(int)w,(int)h,c);cv.n_shapes++;}
static void rectr(Rectangle r,Color c){rect(r.x,r.y,r.width,r.height,c);}
static void frame(Rectangle r,Color c){rect(r.x,r.y,r.width,1,c);rect(r.x,r.y+r.height-1,r.width,1,c);rect(r.x,r.y,1,r.height,c);rect(r.x+r.width-1,r.y,1,r.height,c);}
static void tri(float ax,float ay,float bx,float by,float cx,float cy,Color c){if(pass!=1)return;DrawTriangle((Vector2){ax,ay},(Vector2){bx,by},(Vector2){cx,cy},c);cv.n_shapes++;}
static void stroke(float ax,float ay,float bx,float by,float w,Color c){if(pass!=1)return;DrawLineEx((Vector2){ax,ay},(Vector2){bx,by},w,c);cv.n_shapes++;}
/* Text in the window's form (one byte a column; code_view_model.h) is turned back into UTF-8 to draw. */
static const char *drawable(const char *s){
    static char buf[1024];
    for(const char *p=s;*p;p++)if((unsigned char)*p>=0x80){code_view_text_utf8(s,(int)strlen(s),buf,sizeof buf);return buf;}
    return s;
}
static void text_z(int z,const char *s,float x,float y,Color c){
    if(pass!=2||!*s)return;DrawTextEx(cv.font[z],drawable(s),(Vector2){(float)(int)x,(float)(int)y},(float)zoom_fs[z],0,c);
    cv.n_text++;for(const char *p=s;*p;p++)if(*p!=' ')cv.n_glyph++;
}
static void text_at(const char *s,float x,float y,Color c){text_z(0,s,x,y,c);}
static void text_big(const char *s,float x,float y,Color c){if(pass!=2)return;DrawTextEx(cv.big,drawable(s),(Vector2){(float)(int)x,(float)(int)y},48,0,c);cv.n_text++;}
static void text_n(int z,const char *s,int n,float x,float y,Color c){
    char buf[512];if(pass!=2||n<=0)return;if(n>(int)sizeof(buf)-1)n=(int)sizeof(buf)-1;memcpy(buf,s,(size_t)n);buf[n]=0;text_z(z,buf,x,y,c);
}
static void text_fit(const char *s,float x,float y,int max,Color c){
    int n=(int)strlen(s);if(max<=0)return;
    if(n<=max){text_at(s,x,y,c);return;}
    char buf[256];if(max>(int)sizeof(buf)-1)max=(int)sizeof(buf)-1;
    if(max<4){text_n(0,s,max,x,y,c);return;}
    memcpy(buf,s,(size_t)(max-3));memcpy(buf+max-3,"...",4);text_at(buf,x,y,c);
}
static void text_right(const char *s,float right,float y,Color c){text_at(s,right-(float)strlen(s)*cv.cw[0],y,c);}
static Color mix(Color a,Color b,float t){return (Color){(unsigned char)(a.r+(b.r-a.r)*t),(unsigned char)(a.g+(b.g-a.g)*t),(unsigned char)(a.b+(b.b-a.b)*t),255};}
static Color mark_colour(int mark){return mark==CODE_VIEW_OURS?c_ours:mark==CODE_VIEW_HAND?c_hand:mark==CODE_VIEW_TEAM?c_team:c_text;}
static const char *mark_letter(int mark){return mark==CODE_VIEW_OURS?"M":mark==CODE_VIEW_HAND?"H":mark==CODE_VIEW_TEAM?"T":"";}
static const char *mark_words(int mark){return mark==CODE_VIEW_OURS?"Project software":mark==CODE_VIEW_HAND?"Handwritten chess engine":mark==CODE_VIEW_TEAM?"Team firmware":"Library (unchanged)";}
static float badge(const char *name,float x,float y,Color under){
    const char *dot=strrchr(name,'.');const char *label="TXT";Color c={150,150,150,255};
    if(dot){
        if(!strcmp(dot,".c")){label="C";c=(Color){85,140,210,255};}
        else if(!strcmp(dot,".h")){label="H";c=(Color){160,116,196,255};}
        else if(!strcmp(dot,".inc")){label="INC";c=(Color){120,150,200,255};}
        else if(!strcmp(dot,".py")){label="PY";c=(Color){230,200,80,255};}
        else if(!strcmp(dot,".sh")){label="SH";c=(Color){137,209,133,255};}
        else if(!strcmp(dot,".md")){label="MD";c=(Color){120,190,200,255};}
        else if(!strcmp(dot,".m")){label="M";c=(Color){200,140,90,255};}
        else if(!strcmp(dot,".mk")){label="MK";c=(Color){230,120,80,255};}
        else if(!strcmp(dot,".conf")||!strcmp(dot,".ini")||!strcmp(dot,".in")){label="CFG";c=(Color){170,170,120,255};}
    }else if(!strcmp(name,"Makefile")){label="MK";c=(Color){230,120,80,255};}
    float tw=(float)strlen(label)*cv.cw[0],w=tw+9<33?33:tw+9;
    rect(x,y+3,w,27,mix(under,c,.22f));text_at(label,x+(w-tw)/2,y+4,c);
    return w;
}
static void chevron(float x,float y,bool open,Color c){   /* a 12 px triangle: right when closed, down when open */
    if(open)tri(x,y,x+6,y+8,x+12,y,c);else tri(x+2,y-3,x+2,y+9,x+10,y+3,c);
}
static void button(Rectangle r,const char *label,bool on,bool hot){
    rectr(r,on?c_select_on:hot?c_hover:c_tabs);frame(r,on?c_accent:c_border);
    if(label)text_at(label,r.x+(r.width-(float)strlen(label)*cv.cw[0])/2,r.y+(r.height-FS)/2,on||hot?c_white:c_text);
}
static void field(Rectangle r,const char *value,const char *hint,bool on,const char *right){
    rectr(r,c_window);frame(r,on?c_accent:c_border);
    float ty=r.y+(r.height-FS)/2;
    if(value[0])text_fit(value,r.x+12,ty,(int)((r.width-24)/cv.cw[0])-(right?(int)strlen(right)+1:0),c_white);
    else if(!on)text_at(hint,r.x+12,ty,c_dim);
    if(on&&!cv.still&&fmod(GetTime(),1.0)<.5)rect(r.x+12+(float)strlen(value)*cv.cw[0]+1,r.y+8,2,r.height-16,c_white);
    if(right&&right[0])text_right(right,r.x+r.width-10,ty,c_dim);
}
/* the first file under a node (for its mark and its tree), or -1 */
static int first_file_under(int node){
    for(int i=node+1;i<cv.tree.count;i++)if(!cv.tree.node[i].dir)for(int p=i;p>=0;p=cv.tree.node[p].parent)if(p==node)return cv.tree.node[i].file;
    return -1;
}
/* a folder of another repository names where its files were copied from, in up to two lines */
static int page_source(char lines[][160]){
    int f=cv.sel?first_file_under(cv.sel):-1;
    const CodeViewSource *s=f>=0?code_view_source(&cv.man,&cv.man.files[f]):NULL;
    if(!s||s->commit[0]=='-')return 0;
    char whole[300];snprintf(whole,sizeof whole,"Source: %s, branch %s, commit %s%s (%s)",s->label,s->branch,s->commit,s->dirty?" + local changes":"",s->date);
    return wrap(whole,(int)((body_rect().width-72)/cv.cw[0]),lines,2);
}
/* the folder page's heading block; returns the y of its first child row and the wrapped text */
static float page_list_y(char lines[][160], int *count){
    Rectangle b=body_rect();const CodeViewNode *d=&cv.tree.node[cv.sel];
    const char *text=cv.sel==0?(cv.man.folder_count&&!strcmp(cv.man.folders[0].id,".")?cv.man.folders[0].text:""):d->folder>=0?cv.man.folders[d->folder].text:"";
    *count=wrap(text,(int)((b.width-72)/cv.cw[0]),lines,8);
    char source[2][160];int n=page_source(source);
    return b.y+30+60+36+12+(float)(*count*UI_LINE)+30+(n?n*UI_LINE+9:0);
}
static void draw_page(Vector2 mouse,bool live){
    Rectangle b=body_rect();const CodeViewNode *d=&cv.tree.node[cv.sel];
    char lines[8][160];int count;float list_y=page_list_y(lines,&count);
    float x=b.x+36,y=b.y+30;
    int first=cv.sel?first_file_under(cv.sel):-1,mark=first>=0?cv.man.files[first].mark:-1;
    rect(b.x,b.y,6,list_y-b.y-18,cv.sel==0?c_accent:mark_colour(mark));
    text_big(node_label(cv.sel),x,y,c_white);y+=60;
    const char *counts=TextFormat("%s %s   %s lines",fmt_int(d->files),d->files==1?"file":"files",fmt_int(d->lines));text_at(counts,x,y,c_dim);
    if(cv.sel!=0&&mark>=0){float mx=x+((float)strlen(counts)+3)*cv.cw[0];rect(mx,y+5,15,15,mark_colour(mark));text_at(mark_words(mark),mx+27,y,mark_colour(mark));}
    y+=36+12;
    for(int i=0;i<count;i++)text_at(lines[i],x,y+i*UI_LINE,c_text);
    char source[2][160];int sn=page_source(source);
    for(int i=0;i<sn;i++)text_at(source[i],x,y+(count+i)*UI_LINE+9,c_dim);
    rect(x,list_y-16,b.width-72,1,c_border);
    int kids[256];int n=page_children(kids,256);
    int top=(int)cv.page_scroll;if(top>n-1)top=n>0?n-1:0;
    int cols=(int)((b.width-72-42)/cv.cw[0]);
    int fit=(int)((b.y+b.height-list_y)/PAGE_ROW);
    if(n>fit&&fit>0){float h=(b.y+b.height-list_y)*fit/n;rect(b.x+b.width-12,list_y+(b.y+b.height-list_y-h)*top/(float)(n-fit>0?n-fit:1),6,h,c_thumb);}
    for(int i=top;i<n;i++){
        float ry=list_y+(i-top)*PAGE_ROW;if(ry+PAGE_ROW>b.y+b.height)break;
        const CodeViewNode *k=&cv.tree.node[kids[i]];Rectangle row={b.x+18,ry,b.width-36,PAGE_ROW};
        if(live&&inside(mouse,row))rectr(row,c_hover);
        const char *desc="";
        if(k->dir){chevron(x,ry+14,false,c_dim);text_at(node_label(kids[i]),x+24,ry+4,c_white);desc=k->folder>=0?cv.man.folders[k->folder].text:"";}
        else{const CodeViewFile *f=&cv.man.files[k->file];badge(k->name,x-6,ry+1,c_window);text_at(k->name,x+42,ry+4,mark_colour(f->mark));desc=f->text;}
        text_right(k->dir?TextFormat("%s %s  %s lines",fmt_int(k->files),k->files==1?"file":"files",fmt_int(k->lines)):TextFormat("%s lines",fmt_int(k->lines)),b.x+b.width-36,ry+4,c_dim);
        char one[200];int len=0;for(const char *p=desc;*p&&len<(int)sizeof(one)-1;p++){one[len++]=*p;if(*p=='.'&&(p[1]==' '||!p[1]))break;}   /* its first sentence */
        one[len]=0;text_fit(one,x+42,ry+34,cols,c_dim);
    }
}
static void draw_code(Vector2 mouse,bool live){
    Rectangle c=code_rect();const CodeViewFile *open=&cv.man.files[cv.file];
    int z=cv.zoom,lh=zoom_line[z];float cw=cwz(),gut=gutter(),cx=c.x+gut;
    int cols=code_cols(),h0=cv.hscroll,top=(int)cv.scroll,v=visible_lines(),dg=digits();
    float ah=about_h();
    if(ah>0){   /* the band: whose words, then the words */
        Rectangle b=body_rect();rect(b.x,b.y,b.width,ah-1,c_side);rect(b.x,b.y,6,ah-1,mark_colour(open->mark));rect(b.x,b.y+ah-1,b.width,1,c_border);
        const char *tag=about_tag(open);int n=(int)strlen(tag);
        text_at(tag,b.x+30,b.y+9,c_dim);
        if((int)strlen(cv.about_lines[0])>n)text_at(cv.about_lines[0]+n,b.x+30+n*cv.cw[0],b.y+9,c_text);
        for(int i=1;i<cv.about_count;i++)text_at(cv.about_lines[i],b.x+30,b.y+9+i*UI_LINE,c_text);
    }
    if(h0>0)rect(cx+2,c.y,2,c.height,c_accent);   /* text is hidden on the left */
    const char *needle=(cv.find[0]&&cv.find[0]!=':')?cv.find:NULL;int nlen=needle?(int)strlen(needle):0;
    double age=cv.still?9:GetTime()-cv.mark_time;float flash=age<.6?1:age<1.0?(float)(1-(age-.6)/.4):0;
    for(int k=0;k<v&&top+k<cv.txt.lines;k++){
        int line=top+k;float y=c.y+k*lh,ty=y+(lh-zoom_fs[z])/2;
        bool marked=line==cv.mark_line;
        if(marked){rect(c.x,y,c.width-VBAR_W,lh,mix(c_mark,c_mark_flash,flash));rect(c.x,y,6,lh,c_gold);}
        text_z(z,TextFormat("%*d",dg,line+1),c.x+cw,ty,marked?c_gold:c_dim);
        const char *base=cv.txt.text+cv.txt.start[line];int len=cv.txt.length[line];LineSpans ls=cv.line_spans[line];
        if(needle)for(int at=code_view_match_at(base,len,0,needle);at>=0;at=code_view_match_at(base,len,at+1,needle)){
            int a=at<h0?h0:at,e=at+nlen>h0+cols?h0+cols:at+nlen;
            if(e>a)rect(cx+9+(a-h0)*cw,y+2,(e-a)*cw,lh-4,(line==cv.find_line&&at==cv.find_col)?c_match_on:c_match);
        }
        for(int q=0;q<ls.count;q++){
            const Span *sp=&cv.spans[ls.start+q];int a=sp->start,e=sp->start+sp->len;
            if(e<=h0)continue;if(a>=h0+cols)break;
            if(a<h0)a=h0;if(e>h0+cols)e=h0+cols;
            if(sp->kind==K_PLAIN){bool space=true;for(int i=a;i<e;i++)if(base[i]!=' '){space=false;break;}if(space)continue;}
            text_n(z,base+a,e-a,cx+9+(a-h0)*cw,ty,k_colour[sp->kind]);
        }
        if(len>h0+cols){float mx=c.x+c.width-VBAR_W-9,my=y+lh/2;tri(mx,my-6,mx,my+6,mx+7,my,c_ours);}   /* more to the right */
        if(h0>0){bool hidden=false;for(int i=0;i<h0&&i<len;i++)if(base[i]!=' '){hidden=true;break;}
            if(hidden){float mx=cx-3,my=y+lh/2;tri(mx,my-5,mx-6,my,mx,my+5,c_accent);}}                 /* more to the left */
    }
    if(max_scroll()>0){Rectangle b=vbar_rect(),t=vthumb_rect();rectr(b,c_window);rectr(t,cv.drag==DRAG_VBAR||(live&&inside(mouse,b))?c_thumb_hot:c_thumb);}
    if(need_hbar()){Rectangle b=hbar_rect(),t=hthumb_rect();rect(c.x,b.y,c.width,HBAR_H,c_window);rect(c.x,b.y,c.width,1,c_border);
        rectr(t,cv.drag==DRAG_HBAR||(live&&inside(mouse,b))?c_thumb_hot:c_thumb);}
}
static void draw_all(Vector2 mouse){
    bool live=!cv.blocked;
    /* frame and title bar */
    rect(win.x-1,win.y-1,win.width+2,win.height+2,c_border);rectr(win,c_window);
    rect(win.x,win.y,win.width,TITLE_H,c_title);
    float ty=win.y+(TITLE_H-FS)/2;
    const CodeViewScene *scene=code_view_scene(&cv.man,cv.scene);
    text_at("SOURCE CODE",win.x+24,ty,c_white);
    text_at(TextFormat("/  %s",scene?scene->title:"ALL SOFTWARE"),win.x+24+13*cv.cw[0],ty,c_dim);
    text_right(TextFormat("%s files   %s lines",fmt_int(cv.man.total_files),fmt_int(cv.man.total_lines)),win.x+win.width-69-24,ty,c_dim);
    if(link_differs()){Rectangle r=chip_rect();bool hot=live&&inside(mouse,r);rectr(r,hot?c_mark_flash:c_chip);frame(r,c_gold);text_at(link_label(),r.x+18,r.y+(r.height-FS)/2,c_gold);}
    Rectangle cr=close_rect();if(live&&inside(mouse,cr))rectr(cr,c_close_hot);
    {float mx=cr.x+cr.width/2,my=cr.y+cr.height/2,k=9;stroke(mx-k,my-k,mx+k,my+k,2.5f,c_white);stroke(mx+k,my-k,mx-k,my+k,2.5f,c_white);}
    /* the explorer */
    if(!cv.wide){
        Rectangle s=side_rect();rectr(s,c_side);rect(s.x+s.width,s.y,1,s.height,c_border);
        if(cv.focus==FOCUS_LIST)rect(s.x,s.y,s.width,3,c_accent);
        text_at("EXPLORER",s.x+30,s.y+11,c_dim);
        Rectangle hr=hide_rect();bool hot=live&&inside(mouse,hr);if(hot)rectr(hr,c_hover);
        {float mx=hr.x+hr.width/2,my=hr.y+hr.height/2;Color c=hot?c_white:c_dim;
         stroke(mx-1,my-7,mx-8,my,2,c);stroke(mx-8,my,mx-1,my+7,2,c);stroke(mx+8,my-7,mx+1,my,2,c);stroke(mx+1,my,mx+8,my+7,2,c);}
        field(filter_rect(),cv.filter,"filter files   /",cv.typing==TYPE_FILTER,cv.filter[0]?TextFormat("%d",cv.tree.rows):NULL);
        Rectangle l=list_rect();
        for(int i=(int)(cv.list_scroll/ROW_H);i<cv.tree.rows;i++){
            float y=l.y+i*ROW_H-cv.list_scroll;if(y<l.y-.5f)continue;if(y+ROW_H>l.y+l.height+.5f)break;
            int node=cv.tree.row[i];const CodeViewNode *d=&cv.tree.node[node];float x=l.x+14+d->depth*21;
            Rectangle row={l.x,y,l.width,ROW_H};Color under=c_side;
            if(node==cv.sel){under=cv.focus==FOCUS_LIST?c_select_on:c_select;rectr(row,under);}
            else if(live&&inside(mouse,row)&&inside(mouse,l)){under=c_hover;rectr(row,under);}
            else if(d->depth==0){under=c_top;rectr(row,under);}
            for(int g=1;g<=d->depth;g++)rect(l.x+20+(g-1)*21,y,1,ROW_H,c_guide);
            float right=l.x+l.width-18,ty2=y+(ROW_H-FS)/2;
            if(d->dir){
                chevron(x,y+11,d->open||cv.filter[0],d->depth==0?c_text:c_dim);
                text_fit(node_label(node),x+24,ty2,(int)((right-60-(x+24))/cv.cw[0]),d->depth==0?c_white:c_text);
                text_right(fmt_int(d->files),right,ty2,c_dim);
            }else{
                const CodeViewFile *f=&cv.man.files[d->file];
                badge(d->name,x,y,under);
                text_fit(d->name,x+42,ty2,(int)((right-100-(x+42))/cv.cw[0]),mark_colour(f->mark));
                text_right(fmt_int(f->lines),right-30,ty2,c_dim);
                text_at(mark_letter(f->mark),right-10,ty2,mark_colour(f->mark));
            }
        }
        if(max_list_scroll()>0){float h=l.height*l.height/(cv.tree.rows*ROW_H);if(h<45)h=45;
            rect(l.x+l.width-9,l.y+(l.height-h)*cv.list_scroll/max_list_scroll(),6,h,c_thumb);}
        float ly=s.y+s.height-LEGEND_H;rect(s.x,ly,s.width,1,c_border);ly+=12;   /* the legend */
        rect(s.x+30,ly+8,15,15,c_hand);text_at("H  handwritten chess engine",s.x+60,ly+3,c_hand);
        rect(s.x+30,ly+8+UI_LINE,15,15,c_team);text_at("T  team firmware",s.x+60,ly+3+UI_LINE,c_team);
        rect(s.x+30,ly+8+2*UI_LINE,15,15,c_ours);text_at("M  Pi programs, input board firmware, tools",s.x+60,ly+3+2*UI_LINE,c_ours);
    }
    /* the pane: tab strip, crumb, then a file or a folder page */
    Rectangle p=pane_rect();bool file=showing_file();
    rect(p.x,p.y,p.width,TABSTRIP_H,c_tabs);
    if(cv.focus==FOCUS_PANE)rect(p.x,p.y,p.width,3,c_accent);
    float tx=p.x;
    if(cv.wide){Rectangle sr=show_rect();bool hot=live&&inside(mouse,sr);if(hot)rectr(sr,c_hover);
        float mx=sr.x+sr.width/2,my=sr.y+sr.height/2;Color c=hot?c_white:c_dim;
        stroke(mx-8,my-7,mx-1,my,2,c);stroke(mx-1,my,mx-8,my+7,2,c);stroke(mx+1,my-7,mx+8,my,2,c);stroke(mx+8,my,mx+1,my+7,2,c);tx=sr.x+sr.width+6;}
    const char *name=node_label(cv.sel);
    {float w=(float)strlen(name)*cv.cw[0]+(file?84:48);
     rect(tx,p.y+3,w,TABSTRIP_H-3,c_tab_on);
     if(file){badge(name,tx+12,p.y+9,c_tab_on);text_at(name,tx+60,p.y+(TABSTRIP_H-FS)/2+1,mark_colour(cv.man.files[cv.file].mark));}
     else text_at(name,tx+24,p.y+(TABSTRIP_H-FS)/2+1,c_white);}
    button(wide_rect(),NULL,cv.wide,live&&inside(mouse,wide_rect()));
    {Rectangle r=wide_rect();float mx=r.x+r.width/2,my=r.y+r.height/2;Color c=cv.wide?c_white:c_text;   /* two arrows pointing apart */
     stroke(mx-13,my,mx+13,my,2,c);tri(mx-15,my,mx-8,my+6,mx-8,my-6,c);tri(mx+15,my,mx+8,my-6,mx+8,my+6,c);}
    button(plus_rect(),"A+",false,live&&inside(mouse,plus_rect())&&cv.zoom<2);
    button(minus_rect(),"A-",false,live&&inside(mouse,minus_rect())&&cv.zoom>0);
    button(info_rect(),"i",cv.about&&file,live&&inside(mouse,info_rect()));
    if(file)field(find_rect(),cv.find,"find   /",cv.typing==TYPE_FIND,cv.find[0]&&cv.find[0]!=':'?TextFormat("%d of %d",cv.match_index,cv.match_count):NULL);
    {float x=p.x+24,y=p.y+TABSTRIP_H+(CRUMB_H-FS)/2;int chain[8];int n=0;   /* the crumb */
     for(int q=cv.sel;q>0&&n<8;q=cv.tree.node[q].parent)chain[n++]=q;
     text_at("ALL SOFTWARE",x,y,n?c_dim:c_text);x+=12*cv.cw[0];
     for(int i=n-1;i>=0;i--){text_at(" > ",x,y,c_dim);x+=3*cv.cw[0];const char *part=node_label(chain[i]);text_at(part,x,y,i?c_dim:c_text);x+=(float)strlen(part)*cv.cw[0];}
     if(file){const CodeViewFile *f=&cv.man.files[cv.file];const CodeViewSource *t=code_view_source(&cv.man,f);const char *colon=strchr(f->origin,':');
        bool other=t&&t->commit[0]!='-';
        const char *where=TextFormat("%s%s%s",colon?colon+1:f->origin,other?"   @ ":"",other?t->commit:"");
        if(x+(float)strlen(where)*cv.cw[0]+60<p.x+p.width)text_right(where,p.x+p.width-24,y,c_dim);}
     rect(p.x,p.y+TABSTRIP_H+CRUMB_H-1,p.width,1,c_border);}
    if(file)draw_code(mouse,live);else draw_page(mouse,live);
    /* the status bar */
    float sy=win.y+win.height-STATUS_H,sty=sy+(STATUS_H-FS)/2;rect(win.x,sy,win.width,STATUS_H,cv.note[0]?c_note:c_status);
    if(cv.note[0])text_at(cv.note,win.x+24,sty,c_white);
    else if(file){const CodeViewFile *f=&cv.man.files[cv.file];const CodeViewSource *t=code_view_source(&cv.man,f);
        text_at(TextFormat("%s   |   %s",mark_words(f->mark),t?t->label:""),win.x+24,sty,c_white);}
    else text_at(TextFormat("ECE453 team 05   |   copied %s",cv.man.date),win.x+24,sty,c_white);
    if(file&&!cv.note[0]){
        int v=visible_lines(),last=(int)cv.scroll+v;if(last>cv.txt.lines)last=cv.txt.lines;
        int lastc=cv.hscroll+code_cols();if(lastc>cv.txt.longest)lastc=cv.txt.longest;
        text_right(TextFormat("Lines %d-%d of %s    Columns %d-%d of %d    %s",cv.txt.lines?(int)cv.scroll+1:0,last,fmt_int(cv.txt.lines),
            cv.hscroll+1,lastc<1?1:lastc,cv.txt.longest,language_name(cv.man.files[cv.file].id)),win.x+win.width-24,sty,c_white);
    }
}

void code_view_init(Font ui_font){
    cv.ui=ui_font;
    const char *path="visual_lab/assets/fonts/JetBrainsMono-Regular.ttf";
    static int glyphs[95+64];int count=0;const int *extra;int extras=code_view_extra_chars(&extra);   /* ASCII and the kept characters */
    for(int c=32;c<127;c++)glyphs[count++]=c;
    for(int i=0;i<extras&&count<(int)(sizeof glyphs/sizeof glyphs[0]);i++)glyphs[count++]=extra[i];
    for(int z=0;z<3;z++){
        cv.font[z]=FileExists(path)?LoadFontEx(path,zoom_fs[z],glyphs,count):GetFontDefault();
        if(cv.font[z].glyphCount<=0)cv.font[z]=GetFontDefault();
        SetTextureFilter(cv.font[z].texture,TEXTURE_FILTER_POINT);
        cv.cw[z]=MeasureTextEx(cv.font[z],"M",(float)zoom_fs[z],0).x;if(cv.cw[z]<1)cv.cw[z]=9;
    }
    cv.big=FileExists(path)?LoadFontEx(path,48,glyphs,count):GetFontDefault();SetTextureFilter(cv.big.texture,TEXTURE_FILTER_POINT);
    cv.fonts=true;
    const char *e=getenv("LAB_CODE_VIEW_MANIFEST");
    snprintf(cv.manifest_path,sizeof cv.manifest_path,"%s",e&&*e?e:manifest_default);
    load_manifest();
    e=getenv("LAB_CODE_VIEW");cv.want_open=e&&*e&&*e!='0';
    e=getenv("LAB_CODE_VIEW_FILE");snprintf(cv.want_file,sizeof cv.want_file,"%s",e?e:"");
    e=getenv("LAB_CODE_VIEW_LINE");cv.want_line=e?atoi(e):0;
    e=getenv("LAB_CODE_VIEW_COL");cv.want_col=e?atoi(e):0;
    e=getenv("LAB_CODE_VIEW_SELECT");snprintf(cv.want_select,sizeof cv.want_select,"%s",e?e:"");
    e=getenv("LAB_CODE_VIEW_EXPAND");snprintf(cv.want_expand,sizeof cv.want_expand,"%s",e?e:"");
    e=getenv("LAB_CODE_VIEW_ZOOM");cv.zoom=e?atoi(e):0;if(cv.zoom<0||cv.zoom>2)cv.zoom=0;
    e=getenv("LAB_CODE_VIEW_WIDE");cv.wide=e&&*e=='1';
    e=getenv("LAB_CODE_VIEW_ABOUT");if(e&&*e=='0')cv.about=false;
    e=getenv("LAB_CODE_VIEW_FIND");snprintf(cv.find,sizeof cv.find,"%s",e?e:"");
    e=getenv("LAB_CODE_VIEW_FILTER");snprintf(cv.filter,sizeof cv.filter,"%s",e?e:"");
    e=getenv("LAB_CODE_VIEW_STILL");cv.still=e&&*e=='1';
    cv.pending=true;
    printf("Code view: fonts %d/%d/%d px, advance %.0f/%.0f/%.0f px\n",zoom_fs[0],zoom_fs[1],zoom_fs[2],cv.cw[0],cv.cw[1],cv.cw[2]);
}
void code_view_draw_button(Vector2 mouse, float opacity, bool backing){
    if(!cv.fonts||!cv.button_visible||opacity<=.001f)return;
    Rectangle r=cv.button;bool over=!cv.blocked&&inside(mouse,r),on=cv.open;
    if(backing)DrawRectangle((int)r.x-8,16,(int)r.width+16,66,Fade(BLACK,.85f*opacity));
    DrawRectangleRec(r,Fade(on?(Color){24,65,45,255}:over?(Color){19,42,32,255}:(Color){9,25,19,255},opacity));
    DrawRectangleLinesEx(r,1,Fade(on?(Color){108,247,172,255}:(Color){33,66,49,255},opacity));
    const char *label="CODE";float px=15*1.38f; /* main.c draws its mono labels at 1.38x their nominal size */
    Vector2 size=MeasureTextEx(cv.ui,label,px,.5f);
    DrawTextEx(cv.ui,label,(Vector2){r.x+(r.width-size.x)/2,r.y+(r.height-size.y)/2},px,.5f,Fade(on?(Color){108,247,172,255}:(Color){203,235,219,255},opacity));
}
/* ---- the cached picture (knob code_view.cache, original 0; code.md 2.11) ----
 * With the knob on, the window draws itself into its own texture only when something it draws from
 * changed, at the end of code_view_update, before the frame's own passes begin; code_view_draw then
 * copies that texture with blending off (the texture already holds what direct drawing would leave),
 * so a still window costs one quad. If anything changed after the update (a slide's link opened on
 * the same frame), the stamp at draw time differs and that frame is drawn directly: never stale. */
static RenderTexture2D cache;static unsigned cache_stamp;static int cache_redraws;
static bool cache_on(void){return lab_quality("code_view.cache",0)>=.5f;}
static unsigned stamp_add(unsigned h,const void *data,size_t n){const unsigned char *p=data;for(size_t i=0;i<n;i++){h^=p[i];h*=16777619u;}return h;}
/* what the pointer is over, as far as the picture shows it (hover fills and hot thumbs) */
static int hover_id(Vector2 mouse){
    if(cv.blocked||!inside(mouse,win))return -1;
    if(link_differs()&&inside(mouse,chip_rect()))return 10;
    if(!cv.wide&&inside(mouse,list_rect()))return 1000+(int)((mouse.y-list_rect().y+cv.list_scroll)/ROW_H);
    if(inside(mouse,close_rect()))return 1;if(inside(mouse,wide_rect()))return 2;if(inside(mouse,plus_rect()))return 3;
    if(inside(mouse,minus_rect()))return 4;if(inside(mouse,info_rect()))return 5;if(!cv.wide&&inside(mouse,hide_rect()))return 6;
    if(cv.wide&&inside(mouse,show_rect()))return 7;
    if(showing_file()){if(inside(mouse,vbar_rect()))return 8;if(need_hbar()&&inside(mouse,hbar_rect()))return 9;return 0;}
    char lines[8][160];int count;float y0=page_list_y(lines,&count);
    return mouse.y<y0?0:100000+(int)floorf((mouse.y-y0)/PAGE_ROW);
}
static unsigned state_stamp(Vector2 mouse){
    double age=GetTime()-cv.mark_time;
    int v[]={cv.sel,cv.file,cv.hscroll,cv.zoom,cv.wide,cv.about,cv.focus,cv.typing,cv.tree.rows,cv.drag,cv.match_count,cv.match_index,
        cv.find_line,cv.find_col,cv.mark_line,hover_id(mouse),(int)cv.mtime,cv.link_file,cv.link_line,cv.man.file_count,cv.blocked,
        cv.typing&&!cv.still?(int)(GetTime()*2):0,                                      /* the caret */
        cv.mark_line>=0&&!cv.still&&age<1.05?(int)(age*30):-1};                         /* the flash */
    float f[]={cv.scroll,cv.list_scroll,cv.page_scroll};
    unsigned h=stamp_add(2166136261u,v,sizeof v);h=stamp_add(h,f,sizeof f);
    h=stamp_add(h,cv.filter,strlen(cv.filter));h=stamp_add(h,cv.find,strlen(cv.find));h=stamp_add(h,cv.note,strlen(cv.note));h=stamp_add(h,cv.scene,strlen(cv.scene));
    for(int i=0;i<cv.tree.count;i++)if(cv.tree.node[i].dir)h=stamp_add(h,&cv.tree.node[i].open,1);
    return h|1u;   /* never 0, the stamp of no picture */
}
static void cache_prepare(Vector2 mouse){
    if(!cv.open||!cv.fonts||!cache_on())return;
    if(!cache.id){cache=LoadRenderTexture((int)win.width+2,(int)win.height+2);SetTextureFilter(cache.texture,TEXTURE_FILTER_POINT);cache_stamp=0;
        printf("Code view: cached picture on (code_view.cache)\n");}
    unsigned stamp=state_stamp(mouse);
    if(stamp==cache_stamp)return;
    BeginTextureMode(cache);rlPushMatrix();rlTranslatef(-(win.x-1),-(win.y-1),0);
    for(pass=0;pass<3;pass++)draw_all(mouse);
    rlPopMatrix();EndTextureMode();
    cache_stamp=stamp;cache_redraws++;
}
void code_view_draw(Vector2 mouse){
    if(!cv.open||!cv.fonts)return;
    if(cache.id&&cache_on()&&cache_stamp==state_stamp(mouse)){
        rlDrawRenderBatchActive();rlDisableColorBlend();
        DrawTexturePro(cache.texture,(Rectangle){0,0,win.width+2,-(win.height+2)},(Rectangle){win.x-1,win.y-1,win.width+2,win.height+2},(Vector2){0,0},0,WHITE);
        rlDrawRenderBatchActive();rlEnableColorBlend();
        cv.frames++;
        static int stats=-1;if(stats<0){const char *e=getenv("LAB_CODE_VIEW_STATS");stats=e&&*e=='1';}
        if(stats&&cv.frames%60==1)printf("Code view cost: cached, %d redraws in %d frames\n",cache_redraws,cv.frames);
        return;
    }
    double t0=GetTime();cv.n_shapes=cv.n_text=cv.n_glyph=0;
    for(pass=0;pass<3;pass++)draw_all(mouse);
    cv.draw_seconds+=GetTime()-t0;cv.frames++;
    static int stats=-1;if(stats<0){const char *e=getenv("LAB_CODE_VIEW_STATS");stats=e&&*e=='1';}
    if(stats&&cv.frames%60==1)
        printf("Code view cost: %d shapes, %d text calls, %d glyphs a frame; draw %.3f ms a frame (mean of %d, CPU only)\n",
            cv.n_shapes,cv.n_text,cv.n_glyph,1000.0*cv.draw_seconds/cv.frames,cv.frames);
}

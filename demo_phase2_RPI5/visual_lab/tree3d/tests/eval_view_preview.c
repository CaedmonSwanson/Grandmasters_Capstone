/* The eval animation (eval_view.c) as still frames, without the show: each position, area size
 * and time is drawn by lab_eval_draw into a render target of the area's size and saved as a
 * PNG, plus one contact sheet per position and size. The window is hidden (it never appears
 * and takes no focus). Run from the project folder, so the fonts load as the show loads them.
 *
 *   build/eval_view_preview OUT_DIR [--times LIST] [--sizes LIST] [--only NAME] [--sheet-only]
 *                                   [--bench FRAMES]
 *     --times  0,1,2.5,5,7.5,10 (default), or FIRST:LAST:STEP
 *     --sizes  1600x1030,1024x768,640x480 (default): the primary's tree view, the secondary's
 *              canvas, the smallest area the view supports
 *     --area   X,Y,W,H: draw into that rectangle of each size's target (e.g. 0,96,1600,1030 in
 *              1600x1200, the primary's tree view on its canvas) instead of the whole target
 *     --only   one position by name (start, middlegame, live_leaf, endgame, rook_endgame, promotion, queens, kings, invalid)
 *     --bench  times lab_eval_draw over FRAMES frames per size (the whole ten seconds, evenly):
 *              its CPU time, and the frame's time with the GPU drained (glFinish) less that of
 *              an empty frame drained the same way. This machine's GPU, not a Pi's. */
#include "raylib.h"
#include "rlgl.h"
#include "../eval_view.h"
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const struct { const char *name,*fen,*title; } positions[]={
    {"start","rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR","Starting position"},
    {"middlegame","r2q1rk1/pp2bppp/2n1pn2/3p1b2/3P4/2NBPN2/PP3PPP/R1BQ1RK1","Final position of the best line, depth 10"},
    /* the engine's own depth-10 line from the opening (the saved live session's turn 0) */
    {"live_leaf","rnbqk2r/ppppbppp/8/4N1n1/6Q1/2P5/PP1P1PPP/RNB1KB1R","Best line, depth 10: 1.e4 e5 2.Nf3 Nf6 3.c3 Be7 4.Nxe5 Nxe4 5.Qg4 Ng5"},
    {"endgame","8/5pk1/6p1/8/4P3/5K2/6P1/8","Final position of the best line, depth 8"},
    {"rook_endgame","8/8/4k3/8/2R5/6P1/5PK1/3r4","Leaf of the search, depth 9"},
    {"promotion","Q1bqkbnr/p1pppppp/8/8/8/8/PPPPPPP1/RNBQKBNR","After a promotion: two white queens (phase 25, capped)"},
    {"queens","4k3/8/8/8/8/8/8/QQQQKQQQ","Seven white queens against a bare king"},
    {"kings","8/8/4k3/8/8/3K4/8/8","Two bare kings"},
    {"invalid","4k3/8/8/3x4/8/8/8/4K3","A board with a square that is not a piece"},
};
enum { POSITIONS=(int)(sizeof positions/sizeof positions[0]) };

static void fen_board(const char *fen,char board[64]){
    memset(board,' ',64);
    int rank=7,file=0;
    for(const char *p=fen;*p&&*p!=' ';p++){
        if(*p=='/'){rank--;file=0;}
        else if(*p>='1'&&*p<='8')file+=*p-'0';
        else if(rank>=0&&file<8)board[rank*8+file++]=*p;
    }
}
static Font load_font(bool code){
    const char *paths_code[]={"visual_lab/assets/fonts/JetBrainsMono-Regular.ttf","/System/Library/Fonts/Monaco.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",NULL};
    const char *paths_text[]={"/System/Library/Fonts/Supplemental/Arial.ttf","visual_lab/assets/fonts/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",NULL};
    const char **paths=code?paths_code:paths_text;
    for(int i=0;paths[i];i++)if(FileExists(paths[i])){
        Font f=LoadFontEx(paths[i],48,NULL,0);
        if(f.glyphCount>0){SetTextureFilter(f.texture,TEXTURE_FILTER_BILINEAR);return f;}
    }
    fprintf(stderr,"Font (%s): built-in fallback\n",code?"code":"body");
    return GetFontDefault();
}
static int parse_times(const char *s,float *out,int max){
    float a,b,step;int n=0;
    if(sscanf(s,"%f:%f:%f",&a,&b,&step)==3&&step>0){for(float t=a;t<=b+1e-4f&&n<max;t+=step)out[n++]=t;return n;}
    for(const char *p=s;*p&&n<max;){out[n++]=strtof(p,NULL);p=strchr(p,',');if(!p)break;p++;}
    return n;
}
static int parse_sizes(const char *s,int sizes[][2],int max){
    int n=0;
    for(const char *p=s;*p&&n<max;){if(sscanf(p,"%dx%d",&sizes[n][0],&sizes[n][1])==2)n++;p=strchr(p,',');if(!p)break;p++;}
    return n;
}

int main(int argc,char **argv){
    if(argc<2||argv[1][0]=='-'){fprintf(stderr,"usage: %s OUT_DIR [--times LIST] [--sizes LIST] [--only NAME] [--sheet-only] [--bench FRAMES]\n",argv[0]);return 2;}
    const char *out=argv[1],*only=NULL;
    float times[256];int ntimes=parse_times("0,1,2.5,5,7.5,10",times,256);
    int sizes[8][2];int nsizes=parse_sizes("1600x1030,1024x768,640x480",sizes,8);
    int bench=0;bool sheet_only=false;Rectangle area_arg={0};
    for(int i=2;i<argc;i++){
        if(!strcmp(argv[i],"--times")&&i+1<argc)ntimes=parse_times(argv[++i],times,256);
        else if(!strcmp(argv[i],"--sizes")&&i+1<argc)nsizes=parse_sizes(argv[++i],sizes,8);
        else if(!strcmp(argv[i],"--only")&&i+1<argc)only=argv[++i];
        else if(!strcmp(argv[i],"--bench")&&i+1<argc)bench=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--sheet-only"))sheet_only=true;
        else if(!strcmp(argv[i],"--area")&&i+1<argc){if(sscanf(argv[++i],"%f,%f,%f,%f",&area_arg.x,&area_arg.y,&area_arg.width,&area_arg.height)!=4){fprintf(stderr,"--area X,Y,W,H\n");return 2;}}
        else{fprintf(stderr,"unknown argument: %s\n",argv[i]);return 2;}
    }
    mkdir(out,0755);
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN|FLAG_WINDOW_UNFOCUSED);
    InitWindow(64,64,"eval view preview (hidden)");
    if(!IsWindowReady()){fputs("no OpenGL context\n",stderr);return 1;}
    Font body=load_font(false),code=load_font(true);
    int written=0;
    for(int z=0;z<nsizes;z++){
        int w=sizes[z][0],h=sizes[z][1];
        RenderTexture2D target=LoadRenderTexture(w,h);
        if(!IsRenderTextureValid(target)){fprintf(stderr,"no %dx%d target\n",w,h);return 1;}
        if(bench>0){
            char board[64];LabEvalBreakdown b;fen_board(positions[1].fen,board);lab_eval_compute(board,&b);
            lab_eval_draw(board,&b,0,(Rectangle){0,0,(float)w,(float)h},body,code,NULL); /* first-draw set-up, not timed */
            double total=0,worst=0,drained=0,empty=0;
            for(int f=0;f<bench;f++){
                float t=LAB_EVAL_SECONDS*f/(bench>1?bench-1:1);
                glFinish();double e0=GetTime();
                BeginTextureMode(target);ClearBackground(BLACK);EndTextureMode();glFinish();
                double e1=GetTime();
                BeginTextureMode(target);ClearBackground(BLACK);
                double t0=GetTime();lab_eval_draw(board,&b,t,(Rectangle){0,0,(float)w,(float)h},body,code,positions[1].title);double dt=GetTime()-t0;
                rlDrawRenderBatchActive();EndTextureMode();glFinish();
                double t1=GetTime();
                total+=dt;if(dt>worst)worst=dt;drained+=t1-e1;empty+=e1-e0;
            }
            printf("bench %dx%d: lab_eval_draw %.3f ms mean CPU (%.3f worst); with the GPU drained %.3f ms a frame more than an empty one (%d frames, %s)\n",
                   w,h,total*1e3/bench,worst*1e3,(drained-empty)*1e3/bench,bench,positions[1].name);
        }
        for(int p=0;p<POSITIONS;p++){
            if(only&&strcmp(only,positions[p].name))continue;
            char board[64];LabEvalBreakdown b;fen_board(positions[p].fen,board);lab_eval_compute(board,&b);
            /* the contact sheet: frames at half size (third for big sets), 4 across */
            int across=ntimes<4?ntimes:4,down=(ntimes+across-1)/across,div=ntimes>8?3:2;
            Image sheet=GenImageColor(across*(w/div+8)+8,down*(h/div+28)+8,(Color){0,0,0,255});ImageFormat(&sheet,PIXELFORMAT_UNCOMPRESSED_R8G8B8);
            for(int i=0;i<ntimes;i++){
                BeginTextureMode(target);ClearBackground(BLACK);
                Rectangle area=area_arg.width>0?area_arg:(Rectangle){0,0,(float)w,(float)h};
                lab_eval_draw(board,&b,times[i],area,body,code,positions[p].title);
                EndTextureMode();
                /* opaque, as the display shows it: translucent shapes also blend the target's
                 * alpha (raylib's alpha blending), which a display ignores but a PNG keeps */
                Image frame=LoadImageFromTexture(target.texture);ImageFlipVertical(&frame);ImageFormat(&frame,PIXELFORMAT_UNCOMPRESSED_R8G8B8);
                char path[512];
                if(!sheet_only){snprintf(path,sizeof path,"%s/%s_%dx%d_t%05.2f.png",out,positions[p].name,w,h,times[i]);if(ExportImage(frame,path))written++;}
                int col=i%across,row=i/across;
                Rectangle dst={(float)(8+col*(w/div+8)),(float)(8+row*(h/div+28)+20),(float)(w/div),(float)(h/div)};
                ImageDraw(&sheet,frame,(Rectangle){0,0,(float)w,(float)h},dst,WHITE);
                ImageDrawText(&sheet,TextFormat("t = %.2f s",times[i]),(int)dst.x,(int)dst.y-18,16,(Color){255,209,115,255});
                UnloadImage(frame);
            }
            char path[512];snprintf(path,sizeof path,"%s/sheet_%s_%dx%d.png",out,positions[p].name,w,h);
            if(ExportImage(sheet,path))written++;
            UnloadImage(sheet);
            printf("%-13s %dx%d  score %+d  (mg %d - %d = %d, eg %d - %d = %d, phase %d of raw %d)\n",positions[p].name,w,h,b.score,
                   b.mg_side[0],b.mg_side[1],b.mg_score,b.eg_side[0],b.eg_side[1],b.eg_score,b.phase,b.phase_raw);
        }
        UnloadRenderTexture(target);
    }
    lab_eval_release();
    if(body.texture.id!=GetFontDefault().texture.id)UnloadFont(body);
    if(code.texture.id!=GetFontDefault().texture.id)UnloadFont(code);
    CloseWindow();
    printf("%d images in %s\n",written,out);
    return 0;
}

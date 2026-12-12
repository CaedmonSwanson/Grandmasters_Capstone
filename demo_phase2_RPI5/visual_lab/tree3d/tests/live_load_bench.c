/* Measurement only: what the live loader thread does with one turn of a session,
 * depth by depth, with the program's own code. The loader's load_trace parses and
 * validates the depth files (the union of depths 1..d; with its per-turn cache,
 * as the program runs, only depth d's file is read: "rows"; --full reads every
 * depth again each time, as before); tree_build lays it out and makes the vertex arrays (main.c
 * passes it to the loader as its builder). Prints both times, the node count,
 * the bytes the render thread would then upload and the peak RSS.
 *     build/live_load_bench SESSION [TURN]
 * No window or GPU context is opened (as in live_tree_test.c). */
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
/* The loader itself, with its static parser and per-turn cache. */
#include "../live_view.c"

typedef struct {float zoom;} ViewOffset;
static Trace trace;
static Font font,mono;
static Color ink={203,235,219,255},muted={104,148,127,255},mint={108,247,172,255},gold={255,209,115,255},bg={4,13,11,255};
static int shown_edges;
static float sat(float x){return fmaxf(0,fminf(1,x));}
static float mixf(float a,float b,float t){return a+(b-a)*t;}
static float smooth(float x){x=sat(x);return x*x*(3-2*x);}
static Color alpha(Color c,float a){c.a=(unsigned char)(255*sat(a));return c;}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
static void line(Vector3 a,Vector3 b,Color c){DrawLine3D(a,b,c);}
static void text(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.5f,c);}
static Vector2 measure(Font f,const char*s,float size){return MeasureTextEx(f,s,size,.5f);}
static Camera3D offset_camera(Camera3D c,ViewOffset control){(void)control;return c;}
static int search_context_iteration(double t){int d=1+(int)floor(fmax(0,t)*4);return d>8?8:d;}
float lab_quality(const char *name,float original){(void)name;return original;}
#include "../tree_geometry.inc"

static double bench_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static double peak_mb(void){struct rusage u;getrusage(RUSAGE_SELF,&u);
#ifdef __APPLE__
    return u.ru_maxrss/1048576.0;
#else
    return u.ru_maxrss/1024.0;
#endif
}
int main(int argc,char **argv){
    (void)trace;(void)font;(void)mono;(void)ink;(void)muted;(void)mint;(void)gold;(void)bg;(void)shown_edges;
    bool full=argc>1&&!strcmp(argv[1],"--full");if(full){argv++;argc--;}
    if(argc<2){fprintf(stderr,"usage: %s [--full] SESSION [TURN]\n",argv[0]);return 2;}
    unsigned turn=argc>2?(unsigned)atoi(argv[2]):0;LabLiveState state;
    if(!lab_live_read_turn(argv[1],turn,&state)){fprintf(stderr,"cannot read turn %u of %s\n",turn,argv[1]);return 1;}
    printf("depth\tnodes\tfile_records\trows\tparse_ms\tlayout_ms\tupload_MB\tedges\tcontext_edges\tpeak_rss_MB\n");
    for(unsigned d=1;d<=state.completed_depth;d++){
        LabLiveState one=state;one.completed_depth=d;Trace t={0};char error[256];
        double a=bench_now();bool ok=load_trace(argv[1],&one,&t,error,sizeof(error),0,!full);double b=bench_now();unsigned rows=last_parsed_rows;
        if(!ok){printf("%u\tparse failed: %s\n",d,error);return 1;}
        TreeBuild *built=tree_build(&t,true);double c=bench_now();
        if(!built){printf("%u\t%d\tlayout failed\n",d,t.count);free(t.nodes);return 1;}
        size_t bytes=0;for(int part=0;part<TREE_UPLOAD_PARTS;part++)bytes+=tree_upload_bytes(built,part);
        printf("%u\t%d\t%u\t%u\t%.0f\t%.0f\t%.1f\t%d\t%d\t%.0f\n",d,t.count,state.iteration[d].candidates,rows,(b-a)*1e3,(c-b)*1e3,bytes/1048576.0,built->edge_count,built->context_count,peak_mb());
        fflush(stdout);tree_build_free(built);free(t.nodes);
    }
    return 0;
}

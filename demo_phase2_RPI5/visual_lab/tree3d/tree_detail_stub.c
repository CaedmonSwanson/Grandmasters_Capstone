/* Development stand-in for the renderer's level of detail (tree_detail.h), built only
 * with  make TREE_DETAIL_STUB=1  so that the TREE DETAIL panel (tree_ui.c) can be
 * built and tried before the renderer's own implementation (tree_geometry.inc) is
 * merged. Four plausible sliders and a made-up read-out that follows them; the
 * picture itself does not change. A default build never contains this file, and a
 * build that has the real implementation must not use the switch (the names would
 * be defined twice). */
#include "tree_detail.h"
#include <math.h>

static TreeDetailSlider sliders[]={
    /* name      unit       help (what moving it to the right does)                    min   max   value initial log  decimals */
    {"DETAIL",  "px",      "right: only branches at least this big on screen",           1,   64,    4,    4,  true,  1},
    {"REACH",   "plies",   "right: full detail this many plies past the focus",          1,   16,    8,    8,  false, 0},
    {"BUDGET",  "k edges", "right: a frame may draw more edges (the GPU's limit)",      20, 4000,  600,  600,  true,  0},
    {"GLOW",    "x",       "right: brighter fine branches",                           .25f,    4,    1,    1,  true,  2},
};
enum { COUNT=sizeof(sliders)/sizeof(sliders[0]) };
_Static_assert(COUNT<=TREE_DETAIL_SLIDERS,"at most TREE_DETAIL_SLIDERS sliders");

int tree_detail_slider_count(void){return COUNT;}
TreeDetailSlider tree_detail_slider(int index){
    if(index<0||index>=COUNT)return (TreeDetailSlider){0};
    return sliders[index];
}
void tree_detail_set_value(int index,float value){
    if(index<0||index>=COUNT||!isfinite(value))return;
    TreeDetailSlider *s=&sliders[index];
    s->value=value<s->min?s->min:value>s->max?s->max:value;
}
/* A read-out shaped like the real one: finer DETAIL and a longer REACH want more edges,
 * BUDGET caps them (and then the detail used is coarser than asked). */
TreeDetailStats tree_detail_stats(void){
    const long loaded=2412345;
    float detail=sliders[0].value,reach=sliders[1].value,budget=sliders[2].value*1000;
    double share=0.22*pow(4.0/detail,0.8)*pow(reach/8.0,1.5);if(share>1)share=1;
    double wanted=loaded*share,drawn=wanted<budget?wanted:budget;
    TreeDetailStats s={
        .edges_drawn=(long)drawn,.edges_loaded=loaded,
        .deepest_ply=(int)fmin(22,6+reach-log2(detail)),
        .detail_px=(float)(drawn<wanted?detail*pow(wanted/drawn,1/0.8):detail),
        .cpu_ms=(float)(0.12+drawn/1e6*0.9)};
    return s;
}

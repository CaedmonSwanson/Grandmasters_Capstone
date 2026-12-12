#ifndef LAB_TREE_DETAIL_H
#define LAB_TREE_DETAIL_H
/* The search tree's level of detail, adjustable while the show runs (the TREE
 * panel's sliders, tree_ui.c; values saved in config/tree.conf). With tree.detail = 2
 * the sliders are MAX_EDGES and FADE (TREE_GEOMETRY.txt, "MAX EDGES"), else DETAIL,
 * REACH, BUDGET and GLOW.
 *
 * The renderer (tree_geometry.inc) owns the values and what they mean; the panel
 * shows whatever sliders tree_detail_slider() describes, so either side can change
 * without the other. Slider 0 is the main "distance rule"; the list is at most
 * TREE_DETAIL_SLIDERS long and its order and names are stable once released (the
 * saved file uses the names). */
#include <stdbool.h>

#define TREE_DETAIL_SLIDERS 6

typedef struct {
    const char *name;     /* short, upper case, e.g. "DETAIL" (also the key in config/tree.conf) */
    const char *unit;     /* shown after the value: "px", "plies", "k edges", "x", "" */
    const char *help;     /* one line: what moving it to the right does */
    float min, max;       /* range */
    float value;          /* current value */
    float initial;        /* the default (what RESET goes back to) */
    bool log;             /* the slider moves in ratios (a budget, a brightness) */
    int decimals;         /* digits shown after the point */
} TreeDetailSlider;

int tree_detail_slider_count(void);
TreeDetailSlider tree_detail_slider(int index);       /* a copy, with the current value */
void tree_detail_set_value(int index, float value);    /* clamped to the range; used from the next frame */

/* What the last tree frame drew, for the panel's read-out. */
typedef struct {
    long edges_drawn;     /* edges submitted and kept this frame (MAX_EDGES: the plan's estimate) */
    long edges_loaded;    /* edges in the uploaded geometry (all iterations and context); MAX_EDGES: in the frame's layers */
    int deepest_ply;      /* the deepest ply with an edge drawn */
    float detail_px;      /* the detail threshold actually used (after the budget raised it), px */
    float cpu_ms;         /* render-thread milliseconds the level-of-detail plan took */
    /* MAX_EDGES (mode 2) only */
    long edges_in_view;   /* lines in view this frame, all plies */
    long edges_budget;    /* what MAX_EDGES allows */
    float cut_share;      /* the cut's place in the view's depth: 1 = nothing cut */
    int mode;             /* 2: MAX_EDGES, farthest cut first; 3: MAX_EDGES by coverage; 0: the level of detail */
} TreeDetailStats;
TreeDetailStats tree_detail_stats(void);
#endif

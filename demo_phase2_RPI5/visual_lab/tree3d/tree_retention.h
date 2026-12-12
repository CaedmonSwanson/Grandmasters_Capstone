#ifndef LAB_TREE_RETENTION_H
#define LAB_TREE_RETENTION_H

#include <math.h>

/* Render-only retention measured in actual traversed plies. Negative age
 * means the handoff has not happened. The outgoing group was already visible
 * before age zero; its replacement as a retained group therefore stays at 1.
 * Multiply final alpha by this value, after any shader brightness clamp. */
static inline float tree_retention_opacity(float age){
    if(!isfinite(age)||age<0)return 0;
    if(age<=1)return 1;
    if(age>=2)return 0;
    float u=age-1;
    float opacity=1-u*u*u*(10+u*(-15+6*u));
    return fminf(1,fmaxf(0,opacity));
}

typedef struct { int ply;float opacity; } TreeRetainedPly;

/* The active parent is floor(ply), as in the renderer. Return up to two
 * outgoing parent groups, excluding that active group. Forward movement
 * retains lower parents; backtracking retains higher parents. Each remains
 * opaque for one whole ply after leaving focus, then fades over the next ply.
 * direction is +1 forward or -1 backward; last_ply is the real PV endpoint.
 * No frame history is kept, so arbitrary/reverse timeline seeks are stable. */
static inline int tree_retention_trail(float ply,int direction,int last_ply,
                                      TreeRetainedPly out[2]){
    if(!out||!isfinite(ply)||last_ply<0||last_ply>64||!direction)return 0;
    if(ply<0)ply=0;
    if(ply>last_ply)ply=(float)last_ply;
    int focus=(int)floorf(ply),count=0;
    for(int offset=1;offset<=2;offset++){
        int prior=focus+(direction<0?offset:-offset);
        if(prior<0||prior>last_ply)continue;
        float age=direction<0?prior-ply:ply-(prior+1);
        float opacity=tree_retention_opacity(age);
        if(opacity>0)out[count++]=(TreeRetainedPly){prior,opacity};
    }
    return count;
}

#endif

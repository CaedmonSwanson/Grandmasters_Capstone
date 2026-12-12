#include "../tree_retention.h"
#include <assert.h>
#include <stdio.h>

static float group(float ply,int direction,int parent){
    if((int)floorf(ply)==parent)return 1;
    TreeRetainedPly trail[2];int count=tree_retention_trail(ply,direction,10,trail);
    for(int i=0;i<count;i++)if(trail[i].ply==parent)return trail[i].opacity;
    return 0;
}
int main(void){
    assert(tree_retention_opacity(-.01f)==0);
    assert(tree_retention_opacity(0)==1&&tree_retention_opacity(.5f)==1&&tree_retention_opacity(1)==1);
    assert(fabsf(tree_retention_opacity(1.5f)-.5f)<1e-6f);
    assert(tree_retention_opacity(2)==0&&tree_retention_opacity(100)==0);
    assert(tree_retention_opacity(NAN)==0&&tree_retention_opacity(INFINITY)==0);
    float previous=1;
    for(int i=0;i<=2000;i++){
        float opacity=tree_retention_opacity(i*.001f);
        assert(opacity>=0&&opacity<=1&&opacity<=previous+1e-6f);previous=opacity;
    }
    assert(fabsf(tree_retention_opacity(1.001f)-1)<1e-5f&&tree_retention_opacity(1.999f)<1e-5f);

    TreeRetainedPly forward[2],backward[2];
    assert(tree_retention_trail(3.2f,1,10,forward)==2);
    assert(tree_retention_trail(3.8f,-1,10,backward)==2);
    assert(forward[0].ply==2&&forward[0].opacity==1&&forward[1].ply==1);
    assert(backward[0].ply==4&&backward[0].opacity==1&&backward[1].ply==5);
    assert(fabsf(forward[1].opacity-backward[1].opacity)<1e-6f);
    assert(forward[1].opacity>.94f&&forward[1].opacity<.95f);
    /* The group leaving focus must not blink at a floor-ply boundary.
     * Test both travel directions, including older groups in their fade. */
    for(int edge=1;edge<10;edge++)for(int parent=0;parent<=10;parent++){
        if(parent<edge)assert(fabsf(group(edge-.0001f,1,parent)-group(edge+.0001f,1,parent))<1e-5f);
        if(parent>=edge)assert(fabsf(group(edge-.0001f,-1,parent)-group(edge+.0001f,-1,parent))<1e-5f);
    }
    assert(tree_retention_trail(0,1,10,forward)==0);
    assert(tree_retention_trail(10,-1,10,forward)==0);
    assert(tree_retention_trail(NAN,1,10,forward)==0);
    assert(tree_retention_trail(3,0,10,forward)==0);
    assert(tree_retention_trail(3,1,65,forward)==0);
    float reference[101][11];
    for(int sample=0;sample<=100;sample++)for(int parent=0;parent<=10;parent++)reference[sample][parent]=group(sample*.1f,1,parent);
    for(int sample=100;sample>=0;sample--)for(int parent=0;parent<=10;parent++)assert(group(sample*.1f,1,parent)==reference[sample][parent]);
    puts("PASS: one-ply full retention plus one-ply smooth fade, continuous outgoing groups at forward/backtrack boundaries, endpoint bounds and deterministic reverse seeks.");
    return 0;
}

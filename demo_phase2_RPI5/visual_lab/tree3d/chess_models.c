#include "chess_models.h"
#include "camera_control.h"
#include "static_geometry.h"
#include "raymath.h"
#include "rlgl.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Model pieces[6];
static float heights[6];
static Shader lighting;
static bool ready;
typedef struct { Vector3 a,b,normal[2]; unsigned faces; bool crease; } FeatureEdge;
typedef struct { Vector3 a,b,normal; int key[6]; } RawEdge;
static FeatureEdge *edges[6];
static int edge_count[6];
static LabStroke *strokes; /* room for every edge of the largest piece */
static bool instanced;
static float simple_px;
static int compare_edges(const void *a,const void *b){
    const RawEdge *x=a,*y=b;
    for(int i=0;i<6;i++)if(x->key[i]!=y->key[i])return x->key[i]<y->key[i]?-1:1;
    return 0;
}
static void edge_record(RawEdge *out,Vector3 a,Vector3 b,Vector3 normal){
    int ka[3]={(int)lroundf(a.x*100000),(int)lroundf(a.y*100000),(int)lroundf(a.z*100000)};
    int kb[3]={(int)lroundf(b.x*100000),(int)lroundf(b.y*100000),(int)lroundf(b.z*100000)};
    int order=0;for(int i=0;i<3&&!order;i++)order=ka[i]<kb[i]?-1:ka[i]>kb[i]?1:0;
    out->a=order>0?b:a;out->b=order>0?a:b;out->normal=normal;
    for(int i=0;i<3;i++){out->key[i]=order>0?kb[i]:ka[i];out->key[i+3]=order>0?ka[i]:kb[i];}
}
static bool build_edges(int piece){
    Model *model=&pieces[piece];int maximum=0;
    for(int m=0;m<model->meshCount;m++)maximum+=model->meshes[m].triangleCount*3;
    RawEdge *raw=malloc((size_t)maximum*sizeof(*raw));
    if(!raw)return false;int count=0;
    for(int m=0;m<model->meshCount;m++){
        Mesh *mesh=&model->meshes[m];
        for(int t=0;t<mesh->triangleCount;t++){
            Vector3 point[3];
            for(int k=0;k<3;k++){int i=mesh->indices?mesh->indices[t*3+k]:t*3+k;point[k]=(Vector3){mesh->vertices[3*i],mesh->vertices[3*i+1],mesh->vertices[3*i+2]};}
            Vector3 normal=Vector3Normalize(Vector3CrossProduct(Vector3Subtract(point[1],point[0]),Vector3Subtract(point[2],point[0])));
            if(Vector3LengthSqr(normal)<.1f)continue;
            for(int k=0;k<3;k++)edge_record(&raw[count++],point[k],point[(k+1)%3],normal);
        }
    }
    qsort(raw,(size_t)count,sizeof(*raw),compare_edges);
    edges[piece]=calloc((size_t)count,sizeof(*edges[piece]));if(!edges[piece]){free(raw);return false;}
    for(int i=0;i<count;){
        int end=i+1;while(end<count&&!compare_edges(&raw[i],&raw[end]))end++;
        FeatureEdge *edge=&edges[piece][edge_count[piece]++];
        edge->a=raw[i].a;edge->b=raw[i].b;edge->normal[0]=raw[i].normal;
        edge->normal[1]=raw[end-1].normal;edge->faces=(unsigned)(end-i);
        edge->crease=edge->faces!=2||Vector3DotProduct(edge->normal[0],edge->normal[1])<cosf(20*DEG2RAD);
        i=end;
    }
    free(raw);return true;
}

static int piece_index(char p){const char *s="pnbrqk",*q=strchr(s,tolower((unsigned char)p));return q&&*q?(int)(q-s):-1;}
static const char *vs=
"#version 330\n"
"in vec3 vertexPosition; in vec3 vertexNormal;\n"
"uniform mat4 mvp; uniform mat4 matNormal;\n"
"out vec3 normal;\n"
"void main(){normal=normalize(vec3(matNormal*vec4(vertexNormal,0.0)));gl_Position=mvp*vec4(vertexPosition,1.0);}\n";
static const char *fs=
"#version 330\n"
"in vec3 normal; uniform vec4 colDiffuse; out vec4 finalColor;\n"
"void main(){vec3 n=normalize(normal);"
"float key=max(0.0,dot(n,normalize(vec3(-.6,-.8,1.5))));"
"float fill=max(0.0,dot(n,normalize(vec3(.8,.3,.4))));"
"vec3 c=colDiffuse.rgb*(.32+.63*key+.22*fill);"
"finalColor=vec4(c,colDiffuse.a);}\n";

bool chess_models_init(void){
    if(ready)return true;
    const char *names[]={"pawn","knight","bishop","rook","queen","king"};
    lighting=LoadShaderFromMemory(vs,fs);
    if(!lighting.id)return false;
    for(int k=0;k<6;k++){
        char path[256];snprintf(path,sizeof(path),"visual_lab/assets/chess/tunakron/%s.glb",names[k]);
        if(!FileExists(path)){fprintf(stderr,"Missing downloaded chess model: %s\n",path);chess_models_close();return false;}
        pieces[k]=LoadModel(path);
        if(pieces[k].meshCount<1){chess_models_close();return false;}
        BoundingBox box=GetModelBoundingBox(pieces[k]);
        float diameter=box.max.x-box.min.x;
        if(diameter<1e-7f){chess_models_close();return false;}
        float cx=(box.min.x+box.max.x)*.5f,cz=(box.min.z+box.max.z)*.5f;
        heights[k]=(box.max.y-box.min.y)/diameter;
        for(int j=0;j<pieces[k].meshCount;j++){
            Mesh *mesh=&pieces[k].meshes[j];
            for(int i=0;i<mesh->vertexCount;i++){
                float *v=&mesh->vertices[i*3],x=v[0],y=v[1],z=v[2];
                v[0]=(x-cx)/diameter;v[1]=-(z-cz)/diameter;v[2]=(y-box.min.y)/diameter;
                if(mesh->normals){float *n=&mesh->normals[i*3];Vector3 nn=Vector3Normalize((Vector3){n[0],-n[2],n[1]});n[0]=nn.x;n[1]=nn.y;n[2]=nn.z;}
            }
            UpdateMeshBuffer(*mesh,0,mesh->vertices,mesh->vertexCount*3*sizeof(float),0);
            if(mesh->normals)UpdateMeshBuffer(*mesh,2,mesh->normals,mesh->vertexCount*3*sizeof(float),0);
        }
        for(int m=0;m<pieces[k].materialCount;m++){
            pieces[k].materials[m].shader=lighting;
            pieces[k].materials[m].maps[MATERIAL_MAP_DIFFUSE].color=WHITE;
        }
        if(!build_edges(k)){chess_models_close();return false;}
        fprintf(stdout,"Chess mesh: %s, height/base %.3f, %d welded edges\n",names[k],heights[k],edge_count[k]);
    }
    int most=0;for(int k=0;k<6;k++)if(edge_count[k]>most)most=edge_count[k];
    strokes=malloc((size_t)most*sizeof(*strokes)); /* without it the strokes stay immediate */
    ready=true;return true;
}
static Vector3 piece_point(Vector3 p,Vector3 base,float diameter,bool white){
    if(!white){p.x=-p.x;p.y=-p.y;}return Vector3Add(base,Vector3Scale(p,diameter));
}
static bool ribbons;
void chess_models_strokes(bool enable,float simple,bool ribbon){instanced=enable;simple_px=simple;ribbons=ribbon;}
static int debug_skip;
void chess_models_debug_skip(int mask){debug_skip=mask;}
void chess_models_draw(char p,Vector3 base,float diameter,float opacity,bool wire){
    int k=piece_index(p);if(k<0||!ready||opacity<=0)return;
    opacity=fminf(1,fmaxf(0,opacity));bool white=isupper((unsigned char)p)!=0;
    Color fill=white?(Color){203,226,207,255}:(Color){15,52,30,255};
    fill.a=(unsigned char)(255*.25f*opacity);
    Vector3 scale={diameter,diameter,diameter};
    // A ghost surface must not write depth: otherwise its invisible parts
    // would still hide the copper and the other pieces behind it.
    rlDrawRenderBatchActive();rlDisableDepthMask();
    if(!wire&&!(debug_skip&1024))DrawModelEx(pieces[k],base,(Vector3){0,0,1},white?0:180,scale,fill);
    if(debug_skip&512){rlEnableDepthMask();return;}
    Matrix inverse=MatrixInvert(rlGetMatrixModelview());
    Vector3 eye={inverse.m12,inverse.m13,inverse.m14};
    eye=Vector3Scale(Vector3Subtract(eye,base),1/diameter);if(!white){eye.x=-eye.x;eye.y=-eye.y;}
    Color bright=white?(Color){223,249,228,255}:(Color){68,161,103,255};
    Color glow=white?(Color){129,194,145,255}:(Color){19,94,53,255};
    /* Under a few pixels across, a square prism and a capped hexagonal one cover the same pixels. */
    /* Detail state per board square the piece stands on (lab_view_small). */
    static LabDetail small[65];int square=(int)lroundf(base.x/55.0f+3.5f)+8*(int)lroundf(base.y/55.0f+3.5f);if(square<0||square>63)square=64;
    bool simple=lab_view_small(&small[square],2*diameter*.022f*lab_view_pixels_per_mm(base),simple_px);
    int sides=simple?(ribbons?2:4):6; /* stroke.ribbon: under simple_px a band facing the eye instead of a prism */
    bool list=instanced&&strokes&&lab_strokes_ready(sides,simple);int listed=0;
    for(int i=0;i<edge_count[k];i++){
        FeatureEdge *edge=&edges[k][i];Vector3 center=Vector3Scale(Vector3Add(edge->a,edge->b),.5f);
        /* Only the signs of the two products below are used: the view vector need not be unit length. */
        Vector3 view=Vector3Subtract(eye,center);
        float a=Vector3DotProduct(edge->normal[0],view),b=Vector3DotProduct(edge->normal[1],view);
        bool silhouette=edge->faces==2&&a*b<0;
        if(!edge->crease&&!silhouette)continue;
        float strength=silhouette?.95f:fmaxf(a,b)>0?.76f:.22f;
        Vector3 start=piece_point(edge->a,base,diameter,white),end=piece_point(edge->b,base,diameter,white);
        // Geometric strokes keep their width on core-profile macOS OpenGL,
        // where requested wide GL lines can silently clamp to one pixel.
        if(list){if(lab_stroke(&strokes[listed],start,end,strength))listed++;continue;}
        DrawCylinderEx(start,end,diameter*.022f,diameter*.022f,6,Fade(glow,opacity*strength*.12f));
        DrawCylinderEx(start,end,diameter*.012f,diameter*.012f,6,Fade(bright,opacity*strength));
    }
    if(list)lab_strokes_draw(strokes,listed,&(LabStrokeStyle){sides,diameter*.022f,diameter*.012f,.12f,glow,bright,simple},opacity);
    rlDrawRenderBatchActive();rlEnableDepthMask();
}
float chess_models_height(char p,float diameter){int k=piece_index(p);return k<0?0:heights[k]*diameter;}
void chess_models_close(void){
    for(int i=0;i<6;i++){free(edges[i]);edges[i]=NULL;edge_count[i]=0;}
    free(strokes);strokes=NULL;lab_static_close();
    for(int i=0;i<6;i++)if(pieces[i].meshCount){
        /* UnloadModel releases mesh/material storage, not shared shader IDs. */
        UnloadModel(pieces[i]);memset(&pieces[i],0,sizeof(pieces[i]));
    }
    if(lighting.id)UnloadShader(lighting);memset(&lighting,0,sizeof(lighting));ready=false;
}

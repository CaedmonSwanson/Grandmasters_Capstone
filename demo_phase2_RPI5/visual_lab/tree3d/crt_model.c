#include "crt_model.h"
#include "camera_control.h"
#include "static_geometry.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { Vector3 a,b,n[2]; unsigned faces; bool crease; } Edge;
typedef struct { Vector3 a,b,n; int key[6]; } RawEdge;
static Model cabinet;
static Shader ghost;
static Edge *edges;
static int edge_count;
static bool ready;
static BoundingBox bounds; /* remapped cabinet, before pose */
static LabStroke *strokes; /* room for every edge */

/* Measured from downloaded source GLB. Compress only its vertical dimension
 * to make the original planar glass exactly 4:3, then remap Y-up to Z-up.
 * This is a visualization proxy, not a dimensional KDS1911 CAD model. */
static const float UNIT=400.0f/.649999976f;
static const float VERTICAL=.8464634f;
static const float MID_X=.0167087018f,MIN_Y=-.2826924026f,MID_Z=.0055249482f;
static const float GLASS_X0=-.2202163935f,GLASS_X1=.2536337972f;
static const float GLASS_Y0=.0027773932f,GLASS_Y1=.4226273894f;
static const float GLASS_Z=-.339399010f;

static Vector3 remap(Vector3 v){
    return (Vector3){(v.x-MID_X)*UNIT,(v.z-MID_Z)*UNIT,(v.y-MIN_Y)*UNIT*VERTICAL};
}
static Vector3 posed(Vector3 v,Vector3 center,float scale,float yaw){
    float c=cosf(yaw),s=sinf(yaw);
    return Vector3Add(center,(Vector3){scale*(v.x*c-v.y*s),scale*(v.x*s+v.y*c),scale*v.z});
}
static int compare_edges(const void *a,const void *b){
    const RawEdge *x=a,*y=b;
    for(int i=0;i<6;i++)if(x->key[i]!=y->key[i])return x->key[i]<y->key[i]?-1:1;
    return 0;
}
static void record(RawEdge *r,Vector3 a,Vector3 b,Vector3 n){
    int ka[3]={(int)lroundf(a.x*1000),(int)lroundf(a.y*1000),(int)lroundf(a.z*1000)};
    int kb[3]={(int)lroundf(b.x*1000),(int)lroundf(b.y*1000),(int)lroundf(b.z*1000)};
    int order=0;for(int i=0;i<3&&!order;i++)order=ka[i]<kb[i]?-1:ka[i]>kb[i]?1:0;
    r->a=order>0?b:a;r->b=order>0?a:b;r->n=n;
    for(int i=0;i<3;i++){r->key[i]=order>0?kb[i]:ka[i];r->key[i+3]=order>0?ka[i]:kb[i];}
}
static bool build_edges(void){
    int maximum=0;for(int m=0;m<cabinet.meshCount;m++)maximum+=cabinet.meshes[m].triangleCount*3;
    RawEdge *raw=malloc((size_t)maximum*sizeof(*raw));if(!raw)return false;int count=0;
    for(int m=0;m<cabinet.meshCount;m++){
        Mesh *mesh=&cabinet.meshes[m];
        for(int t=0;t<mesh->triangleCount;t++){
            Vector3 p[3];
            for(int k=0;k<3;k++){int i=mesh->indices?mesh->indices[t*3+k]:t*3+k;p[k]=(Vector3){mesh->vertices[3*i],mesh->vertices[3*i+1],mesh->vertices[3*i+2]};}
            Vector3 n=Vector3Normalize(Vector3CrossProduct(Vector3Subtract(p[1],p[0]),Vector3Subtract(p[2],p[0])));
            if(Vector3LengthSqr(n)<.1f)continue;
            for(int k=0;k<3;k++)record(&raw[count++],p[k],p[(k+1)%3],n);
        }
    }
    qsort(raw,(size_t)count,sizeof(*raw),compare_edges);
    edges=calloc((size_t)count,sizeof(*edges));if(!edges){free(raw);return false;}
    for(int i=0;i<count;){
        int end=i+1;while(end<count&&!compare_edges(&raw[i],&raw[end]))end++;
        Edge *e=&edges[edge_count++];e->a=raw[i].a;e->b=raw[i].b;
        e->n[0]=raw[i].n;e->n[1]=raw[end-1].n;e->faces=(unsigned)(end-i);
        e->crease=e->faces!=2||Vector3DotProduct(e->n[0],e->n[1])<cosf(22*DEG2RAD);
        i=end;
    }
    free(raw);return true;
}
static const char *vs="#version 330\n"
"in vec3 vertexPosition; in vec3 vertexNormal; uniform mat4 mvp; uniform mat4 matNormal; out vec3 n;"
"void main(){n=normalize(vec3(matNormal*vec4(vertexNormal,0)));gl_Position=mvp*vec4(vertexPosition,1);}";
static const char *fs="#version 330\n"
"in vec3 n; uniform vec4 colDiffuse; out vec4 finalColor;"
"void main(){float l=.30+.70*max(0.,dot(normalize(n),normalize(vec3(-.7,-.6,1.3))));finalColor=vec4(colDiffuse.rgb*l,colDiffuse.a);}";

bool crt_model_init(void){
    if(ready)return true;
    const char *path="visual_lab/assets/hardware/crt/jarlan_crt.glb";
    if(!FileExists(path)){fprintf(stderr,"Missing downloaded CRT model: %s\n",path);return false;}
    cabinet=LoadModel(path);if(cabinet.meshCount<1)return false;
    ghost=LoadShaderFromMemory(vs,fs);if(!ghost.id){crt_model_close();return false;}
    for(int m=0;m<cabinet.meshCount;m++){
        Mesh *mesh=&cabinet.meshes[m];
        for(int i=0;i<mesh->vertexCount;i++){
            float *v=&mesh->vertices[3*i];Vector3 p=remap((Vector3){v[0],v[1],v[2]});v[0]=p.x;v[1]=p.y;v[2]=p.z;
            if(mesh->normals){float *n=&mesh->normals[3*i];Vector3 a=Vector3Normalize((Vector3){n[0],n[2],n[1]/VERTICAL});n[0]=a.x;n[1]=a.y;n[2]=a.z;}
        }
        /* The Y/Z swap changes handedness, so reverse the winding. */
        if(mesh->indices)for(int t=0;t<mesh->triangleCount;t++){unsigned short a=mesh->indices[3*t+1];mesh->indices[3*t+1]=mesh->indices[3*t+2];mesh->indices[3*t+2]=a;}
        UpdateMeshBuffer(*mesh,0,mesh->vertices,mesh->vertexCount*3*sizeof(float),0);
        if(mesh->normals)UpdateMeshBuffer(*mesh,2,mesh->normals,mesh->vertexCount*3*sizeof(float),0);
        if(mesh->indices)UpdateMeshBuffer(*mesh,6,mesh->indices,mesh->triangleCount*3*sizeof(unsigned short),0);
    }
    for(int m=0;m<cabinet.materialCount;m++){cabinet.materials[m].shader=ghost;cabinet.materials[m].maps[MATERIAL_MAP_DIFFUSE].color=WHITE;}
    bounds=GetModelBoundingBox(cabinet);
    if(!build_edges()){crt_model_close();return false;}
    strokes=malloc((size_t)edge_count*sizeof(*strokes)); /* without it the strokes stay immediate */
    ready=true;fprintf(stdout,"CRT proxy: downloaded Jarlan Perez GLB; %d meshes, %d welded edges\n",cabinet.meshCount,edge_count);
    return true;
}
CrtScreen crt_model_screen(Vector3 center,float scale,float yaw){
    CrtScreen s={0};
    Vector3 c=remap((Vector3){(GLASS_X0+GLASS_X1)*.5f,(GLASS_Y0+GLASS_Y1)*.5f,GLASS_Z});
    c.y-=.35f;s.center=posed(c,center,scale,yaw);
    s.right=(Vector3){cosf(yaw),sinf(yaw),0};s.up=(Vector3){0,0,1};s.normal=(Vector3){sinf(yaw),-cosf(yaw),0};
    s.width=(GLASS_X1-GLASS_X0)*UNIT*scale;s.height=s.width*.75f;
    Vector3 r=Vector3Scale(s.right,s.width*.5f),u=Vector3Scale(s.up,s.height*.5f);
    s.corners[0]=Vector3Add(Vector3Subtract(s.center,r),u);s.corners[1]=Vector3Add(Vector3Add(s.center,r),u);
    s.corners[2]=Vector3Subtract(Vector3Add(s.center,r),u);s.corners[3]=Vector3Subtract(Vector3Subtract(s.center,r),u);
    return s;
}
float crt_model_screen_distance(CrtScreen s,float fovy){return .5f*s.height/tanf(.5f*fovy*DEG2RAD);}

static void draw_screen(CrtScreen s,Texture2D texture,float opacity){
    /* Render textures are inverted vertically. Top of screen samples v=1.
     * The four UV corners deliberately preserve the full original canvas. */
    rlDrawRenderBatchActive();rlDisableBackfaceCulling();
    rlSetTexture(texture.id);rlBegin(RL_QUADS);rlColor4ub(255,255,255,(unsigned char)(255*opacity));
    rlNormal3f(s.normal.x,s.normal.y,s.normal.z);
    const Vector2 uv[4]={{0,1},{1,1},{1,0},{0,0}};
    for(int i=0;i<4;i++){rlTexCoord2f(uv[i].x,uv[i].y);rlVertex3f(s.corners[i].x,s.corners[i].y,s.corners[i].z);}
    rlEnd();rlSetTexture(0);rlDrawRenderBatchActive();rlEnableBackfaceCulling();
}
void crt_model_draw(Vector3 center,float scale,float yaw,Texture2D frozen_tree,float opacity,double time){
    if(!ready||opacity<=0)return;opacity=fminf(1,opacity);
    /* Posed bounds with room for the glass, the strokes and the indicator. */
    Vector3 low={1e30f,1e30f,1e30f},high={-1e30f,-1e30f,-1e30f};
    for(int i=0;i<8;i++){
        Vector3 corner=posed((Vector3){i&1?bounds.max.x:bounds.min.x,i&2?bounds.max.y:bounds.min.y,i&4?bounds.max.z:bounds.min.z},center,scale,yaw);
        low=Vector3Min(low,corner);high=Vector3Max(high,corner);
    }
    float room=4*scale;
    if(!lab_view_box((Vector3){low.x-room,low.y-room,low.z-room},(Vector3){high.x+room,high.y+room,high.z+room}))return;
    CrtScreen screen=crt_model_screen(center,scale,yaw);
    /* Screen first writes depth. Ghost casing cannot paint through its glass. */
    if(frozen_tree.id)draw_screen(screen,frozen_tree,opacity);
    rlDrawRenderBatchActive();rlDisableDepthMask();
    DrawModelEx(cabinet,center,(Vector3){0,0,1},yaw*RAD2DEG,(Vector3){scale,scale,scale},Fade((Color){128,207,155,255},.25f*opacity));
    Matrix inverse=MatrixInvert(rlGetMatrixModelview());Vector3 eye={inverse.m12,inverse.m13,inverse.m14};
    eye=Vector3Scale(Vector3Subtract(eye,center),1/scale);eye=Vector3RotateByAxisAngle(eye,(Vector3){0,0,1},-yaw);
    /* Instanced: the same two prisms per edge, expanded on the GPU (see static_geometry.h). */
    /* stroke.ribbon with stroke.simple_px: while even the nearest stroke is under simple_px pixels across, bands facing the eye. */
    float nearest=0;for(int i=0;i<8;i++)nearest=fmaxf(nearest,lab_view_pixels_per_mm(posed((Vector3){i&1?bounds.max.x:bounds.min.x,i&2?bounds.max.y:bounds.min.y,i&4?bounds.max.z:bounds.min.z},center,scale,yaw)));
    int sides=lab_quality("stroke.ribbon",0)>=.5f&&2*.85f*scale*nearest<lab_quality("stroke.simple_px",0)?2:4;
    bool list=lab_quality("stroke.instanced",0)>=.5f&&strokes&&lab_strokes_ready(sides,false);int listed=0;
    for(int i=0;i<edge_count;i++){
        Edge *e=&edges[i];Vector3 midpoint=Vector3Scale(Vector3Add(e->a,e->b),.5f),view=Vector3Subtract(eye,midpoint); /* signs only */
        float a=Vector3DotProduct(e->n[0],view),b=Vector3DotProduct(e->n[1],view);bool silhouette=e->faces==2&&a*b<0;
        if(!e->crease&&!silhouette)continue;
        float strength=silhouette?.96f:fmaxf(a,b)>0?.72f:.16f;
        Vector3 p=posed(e->a,center,scale,yaw),q=posed(e->b,center,scale,yaw);
        if(list){if(lab_stroke(&strokes[listed],p,q,strength))listed++;continue;}
        DrawCylinderEx(p,q,.85f*scale,.85f*scale,4,Fade((Color){56,151,88,255},.15f*strength*opacity));
        DrawCylinderEx(p,q,.31f*scale,.31f*scale,4,Fade((Color){168,237,184,255},strength*opacity));
    }
    if(list)lab_strokes_draw(strokes,listed,&(LabStrokeStyle){sides,.85f*scale,.31f*scale,.15f,(Color){56,151,88,255},(Color){168,237,184,255},false},opacity);
    /* Physical power indicator is retained on the downloaded lower bezel. */
    Vector3 led=posed(remap((Vector3){-.2386f,-.0923f,-.391f}),center,scale,yaw);
    DrawSphere(led,1.65f*scale,Fade((Color){80,255,126,255},opacity*(.82f+.18f*sinf((float)time*2))));
    rlDrawRenderBatchActive();rlEnableDepthMask();
}
void crt_model_close(void){
    free(edges);edges=NULL;edge_count=0;free(strokes);strokes=NULL;
    if(cabinet.meshCount)UnloadModel(cabinet);memset(&cabinet,0,sizeof(cabinet));
    if(ghost.id)UnloadShader(ghost);memset(&ghost,0,sizeof(ghost));ready=false;
}

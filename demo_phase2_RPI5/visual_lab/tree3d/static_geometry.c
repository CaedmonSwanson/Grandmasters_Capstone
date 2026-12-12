/* Baked geometry and instanced strokes. See static_geometry.h. */
#include "static_geometry.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES /* Mesa's gl.h declares glBindBuffer and glBufferData (used below) only with it */
#include <GL/gl.h>
#endif

/* ---- recording ------------------------------------------------------------
 * A private raylib batch is made the active one, so the ordinary drawing calls
 * fill its arrays. Collecting copies those arrays out and then lets the batch
 * "draw" with colour and depth writes off, which is the only way rlgl offers
 * to empty it. The batch has two buffers and moves to the other one each time
 * it is emptied: if it has moved when we did not empty it, it overflowed and
 * drew by itself, vertices were lost, and the set is dropped (the caller then
 * keeps using its immediate-mode path). Two overflows bring it back to the same
 * buffer, so the other buffer also carries a sentinel in its first vertex: any
 * overflow writes over it. */
#define RECORD_ELEMENTS 16384 /* quads; 65,536 vertices */
static void discs_close(void);
#define RECORD_SENTINEL -3.25e37f
typedef struct { float *xyz; unsigned char *rgba; int count,capacity; } Soup;
static rlRenderBatch record;
static Soup soup[2]; /* triangles, lines */
static bool record_loaded,recording,record_failed;
static int record_buffer;
static GLboolean saved_depth_test,saved_depth_mask;
static void record_arm(void){
    record_buffer=record.currentBuffer;
    record.vertexBuffer[(record_buffer+1)%record.bufferCount].vertices[0]=RECORD_SENTINEL;
}
static bool record_overflowed(void){
    return record.currentBuffer!=record_buffer||record.vertexBuffer[(record_buffer+1)%record.bufferCount].vertices[0]!=RECORD_SENTINEL;
}

/* ---- flat shaders ----------------------------------------------------------
 * [0]: colour = vertex colour x colDiffuse (recorded sets); [1]: colour =
 * colDiffuse, no varyings at all (copper meshes, which carry no colours). */
static Shader flat[2];
static bool flat_tried[2];
Shader lab_flat_shader(bool vertex_colors){
    int k=vertex_colors?0:1;
    if(!flat_tried[k]){
        flat_tried[k]=true;
        flat[k]=vertex_colors?LoadShaderFromMemory(
            "#version 330\n"
            "in vec3 vertexPosition; in vec4 vertexColor; uniform mat4 mvp; out vec4 fragColor;\n"
            "void main(){fragColor=vertexColor;gl_Position=mvp*vec4(vertexPosition,1.0);}\n",
            "#version 330\n"
            "in vec4 fragColor; uniform vec4 colDiffuse; out vec4 finalColor;\n"
            "void main(){finalColor=fragColor*colDiffuse;}\n"):LoadShaderFromMemory(
            "#version 330\n"
            "in vec3 vertexPosition; uniform mat4 mvp;\n"
            "void main(){gl_Position=mvp*vec4(vertexPosition,1.0);}\n",
            "#version 330\n"
            "uniform vec4 colDiffuse; out vec4 finalColor;\n"
            "void main(){finalColor=colDiffuse;}\n");
        if(!flat[k].id||flat[k].id==rlGetShaderIdDefault()){fprintf(stderr,"Static geometry: flat shader unavailable; the default shader is used\n");flat[k]=(Shader){0};}
    }
    if(flat[k].id)return flat[k];
    Shader standard={rlGetShaderIdDefault(),rlGetShaderLocsDefault()};return standard;
}

static void soup_add(Soup *s,const float *xyz,const unsigned char *rgba,int count){
    if(s->count+count>s->capacity){
        int capacity=s->capacity?s->capacity:4096;while(capacity<s->count+count)capacity*=2;
        float *p=realloc(s->xyz,(size_t)capacity*3*sizeof(float));if(!p){record_failed=true;return;}s->xyz=p;
        unsigned char *c=realloc(s->rgba,(size_t)capacity*4);if(!c){record_failed=true;return;}s->rgba=c;
        s->capacity=capacity;
    }
    memcpy(s->xyz+3*(size_t)s->count,xyz,(size_t)count*3*sizeof(float));
    memcpy(s->rgba+4*(size_t)s->count,rgba,(size_t)count*4);
    s->count+=count;
}
void lab_static_begin(void){
    if(!record_loaded){record=rlLoadRenderBatch(2,RECORD_ELEMENTS);record_loaded=true;}
    rlSetRenderBatchActive(&record); /* first draws whatever the scene had pending, as usual */
    record_arm();soup[0].count=soup[1].count=0;recording=true;record_failed=false;
    /* Recording may run in the middle of a frame: the caller gets its depth state back afterwards. */
    saved_depth_test=glIsEnabled(GL_DEPTH_TEST);glGetBooleanv(GL_DEPTH_WRITEMASK,&saved_depth_mask);
    rlColorMask(false,false,false,false);rlDisableDepthTest();
}
void lab_static_collect(void){
    if(!recording)return;
    if(record_overflowed())record_failed=true;
    const rlVertexBuffer *source=&record.vertexBuffer[record.currentBuffer];
    for(int i=0,offset=0;i<record.drawCounter;i++){
        const rlDrawCall *draw=&record.draws[i];
        if(draw->mode==RL_TRIANGLES||draw->mode==RL_LINES)soup_add(&soup[draw->mode==RL_LINES],source->vertices+3*offset,source->colors+4*offset,draw->vertexCount);
        else if(draw->vertexCount)record_failed=true;
        offset+=draw->vertexCount+draw->vertexAlignment;
    }
    rlDrawRenderBatch(&record);record_arm();
}
LabStatic lab_static_end(void){
    LabStatic g={0};if(!recording)return g;
    lab_static_collect();rlSetRenderBatchActive(NULL);recording=false;
    rlColorMask(true,true,true,true);
    if(saved_depth_test)rlEnableDepthTest();else rlDisableDepthTest();
    if(saved_depth_mask)rlEnableDepthMask();else rlDisableDepthMask();
    int total=soup[0].count+soup[1].count;
    if(record_failed){fprintf(stderr,"Static geometry: a recording overflowed its batch; that object stays in immediate mode\n");return g;}
    if(!total)return g;
    float *xyz=malloc((size_t)total*3*sizeof(float));unsigned char *rgba=malloc((size_t)total*4);
    if(!xyz||!rgba){free(xyz);free(rgba);return g;}
    memcpy(xyz,soup[0].xyz,(size_t)soup[0].count*3*sizeof(float));memcpy(xyz+3*(size_t)soup[0].count,soup[1].xyz,(size_t)soup[1].count*3*sizeof(float));
    memcpy(rgba,soup[0].rgba,(size_t)soup[0].count*4);memcpy(rgba+4*(size_t)soup[0].count,soup[1].rgba,(size_t)soup[1].count*4);
    g.vao=rlLoadVertexArray();rlEnableVertexArray(g.vao);
    g.buffer[0]=rlLoadVertexBuffer(xyz,total*3*(int)sizeof(float),false);
    rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION,3,RL_FLOAT,false,0,0);rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION);
    g.buffer[1]=rlLoadVertexBuffer(rgba,total*4,false);
    rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR,4,RL_UNSIGNED_BYTE,true,0,0);rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR);
    rlDisableVertexArray();rlDisableVertexBuffer();
    free(xyz);free(rgba);
    g.triangles=soup[0].count;g.lines=soup[1].count;
    return g;
}
static struct { bool on; int *locs; Matrix view,projection; } flat_mesh;
bool lab_flat_mesh_begin(void){
    Shader shader=lab_flat_shader(false);flat_mesh.on=shader.id!=rlGetShaderIdDefault();
    if(!flat_mesh.on)return false;
    rlDrawRenderBatchActive();rlEnableShader(shader.id);flat_mesh.locs=shader.locs;
    flat_mesh.view=rlGetMatrixModelview();flat_mesh.projection=rlGetMatrixProjection();
    return true;
}
void lab_flat_mesh(const Mesh *mesh,Matrix transform,Color color){
    if(!flat_mesh.on||!mesh->vaoId)return;
    /* DrawMesh: model = transform x rlGetMatrixTransform(); mvp = (model x view) x projection. */
    Matrix model=MatrixMultiply(transform,rlGetMatrixTransform());
    rlSetUniformMatrix(flat_mesh.locs[RL_SHADER_LOC_MATRIX_MVP],MatrixMultiply(MatrixMultiply(model,flat_mesh.view),flat_mesh.projection));
    float value[4]={(float)color.r/255.0f,(float)color.g/255.0f,(float)color.b/255.0f,(float)color.a/255.0f};
    rlSetUniform(flat_mesh.locs[RL_SHADER_LOC_COLOR_DIFFUSE],value,RL_SHADER_UNIFORM_VEC4,1);
    rlEnableVertexArray(mesh->vaoId);
    if(mesh->indices)rlDrawVertexArrayElements(0,mesh->triangleCount*3,0);else rlDrawVertexArray(0,mesh->vertexCount);
}
void lab_flat_mesh_end(void){if(!flat_mesh.on)return;rlDisableVertexArray();rlDisableShader();flat_mesh.on=false;}
static bool static_flat; /* lab_static_flat(): the flat shader instead of the default one */
void lab_static_flat(bool on){static_flat=on;}
void lab_static_draw(const LabStatic *g,Matrix transform,Color tint,float alpha,int parts){
    if(!g||!g->vao||alpha<=0)return;
    /* Same shader, texture and matrices as raylib's batch and DrawMesh, so the pixels match theirs. */
    rlDrawRenderBatchActive();
    Shader shader=static_flat?lab_flat_shader(true):(Shader){rlGetShaderIdDefault(),rlGetShaderLocsDefault()};
    bool textured=shader.id==rlGetShaderIdDefault();int *locs=shader.locs;
    rlEnableShader(shader.id);
    Matrix mvp=MatrixMultiply(MatrixMultiply(MatrixMultiply(transform,rlGetMatrixTransform()),rlGetMatrixModelview()),rlGetMatrixProjection());
    rlSetUniformMatrix(locs[RL_SHADER_LOC_MATRIX_MVP],mvp);
    float color[4]={tint.r/255.f,tint.g/255.f,tint.b/255.f,tint.a/255.f*fminf(alpha,1)};
    rlSetUniform(locs[RL_SHADER_LOC_COLOR_DIFFUSE],color,RL_SHADER_UNIFORM_VEC4,1);
    if(textured){int unit=0;rlActiveTextureSlot(0);rlEnableTexture(rlGetTextureIdDefault());rlSetUniform(locs[RL_SHADER_LOC_MAP_DIFFUSE],&unit,RL_SHADER_UNIFORM_INT,1);}
    rlEnableVertexArray(g->vao);
    if((parts&LAB_STATIC_TRIANGLES)&&g->triangles)rlDrawVertexArray(0,g->triangles);
    if((parts&LAB_STATIC_LINES)&&g->lines)glDrawArrays(GL_LINES,g->triangles,g->lines);
    rlDisableVertexArray();if(textured)rlDisableTexture();rlDisableShader();
}
void lab_static_unload(LabStatic *g){
    if(!g||!g->vao)return;
    rlUnloadVertexArray(g->vao);rlUnloadVertexBuffer(g->buffer[0]);rlUnloadVertexBuffer(g->buffer[1]);
    memset(g,0,sizeof(*g));
}

/* ---- strokes --------------------------------------------------------------
 * The shape is DrawCylinderEx's vertex list for a wide and a thin prism, with
 * each vertex stored as (sin, cos, which end, which prism) of its corner. The
 * vertex shader places it on the stroke: end + radius*(sin*u + cos*v), the
 * same sum raylib computes on the CPU. */
#define STROKE_SHAPES 4
typedef struct { unsigned vao,buffer,instances; int sides,vertices,capacity; bool open; } StrokeShape; /* instances: one buffer, orphaned at each upload */
static StrokeShape shapes[STROKE_SHAPES];
static Shader stroke_shader;
static bool stroke_tried;
static int stroke_radius,stroke_wide,stroke_thin,stroke_opacity,stroke_wide_alpha,stroke_ribbon,stroke_eye,stroke_a,stroke_b,stroke_u,stroke_v,stroke_strength;
static const char *stroke_vs=
"#version 330\n"
"in vec4 vertexPosition;\n"
"in vec3 strokeA; in vec3 strokeB; in vec3 strokeU; in vec3 strokeV; in float strokeStrength;\n"
"uniform mat4 mvp; uniform vec2 radius; uniform vec3 wide; uniform vec3 thin; uniform float opacity; uniform float wideAlpha;\n"
"uniform float ribbon; uniform vec3 eye;\n" /* ribbon > 0: a band facing the eye, ribbon x radius either side */
"out vec4 fragColor;\n"
"void main(){\n"
"    bool bright=vertexPosition.w>0.5;\n"
"    float r=bright?radius.y:radius.x;\n"
"    vec3 end=vertexPosition.z>0.5?strokeB:strokeA,p;\n"
"    if(ribbon>0.0){vec3 side=cross(strokeB-strokeA,eye-end);float l=length(side);side=l>1e-9?side/l:strokeU;p=end+(vertexPosition.x*r*ribbon)*side;}\n"
"    else p=end+(vertexPosition.x*r)*strokeU+(vertexPosition.y*r)*strokeV;\n"
"    float a=clamp(bright?opacity*strokeStrength:opacity*strokeStrength*wideAlpha,0.0,1.0);\n"
"    fragColor=vec4(bright?thin:wide,floor(255.0*a)/255.0);\n" /* the 8-bit alpha the immediate path stored */
"    gl_Position=mvp*vec4(p,1.0);\n"
"}\n";
static const char *stroke_fs=
"#version 330\n"
"in vec4 fragColor; out vec4 finalColor;\n"
"void main(){finalColor=fragColor;}\n";

bool lab_stroke(LabStroke *out,Vector3 a,Vector3 b,float strength){
    Vector3 direction={b.x-a.x,b.y-a.y,b.z-a.z};
    if(direction.x==0&&direction.y==0&&direction.z==0)return false;
    out->a=a;out->b=b;
    out->u=Vector3Normalize(Vector3Perpendicular(direction));
    out->v=Vector3Normalize(Vector3CrossProduct(out->u,direction));
    out->strength=strength;return true;
}
/* sides 2: a ribbon, a band facing the eye, two triangles per prism. */
static StrokeShape *stroke_shape(int sides,bool open){
    if(sides<2)sides=2;if(sides==2)open=true;
    if(!stroke_tried){
        stroke_tried=true;stroke_shader=LoadShaderFromMemory(stroke_vs,stroke_fs);
        if(stroke_shader.id){
            stroke_radius=GetShaderLocation(stroke_shader,"radius");stroke_wide=GetShaderLocation(stroke_shader,"wide");stroke_thin=GetShaderLocation(stroke_shader,"thin");
            stroke_opacity=GetShaderLocation(stroke_shader,"opacity");stroke_wide_alpha=GetShaderLocation(stroke_shader,"wideAlpha");
            stroke_ribbon=GetShaderLocation(stroke_shader,"ribbon");stroke_eye=GetShaderLocation(stroke_shader,"eye");
            stroke_a=GetShaderLocationAttrib(stroke_shader,"strokeA");stroke_b=GetShaderLocationAttrib(stroke_shader,"strokeB");
            stroke_u=GetShaderLocationAttrib(stroke_shader,"strokeU");stroke_v=GetShaderLocationAttrib(stroke_shader,"strokeV");
            stroke_strength=GetShaderLocationAttrib(stroke_shader,"strokeStrength");
            if(stroke_a<0||stroke_b<0||stroke_u<0||stroke_v<0||stroke_strength<0){UnloadShader(stroke_shader);memset(&stroke_shader,0,sizeof(stroke_shader));}
        }
        if(!stroke_shader.id)fprintf(stderr,"Static geometry: stroke shader unavailable; strokes stay in immediate mode\n");
    }
    if(!stroke_shader.id)return NULL;
    StrokeShape *shape=NULL;
    for(int i=0;i<STROKE_SHAPES;i++){if(shapes[i].sides==sides&&shapes[i].open==open)return &shapes[i];if(!shape&&!shapes[i].sides)shape=&shapes[i];}
    if(!shape)return NULL;
    float *data=malloc((size_t)(sides<3?3:sides)*24*4*sizeof(float)),*p=data;if(!data)return NULL;
    float base=(2.0f*PI)/sides;
    if(sides==2){
        const float corner[6][2]={{-1,0},{1,0},{1,1},{-1,0},{1,1},{-1,1}}; /* (side, which end) */
        for(int prism=0;prism<2;prism++)for(int k=0;k<6;k++){*p++=corner[k][0];*p++=0;*p++=corner[k][1];*p++=(float)prism;}
    }
    else for(int prism=0;prism<2;prism++)for(int i=0;i<sides;i++){
        float s1=sinf(base*(i+0)),c1=cosf(base*(i+0)),s2=sinf(base*(i+1)),c2=cosf(base*(i+1));
        /* start cap, two wall triangles, end cap: DrawCylinderEx's order */
        const float corner[12][3]={{0,0,0},{s2,c2,0},{s1,c1,0},{s1,c1,0},{s2,c2,0},{s1,c1,1},{s2,c2,0},{s2,c2,1},{s1,c1,1},{0,0,1},{s1,c1,1},{s2,c2,1}};
        for(int k=open?3:0;k<(open?9:12);k++){*p++=corner[k][0];*p++=corner[k][1];*p++=corner[k][2];*p++=(float)prism;}
    }
    shape->sides=sides;shape->open=open;shape->vertices=sides==2?12:sides*(open?12:24);
    shape->vao=rlLoadVertexArray();rlEnableVertexArray(shape->vao);
    shape->buffer=rlLoadVertexBuffer(data,shape->vertices*4*(int)sizeof(float),false);
    rlSetVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION,4,RL_FLOAT,false,0,0);rlEnableVertexAttribute(RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION);
    rlDisableVertexArray();rlDisableVertexBuffer();free(data);
    return shape;
}
bool lab_strokes_ready(int sides,bool open){return stroke_shape(sides,open)!=NULL;}
void lab_strokes_draw(const LabStroke *strokes,int count,const LabStrokeStyle *style,float opacity){
    StrokeShape *shape=count>0?stroke_shape(style->sides,style->open):NULL;if(!shape)return;
    rlDrawRenderBatchActive();
    /* One buffer per shape, given new storage at every upload (glBufferData): rewriting storage that a
     * queued GPU job still reads would stall this driver, new storage does not. Its layout in the shape's
     * vertex array is set once. */
    rlEnableVertexArray(shape->vao);
    if(!shape->instances){
        shape->instances=rlLoadVertexBuffer(strokes,count*(int)sizeof(LabStroke),true);
        const int location[5]={stroke_a,stroke_b,stroke_u,stroke_v,stroke_strength};
        for(int i=0;i<5;i++){
            rlSetVertexAttribute((unsigned)location[i],i<4?3:1,RL_FLOAT,false,(int)sizeof(LabStroke),i*3*(int)sizeof(float));
            rlEnableVertexAttribute((unsigned)location[i]);rlSetVertexAttributeDivisor((unsigned)location[i],1);
        }
    }else{glBindBuffer(GL_ARRAY_BUFFER,shape->instances);glBufferData(GL_ARRAY_BUFFER,(GLsizeiptr)count*(GLsizeiptr)sizeof(LabStroke),strokes,GL_DYNAMIC_DRAW);}
    rlDisableVertexBuffer();rlDisableVertexArray();
    rlEnableShader(stroke_shader.id);
    rlSetUniformMatrix(stroke_shader.locs[SHADER_LOC_MATRIX_MVP],MatrixMultiply(MatrixMultiply(rlGetMatrixTransform(),rlGetMatrixModelview()),rlGetMatrixProjection()));
    float radius[2]={style->wide_radius,style->thin_radius},wide[3]={style->wide.r/255.f,style->wide.g/255.f,style->wide.b/255.f},thin[3]={style->thin.r/255.f,style->thin.g/255.f,style->thin.b/255.f};
    rlSetUniform(stroke_radius,radius,RL_SHADER_UNIFORM_VEC2,1);rlSetUniform(stroke_wide,wide,RL_SHADER_UNIFORM_VEC3,1);rlSetUniform(stroke_thin,thin,RL_SHADER_UNIFORM_VEC3,1);
    rlSetUniform(stroke_opacity,&opacity,RL_SHADER_UNIFORM_FLOAT,1);rlSetUniform(stroke_wide_alpha,&style->wide_alpha,RL_SHADER_UNIFORM_FLOAT,1);
    /* A ribbon is as wide as a four-sided prism's outline on average (1.8 radii): one layer of fragments, as the culled prism gives. */
    float ribbon=shape->sides==2?.9f:0;rlSetUniform(stroke_ribbon,&ribbon,RL_SHADER_UNIFORM_FLOAT,1);
    Matrix view=MatrixInvert(MatrixMultiply(rlGetMatrixTransform(),rlGetMatrixModelview()));float eye[3]={view.m12,view.m13,view.m14};
    rlSetUniform(stroke_eye,eye,RL_SHADER_UNIFORM_VEC3,1);
    GLboolean culled=glIsEnabled(GL_CULL_FACE);if(ribbon>0)rlDisableBackfaceCulling(); /* a band has no back to cull */
    rlEnableVertexArray(shape->vao);
    rlDrawVertexArrayInstanced(0,shape->vertices,count);
    rlDisableVertexArray();rlDisableShader();
    if(ribbon>0&&culled)rlEnableBackfaceCulling();
}
void lab_static_close(void){
    for(int i=0;i<STROKE_SHAPES;i++)if(shapes[i].vao){rlUnloadVertexArray(shapes[i].vao);rlUnloadVertexBuffer(shapes[i].buffer);if(shapes[i].instances)rlUnloadVertexBuffer(shapes[i].instances);}
    memset(shapes,0,sizeof(shapes));
    if(stroke_shader.id)UnloadShader(stroke_shader);memset(&stroke_shader,0,sizeof(stroke_shader));stroke_tried=false;
    if(record_loaded){rlUnloadRenderBatch(record);record_loaded=false;}
    for(int i=0;i<2;i++){free(soup[i].xyz);free(soup[i].rgba);memset(&soup[i],0,sizeof(soup[i]));}
    for(int k=0;k<2;k++){if(flat[k].id)UnloadShader(flat[k]);flat[k]=(Shader){0};flat_tried[k]=false;}
    discs_close();
}

/* ---- discs ---------------------------------------------------------------- */
static Shader disc_shader;static bool disc_tried;static int disc_mv,disc_proj,disc_alpha,disc_pass,disc_corner,disc_data,disc_color;
static bool disc_ready(void){
    if(!disc_tried){
        disc_tried=true;
        disc_shader=LoadShaderFromMemory(
            "#version 330\n"
            "in vec2 discCorner;in vec4 discData;in vec4 discColor;uniform mat4 modelview;uniform mat4 projection;out vec2 uv;out vec4 col;\n"
            "void main(){vec4 v=modelview*vec4(discData.xyz,1.0);v.xy+=discCorner*discData.w;gl_Position=projection*v;uv=discCorner;col=discColor;}\n",
            "#version 330\n"
            "in vec2 uv;in vec4 col;uniform float alpha;uniform int pass;out vec4 finalColor;\n"
            "void main(){if(dot(uv,uv)>1.0)discard;float a=clamp(col.a*alpha,0.0,1.0),two=1.0-(1.0-a)*(1.0-a);\n"
            "finalColor=pass==0?vec4(col.rgb,two):vec4(0.0,0.0,0.0,pass==1?two:a*two);}\n");
        if(disc_shader.id==rlGetShaderIdDefault())disc_shader.id=0;
        if(disc_shader.id){
            disc_mv=GetShaderLocation(disc_shader,"modelview");disc_proj=GetShaderLocation(disc_shader,"projection");
            disc_alpha=GetShaderLocation(disc_shader,"alpha");disc_pass=GetShaderLocation(disc_shader,"pass");
            disc_corner=GetShaderLocationAttrib(disc_shader,"discCorner");disc_data=GetShaderLocationAttrib(disc_shader,"discData");disc_color=GetShaderLocationAttrib(disc_shader,"discColor");
            if(disc_corner<0||disc_data<0||disc_color<0){UnloadShader(disc_shader);disc_shader.id=0;}
        }
        if(!disc_shader.id)fprintf(stderr,"Static geometry: disc shader unavailable; scan flashes stay spheres\n");
    }
    return disc_shader.id!=0;
}
LabDiscs lab_discs_make(const float *data,const unsigned char *rgba,int count){
    LabDiscs d={0};if(count<1||!disc_ready())return d;
    float *instance=malloc((size_t)count*5*sizeof(float));if(!instance)return d;
    for(int i=0;i<count;i++){memcpy(instance+5*i,data+4*i,4*sizeof(float));memcpy(instance+5*i+4,rgba+4*i,4);}
    const float corners[12]={-1,-1,1,-1,1,1,-1,-1,1,1,-1,1};
    d.vao=rlLoadVertexArray();rlEnableVertexArray(d.vao);
    d.shape=rlLoadVertexBuffer(corners,sizeof(corners),false);
    rlSetVertexAttribute((unsigned)disc_corner,2,RL_FLOAT,false,0,0);rlEnableVertexAttribute((unsigned)disc_corner);
    d.instances=rlLoadVertexBuffer(instance,count*5*(int)sizeof(float),false);
    rlSetVertexAttribute((unsigned)disc_data,4,RL_FLOAT,false,5*(int)sizeof(float),0);rlEnableVertexAttribute((unsigned)disc_data);rlSetVertexAttributeDivisor((unsigned)disc_data,1);
    rlSetVertexAttribute((unsigned)disc_color,4,RL_UNSIGNED_BYTE,true,5*(int)sizeof(float),4*(int)sizeof(float));rlEnableVertexAttribute((unsigned)disc_color);rlSetVertexAttributeDivisor((unsigned)disc_color,1);
    rlDisableVertexArray();rlDisableVertexBuffer();free(instance);d.count=count;
    return d;
}
void lab_discs_draw(const LabDiscs *d,Matrix transform,float alpha){
    if(!d||!d->vao||alpha<=0||!disc_ready())return;
    rlDrawRenderBatchActive();
    rlEnableShader(disc_shader.id);
    rlSetUniformMatrix(disc_mv,MatrixMultiply(MatrixMultiply(transform,rlGetMatrixTransform()),rlGetMatrixModelview()));
    rlSetUniformMatrix(disc_proj,rlGetMatrixProjection());
    rlSetUniform(disc_alpha,&alpha,RL_SHADER_UNIFORM_FLOAT,1);
    rlEnableVertexArray(d->vao);
    /* 0: colour as two blends of alpha a leave it (one blend of 1-(1-a)^2); 1: alpha x (1-a)^2; 2: alpha + a(2a-a^2). */
    for(int pass=0;pass<3;pass++){
        rlSetUniform(disc_pass,&pass,RL_SHADER_UNIFORM_INT,1);
        if(pass==0){glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_FALSE);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);}
        else if(pass==1){glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE);glBlendFunc(GL_ZERO,GL_ONE_MINUS_SRC_ALPHA);}
        else glBlendFunc(GL_ONE,GL_ONE);
        rlDrawVertexArrayInstanced(0,6,d->count);
    }
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA); /* raylib's alpha blending, as before */
    rlDisableVertexArray();rlDisableShader();
}
void lab_discs_unload(LabDiscs *d){
    if(!d||!d->vao)return;
    rlUnloadVertexArray(d->vao);rlUnloadVertexBuffer(d->shape);rlUnloadVertexBuffer(d->instances);memset(d,0,sizeof(*d));
}
static void discs_close(void){if(disc_shader.id)UnloadShader(disc_shader);disc_shader=(Shader){0};disc_tried=false;}

/* ---- measurement probe (debug.scene_probe) ------------------------------- */
static struct {
    bool on; double t0,c0,mark; int phase,bucket,n;
    double cpu,cpu_max,gpu,gpu_max,slot[LAB_PROBE_SLOTS],frame_slot[LAB_PROBE_SLOTS],frames_until;
} probe;
static double thread_cpu(void){struct timespec ts;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts);return ts.tv_sec+ts.tv_nsec*1e-9;}
static void probe_flush(void){
    if(!probe.n)return;
    double show=(probe.phase==2?79:probe.phase==3?102:0)+probe.bucket*.5;
    printf("PROBE phase=%d show=%.1f frames=%d cpu=%.2f/%.2f gpu=%.2f/%.2f parts",probe.phase,show,probe.n,
        1000*probe.cpu/probe.n,1000*probe.cpu_max,1000*probe.gpu/probe.n,1000*probe.gpu_max);
    for(int i=0;i<LAB_PROBE_SLOTS;i++)printf(" %.2f",1000*probe.slot[i]/probe.n);
    printf("\n");fflush(stdout);
    probe.n=0;probe.cpu=probe.cpu_max=probe.gpu=probe.gpu_max=0;memset(probe.slot,0,sizeof(probe.slot));
}
void lab_probe_begin(void){
    probe.on=lab_quality("debug.scene_probe",0)>=.5f;
    if(!probe.on)return;
    probe.t0=GetTime();probe.c0=probe.mark=thread_cpu();
    for(int i=0;i<LAB_PROBE_SLOTS;i++)probe.frame_slot[i]=probe.slot[i];
}
void lab_probe_mark(int slot){
    if(!probe.on||slot<0||slot>=LAB_PROBE_SLOTS)return;
    double now=thread_cpu();probe.slot[slot]+=now-probe.mark;probe.mark=now;
}
void lab_probe_end(int phase,double phase_time){
    if(!probe.on)return;
    double c_flush=thread_cpu();rlDrawRenderBatchActive();double c1=thread_cpu(),t1=GetTime();glFinish();double t2=GetTime();
    /* debug.scene_probe_frames = s (measurement only): one PROBEF line per frame for the first s seconds of
     * each phase (CPU of the whole scene draw, of the final batch flush, and of each slot in that frame). */
    /* ...and for the first s x 70 scene frames after the program starts. */
    static int probed;probed++;
    if(probe.frames_until==0)probe.frames_until=lab_quality("debug.scene_probe_frames",0)+1e-9;
    if(phase_time<probe.frames_until-1e-9||probed<=(probe.frames_until-1e-9)*70){
        printf("PROBEF phase=%d t=%.4f wall=%.3f cpu=%.2f flush=%.2f gpu=%.2f slots",phase,phase_time,t1,1000*(c1-probe.c0),1000*(c1-c_flush),1000*(t2-t1));
        for(int i=0;i<LAB_PROBE_SLOTS;i++)printf(" %.2f",1000*(probe.slot[i]-probe.frame_slot[i]));
        printf("\n");fflush(stdout);
    }
    int bucket=(int)floor(phase_time*2);
    if(probe.n&&(bucket!=probe.bucket||phase!=probe.phase))probe_flush();
    probe.phase=phase;probe.bucket=bucket;probe.n++;
    double cpu=c1-probe.c0,gpu=t2-t1;(void)probe.t0;
    probe.cpu+=cpu;probe.gpu+=gpu;if(cpu>probe.cpu_max)probe.cpu_max=cpu;if(gpu>probe.gpu_max)probe.gpu_max=gpu;
}

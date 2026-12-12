#ifndef LAB_FAST_LINES_H
#define LAB_FAST_LINES_H
/* raylib 2D drawing in bulk, with the same pixels.
 *
 * raylib 5.5 hands its immediate-mode batch one vertex per call (about a
 * hundred cycles each on the Pi 3B+'s Cortex-A53): DrawLineEx is six vertices,
 * a glyph of DrawTextEx four plus two linear searches for its glyph, a circle
 * seventy-two. The secondary's oscilloscope, power waveforms, RF graphs and
 * their labels made that most of a frame. Here the very same corners are
 * worked out by raylib's own arithmetic (DrawLineEx, DrawRectanglePro with no
 * rotation, DrawRectangleLinesEx, DrawCircleSector in its quad mode,
 * DrawTextEx/DrawTextCodepoint/DrawTexturePro), kept in order in a plain
 * array, and drawn with raylib's default shader, its current matrices and the
 * same textures (the 1x1 white default texture for shapes; raylib's shapes
 * texel is the same white, sampled point-wise), one draw call per run of one
 * texture:
 *
 *     fast_lines_begin();
 *     fast_line(...); fast_rect(...); fast_text(...); fast_texture(...); ...
 *     fast_lines_end();
 *
 * Whatever raylib had queued is drawn first and nothing else may be drawn
 * between begin and end, so every pixel receives the same layers in the same
 * order. Each quad is the same two triangles with the same winding as raylib's
 * (its quad (v0,v1,v2,v3) is drawn as (v0,v1,v2),(v0,v2,v3); DrawLineEx's strip
 * (p0..p3) as (p2,p0,p1),(p3,p2,p1), which is the quad (p2,p0,p1,p3)). z is the
 * only difference, and it moves nothing (orthographic, depth test off). For 2D
 * drawing without rlPushMatrix transforms; text without line breaks or
 * non-ASCII bytes (those go to DrawTextEx). Header-only: each file that
 * includes it has its own buffer.
 * secondary.fast_lines (original 0) chooses this path; off (or outside a
 * begin/end), every call goes to the raylib function it stands for. */
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include "../quality.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float x[4],y[4],u[4],v[4]; Color color; unsigned texture; } FastQuad;
/* vao: one vertex array for the life of the program (per file that includes this):
 * made and freed per block, raylib logged every free ("VAO: [ID n] Unloaded"), ~100
 * lines a second written from the render thread into launcher.log on the SD card. */
static struct { FastQuad *quad; int count,cap,depth; bool on,open; float *xyz,*uv; unsigned char *rgba; int vcap; unsigned int vao; } fast_lines_state;

/* Blocks nest: only the outermost begin and end act. */
static inline void fast_lines_begin(void){
    if(fast_lines_state.depth++)return;
    fast_lines_state.on=lab_quality("secondary.fast_lines",0)>.5f;
    fast_lines_state.open=true;fast_lines_state.count=0;
    if(fast_lines_state.on)rlDrawRenderBatchActive(); /* what raylib has queued goes first */
}
static inline bool fast_lines_active(void){return fast_lines_state.on&&fast_lines_state.open;}
static inline FastQuad *fast_lines_quad(unsigned texture,Color color){
    if(fast_lines_state.count==fast_lines_state.cap){
        int cap=fast_lines_state.cap?fast_lines_state.cap*2:1024;
        FastQuad *grown=realloc(fast_lines_state.quad,(size_t)cap*sizeof(*grown));
        if(!grown)return NULL;
        fast_lines_state.quad=grown;fast_lines_state.cap=cap;
    }
    FastQuad *q=&fast_lines_state.quad[fast_lines_state.count++];
    q->texture=texture;q->color=color;memset(q->u,0,sizeof(q->u));memset(q->v,0,sizeof(q->v));
    return q;
}
static inline void fast_lines_corners(FastQuad *q,float x0,float y0,float x1,float y1,float x2,float y2,float x3,float y3){
    q->x[0]=x0;q->y[0]=y0;q->x[1]=x1;q->y[1]=y1;q->x[2]=x2;q->y[2]=y2;q->x[3]=x3;q->y[3]=y3;
}
/* DrawLineEx */
static inline void fast_line(Vector2 startPos,Vector2 endPos,float thick,Color color){
    if(!fast_lines_active()){DrawLineEx(startPos,endPos,thick,color);return;}
    Vector2 delta={endPos.x-startPos.x,endPos.y-startPos.y};
    float length=sqrtf(delta.x*delta.x+delta.y*delta.y);
    if(!((length>0)&&(thick>0)))return;
    float scale=thick/(2*length);
    Vector2 radius={-scale*delta.y,scale*delta.x};
    Vector2 strip[4]={
        {startPos.x-radius.x,startPos.y-radius.y},{startPos.x+radius.x,startPos.y+radius.y},
        {endPos.x-radius.x,endPos.y-radius.y},{endPos.x+radius.x,endPos.y+radius.y}};
    FastQuad *q=fast_lines_quad(rlGetTextureIdDefault(),color);
    if(!q){DrawLineEx(startPos,endPos,thick,color);return;}
    fast_lines_corners(q,strip[2].x,strip[2].y,strip[0].x,strip[0].y,strip[1].x,strip[1].y,strip[3].x,strip[3].y);
}
/* DrawRectangleRec (DrawRectanglePro, origin 0, rotation 0) */
static inline void fast_rect(Rectangle rec,Color color){
    if(!fast_lines_active()){DrawRectangleRec(rec,color);return;}
    FastQuad *q=fast_lines_quad(rlGetTextureIdDefault(),color);
    if(!q){DrawRectangleRec(rec,color);return;}
    float x=rec.x-0.0f,y=rec.y-0.0f;
    /* top-left, bottom-left, bottom-right, top-right */
    fast_lines_corners(q,x,y,x,y+rec.height,x+rec.width,y+rec.height,x+rec.width,y);
}
/* DrawRectangle(int...) */
static inline void fast_rect_int(int posX,int posY,int width,int height,Color color){
    if(!fast_lines_active()){DrawRectangle(posX,posY,width,height,color);return;}
    fast_rect((Rectangle){(float)posX,(float)posY,(float)width,(float)height},color);
}
/* DrawRectangleLinesEx */
static inline void fast_rect_lines(Rectangle rec,float lineThick,Color color){
    if(!fast_lines_active()){DrawRectangleLinesEx(rec,lineThick,color);return;}
    if((lineThick>rec.width)||(lineThick>rec.height)){
        if(rec.width>=rec.height)lineThick=rec.height/2;
        else if(rec.width<=rec.height)lineThick=rec.width/2;
    }
    Rectangle top={rec.x,rec.y,rec.width,lineThick};
    Rectangle bottom={rec.x,rec.y-lineThick+rec.height,rec.width,lineThick};
    Rectangle left={rec.x,rec.y+lineThick,lineThick,rec.height-lineThick*2.0f};
    Rectangle right={rec.x-lineThick+rec.width,rec.y+lineThick,lineThick,rec.height-lineThick*2.0f};
    fast_rect(top,color);fast_rect(bottom,color);fast_rect(left,color);fast_rect(right,color);
}
/* DrawCircleV: DrawCircleSector(center,radius,0,360,36) in quad mode, two segments a quad */
static inline void fast_circle(Vector2 center,float radius,Color color){
    if(!fast_lines_active()){DrawCircleV(center,radius,color);return;}
    if(radius<=0.0f)radius=0.1f;
    float startAngle=0,endAngle=360;int segments=36;
    float stepLength=(endAngle-startAngle)/(float)segments,angle=startAngle;
    for(int i=0;i<segments/2;i++){
        FastQuad *q=fast_lines_quad(rlGetTextureIdDefault(),color);
        if(!q){DrawCircleV(center,radius,color);return;} /* a partial circle is not possible here: segments/2 quads at most */
        fast_lines_corners(q,center.x,center.y,
            center.x+cosf(DEG2RAD*(angle+stepLength*2.0f))*radius,center.y+sinf(DEG2RAD*(angle+stepLength*2.0f))*radius,
            center.x+cosf(DEG2RAD*(angle+stepLength))*radius,center.y+sinf(DEG2RAD*(angle+stepLength))*radius,
            center.x+cosf(DEG2RAD*angle)*radius,center.y+sinf(DEG2RAD*angle)*radius);
        angle+=(stepLength*2.0f);
    }
}
/* GetGlyphIndex for 7-bit codepoints, remembered per font texture. */
static inline int fast_lines_glyph(Font font,int codepoint){
    static struct { unsigned texture; int count; short index[128]; bool known[128]; } cache[4];
    static int next;
    int slot=-1;
    for(int i=0;i<4;i++)if(cache[i].texture==font.texture.id&&cache[i].count==font.glyphCount){slot=i;break;}
    if(slot<0){slot=next;next=(next+1)%4;cache[slot].texture=font.texture.id;cache[slot].count=font.glyphCount;memset(cache[slot].known,0,sizeof(cache[slot].known));}
    if(codepoint<0||codepoint>127)return GetGlyphIndex(font,codepoint);
    if(!cache[slot].known[codepoint]){cache[slot].index[codepoint]=(short)GetGlyphIndex(font,codepoint);cache[slot].known[codepoint]=true;}
    return cache[slot].index[codepoint];
}
/* DrawTextEx (one line of ASCII; anything else goes to DrawTextEx itself) */
static inline void fast_text(Font font,const char *text,Vector2 position,float fontSize,float spacing,Color tint){
    if(!fast_lines_active()){DrawTextEx(font,text,position,fontSize,spacing,tint);return;}
    for(const unsigned char *c=(const unsigned char*)text;*c;c++)if(*c=='\n'||*c>=128){DrawTextEx(font,text,position,fontSize,spacing,tint);return;}
    if(font.texture.id==0)font=GetFontDefault();
    float textOffsetX=0.0f,textOffsetY=0;
    float scaleFactor=fontSize/font.baseSize;
    float width=(float)font.texture.width,height=(float)font.texture.height;
    for(const unsigned char *c=(const unsigned char*)text;*c;c++){
        int codepoint=*c,index=fast_lines_glyph(font,codepoint);
        if((codepoint!=' ')&&(codepoint!='\t')){
            /* DrawTextCodepoint */
            Vector2 at={position.x+textOffsetX,position.y+textOffsetY};
            Rectangle dstRec={at.x+font.glyphs[index].offsetX*scaleFactor-(float)font.glyphPadding*scaleFactor,
                              at.y+font.glyphs[index].offsetY*scaleFactor-(float)font.glyphPadding*scaleFactor,
                              (font.recs[index].width+2.0f*font.glyphPadding)*scaleFactor,
                              (font.recs[index].height+2.0f*font.glyphPadding)*scaleFactor};
            Rectangle source={font.recs[index].x-(float)font.glyphPadding,font.recs[index].y-(float)font.glyphPadding,
                              font.recs[index].width+2.0f*font.glyphPadding,font.recs[index].height+2.0f*font.glyphPadding};
            /* DrawTexturePro, origin 0, rotation 0, no flip */
            if(font.texture.id>0){
                Rectangle dest=dstRec; /* a glyph's source width is never negative: no flip */
                if(source.height<0)source.y-=source.height;
                if(dest.width<0)dest.width*=-1;
                if(dest.height<0)dest.height*=-1;
                float x=dest.x-0.0f,y=dest.y-0.0f;
                FastQuad *q=fast_lines_quad(font.texture.id,tint);
                if(!q)return;
                fast_lines_corners(q,x,y,x,y+dest.height,x+dest.width,y+dest.height,x+dest.width,y);
                q->u[0]=source.x/width;q->v[0]=source.y/height;
                q->u[1]=source.x/width;q->v[1]=(source.y+source.height)/height;
                q->u[2]=(source.x+source.width)/width;q->v[2]=(source.y+source.height)/height;
                q->u[3]=(source.x+source.width)/width;q->v[3]=source.y/height;
            }
        }
        if(font.glyphs[index].advanceX==0)textOffsetX+=((float)font.recs[index].width*scaleFactor+spacing);
        else textOffsetX+=((float)font.glyphs[index].advanceX*scaleFactor+spacing);
    }
}
/* DrawTexturePro, origin 0, rotation 0: a sprite, such as a chess piece copied from
 * piece_atlas.c (a negative source height turns a render texture's rows upright). */
static inline void fast_texture(Texture2D texture,Rectangle source,Rectangle dest,Color tint){
    if(!fast_lines_active()){DrawTexturePro(texture,source,dest,(Vector2){0,0},0,tint);return;}
    if(texture.id==0)return;
    FastQuad *q=fast_lines_quad(texture.id,tint);
    if(!q){DrawTexturePro(texture,source,dest,(Vector2){0,0},0,tint);return;}
    float width=(float)texture.width,height=(float)texture.height;
    bool flipX=false;
    if(source.width<0){flipX=true;source.width*=-1;}
    if(source.height<0)source.y-=source.height;
    if(dest.width<0)dest.width*=-1;
    if(dest.height<0)dest.height*=-1;
    float x=dest.x-0.0f,y=dest.y-0.0f;
    /* top-left, bottom-left, bottom-right, top-right, with DrawTexturePro's texture coordinates */
    fast_lines_corners(q,x,y,x,y+dest.height,x+dest.width,y+dest.height,x+dest.width,y);
    float u0=source.x/width,u1=(source.x+source.width)/width,v0=source.y/height,v1=(source.y+source.height)/height;
    if(flipX){float swap=u0;u0=u1;u1=swap;}
    q->u[0]=u0;q->v[0]=v0;q->u[1]=u0;q->v[1]=v1;q->u[2]=u1;q->v[2]=v1;q->u[3]=u1;q->v[3]=v0;
}
static inline void fast_lines_end(void){
    if(fast_lines_state.depth>0&&--fast_lines_state.depth)return;
    fast_lines_state.open=false;
    int quads=fast_lines_state.count;fast_lines_state.count=0;
    if(!fast_lines_state.on||!quads)return;
    int needed=quads*6;
    if(needed>fast_lines_state.vcap){
        float *xyz=realloc(fast_lines_state.xyz,(size_t)needed*3*sizeof(float));if(xyz)fast_lines_state.xyz=xyz;
        float *uv=realloc(fast_lines_state.uv,(size_t)needed*2*sizeof(float));if(uv)fast_lines_state.uv=uv;
        unsigned char *rgba=realloc(fast_lines_state.rgba,(size_t)needed*4);if(rgba)fast_lines_state.rgba=rgba;
        if(!xyz||!uv||!rgba)return; /* out of memory: these quads are lost (never seen) */
        fast_lines_state.vcap=needed;
    }
    static const int corner[6]={0,1,2,0,2,3}; /* raylib's quad indices */
    int n=0;
    for(int i=0;i<quads;i++){
        const FastQuad *q=&fast_lines_state.quad[i];
        for(int k=0;k<6;k++,n++){
            int c=corner[k];
            fast_lines_state.xyz[3*n]=q->x[c];fast_lines_state.xyz[3*n+1]=q->y[c];fast_lines_state.xyz[3*n+2]=-.5f;
            fast_lines_state.uv[2*n]=q->u[c];fast_lines_state.uv[2*n+1]=q->v[c];
            unsigned char *p=fast_lines_state.rgba+4*n;p[0]=q->color.r;p[1]=q->color.g;p[2]=q->color.b;p[3]=q->color.a;
        }
    }
    int *locs=rlGetShaderLocsDefault();
    if(!fast_lines_state.vao)fast_lines_state.vao=rlLoadVertexArray();
    unsigned int vao=fast_lines_state.vao;bool have_vao=vao&&rlEnableVertexArray(vao);
    unsigned int position=rlLoadVertexBuffer(fast_lines_state.xyz,n*3*(int)sizeof(float),true);
    rlSetVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_POSITION],3,RL_FLOAT,false,0,0);
    rlEnableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_POSITION]);
    unsigned int texcoord=rlLoadVertexBuffer(fast_lines_state.uv,n*2*(int)sizeof(float),true);
    rlSetVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_TEXCOORD01],2,RL_FLOAT,false,0,0);
    rlEnableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_TEXCOORD01]);
    unsigned int colour=rlLoadVertexBuffer(fast_lines_state.rgba,n*4,true);
    rlSetVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_COLOR],4,RL_UNSIGNED_BYTE,true,0,0);
    rlEnableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_COLOR]);
    rlEnableShader(rlGetShaderIdDefault());
    /* The batch's own matrix: modelview times projection, as rlDrawRenderBatch forms it. */
    rlSetUniformMatrix(locs[RL_SHADER_LOC_MATRIX_MVP],MatrixMultiply(rlGetMatrixModelview(),rlGetMatrixProjection()));
    const float white[4]={1,1,1,1};const int unit=0;
    rlSetUniform(locs[RL_SHADER_LOC_COLOR_DIFFUSE],white,RL_SHADER_UNIFORM_VEC4,1);
    rlSetUniform(locs[RL_SHADER_LOC_MAP_DIFFUSE],&unit,RL_SHADER_UNIFORM_INT,1);
    rlActiveTextureSlot(0);
    for(int start=0;start<quads;){ /* one draw per run of one texture, in order */
        int end=start+1;unsigned texture=fast_lines_state.quad[start].texture;
        while(end<quads&&fast_lines_state.quad[end].texture==texture)end++;
        rlEnableTexture(texture);rlDrawVertexArray(start*6,(end-start)*6);
        start=end;
    }
    rlDisableTexture();rlDisableShader();
    if(!have_vao){
        rlDisableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_POSITION]);
        rlDisableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_TEXCOORD01]);
        rlDisableVertexAttribute((unsigned)locs[RL_SHADER_LOC_VERTEX_COLOR]);
    }
    rlDisableVertexArray();rlDisableVertexBuffer();
    rlUnloadVertexBuffer(position);rlUnloadVertexBuffer(texcoord);rlUnloadVertexBuffer(colour);
}
#endif

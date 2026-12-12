// Companion display: an actual x/z section of the same retarded field model.
// The section itself is raw field data (rfid_slice.h). When the Pi 5 master is
// streaming it, this display only uploads and colours those samples; otherwise
// it computes the identical section locally. While the master holds its time
// still (a held or paused slide sends no new section) the last section stays:
// the rule is rfid_secondary_source in secondary_rfid.h. rfid_secondary_warm
// draws the view and its shader variants once at start-up, off screen.
#include "secondary_rfid.h"
#include "rfid_slice.h"
#include "rfid_diagnostics.h"
#include "rfid_physics.h"
#include "fast_lines.h"
#include "raymath.h"
#include "rlgl.h"
#include "../quality.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <string.h>

#define SX RFID_SLICE_X
#define SZ RFID_SLICE_Z
static const float *const low=rfid_slice_low,*const high=rfid_slice_high;
static const Color bg={4,13,11,255},ink={214,236,224,255},mint={108,247,172,255},muted={112,152,132,255},cyan={98,220,246,255},gold={255,205,115,255};
static Font body,mono;
static RfidModel protocol;
static RfidSlice local,remote;
static const RfidSlice *shown;
static double remote_at=-1e9,uploaded_physical=-1,uploaded_playback=-1,delta_reference;
static const RfidSlice *uploaded_from;
static float *pixels;
static float total_top,delta_top,load_blend;
static bool local_failed,linked;
static RfidFieldSource said_source=RFID_FIELD_WAIT; /* where the log last said the field comes from */
static double unfed_since=-1;
static Texture2D slice;
static Shader shader;
/* secondary.rfid_single_field (original 0): while the view shows one field only
 * (load blend exactly 0 or 1, all but the four seconds of crossfade), a shader
 * that colours just that field: mix(a,b,0) is a and mix(a,b,1) is b, so the
 * other field's colour, about half the per-pixel work, is not needed.
 * OpenGL 2.1 (the Pi 3B+) only. */
static Shader single_field[2];
/* secondary.rfid_colour_table (original 0; picture changes by at most a level or
 * two in a channel): a field's colour is a function of its level, log10(g/top),
 * alone: the contour, the rainbow and the opacity. With this knob the shader
 * looks the colour up in a 2048-entry table over levels -3..+6, worked out on
 * the CPU by the same formula and filtered linearly, instead of evaluating
 * cos, pow, exp and the rainbow for every pixel (below -3 the colour is fully
 * transparent, as the formula gives). OpenGL 2.1 (the Pi 3B+) only. */
#define COLOUR_TABLE 2048
#define COLOUR_LOW -3.0f
#define COLOUR_HIGH 6.0f
static Shader table_field[3]; /* both fields mixed, total only, difference only */
/* secondary.rfid_fast_decode (original 0; can move a channel of an occasional
 * pixel by a level): with the colour table, each sample's 16-bit level is
 * decoded in one multiply-add, t.rb*65280+t.ga*255 (the two bytes as the
 * texture returns them, k/255) scaled into exp2's argument, instead of first
 * rounding each byte back to its integer: the same value but for the last bits
 * of a float, and a quarter of the field shader's arithmetic (the crossfade
 * decodes eight bytes pairs a pixel). OpenGL 2.1 (the Pi 3B+) only. */
static Shader table_fast[3];
static const char *field_decode=
"vec2 e=(floor(t.rb*255.0+0.5)*256.0+floor(t.ga*255.0+0.5))/65535.0;return exp2((e*20.0-20.0)*3.3219280948873626);}";
static const char *field_decode_fast=
"return exp2(t.rb*66.18004609269765+t.ga*0.2585158050496002-66.43856189774725);}";
static Texture2D colour_table;
static bool ready,shared_reference,legacy_gl;
static unsigned char *encoded;
/* OpenGL 2.1 (Pi 3B+ VC4): raylib stores a "float" texture as clamped 8-bit
 * there, which would blank the slice. Each magnitude is instead sent as a
 * 16-bit log10 value in two bytes and the shader rebuilds the linear value and
 * does the bilinear filter itself, so the picture matches the float path. */
#define LOG_LOW -20.0
#define LOG_SPAN 20.0
static const char *slice_fs_legacy=
"#version 120\n"
"varying vec2 fragTexCoord;uniform sampler2D texture0;uniform float totalTop,deltaTop,loadBlend;uniform vec2 gridSize;\n"
"vec3 rainbow(float h){return clamp(abs(mod(h*6.0+vec3(0.0,4.0,2.0),6.0)-3.0)-1.0,0.0,1.0)*.88+.12;}\n"
"vec4 fieldColor(float g,float top){float level=log(max(g/top,1e-25))/log(10.0);float slope=clamp(1.0+level/3.0,0.0,1.0);float contour=.62+.38*cos(level*12.5663706);vec3 tint=rainbow(fract(level*.48+.62))*(.58+.42*contour);float a=1.0-exp(-350.0*pow(slope,3.5)*.024);return vec4(tint*a,a);}\n"
"vec2 field(vec2 cell){vec4 t=texture2D(texture0,(mod(cell,gridSize)+0.5)/gridSize);vec2 e=(floor(t.rb*255.0+0.5)*256.0+floor(t.ga*255.0+0.5))/65535.0;return exp2((e*20.0-20.0)*3.3219280948873626);}\n"
"void main(){vec2 st=fragTexCoord*gridSize-0.5;vec2 i=floor(st);vec2 f=st-i;\n"
"vec2 s=mix(mix(field(i),field(i+vec2(1.0,0.0)),f.x),mix(field(i+vec2(0.0,1.0)),field(i+vec2(1.0,1.0)),f.x),f.y);\n"
"vec4 c=mix(fieldColor(s.x,totalTop),fieldColor(s.y,deltaTop),loadBlend);gl_FragColor=vec4(c.a>0.00001?c.rgb/c.a:vec3(0.0),c.a);}";
/* source with one piece replaced by another (the first occurrence); NULL if absent. */
static char *replaced(const char *source,const char *piece,const char *with){
    const char *at=strstr(source,piece);if(!at)return NULL;
    size_t head=(size_t)(at-source),size=strlen(source)-strlen(piece)+strlen(with)+1;
    char *out=malloc(size);if(!out)return NULL;
    snprintf(out,size,"%.*s%s%s",(int)head,source,with,at+strlen(piece));
    return out;
}
/* The same shader up to the colour of one field: expression is spliced in for the mix. */
static char *single_field_source(const char *expression){
    return replaced(slice_fs_legacy,"mix(fieldColor(s.x,totalTop),fieldColor(s.y,deltaTop),loadBlend)",expression);
}
static const char *table_field_colour=
"uniform sampler2D colourTable;\n"
"vec4 fieldColor(float g,float top){float level=log(max(g/top,1e-25))/log(10.0);"
"float u=clamp((level-(-3.0))/9.0,0.0,1.0)*(2047.0/2048.0)+0.5/2048.0;return texture2D(colourTable,vec2(u,0.5));}\n";
static char *table_source(const char *expression){
    const char *formula_start=strstr(slice_fs_legacy,"vec4 fieldColor(");if(!formula_start)return NULL;
    const char *formula_end=strstr(formula_start,"}\n");if(!formula_end)return NULL;
    size_t length=(size_t)(formula_end+2-formula_start);
    char *formula=malloc(length+1);if(!formula)return NULL;memcpy(formula,formula_start,length);formula[length]=0;
    char *swapped=replaced(slice_fs_legacy,formula,table_field_colour);free(formula);
    if(!swapped||!expression)return swapped;
    char *out=replaced(swapped,"mix(fieldColor(s.x,totalTop),fieldColor(s.y,deltaTop),loadBlend)",expression);free(swapped);
    return out;
}
/* fieldColor of the shader, in C, at each table level. */
static void build_colour_table(void){
    unsigned char *texels=malloc(COLOUR_TABLE*4);if(!texels)return;
    for(int k=0;k<COLOUR_TABLE;k++){
        float level=COLOUR_LOW+(COLOUR_HIGH-COLOUR_LOW)*k/(COLOUR_TABLE-1);
        float slope=fminf(1,fmaxf(0,1.0f+level/3.0f)),contour=.62f+.38f*cosf(level*12.5663706f);
        float h=level*.48f+.62f;h-=floorf(h);
        float tint[3],offset[3]={0,4,2};
        for(int c=0;c<3;c++){float x=fmodf(h*6.0f+offset[c],6.0f);if(x<0)x+=6;tint[c]=(fminf(1,fmaxf(0,fabsf(x-3.0f)-1.0f))*.88f+.12f)*(.58f+.42f*contour);}
        float a=1.0f-expf(-350.0f*powf(slope,3.5f)*.024f);
        for(int c=0;c<3;c++)texels[k*4+c]=(unsigned char)lrintf(fminf(1,fmaxf(0,tint[c]*a))*255.0f);
        texels[k*4+3]=(unsigned char)lrintf(fminf(1,fmaxf(0,a))*255.0f);
    }
    Image image={texels,COLOUR_TABLE,1,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    colour_table=LoadTextureFromImage(image);free(texels);
    if(colour_table.id){SetTextureFilter(colour_table,TEXTURE_FILTER_BILINEAR);SetTextureWrap(colour_table,TEXTURE_WRAP_CLAMP);}
}
static const char *slice_fs=
"#version 330\n"
"in vec2 fragTexCoord;out vec4 finalColor;uniform sampler2D texture0;uniform float totalTop,deltaTop,loadBlend;\n"
"vec3 rainbow(float h){return clamp(abs(mod(h*6.0+vec3(0,4,2),6.0)-3.0)-1.0,0.0,1.0)*.88+.12;}\n"
"vec4 fieldColor(float g,float top){float level=log(max(g/top,1e-25))/log(10.0);float slope=clamp(1.0+level/3.0,0.0,1.0);float contour=.62+.38*cos(level*12.5663706);vec3 tint=rainbow(fract(level*.48+.62))*(.58+.42*contour);float a=1.0-exp(-350.0*pow(slope,3.5)*.024);return vec4(tint*a,a);}\n"
"void main(){vec4 s=texture(texture0,fragTexCoord);vec4 c=mix(fieldColor(s.r,totalTop),fieldColor(s.g,deltaTop),loadBlend);finalColor=vec4(c.a>0.00001?c.rgb/c.a:vec3(0),c.a);}";
/* Through fast_lines.h: in bulk inside the view's fast blocks, otherwise straight to raylib. */
static void code(const char *s,float x,float y,float size,Color color){fast_text(mono,s,(Vector2){x,y},size,.15f,color);}
static void text(const char *s,float x,float y,float size,Color color){fast_text(body,s,(Vector2){x,y},size,.2f,color);}
static Vector2 point(Rectangle r,float xmm,float zmm){return(Vector2){r.x+(xmm+39)/78*r.width,r.y+(43-zmm)/74*r.height};}

bool rfid_secondary_init(Font body_font,Font mono_font){
    body=body_font;mono=mono_font;rfid_model_init(&protocol);
    if(!rfp_init(&protocol))return false;
    rfid_diagnostics_init(body,mono);
    legacy_gl=rlGetVersion()==RL_OPENGL_21;encoded=calloc(SX*SZ*4,1);pixels=calloc(SX*SZ*4,sizeof(*pixels));
    local.valid=remote.valid=false;shown=uploaded_from=NULL;remote_at=-1e9;uploaded_physical=uploaded_playback=-1;local_failed=false;said_source=RFID_FIELD_WAIT;
    if(!pixels||!encoded)return false;
    if(legacy_gl){
        Image source={encoded,SX,SZ,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        slice=LoadTextureFromImage(source);SetTextureFilter(slice,TEXTURE_FILTER_POINT);
        shader=LoadShaderFromMemory(NULL,slice_fs_legacy);
        const char *fields[2]={"fieldColor(s.x,totalTop)","fieldColor(s.y,deltaTop)"};
        for(int k=0;k<2;k++){char *source=single_field_source(fields[k]);if(source){single_field[k]=LoadShaderFromMemory(NULL,source);free(source);}}
        build_colour_table();
        const char *table_fields[3]={NULL,"fieldColor(s.x,totalTop)","fieldColor(s.y,deltaTop)"};
        for(int k=0;k<3;k++){char *source=table_source(table_fields[k]);if(source){table_field[k]=LoadShaderFromMemory(NULL,source);free(source);}}
        for(int k=0;k<3;k++){
            char *source=table_source(table_fields[k]),*fast=source?replaced(source,field_decode,field_decode_fast):NULL;
            if(fast)table_fast[k]=LoadShaderFromMemory(NULL,fast);
            free(source);free(fast);
        }
    }else{
        Image source={pixels,SX,SZ,1,PIXELFORMAT_UNCOMPRESSED_R32G32B32A32};
        slice=LoadTextureFromImage(source);SetTextureFilter(slice,TEXTURE_FILTER_BILINEAR);
        shader=LoadShaderFromMemory(NULL,slice_fs);
    }
    ready=slice.id&&shader.id&&shader.id!=rlGetShaderIdDefault();
    printf("RF companion slice: %d samples, x/z at y=0, %s texture; field from the master when linked.\n",SX*SZ,legacy_gl?"16-bit log (OpenGL 2.1)":"float");
    return ready;
}
void rfid_secondary_set_delta_reference(double tesla){if(isfinite(tesla)&&tesla>0){delta_reference=tesla;shared_reference=true;}}
void rfid_secondary_set_slice(const RfidSlice *slice){if(slice&&slice->valid){remote=*slice;remote_at=GetTime();}}
void rfid_secondary_set_linked(bool up){linked=up;}
/* The log names where the field comes from each time that changes (a pause in the stream within its
 * grace is no change): the master's stream, its last section while it holds its time, or this display. */
static void say_source(RfidFieldSource source,const char *more){
    if(source==said_source)return;
    said_source=source;
    if(source==RFID_FIELD_STREAMED)printf("RF companion slice: field data streamed from the master.\n");
    else if(source==RFID_FIELD_HELD)printf("RF companion slice: the master holds its time; its last section stays (no local field model).\n");
    else if(source==RFID_FIELD_LOCAL)printf("RF companion slice: computing locally (no field data from the master)%s.\n",more);
    fflush(stdout);
}
/* Field data for this frame: the master's stream when it is live, its last section while it holds its
 * time or pauses briefly, else local (rfid_secondary_source). */
static const RfidSlice *choose_slice(float wall_time,double playback){
    double now=GetTime();bool streaming=remote.valid&&now-remote_at<RFID_SECONDARY_FRESH_SECONDS;
    if(streaming)unfed_since=-1;else if(unfed_since<0)unfed_since=now;
    RfidFieldSource source=rfid_secondary_source(linked,streaming,remote.valid,playback,now-unfed_since);
    if(source==RFID_FIELD_LOCAL&&!local_failed){
        char more[64]="";
        if(!rfid_slice_ready()){
            double begin=GetTime();local_failed=!rfid_slice_init();
            snprintf(more,sizeof(more),"; kernels %s in %.2f s",local_failed?"FAILED":"ready",GetTime()-begin);
            if(local_failed)say_source(RFID_FIELD_LOCAL,more);
        }
        if(!local_failed){rfid_slice_compute(wall_time,playback,&local);if(local.valid){say_source(RFID_FIELD_LOCAL,more);return &local;}}
    }
    if(source==RFID_FIELD_STREAMED||source==RFID_FIELD_HELD)say_source(source,"");
    return remote.valid?&remote:local.valid?&local:NULL;
}
static void upload_slice(const RfidSlice *data){
    if(data==uploaded_from&&data->physical_s==uploaded_physical&&data->playback==uploaded_playback)return;
    for(int k=0;k<SX*SZ;k++){pixels[k*4]=data->total_gradient[k];pixels[k*4+1]=data->delta_gradient[k];}
    if(legacy_gl){
        for(int k=0;k<SX*SZ;k++)for(int channel=0;channel<2;channel++){
            double value=pixels[k*4+channel],scaled=value>0?(log10(value)-LOG_LOW)/LOG_SPAN:0;
            unsigned code16=(unsigned)lrint(fmin(1,fmax(0,scaled))*65535.0);
            encoded[k*4+channel*2]=(unsigned char)(code16>>8);encoded[k*4+channel*2+1]=(unsigned char)(code16&255);
        }
        UpdateTexture(slice,encoded);
    }else UpdateTexture(slice,pixels);
    double physical=data->physical_s;
    double reference=physical<1e-6?fmin(1e-4,fmax(1e-12,1e-10*pow(physical/.2e-9,2))):1e-4;
    total_top=(float)(reference*.3);
    if(!shared_reference)delta_reference=fmax(1e-12,1.2*data->peak_delta);
    uploaded_from=data;uploaded_physical=data->physical_s;uploaded_playback=data->playback;
}
static void arrows(Rectangle r){
    if(!shown)return;
    int arrow=0;fast_lines_begin();
    for(int z=3;z<SZ-2;z+=3)for(int x=3;x<SX-2;x+=3,arrow++){
        double bx=shown->arrow_x[arrow],bz=shown->arrow_z[arrow],m=hypot(bx,bz);if(m<1e-20)continue;
        float xmm=(low[0]+(high[0]-low[0])*x/(SX-1))*1000,zmm=(low[2]+(high[2]-low[2])*z/(SZ-1))*1000;
        Vector2 p=point(r,xmm,zmm),d={(float)(bx/m)*8,(float)(-bz/m)*8};
        Vector2 tip=Vector2Add(p,d),back=Vector2Subtract(tip,Vector2Scale(d,.42f)),side={-d.y*.24f,d.x*.24f};
        Color color=Fade(ink,.38f);fast_line(Vector2Subtract(p,d),tip,1,color);
        fast_line(tip,Vector2Add(back,side),1,color);fast_line(tip,Vector2Subtract(back,side),1,color);
    }
    fast_lines_end();
}
static const char *gradient_unit(double value){
    if(value>=1e-6)return TextFormat("%.2f uT/mm",value*1e6);
    if(value>=1e-9)return TextFormat("%.2f nT/mm",value*1e9);
    return TextFormat("%.2f pT/mm",value*1e12);
}
static void slice_axes(Rectangle r){
    for(int x=-30;x<=30;x+=10){
        Vector2 p=point(r,(float)x,0);fast_line((Vector2){p.x,r.y},(Vector2){p.x,r.y+r.height},1,Fade(ink,.10f));
        code(TextFormat("%d",x),p.x-10,r.y+r.height+9,16,muted);
    }
    for(int z=-20;z<=40;z+=10){
        Vector2 p=point(r,0,(float)z);fast_line((Vector2){r.x,p.y},(Vector2){r.x+r.width,p.y},1,Fade(ink,.10f));
        code(TextFormat("%d",z),r.x-35,p.y-9,16,muted);
    }
    fast_rect_lines(r,1,(Color){42,76,57,255});code("z / mm",20,87,16,muted);code("x / mm",r.x+r.width-56,r.y+r.height+29,16,muted);
    Vector2 a=point(r,-39,0),b=point(r,39,0);fast_line(a,b,2,Fade(mint,.55f));
    // The antenna wires intersect this section twice per turn. The disk is
    // a physical cross-section, not a field sheet or a second radiating source.
    const RfpParameters *p=rfp_parameters();
    for(int turn=0;turn<p->reader_turns;turn++){
        float radius=(p->reader_outer_m*.5-turn*p->reader_turn_pitch_m)*1000;
        for(int sign=-1;sign<=1;sign+=2)fast_circle(point(r,sign*radius,0),2.4f,(Color){245,113,83,255});
    }
    a=point(r,-12.7f,(float)p->tag_height_m*1000);b=point(r,12.7f,(float)p->tag_height_m*1000);
    fast_line(a,b,2.4f,gold);code("TAG",b.x+8,b.y-17,17,gold);
    code("PCB",r.x+8,point(r,0,0).y+8,17,mint);
}
/* secondary.rfid_field_bands (original 0; same pixels): with the colour table
 * (secondary.rfid_colour_table), a level below -2.725 has a table colour of exactly
 * (0,0,0,0) (opacity under half a level), and a fully transparent fragment leaves
 * the picture as it is. A pixel's field is the bilinear mix of the four samples
 * around it, never above the largest, so where those samples of every field
 * shown are below a level of -2.85 the pixel cannot change. The field is drawn
 * as the same quad (same interpolation, same pixels) under a scissor per band of
 * rows, cut to the columns of cells that can show colour, with a cell and two
 * pixels to spare, widened to groups of four cells; bands with the same columns
 * are one draw (the total field, nearly everywhere, stays one draw). The
 * shader's sample wrap at the plot's edges is followed. */
#define FIELD_BANDS 12
static void draw_field_bands(Rectangle plot,Shader used,bool total,bool delta){
    static bool above[SZ][SX],lit[SZ+1][SX+1]; /* lit[cj+1][ci+1]: cell ci..ci+1, cj..cj+1 (wrapped) */
    const float floor_level=powf(10,-2.85f),t_total=total_top*floor_level,t_delta=delta_top*floor_level;
    for(int z=0;z<SZ;z++)for(int x=0;x<SX;x++){
        const float *p=&pixels[(z*SX+x)*4];
        above[z][x]=(total&&!(p[0]<t_total))||(delta&&!(p[1]<t_delta)); /* NaN counts as shown */
    }
    for(int cj=-1;cj<SZ;cj++)for(int ci=-1;ci<SX;ci++){
        int z0=(cj+SZ)%SZ,z1=(cj+1)%SZ,x0=(ci+SX)%SX,x1=(ci+1)%SX;
        lit[cj+1][ci+1]=above[z0][x0]||above[z0][x1]||above[z1][x0]||above[z1][x1];
    }
    int colour_loc=GetShaderLocation(used,"colourTable");
    int y0=(int)floorf(plot.y),y1=(int)ceilf(plot.y+plot.height),xl=(int)floorf(plot.x),xr=(int)ceilf(plot.x+plot.width);
    float cell_w=plot.width/SX;
    int run_x0=0,run_x1=0,run_q0=0,run_q1=0; /* consecutive bands of the same columns: one draw */
    for(int b=0;b<=FIELD_BANDS;b++){
        int x0=0,x1=0,q0=0,q1=0;
        if(b<FIELD_BANDS){
            q0=y0+(y1-y0)*b/FIELD_BANDS;q1=y0+(y1-y0)*(b+1)/FIELD_BANDS;
            /* st.y = v*SZ-0.5 with v = 1 at the plot's top, 0 at its bottom */
            float st_top=(1-(q0+.5f-plot.y)/plot.height)*SZ-.5f,st_bottom=(1-(q1-.5f-plot.y)/plot.height)*SZ-.5f;
            int cj_lo=(int)floorf(st_bottom)-1,cj_hi=(int)floorf(st_top)+1;
            if(cj_lo<-1)cj_lo=-1;if(cj_hi>SZ-1)cj_hi=SZ-1;
            int ci_lo=SX,ci_hi=-2;
            for(int cj=cj_lo;cj<=cj_hi;cj++)for(int ci=-1;ci<SX;ci++)if(lit[cj+1][ci+1]){if(ci<ci_lo)ci_lo=ci;if(ci>ci_hi)ci_hi=ci;}
            if(q1>q0&&ci_hi>=ci_lo){
                /* whole groups of 4 cells, so neighbouring bands share their columns more often */
                ci_lo=(int)floorf((ci_lo+1)/4.f)*4-1;ci_hi=(int)ceilf((ci_hi+2)/4.f)*4-2;
                /* pixels of cell ci: st.x = (p+0.5-plot.x)/cell_w-0.5 in [ci,ci+1) */
                x0=(int)floorf(plot.x+(ci_lo-1+.5f)*cell_w)-2;x1=(int)ceilf(plot.x+(ci_hi+2+.5f)*cell_w)+2;
                if(x0<xl)x0=xl;if(x1>xr)x1=xr;
            }
            if(x1<=x0)x0=x1=0;
        }
        if(x0==run_x0&&x1==run_x1&&x1>x0&&q0==run_q1){run_q1=q1;continue;}
        if(run_x1>run_x0){
            BeginScissorMode(run_x0,run_q0,run_x1-run_x0,run_q1-run_q0);
            SetShaderValueTexture(used,colour_loc,colour_table);
            DrawTexturePro(slice,(Rectangle){0,0,SX,-SZ},plot,(Vector2){0,0},0,WHITE);
            EndScissorMode();
        }
        run_x0=x0;run_x1=x1;run_q0=q0;run_q1=q1;
    }
}
/* LAB_FRAME_TIMING set: where the RF view's render-thread CPU goes, every 300 frames. */
static double cpu_now(void){struct timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return (double)t.tv_sec+t.tv_nsec*1e-9;}
static struct { bool checked,on; double field,picture,graphs,sampling_start; int frames; } sections;
static void sections_report(void){
    if(++sections.frames<300)return;
    double sampling=rfid_diagnostics_sampling_seconds()-sections.sampling_start;
    printf("RFID sections (ms a frame, render thread): field upload %.2f / slice, axes, arrows, legend %.2f / graphs %.2f (model sampling %.2f)\n",
        1000*sections.field/sections.frames,1000*sections.picture/sections.frames,1000*sections.graphs/sections.frames,1000*sampling/sections.frames);
    fflush(stdout);sections.field=sections.picture=sections.graphs=0;sections.frames=0;sections.sampling_start=rfid_diagnostics_sampling_seconds();
}
/* The field shader's uniforms for this frame (every variant has the same ones). */
static void set_uniforms(Shader used){
    SetShaderValue(used,GetShaderLocation(used,"totalTop"),&total_top,SHADER_UNIFORM_FLOAT);
    SetShaderValue(used,GetShaderLocation(used,"deltaTop"),&delta_top,SHADER_UNIFORM_FLOAT);
    SetShaderValue(used,GetShaderLocation(used,"loadBlend"),&load_blend,SHADER_UNIFORM_FLOAT);
    if(legacy_gl){const float grid[2]={SX,SZ};SetShaderValue(used,GetShaderLocation(used,"gridSize"),grid,SHADER_UNIFORM_VEC2);}
}
void rfid_secondary_draw(float wall_time,int width,int height,double playback){
    (void)width;(void)height;ClearBackground(bg);
    if(!ready){text("RFID companion could not initialize.",24,80,26,gold);return;}
    if(!sections.checked){const char *t=getenv("LAB_FRAME_TIMING");sections.on=t&&*t&&strcmp(t,"0");sections.checked=true;}
    double t0=sections.on?cpu_now():0;
    RfpTime time=rfp_timeline(wall_time);load_blend=(float)rfp_load_view_blend(wall_time);
    shown=choose_slice(wall_time,playback);
    if(shown)upload_slice(shown);
    double t1=sections.on?cpu_now():0;
    delta_top=(float)(fmax(delta_reference,1e-12)*.3);
    fast_lines_begin(); /* the header, in bulk (fast_lines.h) */
    code("ECE453 / RFID FIELD",20,15,21,mint);
    text("Centre slice",20,49,28,ink);code("y = 0 mm",210,57,19,muted);
    const char *mode=load_blend<=0?"TOTAL FIELD":load_blend>=1?"LOAD DIFFERENCE":"VIEW CROSSFADE";
    code(mode,380,57,18,load_blend>0?cyan:mint);
    if(time.physical_s<1e-6)code(TextFormat("%.3f ns",time.physical_s*1e9),638,22,22,ink);
    else code(TextFormat("%.6f ms",time.physical_s*1e3),638,22,22,ink);
    fast_lines_end();
    Rectangle plot={58,111,548,548*74.f/78};
    Shader used=shader;bool single=legacy_gl&&(load_blend==0||load_blend==1)&&lab_quality("secondary.rfid_single_field",0)>.5f;
    if(single){
        Shader one=single_field[load_blend==1];
        if(one.id&&one.id!=rlGetShaderIdDefault())used=one;
    }
    bool table=false;
    if(legacy_gl&&colour_table.id&&lab_quality("secondary.rfid_colour_table",0)>.5f){
        int which=single?(load_blend==1?2:1):0;Shader t=table_field[which];
        if(lab_quality("secondary.rfid_fast_decode",0)>.5f&&table_fast[which].id&&table_fast[which].id!=rlGetShaderIdDefault())t=table_fast[which];
        if(t.id&&t.id!=rlGetShaderIdDefault()){used=t;table=true;}
    }
    set_uniforms(used);
    /* secondary.test_no_slice: measurement only (never set in a settings file): the field is not drawn. */
    if(lab_quality("secondary.test_no_slice",0)<=.5f){
        BeginShaderMode(used);
        if(table&&shown&&lab_quality("secondary.rfid_field_bands",0)>.5f)draw_field_bands(plot,used,load_blend<1,load_blend>0);
        else{
            if(table)SetShaderValueTexture(used,GetShaderLocation(used,"colourTable"),colour_table);
            DrawTexturePro(slice,(Rectangle){0,0,SX,-SZ},plot,(Vector2){0,0},0,WHITE);
        }
        EndShaderMode();
    }
    fast_lines_begin(); /* axes, arrows, legend and labels in bulk (fast_lines.h) */
    slice_axes(plot);arrows(plot);
    code("Spatial slope |grad |B||",24,689,21,mint);
    /* The legend's 256 colours never change: worked out once by the same code. */
    static Color legend[256];static bool legend_ready;
    if(!legend_ready){
        for(int i=0;i<256;i++){
            float level=-3+3.f*i/255,hue=level*.48f+.62f;hue-=floorf(hue);
            Color color=ColorFromHSV(hue*360,1,1);float contour=.62f+.38f*cosf(level*12.5663706f);
            color.r=(unsigned char)((color.r*.88f+30.6f)*(.58f+.42f*contour));
            color.g=(unsigned char)((color.g*.88f+30.6f)*(.58f+.42f*contour));
            color.b=(unsigned char)((color.b*.88f+30.6f)*(.58f+.42f*contour));
            legend[i]=color;
        }
        legend_ready=true;
    }
    for(int i=0;i<256;i++)fast_rect_int(24+i,719,1,14,legend[i]);
    code("0.001x",24,737,14,muted);code("1x",260,737,14,muted);
    code(gradient_unit(load_blend>.5?delta_top:total_top),304,716,18,ink);
    code("Arrows: total B",388,745,15,muted);
    fast_lines_end();
    time.physical_rate*=fmax(playback,0);
    double t2=sections.on?cpu_now():0;
    rfid_diagnostics_graphs(&time,&protocol,(Rectangle){638,64,370,684});
    if(sections.on){
        double t3=cpu_now();sections.field+=t1-t0;sections.picture+=t2-t1;sections.graphs+=t3-t2;sections_report();
        /* The view's first frame after a pause of more than half a second (its entry): on its own line. */
        static double last_drawn=-1;double now=GetTime();
        if(last_drawn<0||now-last_drawn>.5){printf("RFID entry frame (ms, render thread): field upload %.2f / slice, axes, arrows, legend %.2f / graphs %.2f\n",1000*(t1-t0),1000*(t2-t1),1000*(t3-t2));fflush(stdout);}
        last_drawn=now;
    }
}
/* Start-up, off screen (secondary_rfid.h): the view once as if linked, so choose_slice waits and no
 * field model starts, then every shader variant the knobs can pick on a 2 x 2 quad of its own, with the
 * textures it samples, so the GPU has compiled each before a take-over needs it. Nothing is kept: the
 * link flag and the stream's clock are put back, and no section was uploaded. */
void rfid_secondary_warm(int width,int height){
    if(!ready)return;
    bool was_linked=linked;
    linked=true;
    rfid_secondary_draw(8,width,height,0);
    const Shader variants[9]={shader,single_field[0],single_field[1],table_field[0],table_field[1],table_field[2],
                              table_fast[0],table_fast[1],table_fast[2]};
    for(int i=0;i<9;i++){
        Shader s=variants[i];
        if(!s.id||s.id==rlGetShaderIdDefault())continue; /* not made on this OpenGL (3.3: only the first) */
        BeginShaderMode(s);
        set_uniforms(s);
        if(i>=3)SetShaderValueTexture(s,GetShaderLocation(s,"colourTable"),colour_table);
        DrawTexturePro(slice,(Rectangle){0,0,SX,-SZ},(Rectangle){(float)(2*i),0,2,2},(Vector2){0,0},0,WHITE);
        EndShaderMode();
    }
    linked=was_linked;unfed_since=-1;
}
void rfid_secondary_close(void){
    if(slice.id)UnloadTexture(slice);if(shader.id&&shader.id!=rlGetShaderIdDefault())UnloadShader(shader);
    for(int k=0;k<2;k++){if(single_field[k].id&&single_field[k].id!=rlGetShaderIdDefault())UnloadShader(single_field[k]);single_field[k]=(Shader){0};}
    for(int k=0;k<3;k++){if(table_field[k].id&&table_field[k].id!=rlGetShaderIdDefault())UnloadShader(table_field[k]);table_field[k]=(Shader){0};}
    for(int k=0;k<3;k++){if(table_fast[k].id&&table_fast[k].id!=rlGetShaderIdDefault())UnloadShader(table_fast[k]);table_fast[k]=(Shader){0};}
    if(colour_table.id)UnloadTexture(colour_table);colour_table=(Texture2D){0};
    rfid_slice_close();free(pixels);free(encoded);pixels=NULL;encoded=NULL;shown=uploaded_from=NULL;ready=false;
}

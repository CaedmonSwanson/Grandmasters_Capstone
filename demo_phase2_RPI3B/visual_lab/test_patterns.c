/* Colour tests on both CRTs: see test_patterns.h. Drawn as the earlier demo's
 * crt_test.c drew them (~/Desktop/ece453_demo_pi5/chess_engine/demo/pi5): a level L
 * is the colour L<<2 (the low bits zero), which the board's table without curves
 * turns into level L on the DAC's six pins. */
#include "test_patterns.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const names[LAB_TEST_KINDS]={"off","solid","ramp","sweep","bars"};
static const char *const titles[LAB_TEST_KINDS]={"NO TEST","SOLID COLOR","COLOR RAMP","DAC SWEEP","COLOR BARS"};
static const char *const channel_names[4]={"RED","GREEN","BLUE","ALL (GRAY)"};

static bool valid_kind(int kind){return kind>LAB_TEST_NONE&&kind<LAB_TEST_KINDS;}
static int level63(int v){return v<0?0:v>63?63:v;}
const char *lab_test_name(int kind){return kind>=0&&kind<LAB_TEST_KINDS?names[kind]:names[LAB_TEST_NONE];}
const char *lab_test_title(int kind){return kind>=0&&kind<LAB_TEST_KINDS?titles[kind]:titles[LAB_TEST_NONE];}

void lab_test_format(const LabTest *t,char *out,size_t size){
    if(!out||!size)return;
    if(!t||!valid_kind(t->kind)){snprintf(out,size,"%s",names[LAB_TEST_NONE]);return;}
    snprintf(out,size,"%s %d %d %d %d",names[t->kind],t->channel,t->level[0],t->level[1],t->level[2]);
}

/* One whitespace-separated token: the next one starts at *s (after any spaces), ends at a space or the end. */
static bool token(const char **s,char *out,size_t size){
    const char *p=*s;while(*p==' '||*p=='\t')p++;
    size_t n=strcspn(p," \t\r\n");
    if(!n||n>=size)return false;
    memcpy(out,p,n);out[n]=0;*s=p+n;return true;
}
static bool integer(const char **s,long lo,long hi,int *out){
    char word[24];if(!token(s,word,sizeof(word)))return false;
    char *end=NULL;errno=0;long v=strtol(word,&end,10);
    if(errno||end==word||*end||v<lo||v>hi)return false;
    *out=(int)v;return true;
}
static bool only_space(const char *s){while(*s==' '||*s=='\t'||*s=='\r'||*s=='\n')s++;return !*s;}

bool lab_test_parse(const char *text,LabTest *t){
    if(!text||!t)return false;
    const char *s=text;char name[16];
    if(!token(&s,name,sizeof(name)))return false;
    int kind=-1;for(int k=0;k<LAB_TEST_KINDS;k++)if(!strcmp(name,names[k]))kind=k;
    if(kind<0)return false;
    if(kind==LAB_TEST_NONE){
        if(!only_space(s))return false;
        LabTest none={.kind=LAB_TEST_NONE,.channel=LAB_TEST_CYCLE};*t=none;return true;
    }
    LabTest parsed={.kind=kind};
    if(!integer(&s,LAB_TEST_CYCLE,LAB_TEST_ALL,&parsed.channel))return false;
    for(int c=0;c<3;c++)if(!integer(&s,0,63,&parsed.level[c]))return false;
    if(!only_space(s))return false;
    *t=parsed;return true;
}

int lab_test_phase(const LabTest *t,double elapsed){
    if(t&&t->channel>=LAB_TEST_RED&&t->channel<=LAB_TEST_ALL)return t->channel;
    if(!isfinite(elapsed)||elapsed<0)elapsed=0;
    return (int)fmod(floor(elapsed/LAB_TEST_HOLD_SECONDS),4.0);
}

void lab_test_describe(const LabTest *t,double elapsed,char *out,size_t size){
    if(!out||!size)return;
    if(!t||!valid_kind(t->kind)){snprintf(out,size,"%s",titles[LAB_TEST_NONE]);return;}
    if(t->kind==LAB_TEST_SOLID)snprintf(out,size,"%s %d,%d,%d",titles[t->kind],t->level[0],t->level[1],t->level[2]);
    else if(t->kind==LAB_TEST_RAMP||t->kind==LAB_TEST_SWEEP)
        snprintf(out,size,"%s %s, %s%s",titles[t->kind],t->kind==LAB_TEST_RAMP?"0..63":"0,1,0,2..0,63",
            channel_names[lab_test_phase(t,elapsed)],t->channel==LAB_TEST_CYCLE?" (CYCLING)":"");
    else snprintf(out,size,"%s",titles[t->kind]);
}

/* The level of physical column x: RAMP 0,1,2,...,63 repeating; SWEEP 0,1,0,2,...,0,63
 * repeating every 126 columns (a zero between levels, for probing the DAC). */
static int column_level(int kind,int x){
    if(x<0)return 0;
    if(kind==LAB_TEST_SWEEP)return (x%2)?((x/2)%63)+1:0;
    return x%64;
}
#ifdef LAB_TEST_PATTERNS_TEST
int lab_test_column_level(int kind,int x){return column_level(kind,x);}
#endif

/* RAMP and SWEEP: one row of levels, one texel per column, stretched over the height with
 * point sampling (each pixel takes exactly its column's texel). Remade only when the test,
 * the channel shown or the width changes. */
static struct {Texture2D texture;int kind,phase,width;} strip;
static void draw_columns(const LabTest *t,double elapsed,int width,int height){
    int phase=lab_test_phase(t,elapsed);
    if(!strip.texture.id||strip.kind!=t->kind||strip.phase!=phase||strip.width!=width){
        Color *pixels=malloc(sizeof(Color)*(size_t)width);if(!pixels)return;
        for(int x=0;x<width;x++){
            unsigned char v=(unsigned char)(column_level(t->kind,x)<<2);
            pixels[x]=(Color){phase==LAB_TEST_RED||phase==LAB_TEST_ALL?v:0,phase==LAB_TEST_GREEN||phase==LAB_TEST_ALL?v:0,
                              phase==LAB_TEST_BLUE||phase==LAB_TEST_ALL?v:0,255};
        }
        if(strip.texture.id&&strip.width==width)UpdateTexture(strip.texture,pixels);
        else{
            if(strip.texture.id)UnloadTexture(strip.texture);
            Image row={.data=pixels,.width=width,.height=1,.mipmaps=1,.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
            strip.texture=LoadTextureFromImage(row);
            SetTextureFilter(strip.texture,TEXTURE_FILTER_POINT);SetTextureWrap(strip.texture,TEXTURE_WRAP_CLAMP);
        }
        free(pixels);
        strip.kind=t->kind;strip.phase=phase;strip.width=width;
    }
    if(strip.texture.id)DrawTexturePro(strip.texture,(Rectangle){0,0,(float)width,1},(Rectangle){0,0,(float)width,(float)height},(Vector2){0,0},0,WHITE);
}

/* BARS: crt_test.c's 640 x 480 picture scaled to the display. */
static void draw_bars(double elapsed,int width,int height){
    const Color bars[8]={{255,255,255,255},{255,255,0,255},{0,255,255,255},{0,255,0,255},
                         {255,0,255,255},{255,0,0,255},{0,0,255,255},{0,0,0,255}};
    const Color green={80,230,130,255};
    float sx=width/640.0f,sy=height/480.0f,s=fminf(sx,sy);
    int line=(int)fmaxf(1,floorf(s)); /* 1 px at 640 x 480 */
    #define Y(v) ((int)lroundf((v)*sy))
    #define X(v) ((int)lroundf((v)*sx))
    ClearBackground(BLACK);
    for(int i=0;i<8;i++){int x0=i*width/8,x1=(i+1)*width/8;DrawRectangle(x0,Y(38),x1-x0,Y(208)-Y(38),bars[i]);}
    for(int i=0;i<64;i++){
        int x0=i*width/64,x1=(i+1)*width/64;unsigned char v=(unsigned char)(i<<2);
        DrawRectangle(x0,Y(222),x1-x0,Y(272)-Y(222),(Color){v,v,v,255});
    }
    for(int x=0;x<=640;x+=40)DrawRectangle(X(x),Y(292),line,Y(440)-Y(292)+line,DARKGREEN);
    for(int y=292;y<=440;y+=37)DrawRectangle(0,Y(y),width,line,DARKGREEN);
    DrawRectangleLinesEx((Rectangle){(float)X(1),(float)Y(1),(float)(X(639)-X(1)),(float)(Y(479)-Y(1))},(float)line,green);
    DrawText("ECE453 / DPI + RESISTOR DAC",X(12),Y(10),(int)lroundf(20*s),green);
    double travel=fmod(fmax(0,elapsed)*60,600); /* crt_test moved its dot a pixel a frame at 60 frames a second */
    DrawCircle(X(20+travel),Y(367),7*s,green);
    DrawText("64 LEVELS / BORDER / MOTION / ESC TO END",X(12),Y(452),(int)lroundf(17*s),green);
    #undef X
    #undef Y
}

void lab_test_draw(const LabTest *t,double elapsed,int width,int height){
    if(width<=0||height<=0)return;
    if(!t||!valid_kind(t->kind)){ClearBackground(BLACK);return;}
    if(t->kind==LAB_TEST_SOLID)
        ClearBackground((Color){(unsigned char)(level63(t->level[0])<<2),(unsigned char)(level63(t->level[1])<<2),(unsigned char)(level63(t->level[2])<<2),255});
    else if(t->kind==LAB_TEST_RAMP||t->kind==LAB_TEST_SWEEP){ClearBackground(BLACK);draw_columns(t,elapsed,width,height);}
    else draw_bars(elapsed,width,height);
}

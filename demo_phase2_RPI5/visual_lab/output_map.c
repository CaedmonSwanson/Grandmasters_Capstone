#include "output_map.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *lab_board_name(int board){return board==LAB_BOARD_REVERSED?"reversed":"corrected";}
int lab_board_parse(const char *text){
    if(!text)return -1;
    while(*text==' '||*text=='\t')text++;
    if(!strncmp(text,"corrected",9))return LAB_BOARD_CORRECTED;
    if(!strncmp(text,"reversed",8))return LAB_BOARD_REVERSED;
    return -1;
}
unsigned lab_reverse6(unsigned n){unsigned r=0;for(int b=0;b<6;b++)if(n&(1u<<b))r|=1u<<(5-b);return r;}

static const char *const seg_names[LAB_SEG_COUNT]={"smooth","linear","ease","quad","bezier","step","wave","bounce"};
const char *lab_seg_name(int m){return m>=0&&m<LAB_SEG_COUNT?seg_names[m]:seg_names[0];}
int lab_seg_parse(const char *t){for(int i=0;t&&i<LAB_SEG_COUNT;i++)if(!strcmp(t,seg_names[i]))return i;return -1;}

static float clamp01(float v){return v<0?0:v>1?1:v;}
static float clampf(float v,float lo,float hi){return v<lo?lo:v>hi?hi:v;}

void lab_curve_identity(LabCurve *c){
    memset(c,0,sizeof(*c));c->count=2;
    c->p[0]=(LabCurvePoint){.x=0,.y=0,.in=LAB_SEG_SMOOTH,.out=LAB_SEG_SMOOTH};
    c->p[1]=(LabCurvePoint){.x=1,.y=1,.in=LAB_SEG_SMOOTH,.out=LAB_SEG_SMOOTH};
}
void lab_curves_identity(LabCurves *c){for(int i=0;i<LAB_CURVE_COUNT;i++)lab_curve_identity(&c->c[i]);}

void lab_curve_sanitize(LabCurve *c){
    if(c->count<2||c->count>LAB_CURVE_MAX_POINTS){lab_curve_identity(c);return;}
    int n=0;
    for(int i=0;i<c->count;i++){
        LabCurvePoint p=c->p[i];
        if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.in_dx)||!isfinite(p.in_dy)||!isfinite(p.out_dx)||!isfinite(p.out_dy))continue;
        p.x=clamp01(p.x);p.y=clamp01(p.y);
        if(p.in>=LAB_SEG_COUNT)p.in=LAB_SEG_SMOOTH;
        if(p.out>=LAB_SEG_COUNT)p.out=LAB_SEG_SMOOTH;
        p.in_dx=clampf(p.in_dx,-1,0);p.out_dx=clampf(p.out_dx,0,1);
        p.in_dy=clampf(p.in_dy,-4,4);p.out_dy=clampf(p.out_dy,-4,4);
        c->p[n++]=p;
    }
    for(int i=1;i<n;i++){LabCurvePoint p=c->p[i];int j=i;while(j>0&&c->p[j-1].x>p.x){c->p[j]=c->p[j-1];j--;}c->p[j]=p;}
    if(n<2){lab_curve_identity(c);return;}
    /* Points closer than one input step to the one before them go (never the first or the
     * last). The tolerance keeps points the editor placed exactly one step apart. */
    const float gap=LAB_CURVE_MIN_GAP*.99f;
    int kept=1;
    for(int i=1;i<n-1;i++)if(c->p[i].x-c->p[kept-1].x>=gap&&c->p[n-1].x-c->p[i].x>=gap)c->p[kept++]=c->p[i];
    c->p[kept++]=c->p[n-1];c->count=kept;
}

static float smooth_slope(const LabCurve *c,int i){
    const LabCurvePoint *p=c->p;int n=c->count;
    if(i<=0)return (p[1].y-p[0].y)/fmaxf(p[1].x-p[0].x,1e-6f);
    if(i>=n-1)return (p[n-1].y-p[n-2].y)/fmaxf(p[n-1].x-p[n-2].x,1e-6f);
    return (p[i+1].y-p[i-1].y)/fmaxf(p[i+1].x-p[i-1].x,1e-6f);
}
/* The handle of point i's side (out: towards i+1, in: towards i-1), relative to the point. */
static void side_handle(const LabCurve *c,int i,bool out,int mode,float *dx,float *dy){
    int other=out?i+1:i-1;
    if(i<0||i>=c->count||other<0||other>=c->count){*dx=*dy=0;return;}
    const LabCurvePoint *p=&c->p[i],*q=&c->p[other];
    float w=fabsf(q->x-p->x),chord=(q->y-p->y)/((q->x-p->x)!=0?(q->x-p->x):1e-6f),m;
    if(mode==LAB_SEG_BEZIER){
        float hx=out?p->out_dx:p->in_dx,hy=out?p->out_dy:p->in_dy;
        if(out)hx=clampf(hx,0,w);else hx=clampf(hx,-w,0);
        *dx=hx;*dy=hy;return;
    }
    m=mode==LAB_SEG_SMOOTH?smooth_slope(c,i):mode==LAB_SEG_EASE?0:mode==LAB_SEG_QUAD?2*chord:chord;
    float s=out?1.0f:-1.0f;*dx=s*w/3;*dy=s*m*w/3;
}
void lab_curve_handle(const LabCurve *c,int index,bool out,float *dx,float *dy){
    if(index<0||index>=c->count){*dx=*dy=0;return;}
    side_handle(c,index,out,out?c->p[index].out:c->p[index].in,dx,dy);
}
void lab_curve_set_mode(LabCurve *c,int index,bool out,int mode){
    if(index<0||index>=c->count||mode<0||mode>=LAB_SEG_COUNT)return;
    LabCurvePoint *p=&c->p[index];
    if(mode==LAB_SEG_BEZIER&&(out?p->out:p->in)!=LAB_SEG_BEZIER){
        float dx,dy;side_handle(c,index,out,out?p->out:p->in,&dx,&dy);
        if(out){p->out_dx=dx;p->out_dy=dy;}else{p->in_dx=dx;p->in_dy=dy;}
    }
    if(out)p->out=(uint8_t)mode;else p->in=(uint8_t)mode;
}

static float bez(float a,float b,float c,float d,float t){float s=1-t;return s*s*s*a+3*s*s*t*b+3*s*t*t*c+t*t*t*d;}
static float bounce_out(float t){
    const float n1=7.5625f,d1=2.75f;
    if(t<1/d1)return n1*t*t;
    if(t<2/d1){t-=1.5f/d1;return n1*t*t+.75f;}
    if(t<2.5f/d1){t-=2.25f/d1;return n1*t*t+.9375f;}
    t-=2.625f/d1;return n1*t*t+.984375f;
}
static float segment(const LabCurve *c,int i,float x){
    const LabCurvePoint *a=&c->p[i],*b=&c->p[i+1];
    float w=b->x-a->x;if(w<=1e-9f)return b->y;
    float u=clamp01((x-a->x)/w),dy=b->y-a->y,y;
    int mo=a->out,mi=b->in;
    if(mo==LAB_SEG_STEP&&mi==LAB_SEG_STEP)return u<.5f?a->y:b->y;
    if(mo==LAB_SEG_STEP)return u<1?a->y:b->y;
    if(mi==LAB_SEG_STEP)return u>0?b->y:a->y;
    if(mo==LAB_SEG_BOUNCE&&mi==LAB_SEG_BOUNCE)y=a->y+dy*(u<.5f?(1-bounce_out(1-2*u))*.5f:(1+bounce_out(2*u-1))*.5f);
    else if(mi==LAB_SEG_BOUNCE)y=a->y+dy*bounce_out(u);
    else if(mo==LAB_SEG_BOUNCE)y=a->y+dy*(1-bounce_out(1-u));
    else{
        float adx,ady,bdx,bdy;side_handle(c,i,true,mo,&adx,&ady);side_handle(c,i+1,false,mi,&bdx,&bdy);
        if(mo!=LAB_SEG_BEZIER&&mi!=LAB_SEG_BEZIER)y=bez(a->y,a->y+ady,b->y+bdy,b->y,u); /* x(t) is linear: t = u */
        else{ /* x(t) is monotonic while each handle stays within the segment: bisection */
            float lo=0,hi=1,ax=a->x+adx,bx=b->x+bdx;
            for(int k=0;k<32;k++){float t=(lo+hi)*.5f;if(bez(a->x,ax,bx,b->x,t)<x)lo=t;else hi=t;}
            y=bez(a->y,a->y+ady,b->y+bdy,b->y,(lo+hi)*.5f);
        }
    }
    if(mo==LAB_SEG_WAVE||mi==LAB_SEG_WAVE){
        int cycles=(int)lroundf(w*12);if(cycles<1)cycles=1;
        float taper=(mo==LAB_SEG_WAVE?1-u:0)+(mi==LAB_SEG_WAVE?u:0);
        y+=.08f*sinf(6.2831853f*(float)cycles*u)*taper;
    }
    return y;
}
float lab_curve_eval(const LabCurve *c,float x){
    if(c->count<2)return clamp01(x);
    x=clamp01(x);
    int i=0;while(i<c->count-2&&x>c->p[i+1].x)i++;
    return clamp01(segment(c,i,x));
}
bool lab_curve_is_identity(const LabCurve *c){
    for(int v=0;v<256;v++)if((int)floorf(lab_curve_eval(c,v/255.0f)*255+.5f)!=v)return false;
    return true;
}
bool lab_curves_is_identity(const LabCurves *c){
    for(int i=0;i<LAB_CURVE_COUNT;i++)if(!lab_curve_is_identity(&c->c[i]))return false;
    return true;
}
bool lab_curves_equal(const LabCurves *a,const LabCurves *b){
    for(int i=0;i<LAB_CURVE_COUNT;i++){
        if(a->c[i].count!=b->c[i].count)return false;
        for(int k=0;k<a->c[i].count;k++){
            const LabCurvePoint *p=&a->c[i].p[k],*q=&b->c[i].p[k];
            if(p->x!=q->x||p->y!=q->y||p->in!=q->in||p->out!=q->out||p->in_dx!=q->in_dx||p->in_dy!=q->in_dy||p->out_dx!=q->out_dx||p->out_dy!=q->out_dy)return false;
        }
    }
    return true;
}
/* The x nearest the wanted one that keeps a step (with a little to spare, so the
 * sanitizer and the text form keep it) from every point but `skip` (-1: from all);
 * -1 when there is no such place. */
static float free_x(const LabCurve *c,int skip,float x){
    const float gap=LAB_CURVE_MIN_GAP*1.02f;
    float candidate[2*LAB_CURVE_MAX_POINTS+3];int n=0;
    candidate[n++]=x;candidate[n++]=0;candidate[n++]=1;
    for(int i=0;i<c->count;i++)if(i!=skip){candidate[n++]=c->p[i].x-gap;candidate[n++]=c->p[i].x+gap;}
    float best=-1,best_d=1e9f;
    for(int k=0;k<n;k++){
        float v=candidate[k];if(v<0||v>1)continue;
        bool ok=true;for(int i=0;ok&&i<c->count;i++)if(i!=skip&&fabsf(c->p[i].x-v)<gap*.999f)ok=false;
        if(ok&&fabsf(v-x)<best_d){best_d=fabsf(v-x);best=v;}
    }
    return best;
}
int lab_curve_insert(LabCurve *c,float x,float y){
    if(c->count>=LAB_CURVE_MAX_POINTS)return -1;
    x=free_x(c,-1,clamp01(x));if(x<0)return -1;
    int i=0;while(i<c->count&&c->p[i].x<x)i++;
    memmove(&c->p[i+1],&c->p[i],sizeof(c->p[0])*(size_t)(c->count-i));
    c->p[i]=(LabCurvePoint){.x=x,.y=clamp01(y),.in=LAB_SEG_SMOOTH,.out=LAB_SEG_SMOOTH};
    c->count++;return i;
}
bool lab_curve_remove(LabCurve *c,int index){
    if(index<0||index>=c->count||c->count<=2)return false;
    memmove(&c->p[index],&c->p[index+1],sizeof(c->p[0])*(size_t)(c->count-index-1));
    c->count--;return true;
}
int lab_curve_drag(LabCurve *c,int index,float x,float y){
    if(index<0||index>=c->count)return -1;
    LabCurvePoint p=c->p[index];float fx=free_x(c,index,clamp01(x));if(fx>=0)p.x=fx;p.y=clamp01(y);
    memmove(&c->p[index],&c->p[index+1],sizeof(c->p[0])*(size_t)(c->count-index-1));c->count--;
    int i=0;while(i<c->count&&c->p[i].x<p.x)i++;
    memmove(&c->p[i+1],&c->p[i],sizeof(c->p[0])*(size_t)(c->count-i));
    c->p[i]=p;c->count++;
    return i;
}
void lab_curve_move(LabCurve *c,int index,float x,float y){lab_curve_drag(c,index,x,y);}

int lab_output_value(const LabCurves *k,int channel,int value){
    if(channel<0||channel>2||value<0||value>255)return 0;
    float m=lab_curve_eval(&k->c[LAB_CURVE_MASTER],value/255.0f);
    int out=(int)floorf(lab_curve_eval(&k->c[LAB_CURVE_RED+channel],m)*255+.5f);
    return out<0?0:out>255?255:out;
}
void lab_output_codes(const LabCurves *curves,int board,uint8_t codes[3][256]){
    bool identity=!curves||lab_curves_is_identity(curves);
    for(int ch=0;ch<3;ch++)for(int v=0;v<256;v++){
        unsigned code=(unsigned)(identity?v:lab_output_value(curves,ch,v))>>2;
        codes[ch][v]=(uint8_t)(board==LAB_BOARD_REVERSED?lab_reverse6(code):code);
    }
}

static const char *const curve_names[LAB_CURVE_COUNT]={"master","red","green","blue"};
size_t lab_curves_format(const LabCurves *k,char *out,size_t size,bool one_line){
    size_t used=0;if(size)out[0]=0;
    for(int i=0;i<LAB_CURVE_COUNT;i++){
        int n=snprintf(out+used,used<size?size-used:0,"%s%s",i?(one_line?";":"\n"):"",curve_names[i]);
        used+=n>0?(size_t)n:0;
        for(int k2=0;k2<k->c[i].count;k2++){
            const LabCurvePoint *p=&k->c[i].p[k2];
            n=snprintf(out+used,used<size?size-used:0," %.5f:%.5f:%s:%s",p->x,p->y,lab_seg_name(p->in),lab_seg_name(p->out));used+=n>0?(size_t)n:0;
            if(p->in==LAB_SEG_BEZIER||p->out==LAB_SEG_BEZIER){
                n=snprintf(out+used,used<size?size-used:0,":%.4f:%.4f:%.4f:%.4f",p->in_dx,p->in_dy,p->out_dx,p->out_dy);used+=n>0?(size_t)n:0;
            }
        }
    }
    if(!one_line){int n=snprintf(out+used,used<size?size-used:0,"\n");used+=n>0?(size_t)n:0;}
    return used<size?used:0;
}
bool lab_curves_parse(const char *text,LabCurves *k){
    LabCurves parsed;lab_curves_identity(&parsed);
    if(!text)return false;
    const char *line=text;bool any=false;
    while(*line){
        size_t len=strcspn(line,"\n;");
        char buffer[2048];size_t take=len<sizeof(buffer)-1?len:sizeof(buffer)-1;memcpy(buffer,line,take);buffer[take]=0;
        line+=len;if(*line)line++;
        char *save=NULL,*token=strtok_r(buffer," \t\r",&save);
        if(!token||token[0]=='#')continue;
        int which=-1;for(int i=0;i<LAB_CURVE_COUNT;i++)if(!strcmp(token,curve_names[i]))which=i;
        if(which<0)continue;
        LabCurve c={0};
        while((token=strtok_r(NULL," \t\r",&save))&&c.count<LAB_CURVE_MAX_POINTS){
            LabCurvePoint p={0};char in[16]={0},out[16]={0};int used=0;
            if(sscanf(token,"%f:%f:%15[a-z]:%15[a-z]%n",&p.x,&p.y,in,out,&used)<4)continue;
            int mi=lab_seg_parse(in),mo=lab_seg_parse(out);p.in=(uint8_t)(mi<0?0:mi);p.out=(uint8_t)(mo<0?0:mo);
            if(token[used]==':')sscanf(token+used+1,"%f:%f:%f:%f",&p.in_dx,&p.in_dy,&p.out_dx,&p.out_dy);
            c.p[c.count++]=p;
        }
        lab_curve_sanitize(&c);parsed.c[which]=c;any=true;
    }
    if(any)*k=parsed;
    return any;
}

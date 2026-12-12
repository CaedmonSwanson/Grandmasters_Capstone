#include "schematic.h"
#include "../display.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct {char type; float p[8]; char *text;} Primitive;
static struct {
    char names[32][160],files[32][256],board[64];
    int sheets,current,count,capacity;
    Primitive *items;
    float width,height;
    Rectangle content;  /* the box around what the sheet draws (sch_view_fit_content) */
    Camera2D camera;
    bool fit;
    char error[160];
} sch;

/* secondary.schematic_cache (original 0): the sheet's lines, boxes and labels
 * are drawn into a texture the size of the canvas, with the very same
 * projection, camera, clip and calls the canvas pass would use, whenever the
 * sheet, the camera or the viewport changes. Every frame then copies the
 * content rectangle from it 1:1 with blending off, so colour and alpha arrive
 * exactly as drawn: the same pixels for one textured quad. */
static struct { RenderTexture2D target; bool valid; unsigned sheet; Camera2D camera; Rectangle c; unsigned font; } cache;
static unsigned sheet_generation; /* moves on whenever the loaded primitives change */
static char *copy_text(const char *text){size_t n=strlen(text)+1;char *p=malloc(n);if(p)memcpy(p,text,n);return p;}
static void clear_items(void){for(int i=0;i<sch.count;i++)free(sch.items[i].text);free(sch.items);sch.items=NULL;sch.count=sch.capacity=0;sheet_generation++;}
void sch_close(void){clear_items();memset(&sch,0,sizeof(sch));cache.valid=false;}

static bool load_sheet(int index){
    if(index<0 || index>=sch.sheets)return false;
    clear_items(); sch.current=index;sch.fit=true;sch.width=1500;sch.height=950;
    FILE *f=fopen(sch.files[index],"r");
    if(!f){snprintf(sch.error,sizeof(sch.error),"Schematic asset missing. Run make pcb_assets.");return false;}
    char line[8192]; int version;
    if(!fgets(line,sizeof(line),f)||sscanf(line,"SCHVIZ %d %f %f",&version,&sch.width,&sch.height)!=3 || version!=1){fclose(f);return false;}
    while(fgets(line,sizeof(line),f)){
        Primitive p={.type=line[0]};
        int n=0;
        if(p.type=='L')n=sscanf(line+1,"%f %f %f %f %f %f",p.p,p.p+1,p.p+2,p.p+3,p.p+4,p.p+5);
        else if(p.type=='R')n=sscanf(line+1,"%f %f %f %f %f %f %f",p.p,p.p+1,p.p+2,p.p+3,p.p+4,p.p+5,p.p+6);
        else if(p.type=='E')n=sscanf(line+1,"%f %f %f %f %f",p.p,p.p+1,p.p+2,p.p+3,p.p+4);
        else if(p.type=='T'){
            n=sscanf(line+1,"%f %f %f %f %f %f",p.p,p.p+1,p.p+2,p.p+3,p.p+4,p.p+5);
            char *t=strchr(line,'\t');if(t){t++;t[strcspn(t,"\r\n")]=0;p.text=copy_text(t);}
        }
        if(n<5){free(p.text);continue;}
        if(sch.count==sch.capacity){int cap=sch.capacity?sch.capacity*2:1024;Primitive *items=realloc(sch.items,(size_t)cap*sizeof(*items));if(!items){free(p.text);break;}sch.items=items;sch.capacity=cap;}
        sch.items[sch.count++]=p;
    }
    fclose(f);sch.error[0]=0;sheet_generation++;
    /* The drawn content's box, from the primitives' own coordinates. A text's box is estimated
     * without a font (half its size a character), placed by its alignment and turned by its angle. */
    float x0=sch.width,y0=sch.height,x1=0,y1=0;
    for(int i=0;i<sch.count;i++){
        const Primitive *p=&sch.items[i];const float *v=p->p;
        Vector2 corner[4]={{v[0],v[1]},{v[0],v[1]},{v[0],v[1]},{v[0],v[1]}};
        if(p->type=='L'){corner[1]=corner[3]=(Vector2){v[2],v[3]};}
        else if(p->type=='R'){corner[1]=(Vector2){v[0]+v[2],v[1]+v[3]};corner[2]=corner[3]=corner[1];}
        else if(p->type=='E'){corner[0]=(Vector2){v[0]-v[2],v[1]-v[3]};corner[1]=(Vector2){v[0]+v[2],v[1]+v[3]};corner[2]=corner[3]=corner[1];}
        else if(p->type=='T'&&p->text){
            int align=(int)v[4];float w=.5f*v[2]*(float)strlen(p->text),h=v[2];
            float ox=w*(align%3)*.5f,oy=h*(1-(align/3)*.5f),turn=v[3]*DEG2RAD,cs=cosf(turn),sn=sinf(turn);
            Vector2 local[4]={{-ox,-oy},{w-ox,-oy},{-ox,h-oy},{w-ox,h-oy}};
            for(int k=0;k<4;k++)corner[k]=(Vector2){v[0]+local[k].x*cs-local[k].y*sn,v[1]+local[k].x*sn+local[k].y*cs};
        }
        for(int k=0;k<4;k++){x0=fminf(x0,corner[k].x);y0=fminf(y0,corner[k].y);x1=fmaxf(x1,corner[k].x);y1=fmaxf(y1,corner[k].y);}
    }
    sch.content=x1>x0&&y1>y0?(Rectangle){x0,y0,x1-x0,y1-y0}:(Rectangle){0,0,sch.width,sch.height};
    return true;
}

bool sch_open(const char *board_id){
    if(strcmp(sch.board,board_id)==0 && sch.sheets)return true;
    sch_close();snprintf(sch.board,sizeof(sch.board),"%s",board_id);
    char path[512];snprintf(path,sizeof(path),"visual_lab/assets/schematics/%s.index.tsv",board_id);
    FILE *f=fopen(path,"r");if(!f){snprintf(sch.error,sizeof(sch.error),"Schematic assets missing. Run make pcb_assets.");return false;}
    char line[512];
    while(sch.sheets<32 && fgets(line,sizeof(line),f)){
        char *tab=strchr(line,'\t');if(!tab)continue;*tab++=0;tab[strcspn(tab,"\r\n")]=0;
        snprintf(sch.files[sch.sheets],256,"visual_lab/assets/schematics/%s",line);
        snprintf(sch.names[sch.sheets],160,"%s",tab);sch.sheets++;
    }
    fclose(f);return load_sheet(0);
}

static Rectangle content(Rectangle r){return(Rectangle){r.x,r.y+42,r.width,r.height-42};}
static void fit(Rectangle r){
    Rectangle c=content(r);
    sch.camera=(Camera2D){.offset={c.x+c.width/2,c.y+c.height/2},.target={sch.width/2,sch.height/2},.zoom=fminf((c.width-32)/sch.width,(c.height-32)/sch.height)};sch.fit=false;
}
void sch_input(Rectangle r){
    if(sch.fit)fit(r);
    Vector2 mouse=lab_display_mouse();Rectangle c=content(r);
    bool click=IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if((IsKeyPressed(KEY_LEFT_BRACKET)||(click&&CheckCollisionPointRec(mouse,(Rectangle){r.x+8,r.y+6,32,28})))&&sch.sheets)load_sheet((sch.current+sch.sheets-1)%sch.sheets);
    if((IsKeyPressed(KEY_RIGHT_BRACKET)||(click&&CheckCollisionPointRec(mouse,(Rectangle){r.x+44,r.y+6,32,28})))&&sch.sheets)load_sheet((sch.current+1)%sch.sheets);
    if(IsKeyPressed(KEY_F)||(click&&CheckCollisionPointRec(mouse,(Rectangle){r.x+r.width-66,r.y+6,58,28})))fit(r);
    if(!CheckCollisionPointRec(mouse,c))return;
    if(IsMouseButtonDown(MOUSE_BUTTON_LEFT)||IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)){
        sch_view_pan(lab_display_delta());
    }
    float wheel=GetMouseWheelMove();
    if(wheel)sch_view_zoom(mouse,powf(1.15f,wheel),18);
}
static Color original(float value){unsigned c=(unsigned)value;return(Color){c&255,(c>>8)&255,(c>>16)&255,255};}
static const Color sheet_bg={9,24,21,255};
/* The SchDoc's colours re-inked for a dark screen (the PCB VIEWER on the main CRT): the lines
 * keep their meaning, the paper goes. Wires and blue strokes turn cyan, the dark red of symbol
 * outlines and net names gold, bright red stays a warning red, green mint; blue-black text
 * becomes the show's ink, a filled body a faint panel. kind: 0 stroke, 1 text, 2 fill. */
static Color dark_ink(Color c,int kind){
    float r=c.r/255.f,g=c.g/255.f,b=c.b/255.f,max=fmaxf(r,fmaxf(g,b)),min=fminf(r,fminf(g,b)),span=max-min;
    if(kind==2)return(Color){(unsigned char)(8+10*r),(unsigned char)(24+14*g),(unsigned char)(18+10*b),255};
    if(span<.12f)return max>.55f?(Color){104,148,127,255}:(Color){203,235,219,255};      /* grey: muted; black: ink */
    float hue=max==r?fmodf((g-b)/span+6,6):max==g?(b-r)/span+2:(r-g)/span+4;             /* 0..6 */
    if(hue>=3.3f&&hue<4.9f)return kind==1?(Color){203,235,219,255}:(Color){104,220,238,255}; /* blue: ink text, cyan lines */
    if(hue<.5f||hue>=5.5f)return max>.75f?(Color){255,92,76,255}:(Color){255,209,115,255};   /* red: alarm; dark red: gold */
    if(hue<1.5f)return(Color){255,209,115,255};                                              /* orange, yellow: gold */
    if(hue<3.3f)return(Color){108,247,172,255};                                              /* green: mint */
    return(Color){196,160,255,255};                                                          /* purple */
}
/* Altium marks a negated name with a backslash after each barred letter ("X\R\E\S\" is XRES
 * with a bar over it). The name without the backslashes, drawn as DrawTextPro would draw it, and
 * a bar over each marked run: local text coordinates (origin at the text's top left) turned by
 * the text's rotation about pos, as DrawTextPro turns the glyphs. */
static void draw_barred(Font font,const char *marked,Vector2 pos,Vector2 origin,float angle,float size,Color color){
    char plain[256];bool bar[256];int n=0;
    for(const char *s=marked;*s&&n<255;s++){
        if(*s=='\\'){if(n)bar[n-1]=true;continue;}
        bar[n]=false;plain[n++]=*s;
    }
    plain[n]=0;
    DrawTextPro(font,plain,pos,origin,angle,size,0,color);
    float turn=angle*DEG2RAD,cs=cosf(turn),sn=sinf(turn),y=size*.1f,thick=fmaxf(size*.07f,.3f);
    for(int i=0;i<n;){
        if(!bar[i]){i++;continue;}
        int j=i;while(j<n&&bar[j])j++;
        char head[256];memcpy(head,plain,(size_t)i);head[i]=0;float x0=MeasureTextEx(font,head,size,0).x;
        memcpy(head,plain,(size_t)j);head[j]=0;float x1=MeasureTextEx(font,head,size,0).x;
        Vector2 a={x0-origin.x,y-origin.y},b={x1-origin.x,y-origin.y};
        DrawLineEx((Vector2){pos.x+a.x*cs-a.y*sn,pos.y+a.x*sn+a.y*cs},(Vector2){pos.x+b.x*cs-b.y*sn,pos.y+b.x*sn+b.y*cs},thick,color);
        i=j;
    }
}
/* Every primitive of the loaded sheet, in sheet units, for a camera of this zoom (pixels per
 * unit). fonts[0..count-1] are one face at rising sizes: a text takes the smallest one at least
 * as large as it is on screen, so it stays sharp at any zoom. dark: dark_ink instead of paper.
 * bars: Altium's negated names drawn with their bars (the PCB VIEWER); the second display's
 * explorer passes false and draws the text as the file holds it, as it always has. */
static void draw_items(float zoom,bool dark,const Font *fonts,int count,bool bars){
    if(dark){
        DrawRectangleRec((Rectangle){0,0,sch.width,sch.height},(Color){5,17,13,255});
        DrawRectangleLinesEx((Rectangle){8,8,sch.width-16,sch.height-16},fmaxf(.6f,1/zoom),(Color){36,73,53,255});
    }else{
        DrawRectangleRec((Rectangle){0,0,sch.width,sch.height},(Color){245,246,234,255});
        DrawRectangleLinesEx((Rectangle){8,8,sch.width-16,sch.height-16},.6f,(Color){129,143,125,255});
    }
    for(int i=0;i<sch.count;i++){
        Primitive *p=&sch.items[i];float *v=p->p;
        if(p->type=='L'){Color c=original(v[5]);DrawLineEx((Vector2){v[0],v[1]},(Vector2){v[2],v[3]},fmaxf(v[4],.6f/zoom),dark?dark_ink(c,0):c);}
        else if(p->type=='R'){Rectangle b={v[0],v[1],v[2],v[3]};if(v[6]>=0){Color f=original(v[6]);DrawRectangleRec(b,dark?dark_ink(f,2):f);}Color c=original(v[5]);DrawRectangleLinesEx(b,fmaxf(v[4],.6f/zoom),dark?dark_ink(c,0):c);}
        else if(p->type=='E'){Color c=original(v[4]);DrawEllipse((int)v[0],(int)v[1],v[2],v[3],dark?dark_ink(c,0):c);}
        else if(p->type=='T'&&p->text){
            if(v[2]*zoom<2.1f)continue;
            Font font=fonts[0];for(int k=0;k<count;k++){font=fonts[k];if(fonts[k].baseSize>=v[2]*zoom)break;}
            bool barred=bars&&strchr(p->text,'\\');
            char plain[256];
            if(barred){int n=0;for(const char *s=p->text;*s&&n<255;s++)if(*s!='\\')plain[n++]=*s;plain[n]=0;}
            Vector2 size=MeasureTextEx(font,barred?plain:p->text,v[2],0);int align=(int)v[4];
            Vector2 origin={size.x*(align%3)*.5f,size.y*(1-(align/3)*.5f)};
            Color c=original(v[5]);
            if(barred)draw_barred(font,p->text,(Vector2){v[0],v[1]},origin,v[3],v[2],dark?dark_ink(c,1):c);
            else DrawTextPro(font,p->text,(Vector2){v[0],v[1]},origin,v[3],v[2],0,dark?dark_ink(c,1):c);
        }
    }
}
/* The sheet itself, clipped to the content rectangle c. */
static void draw_sheet(Rectangle c,Font font){
    float pixel_scale=rlGetActiveFramebuffer() ? (float)rlGetFramebufferWidth()/lab_display_logical_width() : 1;
    BeginScissorMode((int)(c.x*pixel_scale),(int)(c.y*pixel_scale),(int)(c.width*pixel_scale),(int)(c.height*pixel_scale));
    BeginMode2D(sch.camera);
    draw_items(sch.camera.zoom,false,&font,1,false);
    EndMode2D();EndScissorMode();
}
/* ---- a view for a caller with its own frame (see schematic.h) ---- */
int sch_sheet_count(void){return sch.sheets;}
int sch_sheet(void){return sch.current;}
const char *sch_sheet_name(int index){return index>=0&&index<sch.sheets?sch.names[index]:"";}
bool sch_select(int index){return load_sheet(index);}
int sch_sheet_items(void){return sch.count;}
void sch_view_fit(Rectangle c){
    sch.camera=(Camera2D){.offset={c.x+c.width/2,c.y+c.height/2},.target={sch.width/2,sch.height/2},.zoom=fminf((c.width-32)/sch.width,(c.height-32)/sch.height)};sch.fit=false;
}
void sch_view_fit_content(Rectangle c,float limit){
    Rectangle b=sch.content;float pad=8+.02f*fmaxf(b.width,b.height);    /* a margin around the drawing */
    float zoom=fminf((c.width-32)/(b.width+2*pad),(c.height-32)/(b.height+2*pad));
    sch.camera=(Camera2D){.offset={c.x+c.width/2,c.y+c.height/2},.target={b.x+b.width/2,b.y+b.height/2},.zoom=Clamp(zoom,.08f,limit)};sch.fit=false;
}
void sch_view_pan(Vector2 delta){sch.camera.target.x-=delta.x/sch.camera.zoom;sch.camera.target.y-=delta.y/sch.camera.zoom;}
void sch_view_zoom(Vector2 at,float factor,float limit){
    Vector2 before=GetScreenToWorld2D(at,sch.camera);sch.camera.zoom=Clamp(sch.camera.zoom*factor,.08f,limit);Vector2 after=GetScreenToWorld2D(at,sch.camera);sch.camera.target=Vector2Add(sch.camera.target,Vector2Subtract(before,after));
}
float sch_view_scale(void){return sch.camera.zoom;}
void sch_view_draw(Rectangle c,float scale,bool dark,const Font *fonts,int count){
    if(sch.error[0]||!sch.sheets||count<1)return;
    Camera2D camera=sch.camera;camera.offset=(Vector2){(camera.offset.x-c.x)*scale,(camera.offset.y-c.y)*scale};camera.zoom*=scale;
    BeginMode2D(camera);draw_items(camera.zoom,dark,fonts,count,true);EndMode2D();
}
static bool same_camera(Camera2D a,Camera2D b){
    return a.offset.x==b.offset.x&&a.offset.y==b.offset.y&&a.target.x==b.target.x&&a.target.y==b.target.y&&a.rotation==b.rotation&&a.zoom==b.zoom;
}
static bool cache_holds(Rectangle c,Font font){
    return cache.valid&&cache.sheet==sheet_generation&&same_camera(cache.camera,sch.camera)&&cache.font==font.texture.id&&
        cache.c.x==c.x&&cache.c.y==c.y&&cache.c.width==c.width&&cache.c.height==c.height;
}
void sch_prepare(Rectangle r,Font font){
    if(lab_quality("secondary.schematic_cache",0)<=.5f||sch.error[0]||!sch.sheets){cache.valid=false;return;}
    if(sch.fit)fit(r);
    Rectangle c=content(r);int w=lab_display_logical_width(),h=lab_display_logical_height();
    if(cache_holds(c,font)&&cache.target.texture.width==w&&cache.target.texture.height==h)return;
    if(!cache.target.id||cache.target.texture.width!=w||cache.target.texture.height!=h){
        if(cache.target.id)UnloadRenderTexture(cache.target);
        cache.target=LoadRenderTexture(w,h);cache.valid=false;
        if(!cache.target.id)return;
        SetTextureFilter(cache.target.texture,TEXTURE_FILTER_POINT);
    }
    BeginTextureMode(cache.target);
    DrawRectangleRec(r,sheet_bg); /* as sch_draw: the content starts from the same opaque colour */
    draw_sheet(c,font);
    EndTextureMode();
    cache.valid=true;cache.sheet=sheet_generation;cache.camera=sch.camera;cache.c=c;cache.font=font.texture.id;
}
void sch_draw(Rectangle r,Font font){
    if(sch.fit)fit(r);
    Color bg=sheet_bg,muted={136,170,154,255},green={96,223,151,255};
    DrawRectangleRec(r,bg);Rectangle c=content(r);
    DrawRectangleLinesEx((Rectangle){r.x+8,r.y+6,32,28},1,muted);DrawRectangleLinesEx((Rectangle){r.x+44,r.y+6,32,28},1,muted);
    DrawTextEx(font,"<",(Vector2){r.x+18,r.y+10},17,0,green);DrawTextEx(font,">",(Vector2){r.x+54,r.y+10},17,0,green);
    DrawTextEx(font,TextFormat("%02d / %02d  %s",sch.current+1,sch.sheets,sch.sheets?sch.names[sch.current]:"No sheets"),(Vector2){r.x+88,r.y+12},15,0,green);
    DrawRectangleLinesEx((Rectangle){r.x+r.width-66,r.y+6,58,28},1,muted);DrawTextEx(font,"FIT",(Vector2){r.x+r.width-53,r.y+11},15,0,green);
    if(sch.error[0]){DrawTextEx(font,sch.error,(Vector2){r.x+20,r.y+70},17,0,green);return;}
    if(lab_quality("secondary.schematic_cache",0)>.5f&&cache_holds(c,font)&&rlGetActiveFramebuffer()&&
       cache.target.texture.width==rlGetFramebufferWidth()&&cache.target.texture.height==rlGetFramebufferHeight()){
        /* The canvas pass has the cache's size: copy the content rectangle exactly (no blending, point sampling). */
        rlDrawRenderBatchActive();rlDisableColorBlend();
        DrawTexturePro(cache.target.texture,(Rectangle){c.x,(float)cache.target.texture.height-c.y-c.height,c.width,-c.height},c,(Vector2){0,0},0,WHITE);
        rlDrawRenderBatchActive();rlEnableColorBlend();
    }else draw_sheet(c,font);
    DrawRectangle((int)c.x,(int)(c.y+c.height-24),(int)c.width,24,Fade(bg,.92f));
    DrawTextEx(font,"NATIVE SCHDOC VECTORS  |  drag pan / wheel zoom / [ ] sheets / F fit",(Vector2){c.x+10,c.y+c.height-19},12,0,muted);
}

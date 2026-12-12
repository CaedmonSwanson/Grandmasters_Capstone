#define _POSIX_C_SOURCE 200809L
#include "pcb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static char *copy_text(const char *text){
    size_t n=strcspn(text,"\r\n");
    char *s=malloc(n+1);
    if(s){ memcpy(s,text,n); s[n]=0; }
    return s;
}
static PcbPrimitive *append(PcbBoard *b){
    if(b->count==b->capacity){
        int cap=b->capacity ? b->capacity*2 : 8192;
        PcbPrimitive *next=realloc(b->items,(size_t)cap*sizeof(*next));
        if(!next) return NULL;
        b->items=next;b->capacity=cap;
    }
    PcbPrimitive *p=&b->items[b->count++];
    memset(p,0,sizeof(*p));p->net=-1;return p;
}
int pcb_catalog(const char *directory,PcbEntry *entries,int maximum){
    char path[1200];snprintf(path,sizeof(path),"%s/index.tsv",directory);
    FILE *f=fopen(path,"r");if(!f)return 0;
    char *line=NULL;size_t capacity=0;int n=0;
    while(n<maximum && getline(&line,&capacity,f)>0){
        if(line[0]=='#'||line[0]=='\n')continue;
        char *id=strtok(line,"\t\r\n"),*name=strtok(NULL,"\t\r\n"),*file=strtok(NULL,"\t\r\n");
        if(!id||!name||!file)continue;
        snprintf(entries[n].id,sizeof(entries[n].id),"%s",id);
        snprintf(entries[n].name,sizeof(entries[n].name),"%s",name);
        snprintf(entries[n].path,sizeof(entries[n].path),"%s/%s",directory,file);n++;
    }
    free(line);fclose(f);return n;
}
int pcb_layer_index(const PcbBoard *b,int raw){for(int i=0;i<b->layer_count;i++)if(b->layers[i].raw_id==raw)return i;return -1;}
static void add_layer(PcbBoard *b,int raw,float z,const char *name){
    if(pcb_layer_index(b,raw)>=0||b->layer_count>=PCB_MAX_LAYERS)return;
    PcbLayer *l=&b->layers[b->layer_count++];memset(l,0,sizeof(*l));l->raw_id=raw;l->z=z;
    snprintf(l->name,sizeof(l->name),"%s",name);l->name[strcspn(l->name,"\r\n")]=0;
    l->copper=(raw>=1 && raw<=32)||(raw>=39 && raw<=54);
    if(raw==1)l->color=(Color){246,61,74,255};
    else if(raw==32)l->color=(Color){62,125,255,255};
    else if(raw==2||raw==39)l->color=(Color){238,189,63,255};
    else if(raw==3||raw==40)l->color=(Color){178,100,245,255};
    else if(raw==33||raw==34)l->color=(Color){200,221,196,255};
    else if(raw==0)l->color=(Color){15,33,26,255};
    else l->color=(Color){69,198,174,255};
    if(l->copper)b->copper_count++;
}
bool pcb_load(PcbBoard *b,const PcbEntry *entry){
    memset(b,0,sizeof(*b));b->thickness=1.6f;
    snprintf(b->id,sizeof(b->id),"%s",entry->id);snprintf(b->name,sizeof(b->name),"%s",entry->name);
    snprintf(b->path,sizeof(b->path),"%s",entry->path);
    FILE *f=fopen(entry->path,"r");if(!f)return false;
    char *line=NULL;size_t capacity=0;bool ok=true;
    while(getline(&line,&capacity,f)>0){
        char kind[32];int at=0;if(sscanf(line,"%31s %n",kind,&at)!=1)continue;
        char *s=line+at;PcbPrimitive v={0};v.net=-1;bool primitive=false;
        if(!strcmp(kind,"NAME")){snprintf(b->name,sizeof(b->name),"%s",s);b->name[strcspn(b->name,"\r\n")]=0;}
        else if(!strcmp(kind,"SOURCE")){snprintf(b->source,sizeof(b->source),"%s",s);b->source[strcspn(b->source,"\r\n")]=0;}
        else if(!strcmp(kind,"BOUNDS"))sscanf(s,"%f %f %f %f",&b->x0,&b->y0,&b->x1,&b->y1);
        else if(!strcmp(kind,"THICKNESS"))sscanf(s,"%f",&b->thickness);
        else if(!strcmp(kind,"LAYER")){int id=0,n=0;float z=0;if(sscanf(s,"%d %f %n",&id,&z,&n)>=2)add_layer(b,id,z,s+n);}
        else if(!strcmp(kind,"NET")){
            int id,n=0;if(sscanf(s,"%d %n",&id,&n)==1){
                PcbNet *next=realloc(b->nets,(size_t)(b->net_count+1)*sizeof(*next));if(!next){ok=false;break;}b->nets=next;
                b->nets[b->net_count++]=(PcbNet){id,copy_text(s+n)};
            }
        }
        else if(!strcmp(kind,"SEG")){v.kind=PCB_SEGMENT;primitive=sscanf(s,"%d %d %f %f %f %f %f",&v.layer,&v.net,&v.x,&v.y,&v.x2,&v.y2,&v.width)==7;b->tracks++;}
        else if(!strcmp(kind,"ARC")){v.kind=PCB_ARC;primitive=sscanf(s,"%d %d %f %f %f %f %f %f",&v.layer,&v.net,&v.x,&v.y,&v.radius,&v.start,&v.end,&v.width)==8;b->tracks++;}
        else if(!strcmp(kind,"PAD")){v.kind=PCB_PAD_SHAPE;primitive=sscanf(s,"%d %d %f %f %f %f %f %d %f %f",&v.layer,&v.net,&v.x,&v.y,&v.sx,&v.sy,&v.rotation,&v.shape,&v.hole,&v.corner)>=9;b->pads++;}
        else if(!strcmp(kind,"VIA")){v.kind=PCB_VIA_SHAPE;primitive=sscanf(s,"%d %f %f %f %f %d %d",&v.net,&v.x,&v.y,&v.width,&v.hole,&v.layer,&v.end_layer)==7;b->vias++;}
        else if(!strcmp(kind,"TRI")){v.kind=PCB_TRIANGLE;primitive=sscanf(s,"%d %d %f %f %f %f %f %f",&v.layer,&v.net,&v.x,&v.y,&v.x2,&v.y2,&v.x3,&v.y3)==8;b->triangles++;if(v.layer)b->pours++;}
        else if(!strcmp(kind,"HOLE")){v.kind=PCB_HOLE;primitive=sscanf(s,"%f %f %f %f %f %d",&v.x,&v.y,&v.hole,&v.width,&v.rotation,&v.shape)>=3;}
        else if(!strcmp(kind,"OUTLINE")){
            char *end=s;long n=strtol(end,&end,10);if(n>2&&n<100000){
                free(b->outline);b->outline=calloc((size_t)n,sizeof(*b->outline));b->outline_count=(int)n;
                for(int i=0;i<n;i++){b->outline[i].x=strtof(end,&end);b->outline[i].y=strtof(end,&end);}
            }
        }
        else if(!strcmp(kind,"LABEL")||!strcmp(kind,"LABELM")){
            PcbLabel label={0};int n=0;bool parsed;
            if(!strcmp(kind,"LABELM"))parsed=sscanf(s,"%d %f %f %f %f %d %n",&label.layer,&label.x,&label.y,&label.height,&label.rotation,&label.mirror,&n)==6;
            else parsed=sscanf(s,"%d %f %f %f %f %n",&label.layer,&label.x,&label.y,&label.height,&label.rotation,&n)==5;
            if(parsed){
                PcbLabel *next=realloc(b->labels,(size_t)(b->label_count+1)*sizeof(*next));if(!next){ok=false;break;}b->labels=next;
                label.text=copy_text(s+n);b->labels[b->label_count++]=label;
            }
        }
        else if(!strcmp(kind,"COMPONENT")){
            PcbComponent c={0};int n=0;if(sscanf(s,"%d %f %f %f %63s %n",&c.id,&c.x,&c.y,&c.rotation,c.designator,&n)>=5){
                snprintf(c.footprint,sizeof(c.footprint),"%s",s+n);c.footprint[strcspn(c.footprint,"\r\n")]=0;
                PcbComponent *next=realloc(b->components,(size_t)(b->component_count+1)*sizeof(*next));if(!next){ok=false;break;}b->components=next;b->components[b->component_count++]=c;
            }
        }
        if(primitive){PcbPrimitive *p=append(b);if(!p){ok=false;break;}*p=v;}
    }
    free(line);fclose(f);
    if(pcb_layer_index(b,0)<0)add_layer(b,0,-b->thickness*.5f,"Board substrate");
    if(pcb_layer_index(b,33)<0)add_layer(b,33,b->thickness*.5f+.01f,"Top silkscreen");
    if(pcb_layer_index(b,34)<0)add_layer(b,34,-b->thickness*.5f-.01f,"Bottom silkscreen");
    b->origin_x=(b->x0+b->x1)*.5f;b->origin_y=(b->y0+b->y1)*.5f;
    for(int i=0;i<b->count;i++){
        PcbPrimitive *p=&b->items[i];p->x-=b->origin_x;p->y-=b->origin_y;
        if(p->kind==PCB_SEGMENT||p->kind==PCB_TRIANGLE){p->x2-=b->origin_x;p->y2-=b->origin_y;}
        if(p->kind==PCB_TRIANGLE){p->x3-=b->origin_x;p->y3-=b->origin_y;}
    }
    for(int i=0;i<b->component_count;i++){b->components[i].x-=b->origin_x;b->components[i].y-=b->origin_y;}
    for(int i=0;i<b->label_count;i++){b->labels[i].x-=b->origin_x;b->labels[i].y-=b->origin_y;}
    for(int i=0;i<b->outline_count;i++){b->outline[i].x-=b->origin_x;b->outline[i].y-=b->origin_y;}
    b->x0-=b->origin_x;b->x1-=b->origin_x;b->y0-=b->origin_y;b->y1-=b->origin_y;
    b->valid=ok&&b->count>0&&b->copper_count>0;return b->valid;
}
void pcb_unload(PcbBoard *b){
    for(int i=0;i<b->layer_count;i++)for(int g=0;g<PCB_GROUPS;g++){
        Mesh *m=&b->layers[i].mesh[g];
        if(b->layers[i].uploaded[g])UnloadMesh(*m);
        else{free(m->vertices);free(m->texcoords);free(m->indices);} /* pcb_prepare'd, never uploaded (else all NULL) */
    }
    for(int i=0;i<b->net_count;i++)free(b->nets[i].name);
    for(int i=0;i<b->label_count;i++)free(b->labels[i].text);
    free(b->items);free(b->nets);free(b->components);free(b->labels);free(b->outline);memset(b,0,sizeof(*b));
}
const char *pcb_net_name(const PcbBoard *b,int net){for(int i=0;i<b->net_count;i++)if(b->nets[i].id==net)return b->nets[i].name;return net<0?"No net":"Unnamed net";}

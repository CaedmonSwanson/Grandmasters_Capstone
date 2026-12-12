/* board3d lane: the live sensor control board on the 3D PCB. See sensor_live.h. */
#include "sensor_live.h"
#include "static_geometry.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the nets that carry the board's signals and currents ------------------------------- */
enum { C_I2C, C_INPUT, C_UART, C_LED, C_SEGMENT, C_POWER, C_GROUND, C_COUNT };
static const Color palette[C_COUNT]={
    {80,215,255,255},  /* I2C: cyan, the scene's data colour */
    {255,165,55,255},  /* inputs: the dial, the buttons, their interrupt lines */
    {190,140,255,255}, /* the UART to the KitProg3 */
    {60,255,115,255},  /* LED drive (Wurth 150080GS75000, green 520 nm) */
    {255,46,34,255},   /* display segment current (VDMR10C0, red) */
    {255,186,80,255},  /* V3P3 */
    {110,150,255,255}};/* GND */
#define MAX_NETS 96
#define MAX_TARGETS 5
#define PULSES 4       /* pulses at once per net */
#define PULSE_NETS 12
typedef struct { double start,end; float intensity; int bit; } Pulse;
typedef struct {
    char name[24],driver[12],targets[MAX_TARGETS][12];int target_count;
    int cls,flow;       /* flow: +1 current runs away from the driver, -1 toward it, 0 no ripple */
    int id;bool present;float max_dist,to_target[MAX_TARGETS];
    float level,goal;double on_since; /* the steady glow; on_since: when it turned on (fills from the driver) */
    int group;Pulse pulse[PULSES];    /* group: its pulse slots in the shader, -1 none */
} LiveNet;
static LiveNet nets[MAX_NETS];static int net_count,group_count;
static int add_net(const char *name,int cls,int flow,const char *driver,const char *targets,bool pulses){
    if(net_count==MAX_NETS)return -1;
    LiveNet *n=&nets[net_count];memset(n,0,sizeof(*n));
    snprintf(n->name,sizeof(n->name),"%s",name);snprintf(n->driver,sizeof(n->driver),"%s",driver);
    n->cls=cls;n->flow=flow;n->id=-1;n->group=pulses&&group_count<PULSE_NETS?group_count++:-1;
    for(const char *p=targets;p&&*p&&n->target_count<MAX_TARGETS;){
        size_t k=strcspn(p,",");snprintf(n->targets[n->target_count++],sizeof(n->targets[0]),"%.*s",(int)k,p);p+=k;if(*p==',')p++;
    }
    return net_count++;
}
/* Which nets, by name (index into nets[]) */
static int N_SDA,N_SCL,N_ENC_A,N_ENC_B,N_ENC_C,N_PUSH,N_S400,N_S400R,N_S900,N_S900R,N_TX,N_RX,N_V3P3,N_GND,N_PROG;
static int N_LED[5][2];          /* D401, D900, D510, D511, D512: expander pin net, LED net */
static int N_SEG[4][8][2];       /* digit, segment A..DP: U80x.Pn, NetDS80x_pin */
static const int segment_pin[8]={7,6,4,2,1,9,10,5};
static const char *const segment_suffix[8]={"A","B","C","D","E","F","G","DP"};
static void define_nets(void){
    net_count=group_count=0;
    const char *expanders="U700,U800,U801,U802,U803"; /* target bits 1..16: 0x20, 0x24..0x27 */
    N_SDA=add_net("SCB6_SDA",C_I2C,0,"U300",expanders,true);
    N_SCL=add_net("SCB6_SCL",C_I2C,0,"U300",expanders,true);
    N_ENC_A=add_net("S500.A",C_INPUT,-1,"S500","U300",true);
    N_ENC_B=add_net("S500.B",C_INPUT,-1,"S500","U300",true);
    N_ENC_C=add_net("NetR501_1",C_INPUT,1,"S500","R501",false);
    N_PUSH=add_net("SW500.State",C_INPUT,-1,"S500","U300",true);
    N_S400=add_net("SW400.State",C_INPUT,0,"SW400","U300",true);
    N_S400R=add_net("NetR400_2",C_INPUT,1,"R400","SW400",false);
    N_S900=add_net("SW900.State",C_INPUT,0,"SW900","U300",true);
    N_S900R=add_net("NetR900_2",C_INPUT,1,"R900","SW900",false);
    N_TX=add_net("SCB5_P5.1_TX",C_UART,0,"U300","U305",true);
    N_RX=add_net("SCB5_P5.0_RX",C_UART,0,"U305","U300",true);
    static const char *const led[5][4]={{"INPUT_SWITCH_LED","R401","NetD401_2","D401"},{"INPUT_SWITCH_RLED","R901","NetD900_2","D900"},
        {"INPUT_SWITCH_DIAL","R510","NetD510_2","D510"},{"POT.A","R511","NetD511_2","D511"},{"POT.B","R512","NetD512_2","D512"}};
    for(int i=0;i<5;i++){N_LED[i][0]=add_net(led[i][0],C_LED,1,"U700",led[i][1],false);N_LED[i][1]=add_net(led[i][2],C_LED,1,led[i][1],led[i][3],false);}
    for(int d=0;d<4;d++)for(int k=0;k<8;k++){
        char a[24],b[24],chip[12],res[12],ds[12];
        snprintf(a,sizeof(a),"U80%d.P%d",d,k);snprintf(b,sizeof(b),"NetDS80%d_%d",d,segment_pin[k]);
        snprintf(chip,sizeof(chip),"U80%d",d);snprintf(res,sizeof(res),"R80%d%s",d,segment_suffix[k]);snprintf(ds,sizeof(ds),"DS80%d",d);
        /* the segment's current runs from the display's anode through the resistor into the expander */
        N_SEG[d][k][0]=add_net(a,C_SEGMENT,-1,chip,res,false);N_SEG[d][k][1]=add_net(b,C_SEGMENT,-1,res,ds,false);
    }
    N_V3P3=add_net("V3P3",C_POWER,1,"J100","",false);
    N_GND=add_net("GND",C_GROUND,-1,"J100","",false);
    N_PROG=add_net("V3P3_Programmer",C_POWER,1,"U305","",false);
}

/* ---- geometry: per-net copper with each vertex's distance along the copper ------------------ */
typedef struct { float x,y;int layer; } GNode; /* layer: raw 1 or 32, 0 both (via, multi-layer pad) */
typedef struct { int a,b;float w; } GEdge;
static GNode *gnode;static int gnodes,gnode_cap;
static GEdge *gedge;static int gedges,gedge_cap;
static float *gdist;static int *gprev;static unsigned char *gmask;
static bool layers_meet(int a,int b){return !a||!b||a==b;}
static int node_new(float x,float y,int layer){
    if(gnodes==gnode_cap){int cap=gnode_cap?gnode_cap*2:256;GNode *n=realloc(gnode,(size_t)cap*sizeof(*n));if(!n)return -1;gnode=n;gnode_cap=cap;}
    gnode[gnodes]=(GNode){x,y,layer};return gnodes++;
}
static int node_at(float x,float y,int layer){
    for(int i=0;i<gnodes;i++)if(gnode[i].layer==layer&&fabsf(gnode[i].x-x)<.01f&&fabsf(gnode[i].y-y)<.01f)return i;
    return node_new(x,y,layer);
}
static void edge_new(int a,int b,float w){
    if(a<0||b<0||a==b)return;
    if(gedges==gedge_cap){int cap=gedge_cap?gedge_cap*2:512;GEdge *e=realloc(gedge,(size_t)cap*sizeof(*e));if(!e)return;gedge=e;gedge_cap=cap;}
    gedge[gedges++]=(GEdge){a,b,w};
}
static int raw_layer(int raw){return raw==74?0:raw;}
static bool in_pad(const PcbPrimitive *p,float x,float y,float margin){
    float a=-p->rotation*DEG2RAD,dx=x-p->x,dy=y-p->y,u=dx*cosf(a)-dy*sinf(a),v=dx*sinf(a)+dy*cosf(a);
    return fabsf(u)<=fabsf(p->sx)*.5f+margin&&fabsf(v)<=fabsf(p->sy)*.5f+margin;
}
typedef struct { float t;int node; } Joint;
typedef struct { int item,a,b;Joint *joint;int joints; } SegChain;
/* Vertex buffers: position, (distance, net), (branch mask). */
typedef struct { float *pos,*uv;unsigned char *rgba;int count,cap; } Buf;
static Buf buf[2]; /* top, bottom */
static void put(Buf *b,float x,float y,float d,int net,int mask){
    if(b->count==b->cap){
        int cap=b->cap?b->cap*2:16384;
        float *p=realloc(b->pos,(size_t)cap*3*sizeof(float)),*u=p?realloc(b->uv,(size_t)cap*2*sizeof(float)):NULL;
        if(p)b->pos=p;if(u)b->uv=u;
        unsigned char *c=u?realloc(b->rgba,(size_t)cap*4):NULL;if(!c)return;b->rgba=c;b->cap=cap;
    }
    int i=b->count++;b->pos[3*i]=x;b->pos[3*i+1]=y;b->pos[3*i+2]=0;b->uv[2*i]=d;b->uv[2*i+1]=(float)net;
    b->rgba[4*i]=(unsigned char)mask;b->rgba[4*i+1]=b->rgba[4*i+2]=0;b->rgba[4*i+3]=255;
}
static void tri(Buf *b,Vector2 p,float dp,Vector2 q,float dq,Vector2 r,float dr,int net,int mask){put(b,p.x,p.y,dp,net,mask);put(b,q.x,q.y,dq,net,mask);put(b,r.x,r.y,dr,net,mask);}
static void disc(Buf *b,float x,float y,float r,int sides,float d,int net,int mask){
    for(int k=0;k<sides;k++){float a=2*PI*k/sides,c=2*PI*(k+1)/sides;tri(b,(Vector2){x,y},d,(Vector2){x+r*cosf(a),y+r*sinf(a)},d,(Vector2){x+r*cosf(c),y+r*sinf(c)},d,net,mask);}
}
static void quad(Buf *b,Vector2 p,Vector2 q,float half,float dp,float dq,int net,int mask,float extend_p,float extend_q){
    Vector2 d=Vector2Subtract(q,p);float l=Vector2Length(d);if(l<1e-5f)return;
    Vector2 n={-d.y/l*half,d.x/l*half},u={d.x/l,d.y/l};
    p=Vector2Subtract(p,Vector2Scale(u,extend_p));q=Vector2Add(q,Vector2Scale(u,extend_q)); /* square ends cover the bends */
    Vector2 a=Vector2Add(p,n),c=Vector2Subtract(p,n),e=Vector2Subtract(q,n),f=Vector2Add(q,n);
    tri(b,a,dp,c,dp,e,dq,net,mask);tri(b,a,dp,e,dq,f,dq,net,mask);
}
static Buf *layer_buf(int layer){return layer==1?&buf[0]:layer==32?&buf[1]:NULL;}
#define GROW_STEADY .07f /* steady current paths: the light just covers the copper's edge */
#define GROW_SIGNAL .24f /* signal nets: a pulse is a ribbon a few pixels wider than its track */
static float GROW=GROW_STEADY;
static void emit_both(int layer,void (*fn)(Buf*,const void*),const void *arg){
    if(layer==0){fn(&buf[0],arg);fn(&buf[1],arg);}else{Buf *b=layer_buf(layer);if(b)fn(b,arg);}
}
typedef struct { const PcbPrimitive *p;float d;int net,mask; } PadArg;
static void emit_pad(Buf *b,const void *v){
    const PadArg *a=v;const PcbPrimitive *p=a->p;
    float hw=fabsf(p->sx)*.5f+GROW,hh=fabsf(p->sy)*.5f+GROW,rot=p->rotation*DEG2RAD,c=cosf(rot),s=sinf(rot);
    if(p->shape==1&&fabsf(hw-hh)<.05f){disc(b,p->x,p->y,hw,6,a->d,a->net,a->mask);return;}
    Vector2 k[4];const float sx[4]={1,-1,-1,1},sy[4]={1,1,-1,-1};
    for(int i=0;i<4;i++){float u=sx[i]*hw,w=sy[i]*hh;k[i]=(Vector2){p->x+u*c-w*s,p->y+u*s+w*c};}
    tri(b,k[0],a->d,k[1],a->d,k[2],a->d,a->net,a->mask);tri(b,k[0],a->d,k[2],a->d,k[3],a->d,a->net,a->mask);
}
typedef struct { float x,y,r,d;int net,mask; } DiscArg;
static void emit_disc(Buf *b,const void *v){const DiscArg *a=v;disc(b,a->x,a->y,a->r,6,a->d,a->net,a->mask);}
static float node_dist(int i){return i>=0&&i<gnodes?gdist[i]:0;}
static int node_mask(int i){return i>=0&&i<gnodes?gmask[i]:0;}
static void build_net(const PcbBoard *b,int index){
    LiveNet *n=&nets[index];
    GROW=n->cls==C_I2C||n->cls==C_INPUT||n->cls==C_UART?GROW_SIGNAL:GROW_STEADY;
    for(int i=0;i<b->net_count;i++)if(!strcmp(b->nets[i].name,n->name)){n->id=b->nets[i].id;break;}
    if(n->id<0){fprintf(stderr,"Sensor board: net %s not found\n",n->name);return;}
    gnodes=gedges=0;
    int items=0;for(int i=0;i<b->count;i++)if(b->items[i].net==n->id)items++;
    int *item_node=malloc((size_t)(items?items:1)*sizeof(int));SegChain *chain=calloc((size_t)(items?items:1),sizeof(SegChain));
    const PcbPrimitive **list=malloc((size_t)(items?items:1)*sizeof(*list));
    if(!item_node||!chain||!list){free(item_node);free(chain);free(list);return;}
    int m=0;for(int i=0;i<b->count;i++)if(b->items[i].net==n->id)list[m++]=&b->items[i];
    /* nodes: track ends (merged where they meet), pad and via centres */
    for(int i=0;i<m;i++){
        const PcbPrimitive *p=list[i];item_node[i]=-1;chain[i].a=chain[i].b=-1;chain[i].item=i;
        if(p->kind==PCB_SEGMENT){chain[i].a=node_at(p->x,p->y,p->layer);chain[i].b=node_at(p->x2,p->y2,p->layer);}
        else if(p->kind==PCB_ARC){
            float a0=p->start*DEG2RAD,a1=p->end*DEG2RAD;
            chain[i].a=node_at(p->x+p->radius*cosf(a0),p->y+p->radius*sinf(a0),p->layer);chain[i].b=node_at(p->x+p->radius*cosf(a1),p->y+p->radius*sinf(a1),p->layer);
        }
        else if(p->kind==PCB_PAD_SHAPE)item_node[i]=node_new(p->x,p->y,raw_layer(p->layer));
        else if(p->kind==PCB_VIA_SHAPE)item_node[i]=node_new(p->x,p->y,0);
    }
    int track_nodes=gnodes; /* track ends are nodes [0, track_nodes) apart from pads and vias, which follow */
    (void)track_nodes;
    /* a track end inside a pad or a via joins it; through-hole pads join their two layers */
    for(int i=0;i<m;i++){
        const PcbPrimitive *p=list[i];int pn=item_node[i];if(pn<0)continue;
        for(int j=0;j<m;j++){
            if(list[j]->kind!=PCB_SEGMENT&&list[j]->kind!=PCB_ARC)continue;
            for(int e=0;e<2;e++){
                int t=e?chain[j].b:chain[j].a;if(t<0||!layers_meet(gnode[t].layer,gnode[pn].layer))continue;
                bool inside=p->kind==PCB_PAD_SHAPE?in_pad(p,gnode[t].x,gnode[t].y,.05f):hypotf(gnode[t].x-p->x,gnode[t].y-p->y)<=p->width*.5f+.05f;
                if(inside)edge_new(t,pn,hypotf(gnode[t].x-p->x,gnode[t].y-p->y));
            }
        }
        for(int j=i+1;j<m;j++){
            int qn=item_node[j];if(qn<0)continue;const PcbPrimitive *q=list[j];
            float d=hypotf(p->x-q->x,p->y-q->y);
            bool same_spot=d<.02f&&(p->hole>0||q->hole>0||p->kind==PCB_VIA_SHAPE||q->kind==PCB_VIA_SHAPE);
            bool via_in_pad=(p->kind==PCB_VIA_SHAPE&&q->kind==PCB_PAD_SHAPE&&in_pad(q,p->x,p->y,0))||(q->kind==PCB_VIA_SHAPE&&p->kind==PCB_PAD_SHAPE&&in_pad(p,q->x,q->y,0));
            if(same_spot||via_in_pad)edge_new(pn,qn,d);
        }
    }
    /* T-junctions: a track end on another track's body splits that track there */
    for(int j=0;j<m;j++){
        const PcbPrimitive *s=list[j];if(s->kind!=PCB_SEGMENT)continue;
        Vector2 a={s->x,s->y},d={s->x2-s->x,s->y2-s->y};float l2=d.x*d.x+d.y*d.y;if(l2<1e-8f)continue;
        for(int i=0;i<m;i++){
            if(i==j||(list[i]->kind!=PCB_SEGMENT&&list[i]->kind!=PCB_ARC))continue;
            for(int e=0;e<2;e++){
                int t=e?chain[i].b:chain[i].a;if(t<0||t==chain[j].a||t==chain[j].b||!layers_meet(gnode[t].layer,s->layer))continue;
                float u=((gnode[t].x-a.x)*d.x+(gnode[t].y-a.y)*d.y)/l2;if(u<=.001f||u>=.999f)continue;
                float px=a.x+d.x*u-gnode[t].x,py=a.y+d.y*u-gnode[t].y;if(hypotf(px,py)>s->width*.5f+.02f)continue;
                Joint *grown=realloc(chain[j].joint,(size_t)(chain[j].joints+1)*sizeof(Joint));if(!grown)continue;
                chain[j].joint=grown;grown[chain[j].joints++]=(Joint){u,t};
            }
        }
        for(int x=1;x<chain[j].joints;x++)for(int y=x;y>0&&chain[j].joint[y].t<chain[j].joint[y-1].t;y--){Joint k=chain[j].joint[y];chain[j].joint[y]=chain[j].joint[y-1];chain[j].joint[y-1]=k;}
    }
    for(int i=0;i<m;i++){
        const PcbPrimitive *p=list[i];
        if(p->kind==PCB_SEGMENT){
            float len=hypotf(p->x2-p->x,p->y2-p->y),t0=0;int at=chain[i].a;
            for(int k=0;k<chain[i].joints;k++){edge_new(at,chain[i].joint[k].node,(chain[i].joint[k].t-t0)*len);at=chain[i].joint[k].node;t0=chain[i].joint[k].t;}
            edge_new(at,chain[i].b,(1-t0)*len);
        }else if(p->kind==PCB_ARC){float sweep=p->end-p->start;while(sweep<=0)sweep+=360;edge_new(chain[i].a,chain[i].b,p->radius*sweep*DEG2RAD);}
    }
    /* distances from the driver pad (Dijkstra; nets are a few hundred nodes) */
    float *dist=realloc(gdist,(size_t)(gnodes?gnodes:1)*sizeof(float));int *prev=realloc(gprev,(size_t)(gnodes?gnodes:1)*sizeof(int));
    unsigned char *mask=realloc(gmask,(size_t)(gnodes?gnodes:1));bool *done=calloc((size_t)(gnodes?gnodes:1),1);
    if(dist)gdist=dist;if(prev)gprev=prev;if(mask)gmask=mask;
    if(!dist||!prev||!mask||!done){free(done);free(item_node);for(int i=0;i<m;i++)free(chain[i].joint);free(chain);free(list);return;}
    const PcbComponent *driver=NULL;
    for(int i=0;i<b->component_count;i++)if(!strcmp(b->components[i].designator,n->driver)){driver=&b->components[i];break;}
    int source=-1;float best=1e9f;
    for(int i=0;i<m;i++)if(item_node[i]>=0&&list[i]->kind==PCB_PAD_SHAPE){
        float d=driver?hypotf(list[i]->x-driver->x,list[i]->y-driver->y):(float)i;
        if(d<best){best=d;source=item_node[i];}
    }
    if(source<0&&gnodes)source=0;
    for(int i=0;i<gnodes;i++){dist[i]=1e30f;prev[i]=-1;mask[i]=0;}
    if(source>=0)dist[source]=0;
    for(;;){
        int u=-1;for(int i=0;i<gnodes;i++)if(!done[i]&&dist[i]<1e29f&&(u<0||dist[i]<dist[u]))u=i;
        if(u<0)break;done[u]=true;
        for(int e=0;e<gedges;e++){
            int v=gedge[e].a==u?gedge[e].b:gedge[e].b==u?gedge[e].a:-1;
            if(v>=0&&!done[v]&&dist[u]+gedge[e].w<dist[v]){dist[v]=dist[u]+gedge[e].w;prev[v]=u;}
        }
    }
    Vector2 from=source>=0?(Vector2){gnode[source].x,gnode[source].y}:(Vector2){0,0};
    n->max_dist=0;
    for(int i=0;i<gnodes;i++){
        if(dist[i]>=1e29f)dist[i]=1.25f*hypotf(gnode[i].x-from.x,gnode[i].y-from.y); /* not reached through copper (a pour joins it): straight line */
        if(dist[i]>n->max_dist)n->max_dist=dist[i];
    }
    /* the branches toward each receiver: bit k on every node of the way from the driver */
    for(int k=0;k<n->target_count;k++){
        const PcbComponent *c=NULL;
        for(int i=0;i<b->component_count;i++)if(!strcmp(b->components[i].designator,n->targets[k])){c=&b->components[i];break;}
        int t=-1;best=1e9f;
        for(int i=0;c&&i<m;i++)if(item_node[i]>=0&&list[i]->kind==PCB_PAD_SHAPE){float d=hypotf(list[i]->x-c->x,list[i]->y-c->y);if(d<best){best=d;t=item_node[i];}}
        n->to_target[k]=t>=0?dist[t]:n->max_dist;
        for(int guard=0;t>=0&&guard<gnodes;guard++){mask[t]|=(unsigned char)(1u<<k);t=prev[t];}
    }
    /* the light: tracks (with their joints), arcs, pads, vias; pours only for small power nets */
    for(int i=0;i<m;i++){
        const PcbPrimitive *p=list[i];Buf *b0=layer_buf(p->layer);
        if(p->kind==PCB_SEGMENT&&b0){
            float half=p->width*.5f+GROW,t0=0;int at=chain[i].a;Vector2 a={p->x,p->y},d={p->x2-p->x,p->y2-p->y};
            for(int k=0;k<=chain[i].joints;k++){
                float t1=k<chain[i].joints?chain[i].joint[k].t:1;int to=k<chain[i].joints?chain[i].joint[k].node:chain[i].b;
                quad(b0,Vector2Add(a,Vector2Scale(d,t0)),Vector2Add(a,Vector2Scale(d,t1)),half,node_dist(at),node_dist(to),index,node_mask(at)&node_mask(to),
                     k==0?half:0,k==chain[i].joints?half:0);
                at=to;t0=t1;
            }
        }else if(p->kind==PCB_ARC&&b0){
            float sweep=p->end-p->start;while(sweep<=0)sweep+=360;int steps=(int)ceilf(sweep/12);if(steps<2)steps=2;
            float ro=p->radius+p->width*.5f+GROW,ri=fmaxf(0,p->radius-p->width*.5f-GROW),d0=node_dist(chain[i].a),d1=node_dist(chain[i].b);
            int mk=node_mask(chain[i].a)&node_mask(chain[i].b);
            for(int k=0;k<steps;k++){
                float a=(p->start+sweep*k/steps)*DEG2RAD,c=(p->start+sweep*(k+1)/steps)*DEG2RAD,da=d0+(d1-d0)*k/steps,dc=d0+(d1-d0)*(k+1)/steps;
                Vector2 u={p->x+ro*cosf(a),p->y+ro*sinf(a)},v={p->x+ro*cosf(c),p->y+ro*sinf(c)},w={p->x+ri*cosf(a),p->y+ri*sinf(a)},z={p->x+ri*cosf(c),p->y+ri*sinf(c)};
                tri(b0,u,da,v,dc,w,da,index,mk);tri(b0,v,dc,z,dc,w,da,index,mk);
            }
        }else if(p->kind==PCB_PAD_SHAPE){
            PadArg arg={p,node_dist(item_node[i]),index,node_mask(item_node[i])};emit_both(raw_layer(p->layer),emit_pad,&arg);
        }else if(p->kind==PCB_VIA_SHAPE){
            DiscArg arg={p->x,p->y,p->width*.5f+GROW,node_dist(item_node[i]),index,node_mask(item_node[i])};emit_both(0,emit_disc,&arg);
        }else if(p->kind==PCB_TRIANGLE&&b0&&index==N_PROG){
            Vector2 v[3]={{p->x,p->y},{p->x2,p->y2},{p->x3,p->y3}};float d[3];
            for(int k=0;k<3;k++)d[k]=hypotf(v[k].x-from.x,v[k].y-from.y);
            tri(b0,v[0],d[0],v[1],d[1],v[2],d[2],index,0);
        }
    }
    n->present=true;
    free(done);free(item_node);for(int i=0;i<m;i++)free(chain[i].joint);free(chain);free(list);
}

/* ---- the shader ----------------------------------------------------------------------------- */
#define GROUPS_GLSL "12"
#define NETS_GLSL "96"
static const char *vertex_shader=
    "#version 330\n"
    "in vec3 vertexPosition;in vec2 vertexTexCoord;in vec4 vertexColor;\n"
    "uniform mat4 mvp;\n"
    "uniform vec4 net_state[" NETS_GLSL "];   /* level, seconds since it turned on, colour + 10 (flow + 1), pulse group (-1 none) */\n"
    "uniform vec4 pulse[" GROUPS_GLSL "*4];   /* age (s; <0 none), intensity, target bit (0 all), duration */\n"
    "uniform vec3 palette[8];\n"
    "out float dist;flat out vec4 q0,q1,q2,q3;flat out vec4 info;flat out vec3 col;\n"
    "bool running(vec4 q){return q.x>=0.0&&q.x<=q.w;}\n"
    "void main(){\n"
    "  int net=int(vertexTexCoord.y+0.5);vec4 s=net_state[net];int group=int(floor(s.w+0.5));\n"
    "  q0=q1=q2=q3=vec4(-1.0,0.0,0.0,0.0);\n"
    "  if(group>=0){q0=pulse[group*4];q1=pulse[group*4+1];q2=pulse[group*4+2];q3=pulse[group*4+3];}\n"
    "  bool lit=s.x>0.002||running(q0)||running(q1)||running(q2)||running(q3);\n"
    "  if(!lit){gl_Position=vec4(2.0,2.0,2.0,1.0);dist=0.0;info=vec4(0.0);col=vec3(0.0);return;} /* dark nets: no fragments */\n"
    "  int code=int(s.z+0.5),flow=code/10;\n"
    "  dist=vertexTexCoord.x;info=vec4(s.x,s.y,vertexColor.r*255.0,float(flow-1));col=palette[code-flow*10];\n"
    "  gl_Position=mvp*vec4(vertexPosition,1.0);\n"
    "}\n";
static const char *fragment_shader=
    "#version 330\n"
    "in float dist;flat in vec4 q0,q1,q2,q3;flat in vec4 info;flat in vec3 col;\n"
    "uniform float speed;uniform float fill_speed;uniform float ripple;uniform float gain;\n"
    "out vec4 finalColor;\n"
    "float comet(vec4 q,int mask){\n"
    "  if(q.x<0.0||q.x>q.w)return 0.0;\n"
    "  float x=q.x*speed-dist;                                   /* >0: the front has passed this point */\n"
    "  float b=x<0.0?clamp(1.0+x/1.4,0.0,1.0):0.85*exp(-x/7.0)+0.30*exp(-x/40.0);\n"
    "  float fade=1.0-smoothstep(q.w-0.45,q.w,q.x);\n"
    "  int bit=int(q.z+0.5);\n"
    "  float branch=(bit==0||(mask&bit)!=0)?1.0:0.28;            /* the way to the receiver is brighter */\n"
    "  return b*fade*q.y*branch;\n"
    "}\n"
    "void main(){\n"
    "  int mask=int(info.z+0.5);\n"
    "  float fill=clamp(info.y*fill_speed-dist+1.5,0.0,1.0);       /* a path that turns on fills from its driver */\n"
    "  float flow=info.w==0.0?1.0:0.72+0.28*sin(dist*0.55-ripple*info.w); /* the current, moving along it */\n"
    "  float b=info.x*fill*flow+comet(q0,mask)+comet(q1,mask)+comet(q2,mask)+comet(q3,mask);\n"
    "  if(b<0.004)discard;\n"
    "  finalColor=vec4(col*min(b,2.0)*gain,1.0);\n"
    "}\n";
static Shader shader;static Material material;static Mesh mesh[2];static bool mesh_ready[2],ready;
static int loc_nets,loc_pulse,loc_palette,loc_speed,loc_fill,loc_ripple,loc_gain;

/* ---- the parts -------------------------------------------------------------------------------- */
typedef struct { float x,y,rotation;bool found; } Part;
enum { P_U300,P_U305,P_U700,P_U800,P_U801,P_U802,P_U803,P_S500,P_SW400,P_SW900,P_D401,P_D900,P_D510,P_D511,P_D512,P_DS800,P_DS801,P_DS802,P_DS803,P_COUNT };
static const char *const part_name[P_COUNT]={"U300","U305","U700","U800","U801","U802","U803","S500","SW400","SW900",
    "D401","D900","D510","D511","D512","DS800","DS801","DS802","DS803"};
static Part part[P_COUNT];
static Vector2 digit_right[4],digit_up[4];
static LabStatic parts_static;
/* sizes, mm: body x, y (before the part's rotation), height */
static Vector3 part_size(int i){
    if(i==P_U300)return(Vector3){14,18.5f,2.2f};
    if(i==P_U305)return(Vector3){25.4f,25.4f,1.6f};
    if(i>=P_U700&&i<=P_U803)return(Vector3){4.4f,5.0f,1.2f};
    if(i==P_S500)return(Vector3){12.5f,13.4f,6.5f};
    if(i==P_SW400||i==P_SW900)return(Vector3){6.2f,6.2f,3.5f};
    if(i>=P_D401&&i<=P_D512)return(Vector3){1.25f,2.0f,.8f};
    return(Vector3){9.8f,12.8f,4.5f};
}
static Vector2 part_extent(int i){ /* x, y on the board after the rotation */
    Vector3 s=part_size(i);float r=fmodf(fabsf(part[i].rotation),180.f);
    return r>45&&r<135?(Vector2){s.y,s.x}:(Vector2){s.x,s.y};
}

/* ---- the live model --------------------------------------------------------------------------- */
typedef struct { double at;unsigned char what,index,value; } Change;
enum { CH_DIGIT=1,CH_LEDS,CH_U700_OUT,CH_U700_CFG };
#define CHANGES 192
static Change queue[CHANGES];static int queued;
static struct {
    uint32_t last_seq;int status;double live_since;
    uint8_t digits[4];double seg_since[4][8];bool digits_known;
    uint8_t leds;double led_since[5];uint8_t u700_out,u700_cfg;bool u700_cfg_known;
    uint8_t buttons;double button_since[3];uint8_t ab;double ab_since[2];
    int value;double dial_since;int dial_step;
    double psoc_ready,last_i2c,last_tx;
    double flash[P_COUNT];bool flash_bad[P_COUNT];
    char tag[P_COUNT][40];double tag_at[P_COUNT];bool tag_bad[P_COUNT];
    double cable_start[16];bool cable_to_pi[16];int cable_next;
    LabBoardIO io;double now,prev_now;
    float speed,lag;bool dial_cw;
} M;
static float knob_speed(void){float v=lab_quality("system.sensor_pulse_mm_s",300);return v>=20&&v<=5000?v:300;}
static void schedule(double at,int what,int index,int value){
    if(queued==CHANGES){memmove(queue,queue+1,sizeof(queue[0])*(CHANGES-1));queued--;}
    queue[queued++]=(Change){at,(unsigned char)what,(unsigned char)index,(unsigned char)value};
}
static void set_digit(int d,uint8_t segments,double at){
    for(int k=0;k<8;k++)if((segments>>k&1)&&!(M.digits[d]>>k&1))M.seg_since[d][k]=at;
    M.digits[d]=segments;M.digits_known=true;
}
static void set_leds(uint8_t leds,double at){for(int i=0;i<3;i++)if((leds>>i&1)&&!(M.leds>>i&1))M.led_since[i]=at;M.leds=leds;}
static void apply_due(double now){
    int kept=0;
    for(int i=0;i<queued;i++){
        Change c=queue[i];
        if(c.at>now){queue[kept++]=c;continue;}
        if(c.what==CH_DIGIT)set_digit(c.index,c.value,c.at);
        else if(c.what==CH_LEDS)set_leds(c.value,c.at);
        else if(c.what==CH_U700_OUT){
            uint8_t was=M.u700_out;M.u700_out=c.value;
            if((c.value&2)&&!(was&2))M.led_since[3]=c.at; /* P1: D511 */
            if((c.value&1)&&!(was&1))M.led_since[4]=c.at; /* P0: D512 */
            uint8_t leds=(uint8_t)((c.value>>7&1)|(c.value>>5&2)|(c.value>>3&4)); /* P7 D401, P6 D900, P5 D510 */
            set_leds(leds,c.at);
        }else if(c.what==CH_U700_CFG){M.u700_cfg=c.value;M.u700_cfg_known=true;}
    }
    queued=kept;
}
static void add_pulse(int net,double start,float intensity,int bit){
    if(net<0||!nets[net].present||nets[net].group<0)return;
    LiveNet *n=&nets[net];int slot=0;
    for(int k=1;k<PULSES;k++)if(n->pulse[k].end<n->pulse[slot].end)slot=k;
    n->pulse[slot]=(Pulse){start,start+n->max_dist/M.speed+.55,intensity,bit};
}
static void cable_pulse(double start,bool to_pi){M.cable_start[M.cable_next]=start;M.cable_to_pi[M.cable_next]=to_pi;M.cable_next=(M.cable_next+1)%16;}
#define CABLE_SECONDS .7
static double travel(int net,int target){ /* seconds from the driver to a receiver */
    if(net<0||!nets[net].present)return 0;
    float d=target>=0&&target<nets[net].target_count?nets[net].to_target[target]:nets[net].max_dist;
    return d/M.speed;
}
static void tag(int p,double at,bool bad,const char *text){snprintf(M.tag[p],sizeof(M.tag[p]),"%s",text);M.tag_at[p]=at;M.tag_bad[p]=bad;}
static int expander_part(int address){
    if(address==0x20||address==0x38)return P_U700;           /* TCA9534 0x20; a TCA9534A would sit at 0x38 */
    if(address>=0x24&&address<=0x27)return P_U800+(address-0x24);
    if(address>=0x3C&&address<=0x3F)return P_U800+(address-0x3C);
    return -1;
}
static void event(const LabBoardEvent *e){
    double ta=e->host_seconds,lag=M.lag;
    if(e->kind!=LAB_BEV_SENT){ /* every line came up the UART: TX from the PSoC to the KitProg3, then the cable */
        double vt=fmax(ta,M.last_tx+.045);if(vt>ta+lag)vt=ta+lag;M.last_tx=vt;
        add_pulse(N_TX,vt,e->kind==LAB_BEV_HEARTBEAT?.45f:.9f,1);cable_pulse(vt+travel(N_TX,0),true);
        M.flash[P_U305]=fmax(M.flash[P_U305],vt+travel(N_TX,0));
    }
    switch(e->kind){
    case LAB_BEV_ENC:{
        int changed=(M.ab^e->a)&3;if(!changed)changed=3;
        if(changed&2){add_pulse(N_ENC_A,ta,1,1);if(!(e->a&2))M.ab_since[0]=ta;}
        if(changed&1){add_pulse(N_ENC_B,ta,1,1);if(!(e->a&1))M.ab_since[1]=ta;}
        M.ab=e->a;M.psoc_ready=fmax(M.psoc_ready,ta+travel(changed&2?N_ENC_A:N_ENC_B,0));
        break;}
    case LAB_BEV_DETENT:
        M.dial_since=fmax(ta,M.psoc_ready);M.dial_step=e->a==1?1:-1;M.value=e->value;
        M.flash[P_U300]=fmax(M.flash[P_U300],M.dial_since);
        {char t[40];snprintf(t,sizeof(t),"DIAL %s > %d",e->a==1?"+1":"-1",e->value);tag(P_S500,ta,false,t);}
        break;
    case LAB_BEV_BUTTON:{
        int net=e->a==LAB_BOARD_BTN_DIAL?N_PUSH:e->a==LAB_BOARD_BTN_S400?N_S400:N_S900;
        add_pulse(net,ta,1,1);M.psoc_ready=fmax(M.psoc_ready,ta+travel(net,0));
        if(e->b)M.buttons|=(uint8_t)(1u<<e->a);else M.buttons&=(uint8_t)~(1u<<e->a);
        M.button_since[e->a]=ta;M.flash[P_U300]=fmax(M.flash[P_U300],ta+travel(net,0));
        static const char *const names[3]={"DIAL PUSH","SW400","SW900"};static const char *const pins[3]={"P10.6","P10.5","P10.2"};
        char t[40];snprintf(t,sizeof(t),"%s %s  IRQ %s",names[e->a],e->b?"DOWN":"UP",pins[e->a]);
        tag(e->a==LAB_BOARD_BTN_DIAL?P_S500:e->a==LAB_BOARD_BTN_S400?P_SW400:P_SW900,ta,false,t);
        break;}
    case LAB_BEV_I2C:{
        int p=expander_part(e->a),bit=p==P_U700?1:p>=P_U800&&p<=P_U803?2<<(p-P_U800):0,target=p==P_U700?0:p>=P_U800?1+(p-P_U800):-1;
        double vt=fmax(ta,fmax(M.psoc_ready,M.last_i2c+.12));if(vt>ta+lag)vt=ta+lag;M.last_i2c=vt;
        add_pulse(N_SDA,vt,e->c?1:.6f,bit);add_pulse(N_SCL,vt,.7f,bit);
        double arrive=vt+(target>=0?travel(N_SDA,target):travel(N_SDA,-1));
        if(p>=0){M.flash[p]=fmax(M.flash[p],arrive);M.flash_bad[p]=!e->c;}
        if(e->b>=2&&e->c){
            if(e->data[0]==1&&p>=P_U800&&p<=P_U803)schedule(arrive,CH_DIGIT,p-P_U800,(uint8_t)~e->data[1]); /* segments active low */
            else if(e->data[0]==1&&p==P_U700)schedule(arrive,CH_U700_OUT,0,e->data[1]);
            else if(e->data[0]==3&&p==P_U700)schedule(arrive,CH_U700_CFG,0,e->data[1]);
        }
        if(p>=0){
            char t[40];int n=snprintf(t,sizeof(t),"%s 0x%02X W",part_name[p],e->a);
            for(int i=0;i<e->b&&i<6&&n<(int)sizeof(t)-4;i++)n+=snprintf(t+n,sizeof(t)-(size_t)n," %02X",e->data[i]);
            if(!e->c)snprintf(t+n,sizeof(t)-(size_t)n," NACK");
            tag(p,arrive,!e->c,t);
        }
        break;}
    case LAB_BEV_LEDS:{double last=ta;for(int i=0;i<queued;i++)if(queue[i].what==CH_U700_OUT&&queue[i].at>last)last=queue[i].at;schedule(last,CH_LEDS,0,e->a&7);break;}
    case LAB_BEV_DIGITS:{
        double last=ta;for(int i=0;i<queued;i++)if(queue[i].what==CH_DIGIT&&queue[i].at>last)last=queue[i].at;
        for(int d=0;d<4;d++)schedule(last,CH_DIGIT,d,e->data[d]);M.value=e->value;break;}
    case LAB_BEV_HEARTBEAT:
        /* the board's own view every 500 ms: buttons and contacts (a lost line heals here) */
        for(int i=0;i<3;i++)if(((e->b>>i)&1)!=((M.buttons>>i)&1)){M.button_since[i]=ta;}
        M.buttons=e->b&7;
        if(((e->c^M.ab)&2)&&!(e->c&2))M.ab_since[0]=ta;
        if(((e->c^M.ab)&1)&&!(e->c&1))M.ab_since[1]=ta;
        M.ab=e->c&3;M.value=e->value;
        if(!queued&&(e->a&7)!=M.leds)set_leds(e->a&7,ta);
        break;
    case LAB_BEV_HELLO:M.value=e->value;break;
    case LAB_BEV_ERROR:tag(P_U300,ta,true,e->raw[0]?e->raw+(strncmp(e->raw,"@ERR ",5)?0:5):"ERR");break;
    case LAB_BEV_SENT:
        /* the Pi's command down the cable, then RX from the KitProg3 into the PSoC */
        cable_pulse(ta,false);add_pulse(N_RX,ta+CABLE_SECONDS,.9f,1);M.flash[P_U305]=fmax(M.flash[P_U305],ta+CABLE_SECONDS);
        break;
    default:break;
    }
}
static void resync(const LabBoardIO *io,double now){
    queued=0;
    for(int d=0;d<4;d++)M.digits[d]=io->segments[d];
    M.digits_known=io->segments[0]|io->segments[1]|io->segments[2]|io->segments[3];
    M.leds=io->leds&7;M.buttons=io->buttons&7;M.ab=io->enc_ab&3;M.value=io->value;
    for(int d=0;d<4;d++)for(int k=0;k<8;k++)M.seg_since[d][k]=now-10;
    for(int i=0;i<5;i++)M.led_since[i]=now-10;
    (void)now;
}
void sensor_live_update(const LabBoardIO *io,double now){
    if(!ready||!io)return;
    M.speed=knob_speed();M.lag=lab_quality("system.sensor_lag_s",.5f);if(M.lag<0)M.lag=0;
    /* system.sensor_dial_cw (original 0): the pointer turns clockwise, seen from above, as the value counts up
     * (control_board_fw/source/ctl_logic.h: +1 is a clockwise detent); 0 kept the old counter-clockwise turn. */
    M.dial_cw=lab_quality("system.sensor_dial_cw",0)>=.5f;
    M.prev_now=M.now;M.now=now;
    int was=M.status;M.status=io->status;
    if(io->status==LAB_BOARD_LIVE&&was!=LAB_BOARD_LIVE)M.live_since=now;
    /* new events since the last frame; a gap (a phase that did not draw the board) is healed from the state */
    uint32_t newest=io->count?io->events[io->count-1].seq:0;
    if(newest<M.last_seq)M.last_seq=0; /* the link started again */
    bool gap=io->count&&io->events[0].seq>M.last_seq+1&&M.last_seq!=0;
    if(M.last_seq==0&&io->count)gap=true;
    if(gap)resync(io,now);
    for(uint32_t i=0;i<io->count;i++){const LabBoardEvent *e=&io->events[i];if(e->seq>M.last_seq){if(!gap||now-e->host_seconds<1.5)event(e);M.last_seq=e->seq;}}
    M.io=*io;
    apply_due(now);
}

/* ---- per frame: the nets' light ------------------------------------------------------------------ */
static void goal(int net,float level,double since){ /* every frame, from the state: how bright, and since when (it fills from its driver) */
    if(net<0)return;nets[net].goal=level;nets[net].on_since=since;
}
static float segment_current(void){
    int lit=0;for(int d=0;d<4;d++)for(int k=0;k<8;k++)lit+=M.digits[d]>>k&1;
    for(int i=0;i<3;i++)lit+=(M.leds>>i&1)*2;
    return fminf(1,lit/26.f);
}
static void frame_goals(double now){
    bool live=M.status==LAB_BOARD_LIVE;
    for(int i=0;i<net_count;i++)nets[i].goal=0;
    if(!live){goal(N_PROG,M.status==LAB_BOARD_PORT?.45f:0,now);return;}
    float fill=M.speed*1.0f;
    for(int d=0;d<4;d++)for(int k=0;k<8;k++){
        bool on=M.digits[d]>>k&1;double s=M.seg_since[d][k];
        int a=N_SEG[d][k][0],b=N_SEG[d][k][1];
        if(on){goal(a,.85f,s);goal(b,.85f,s+(a>=0?nets[a].max_dist/fill:0));}
    }
    for(int i=0;i<5;i++){
        bool on=i<3?(M.leds>>i&1):(M.u700_cfg_known&&!(M.u700_cfg>>(i==3?1:0)&1)&&(M.u700_out>>(i==3?1:0)&1));
        if(on){goal(N_LED[i][0],.9f,M.led_since[i]);goal(N_LED[i][1],.9f,M.led_since[i]+nets[N_LED[i][0]].max_dist/fill);}
    }
    if(M.buttons&2){goal(N_S400,.6f,M.button_since[1]);goal(N_S400R,.9f,M.button_since[1]);}
    if(M.buttons&4){goal(N_S900,.6f,M.button_since[2]);goal(N_S900R,.9f,M.button_since[2]);}
    if(M.buttons&1)goal(N_PUSH,.9f,M.button_since[0]);
    if(!(M.ab&2))goal(N_ENC_A,.75f,M.ab_since[0]);
    if(!(M.ab&1))goal(N_ENC_B,.75f,M.ab_since[1]);
    if((M.ab&3)!=3)goal(N_ENC_C,.75f,fmin(M.ab_since[0],M.ab_since[1]));
    float current=segment_current();
    goal(N_V3P3,.20f+.35f*current,M.live_since);goal(N_GND,.10f+.20f*current,M.live_since);goal(N_PROG,.45f,M.live_since);
}
static bool any_light;
static void frame_levels(double now){
    float dt=(float)fmax(0,fmin(.1,now-M.prev_now));any_light=false;
    for(int i=0;i<net_count;i++){
        LiveNet *n=&nets[i];
        if(n->goal>=n->level)n->level=n->goal;else n->level=fmaxf(n->goal,n->level-dt*5);
        if(n->level>.002f)any_light=true;
        for(int k=0;k<PULSES&&!any_light;k++)if(now>=n->pulse[k].start&&now<=n->pulse[k].end)any_light=true;
    }
}
static double frame_done=-1;
static void frame(void){
    if(frame_done==M.now)return;
    frame_done=M.now;frame_goals(M.now);frame_levels(M.now);
}
void sensor_live_draw_layer(int raw,Matrix at,float alpha){
    if(!ready||alpha<=.01f)return;
    frame();
    int which=raw==1?0:raw==32?1:-1;if(which<0||!mesh_ready[which])return;
    /* Nothing lit: no draw, except once per mesh (system.prewarm's off-screen frames reach here first),
     * so that the shader and the buffers are ready before the show needs them (every net is dropped
     * in the vertex shader then: no pixel). */
    static bool warmed[2];
    if(!any_light&&warmed[which])return;
    warmed[which]=true;
    static float state[MAX_NETS*4],pulses[PULSE_NETS*4*4],colours[8*3];
    double now=M.now;
    for(int i=0;i<MAX_NETS;i++){
        float *s=&state[4*i];
        if(i>=net_count){s[0]=s[1]=s[2]=0;s[3]=-1;continue;}
        const LiveNet *n=&nets[i];
        s[0]=n->level*alpha;s[1]=(float)fmin(1e4,fmax(0,now-n->on_since));s[2]=(float)(n->cls+10*(n->flow+1));s[3]=(float)n->group;
        if(n->group>=0)for(int k=0;k<PULSES;k++){
            const Pulse *p=&n->pulse[k];float *q=&pulses[4*(n->group*PULSES+k)];
            bool on=p->end>p->start&&now>=p->start&&now<=p->end;
            q[0]=on?(float)(now-p->start):-1;q[1]=p->intensity*alpha;q[2]=(float)p->bit;q[3]=(float)(p->end-p->start);
        }
    }
    for(int g=group_count;g<PULSE_NETS;g++)for(int k=0;k<PULSES;k++)pulses[4*(g*PULSES+k)]=-1;
    for(int c=0;c<8;c++){Color k=palette[c<C_COUNT?c:0];colours[3*c]=k.r/255.f;colours[3*c+1]=k.g/255.f;colours[3*c+2]=k.b/255.f;}
    float speed=M.speed,fill=M.speed,ripple=(float)fmod(now*7.0,2*PI*100),gain=lab_quality("system.sensor_glow",1);
    SetShaderValueV(shader,loc_nets,state,SHADER_UNIFORM_VEC4,MAX_NETS);
    SetShaderValueV(shader,loc_pulse,pulses,SHADER_UNIFORM_VEC4,PULSE_NETS*PULSES);SetShaderValueV(shader,loc_palette,colours,SHADER_UNIFORM_VEC3,8);
    SetShaderValue(shader,loc_speed,&speed,SHADER_UNIFORM_FLOAT);SetShaderValue(shader,loc_fill,&fill,SHADER_UNIFORM_FLOAT);
    SetShaderValue(shader,loc_ripple,&ripple,SHADER_UNIFORM_FLOAT);SetShaderValue(shader,loc_gain,&gain,SHADER_UNIFORM_FLOAT);
    rlDrawRenderBatchActive();
    BeginBlendMode(BLEND_ADDITIVE);
    Matrix lifted=at;lifted.m14+=.03f;
    DrawMesh(mesh[which],material,lifted);
    EndBlendMode();
}
float sensor_live_power(void){
    if(!ready||M.status!=LAB_BOARD_LIVE)return 0;
    return .35f+.65f*segment_current();
}

/* ---- the parts layer -------------------------------------------------------------------------- */
static Vector3 at3(Vector3 origin,float x,float y,float z){return(Vector3){origin.x+x,origin.y+y,origin.z+z};}
static Color fade(Color c,float a){c.a=(unsigned char)(255*fmaxf(0,fminf(1,a)));return c;}
/* A 7-segment digit: segment k's outline in the digit's own millimetres (x right, y up), slanted. */
#define DIGIT_H 9.0f
#define DIGIT_W 5.0f
#define SEG_T 1.05f
static int segment_outline(int k,Vector2 *out,float grow){
    const float h=DIGIT_H*.5f-SEG_T*.5f,w=DIGIT_W*.5f-SEG_T*.5f,t=SEG_T*.5f+grow,gap=.16f-grow*.5f;
    if(k==7){for(int i=0;i<8;i++){float a=2*PI*i/8;out[i]=(Vector2){DIGIT_W*.5f+SEG_T*.95f+(SEG_T*.55f+grow)*cosf(a),-h+(SEG_T*.55f+grow)*sinf(a)};}}
    else{
        Vector2 p,q;
        if(k==0){p=(Vector2){-w,h};q=(Vector2){w,h};}else if(k==6){p=(Vector2){-w,0};q=(Vector2){w,0};}else if(k==3){p=(Vector2){-w,-h};q=(Vector2){w,-h};}
        else if(k==1){p=(Vector2){w,h};q=(Vector2){w,0};}else if(k==2){p=(Vector2){w,0};q=(Vector2){w,-h};}
        else if(k==4){p=(Vector2){-w,0};q=(Vector2){-w,-h};}else{p=(Vector2){-w,h};q=(Vector2){-w,0};}
        Vector2 d=Vector2Normalize(Vector2Subtract(q,p)),n={-d.y,d.x};
        p=Vector2Add(p,Vector2Scale(d,gap));q=Vector2Subtract(q,Vector2Scale(d,gap));
        out[0]=p;out[1]=Vector2Add(Vector2Add(p,Vector2Scale(d,t)),Vector2Scale(n,t));out[2]=Vector2Add(Vector2Subtract(q,Vector2Scale(d,t)),Vector2Scale(n,t));
        out[3]=q;out[4]=Vector2Subtract(Vector2Subtract(q,Vector2Scale(d,t)),Vector2Scale(n,t));out[5]=Vector2Subtract(Vector2Add(p,Vector2Scale(d,t)),Vector2Scale(n,t));
    }
    int count=k==7?8:6;
    for(int i=0;i<count;i++)out[i].x+=out[i].y*.105f-.45f; /* slant; centred with the point */
    return count;
}
static Vector3 digit_point(int d,Vector2 local,Vector3 origin,float z){
    const Part *p=&part[P_DS800+d];
    Vector2 w=Vector2Add((Vector2){p->x,p->y},Vector2Add(Vector2Scale(digit_right[d],local.x),Vector2Scale(digit_up[d],local.y)));
    return at3(origin,w.x,w.y,z);
}
static void draw_segment(int d,int k,Vector3 origin,float z,Color c,float grow){
    Vector2 o[8];int n=segment_outline(k,o,grow);Vector2 mid={0,0};for(int i=0;i<n;i++)mid=Vector2Add(mid,o[i]);mid=Vector2Scale(mid,1.f/n);
    Vector3 m=digit_point(d,mid,origin,z);
    for(int i=0;i<n;i++){Vector3 a=digit_point(d,o[i],origin,z),b=digit_point(d,o[(i+1)%n],origin,z);DrawTriangle3D(m,a,b,c);}
}
#define FACE_Z 4.5f /* the displays' faces above the top copper (the parts layer) */
static void box_lines(Vector3 c,Vector3 s,Color col){DrawCubeWiresV(c,s,col);}
static void bake_parts(void){
    lab_static_begin();
    Vector3 zero={0,0,0};
    for(int i=0;i<P_COUNT;i++){
        if(!part[i].found)continue;
        Vector3 s=part_size(i);Vector2 e=part_extent(i);
        if(i>=P_DS800){
            int d=i-P_DS800;
            /* the display: a dark face at its height, its edges, every segment faintly (an unlit display shows its digit) */
            Vector2 hw={e.x*.5f,e.y*.5f};
            Vector3 a=at3(zero,part[i].x-hw.x,part[i].y-hw.y,FACE_Z),b=at3(zero,part[i].x+hw.x,part[i].y-hw.y,FACE_Z),c=at3(zero,part[i].x+hw.x,part[i].y+hw.y,FACE_Z),f=at3(zero,part[i].x-hw.x,part[i].y+hw.y,FACE_Z);
            Color face={14,6,6,255};
            DrawTriangle3D(a,b,c,fade(face,.80f));DrawTriangle3D(a,c,f,fade(face,.80f));
            lab_static_collect();
            for(int k=0;k<8;k++)draw_segment(d,k,zero,FACE_Z+.02f,(Color){80,18,14,150},0);
            lab_static_collect();
            Color edge={120,70,60,190};
            DrawLine3D(a,b,edge);DrawLine3D(b,c,edge);DrawLine3D(c,f,edge);DrawLine3D(f,a,edge);
            for(int k=0;k<4;k++){Vector3 top=k==0?a:k==1?b:k==2?c:f,low=top;low.z=.3f;DrawLine3D(low,top,fade(edge,.55f));}
        }else if(i>=P_D401&&i<=P_D512){
            DrawCubeV(at3(zero,part[i].x,part[i].y,s.z*.5f),(Vector3){e.x,e.y,s.z},(Color){30,60,40,140});
            box_lines(at3(zero,part[i].x,part[i].y,s.z*.5f),(Vector3){e.x,e.y,s.z},(Color){90,170,120,170});
        }else{
            Color line=i==P_S500||i==P_SW400||i==P_SW900?(Color){200,150,90,150}:(Color){140,190,170,120};
            box_lines(at3(zero,part[i].x,part[i].y,s.z*.5f),(Vector3){e.x,e.y,s.z},line);
            if(i==P_S500){
                /* the shaft */
                DrawCylinderWiresEx(at3(zero,part[i].x,part[i].y,s.z),at3(zero,part[i].x,part[i].y,s.z+6.5f),3,3,16,line);
            }
            if(i==P_SW400||i==P_SW900)DrawCylinderWiresEx(at3(zero,part[i].x,part[i].y,s.z),at3(zero,part[i].x,part[i].y,s.z+1.0f),1.75f,1.75f,12,line);
        }
        lab_static_collect();
    }
    parts_static=lab_static_end();
}
static void glow_box(Vector3 c,Vector3 s,Color col,float a){
    if(a<=.01f)return;
    DrawCubeV(c,s,fade(col,.18f*a));DrawCubeWiresV(c,s,fade(col,.9f*a));
    DrawCubeWiresV(c,(Vector3){s.x+.6f,s.y+.6f,s.z+.3f},fade(col,.45f*a));
}
static void pool(Vector3 p,float r,Color c){ /* a flat disc of light, brightest at its centre */
    Color rim=c;rim.a=0;
    for(int k=0;k<10;k++){float u=2*PI*k/10,v=2*PI*(k+1)/10;
        rlBegin(RL_TRIANGLES);rlColor4ub(c.r,c.g,c.b,c.a);rlVertex3f(p.x,p.y,p.z);
        rlColor4ub(rim.r,rim.g,rim.b,0);rlVertex3f(p.x+r*cosf(u),p.y+r*sinf(u),p.z);rlVertex3f(p.x+r*cosf(v),p.y+r*sinf(v),p.z);rlEnd();}
}
static void led_glow(Vector3 p,Color c,float a){
    if(a<=.01f)return;
    DrawSphereEx(p,.65f,3,6,fade(c,.8f*a));
    pool((Vector3){p.x,p.y,p.z-.55f},4.2f,fade(c,.45f*a));
    pool((Vector3){p.x,p.y,p.z+.1f},1.5f,fade((Color){200,255,215,255},.6f*a));
}
void sensor_live_draw_parts(Vector3 origin,float top,float alpha,bool top_visible){
    if(!ready||alpha<=.01f||!top_visible)return;
    frame();
    double now=M.now;bool live=M.status==LAB_BOARD_LIVE;
    Vector3 base={origin.x,origin.y,origin.z+top};
    rlDrawRenderBatchActive();rlDisableBackfaceCulling();rlDisableDepthMask();
    if(parts_static.vao)lab_static_draw(&parts_static,MatrixTranslate(base.x,base.y,base.z),WHITE,alpha,LAB_STATIC_ALL);
    rlDrawRenderBatchActive();
    BeginBlendMode(BLEND_ADDITIVE);
    float fill=M.speed;
    /* the digits */
    for(int d=0;d<4&&live;d++){
        if(!part[P_DS800+d].found)continue;
        for(int k=0;k<8;k++){
            if(!(M.digits[d]>>k&1))continue;
            double since=M.seg_since[d][k]+(nets[N_SEG[d][k][0]].max_dist+nets[N_SEG[d][k][1]].max_dist)/fill;
            float on=(float)fmin(1,fmax(0,(now-since)/.08));if(on<=0)continue;
            draw_segment(d,k,base,FACE_Z+.05f,fade((Color){255,52,36,255},on*alpha),0);
            draw_segment(d,k,base,FACE_Z+.04f,fade((Color){255,40,24,255},.30f*on*alpha),.42f);
            draw_segment(d,k,base,FACE_Z+.03f,fade((Color){255,30,20,255},.12f*on*alpha),1.1f);
        }
    }
    /* the LEDs (green), lit once their current has run the path */
    static const int led_part[5]={P_D401,P_D900,P_D510,P_D511,P_D512};
    for(int i=0;i<5&&live;i++){
        int p=led_part[i];if(!part[p].found)continue;
        bool on=i<3?(M.leds>>i&1):(M.u700_cfg_known&&!(M.u700_cfg>>(i==3?1:0)&1)&&(M.u700_out>>(i==3?1:0)&1));
        if(!on)continue;
        double since=M.led_since[i]+(nets[N_LED[i][0]].max_dist+nets[N_LED[i][1]].max_dist)/fill;
        float a=(float)fmin(1,fmax(0,(now-since)/.08));
        led_glow(at3(base,part[p].x,part[p].y,1.2f),palette[C_LED],a*alpha);
    }
    /* the inputs: held buttons, the dial's pointer (turns with the number), a push */
    if(live&&part[P_S500].found){
        Vector3 s=part_size(P_S500);float angle=(M.dial_cw?-1.f:1.f)*(float)(M.value>=0?M.value:0)*15*DEG2RAD+PI/2;   /* 24 detents: 15 degrees each */
        Vector3 c=at3(base,part[P_S500].x,part[P_S500].y,s.z+6.6f);
        float turned=(float)fmax(0,1-(now-M.dial_since)/.6);
        Color amber=palette[C_INPUT];
        DrawLine3D(c,Vector3Add(c,(Vector3){2.7f*cosf(angle),2.7f*sinf(angle),0}),fade(amber,(.55f+.45f*turned)*alpha));
        DrawCircle3D(c,3.0f,(Vector3){1,0,0},0,fade(amber,(.25f+.6f*turned)*alpha));
        if(M.buttons&1)DrawCylinderEx(at3(base,part[P_S500].x,part[P_S500].y,s.z),c,3,3,16,fade(amber,.22f*alpha));
    }
    for(int b=1;b<3&&live;b++){
        int p=b==1?P_SW400:P_SW900;if(!part[p].found||!(M.buttons>>b&1))continue;
        Vector3 s=part_size(p);
        DrawCylinderEx(at3(base,part[p].x,part[p].y,s.z),at3(base,part[p].x,part[p].y,s.z+.5f),1.75f,1.75f,12,fade(palette[C_INPUT],.55f*alpha));
        DrawCylinderEx(at3(base,part[p].x,part[p].y,s.z),at3(base,part[p].x,part[p].y,s.z+.4f),3.0f,3.0f,12,fade(palette[C_INPUT],.12f*alpha));
    }
    /* the chips an event has just reached */
    for(int p=0;p<=P_U803;p++){
        if(!part[p].found)continue;
        float a=(float)(now>=M.flash[p]?fmax(0,1-(now-M.flash[p])/.45):0);if(a<=0)continue;
        Vector3 s=part_size(p);Vector2 e=part_extent(p);
        Color c=M.flash_bad[p]?(Color){255,70,90,255}:p==P_U305?palette[C_UART]:p==P_U300?(Color){150,230,255,255}:palette[C_I2C];
        glow_box(at3(base,part[p].x,part[p].y,s.z*.5f),(Vector3){e.x,e.y,s.z},c,a*alpha*(p==P_U305?.4f:1)); /* the KitProg3 module is large: a softer flash */
    }
    EndBlendMode();
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}

/* ---- tags, status, the cable --------------------------------------------------------------------- */
static Rectangle placed[P_COUNT];static int placed_count;   /* the tags of the last call (sensor_live_tag_rects) */
void sensor_live_tags(Camera3D camera,Rectangle area,Vector3 origin,float top,Font mono,float fade_all,float px){
    placed_count=0;
    if(!ready||fade_all<=.01f)return;
    double now=M.now;
    for(int p=0;p<P_COUNT;p++){
        if(!part[p].found||!M.tag[p][0])continue;
        double age=now-M.tag_at[p];if(age<0||age>2.2)continue;
        float a=(float)(fmin(1,age/.12)*(1-fmax(0,(age-1.6)/.6)))*fade_all;if(a<=.01f)continue;
        Vector3 s=part_size(p);Vector3 w=at3(origin,part[p].x,part[p].y,top+s.z+(p==P_S500?7:2));
        if(Vector3DotProduct(Vector3Subtract(w,camera.position),Vector3Subtract(camera.target,camera.position))<=0)continue;
        Vector2 at=GetWorldToScreenEx(w,camera,(int)area.width,(int)area.height);at.x+=area.x;at.y+=area.y;
        if(at.x<20||at.x>area.x+area.width-20||at.y<175||at.y>area.y+area.height-230)continue;
        Vector2 size=MeasureTextEx(mono,M.tag[p],px,.5f);
        Vector2 box={at.x+14,at.y-34};if(box.x+size.x+14>area.x+area.width-20)box.x=at.x-14-size.x-12;
        for(int moved=1;moved;){ /* stack above any tag already drawn there */
            moved=0;Rectangle me={box.x-8,box.y-5,size.x+16,size.y+10};
            for(int i=0;i<placed_count;i++)if(CheckCollisionRecs(me,placed[i])){box.y=placed[i].y-size.y-6;moved=1;break;}
        }
        if(box.y<175)continue;
        placed[placed_count++]=(Rectangle){box.x-8,box.y-5,size.x+16,size.y+10};
        Color c=M.tag_bad[p]?(Color){255,90,100,255}:p==P_S500||p==P_SW400||p==P_SW900?palette[C_INPUT]:p==P_U300?(Color){150,230,255,255}:palette[C_I2C];
        DrawLineEx(at,(Vector2){box.x+(box.x>at.x?0:size.x+12),box.y+12},1.5f,fade(c,.7f*a));
        DrawRectangle((int)box.x-6,(int)box.y-3,(int)size.x+12,(int)size.y+6,fade(BLACK,.82f*a));
        DrawRectangleLines((int)box.x-6,(int)box.y-3,(int)size.x+12,(int)size.y+6,fade(c,.5f*a));
        DrawTextEx(mono,M.tag[p],(Vector2){box.x,box.y},px,.5f,fade(c,a));
    }
}
int sensor_live_tag_rects(Rectangle *out,int max){
    int n=0;for(;n<placed_count&&n<max;n++)out[n]=placed[n];
    return n;
}
void sensor_live_status(char *title,size_t title_size,char *line,size_t line_size,char *counts,size_t counts_size,int *level){
    const LabBoardIO *io=&M.io;
    *level=io->status==LAB_BOARD_LIVE?2:io->status==LAB_BOARD_PORT?1:0;
    if(io->status==LAB_BOARD_LIVE){
        snprintf(title,title_size,"LIVE  %s",io->firmware[0]?io->firmware:"");
        snprintf(line,line_size,"Turn the dial / press SW400, SW900 / push the dial to pause");
    }else if(io->status==LAB_BOARD_PORT){
        snprintf(title,title_size,"PORT OPEN / BOARD SILENT");
        snprintf(line,line_size,io->bad_lines?"Lines arrive but none parse: other firmware?":"The PSoC is silent: board not powered?");
    }else{
        snprintf(title,title_size,"NO BOARD");
#ifdef __linux__
        snprintf(line,line_size,"No KitProg3 serial port: plug the control board's USB into the Pi");
#else
        snprintf(line,line_size,"No KitProg3 serial port (LAB_BOARD_PORT names one)");
#endif
    }
    if(io->status==LAB_BOARD_ABSENT&&!io->lines)snprintf(counts,counts_size,"KITPROG3 USB-UART / 115200 8N1");
    else snprintf(counts,counts_size,"%s / I2C %u writes, %u errors / %u lines%s",io->port[0]?io->port:"(port closed)",io->i2c_writes,io->i2c_errors,io->lines,
        io->bad_lines?TextFormat(", %u bad",io->bad_lines):"");
}
int sensor_live_cable(float *along,int *toward_pi,int max){
    if(!ready)return 0;
    int n=0;double now=M.now;
    for(int i=0;i<16&&n<max;i++){
        double age=now-M.cable_start[i];if(M.cable_start[i]<=0||age<0||age>CABLE_SECONDS)continue;
        float u=(float)(age/CABLE_SECONDS);along[n]=M.cable_to_pi[i]?u:1-u;toward_pi[n]=M.cable_to_pi[i];n++;
    }
    return n;
}

/* ---- start and end ---------------------------------------------------------------------------------- */
bool sensor_live_init(const PcbBoard *b){
    sensor_live_close();
    if(!b||!b->valid)return false;
    memset(&M,0,sizeof(M));M.value=-1;M.speed=knob_speed();
    define_nets();
    for(int i=0;i<P_COUNT;i++){
        part[i].found=false;
        for(int c=0;c<b->component_count;c++)if(!strcmp(b->components[c].designator,part_name[i])){part[i].x=b->components[c].x;part[i].y=b->components[c].y;part[i].rotation=b->components[c].rotation;part[i].found=true;break;}
    }
    /* each display's orientation from its pads: pin 1 (E) bottom left, pin 5 (DP) bottom right, pin 10 (G) top left */
    for(int d=0;d<4;d++){
        digit_right[d]=(Vector2){1,0};digit_up[d]=(Vector2){0,1};
        Vector2 pin[11];bool have[11]={0};
        for(int k=1;k<=10;k++){
            char name[24];snprintf(name,sizeof(name),"NetDS80%d_%d",d,k);int id=-1;
            for(int i=0;i<b->net_count;i++)if(!strcmp(b->nets[i].name,name)){id=b->nets[i].id;break;}
            float best=1e9f;
            for(int i=0;id>=0&&i<b->count;i++){const PcbPrimitive *p=&b->items[i];if(p->kind!=PCB_PAD_SHAPE||p->net!=id||p->layer!=1)continue;
                float dd=hypotf(p->x-part[P_DS800+d].x,p->y-part[P_DS800+d].y);if(dd<best){best=dd;pin[k]=(Vector2){p->x,p->y};have[k]=true;}}
        }
        if(have[1]&&have[5]&&have[10]){digit_right[d]=Vector2Normalize(Vector2Subtract(pin[5],pin[1]));digit_up[d]=Vector2Normalize(Vector2Subtract(pin[10],pin[1]));}
    }
    int by_class[C_COUNT]={0};
    for(int i=0;i<net_count;i++){int before=buf[0].count+buf[1].count;build_net(b,i);by_class[nets[i].cls]+=buf[0].count+buf[1].count-before;}
    int vertices=0;
    for(int l=0;l<2;l++){
        mesh_ready[l]=false;if(!buf[l].count)continue;
        Mesh m={0};m.vertexCount=buf[l].count;m.triangleCount=buf[l].count/3;
        m.vertices=buf[l].pos;m.texcoords=buf[l].uv;m.colors=buf[l].rgba;buf[l]=(Buf){0};
        UploadMesh(&m,false);mesh[l]=m;mesh_ready[l]=m.vaoId!=0;vertices+=m.vertexCount;
    }
    free(gnode);gnode=NULL;gnodes=gnode_cap=0;free(gedge);gedge=NULL;gedges=gedge_cap=0;
    free(gdist);gdist=NULL;free(gprev);gprev=NULL;free(gmask);gmask=NULL;
    shader=LoadShaderFromMemory(vertex_shader,fragment_shader);
    if(!shader.id||shader.id==rlGetShaderIdDefault()){fprintf(stderr,"Sensor board: live shader unavailable\n");shader=(Shader){0};}
    else{
        loc_nets=GetShaderLocation(shader,"net_state");loc_pulse=GetShaderLocation(shader,"pulse");
        loc_palette=GetShaderLocation(shader,"palette");loc_speed=GetShaderLocation(shader,"speed");loc_fill=GetShaderLocation(shader,"fill_speed");
        loc_ripple=GetShaderLocation(shader,"ripple");loc_gain=GetShaderLocation(shader,"gain");
        material=LoadMaterialDefault();material.shader=shader;
    }
    bake_parts();
    int present=0;for(int i=0;i<net_count;i++)present+=nets[i].present;
    printf("Sensor board live: %d of %d nets, %d vertices (I2C %d, inputs %d, UART %d, LEDs %d, segments %d, V3P3 %d, GND %d), shader %s\n",
        present,net_count,vertices,by_class[C_I2C],by_class[C_INPUT],by_class[C_UART],by_class[C_LED],by_class[C_SEGMENT],by_class[C_POWER],by_class[C_GROUND],shader.id?"ok":"missing");
    ready=shader.id!=0;
    return ready;
}
void sensor_live_close(void){
    for(int l=0;l<2;l++){if(mesh_ready[l])UnloadMesh(mesh[l]);mesh_ready[l]=false;free(buf[l].pos);free(buf[l].uv);free(buf[l].rgba);buf[l]=(Buf){0};}
    if(shader.id){UnloadShader(shader);shader=(Shader){0};}
    if(material.maps){MemFree(material.maps);material=(Material){0};}
    lab_static_unload(&parts_static);
    ready=false;
}

#include "pcb.h"
#include "raymath.h"
#include "rlgl.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct { float *v; size_t count,capacity; } Vertices;
static Material material;
static bool material_ready;
/* Tessellation detail. 0 is the full detail pcb_upload has always produced.
 * pcb_upload_far (2) is for copies of a board that are only drawn small (a
 * few pixels per millimetre or less): tracks lose their round end caps, vias
 * become six-sided discs without the drilled hole, pad outlines and arcs get
 * few points. pcb_upload_mid (1) is for a board drawn at a few pixels per
 * millimetre: six-sided caps and eight-sided via rings (hole kept), their
 * radii scaled so each polygon covers the area of its circle, fewer pad and
 * arc points. Poured copper is unchanged at every level. */
static int detail;
static bool trim; /* pcb_upload_far_trimmed: fewer triangles still at far detail */
static float merge_cell; /* pcb_upload_far_merged: pour corners merged on this grid (mm) */
#define far_detail (detail==2)
static float polygon_radius(int n){return sqrtf((2*PI/n)/sinf(2*PI/n));} /* an n-gon of this radius times r has the area of the circle */
static void vertex(Vertices *b,float x,float y,float z){
    if(b->count+3>b->capacity){size_t n=b->capacity?b->capacity*2:12288;float *v=realloc(b->v,n*sizeof(float));if(!v)return;b->v=v;b->capacity=n;}
    b->v[b->count++]=x;b->v[b->count++]=y;b->v[b->count++]=z;
}
static void tri(Vertices *b,Vector2 a,Vector2 c,Vector2 d){vertex(b,a.x,a.y,0);vertex(b,c.x,c.y,0);vertex(b,d.x,d.y,0);}
static void disc(Vertices *b,float x,float y,float r,int n){
    Vector2 center={x,y};for(int k=0;k<n;k++){float a=2*PI*k/n,aa=2*PI*(k+1)/n;tri(b,center,(Vector2){x+cosf(a)*r,y+sinf(a)*r},(Vector2){x+cosf(aa)*r,y+sinf(aa)*r});}
}
static void ring(Vertices *b,float x,float y,float ro,float ri,int n){
    if(ro<=0)return;if(ri<=0){disc(b,x,y,ro,n);return;}
    for(int k=0;k<n;k++){
        float a=2*PI*k/n,aa=2*PI*(k+1)/n;
        Vector2 p={x+cosf(a)*ro,y+sinf(a)*ro},q={x+cosf(aa)*ro,y+sinf(aa)*ro};
        Vector2 u={x+cosf(a)*ri,y+sinf(a)*ri},v={x+cosf(aa)*ri,y+sinf(aa)*ri};
        tri(b,p,q,u);tri(b,q,v,u);
    }
}
static void segment(Vertices *b,float x,float y,float x2,float y2,float width,bool caps){
    float dx=x2-x,dy=y2-y,length=hypotf(dx,dy),r=width*.5f;
    if(length<.000001f){if(detail==1)disc(b,x,y,r*polygon_radius(6),6);else disc(b,x,y,r,far_detail?6:16);return;}
    float nx=-dy/length*r,ny=dx/length*r;
    Vector2 a={x+nx,y+ny},c={x-nx,y-ny},d={x2-nx,y2-ny},e={x2+nx,y2+ny};tri(b,a,c,d);tri(b,a,d,e);
    if(caps&&detail==1){disc(b,x,y,r*polygon_radius(6),6);disc(b,x2,y2,r*polygon_radius(6),6);}
    else if(caps&&!far_detail){disc(b,x,y,r,16);disc(b,x2,y2,r,16);}
}
static Vector2 rotate_pad(float x,float y,const PcbPrimitive *p){float a=p->rotation*DEG2RAD;return(Vector2){p->x+x*cosf(a)-y*sinf(a),p->y+x*sinf(a)+y*cosf(a)};}
static void pad(Vertices *b,const PcbPrimitive *p){
    float hw=fabsf(p->sx)*.5f,hh=fabsf(p->sy)*.5f;if(hw<.00001f||hh<.00001f)return;
    float r=0;if(p->shape==1)r=fminf(hw,hh);else if(p->shape==9)r=fminf(hw,hh)*2*(p->corner>0?p->corner:.25f);
    r=fminf(r,fminf(hw,hh));Vector2 points[160];int n=0;
    if(far_detail&&trim&&p->shape!=3&&r<=.5f*fminf(hw,hh)){
        /* Trimmed far detail: the rectangle itself, two triangles (corner rounding
         * up to a quarter of the short side removes (4-pi)/16 = 5.4 % of a square
         * pad's area at most, 1.3 % of a 4:1 pad's). */
        Vector2 a=rotate_pad(hw,hh,p),c=rotate_pad(-hw,hh,p),d=rotate_pad(-hw,-hh,p),e=rotate_pad(hw,-hh,p);tri(b,a,c,d);tri(b,a,d,e);return;
    }
    // A rounded rectangle, including the capsule pads used by Altium.
    int corner_steps=far_detail?2:detail==1?4:12,round_points=far_detail?8:detail==1?16:64;
    if(r>.000001f){
        for(int corner=0;corner<4;corner++){
            float cx=(corner==0||corner==3)?hw-r:-hw+r;
            float cy=corner<2?hh-r:-hh+r;
            for(int j=0;j<=corner_steps;j++){float a=(corner*90+j*90.0f/corner_steps)*DEG2RAD;points[n++]=(Vector2){cx+r*cosf(a),cy+r*sinf(a)};}
        }
    }else{
        // Include rectangle corners and enough points to keep plated holes round.
        for(int k=0;k<round_points;k++){
            float a=2*PI*k/round_points,c=cosf(a),s=sinf(a);
            float radius=fminf(hw/fmaxf(fabsf(c),1e-8f),hh/fmaxf(fabsf(s),1e-8f));
            if(p->shape==3){ // clipped-corner octagon
                float sum=fabsf(c)+fabsf(s);radius=fminf(radius,(hw+hh-fminf(hw,hh)*.5857864f)/sum);
            }
            points[n++]=(Vector2){radius*c,radius*s};
        }
        // Add exact corners; insertion sorting by angle avoids slivers at very rectangular pads.
        if(p->shape!=3)for(int k=0;k<4;k++)points[n++]=(Vector2){(k==0||k==3)?hw:-hw,k<2?hh:-hh};
        for(int i=1;i<n;i++){Vector2 pnt=points[i];float ang=atan2f(pnt.y,pnt.x);if(ang<0)ang+=2*PI;int j=i;
            while(j>0){float other=atan2f(points[j-1].y,points[j-1].x);if(other<0)other+=2*PI;if(other<=ang)break;points[j]=points[j-1];j--;}points[j]=pnt;}
    }
    float hole=fminf(p->hole*.5f,fminf(hw,hh)*.99f);
    for(int k=0;k<n;k++){
        Vector2 a=points[k],c=points[(k+1)%n];
        Vector2 oa=rotate_pad(a.x,a.y,p),oc=rotate_pad(c.x,c.y,p);
        if(hole>.00001f){
            float a1=atan2f(a.y,a.x),a2=atan2f(c.y,c.x);
            Vector2 ia=rotate_pad(hole*cosf(a1),hole*sinf(a1),p),ic=rotate_pad(hole*cosf(a2),hole*sinf(a2),p);
            tri(b,oa,oc,ia);tri(b,oc,ic,ia);
        }else tri(b,(Vector2){p->x,p->y},oa,oc);
    }
}
static void primitive(Vertices *b,const PcbPrimitive *p){
    if(p->kind==PCB_SEGMENT)segment(b,p->x,p->y,p->x2,p->y2,p->width,true);
    else if(p->kind==PCB_ARC){
        float sweep=p->end-p->start;while(sweep<=0)sweep+=360;
        int n=far_detail?(int)ceilf(sweep/30.0f):detail==1?(int)ceilf(fmaxf(sweep/12.0f,sweep*DEG2RAD*p->radius/.5f)):(int)ceilf(fmaxf(sweep/4.0f,sweep*DEG2RAD*p->radius/.12f));if(n>8192)n=8192;if(n<2)n=2;
        for(int k=0;k<n;k++){
            float a=(p->start+sweep*k/n)*DEG2RAD,aa=(p->start+sweep*(k+1)/n)*DEG2RAD;
            float ro=p->radius+p->width*.5f,ri=fmaxf(0,p->radius-p->width*.5f);
            Vector2 u={p->x+cosf(a)*ro,p->y+sinf(a)*ro},v={p->x+cosf(aa)*ro,p->y+sinf(aa)*ro};
            Vector2 c={p->x+cosf(a)*ri,p->y+sinf(a)*ri},d={p->x+cosf(aa)*ri,p->y+sinf(aa)*ri};tri(b,u,v,c);tri(b,v,d,c);
        }
    }else if(p->kind==PCB_PAD_SHAPE)pad(b,p);
    else if(p->kind==PCB_VIA_SHAPE){if(far_detail&&trim)disc(b,p->x,p->y,p->width*.5f*polygon_radius(3),3);else if(far_detail)disc(b,p->x,p->y,p->width*.5f,6);else if(detail==1)ring(b,p->x,p->y,p->width*.5f*polygon_radius(8),p->hole*.5f*polygon_radius(8),8);else ring(b,p->x,p->y,p->width*.5f,p->hole*.5f,32);}
    else if(p->kind==PCB_TRIANGLE){
        /* Trimmed far detail drops pour slivers under 0.01 mm2: a few tenths of a percent of the pour area. */
        if(far_detail&&trim&&fabsf((p->x2-p->x)*(p->y3-p->y)-(p->x3-p->x)*(p->y2-p->y))<.02f)return;
        tri(b,(Vector2){p->x,p->y},(Vector2){p->x2,p->y2},(Vector2){p->x3,p->y3});
    }
    else if(p->kind==PCB_HOLE){
        if(p->shape==1){PcbPrimitive square={.x=p->x,.y=p->y,.sx=p->hole,.sy=p->hole,.rotation=p->rotation,.shape=2};pad(b,&square);}
        else if(p->shape==2&&p->width>p->hole){float half=(p->width-p->hole)*.5f,angle=p->rotation*DEG2RAD;float dx=cosf(angle)*half,dy=sinf(angle)*half;segment(b,p->x-dx,p->y-dy,p->x+dx,p->y+dy,p->hole,true);}
        else disc(b,p->x,p->y,p->hole*.5f,32);
    }
}
/* Far meshes are indexed: corners shared by neighbouring triangles (six on
 * average in poured copper) are stored and transformed once. Same triangles
 * in the same order. A mesh with more corners than 16-bit indices can name
 * stays as it is. */
static const float *weld_source;
static int weld_compare(const void *a,const void *b){
    const float *p=weld_source+3*(*(const int*)a),*q=weld_source+3*(*(const int*)b);
    return p[0]<q[0]?-1:p[0]>q[0]?1:p[1]<q[1]?-1:p[1]>q[1]?1:0;
}
static void weld(Mesh *m){
    int n=m->vertexCount,count=0;if(n<3)return;
    int *order=malloc((size_t)n*sizeof(int));unsigned short *index=malloc((size_t)n*sizeof(unsigned short));float *unique=malloc((size_t)n*3*sizeof(float));
    if(!order||!index||!unique){free(order);free(index);free(unique);return;}
    for(int i=0;i<n;i++)order[i]=i;
    weld_source=m->vertices;qsort(order,(size_t)n,sizeof(int),weld_compare);
    for(int i=0;i<n;i++){
        const float *p=m->vertices+3*order[i];
        if(!count||unique[3*(count-1)]!=p[0]||unique[3*(count-1)+1]!=p[1]){
            if(count==65535){free(order);free(index);free(unique);return;}
            memcpy(unique+3*count,p,3*sizeof(float));count++;
        }
        index[order[i]]=(unsigned short)(count-1);
    }
    free(order);free(m->vertices);
    m->vertices=unique;m->vertexCount=count;m->indices=index;
}
/* Pour corners merged on a grid: every corner moves to the mean of the corners
 * in its cell and triangles that collapse are left out. */
static void merge_pour(Vertices *b,float cell){
    int n=(int)(b->count/3);if(n<3||cell<=0)return;
    int capacity=1;while(capacity<2*n)capacity<<=1;
    long long *keys=malloc((size_t)capacity*sizeof(*keys));int *slot=malloc((size_t)capacity*sizeof(int)),*id=malloc((size_t)n*sizeof(int));
    double *sum=calloc((size_t)n*3,sizeof(double));
    if(!keys||!slot||!id||!sum){free(keys);free(slot);free(id);free(sum);return;}
    for(int i=0;i<capacity;i++)slot[i]=-1;
    int cells=0;
    for(int v=0;v<n;v++){
        const float *p=&b->v[3*v];long long ix=(long long)floorf(p[0]/cell)+(1<<24),iy=(long long)floorf(p[1]/cell)+(1<<24),key=(ix<<26)|iy;
        unsigned long long h=(unsigned long long)key*0x9E3779B97F4A7C15ull;int at=(int)(h>>40)&(capacity-1);
        while(slot[at]>=0&&keys[at]!=key)at=(at+1)&(capacity-1);
        if(slot[at]<0){slot[at]=cells++;keys[at]=key;}
        int c=slot[at];id[v]=c;sum[3*c]+=p[0];sum[3*c+1]+=p[1];sum[3*c+2]+=1;
    }
    size_t out=0;
    for(int t=0;t+2<n;t+=3){
        int a=id[t],c=id[t+1],d=id[t+2];if(a==c||c==d||a==d)continue;
        for(int k=0;k<3;k++){int q=id[t+k];b->v[out++]=(float)(sum[3*q]/sum[3*q+2]);b->v[out++]=(float)(sum[3*q+1]/sum[3*q+2]);b->v[out++]=b->v[3*(t+k)+2];}
    }
    b->count=out;free(keys);free(slot);free(id);free(sum);
}
static Mesh finish(Vertices *b){
    Mesh m={0};m.vertexCount=(int)(b->count/3);m.triangleCount=m.vertexCount/3;
    m.vertices=b->v;b->v=NULL;b->count=b->capacity=0;
    if(detail)weld(&m);
    m.texcoords=calloc((size_t)m.vertexCount*2,sizeof(float));
    return m;
}
static Mesh upload(Vertices *b){Mesh m=finish(b);UploadMesh(&m,false);return m;}
/* send: upload each mesh (pcb_upload); otherwise only build it (pcb_prepare). */
static void build(PcbBoard *b,bool send){
    Vertices buffers[PCB_MAX_LAYERS][PCB_GROUPS]={0};
    for(int i=0;i<b->count;i++){
        PcbPrimitive *p=&b->items[i];
        if(p->kind==PCB_HOLE){int base=pcb_layer_index(b,0);if(base>=0)primitive(&buffers[base][PCB_DRILL],p);continue;}
        int group=p->kind==PCB_TRIANGLE?(p->layer==0?PCB_BASE:PCB_POUR):p->kind==PCB_PAD_SHAPE?PCB_PAD:p->kind==PCB_VIA_SHAPE?PCB_VIA:PCB_TRACK;
        if(p->layer==33||p->layer==34)group=PCB_SILK;
        if(p->kind==PCB_VIA_SHAPE||p->layer==74){
            int start=pcb_layer_index(b,p->layer),end=pcb_layer_index(b,p->end_layer);
            for(int l=0;l<b->layer_count;l++)if(b->layers[l].copper){
                if(p->kind==PCB_VIA_SHAPE && start>=0 && end>=0 && (l<start||l>end))continue;
                primitive(&buffers[l][group],p);
            }
        }else{
            int layer=pcb_layer_index(b,p->layer);if(layer>=0)primitive(&buffers[layer][group],p);
        }
    }
    if(merge_cell>0)for(int l=0;l<b->layer_count;l++)merge_pour(&buffers[l][PCB_POUR],merge_cell);
    for(int l=0;l<b->layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(buffers[l][g].count){
        if(send){b->layers[l].mesh[g]=upload(&buffers[l][g]);b->layers[l].uploaded[g]=true;}
        else b->layers[l].mesh[g]=finish(&buffers[l][g]);
    }
}
void pcb_upload(PcbBoard *b){build(b,true);}
void pcb_prepare(PcbBoard *b){build(b,false);}
void pcb_upload_prepared(PcbBoard *b){
    for(int l=0;l<b->layer_count;l++)for(int g=0;g<PCB_GROUPS;g++){
        PcbLayer *layer=&b->layers[l];
        if(!layer->uploaded[g]&&layer->mesh[g].vertices&&layer->mesh[g].vertexCount>0){UploadMesh(&layer->mesh[g],false);layer->uploaded[g]=true;}
    }
}
void pcb_upload_far(PcbBoard *b){detail=2;pcb_upload(b);detail=0;}
void pcb_upload_mid(PcbBoard *b){detail=1;pcb_upload(b);detail=0;}
void pcb_upload_far_trimmed(PcbBoard *b){detail=2;trim=true;pcb_upload(b);trim=false;detail=0;}
void pcb_upload_far_merged(PcbBoard *b,float cell){detail=2;trim=true;merge_cell=cell;pcb_upload(b);merge_cell=0;trim=false;detail=0;}
void pcb_view_reset(PcbView *v,const PcbBoard *b){
    memset(v,0,sizeof(*v));v->visible=1;v->pours=v->pads=v->tracks=v->labels=v->holes=v->substrate=v->grid=true;
    v->span=fmaxf((b->y1-b->y0)*1.23f,(b->x1-b->x0)*1.1f);v->span=fmaxf(v->span,10);
    v->selected_net=-1;
}
Camera3D pcb_camera(const PcbView *v,float aspect){
    (void)aspect;float a=v->yaw*DEG2RAD,t=v->tilt*DEG2RAD,d=400;
    Vector3 target={v->target.x,v->target.y,0};
    return(Camera3D){.position={target.x+d*sinf(a)*sinf(t),target.y-d*cosf(a)*sinf(t),d*cosf(t)},.target=target,
        .up={-sinf(a)*cosf(t),cosf(a)*cosf(t),sinf(t)},.fovy=v->span,.projection=CAMERA_ORTHOGRAPHIC};
}
float pcb_layer_z(const PcbBoard *b,const PcbView *v,int index){
    const PcbLayer *l=&b->layers[index];
    if(!l->copper)return l->z;
    int rank=0;for(int k=0;k<index;k++)if(b->layers[k].copper)rank++;
    return l->z+v->separation*(b->copper_count-1-rank);
}
Vector2 pcb_pointer(const PcbView *v,Rectangle r,Vector2 p){
    Camera3D c=pcb_camera(v,r.width/r.height);
    Ray ray=GetScreenToWorldRayEx((Vector2){p.x-r.x,p.y-r.y},c,(int)r.width,(int)r.height);
    if(fabsf(ray.direction.z)<.001f)return v->target;
    float t=-ray.position.z/ray.direction.z;
    return(Vector2){ray.position.x+t*ray.direction.x,ray.position.y+t*ray.direction.y};
}
/* ---- the camera's gestures, shared by every viewer of one board (secondary_pcb.c on the
 * second display, pcb_view.c on the main one) ---- */
void pcb_view_fit(PcbView *view,const PcbBoard *board,Rectangle area){
    if(!board->valid||area.width<=0||area.height<=0)return;
    float yaw=view->yaw*DEG2RAD,tilt=view->tilt*DEG2RAD;
    Vector3 right={cosf(yaw),sinf(yaw),0},up={-sinf(yaw)*cosf(tilt),cosf(yaw)*cosf(tilt),sinf(tilt)};
    float minx=1e9f,maxx=-1e9f,miny=1e9f,maxy=-1e9f;
    float z0=-board->thickness*.5f,z1=board->thickness*.5f+view->separation*(board->copper_count-1);
    for(int ix=0;ix<2;ix++)for(int iy=0;iy<2;iy++)for(int iz=0;iz<2;iz++){
        Vector3 p={ix?board->x1:board->x0,iy?board->y1:board->y0,iz?z1:z0};
        float x=Vector3DotProduct(p,right),y=Vector3DotProduct(p,up);
        minx=fminf(minx,x);maxx=fmaxf(maxx,x);miny=fminf(miny,y);maxy=fmaxf(maxy,y);
    }
    float cx=(minx+maxx)*.5f,cy=(miny+maxy)*.5f,ct=cosf(tilt);
    float py=fabsf(ct)>.15f?cy/ct:0;
    view->target=(Vector2){cosf(yaw)*cx-sinf(yaw)*py,sinf(yaw)*cx+cosf(yaw)*py};
    view->span=fmaxf((maxy-miny)*1.15f,(maxx-minx)*area.height/area.width*1.15f);
    view->span=fmaxf(view->span,1);
}
void pcb_view_orbit(PcbView *view,Vector2 delta){view->yaw+=delta.x*.36f;view->tilt=Clamp(view->tilt+delta.y*.36f,-175,175);}
void pcb_view_pan(PcbView *view,Rectangle area,Vector2 delta){
    Camera3D camera=pcb_camera(view,area.width/area.height);
    Vector3 forward=Vector3Normalize(Vector3Subtract(camera.target,camera.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,camera.up));
    /* Screen-plane panning stays usable even when the PCB is edge-on.
     * XY translation uses the visible projection of the plane. */
    Vector3 shift=Vector3Scale(Vector3Add(Vector3Scale(right,-delta.x),Vector3Scale(camera.up,delta.y)),view->span/area.height);
    view->target.x+=shift.x;view->target.y+=shift.y;
}
void pcb_view_zoom(PcbView *view,Rectangle area,Vector2 pointer,float wheel){
    Vector2 before=pcb_pointer(view,area,pointer);view->span=Clamp(view->span*powf(.85f,wheel),.2f,2000);
    Vector2 after=pcb_pointer(view,area,pointer);view->target=Vector2Add(view->target,Vector2Subtract(before,after));
}
bool pcb_view_same(const PcbView *a,const PcbView *b){
    return a->visible==b->visible&&a->pours==b->pours&&a->pads==b->pads&&a->tracks==b->tracks&&a->labels==b->labels&&
        a->holes==b->holes&&a->substrate==b->substrate&&a->grid==b->grid&&a->separation==b->separation&&a->yaw==b->yaw&&
        a->tilt==b->tilt&&a->span==b->span&&a->target.x==b->target.x&&a->target.y==b->target.y&&
        a->selected_net==b->selected_net&&a->orbiting==b->orbiting;
}
bool pcb_layer_visible(const PcbBoard *b,const PcbView *v,int layer){
    if(layer<0||layer>=b->layer_count)return false;
    const PcbLayer *l=&b->layers[layer];
    if(l->copper){int rank=0;for(int i=0;i<layer;i++)if(b->layers[i].copper)rank++;return (v->visible&(1u<<rank))!=0;}
    if(l->raw_id==33)return v->labels&&(v->visible&1u);
    if(l->raw_id==34)return v->labels&&(v->visible&(1u<<(b->copper_count-1)));
    if(l->raw_id==0)return v->substrate;
    return false;
}
static void draw_mesh(const PcbLayer *l,int g,float z,Color color){
    if(!l->uploaded[g])return;
    if(!material_ready){material=LoadMaterialDefault();material_ready=true;}
    material.maps[MATERIAL_MAP_DIFFUSE].color=color;
    DrawMesh(l->mesh[g],material,MatrixTranslate(0,0,z));
}
static void board_edge(const PcbBoard *b,float z,Color c){
    for(int k=0;k<b->outline_count;k++){
        Vector2 a=b->outline[k],d=b->outline[(k+1)%b->outline_count];DrawLine3D((Vector3){a.x,a.y,z},(Vector3){d.x,d.y,z},c);
    }
}
void pcb_scene(const PcbBoard *b,const PcbView *v,Font font){
    (void)font;bool all=(v->visible&(v->visible-1))!=0, flat=fabsf(v->tilt)<.01f;
    rlDisableBackfaceCulling();
    if(v->grid){
        float step=v->span>150?10:v->span>40?5:1;
        float extent=fmaxf(200,v->span*1.5f),z=-b->thickness-1;
        int start=(int)(-extent/step),end=(int)(extent/step);
        for(int i=start;i<=end;i++){
            Color c=i==0?(Color){22,57,42,255}:(Color){13,35,26,255};
            DrawLine3D((Vector3){i*step,-extent,z},(Vector3){i*step,extent,z},c);
            DrawLine3D((Vector3){-extent,i*step,z},(Vector3){extent,i*step,z},c);
        }
    }
    // The substrate is below the copper stack, with the exact imported outline.
    if(v->substrate){
        int base=pcb_layer_index(b,0);if(base>=0)draw_mesh(&b->layers[base],PCB_BASE,-b->thickness*.5f-.04f,(Color){12,29,23,255});
        if(!flat)for(int k=0;k<b->outline_count;k++){
            Vector2 a=b->outline[k],d=b->outline[(k+1)%b->outline_count];float lo=-b->thickness*.5f,hi=b->thickness*.5f;
            Color edge={30,51,36,255};DrawTriangle3D((Vector3){a.x,a.y,lo},(Vector3){d.x,d.y,lo},(Vector3){a.x,a.y,hi},edge);
            DrawTriangle3D((Vector3){a.x,a.y,hi},(Vector3){d.x,d.y,lo},(Vector3){d.x,d.y,hi},edge);
        }
        board_edge(b,-b->thickness*.5f,(Color){60,91,70,255});
    }
    // Flat overlay deliberately composites all selected layers; physical mode sorts planes by camera side.
    rlDisableDepthMask();if(flat)rlDisableDepthTest();
    for(int pass=0;pass<b->layer_count;pass++){
        int l=(cosf(v->tilt*DEG2RAD)>=0)?b->layer_count-1-pass:pass;
        const PcbLayer *layer=&b->layers[l];if(!pcb_layer_visible(b,v,l)||layer->raw_id==0)continue;
        float z=pcb_layer_z(b,v,l);Color c=layer->color;
        if(!layer->copper){if(v->labels)draw_mesh(layer,PCB_SILK,z,c);continue;}
        if(v->pours){Color pour=c;pour.a=all?65:100;draw_mesh(layer,PCB_POUR,z,pour);}
        if(v->tracks){Color trace=c;trace.a=all?175:255;draw_mesh(layer,PCB_TRACK,z+.001f,trace);}
        if(v->pads){Color padc=c;padc.a=all?195:255;draw_mesh(layer,PCB_PAD,z+.002f,padc);Color vc={223,183,94,230};draw_mesh(layer,PCB_VIA,z+.003f,vc);}
        if(v->separation>0.01f)board_edge(b,z,Fade(c,.32f));
    }
    rlEnableDepthMask();rlEnableDepthTest();
    if(v->holes){
        float top=b->thickness*.5f+.015f;
        // Drill voids use their native round/square/slot XY geometry. Annuli already carry openings.
        int base=pcb_layer_index(b,0);if(base>=0)draw_mesh(&b->layers[base],PCB_DRILL,top,(Color){3,9,7,255});
    }
    board_edge(b,b->thickness*.5f+.02f,(Color){79,115,88,255});
    rlEnableBackfaceCulling();
}
void pcb_labels(const PcbBoard *b,const PcbView *v,Font font){
    if(!v->labels||v->span>fmaxf(b->x1-b->x0,b->y1-b->y0)*1.8f)return;
    rlDisableBackfaceCulling();rlDisableDepthMask();rlSetTexture(font.texture.id);
    for(int i=0;i<b->label_count;i++){
        const PcbLabel *l=&b->labels[i];int li=pcb_layer_index(b,l->layer);
        if(li<0||!pcb_layer_visible(b,v,li)||l->height<=0||!l->text)continue;
        float z=pcb_layer_z(b,v,li)+.04f;
        if(l->layer==33){int top=pcb_layer_index(b,1);if(top>=0)z=pcb_layer_z(b,v,top)+.04f;}
        if(l->layer==34){int bottom=pcb_layer_index(b,32);if(bottom>=0)z=pcb_layer_z(b,v,bottom)-.04f;}
        float unit=l->height/font.baseSize,at=0,angle=l->rotation*DEG2RAD,co=cosf(angle),si=sinf(angle);
        Color color={211,221,197,235};
        rlBegin(RL_QUADS);rlColor4ub(color.r,color.g,color.b,color.a);
        for(const unsigned char *p=(const unsigned char*)l->text;*p;p++){
            int gi=GetGlyphIndex(font,*p);Rectangle uv=font.recs[gi];GlyphInfo info=font.glyphs[gi];
            float xx=at+info.offsetX*unit,yy=-info.offsetY*unit;
            float w=uv.width*unit,h=uv.height*unit;
            float x[4]={xx,xx,xx+w,xx+w},y[4]={yy,yy-h,yy-h,yy};
            float u[4]={uv.x/font.texture.width,uv.x/font.texture.width,(uv.x+uv.width)/font.texture.width,(uv.x+uv.width)/font.texture.width};
            float t[4]={uv.y/font.texture.height,(uv.y+uv.height)/font.texture.height,(uv.y+uv.height)/font.texture.height,uv.y/font.texture.height};
            for(int k=0;k<4;k++){float xx=x[k]*(l->mirror?-1:1);rlTexCoord2f(u[k],t[k]);rlVertex3f(l->x+xx*co-y[k]*si,l->y+xx*si+y[k]*co,z);}
            at+=(info.advanceX?info.advanceX:uv.width)*unit;
        }
        rlEnd();
    }
    rlSetTexture(0);rlEnableDepthMask();rlEnableBackfaceCulling();
}
static float seg_dist(Vector2 p,Vector2 a,Vector2 b){Vector2 d=Vector2Subtract(b,a);float l=Vector2LengthSqr(d),t=l>0?Vector2DotProduct(Vector2Subtract(p,a),d)/l:0;t=Clamp(t,0,1);return Vector2Distance(p,Vector2Add(a,Vector2Scale(d,t)));}
int pcb_pick_net(const PcbBoard *b,const PcbView *v,Vector2 p,float tolerance){
    int result=-1;float best=tolerance;
    for(int i=0;i<b->count;i++){
        const PcbPrimitive *item=&b->items[i];if(item->net<0)continue;int l=pcb_layer_index(b,item->layer);
        if(item->layer!=74&&item->kind!=PCB_VIA_SHAPE&&!pcb_layer_visible(b,v,l))continue;
        float d=1e9f;
        if(item->kind==PCB_SEGMENT)d=seg_dist(p,(Vector2){item->x,item->y},(Vector2){item->x2,item->y2})-item->width*.5f;
        else if(item->kind==PCB_PAD_SHAPE)d=Vector2Distance(p,(Vector2){item->x,item->y})-fmaxf(item->sx,item->sy)*.5f;
        else if(item->kind==PCB_VIA_SHAPE)d=Vector2Distance(p,(Vector2){item->x,item->y})-item->width*.5f;
        if(d<best){best=d;result=item->net;}
    }
    return result;
}
int pcb_pick_screen(const PcbBoard *b,const PcbView *v,Rectangle viewport,Vector2 pointer,float tolerance_pixels){
    Camera3D camera=pcb_camera(v,viewport.width/viewport.height);
    Vector2 mouse={pointer.x-viewport.x,pointer.y-viewport.y};
    Ray ray=GetScreenToWorldRayEx(mouse,camera,(int)viewport.width,(int)viewport.height);
    if(fabsf(ray.direction.z)<.001f)return -1;
    float tol=tolerance_pixels*v->span/viewport.height,best=tolerance_pixels,best_depth=1e9f;int result=-1;
    for(int layer=0;layer<b->layer_count;layer++){
        if(!b->layers[layer].copper||!pcb_layer_visible(b,v,layer))continue;
        float z=pcb_layer_z(b,v,layer),depth=(z-ray.position.z)/ray.direction.z;
        Vector2 p={ray.position.x+ray.direction.x*depth,ray.position.y+ray.direction.y*depth};
        for(int i=0;i<b->count;i++){
            const PcbPrimitive *a=&b->items[i];if(a->net<0||a->kind==PCB_HOLE||a->kind==PCB_TRIANGLE)continue;
            bool multi=a->layer==74||a->kind==PCB_VIA_SHAPE;
            if(!multi&&a->layer!=b->layers[layer].raw_id)continue;
            if(a->kind==PCB_VIA_SHAPE){int first=pcb_layer_index(b,a->layer),last=pcb_layer_index(b,a->end_layer);if(first>=0&&last>=0&&(layer<first||layer>last))continue;}
            Vector2 nearest={a->x,a->y};float radius=0,d=1e9f;
            if(a->kind==PCB_SEGMENT){
                if(!v->tracks)continue;Vector2 ab={a->x2-a->x,a->y2-a->y};float len=Vector2LengthSqr(ab);
                float t=len?Clamp(Vector2DotProduct(Vector2Subtract(p,nearest),ab)/len,0,1):0;
                nearest=Vector2Add(nearest,Vector2Scale(ab,t));radius=a->width*.5f;d=Vector2Distance(p,nearest)-radius;
            }else if(a->kind==PCB_ARC){
                if(!v->tracks)continue;float angle=atan2f(p.y-a->y,p.x-a->x)*RAD2DEG;while(angle<a->start)angle+=360;
                float end=a->end;while(end<=a->start)end+=360;angle=Clamp(angle,a->start,end)*DEG2RAD;
                nearest=(Vector2){a->x+a->radius*cosf(angle),a->y+a->radius*sinf(angle)};radius=a->width*.5f;d=Vector2Distance(p,nearest)-radius;
            }else if(a->kind==PCB_PAD_SHAPE){
                if(!v->pads)continue;float angle=-a->rotation*DEG2RAD,co=cosf(angle),si=sinf(angle),dx=p.x-a->x,dy=p.y-a->y;
                float x=dx*co-dy*si,y=dx*si+dy*co,hw=a->sx*.5f,hh=a->sy*.5f;
                float nx=Clamp(x,-hw,hw),ny=Clamp(y,-hh,hh);d=hypotf(x-nx,y-ny);
                nearest=(Vector2){a->x+nx*co+ny*si,a->y-nx*si+ny*co};
                if(a->hole>0&&hypotf(x,y)<a->hole*.5f)d=1e9f;
            }else if(a->kind==PCB_VIA_SHAPE){if(!v->pads)continue;radius=a->width*.5f;d=Vector2Distance(p,nearest)-radius;if(Vector2Distance(p,nearest)<a->hole*.5f)d=1e9f;}
            if(d>tol)continue;
            Vector2 screen=GetWorldToScreenEx((Vector3){nearest.x,nearest.y,z},camera,(int)viewport.width,(int)viewport.height);
            float score=fmaxf(0,Vector2Distance(mouse,screen)-radius*viewport.height/v->span);
            if(score<best-.05f||(fabsf(score-best)<.05f&&depth<best_depth)){best=score;best_depth=depth;result=a->net;}
        }
    }
    return result;
}
int pcb_pick_component(const PcbBoard *b,Vector2 p,float tolerance){int result=-1;float best=tolerance;for(int i=0;i<b->component_count;i++){float d=Vector2Distance(p,(Vector2){b->components[i].x,b->components[i].y});if(d<best){result=i;best=d;}}return result;}
void pcb_highlight(const PcbBoard *b,const PcbView *v){
    if(v->selected_net<0)return;
    Color c={255,239,158,255};rlDisableDepthTest();
    for(int i=0;i<b->count;i++){
        const PcbPrimitive *p=&b->items[i];if(p->net!=v->selected_net)continue;
        int layer=pcb_layer_index(b,p->layer);if(layer>=0&&!pcb_layer_visible(b,v,layer))continue;
        float z=layer>=0?pcb_layer_z(b,v,layer)+.1f:b->thickness*.5f+.1f;
        if(p->kind==PCB_SEGMENT)DrawLine3D((Vector3){p->x,p->y,z},(Vector3){p->x2,p->y2,z},c);
        else if(p->kind==PCB_PAD_SHAPE||p->kind==PCB_VIA_SHAPE){
            float r=p->kind==PCB_PAD_SHAPE?fmaxf(p->sx,p->sy)*.6f:p->width*.7f;
            for(int k=0;k<24;k++){float a=2*PI*k/24,aa=2*PI*(k+1)/24;DrawLine3D((Vector3){p->x+r*cosf(a),p->y+r*sinf(a),z},(Vector3){p->x+r*cosf(aa),p->y+r*sinf(aa),z},c);}
        }
    }
    rlEnableDepthTest();
}

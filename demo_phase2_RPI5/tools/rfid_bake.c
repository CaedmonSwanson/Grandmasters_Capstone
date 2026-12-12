/* Bake the RFID field for the Pi 5: evaluate the model of rfid_physics.c for
 * every display frame of the 64-second phase and write the file rfid.c plays
 * back (format: visual_lab/tree3d/rfid_bake.h). Development-machine tool; no
 * graphics. Build and run with "make bake".
 *
 *   build/rfid_bake --level 2 --out visual_lab/assets/rfid_bake/field_L2.rfb
 *
 *   --level N            1: today's 40x40x36 grid (2 mm), 2: 80x80x72 (1 mm), 3: 160x160x144 (0.5 mm)
 *   --encoding r8log     8-bit log level, one quadrant (default)
 *              legacy    float gradient on the full level-1 grid, computed by the live
 *                        code itself: what the live view uploads, for comparison
 *   --antenna-pieces N   straight pieces per side of the reader coil (16 today; a
 *                        multiple of 16). The tag's chords are divided the same way.
 *                        Changes only the field coefficients of the volumes: currents,
 *                        coupling, lines, arrows and the companion section keep today's model.
 *   --delay-step-ps X    arrival-time rounding for the volumes (10 today)
 *   --tolerance X        decades a reused volume may differ from its frame (0.01)
 *   --range X            decades spanned by the 8-bit codes (5)
 *   --legend-peak live   the legend's "Peak" numbers are today's (the live grid's), so the
 *                 fine   readout does not change with the level (default); fine: the largest
 *                        gradient of the stored volume itself, which grows with resolution
 *   --threads N          default: all cores
 *   --selfcheck          compare the tool's own kernels with the live ones and exit
 *
 * Two evaluations run per frame. The "reference" one is the live path's own
 * code on its own 40x40x36 grid; field lines, arrows, the load view's colour
 * scale and the companion section come from it, so they are today's. The
 * "fine" one fills the volume: the same sums on a finer grid, optionally with
 * the finer antenna and arrival-time steps, evaluated only for x >= y >= 0
 * and unfolded through the coils' mirror symmetries. */
#include "visual_lab/tree3d/rfid_bake.h"
#include "visual_lab/tree3d/rfid_field_math.h"
#include "visual_lab/tree3d/rfid_physics.h"
#include "visual_lab/tree3d/rfid_slice.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RF_TAU 6.2831853071795864769
#define LX 40 /* the live grid */
#define LY 40
#define LZ 36
#define LS (LX*LY*LZ)
#define FLOOR_LOG -99.0f      /* log10 of "no gradient at all" */
#define PROBES_PER_SIDE 20    /* reuse is decided on a 20x20x36 lattice of the quadrant */
#define PROBES_Z 36
#define MAX_LINE_POINTS (RFV_LINE_SEEDS*2*(RFV_LINE_STEPS+1))

typedef struct { uint16_t slot;float n[3],q[3]; } Term;       /* slot = source*bins + delay bin */
typedef struct { Term *term;int count; } Kernel;
typedef struct { double *i,*di,*r,*dr; } Prepared;           /* currents and reference currents by slot */
typedef struct { RfpVec3 mid,dl;int source; } Piece;

static const float lo[3]=RFV_BOX_LOW,hi[3]=RFV_BOX_HIGH;
static int level=1,encoding=RFB_R8LOG,pieces=16,threads=0,frame_count;
static double delay_step=1e-11,tolerance=.01,code_range=5;
static bool selfcheck,fine_peak;
static int NX,NY,NZ,HALF,TRI;        /* fine grid; HALF = NX/2; TRI = octant nodes per z plane */
static int bins;
static Piece *piece;static int piece_count;
static Kernel *fine;                 /* TRI*NZ kernels, index z*TRI+tri(a,b) */
static RfpKernel *reference;         /* the live grid's kernels */
static int probe_stride,probe_count;

static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static void die(const char *text){fprintf(stderr,"rfid_bake: %s\n",text);exit(1);}
static void *need(size_t bytes){void *p=calloc(1,bytes?bytes:1);if(!p)die("out of memory");return p;}
static double norm(RfpVec3 p){return sqrt(p.x*p.x+p.y*p.y+p.z*p.z);}
static RfpVec3 add(RfpVec3 a,RfpVec3 b){return(RfpVec3){a.x+b.x,a.y+b.y,a.z+b.z};}
static RfpVec3 scale(RfpVec3 a,double s){return(RfpVec3){a.x*s,a.y*s,a.z*s};}
static float sat(float x){return fmaxf(0,fminf(1,x));}
/* The same expressions as rfid.c, in float, so level 1 lands on the live nodes exactly. */
static RfpVec3 node(int x,int y,int z,int nx,int ny,int nz){return(RfpVec3){lo[0]+(hi[0]-lo[0])*x/(nx-1),lo[1]+(hi[1]-lo[1])*y/(ny-1),lo[2]+(hi[2]-lo[2])*z/(nz-1)};}
static int tri(int a,int b){return a*(a+1)/2+b;} /* a >= b >= 0 */

/* ---- running a loop over all cores ---------------------------------------------- */
typedef struct { void (*work)(int item,int worker,void *context);void *context;atomic_int next;int count; } Job;
typedef struct { Job *job;int worker; } JobThread;
static void *job_thread(void *argument){
    JobThread *t=argument;
    for(;;){int item=atomic_fetch_add(&t->job->next,1);if(item>=t->job->count)break;t->job->work(item,t->worker,t->job->context);}
    return NULL;
}
static void parallel(int count,void (*work)(int,int,void*),void *context){
    Job job={.work=work,.context=context,.count=count};atomic_init(&job.next,0);
    pthread_t id[64];JobThread arg[64];int started=0;
    for(int i=0;i<threads&&i<64;i++){arg[i]=(JobThread){&job,i};if(pthread_create(&id[started],NULL,job_thread,&arg[i])==0)started++;}
    if(!started){JobThread self={&job,0};job_thread(&self);}
    for(int i=0;i<started;i++)pthread_join(id[i],NULL);
}

/* ---- the fine kernels -------------------------------------------------------------- */
static void build_pieces(void){
    int base=rfp_segment_count(),divide=pieces/16;
    piece=need(sizeof(*piece)*(size_t)base*divide);piece_count=0;
    for(int j=0;j<base;j++){
        RfpVec3 mid,dl;int source;rfp_segment(j,&mid,&dl,&source);
        for(int k=0;k<divide;k++)piece[piece_count++]=(Piece){add(mid,scale(dl,(k+.5)/divide-.5)),scale(dl,1.0/divide),source};
    }
    /* Delay bins must reach from the farthest corner of the box to the farthest piece. */
    double farthest=0;
    for(int corner=0;corner<8;corner++){
        RfpVec3 at={corner&1?hi[0]:lo[0],corner&2?hi[1]:lo[1],corner&4?hi[2]:lo[2]};
        for(int j=0;j<piece_count;j++)farthest=fmax(farthest,norm(add(at,scale(piece[j].mid,-1))));
    }
    bins=(int)ceil(farthest/RFP_C/delay_step)+2;
    if(bins*2>65535)die("delay step too fine");
}
static void build_kernel(int item,int worker,void *context){
    (void)worker;(void)context;
    int z=item/TRI,t=item%TRI,a=0;while(tri(a+1,0)<=t)a++;int b=t-tri(a,0);
    RfpVec3 at=node(HALF+a,HALF+b,z,NX,NY,NZ);
    double *sum=need(sizeof(double)*2*bins*6);
    for(int j=0;j<piece_count;j++){
        RfpVec3 n,q;double delay;rfp_segment_coefficients(piece[j].mid,piece[j].dl,at,&n,&q,&delay);
        int bin=(int)ceil(delay/delay_step);if(bin>=bins)die("a delay fell outside the bins");
        double *s=sum+(piece[j].source*bins+bin)*6;s[0]+=n.x;s[1]+=n.y;s[2]+=n.z;s[3]+=q.x;s[4]+=q.y;s[5]+=q.z;
    }
    int count=0;
    for(int slot=0;slot<2*bins;slot++){double amount=0;for(int j=0;j<6;j++)amount+=fabs(sum[slot*6+j]);if(amount)count++;}
    Kernel *k=&fine[item];k->term=need(sizeof(Term)*count);k->count=0;
    for(int slot=0;slot<2*bins;slot++){
        double *s=sum+slot*6,amount=0;for(int j=0;j<6;j++)amount+=fabs(s[j]);if(!amount)continue;
        Term *term=&k->term[k->count++];term->slot=(uint16_t)slot;
        for(int j=0;j<3;j++){term->n[j]=(float)s[j];term->q[j]=(float)s[j+3];}
    }
    free(sum);
}
static void build_reference(int item,int worker,void *context){
    (void)worker;(void)context;
    if(!rfp_kernel_init(&reference[item],node(item%LX,item/LX%LY,item/(LX*LY),LX,LY,LZ)))die("invalid reference kernel");
}
static void prepare(Prepared *f,double t,double phase,double forced){
    for(int bin=0;bin<bins;bin++){
        RfpCurrents c;rfp_currents(t-bin*delay_step,phase,forced,&c);
        for(int s=0;s<2;s++){f->i[s*bins+bin]=c.current[s];f->di[s*bins+bin]=c.derivative[s];f->r[s*bins+bin]=c.reference[s];f->dr[s*bins+bin]=c.reference_derivative[s];}
    }
}
/* Squared magnitudes of the total field and of total minus reference (the load difference). */
static inline void apply(const Kernel *k,const Prepared *f,double *total2,double *delta2){
    double t0=0,t1=0,t2=0,r0=0,r1=0,r2=0;
    for(int j=0;j<k->count;j++){
        const Term *a=&k->term[j];double i=f->i[a->slot],di=f->di[a->slot],r=f->r[a->slot],dr=f->dr[a->slot];
        t0+=a->n[0]*i+a->q[0]*di;t1+=a->n[1]*i+a->q[1]*di;t2+=a->n[2]*i+a->q[2]*di;
        r0+=a->n[0]*r+a->q[0]*dr;r1+=a->n[1]*r+a->q[1]*dr;r2+=a->n[2]*r+a->q[2]*dr;
    }
    *total2=t0*t0+t1*t1+t2*t2;r0=t0-r0;r1=t1-r1;r2=t2-r2;*delta2=r0*r0+r1*r1+r2*r2;
}

/* ---- one frame ----------------------------------------------------------------------- */
typedef struct {
    double *scalar[2];float *gradient[2],*logs;   /* a full grid each */
    RfpVec3 *vector;double *live[2];float *live_gradient[2]; /* the live grid */
    Prepared set[7];
} Scratch;
typedef struct {
    int frame;double wall,physical;float blend;
    float top[2],peak[2],delta_reference;
    bool wanted[2],visible[2];
    float base[2];float *probe[2];uint8_t *codes[2];
    float march_low[2][3],march_high[2][3];
    double reader_a,tag_a;
    uint8_t *lines;size_t line_bytes;int line_count,line_points;
    RfbArrow arrows[RFB_ARROWS];
} Result;
static Scratch *scratch;
static Result *results;
static int grid[3];          /* the grid the volumes are made on: fine, or the live one for --encoding legacy */
static size_t volume_bytes;

static void scratch_init(Scratch *s){
    size_t cells=(size_t)grid[0]*grid[1]*grid[2];
    for(int v=0;v<2;v++){
        s->scalar[v]=need(sizeof(double)*cells);s->gradient[v]=need(sizeof(float)*cells);
        s->live[v]=need(sizeof(double)*LS);s->live_gradient[v]=need(sizeof(float)*LS);
    }
    s->logs=need(sizeof(float)*cells);s->vector=need(sizeof(RfpVec3)*LS);
    for(int j=0;j<7;j++){s->set[j].i=need(sizeof(double)*2*bins);s->set[j].di=need(sizeof(double)*2*bins);s->set[j].r=need(sizeof(double)*2*bins);s->set[j].dr=need(sizeof(double)*2*bins);}
}
/* The live path's update_fields(), on the live grid with the live kernels. */
static double reference_pass(Scratch *s,double time,float rms_blend,float average_blend){
    RfpPreparedFrame instant,frame,quadrature,off,quad_off,on,quad_on;double phase=-RF_TAU*RFID_CARRIER_HZ*time;
    double duty=.5*rfp_state(time).load_gate,peak_delta=0;
    rfp_prepare_frame(&instant,time);
    if(rms_blend>0){rfp_prepare_phase(&frame,time,phase);rfp_prepare_phase(&quadrature,time,phase+RF_TAU*.25);}
    if(average_blend>0){
        rfp_prepare_load_phase(&off,time,phase,0);rfp_prepare_load_phase(&quad_off,time,phase+RF_TAU*.25,0);
        rfp_prepare_load_phase(&on,time,phase,1);rfp_prepare_load_phase(&quad_on,time,phase+RF_TAU*.25,1);
    }
    for(int i=0;i<LS;i++){
        RfpField field=rfp_kernel_apply(&reference[i],&instant);s->vector[i]=field.total_t;
        double a=norm(field.total_t),d=norm(field.delta_t);a*=a;d*=d;
        if(rms_blend>0){
            RfpField f=rfp_kernel_apply(&reference[i],&frame),q=rfp_kernel_apply(&reference[i],&quadrature);
            double fa=norm(f.total_t),qa=norm(q.total_t),fd=norm(f.delta_t),qd=norm(q.delta_t);
            double ra=(fa*fa+qa*qa)*.5,rd=(fd*fd+qd*qd)*.5;
            if(average_blend>0){
                RfpField o=rfp_kernel_apply(&reference[i],&off),qo=rfp_kernel_apply(&reference[i],&quad_off);
                RfpField n=rfp_kernel_apply(&reference[i],&on),qn=rfp_kernel_apply(&reference[i],&quad_on);
                double oa=norm(o.total_t),ob=norm(qo.total_t),od=norm(o.delta_t),oe=norm(qo.delta_t);
                double na=norm(n.total_t),nb=norm(qn.total_t),nd=norm(n.delta_t),ne=norm(qn.delta_t);
                double aa=((1-duty)*(oa*oa+ob*ob)+duty*(na*na+nb*nb))*.5;
                double ad=((1-duty)*(od*od+oe*oe)+duty*(nd*nd+ne*ne))*.5;
                ra+=(aa-ra)*average_blend;rd+=(ad-rd)*average_blend;
            }
            a+=(ra-a)*rms_blend;d+=(rd-d)*rms_blend;
        }
        s->live[0][i]=sqrt(fmax(0,a));s->live[1][i]=sqrt(fmax(0,d));peak_delta=fmax(peak_delta,s->live[1][i]);
    }
    return peak_delta;
}
/* The same scalars from the fine kernels, for one eighth of the grid, unfolded. */
static void fine_pass(Scratch *s,double time,float rms_blend,float average_blend){
    double phase=-RF_TAU*RFID_CARRIER_HZ*time,duty=.5*rfp_state(time).load_gate;
    prepare(&s->set[0],time,0,-1);
    if(rms_blend>0){prepare(&s->set[1],time,phase,-1);prepare(&s->set[2],time,phase+RF_TAU*.25,-1);}
    if(average_blend>0){
        prepare(&s->set[3],time,phase,0);prepare(&s->set[4],time,phase+RF_TAU*.25,0);
        prepare(&s->set[5],time,phase,1);prepare(&s->set[6],time,phase+RF_TAU*.25,1);
    }
    for(int z=0;z<NZ;z++)for(int a=0;a<HALF;a++)for(int b=0;b<=a;b++){
        const Kernel *k=&fine[z*TRI+tri(a,b)];double total,delta;apply(k,&s->set[0],&total,&delta);
        if(rms_blend>0){
            double fa,fd,qa,qd;apply(k,&s->set[1],&fa,&fd);apply(k,&s->set[2],&qa,&qd);
            double ra=(fa+qa)*.5,rd=(fd+qd)*.5;
            if(average_blend>0){
                double oa,od,ob,oe,na,nd,nb,ne;
                apply(k,&s->set[3],&oa,&od);apply(k,&s->set[4],&ob,&oe);apply(k,&s->set[5],&na,&nd);apply(k,&s->set[6],&nb,&ne);
                double aa=((1-duty)*(oa+ob)+duty*(na+nb))*.5,ad=((1-duty)*(od+oe)+duty*(nd+ne))*.5;
                ra+=(aa-ra)*average_blend;rd+=(ad-rd)*average_blend;
            }
            total+=(ra-total)*rms_blend;delta+=(rd-delta)*rms_blend;
        }
        total=sqrt(fmax(0,total));delta=sqrt(fmax(0,delta));
        /* |B| is unchanged by x -> -x, y -> -y and x <-> y. */
        int xs[2]={HALF+a,HALF-1-a},ys[2]={HALF+b,HALF-1-b};
        for(int m=0;m<4;m++){
            int x=xs[m&1],y=ys[m>>1];size_t plane=(size_t)z*NY*NX;
            s->scalar[0][plane+(size_t)y*NX+x]=total;s->scalar[1][plane+(size_t)y*NX+x]=delta;
            int x2=ys[m>>1],y2=xs[m&1]; /* the transposed node */
            s->scalar[0][plane+(size_t)y2*NX+x2]=total;s->scalar[1][plane+(size_t)y2*NX+x2]=delta;
        }
    }
}
static RfpVec3 interpolate(const RfpVec3 *vector,RfpVec3 p){
    double f[3]={(p.x-lo[0])/(hi[0]-lo[0])*(LX-1),(p.y-lo[1])/(hi[1]-lo[1])*(LY-1),(p.z-lo[2])/(hi[2]-lo[2])*(LZ-1)};
    int q[3]={(int)floor(f[0]),(int)floor(f[1]),(int)floor(f[2])};
    if(q[0]<0||q[0]>=LX-1||q[1]<0||q[1]>=LY-1||q[2]<0||q[2]>=LZ-1)return(RfpVec3){0};
    for(int k=0;k<3;k++)f[k]-=q[k];RfpVec3 result={0};
    for(int z=0;z<2;z++)for(int y=0;y<2;y++)for(int x=0;x<2;x++){
        double weight=(x?f[0]:1-f[0])*(y?f[1]:1-f[1])*(z?f[2]:1-f[2]);
        result=add(result,scale(vector[((q[2]+z)*LY+q[1]+y)*LX+q[0]+x],weight));
    }
    return result;
}
static RfbLinePoint line_point(RfpVec3 p,double strength){
    double v[3]={p.x,p.y,p.z};int16_t q[3];
    for(int k=0;k<3;k++)q[k]=(int16_t)lround(fmax(-32767,fmin(32767,(v[k]-lo[k])/(hi[k]-lo[k])*65534-32767)));
    return(RfbLinePoint){q[0],q[1],q[2],(int16_t)lround(fmax(-32767,fmin(32767,100*log10(fmax(strength,1e-300)))))};
}
/* rfid.c's draw_field_lines() without the drawing: RK2 curves of the live vector grid. */
static void trace_lines(const RfpVec3 *vector,Result *r){
    uint8_t *out=need(sizeof(RfbLineHead)*RFV_LINE_SEEDS*2+sizeof(RfbLinePoint)*MAX_LINE_POINTS),*write=out;
    r->line_count=r->line_points=0;
    for(int seed=0;seed<RFV_LINE_SEEDS;seed++){
        double a=RF_TAU*(seed%16)/16,rr=(.012+(seed/16)*.004)/fmax(fabs(cos(a)),fabs(sin(a)));RfpVec3 start={rr*cos(a),rr*sin(a),.002};
        for(int direction=-1;direction<=1;direction+=2){
            RfpVec3 p=start;RfbLineHead *head=(RfbLineHead*)write;RfbLinePoint *point=(RfbLinePoint*)(write+sizeof(*head));int count=0;
            point[count++]=line_point(p,1);
            for(int step=0;step<RFV_LINE_STEPS;step++){
                RfpVec3 b=interpolate(vector,p);double mag=norm(b);if(mag<1e-18)break;
                RfpVec3 mid=add(p,scale(b,direction*.5*RFV_LINE_STEP_M/mag));b=interpolate(vector,mid);mag=norm(b);if(mag<1e-18)break;
                RfpVec3 q=add(p,scale(b,direction*RFV_LINE_STEP_M/mag));
                if(q.x<lo[0]||q.x>hi[0]||q.y<lo[1]||q.y>hi[1]||q.z<lo[2]||q.z>hi[2])break;
                point[count++]=line_point(q,mag);
                p=q;if(step>20&&norm(add(p,scale(start,-1)))<.001)break;
            }
            if(count<2)continue;
            *head=(RfbLineHead){(uint16_t)count,(int8_t)direction,0};write=(uint8_t*)(point+count);r->line_count++;r->line_points+=count;
        }
    }
    r->lines=out;r->line_bytes=(size_t)(write-out);
}
/* rfid.c's draw_volume_arrows(): 6 x 6 x 6 samples of the live vector grid. */
static void sample_arrows(const RfpVec3 *vector,double time,Result *r){
    double vector_top=time<1e-6?fmin(1e-4,fmax(1e-12,1e-10*pow(time/.2e-9,2))):1e-4;int n=0;
    for(int z=0;z<6;z++)for(int y=0;y<6;y++)for(int x=0;x<6;x++,n++){
        RfpVec3 p={-.030+x*.012,-.030+y*.012,-.023+z*.012},b=interpolate(vector,p);double strength=norm(b);
        if(strength<1e-24){r->arrows[n]=(RfbArrow){0,0,0,0};continue;}
        float visible=sat(1+(float)log10(fmax(strength/vector_top,1e-25))/RFV_LOG_SPAN);
        int8_t d[3]={(int8_t)lround(b.x/strength*127),(int8_t)lround(b.y/strength*127),(int8_t)lround(b.z/strength*127)};
        if(!d[0]&&!d[1]&&!d[2])d[2]=1;
        r->arrows[n]=(RfbArrow){d[0],d[1],d[2],(uint8_t)((b.z>=0?128:0)|(int)lround(visible*127))};
    }
}
/* From a full grid of gradients to what the file stores for one view of one frame. */
static void pack_view(Scratch *s,Result *r,int v){
    const float *g=s->gradient[v];int nx=grid[0],ny=grid[1],nz=grid[2];size_t cells=(size_t)nx*ny*nz;
    float log_top=log10f(r->top[v]),highest=FLOOR_LOG;
    int first[3]={nx,ny,nz},last[3]={-1,-1,-1};bool any=false;
    for(int z=0;z<nz;z++)for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        size_t i=((size_t)z*ny+y)*nx+x;float value=g[i]>1e-36f?log10f(g[i]):FLOOR_LOG;s->logs[i]=value;
        if(value>highest)highest=value;
        if(value-log_top>-RFV_LOG_SPAN){
            any=true;if(x<first[0])first[0]=x;if(x>last[0])last[0]=x;if(y<first[1])first[1]=y;if(y>last[1])last[1]=y;if(z<first[2])first[2]=z;if(z>last[2])last[2]=z;
        }
    }
    r->visible[v]=any;
    if(!any)return;
    /* Interpolation carries a visible value one node past the last visible node. */
    const int dims[3]={nx,ny,nz};
    for(int k=0;k<3;k++){
        r->march_low[v][k]=lo[k]+(hi[k]-lo[k])*(float)(first[k]>0?first[k]-1:0)/(dims[k]-1);
        r->march_high[v][k]=lo[k]+(hi[k]-lo[k])*(float)(last[k]<dims[k]-1?last[k]+1:dims[k]-1)/(dims[k]-1);
    }
    int half=nx/2;
    r->probe[v]=need(sizeof(float)*probe_count);
    for(int z=0,n=0;z<PROBES_Z;z++)for(int y=0;y<PROBES_PER_SIDE;y++)for(int x=0;x<PROBES_PER_SIDE;x++,n++)
        r->probe[v][n]=s->logs[((size_t)(z*(nz/PROBES_Z))*ny+half+y*probe_stride)*nx+half+x*probe_stride];
    r->codes[v]=need(volume_bytes);
    if(encoding==RFB_LEGACY){r->base[v]=0;memcpy(r->codes[v],g,cells*sizeof(float));return;}
    /* Codes run from base-range (0) to base (255). The base is the brightest
     * voxel, lowered if needed so the faintest visible level still has a code. */
    r->base[v]=fminf(highest,log_top+(float)code_range-RFV_LOG_SPAN);
    uint8_t *code=r->codes[v];
    for(int z=0;z<nz;z++)for(int y=0;y<ny/2;y++)for(int x=0;x<nx/2;x++){
        float value=1+(s->logs[((size_t)z*ny+half+y)*nx+half+x]-r->base[v])/(float)code_range;
        *code++=(uint8_t)lroundf(255*sat(value));
    }
}
static void bake_frame(int item,int worker,void *context){
    Result *r=&results[item];Scratch *s=&scratch[worker];int frame=*(int*)context+item;
    memset(r,0,sizeof(*r));r->frame=frame;
    /* The show hands the phase time to the view as a float; bake the same instants. */
    r->wall=(double)(float)((double)frame/RFB_FRAMES_PER_SECOND);
    RfpTime time=rfp_timeline(r->wall);r->physical=time.physical_s;r->blend=(float)rfp_load_view_blend(r->wall);
    float rms_blend,average_blend;rfv_blends(time.physical_rate,1,time.rx_cells,&rms_blend,&average_blend);
    double peak_delta=reference_pass(s,time.physical_s,rms_blend,average_blend);
    RfpState state=rfp_state(time.physical_s);r->reader_a=state.reader_a;r->tag_a=state.tag_a;
    r->delta_reference=rfv_delta_reference(peak_delta);
    r->top[0]=rfv_total_reference(time.physical_s)*RFV_GRADIENT_PER_FIELD;r->top[1]=r->delta_reference*RFV_GRADIENT_PER_FIELD;
    r->wanted[0]=r->blend<1;r->wanted[1]=r->blend>0;
    if(encoding==RFB_LEGACY)for(int v=0;v<2;v++)memcpy(s->scalar[v],s->live[v],sizeof(double)*LS);
    else fine_pass(s,time.physical_s,rms_blend,average_blend);
    for(int v=0;v<2;v++){
        double peak=rfv_gradient_grid(s->scalar[v],s->gradient[v],grid[0],grid[1],grid[2],lo,hi);
        /* The legend is a readout of today's model: unless asked otherwise it
         * keeps the live grid's peak, whatever grid the cloud is drawn from. */
        if(!fine_peak&&encoding!=RFB_LEGACY)peak=rfv_gradient_grid(s->live[v],s->live_gradient[v],LX,LY,LZ,lo,hi);
        r->peak[v]=(float)peak;
        if(r->wanted[v])pack_view(s,r,v);
    }
    trace_lines(s->vector,r);sample_arrows(s->vector,time.physical_s,r);
}

/* ---- deciding which frames share a volume ------------------------------------------ */
typedef struct { float *probe;float base; } Stored;
static Stored *stored[2];static int stored_count[2],stored_room[2];
static int *stored_id[2];
/* Does `candidate`, shifted by one constant, show what `probe` shows? */
static bool same_picture(const float *probe,const float *candidate,float log_top,float *shift){
    float low=1e30f,high=-1e30f;int seen=0;
    for(int n=0;n<probe_count;n++){
        if(probe[n]-log_top<=-RFV_LOG_SPAN)continue;
        float d=probe[n]-candidate[n];if(d<low)low=d;if(d>high)high=d;seen++;
        if(high-low>2*tolerance)return false;
    }
    if(seen<16)return false; /* too little of it on the lattice to judge */
    *shift=(low+high)*.5f;
    for(int n=0;n<probe_count;n++)
        if(probe[n]-log_top<=-RFV_LOG_SPAN&&candidate[n]+*shift-log_top>-RFV_LOG_SPAN+tolerance)return false;
    return true;
}

static void run_selfcheck(void){
    /* The fine kernels at today's settings must give the live path's numbers.
     * Not to the last bit: the live grid's nodes are placed in single precision,
     * so mirrored nodes sit a few nanometres apart (about 1.6e-6 of the field). */
    const int frames[]={35,140,180,350,1400,2100,2380,2600,3080,3850,4200};
    Scratch *s=&scratch[0];double worst=0;
    for(size_t j=0;j<sizeof(frames)/sizeof(*frames);j++){
        double wall=(double)frames[j]/RFB_FRAMES_PER_SECOND;RfpTime time=rfp_timeline(wall);
        float rms_blend,average_blend;rfv_blends(time.physical_rate,1,time.rx_cells,&rms_blend,&average_blend);
        reference_pass(s,time.physical_s,rms_blend,average_blend);fine_pass(s,time.physical_s,rms_blend,average_blend);
        for(int v=0;v<2;v++){
            double peak=0,error=0;
            for(int i=0;i<LS;i++){peak=fmax(peak,s->live[v][i]);error=fmax(error,fabs(s->live[v][i]-s->scalar[v][i]));}
            printf("  frame %4d (t %.2f s) %s: peak %.4e T, largest difference %.2e of the peak\n",frames[j],wall,v?"load ":"total",peak,peak>0?error/peak:0);
            if(peak>1e-18)worst=fmax(worst,error/peak);
        }
    }
    printf("selfcheck: fine kernels against the live kernels, worst %.2e of the peak: %s\n",worst,worst<1e-5?"PASS":"FAIL");
    exit(worst<1e-5?0:1);
}

int main(int argc,char **argv){
    const char *out_path=NULL;char note[96]="";
    for(int i=1;i<argc;i++){
        if(strlen(note)+strlen(argv[i])+2<sizeof(note)){strcat(note,argv[i]);strcat(note," ");}
        if(!strcmp(argv[i],"--selfcheck")){selfcheck=true;continue;}
        if(i+1>=argc)die("missing option value");
        const char *key=argv[i],*value=argv[++i];
        if(strlen(note)+strlen(value)+2<sizeof(note)&&strcmp(key,"--out")){strcat(note,value);strcat(note," ");}
        if(!strcmp(key,"--level"))level=atoi(value);
        else if(!strcmp(key,"--encoding"))encoding=!strcmp(value,"legacy")?RFB_LEGACY:!strcmp(value,"r8log")?RFB_R8LOG:-1;
        else if(!strcmp(key,"--antenna-pieces"))pieces=atoi(value);
        else if(!strcmp(key,"--delay-step-ps"))delay_step=atof(value)*1e-12;
        else if(!strcmp(key,"--tolerance"))tolerance=atof(value);
        else if(!strcmp(key,"--range"))code_range=atof(value);
        else if(!strcmp(key,"--legend-peak"))fine_peak=!strcmp(value,"fine");
        else if(!strcmp(key,"--threads"))threads=atoi(value);
        else if(!strcmp(key,"--out"))out_path=value;
        else die("unknown option");
    }
    if(level<1||level>3||encoding<0||pieces<16||pieces%16||pieces>1024||delay_step<1e-13||delay_step>1e-10||tolerance<0||code_range<3.5||code_range>8)die("invalid options");
    if(!out_path&&!selfcheck)die("--out FILE is required");
    if(encoding==RFB_LEGACY&&level!=1)die("--encoding legacy is the live grid: use --level 1");
    if(threads<=0){long cores=sysconf(_SC_NPROCESSORS_ONLN);threads=cores>0?(int)cores:4;}
    if(threads>64)threads=64;
    double started=now();
    RfidModel model;rfid_model_init(&model);if(!rfp_init(&model))die("the model did not initialize");
    rfp_timeline(0); /* builds the clock before any thread reads it */
    frame_count=(int)lround(RFP_ANIMATION_SECONDS*RFB_FRAMES_PER_SECOND);
    NX=NY=LX<<(level-1);NZ=LZ<<(level-1);HALF=NX/2;TRI=HALF*(HALF+1)/2;
    probe_stride=HALF/PROBES_PER_SIDE;probe_count=PROBES_PER_SIDE*PROBES_PER_SIDE*PROBES_Z;
    if(encoding==RFB_LEGACY){grid[0]=LX;grid[1]=LY;grid[2]=LZ;volume_bytes=sizeof(float)*LS;}
    else{grid[0]=NX;grid[1]=NY;grid[2]=NZ;volume_bytes=(size_t)HALF*HALF*NZ;}
    build_pieces();
    printf("RFID field bake: level %d, grid %d x %d x %d (%.3f mm), %s, %d pieces a side (%d in all), arrival step %.2f ps (%d bins), %d threads\n",
        level,grid[0],grid[1],grid[2],(hi[0]-lo[0])*1000/(grid[0]-1),encoding==RFB_LEGACY?"legacy float":"8-bit log",pieces,piece_count,delay_step*1e12,bins,threads);
    reference=need(sizeof(*reference)*LS);parallel(LS,build_reference,NULL);
    if(encoding!=RFB_LEGACY||selfcheck){
        double t0=now();fine=need(sizeof(*fine)*(size_t)TRI*NZ);parallel(TRI*NZ,build_kernel,NULL);
        size_t terms=0;for(int i=0;i<TRI*NZ;i++)terms+=(size_t)fine[i].count;
        printf("  %d kernels for x >= y >= 0, %.1f terms each, %.0f MB, %.1f s\n",TRI*NZ,(double)terms/(TRI*NZ),terms*sizeof(Term)/1048576.0,now()-t0);
    }
    scratch=need(sizeof(*scratch)*threads);for(int i=0;i<threads;i++)scratch_init(&scratch[i]);
    if(selfcheck){if(level!=1||pieces!=16||fabs(delay_step-1e-11)>1e-16)die("--selfcheck needs today's settings: --level 1, 16 pieces, 10 ps");run_selfcheck();}
    if(!rfid_slice_init())die("the companion section did not initialize");

    FILE *out=fopen(out_path,"wb");if(!out)die("cannot write the output file");
    RfbHeader header;memset(&header,0,sizeof(header));
    memcpy(header.magic,RFB_MAGIC,8);header.version=RFB_VERSION;header.header_bytes=sizeof(header);header.fingerprint=rfb_fingerprint();
    header.fps=RFB_FRAMES_PER_SECOND;header.frame_count=(uint32_t)frame_count;
    for(int k=0;k<3;k++){header.full[k]=(uint32_t)grid[k];header.stored[k]=(uint32_t)(encoding==RFB_LEGACY||k==2?grid[k]:grid[k]/2);header.low[k]=lo[k];header.high[k]=hi[k];}
    header.encoding=(uint32_t)encoding;header.mirrored=encoding!=RFB_LEGACY;header.code_range=(float)code_range;header.tolerance=(float)tolerance;
    header.delay_step_ps=(float)(delay_step*1e12);header.antenna_pieces=(uint32_t)pieces;header.volume_bytes=(uint32_t)volume_bytes;
    header.volumes_offset=sizeof(header);snprintf(header.note,sizeof(header.note),"%s",note);
    if(fwrite(&header,sizeof(header),1,out)!=1)die("write failed");

    RfbFrame *rows=need(sizeof(*rows)*frame_count);RfbArrow *arrows=need(sizeof(*arrows)*RFB_ARROWS*frame_count);
    RfbSection *sections=need(sizeof(*sections)*frame_count);
    RfbLineSet *line_index=need(sizeof(*line_index)*frame_count);uint8_t *line_data=NULL;size_t line_bytes=0,line_room=0;int line_sets=0;
    /* Field lines follow the instantaneous field's direction. Once the box is
     * filled (2 ns), that pattern depends only on the ratio of the two loop
     * currents, so frames share one traced set per half degree of that ratio's
     * angle; before that every frame keeps its own. */
    enum { FAMILY=360 };int family_set[FAMILY];double family_reader[FAMILY],family_tag[FAMILY];for(int i=0;i<FAMILY;i++)family_set[i]=-1;
    int volumes=0,reused[2]={0,0},empty[2]={0,0},per_second[64][2];memset(per_second,0,sizeof(per_second));
    float highest_offset=-1e30f;
    int batch=threads*4;results=need(sizeof(*results)*batch);static RfidSlice slice;
    for(int first=0;first<frame_count;first+=batch){
        int count=frame_count-first<batch?frame_count-first:batch;
        parallel(count,bake_frame,&first);
        for(int n=0;n<count;n++){
            Result *r=&results[n];RfbFrame *row=&rows[r->frame];int second=r->frame/RFB_FRAMES_PER_SECOND;if(second>63)second=63;
            row->physical_s=r->physical;row->load_blend=r->blend;row->delta_reference=r->delta_reference;
            for(int v=0;v<2;v++){
                row->top[v]=r->top[v];row->peak[v]=r->peak[v];row->volume[v]=-1;
                for(int k=0;k<3;k++){row->march_low[v][k]=r->march_low[v][k];row->march_high[v][k]=r->march_high[v][k];}
                if(!r->wanted[v])continue;
                if(!r->visible[v]){empty[v]++;continue;}
                float log_top=log10f(r->top[v]),shift=0;int found=-1;
                for(int c=stored_count[v]-1;c>=0&&found<0;c--)
                    if(same_picture(r->probe[v],stored[v][c].probe,log_top,&shift)&&
                       (encoding==RFB_LEGACY||stored[v][c].base+shift-log_top<=(float)code_range-RFV_LOG_SPAN))found=c;
                if(found>=0){
                    row->volume[v]=stored_id[v][found];row->offset[v]=stored[v][found].base+shift-log_top;reused[v]++;free(r->probe[v]);
                }else{
                    if(stored_count[v]==stored_room[v]){
                        stored_room[v]=stored_room[v]?stored_room[v]*2:256;
                        stored[v]=realloc(stored[v],sizeof(Stored)*stored_room[v]);stored_id[v]=realloc(stored_id[v],sizeof(int)*stored_room[v]);
                        if(!stored[v]||!stored_id[v])die("out of memory");
                    }
                    stored[v][stored_count[v]]=(Stored){r->probe[v],r->base[v]};stored_id[v][stored_count[v]++]=volumes;
                    if(fwrite(r->codes[v],volume_bytes,1,out)!=1)die("write failed");
                    row->volume[v]=volumes++;row->offset[v]=r->base[v]-log_top;per_second[second][v]++;
                }
                if(encoding!=RFB_LEGACY&&row->offset[v]>highest_offset)highest_offset=row->offset[v];
                free(r->codes[v]);
            }
            /* field lines */
            row->line_set=-1;row->line_scale=0;
            if(r->line_count){
                bool shared=r->physical>=2e-9;int slot=-1;
                if(shared){
                    double angle=atan2(r->tag_a,r->reader_a);if(angle<0)angle+=RF_TAU*.5;
                    slot=(int)floor(angle/(RF_TAU*.5)*FAMILY);if(slot<0)slot=0;if(slot>=FAMILY)slot=FAMILY-1;
                }
                if(slot>=0&&family_set[slot]>=0){
                    row->line_set=family_set[slot];
                    row->line_scale=(float)((r->reader_a*family_reader[slot]+r->tag_a*family_tag[slot])/(family_reader[slot]*family_reader[slot]+family_tag[slot]*family_tag[slot]));
                }else{
                    if(line_bytes+r->line_bytes>line_room){line_room=(line_room+r->line_bytes)*2;line_data=realloc(line_data,line_room);if(!line_data)die("out of memory");}
                    memcpy(line_data+line_bytes,r->lines,r->line_bytes);
                    line_index[line_sets]=(RfbLineSet){line_bytes,(uint32_t)r->line_count,(uint32_t)r->line_points};line_bytes+=r->line_bytes;
                    if(slot>=0){family_set[slot]=line_sets;family_reader[slot]=r->reader_a;family_tag[slot]=r->tag_a;}
                    row->line_set=line_sets++;row->line_scale=1;
                }
            }
            free(r->lines);
            memcpy(arrows+(size_t)r->frame*RFB_ARROWS,r->arrows,sizeof(r->arrows));
            /* the companion display's section, exactly as the live module computes it */
            slice.valid=false;rfid_slice_compute((float)r->wall,1,&slice);
            RfbSection *section=&sections[r->frame];section->peak_delta=slice.peak_delta;
            memcpy(section->arrow_x,slice.arrow_x,sizeof(slice.arrow_x));memcpy(section->arrow_z,slice.arrow_z,sizeof(slice.arrow_z));
            for(int c=0;c<RFID_SLICE_CELLS;c++){
                float g[2]={slice.total_gradient[c],slice.delta_gradient[c]};uint16_t code[2];
                for(int v=0;v<2;v++)code[v]=g[v]>0?(uint16_t)lround(fmax(1,fmin(65535,(log10(g[v])+RFB_SECTION_FLOOR)*RFB_SECTION_STEPS))):0;
                section->total[c]=code[0];section->delta[c]=code[1];
            }
        }
        int done=first+count;
        if(done==frame_count||done/(frame_count/20)!=first/(frame_count/20)){
            double spent=now()-started;
            printf("  frame %4d of %d  %4d volumes  %5.1f s, about %.0f s left\n",done,frame_count,volumes,spent,spent*(frame_count-done)/done);fflush(stdout);
        }
    }
    header.volume_count=(uint32_t)volumes;
    uint64_t at=sizeof(header)+(uint64_t)volumes*volume_bytes;
    header.frames_offset=at;at+=sizeof(*rows)*(uint64_t)frame_count;
    header.arrows_offset=at;at+=sizeof(*arrows)*(uint64_t)RFB_ARROWS*frame_count;
    header.sections_offset=at;header.section_count=(uint32_t)frame_count;at+=sizeof(*sections)*(uint64_t)frame_count;
    header.line_index_offset=at;header.line_set_count=(uint32_t)line_sets;at+=sizeof(*line_index)*(uint64_t)line_sets;
    header.line_data_offset=at;header.line_data_bytes=line_bytes;at+=line_bytes;
    header.file_bytes=at;header.bake_seconds=now()-started;
    if(fwrite(rows,sizeof(*rows),frame_count,out)!=(size_t)frame_count||fwrite(arrows,sizeof(*arrows)*RFB_ARROWS,frame_count,out)!=(size_t)frame_count||
       fwrite(sections,sizeof(*sections),frame_count,out)!=(size_t)frame_count||(line_sets&&fwrite(line_index,sizeof(*line_index),line_sets,out)!=(size_t)line_sets)||
       (line_bytes&&fwrite(line_data,line_bytes,1,out)!=1))die("write failed");
    if(fseek(out,0,SEEK_SET)||fwrite(&header,sizeof(header),1,out)!=1||fclose(out))die("write failed");

    printf("New volumes by second of the phase (total view / load view):\n");
    for(int second=0;second<64;second++)printf("%s%2d:%3d/%-3d",second%8?"  ":"  ",second,per_second[second][0],per_second[second][1]),second%8==7?printf("\n"):0;
    printf("Total view: %d volumes stored, %d frames reuse one, %d frames show nothing.\n",stored_count[0],reused[0],empty[0]);
    printf("Load view:  %d volumes stored, %d frames reuse one, %d frames show nothing.\n",stored_count[1],reused[1],empty[1]);
    if(encoding!=RFB_LEGACY)printf("Brightest frame sits %.2f decades above its scale top; the codes allow %.2f.\n",highest_offset,code_range-RFV_LOG_SPAN);
    printf("Field lines: %d traced sets, %.1f MB. Arrows %.1f MB, companion section %.1f MB, frame table %.1f MB.\n",line_sets,(line_bytes+sizeof(*line_index)*line_sets)/1048576.0,
        sizeof(*arrows)*RFB_ARROWS*frame_count/1048576.0,sizeof(*sections)*frame_count/1048576.0,sizeof(*rows)*frame_count/1048576.0);
    printf("Volumes: %d x %.1f KB = %.1f MB. File %s: %.1f MB, model %016llx, baked in %.1f s.\n",volumes,volume_bytes/1024.0,volumes*(double)volume_bytes/1048576.0,
        out_path,header.file_bytes/1048576.0,(unsigned long long)header.fingerprint,header.bake_seconds);
    return 0;
}

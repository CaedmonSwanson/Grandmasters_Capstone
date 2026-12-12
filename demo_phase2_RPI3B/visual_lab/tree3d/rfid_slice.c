// An actual x/z section of the retarded field model at y = 0.
// The gradient grid keeps three y planes, but only the centre one is evaluated:
// both coils are mirror-symmetric about y = 0, so |B|(x,+y,z) = |B|(x,-y,z) and
// the central y-difference is zero. Filling the outer planes with the centre
// values gives the same gradient with a third of the kernels, memory and work.
#include "rfid_slice.h"
#include "rfid_field_math.h"
#include "rfid_model.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SX RFID_SLICE_X
#define SY RFID_SLICE_Y
#define SZ RFID_SLICE_Z
#define SS (SX*SY*SZ)
#define TAU 6.2831853071795864769
const float rfid_slice_low[3]={-.039f,-.002f,-.031f},rfid_slice_high[3]={.039f,.002f,.043f};
static RfpKernel *kernels;
static RfpField *field;
static double *total,*delta;
static float *total_gradient,*delta_gradient;
static bool ready;
static RfidSliceSource source;

static float clamp01(float x){return fmaxf(0,fminf(1,x));}
static float ease(float x){x=clamp01(x);return x*x*(3-2*x);}
static double magnitude(RfpVec3 b){return sqrt(b.x*b.x+b.y*b.y+b.z*b.z);}
static int index3(int x,int y,int z){return(z*SY+y)*SX+x;}

bool rfid_slice_ready(void){return ready;}
bool rfid_slice_init(void){
    if(ready)return true;
    const float *low=rfid_slice_low,*high=rfid_slice_high;
    kernels=calloc(SX*SZ,sizeof(*kernels));field=calloc(SX*SZ,sizeof(*field));
    total=calloc(SS,sizeof(*total));delta=calloc(SS,sizeof(*delta));
    total_gradient=calloc(SS,sizeof(*total_gradient));delta_gradient=calloc(SS,sizeof(*delta_gradient));
    if(!kernels||!field||!total||!delta||!total_gradient||!delta_gradient){rfid_slice_close();return false;}
    for(int z=0;z<SZ;z++)for(int x=0;x<SX;x++){
        RfpVec3 p={low[0]+(high[0]-low[0])*x/(SX-1),low[1]+(high[1]-low[1])*1/(SY-1),low[2]+(high[2]-low[2])*z/(SZ-1)};
        if(!rfp_kernel_init(&kernels[z*SX+x],p)){rfid_slice_close();return false;}
    }
    ready=true;return true;
}
void rfid_slice_set_source(RfidSliceSource chosen){source=chosen;}
void rfid_slice_compute(float wall_time,double playback,RfidSlice *out){
    if(source&&source(wall_time,playback,out))return;
    if(!ready){out->valid=false;return;}
    RfpTime time=rfp_timeline(wall_time);double physical=time.physical_s;
    if(out->valid&&out->physical_s==physical&&out->playback==playback){out->wall_time=wall_time;return;}
    double per_frame=time.physical_rate*fmax(playback,1)/60;
    float rms=ease((float)(log10(fmax(1e-15,per_frame*RFID_CARRIER_HZ))+.95)/1.05f);
    float average=time.rx_cells>=0?ease((float)(log10(fmax(1e-15,per_frame*RFID_SUBCARRIER_HZ))+.95)/1.05f):0;
    RfpPreparedFrame instant,frame,quad,off,quad_off,on,quad_on;
    double phase=-TAU*RFID_CARRIER_HZ*physical,duty=.5*rfp_state(physical).load_gate;
    rfp_prepare_frame(&instant,physical);
    if(rms>0){rfp_prepare_phase(&frame,physical,phase);rfp_prepare_phase(&quad,physical,phase+TAU*.25);}
    if(average>0){
        rfp_prepare_load_phase(&off,physical,phase,0);rfp_prepare_load_phase(&quad_off,physical,phase+TAU*.25,0);
        rfp_prepare_load_phase(&on,physical,phase,1);rfp_prepare_load_phase(&quad_on,physical,phase+TAU*.25,1);
    }
    double peak_delta=0;
    for(int cell=0;cell<SX*SZ;cell++){
        const RfpKernel *kernel=&kernels[cell];int i=index3(cell%SX,1,cell/SX);
        field[cell]=rfp_kernel_apply(kernel,&instant);
        double a=magnitude(field[cell].total_t),d=magnitude(field[cell].delta_t);a*=a;d*=d;
        if(rms>0){
            RfpField f=rfp_kernel_apply(kernel,&frame),q=rfp_kernel_apply(kernel,&quad);
            double fa=magnitude(f.total_t),qa=magnitude(q.total_t),fd=magnitude(f.delta_t),qd=magnitude(q.delta_t);
            double ra=(fa*fa+qa*qa)*.5,rd=(fd*fd+qd*qd)*.5;
            if(average>0){
                RfpField o=rfp_kernel_apply(kernel,&off),qo=rfp_kernel_apply(kernel,&quad_off);
                RfpField n=rfp_kernel_apply(kernel,&on),qn=rfp_kernel_apply(kernel,&quad_on);
                double oa=magnitude(o.total_t),ob=magnitude(qo.total_t),od=magnitude(o.delta_t),oe=magnitude(qo.delta_t);
                double na=magnitude(n.total_t),nb=magnitude(qn.total_t),nd=magnitude(n.delta_t),ne=magnitude(qn.delta_t);
                double aa=((1-duty)*(oa*oa+ob*ob)+duty*(na*na+nb*nb))*.5;
                double ad=((1-duty)*(od*od+oe*oe)+duty*(nd*nd+ne*ne))*.5;
                ra+=(aa-ra)*average;rd+=(ad-rd)*average;
            }
            a+=(ra-a)*rms;d+=(rd-d)*rms;
        }
        total[i]=sqrt(fmax(0,a));delta[i]=sqrt(fmax(0,d));peak_delta=fmax(peak_delta,delta[i]);
        total[i-SX]=total[i+SX]=total[i];delta[i-SX]=delta[i+SX]=delta[i]; /* mirror planes, see the note at the top */
    }
    rfv_gradient_grid(total,total_gradient,SX,SY,SZ,rfid_slice_low,rfid_slice_high);
    rfv_gradient_grid(delta,delta_gradient,SX,SY,SZ,rfid_slice_low,rfid_slice_high);
    for(int z=0;z<SZ;z++)for(int x=0;x<SX;x++){
        int i=index3(x,1,z);
        out->total_gradient[z*SX+x]=total_gradient[i];out->delta_gradient[z*SX+x]=delta_gradient[i];
    }
    int arrow=0;
    for(int z=3;z<SZ-2;z+=3)for(int x=3;x<SX-2;x+=3){
        RfpVec3 b=field[z*SX+x].total_t;out->arrow_x[arrow]=(float)b.x;out->arrow_z[arrow]=(float)b.z;arrow++;
    }
    out->valid=true;out->wall_time=wall_time;out->playback=playback;out->physical_s=physical;out->peak_delta=peak_delta;
}
void rfid_slice_close(void){
    free(kernels);free(field);free(total);free(delta);free(total_gradient);free(delta_gradient);
    kernels=NULL;field=NULL;total=delta=NULL;total_gradient=delta_gradient=NULL;ready=false;
}

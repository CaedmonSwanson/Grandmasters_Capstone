#include "rfid_field_math.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static size_t at(int x,int y,int z,int nx,int ny){return((size_t)z*ny+y)*nx+x;}
static double coordinate_mm(int i,int n,float low,float high){return((double)low+((double)high-low)*i/(n-1))*1000.;}
static void close_value(double got,double expected,double tolerance){
    if(!isfinite(got)||fabs(got-expected)>tolerance){
        fprintf(stderr,"gradient %.12g expected %.12g (tolerance %.3g)\n",got,expected,tolerance);
        abort();
    }
}
static void linear_fields(void){
    enum{NX=7,NY=5,NZ=9,N=NX*NY*NZ};
    const float low[3]={-.010f,-.021f,-.015f},high[3]={.018f,.007f,.025f};
    double samples[N];float gradient[N];
    // Include isolated axes: a mistaken stride or anisotropic spacing must fail.
    const double slopes[][3]={{0,0,0},{3,0,0},{0,4,0},{0,0,12},{3,-4,12}};
    for(size_t test=0;test<sizeof(slopes)/sizeof(slopes[0]);test++){
        for(int z=0;z<NZ;z++)for(int y=0;y<NY;y++)for(int x=0;x<NX;x++){
            double xx=coordinate_mm(x,NX,low[0],high[0]);
            double yy=coordinate_mm(y,NY,low[1],high[1]);
            double zz=coordinate_mm(z,NZ,low[2],high[2]);
            samples[at(x,y,z,NX,NY)]=.01+1e-6*(slopes[test][0]*xx+slopes[test][1]*yy+slopes[test][2]*zz);
        }
        double expected=1e-6*sqrt(slopes[test][0]*slopes[test][0]+slopes[test][1]*slopes[test][1]+slopes[test][2]*slopes[test][2]);
        double maximum=rfv_gradient_grid(samples,gradient,NX,NY,NZ,low,high);
        close_value(maximum,expected,1e-14);
        for(int i=0;i<N;i++)close_value(gradient[i],expected,1e-12);
        // Every face, edge, and corner is included in the checks above.
    }
    // Also exercise two-sample axes: both ends must use the same secant slope.
    double pair[8]={.001,.001003,.001004,.001007,.001012,.001015,.001016,.001019};float pair_gradient[8];
    const float zero[3]={0,0,0},one_mm[3]={.001f,.001f,.001f};
    double corrected=13e-6/(1000.*one_mm[0]);
    close_value(rfv_gradient_grid(pair,pair_gradient,2,2,2,zero,one_mm),corrected,1e-14);
    for(int i=0;i<8;i++)close_value(pair_gradient[i],corrected,1e-12);
}
static void quadratic_grid(int refinement){
    int nx=4*refinement+1,ny=6*refinement+1,nz=8*refinement+1;
    size_t count=(size_t)nx*ny*nz;
    double *samples=malloc(count*sizeof(*samples));float *gradient=malloc(count*sizeof(*gradient));assert(samples&&gradient);
    const float low[3]={.001f,.002f,.003f},high[3]={.017f,.020f,.027f};
    double expected_max=0;
    for(int z=0;z<nz;z++)for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        double xx=coordinate_mm(x,nx,low[0],high[0]),yy=coordinate_mm(y,ny,low[1],high[1]),zz=coordinate_mm(z,nz,low[2],high[2]);
        samples[at(x,y,z,nx,ny)]=.001+1e-6*(.03*xx*xx+.04*yy*yy+.12*zz*zz);
    }
    double maximum=rfv_gradient_grid(samples,gradient,nx,ny,nz,low,high);
    for(int z=0;z<nz;z++)for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        int indices[3]={x,y,z},dims[3]={nx,ny,nz};double g[3],coefficient[3]={.03,.04,.12};
        for(int axis=0;axis<3;axis++){
            double position=coordinate_mm(indices[axis],dims[axis],low[axis],high[axis]);
            double step=((double)high[axis]-low[axis])*1000./(dims[axis]-1);
            // A quadratic's central derivative is exact at every interior grid
            // point. One-sided differences equal the derivative at a half-step.
            if(indices[axis]==0)position+=step*.5;
            if(indices[axis]==dims[axis]-1)position-=step*.5;
            g[axis]=2*coefficient[axis]*position*1e-6;
        }
        double expected=sqrt(g[0]*g[0]+g[1]*g[1]+g[2]*g[2]);
        close_value(gradient[at(x,y,z,nx,ny)],expected,1e-12);
        expected_max=fmax(expected_max,expected);
    }
    close_value(maximum,expected_max,1e-14);
    free(samples);free(gradient);
}
static void quadratic_boundary_convergence(void){
    const float low[3]={.001f,0,0},high[3]={.017f,.004f,.006f};
    double previous_error=0;
    for(int refinement=1;refinement<=4;refinement*=2){
        int nx=4*refinement+1;size_t count=(size_t)nx*4;
        double *samples=malloc(count*sizeof(*samples));float *gradient=malloc(count*sizeof(*gradient));assert(samples&&gradient);
        for(int z=0;z<2;z++)for(int y=0;y<2;y++)for(int x=0;x<nx;x++){
            double xx=coordinate_mm(x,nx,low[0],high[0]);samples[at(x,y,z,nx,2)]=.001+1e-6*.03*xx*xx;
        }
        rfv_gradient_grid(samples,gradient,nx,2,2,low,high);
        double true_edge=2*.03*coordinate_mm(0,nx,low[0],high[0])*1e-6;
        double error=gradient[0]-true_edge;
        assert(error>0);
        if(previous_error)close_value(error/previous_error,.5,1e-6);
        previous_error=error;free(samples);free(gradient);
    }
}
static void invalid_inputs(void){
    double samples[8]={0};float output[8]={7};const float lo[3]={0,0,0},hi[3]={1,1,1},flat[3]={1,0,1};
    assert(isnan(rfv_gradient_grid(samples,output,1,2,2,lo,hi))&&output[0]==7);
    assert(isnan(rfv_gradient_grid(samples,output,2,2,2,lo,flat))&&output[0]==7);
    assert(isnan(rfv_gradient_grid(NULL,output,2,2,2,lo,hi))&&output[0]==7);
}
int main(void){
    linear_fields();quadratic_grid(1);quadratic_grid(2);quadratic_grid(4);quadratic_boundary_convergence();invalid_inputs();
    puts("Field gradient: T/mm units, anisotropic axes, constant and 3-4-12 slopes, quadratic interiors and boundary convergence PASS");
    return 0;
}

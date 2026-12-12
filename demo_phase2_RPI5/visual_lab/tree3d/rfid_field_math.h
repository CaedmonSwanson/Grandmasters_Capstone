#ifndef ECE453_RFID_FIELD_MATH_H
#define ECE453_RFID_FIELD_MATH_H
#include <math.h>
#include <stddef.h>

/* Scalar samples are |B| in tesla, laid out as (z*ny+y)*nx+x.
 * Bounds are metres. Central differences become one-sided at each boundary;
 * output is the magnitude of the spatial gradient in T/mm (not dB/dt).
 * Returns the largest computed magnitude. Invalid grids return NAN and leave
 * output untouched. Input/output arrays must not overlap. */
static inline double rfv_gradient_grid(const double *samples,float *gradient,
                                       int nx,int ny,int nz,
                                       const float low[3],const float high[3]){
    if(!samples||!gradient||!low||!high||nx<2||ny<2||nz<2)return NAN;
    const int dims[3]={nx,ny,nz};
    double step_mm[3];
    for(int a=0;a<3;a++){
        step_mm[a]=((double)high[a]-(double)low[a])*1000.0/(dims[a]-1);
        if(!isfinite(step_mm[a])||step_mm[a]<=0)return NAN;
    }
    const size_t row=(size_t)nx,plane=(size_t)nx*(size_t)ny;
    double maximum=0;
    for(int z=0;z<nz;z++)for(int y=0;y<ny;y++)for(int x=0;x<nx;x++){
        const size_t i=(size_t)z*plane+(size_t)y*row+(size_t)x;
        const int xm=x>0,xp=x<nx-1,ym=y>0,yp=y<ny-1,zm=z>0,zp=z<nz-1;
        double gx=(samples[i+xp]-samples[i-xm])/((xp+xm)*step_mm[0]);
        double gy=(samples[i+(size_t)yp*row]-samples[i-(size_t)ym*row])/((yp+ym)*step_mm[1]);
        double gz=(samples[i+(size_t)zp*plane]-samples[i-(size_t)zm*plane])/((zp+zm)*step_mm[2]);
        double magnitude=sqrt(gx*gx+gy*gy+gz*gz);
        gradient[i]=(float)magnitude;
        maximum=fmax(maximum,magnitude);
    }
    return maximum;
}
#endif

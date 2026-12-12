#ifndef ECE453_RFID_CAMERA_MOTION_H
#define ECE453_RFID_CAMERA_MOTION_H
#include <math.h>

/* Camera presentation only: radians, millimetres, elapsed RFID screen seconds.
 * One continuous orbit direction; pause/scrub are deterministic. */
typedef struct { double azimuth,elevation,distance; } RfvMotion;
static inline double rfv_motion_ease(double u){
    u=fmax(0.0,fmin(1.0,u));return u*u*u*(10.0+u*(-15.0+6.0*u));
}
static inline double rfv_layer_inspection(double wall){
    return rfv_motion_ease((wall-40)/4)*(1-rfv_motion_ease((wall-54)/6));
}
static inline RfvMotion rfv_camera_motion(double wall,double duration){
    const double tau=6.2831853071795864769;
    if(!isfinite(duration)||duration<=0)duration=64;
    if(!isfinite(wall))wall=0;
    double t=fmax(0,fmin(duration,wall)),u=t/duration;
    double breath=u<=.5?rfv_motion_ease(u*2):rfv_motion_ease((1-u)*2);
    // Magnification changes: +25% at the ends, -25% at closest approach.
    RfvMotion m={.42+tau*t/15,.14,112-(112-35/.75)*breath};
    double dive=rfv_motion_ease((t-8)/2)*(1-rfv_motion_ease((t-13.5)/2.5));
    m.elevation-=.69*dive; // hold below the board10–13.5s, during energization
    double rise=rfv_motion_ease((t-duration*2/3)/(duration/6));
    m.elevation+=(.66-.14)*rise; // usual angle only during the final third
    // An overhead inspection during the late copper-layer tour, then return.
    double inspection=rfv_layer_inspection(t);
    m.elevation+=(1.25-m.elevation)*inspection;
    m.distance+=(112-m.distance)*inspection;
    return m;
}
/* One second per display: ALL,L1,L2,L3,L4,then ALL again. */
static inline int rfv_copper_layer(double wall){
    return wall>=44&&wall<54?(int)floor(wall-44)%5:0;
}
#endif

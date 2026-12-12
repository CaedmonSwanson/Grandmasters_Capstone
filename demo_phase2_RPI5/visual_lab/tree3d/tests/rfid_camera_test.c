#include "../rfid_camera_motion.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    assert(fabs(rfv_camera_motion(0,64).distance-112)<1e-10);
    assert(fabs(rfv_camera_motion(64,64).distance-112)<1e-10);
    assert(fabs(rfv_camera_motion(32,64).distance-35/.75)<1e-10);
    assert(rfv_camera_motion(0,64).elevation<.2);
    assert(rfv_camera_motion(12,64).elevation<0);
    assert(rfv_camera_motion(40,64).elevation>0);
    RfvMotion prev=rfv_camera_motion(0,64);
    for(int step=1;step<=64000;step++){
        double t=step*.001;RfvMotion m=rfv_camera_motion(t,64);
        assert(isfinite(m.azimuth)&&isfinite(m.elevation)&&isfinite(m.distance));
        assert(m.azimuth>prev.azimuth);assert(m.distance>=35/.75-1e-9&&m.distance<=112+1e-9);
        assert(fabs(m.elevation-prev.elevation)<.001&&fabs(m.distance-prev.distance)<.1);
        if(t<44||t>=54)assert(rfv_copper_layer(t)==0);
        prev=m;
    }
    int layers[5]={0};
    for(int i=0;i<10;i++)layers[rfv_copper_layer(44+i+.5)]++;
    for(int i=0;i<5;i++)assert(layers[i]==2);
    assert(rfv_camera_motion(44,64).elevation>1.2);
    assert(rfv_camera_motion(53.9,64).elevation>1.2);
    assert(fabs(rfv_camera_motion(64,64).elevation-.66)<1e-10);
    puts("RFID camera: 64,000 continuous samples, one-way orbit, zoom limits, underside pass, two late layer laps PASS");
}

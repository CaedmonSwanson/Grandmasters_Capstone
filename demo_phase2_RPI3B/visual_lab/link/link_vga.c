#include "link_vga.h"
#include "../tree3d/vga_signal.h"
#include <string.h>

/* vga_signal.c reads row*80+40 of a 1200-line frame, scaled to the image it is
 * given. A 1600x15 image whose line r holds that source line therefore gives
 * the model exactly the pixels it would read from the full frame:
 *   iy = (r*80+40)*15/1200 = r     ix = x*1600/1600 = x */
void link_vga_from_image(Image frame,int segment,const VgaTelemetry *statistics,LinkVgaCapture *out){
    memset(out,0,sizeof(*out));out->segment=segment;
    for(int c=0;c<3;c++){
        out->mean_volts[c]=statistics->mean_volts[c];out->peak_volts[c]=statistics->peak_volts[c];
        for(int b=0;b<6;b++)out->duty[c][b]=statistics->duty[c][b];
    }
    memcpy(out->scanline,statistics->scanline,sizeof(out->scanline));
    if(!frame.data||frame.width<1||frame.height<1)return;
    for(int row=0;row<LINK_VGA_ROWS;row++){
        int iy=(row*80+40)*frame.height/VGA_V_ACTIVE;if(iy>=frame.height)iy=frame.height-1;
        for(int x=0;x<LINK_VGA_WIDTH;x++){
            int ix=(int)((double)x*frame.width/VGA_H_ACTIVE);if(ix>=frame.width)ix=frame.width-1;
            Color p=frame.format==PIXELFORMAT_UNCOMPRESSED_R8G8B8A8?((Color*)frame.data)[iy*frame.width+ix]:GetImageColor(frame,ix,iy);
            out->codes[row][x][0]=p.r>>2;out->codes[row][x][1]=p.g>>2;out->codes[row][x][2]=p.b>>2;
        }
    }
}
void link_vga_telemetry(const LinkVgaCapture *capture,double system_time,VgaTelemetry *out){
    static Color pixels[LINK_VGA_ROWS*LINK_VGA_WIDTH];static uint32_t cached_id;static uint64_t cached_session;static bool cached;
    if(!cached||cached_id!=capture->id||cached_session!=capture->session){
        for(int row=0;row<LINK_VGA_ROWS;row++)for(int x=0;x<LINK_VGA_WIDTH;x++){
            const uint8_t *code=capture->codes[row][x];
            pixels[row*LINK_VGA_WIDTH+x]=(Color){(unsigned char)(code[0]<<2),(unsigned char)(code[1]<<2),(unsigned char)(code[2]<<2),255};
        }
        cached=true;cached_id=capture->id;cached_session=capture->session;
    }
    Image proxy={.data=pixels,.width=LINK_VGA_WIDTH,.height=LINK_VGA_ROWS,.mipmaps=1,.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    /* Whole-frame statistics come from the master's full image, not this proxy,
     * so the proxy's own are not computed (they were overwritten below). */
    vga_signal_sample_raster_window(proxy,system_time,out);
    for(int c=0;c<3;c++){
        out->mean_volts[c]=capture->mean_volts[c];out->peak_volts[c]=capture->peak_volts[c];
        for(int b=0;b<6;b++)out->duty[c][b]=capture->duty[c][b];
    }
    memcpy(out->scanline,capture->scanline,sizeof(out->scanline));
}

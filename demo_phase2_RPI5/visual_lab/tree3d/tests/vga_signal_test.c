#include "../vga_signal.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static bool near(double x,double y){return fabs(x-y)<1e-6;}
int main(void){
    assert(vga_signal_channel(67.999)==-1&&vga_signal_channel(68)==0);
    assert(vga_signal_channel(82.999)==0&&vga_signal_channel(83)==1);
    assert(vga_signal_channel(92.999)==1&&vga_signal_channel(93)==2);
    assert(vga_signal_channel(102.999)==2&&vga_signal_channel(103)==-1);
    assert(vga_signal_scope_active(68)&&vga_signal_scope_active(109.999)&&!vga_signal_scope_active(110));
    assert(vga_signal_segment(67.999)==-1&&vga_signal_segment(68)==0);
    assert(vga_signal_segment(83)==1&&vga_signal_segment(93)==2);
    assert(vga_signal_segment(103)==3&&vga_signal_segment(109.999)==3&&vga_signal_segment(110)==-1);
    for(int segment=0;segment<4;segment++)assert(vga_signal_segment(vga_signal_segment_begin(segment))==segment);
    assert(vga_signal_segment_begin(-1)==-1&&vga_signal_segment_begin(4)==-1);
    double full=vga_dac_voltage(63);assert(near(full,.6988632356246407));assert(near(vga_dac_voltage(0),0));
    assert(near(VGA_PIXEL_CLOCK_HZ/VGA_H_TOTAL/VGA_V_TOTAL,70));
    assert(near(vga_active_fraction(),.7111111111111111));
    for(unsigned n=0;n<64;n++){
        assert(vga_reverse6(vga_reverse6(n))==n);
        if(n)assert(vga_dac_voltage(vga_reverse6(n))>vga_dac_voltage(vga_reverse6(n-1)));
    }
    const int gpios[3]={16,10,4};
    for(int i=0;i<18;i++){
        const VgaLed *l=&vga_leds[i];assert(l->channel==i/6&&l->bit==i%6);
        assert(l->gpio==gpios[l->channel]+l->bit&&l->pin==vga_gpio_pins[l->channel][l->bit]);
        assert(vga_header_gpio(l->pin)==l->gpio);
        assert(vga_header_name(l->pin)[0]=="RGB"[l->channel]);assert(vga_header_name(l->pin)[1]=='0'+l->bit);
        assert(l->x>0&&l->x<20.32f&&l->y>15&&l->y<34.036f);
    }
    assert(!strcmp(vga_header_name(3),"VSYNC")&&!strcmp(vga_header_name(5),"HSYNC"));
    for(int pin=1;pin<=38;pin++){
        Vector2 a=vga_header_position(pin),b=vga_header_position(pin+2);assert(fabsf(a.x-b.x)<.0001f&&fabsf(a.y-b.y-2.54f)<.0001f);
    }
    Image image=GenImageColor(256,192,(Color){255,0,0,255});VgaTelemetry v;
    vga_signal_sample_image(image,&v);assert(v.valid);
    for(int c=0;c<3;c++){
        for(int b=0;b<6;b++)assert(near(v.duty[c][b],c==0?vga_active_fraction():0));
        assert(near(v.peak_volts[c],c==0?full:0));
        assert(near(v.mean_volts[c],c==0?full*vga_active_fraction():0));
        for(int i=0;i<VGA_SCOPE_SAMPLES;i++)assert(v.scanline[c][i]==(c==0?63:0));
    }
    ImageClearBackground(&image,(Color){4,0,0,255});vga_signal_sample_image(image,&v);
    for(int b=0;b<6;b++)assert(near(v.duty[0][b],b==5?vga_active_fraction():0));
    assert(near(v.peak_volts[0],vga_dac_voltage(32)));
    ImageClearBackground(&image,BLACK);
    ImageDrawRectangle(&image,0,0,128,192,(Color){0,255,0,255});vga_signal_sample_image(image,&v);
    for(int b=0;b<6;b++)assert(near(v.duty[1][b],.5*vga_active_fraction()));
    for(int i=0;i<VGA_SCOPE_SAMPLES;i++)assert(v.scanline[1][i]==(i<VGA_SCOPE_SAMPLES/2?63:0));
    ImageClearBackground(&image,(Color){255,0,0,255});
    vga_signal_sample_raster(image,68,&v);assert(v.valid&&v.scan_active&&v.scope_fill==0&&v.current_physical[0]==63);
    assert(vga_signal_net_active("R0",&v)&&vga_signal_net_active("LR5",&v)&&vga_signal_net_active("V_RED",&v));
    assert(!vga_signal_net_active("G0",&v)&&!vga_signal_net_active("V3P3",&v));
    vga_signal_sample_raster(image,69,&v);assert(v.scope_fill>0&&v.scope_fill<1);
    vga_signal_sample_raster(image,71,&v);assert(v.scope_fill==1&&v.scope_start_us>0);
    /* Sweep all selected row intervals: blanking must force all DAC sources low,
     * and the cursor must traverse every80x80 active footprint. */
    unsigned char seen[15][20]={{0}};int blank_regions=0;
    for(int i=0;i<15000;i++){
        /* tiny uniform image avoids expensive frame statistics in this sweep */
        Image tiny={.data=image.data,.width=1,.height=1,.mipmaps=1,.format=image.format};
        vga_signal_sample_raster(tiny,68+i*.001,&v);
        if(v.scan_active){assert(v.box_x>=0&&v.box_x<1600&&v.box_y>=0&&v.box_y<1200);seen[v.box_y/80][v.box_x/80]=1;assert(v.current_physical[0]==63);}
        else{blank_regions|=1<<v.h_region;assert(!v.current_physical[0]&&!vga_signal_net_active("R0",&v));}
    }
    assert((blank_regions&30)==30);for(int y=0;y<15;y++)for(int x=0;x<20;x++)assert(seen[y][x]);
    /* FullRGB uses one shared cursor, but all18 physical GPIO bits are live.
     * Low/blanking behavior is identical to each monochrome segment. */
    ImageClearBackground(&image,(Color){255,128,4,255});
    for(int i=0;i<700;i++){
        Image tiny={.data=image.data,.width=1,.height=1,.mipmaps=1,.format=image.format};
        vga_signal_sample_raster(tiny,103+i*.01,&v);assert(v.inspect_active);
        if(v.scan_active){
            assert(v.current_logical[0]==63&&v.current_logical[1]==32&&v.current_logical[2]==1);
            assert(v.current_physical[0]==63&&v.current_physical[1]==1&&v.current_physical[2]==32);
            assert(vga_signal_led_on(0,4,&v)&&vga_signal_led_on(1,0,&v)&&vga_signal_led_on(2,5,&v));
            assert(vga_signal_net_active("V_RED",&v)&&vga_signal_net_active("V_GREEN",&v)&&vga_signal_net_active("V_BLUE",&v));
            assert(!vga_signal_led_on(1,5,&v)&&!vga_signal_led_on(2,0,&v));
        }else for(int c=0;c<3;c++)assert(!v.current_physical[c]&&v.current_volts[c]==0);
    }
    /* A one-pixel pulse used to vanish whenever moving point samples straddled
     * it. A completed physical-clock bin must retain its exact extrema and
     * every bit transition while the viewport shifts by fractional clocks. */
    Image pulse=GenImageColor(1600,1,BLACK);ImageDrawPixel(&pulse,137,0,(Color){255,128,4,255});
    const int pulse_tick=2*VGA_H_TOTAL+137,bin_tick=(pulse_tick/VGA_SCOPE_BIN_CLOCKS)*VGA_SCOPE_BIN_CLOCKS;
    for(int step=0;step<=400;step++){
        vga_signal_sample_raster(pulse,72+step*.0001,&v);
        assert(fmod(v.scope_first_tick,VGA_SCOPE_BIN_CLOCKS)==0);
        int i=(bin_tick-(int)v.scope_first_tick)/VGA_SCOPE_BIN_CLOCKS;
        assert(i>=0&&i<v.scope_count);
        assert(v.scope_min[0][i]==0&&v.scope_max[0][i]==63);
        assert(v.scope_first[0][i]==0&&v.scope[0][i]==0);
        assert(v.scope_bit_and[0][i]==0&&v.scope_bit_or[0][i]==63);
        assert(v.scope_max[1][i]==0&&v.scope_max[2][i]==0);
    }
    /* Exercise the same fixed bins with three independent channels inRGB. */
    for(int step=0;step<=40;step++){
        vga_signal_sample_raster(pulse,105+step*.0001,&v);
        int i=(bin_tick-(int)v.scope_first_tick)/VGA_SCOPE_BIN_CLOCKS;
        assert(i>=0&&i<v.scope_count);
        assert(v.scope_max[0][i]==63&&v.scope_max[1][i]==32&&v.scope_max[2][i]==1);
        assert(v.scope_bit_or[0][i]==63&&v.scope_bit_or[1][i]==1&&v.scope_bit_or[2][i]==32);
    }
    UnloadImage(pulse);
    UnloadImage(image);vga_signal_sample_image((Image){0},&v);assert(!v.valid);
    puts("VGA: native pin/LED mapping, resistor transfer, all64 corrected levels, DMT timing, 15/10/10s colors, decimated raster, exact blanking, active net gates, fullRGB bit gating, fixed-clock peak/transition preservation, image-based duty PASS");
    return 0;
}

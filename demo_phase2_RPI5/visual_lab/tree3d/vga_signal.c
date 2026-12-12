/* Native caedmon-binary-dac net/footprint data; sampled display diagnostics.
 * Timing is the DMT 1600x1200@70 target, not a measured Pi deployment mode.
 * VGA is a parallel resistor DAC: pixel words, not a PWM brightness carrier.
 *
 * The model was drawn from the first adapter board (binary_dac.PcbDoc), whose six resistor weights
 * are reversed: GPIO bit 0 drives the 549 ohm resistor, the largest weight, so the Pi sends each
 * colour's six bits reversed. The corrected board has bit 0 on its smallest weight and gets the bits
 * as they are. vga_signal_set_board says which board this display drives; behind the knob
 * vga.model_follows_board (original 0: always the reversed board) the model then lights the GPIO
 * bits, LEDs and scope bit traces of that board. Every voltage stays the same number. The raster
 * cursor's read-out sits on the show's band; the talk, which hides the strip under that band, draws
 * it on a backing fitted to its words (vga_signal_draw_cursor_fitted). The talk's vga_adapter loop
 * shows the four passes in turn, one a play (vga_signal_cycle_time). */
#include "vga_signal.h"
#include "fast_lines.h"
#include "../output_map.h"
#include "../quality.h"
#include "raymath.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

const double vga_dac_resistors[6]={549,1100,2200,4420,8760,17600};
const int vga_gpio_pins[3][6]={{36,11,12,35,38,40},{19,23,32,33,8,10},{7,29,31,26,24,21}};
#define LED(c,b,g,p,i,x,y) {c,b,g,p,i,(x)-20.32f,(y)-34.036f}
const VgaLed vga_leds[18]={
 LED(0,0,16,36,39,38.862f,63.309f),LED(0,1,17,11,38,36.576f,63.246f),
 LED(0,2,18,12,36,34.224f,63.246f),LED(0,3,19,35,37,31.938f,63.246f),
 LED(0,4,20,38,34,29.652f,63.246f),LED(0,5,21,40,35,27.366f,63.309f),
 LED(1,0,10,19,40,38.862f,57.658f),LED(1,1,11,23,33,36.576f,57.721f),
 LED(1,2,12,32,32,34.290f,57.721f),LED(1,3,13,33,31,32.004f,57.658f),
 LED(1,4,14,8,30,29.718f,57.658f),LED(1,5,15,10,29,27.366f,57.658f),
 LED(2,0,4,7,41,38.862f,51.054f),LED(2,1,5,29,26,36.576f,51.054f),
 LED(2,2,6,31,28,34.290f,51.054f),LED(2,3,7,26,25,32.004f,51.054f),
 LED(2,4,8,24,27,29.718f,51.054f),LED(2,5,9,21,24,27.366f,50.991f)
};
#undef LED
static const int header_gpio[40]={-1,-1,2,-1,3,-1,4,14,-1,15,17,18,27,-1,22,23,-1,24,10,-1,9,25,11,8,-1,7,0,1,5,-1,6,12,13,-1,19,16,26,20,-1,21};
static const char *header_net[40]={"NC","NC","VSYNC","NC","HSYNC","GND","B0","G4","GND","G5","R1","R2","NC","GND","NC","NC","NC","NC","G0","GND","B5","NC","G1","B4","GND","B3","NC","NC","B1","GND","B2","G2","G3","GND","R3","R0","NC","R4","GND","R5"};
const char *vga_header_name(int pin){return pin>=1&&pin<=40?header_net[pin-1]:"?";}
int vga_header_gpio(int pin){return pin>=1&&pin<=40?header_gpio[pin-1]:-1;}
Vector2 vga_header_position(int pin){
    if(pin<1||pin>40)return(Vector2){0,0};
    return(Vector2){((pin-1)%2?12.954f:10.414f)-20.32f,52.324f-((pin-1)/2)*2.54f-34.036f};
}
int vga_signal_segment(double t){return t<68||t>=110?-1:t<83?0:t<93?1:t<103?2:3;}
double vga_signal_segment_begin(int segment){const double begins[4]={68,83,93,103};return segment>=0&&segment<4?begins[segment]:-1;}
int vga_signal_channel(double t){int segment=vga_signal_segment(t);return segment>=0&&segment<3?segment:-1;}
Color vga_signal_color(double t){int c=vga_signal_channel(t);return c==0?(Color){255,0,0,255}:c==1?(Color){0,255,0,255}:c==2?(Color){0,0,255,255}:WHITE;}
bool vga_signal_scope_active(double t){return t>=VGA_RGB_BEGIN&&t<VGA_SCOPE_END;}
/* The talk's loop over SYSTEM 103-110 (vga_adapter): play `loop` (from 0) shows the pass of the order
 * all, red, green, blue, again; the loop's time is fitted to that pass's seconds, so its raster walk is
 * whole in every play. */
double vga_signal_cycle_time(int loop,double t,double *rate){
    static const int order[4]={3,0,1,2};
    int segment=order[(loop%4+4)%4];
    double begin=vga_signal_segment_begin(segment),end=segment==3?VGA_SCOPE_END:vga_signal_segment_begin(segment+1);
    double u=fmin(fmax((t-VGA_RGB_END)/(VGA_SCOPE_END-VGA_RGB_END),0),1);
    if(rate)*rate=(end-begin)/(VGA_SCOPE_END-VGA_RGB_END);
    return fmin(begin+u*(end-begin),end-1e-6);
}
static unsigned reverse6(unsigned n){unsigned out=0;for(int i=0;i<6;i++)out|=((n>>i)&1u)<<(5-i);return out;}
static double dac_voltage(unsigned code){
    double g=1.0/75.0,n=0;
    for(int i=0;i<6;i++){double branch=1/vga_dac_resistors[i];g+=branch;if(code&(1u<<i))n+=3.3*branch;}
    return n/g;
}
/* The board the model stands for. 0: the reversed board (the model as drawn, and the original);
 * 1: the corrected board, when vga_signal_set_board named it and vga.model_follows_board is on. */
static int fitted_board=LAB_BOARD_REVERSED; /* what vga_signal_set_board was told */
static int model;
static unsigned model_generation;           /* the knobs' generation the model was decided at; 0: decide again */
/* Once per sample or scope picture, never per code: the knob is read again only when the knobs change. */
static void model_update(void){
    unsigned generation=lab_quality_generation();
    if(generation==model_generation)return;
    model_generation=generation;
    int next=fitted_board==LAB_BOARD_CORRECTED&&lab_quality("vga.model_follows_board",0)>=.5f;
    if(next!=model){printf("VGA model: the %s board's bit order (vga.model_follows_board)\n",next?"corrected":"reversed");fflush(stdout);}
    model=next;
}
void vga_signal_set_board(int board){
    fitted_board=board==LAB_BOARD_CORRECTED?LAB_BOARD_CORRECTED:LAB_BOARD_REVERSED;
    model_generation=0;model_update();
}
/* The scope evaluates these about 200,000 times when it samples a frame: the
 * 64 six-bit codes are computed once, by the same arithmetic, so the results
 * are the same numbers. Codes above 63 are computed as before.
 * Per board: the reversed board gets the logical code reversed and its bit i drives
 * vga_dac_resistors[i]; the corrected board gets the code as it is and its bit i drives
 * vga_dac_resistors[5-i], so its voltage is the reversed board's for the mirrored code. */
static double voltage_table[2][64];static unsigned char reverse_table[2][64];static bool tables_ready;
static void tables(void){
    if(tables_ready)return;
    for(unsigned c=0;c<64;c++){
        voltage_table[0][c]=dac_voltage(c);reverse_table[0][c]=(unsigned char)reverse6(c);
        voltage_table[1][c]=dac_voltage(reverse6(c));reverse_table[1][c]=(unsigned char)c;
    }
    tables_ready=true;
}
/* The model's bit order and voltages without looking at the knob: for the loops below, after one model_update. */
static unsigned physical_bits(unsigned n){if(n<64){tables();return reverse_table[model][n];}return model?n:reverse6(n);}
static double physical_volts(unsigned code){if(code<64){tables();return voltage_table[model][code];}return dac_voltage(model?reverse6(code):code);}
unsigned vga_reverse6(unsigned n){model_update();return physical_bits(n);}
double vga_dac_voltage(unsigned code){model_update();return physical_volts(code);}
double vga_active_fraction(void){return(double)VGA_H_ACTIVE*VGA_V_ACTIVE/(VGA_H_TOTAL*VGA_V_TOTAL);}
static Color image_pixel(Image im,int x,int y){
    if(im.format==PIXELFORMAT_UNCOMPRESSED_R8G8B8A8)return((Color*)im.data)[y*im.width+x];
    return GetImageColor(im,x,y);
}
void vga_signal_sample_image(Image image,VgaTelemetry *out){
    memset(out,0,sizeof(*out));if(!image.data||image.width<1||image.height<1)return;
    model_update();
    int dx=image.width/256,dy=image.height/192;if(dx<1)dx=1;if(dy<1)dy=1;
    unsigned count=0,hits[3][6]={{0}};double total[3]={0},peak[3]={0};
    for(int y=dy/2;y<image.height;y+=dy)for(int x=dx/2;x<image.width;x+=dx){
        Color p=image_pixel(image,x,y);unsigned codes[3]={p.r>>2,p.g>>2,p.b>>2};count++;
        for(int c=0;c<3;c++){
            unsigned bits=physical_bits(codes[c]);double v=physical_volts(bits);total[c]+=v;if(v>peak[c])peak[c]=v;
            for(int b=0;b<6;b++)hits[c][b]+=(bits>>b)&1u;
        }
    }
    for(int c=0;c<3;c++){
        out->mean_volts[c]=(float)(total[c]/count*vga_active_fraction());out->peak_volts[c]=(float)peak[c];
        for(int b=0;b<6;b++)out->duty[c][b]=(float)((double)hits[c][b]/count*vga_active_fraction());
    }
    for(int i=0;i<VGA_SCOPE_SAMPLES;i++){
        int x=(int)(((double)i+.5)*image.width/VGA_SCOPE_SAMPLES);if(x>=image.width)x=image.width-1;
        Color p=image_pixel(image,x,image.height/2);out->scanline[0][i]=p.r>>2;out->scanline[1][i]=p.g>>2;out->scanline[2][i]=p.b>>2;
    }
    out->valid=1;
}
/* The coarse cursor samples15 representative active scanlines, skipping79
 * rows between them. Horizontal porch ratios remain exact. The final50 blank
 * vertical rows have their proportional share in the decimated frame. */
static double raster_tick(double elapsed,double duration){
    double u=fmax(0,fmin(1,elapsed/duration));
    return (0.7*u+0.3*u*u)*(VGA_V_TOTAL/80.0)*VGA_H_TOTAL;
}
static unsigned raster_code(Image im,int c,double tick){
    int row=(int)(tick/VGA_H_TOTAL);double x=fmod(tick,VGA_H_TOTAL);
    if(row<0||row>=15||x<0||x>=VGA_H_ACTIVE||!im.data)return 0;
    int ix=(int)(x*im.width/VGA_H_ACTIVE),iy=(row*80+40)*im.height/VGA_V_ACTIVE;
    if(ix>=im.width)ix=im.width-1;if(iy>=im.height)iy=im.height-1;
    Color p=image_pixel(im,ix,iy);return(c==0?p.r:c==1?p.g:p.b)>>2;
}
/* raster_code for a whole pixel clock, as the scope bins use it: for a
 * non-negative integer tick the division and fmod above are exact, so this is
 * the same arithmetic without the floating-point remainder. */
static unsigned raster_code_at(Image im,int c,int tick){
    if(tick<0)return raster_code(im,c,tick);
    int row=tick/VGA_H_TOTAL,x=tick%VGA_H_TOTAL;
    if(row>=15||x>=VGA_H_ACTIVE||!im.data)return 0;
    int ix=(int)((double)x*im.width/VGA_H_ACTIVE),iy=(row*80+40)*im.height/VGA_V_ACTIVE;
    if(ix>=im.width)ix=im.width-1;if(iy>=im.height)iy=im.height-1;
    Color p=image_pixel(im,ix,iy);return(c==0?p.r:c==1?p.g:p.b)>>2;
}
bool vga_signal_led_on(int c,int bit,const VgaTelemetry*v){return v&&v->valid&&v->scan_active&&c>=0&&c<3&&bit>=0&&bit<6&&(v->current_physical[c]&(1u<<bit));}
bool vga_signal_net_active(const char*net,const VgaTelemetry*v){
    if(!net||!v||!v->valid||!v->scan_active)return false;
    if(!strcmp(net,"GND"))return v->current_physical[0]||v->current_physical[1]||v->current_physical[2];
    const char*n=net;if(*n=='L')n++;
    int c=*n=='R'?0:*n=='G'?1:*n=='B'?2:-1;
    if(c>=0&&n[1]>='0'&&n[1]<='5'&&!n[2])return vga_signal_led_on(c,n[1]-'0',v);
    if(!strcmp(net,"V_RED"))return v->current_physical[0]!=0;
    if(!strcmp(net,"V_GREEN"))return v->current_physical[1]!=0;
    if(!strcmp(net,"V_BLUE"))return v->current_physical[2]!=0;
    return false;
}
static void sample_raster_window(Image image,double t,VgaTelemetry*out);
void vga_signal_sample_raster(Image image,double t,VgaTelemetry*out){
    vga_signal_sample_image(image,out);sample_raster_window(image,t,out);
}
/* vga_signal_sample_raster without the whole-frame statistics (mean, peak, duty,
 * scanline stay 0): for a caller that sets them itself, as link_vga_telemetry
 * does from the master's capture. Every other field is the same. */
void vga_signal_sample_raster_window(Image image,double t,VgaTelemetry *out){
    memset(out,0,sizeof(*out));if(!image.data||image.width<1||image.height<1)return;
    out->valid=1;sample_raster_window(image,t,out);
}
static void sample_raster_window(Image image,double t,VgaTelemetry*out){
    if(!out->valid||!vga_signal_scope_active(t))return;
    model_update();
    int channel=vga_signal_channel(t);double begin=vga_signal_segment_begin(vga_signal_segment(t));
    double duration=channel==0?15:channel<0?7:10,elapsed=fmax(0,t-begin);
    out->inspect_active=1;out->trace_tick=raster_tick(elapsed,duration);
    int row=(int)(out->trace_tick/VGA_H_TOTAL);double x=fmod(out->trace_tick,VGA_H_TOTAL);
    out->scan_active=row<15&&x<VGA_H_ACTIVE;
    out->scan_x=(int)x;out->scan_y=row*80+40;
    out->box_x=(int)(x/80)*80;out->box_y=row*80;out->box_w=out->box_h=80;
    out->h_region=row>=15?4:x<1600?0:x<1664?1:x<1856?2:3;
    double low=raster_tick(fmax(0,elapsed-2),duration);
    double high=elapsed<2?raster_tick(2,duration):out->trace_tick;
    out->scope_start_us=low/VGA_PIXEL_CLOCK_HZ*1e6;out->scope_end_us=high/VGA_PIXEL_CLOCK_HZ*1e6;
    out->scope_fill=high>low?(out->trace_tick-low)/(high-low):0;
    out->scope_first_tick=floor(low/VGA_SCOPE_BIN_CLOCKS)*VGA_SCOPE_BIN_CLOCKS;
    out->scope_count=(int)ceil((out->trace_tick-out->scope_first_tick)/VGA_SCOPE_BIN_CLOCKS);
    if(out->scope_count<0)out->scope_count=0;
    if(out->scope_count>VGA_SCOPE_SAMPLES)out->scope_count=VGA_SCOPE_SAMPLES;
    for(int c=0;c<3;c++){
        unsigned code=channel>=0&&channel!=c?0:raster_code(image,c,out->trace_tick);
        out->current_logical[c]=code;out->current_physical[c]=physical_bits(code);out->current_volts[c]=physical_volts(out->current_physical[c]);
        for(int i=0;i<out->scope_count;i++){
            int begin_tick=(int)out->scope_first_tick+i*VGA_SCOPE_BIN_CLOCKS;
            int end_tick=(int)ceil(fmin(begin_tick+VGA_SCOPE_BIN_CLOCKS,out->trace_tick));
            unsigned lo=63,hi=0,bits_and=63,bits_or=0,last=0;
            for(int tick=begin_tick;tick<end_tick;tick++){
                unsigned sample=channel<0||channel==c?raster_code_at(image,c,tick):0;
                unsigned bits=physical_bits(sample);
                if(tick==begin_tick)out->scope_first[c][i]=sample;
                if(sample<lo)lo=sample;if(sample>hi)hi=sample;
                bits_and&=bits;bits_or|=bits;last=sample;
            }
            out->scope[c][i]=last;
            out->scope_min[c][i]=lo;out->scope_max[c][i]=hi;
            out->scope_bit_and[c][i]=bits_and;out->scope_bit_or[c][i]=bits_or;
        }
    }
}
/* The raster cursor: the 80 x 80 block the scan is in, outlined in the pass's colour (the RGB pass adds
 * a red, a green and a blue bar), and its read-out at the lower left: the part of the line, the pixel and
 * the GPIO code there. The show draws the read-out on a band that sits on the scene's strip; the talk,
 * which hides that strip, on a backing fitted to the words (vga_signal_draw_cursor_fitted). */
static Color cursor_colour(int channel){
    return channel==0?(Color){255,70,80,255}:channel==1?(Color){90,255,125,255}:channel==2?(Color){110,170,255,255}:(Color){211,250,229,255};
}
static void cursor_box(const VgaTelemetry*v,int channel,Color c){
    if(!v->scan_active)return;
    Rectangle r={v->box_x,v->box_y,v->box_w,v->box_h};DrawRectangleLinesEx(r,4,c);
    DrawRectangleLinesEx((Rectangle){r.x-3,r.y-3,r.width+6,r.height+6},1,Fade(WHITE,.7f));
    if(channel<0){
        const Color rgb[3]={{255,91,111,255},{98,255,148,255},{113,172,255,255}};
        for(int i=0;i<3;i++)DrawRectangle(r.x+4+i*24,r.y+4,24,4,rgb[i]);
    }
}
static const char*cursor_words(const VgaTelemetry*v,int channel){
    static const char*const regions[]={"ACTIVE PIXELS","FRONT PORCH","H SYNC","BACK PORCH","V BLANK"};
    return channel<0?TextFormat("%s / X%04d Y%04d / R%02X G%02X B%02X",regions[v->h_region],v->scan_x,v->scan_y,v->current_physical[0],v->current_physical[1],v->current_physical[2]):TextFormat("%s / X%04d Y%04d / %02X",regions[v->h_region],v->scan_x,v->scan_y,v->current_physical[channel]);
}
void vga_signal_draw_cursor(const VgaTelemetry*v,int channel,Font mono){
    if(!v->valid||!v->inspect_active)return;
    Color c=cursor_colour(channel);
    cursor_box(v,channel,c);
    DrawRectangle(30,1060,channel<0?950:720,48,(Color){0,0,0,225});
    DrawTextEx(mono,cursor_words(v,channel),(Vector2){42,1072},22,.2f,c);
}
void vga_signal_draw_cursor_fitted(const VgaTelemetry*v,int channel,Font mono){
    if(!v->valid||!v->inspect_active)return;
    Color c=cursor_colour(channel);
    cursor_box(v,channel,c);
    /* A panel as the talk's own (talk_kit.c kit_panel: the show's panel fill, a 1 px rule), at the talk's
     * 24 px margin, 12 px around the words. It fits the widest the words get, ACTIVE PIXELS with every
     * figure (the mono face gives each glyph one width), so it keeps one size while the part of the line
     * changes, four times a line. It is opaque, so every picture of it is what the CRT shows (a
     * translucent fill leaves the canvas's alpha below 1, which the Mac's window and a saved picture show
     * differently from the Pi's DAC pass). */
    const char*widest=channel<0?"ACTIVE PIXELS / X0000 Y0000 / R00 G00 B00":"ACTIVE PIXELS / X0000 Y0000 / 00";
    Rectangle panel={24,1060,ceilf(MeasureTextEx(mono,widest,22,.2f).x)+24,48};
    DrawRectangleRec(panel,(Color){4,15,10,255});
    DrawRectangleLinesEx(panel,1,(Color){36,73,53,255});
    DrawTextEx(mono,cursor_words(v,channel),(Vector2){panel.x+12,1072},22,.2f,c);
}
/* Scope text through fast_lines.h: in bulk inside the scope's fast blocks, else DrawTextEx. */
static void text(Font f,const char*s,float x,float y,float size,Color c){fast_text(f,s,(Vector2){x,y},size,.35f,c);}
static const Color colors[3]={{255,99,111,255},{105,247,154,255},{105,168,255,255}};
static const Color ink={218,239,224,255},muted={104,148,122,255},grid={23,47,34,255};
static float scope_x(const VgaTelemetry*v,Rectangle r,double tick){
    double low=v->scope_start_us*VGA_PIXEL_CLOCK_HZ/1e6,high=v->scope_end_us*VGA_PIXEL_CLOCK_HZ/1e6;
    return r.x+r.width*(float)((tick-low)/fmax(high-low,.0001));
}
static void scope_grid(const VgaTelemetry*v,Rectangle r,Font mono,bool row_labels){
    double low=v->scope_start_us*VGA_PIXEL_CLOCK_HZ/1e6,high=v->scope_end_us*VGA_PIXEL_CLOCK_HZ/1e6;
    for(int x=0;x<(int)r.width;x++){
        double hp=fmod(low+(high-low)*x/r.width,VGA_H_TOTAL);
        Color blank=hp<1664?(Color){18,32,23,255}:hp<1856?(Color){30,25,31,255}:(Color){15,29,32,255};
        if(hp>=VGA_H_ACTIVE)DrawLine(r.x+x,r.y,r.x+x,r.y+r.height,blank);
    }
    for(int i=0;i<=4;i++){
        float y=r.y+r.height*(1-i/4.f);DrawLine(r.x,y,r.x+r.width,y,grid);
        if(row_labels||i==0||i==4)text(mono,TextFormat("%.1f",i*.2),29,y-9,17,muted);
    }
    for(int tick=(int)(low/80)*80;tick<=high;tick+=80){
        float x=scope_x(v,r,tick);if(x<r.x)continue;
        bool line=tick%VGA_H_TOTAL==0;DrawLine(x,r.y,x,r.y+r.height,line?(Color){61,101,73,255}:(Color){15,32,22,255});
    }
}
static void scope_trace(const VgaTelemetry*v,int channel,Rectangle r){
    Color c=colors[channel];Vector2 prior={0};bool have_prior=false;
    BeginScissorMode((int)r.x,(int)r.y,(int)r.width+1,(int)r.height+1);fast_lines_begin();
    for(int i=0;i<v->scope_count;i++){
        double tick=v->scope_first_tick+i*VGA_SCOPE_BIN_CLOCKS;
        float x0=scope_x(v,r,tick),x1=scope_x(v,r,fmin(tick+VGA_SCOPE_BIN_CLOCKS,v->trace_tick));
        float ymin=r.y+r.height*(1-(float)physical_volts(physical_bits(v->scope_max[channel][i]))/.8f);
        float ymax=r.y+r.height*(1-(float)physical_volts(physical_bits(v->scope_min[channel][i]))/.8f);
        Vector2 first={x0,r.y+r.height*(1-(float)physical_volts(physical_bits(v->scope_first[channel][i]))/.8f)};
        Vector2 last={x1,r.y+r.height*(1-(float)physical_volts(physical_bits(v->scope[channel][i]))/.8f)};
        if(have_prior)fast_line(prior,first,1.4f,c);
        fast_line(first,(Vector2){x1,first.y},1.5f,c);
        fast_line((Vector2){x1,first.y},last,1.5f,c);
        if(ymax-ymin>.2f){
            float center=(x0+x1)*.5f,w=fmaxf(1.2f,fminf(2.2f,x1-x0));
            fast_rect((Rectangle){x0,ymin,fmaxf(.7f,x1-x0),ymax-ymin},Fade(c,.10f));
            fast_line((Vector2){center,ymin},(Vector2){center,ymax},w,c);
        }
        prior=last;have_prior=true;
    }
    fast_lines_end();EndScissorMode();
}
static void scope_axis(const VgaTelemetry*v,Rectangle r,Font mono,float y){
    for(int i=0;i<=4;i++)text(mono,TextFormat("%.1f us",v->scope_start_us+(v->scope_end_us-v->scope_start_us)*i/4),r.x+r.width*i/4-(i==4?77:0),y,18,muted);
}
static void scope_bit_trace(const VgaTelemetry*v,int channel,int bit,Rectangle r,Color c){
    Vector2 prior={0};bool have_prior=false;unsigned mask=1u<<bit;
    BeginScissorMode((int)r.x,(int)r.y-2,(int)r.width+1,(int)r.height+4);fast_lines_begin();
    for(int i=0;i<v->scope_count;i++){
        double tick=v->scope_first_tick+i*VGA_SCOPE_BIN_CLOCKS;
        float x0=scope_x(v,r,tick),x1=scope_x(v,r,fmin(tick+VGA_SCOPE_BIN_CLOCKS,v->trace_tick));
        bool first_on=(physical_bits(v->scope_first[channel][i])&mask)!=0,last_on=(physical_bits(v->scope[channel][i])&mask)!=0;
        Vector2 first={x0,r.y+(first_on?0:r.height)},last={x1,r.y+(last_on?0:r.height)};
        if(have_prior)fast_line(prior,first,1.3f,c);
        fast_line(first,(Vector2){x1,first.y},1.3f,Fade(c,.75f));
        fast_line((Vector2){x1,first.y},last,1.3f,c);
        if((v->scope_bit_or[channel][i]^v->scope_bit_and[channel][i])&mask)fast_line((Vector2){(x0+x1)*.5f,r.y},(Vector2){(x0+x1)*.5f,r.y+r.height},1.3f,c);
        prior=last;have_prior=true;
    }
    fast_lines_end();EndScissorMode();
}
void vga_signal_draw_scope(const LabSnapshot *s,int width,int height,Font body,Font mono){
    (void)width;(void)height;const VgaTelemetry*v=&s->vga;int ch=vga_signal_channel(s->phase_time);
    model_update();ClearBackground((Color){2,9,5,255});
    /* Blocks of fast_lines.h hold only its own calls; scope_grid's 1-pixel GL lines stay
     * outside them (and with them its labels), so the order of every layer is kept. */
    fast_lines_begin();
    text(mono,"RGB OUTPUT / 75 OHM",24,20,25,ink);
    text(body,ch<0?"RGB raster / all 18 GPIO bits":TextFormat("%s / raster inspection",ch==0?"RED":ch==1?"GREEN":"BLUE"),24,60,25,ch<0?ink:colors[ch]);
    const char*region[]={"ACTIVE","FRONT PORCH","H SYNC","BACK PORCH","V BLANK"};
    if(ch<0){
        text(mono,TextFormat("PIXEL %04d,%04d",v->scan_x,v->scan_y),24,100,20,ink);
        text(mono,region[v->h_region],684,100,20,muted);
        fast_lines_end();
        for(int c=0;c<3;c++){
            float top=133+c*184;Rectangle r={85,top+39,914,116};
            fast_lines_begin();
            fast_rect_int(20,(int)(top-4),984,174,(Color){4,15,9,255}); /* DrawRectangle(20,top-4,...) */
            text(mono,c==0?"RED":c==1?"GREEN":"BLUE",28,top+5,22,colors[c]);
            text(mono,TextFormat("%.3f V",v->current_volts[c]),157,top+5,22,colors[c]);
            text(mono,TextFormat("GPIO %02X",v->current_physical[c]),327,top+7,20,ink);
            for(int b=0;b<6;b++){
                float x=642+b*59;bool on=(v->current_physical[c]>>b)&1;
                /* DrawCircle(x,top+16,6,...): int centre, as the call converted it */
                fast_circle((Vector2){(float)(int)x,(float)(int)(top+16)},6,on?colors[c]:grid);text(mono,TextFormat("%d",b),x+12,top+7,17,on?ink:muted);
            }
            fast_lines_end();
            scope_grid(v,r,mono,false);scope_trace(v,c,r);
            if(c==2){fast_lines_begin();scope_axis(v,r,mono,r.y+r.height+11);fast_lines_end();}
        }
    }else{
        Color color=colors[ch];text(mono,"189 MHz / 1600 x 1200 / 70 Hz",24,99,19,muted);
        fast_rect_int(24,133,976,49,(Color){10,29,17,255});
        text(mono,TextFormat("%.3f V",v->current_volts[ch]),39,143,27,color);
        text(mono,TextFormat("GPIO 0x%02X",v->current_physical[ch]),220,147,22,ink);
        text(mono,TextFormat("PIXEL %04d,%04d",v->scan_x,v->scan_y),448,147,22,ink);
        text(mono,region[v->h_region],823,148,21,color);
        fast_lines_end();
        Rectangle r={85,205,914,263};scope_grid(v,r,mono,true);scope_trace(v,ch,r);
        fast_lines_begin();scope_axis(v,r,mono,481);fast_lines_end();
        if(v->scope_fill>0)DrawLine(r.x+r.width*v->scope_fill,r.y,r.x+r.width*v->scope_fill,r.y+r.height,Fade(color,.65f));
        text(mono,"6 PHYSICAL GPIO BITS",25,523,20,ink);
        for(int b=0;b<6;b++){
            float y=559+b*23;text(mono,TextFormat("%c%d","RGB"[ch],b),27,y,18,color);
            bool high=(v->current_physical[ch]>>b)&1;DrawCircle(69,y+9,5,high?color:grid);
            scope_bit_trace(v,ch,b,(Rectangle){r.x,y,r.width,13},color);
        }
    }
    fast_lines_begin();
    text(mono,"H: 8.466 us ACTIVE | .339 FP | 1.016 SYNC | 1.608 BP",24,709,18,ink);
    text(body,"Source frame / peak-preserving trace / 80-row stride / modeled volts",24,740,17,muted);
    fast_lines_end();
}

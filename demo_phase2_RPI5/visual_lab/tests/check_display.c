#include "../display.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static bool near(float a,float b){return fabsf(a-b)<.001f;}
static void check_case(int lw,int lh,int ww,int wh,int fw,int fh){
    LabDisplayMap m=lab_display_mapping(1600,1200,lw,lh,ww,wh,fw,fh);
    assert(m.destination.x>=-.001f&&m.destination.y>=-.001f);
    assert(m.destination.x+m.destination.width<=fw+.001f);
    assert(m.destination.y+m.destination.height<=fh+.001f);
    assert(near(m.destination.width/m.destination.height,4.0f/3));
    for(int y=0;y<=16;y++)for(int x=0;x<=20;x++){
        Vector2 ui={(float)lw*x/20,(float)lh*y/16};
        Vector2 native=lab_display_logical_to_window(&m,ui);
        Vector2 inverse=lab_display_window_to_logical(&m,native);
        assert(near(ui.x,inverse.x)&&near(ui.y,inverse.y));
    }
    Rectangle top_menu={lw-171,28,149,34};
    Vector2 button_center={top_menu.x+top_menu.width/2,top_menu.y+top_menu.height/2};
    Vector2 native_button=lab_display_logical_to_window(&m,button_center);
    assert(CheckCollisionPointRec(lab_display_window_to_logical(&m,native_button),top_menu));
    // Blank letterbox bands are outside the UI, never accidental button hits.
    if(m.destination.x>1){Vector2 p=lab_display_window_to_logical(&m,(Vector2){0,wh/2.0f});assert(p.x<0);}
    if(m.destination.y>1){Vector2 p=lab_display_window_to_logical(&m,(Vector2){ww/2.0f,0});assert(p.y<0);}
}
int main(void){
    check_case(1200,900,1064,798,2128,1596); // Mac Retina fitted window, PCB logical UI.
    check_case(1600,1200,1064,798,2128,1596); // Same window, native tree UI.
    check_case(1200,900,1200,846,2400,1692); // Prior macOS content-height clamp: no guessed 54px correction.
    check_case(1600,1200,1600,1200,1600,1200); // Intended native CRT output.
    check_case(1200,900,1280,720,2560,1440); // Wide window, side letterbox bands.
    check_case(1200,900,800,900,1600,1800); // Tall window, top/bottom bands.
    check_case(1600,1200,1066,800,2132,1600); // Noninteger uniform fit/rounding.
    LabDisplayMap one=lab_display_mapping(1600,1200,1200,900,1064,798,1064,798);
    LabDisplayMap two=lab_display_mapping(1600,1200,1200,900,1064,798,2128,1596);
    Vector2 point={1050,46};
    Vector2 a=lab_display_logical_to_window(&one,point),b=lab_display_logical_to_window(&two,point);
    assert(near(a.x,b.x)&&near(a.y,b.y)); // Retina density must not move click targets.
    puts("Display mapping: 7 content/framebuffer cases, 2499 point round trips, top menu hits, letterbox exclusion, and DPI invariance passed.");
    return 0;
}

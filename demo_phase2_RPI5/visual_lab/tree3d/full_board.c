/* full_board.c - the chessboard's sixteen RFID boards as one array: the SCAN scene (one sweep of the 64
 * squares, the pieces found, the move) and the array the SYSTEM scene draws with full_board_world.
 *
 * Each module is the RFID board's real copper (visual_lab/assets/boards/rfid.pcbviz) placed on a 110 mm
 * pitch, so the 64 antenna centres sit on one 55 mm grid. Which square each chain, board and antenna
 * reads comes from acquisition_model.c. Two knobs of lane scan-board: scan.mounted_turn turns the copper
 * as the boards are mounted, and scan.board_ms_per_s runs the sweep at the firmware's pace (chain_read:
 * the four chains side by side, each read's steps), which the SYSTEM scene's ribbons and the talk's
 * ctrl_scan table follow too. Settings are read once a frame; geometry is recorded once and drawn
 * sixteen times. */
#include "full_board.h"
#include "camera_control.h"
#include "chess_models.h"
#include "rfid.h"
#include "rfid_physics.h"
#include "acquisition_model.h"
#include "static_geometry.h"
#include "system_scene.h"
#include "../pcb/pcb.h"
#include "../quality.h"
#include "raymath.h"
#include "rlgl.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* The PCB asset is 100 mm square. Its antenna centers are 55 mm apart.
 * A 110 mm module pitch therefore keeps all 64 antenna centers on the same
 * 55 mm grid, leaving a 10 mm assembly gap between neighboring modules.
 * This is a presentation assembly, pending the team's enclosure CAD. */
#define SQUARE_MM 55.0f
#define MODULE_MM (2*SQUARE_MM)
#define TOP_Z 10.8f
static PcbBoard board;
static PcbLayer far_layers[PCB_MAX_LAYERS]; /* the same copper with few triangles, for modules drawn small */
static PcbLayer mid_layers[PCB_MAX_LAYERS]; /* and at a middle detail (pcb.mid_px) */
static PcbLayer trim_layers[PCB_MAX_LAYERS]; /* far detail with fewer triangles (pcb.far_trim) */
static PcbLayer merged_layers[PCB_MAX_LAYERS]; /* and with pour corners merged on a 0.5 mm grid (pcb.overview_px) */
static bool far_ready,mid_ready,trim_ready,merged_ready;
static Material copper;
static Font body_font,mono_font;
static bool ready;
/* Settings, read once per full_board_world. */
static struct { bool static_vias,static_flash,flat,far_trim,no_depth,flash_discs,mounted; float lod_px,mid_px,via_lines_px,overview_px; int skip; } tune;
/* debug.skip_parts: measurement only. Leaves parts of the world out to find what each costs. */
enum { SKIP_COPPER=1,SKIP_DETAILS=2,SKIP_FLASH=4,SKIP_PIECES=8,SKIP_SURFACE=16 };
static const Color ink={213,237,220,255},mint={113,248,174,255},muted={113,155,132,255},gold={255,207,104,255},cyan={108,224,238,255};
static float clamp01(float x){return fmaxf(0,fminf(1,x));}
static float ease(float t){t=clamp01(t);return t*t*t*(10+t*(-15+6*t));}
static Vector3 xyz(float x,float y,float z){return(Vector3){x,y,z};}
Vector3 full_board_square_center(int s){return xyz(((s%8)-3.5f)*SQUARE_MM,((s/8)-3.5f)*SQUARE_MM,TOP_Z);}
Vector3 full_board_module_center(int i){return xyz(((i%4)-1.5f)*MODULE_MM,((i/4)-1.5f)*MODULE_MM,0);}
static int square_module(int s){return(s/16)*4+(s%8)/2;}

static bool valid_piece(char p){return p&&strchr("PNBRQKpnbrqk",p)!=NULL;}
static void label(Font font,const char *s,float x,float y,float size,Color c){DrawTextEx(font,s,(Vector2){x,y},size,.5f,c);}
static void circle_xy(Vector3 p,float radius,Color color){
    Vector3 a=xyz(p.x+radius,p.y,p.z);
    for(int j=1;j<=64;j++){float u=j*(2*PI/64);Vector3 b=xyz(p.x+cosf(u)*radius,p.y+sinf(u)*radius,p.z);DrawLine3D(a,b,color);a=b;}
}
static void square_xy(Vector3 p,float size,Color c){
    float r=size*.5f;Vector3 a=xyz(p.x-r,p.y-r,p.z),b=xyz(p.x+r,p.y-r,p.z),d=xyz(p.x+r,p.y+r,p.z),e=xyz(p.x-r,p.y+r,p.z);
    DrawTriangle3D(a,b,d,c);DrawTriangle3D(a,d,e,c);
}
static void square_outline(Vector3 p,float size,Color c){
    float r=size*.5f;Vector3 a=xyz(p.x-r,p.y-r,p.z),b=xyz(p.x+r,p.y-r,p.z),d=xyz(p.x+r,p.y+r,p.z),e=xyz(p.x-r,p.y+r,p.z);
    DrawLine3D(a,b,c);DrawLine3D(b,d,c);DrawLine3D(d,e,c);DrawLine3D(e,a,c);
}
static void mystery_piece(Vector3 p,float alpha){
    const float z[]={.8f,2,4,7,18,23,28,33,37,39},r[]={14,14,11,7,5,7,5,7,5,0};
    for(int j=0;j<10;j++)circle_xy(xyz(p.x,p.y,p.z+z[j]),r[j],Fade(mint,alpha));
    for(int k=0;k<16;k++){
        float a=k*2*PI/16;
        for(int j=0;j<9;j++)DrawLine3D(xyz(p.x+r[j]*cosf(a),p.y+r[j]*sinf(a),p.z+z[j]),xyz(p.x+r[j+1]*cosf(a),p.y+r[j+1]*sinf(a),p.z+z[j+1]),Fade(mint,alpha));
    }
}
static float board_rotation(int hero){
    /* Rotate the module so the old close-up coil (-27.5,-27.5) becomes the
     * selected square. Rotating the close-up camera by the same amount keeps
     * the reveal continuous for every possible first PV destination. */
    int x=hero%2,y=(hero/8)%2;
    return x?(y?PI:PI*.5f):(y?PI*1.5f:0);
}
static Vector3 transform_hero(Vector3 p,float angle,Vector3 module){
    return xyz(module.x+p.x*cosf(angle)-p.y*sinf(angle),module.y+p.x*sinf(angle)+p.y*cosf(angle),p.z);
}
/* scan.mounted_turn (original 0): every module's copper as the boards sit in the chessboard. The PCB
 * has A1 bottom-right ... A4 upper-left (its ANT-_A1 ... ANT-_A4 copper); the built board has A1
 * upper-left ... A4 bottom-right (chessboard_play/source/app/board_map.c): the PCB turned 180 degrees.
 * Turned so, the FFC connectors J600 and J601 sit on the module's +Y and -Y edges, where the chained
 * ribbons plug in (system_scene.c). The hero square's module keeps the close-up's turn while SCAN
 * starts and turns to the mounted one as the camera pulls back (reveal 0 to 1). */
#define MOUNTED_TURN PI
static float module_turn(float hero_turn,bool hero_module,float reveal){
    if(!tune.mounted)return hero_turn;
    if(!hero_module)return MOUNTED_TURN;
    return hero_turn+remainderf(MOUNTED_TURN-hero_turn,2*PI)*reveal;
}
static bool quarter_turn(float rotation){return fabsf(rotation-(PI*.5f)*lroundf(rotation/(PI*.5f)))<1e-3f;}
Vector3 full_board_native_point(const LabSnapshot *s,int module,Vector3 local){
    int hero=s&&s->move_to>=0&&s->move_to<64?s->move_to:0;
    bool mounted=lab_quality("scan.mounted_turn",0)>=.5f;   /* the routes are built once, not each frame */
    return transform_hero(local,mounted?MOUNTED_TURN:board_rotation(hero),full_board_module_center(module));
}
static Camera3D camera_for(double t,int hero,int w,int h,float ox,float oy,float zoom){
    Vector3 module=full_board_module_center(square_module(hero));float rotation=board_rotation(hero);
    (void)w;(void)h;
    Camera3D close=rfid_camera(RFP_ANIMATION_SECONDS,1080,860,0,0,1);
    close.position=transform_hero(close.position,rotation,module);close.target=transform_hero(close.target,rotation,module);
    float reveal=ease((float)(t-2)/3),sweep=clamp01((float)(t-5)/18);
    Vector3 end_target=xyz(0,0,14);
    float end_azimuth=-PI*.5f+.17f*sweep;
    float end_elevation=.91f+.08f*sinf(sweep*PI);
    float distance=760;
    // Keep the existing horizontal distance, halve the elevation above the
    // board, then pull back slightly to retain the whole array in the frame.
    float horizontal=distance*cosf(end_elevation),height=distance*sinf(end_elevation)*.5f;
    float framing=1.12f;
    Vector3 end=Vector3Add(end_target,xyz(horizontal*cosf(end_azimuth)*framing,horizontal*sinf(end_azimuth)*framing,height));
    Camera3D c={.position=Vector3Lerp(close.position,end,reveal),.target=Vector3Lerp(close.target,end_target,reveal),.up={0,0,1},.fovy=close.fovy+(42-close.fovy)*reveal,.projection=CAMERA_PERSPECTIVE};
    Vector3 d=Vector3Subtract(c.position,c.target);
    float r=Vector3Length(d),az=atan2f(d.y,d.x)+ox,el=asinf(d.z/fmaxf(.01f,r));el=Clamp(el+oy,-1.35f,1.48f);
    r*=zoom;c.position=Vector3Add(c.target,xyz(r*cosf(el)*cosf(az),r*cosf(el)*sinf(az),r*sinf(el)));
    return c;
}
static void module_vias(Vector3 p,float rotation,float opacity){
    for(int i=0;i<board.count;i++){
        const PcbPrimitive *v=&board.items[i];if(v->kind!=PCB_VIA_SHAPE)continue;
        int a=pcb_layer_index(&board,v->layer),b=pcb_layer_index(&board,v->end_layer);
        if(a<0||b<0)continue;
        int ra=0,rb=0;for(int j=0;j<=a;j++)ra+=board.layers[j].copper;for(int j=0;j<=b;j++)rb+=board.layers[j].copper;
        Vector3 top=transform_hero(xyz(v->x,v->y,(board.copper_count*.5f-ra+.5f)*2.4f),rotation,p);
        Vector3 bottom=transform_hero(xyz(v->x,v->y,(board.copper_count*.5f-rb+.5f)*2.4f),rotation,p);
        // Barrel follows native drill diameter; annular rings remain in
        // native copper meshes. Presentation stack spacing is exaggerated.
        DrawCylinderEx(bottom,top,fmaxf(.09f,v->hole*.5f+.03f),fmaxf(.09f,v->hole*.5f+.03f),6,Fade(gold,.28f*opacity));
    }
}
static void module_outlines(Vector3 p,float opacity){
    square_outline(xyz(p.x,p.y,.9f),100,Fade((Color){110,193,139,255},opacity*.82f));
    square_outline(xyz(p.x,p.y,-.8f),100,Fade((Color){43,96,63,255},opacity*.42f));
}
/* One module's via barrels (triangles) and outlines (lines), recorded once at
 * the array centre for each quarter turn the hero square can ask for, then
 * drawn sixteen times with a translation. */
static LabStatic module_baked[4];
static bool module_baked_tried[4];
static const LabStatic *module_details_baked(float rotation){
    int turn=(int)lroundf(rotation/(PI*.5f))&3;
    if(!module_baked_tried[turn]){
        module_baked_tried[turn]=true;
        lab_static_begin();module_vias(xyz(0,0,0),rotation,1);module_outlines(xyz(0,0,0),1);module_baked[turn]=lab_static_end();
    }
    return module_baked[turn].vao?&module_baked[turn]:NULL;
}
/* The same barrels as single lines, for modules so small that a barrel is
 * narrower than a pixel. */
static LabStatic module_lines[4];
static bool module_lines_tried[4];
static const LabStatic *module_via_lines(float rotation){
    int turn=(int)lroundf(rotation/(PI*.5f))&3;
    if(!module_lines_tried[turn]){
        module_lines_tried[turn]=true;lab_static_begin();
        for(int i=0;i<board.count;i++){
            const PcbPrimitive *v=&board.items[i];if(v->kind!=PCB_VIA_SHAPE)continue;
            int a=pcb_layer_index(&board,v->layer),b=pcb_layer_index(&board,v->end_layer);
            if(a<0||b<0)continue;
            int ra=0,rb=0;for(int j=0;j<=a;j++)ra+=board.layers[j].copper;for(int j=0;j<=b;j++)rb+=board.layers[j].copper;
            DrawLine3D(transform_hero(xyz(v->x,v->y,(board.copper_count*.5f-rb+.5f)*2.4f),rotation,xyz(0,0,0)),
                       transform_hero(xyz(v->x,v->y,(board.copper_count*.5f-ra+.5f)*2.4f),rotation,xyz(0,0,0)),gold);
        }
        module_lines[turn]=lab_static_end();
    }
    return module_lines[turn].vao?&module_lines[turn]:NULL;
}
static LabDetail module_small[16],module_mid[16],module_thin[16],module_tiny[16]; /* detail state per module (lab_view_small) */
static float overview_override; /* full_board_overview_override */
void full_board_overview_override(float px){overview_override=px;}
static void board_mesh(int index,float rotation,float opacity,int layer_rank){
    if(opacity<.002f)return;
    Vector3 p=full_board_module_center(index);
    if(!lab_view_box(xyz(p.x-52,p.y-52,-6),xyz(p.x+52,p.y+52,6)))return;
    Matrix rotate=MatrixRotateZ(rotation);
    /* Below pcb.lod_px pixels per millimetre the round caps, via holes and pad corners are smaller than a pixel. */
    float scale=lab_view_pixels_per_mm(p);
    /* Below pcb.mid_px a middle detail (six-sided caps, eight-sided via rings). */
    const PcbLayer *layers=far_ready&&lab_view_small(&module_small[index],scale,tune.lod_px)?
        (merged_ready&&lab_view_small(&module_tiny[index],scale,overview_override>0?overview_override:tune.overview_px)?merged_layers:tune.far_trim&&trim_ready?trim_layers:far_layers):
        mid_ready&&lab_view_small(&module_mid[index],scale,tune.mid_px)?mid_layers:board.layers;
    rlDisableBackfaceCulling();rlDisableDepthMask();
    Material drawn=copper;if(tune.flat)drawn.shader=lab_flat_shader(false); /* pcb.flat_shader: same colours, no texture fetch */
    /* pcb.copper_no_depth: nothing has written depth when copper is drawn (it is the first
     * thing in the scene and everything before it keeps depth writes off), so its depth
     * test always passes; skipping it changes no pixel. */
    if(tune.no_depth){rlDrawRenderBatchActive();rlDisableDepthTest();}
    bool lean=tune.flat&&lab_flat_mesh_begin(); /* the flat shader's meshes without DrawMesh's per-call material work */
    for(int pass=board.layer_count-1;pass>=0&&!(tune.skip&SKIP_COPPER);pass--){
        const PcbLayer *layer=&layers[pass];if(!layer->copper)continue;
        int rank=0;for(int i=0;i<=pass;i++)rank+=board.layers[i].copper?1:0;
        if(layer_rank>0&&rank!=layer_rank)continue;
        for(int g=0;g<PCB_GROUPS;g++){
            if(!layer->uploaded[g]||g==PCB_SILK||g==PCB_DRILL||g==PCB_BASE)continue;
            Color color=layer->color;
            float a=g==PCB_POUR?.18f:g==PCB_TRACK?.69f:.78f;
            color.a=(unsigned char)(255*a*opacity);
            copper.maps[MATERIAL_MAP_DIFFUSE].color=color;
            Matrix at=MatrixMultiply(rotate,MatrixTranslate(p.x,p.y,(layer_rank==0?(board.copper_count*.5f-rank+.5f)*2.4f:layer->z)));
            if(lean)lab_flat_mesh(&layer->mesh[g],at,color);else DrawMesh(layer->mesh[g],drawn,at);
        }
    }
    if(lean)lab_flat_mesh_end();
    if(tune.no_depth)rlEnableDepthTest();
    const LabStatic *baked=tune.static_vias&&quarter_turn(rotation)?module_details_baked(rotation):NULL; /* the hero module turning: drawn as it is */
    const LabStatic *lines=baked&&layer_rank==0&&lab_view_small(&module_thin[index],scale,tune.via_lines_px)?module_via_lines(rotation):NULL;
    if(tune.skip&SKIP_DETAILS){}
    else if(lines){
        /* A barrel is 0.36 mm across and seen through both walls (28% twice): the line carries the light of the part of a pixel it would cover. */
        lab_static_draw(lines,MatrixTranslate(p.x,p.y,0),WHITE,opacity*.48f*fminf(1,.36f*scale),LAB_STATIC_LINES);
        lab_static_draw(baked,MatrixTranslate(p.x,p.y,0),WHITE,opacity,LAB_STATIC_LINES);
    }
    else if(baked)lab_static_draw(baked,MatrixTranslate(p.x,p.y,0),WHITE,opacity,layer_rank==0?LAB_STATIC_ALL:LAB_STATIC_LINES);
    else{
        if(layer_rank==0)module_vias(p,rotation,opacity);
        rlDrawRenderBatchActive();
        module_outlines(p,opacity);
    }
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}
static void draw_chess_surface(float fade){
    if(fade<=0)return;
    rlDisableBackfaceCulling();rlDisableDepthMask();
    for(int s=0;s<64;s++){
        Color c=((s%8+s/8)&1)?(Color){218,244,219,255}:(Color){111,211,147,255};
        c.a=(unsigned char)(51*fade); // 20% opacity, revealed only after all 64 squares
        square_xy(full_board_square_center(s),SQUARE_MM,c);
    }
    for(int i=0;i<=8;i++){
        float p=(i-4)*SQUARE_MM;
        DrawLine3D(xyz(p,-220,TOP_Z+.02f),xyz(p,220,TOP_Z+.02f),Fade(mint,.28f*fade));
        DrawLine3D(xyz(-220,p,TOP_Z+.02f),xyz(220,p,TOP_Z+.02f),Fade(mint,.28f*fade));
    }
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}
/* Reduced sampling of the SAME coupled-loop field used by the close-up.
 * Reusable direction curves are traced through a 9^3 Biot-Savart kernel grid.
 * The presentation shows four carrier cycles per scheduler slot; it does not
 * imply RF oscillates at the animation rate or outward rings are matter. */
#define SCAN_GRID 9
#define SCAN_POINTS (SCAN_GRID*SCAN_GRID*SCAN_GRID)
#define SCAN_LINES 16
#define SCAN_STEPS 90
static Vector3 scan_field[2][SCAN_POINTS],scan_cloud[SCAN_POINTS];
static Vector3 scan_paths[2][SCAN_LINES][2][SCAN_STEPS];
static unsigned char scan_lengths[2][SCAN_LINES][2];
static float scan_strength[2][SCAN_POINTS];
static bool scan_field_ready;
static int scan_grid_index(int x,int y,int z){return(z*SCAN_GRID+y)*SCAN_GRID+x;}
static Vector3 scan_interpolate(int occupied,Vector3 p){
    float fx=(p.x+32)/8,fy=(p.y+32)/8,fz=(p.z+24)/8;
    int x=(int)floorf(fx),y=(int)floorf(fy),z=(int)floorf(fz);
    if(x<0||y<0||z<0||x>=8||y>=8||z>=8)return xyz(0,0,0);
    fx-=x;fy-=y;fz-=z;Vector3 b={0};
    for(int k=0;k<2;k++)for(int j=0;j<2;j++)for(int i=0;i<2;i++)
        b=Vector3Add(b,Vector3Scale(scan_field[occupied][scan_grid_index(x+i,y+j,z+k)],(i?fx:1-fx)*(j?fy:1-fy)*(k?fz:1-fz)));
    return b;
}
static void scan_field_init(void){
    if(scan_field_ready)return;
    RfpPreparedFrame frame;rfp_prepare_frame(&frame,1e-6);
    float maximum[2]={0};
    for(int z=0;z<9;z++)for(int y=0;y<9;y++)for(int x=0;x<9;x++){
        int i=scan_grid_index(x,y,z);Vector3 p=xyz(-32+x*8,-32+y*8,-24+z*8);scan_cloud[i]=p;
        RfpKernel kernel;rfp_kernel_init(&kernel,(RfpVec3){p.x*.001,p.y*.001,p.z*.001});RfpField f=rfp_kernel_apply(&kernel,&frame);
        scan_field[0][i]=xyz(f.no_tag_t.x,f.no_tag_t.y,f.no_tag_t.z);scan_field[1][i]=xyz(f.total_t.x,f.total_t.y,f.total_t.z);
        for(int o=0;o<2;o++){scan_strength[o][i]=Vector3Length(scan_field[o][i]);maximum[o]=fmaxf(maximum[o],scan_strength[o][i]);}
    }
    for(int o=0;o<2;o++)for(int i=0;i<SCAN_POINTS;i++)scan_strength[o][i]=clamp01(1+log10f(fmaxf(scan_strength[o][i]/maximum[o],1e-8f))/3);
    for(int o=0;o<2;o++)for(int seed=0;seed<SCAN_LINES;seed++){
        float angle=seed*2*PI/SCAN_LINES,r=14/fmaxf(fabsf(cosf(angle)),fabsf(sinf(angle)));
        for(int side=0;side<2;side++){
            Vector3 p=xyz(r*cosf(angle),r*sinf(angle),2);int direction=side?1:-1;
            for(int step=0;step<SCAN_STEPS;step++){
                scan_paths[o][seed][side][step]=p;scan_lengths[o][seed][side]++;
                Vector3 b=scan_interpolate(o,p);if(Vector3Length(b)<1e-15f)break;
                Vector3 mid=Vector3Add(p,Vector3Scale(Vector3Normalize(b),direction*.6f));b=scan_interpolate(o,mid);if(Vector3Length(b)<1e-15f)break;
                p=Vector3Add(p,Vector3Scale(Vector3Normalize(b),direction*1.2f));
            }
        }
    }
    scan_field_ready=true;
}
/* A flash's parts. The field cloud and the field-line paths are the same for
 * every flash of one kind; the arrowheads follow the carrier's sign. */
enum { FLASH_FIXED=1,FLASH_ARROWS=2 };
static void scan_flash_parts(Vector3 p,int o,float cloud,float paths,float arrows,float carrier,int parts){
    if(parts&FLASH_FIXED)for(int i=0;i<SCAN_POINTS;i++){
        float strength=scan_strength[o][i];if(strength<.12f)continue;
        Vector3 at=Vector3Add(p,scan_cloud[i]);Color c=ColorFromHSV(250-240*strength,.73f,1);
        DrawSphereEx(at,1.1f+strength*.9f,3,5,Fade(c,cloud*strength*.22f));
        if(i%64==63)lab_static_collect(); /* only acts while a set is being recorded */
    }
    for(int seed=0;seed<SCAN_LINES;seed++)for(int side=0;side<2;side++){
        int count=scan_lengths[o][seed][side];
        for(int i=1;i<count;i++){
            Vector3 a=Vector3Add(p,scan_paths[o][seed][side][i-1]),b=Vector3Add(p,scan_paths[o][seed][side][i]);
            if(parts&FLASH_FIXED)DrawLine3D(a,b,Fade(ink,paths));
            if((parts&FLASH_ARROWS)&&i%23==12){
                Vector3 dir=Vector3Scale(Vector3Normalize(Vector3Subtract(b,a)),(side?1:-1)*(carrier<0?-1:1));
                Vector3 wing=Vector3Normalize(Vector3CrossProduct(dir,xyz(0,0,1)));if(Vector3Length(wing)<.1f)wing=xyz(1,0,0);
                Vector3 back=Vector3Subtract(b,Vector3Scale(dir,2.2f));Color c=Fade(carrier>0?mint:cyan,arrows);
                DrawLine3D(b,Vector3Add(back,Vector3Scale(wing,.9f)),c);DrawLine3D(b,Vector3Subtract(back,Vector3Scale(wing,.9f)),c);
            }
        }
    }
}
/* The field cloud and field-line paths of one scan flash, for an empty and for
 * an occupied square, recorded once around the origin at full strength. */
static LabStatic flash_baked[2];
static bool flash_baked_tried[2];
static const LabStatic *scan_flash_baked(int o){
    if(!flash_baked_tried[o]){
        flash_baked_tried[o]=true;
        lab_static_begin();scan_flash_parts(xyz(0,0,0),o,1,1,0,0,FLASH_FIXED);flash_baked[o]=lab_static_end();
    }
    return flash_baked[o].vao?&flash_baked[o]:NULL;
}
/* The cloud as discs (scan.flash_discs): each sphere of the recorded set is
 * a 3-ring, 5-slice polyhedron drawn front and back; a disc facing the camera,
 * blended as those two faces are, covers the same area on average when its
 * radius is 0.872 of the sphere's (the polyhedron's outline is 0.76 of the
 * circle's area from the SCAN camera's 30-34 degree view; computed). */
static LabDiscs flash_discs[2];
static void scan_flash_discs_init(void){
    for(int o=0;o<2;o++){
        float data[SCAN_POINTS*4];unsigned char rgba[SCAN_POINTS*4];int n=0;
        for(int i=0;i<SCAN_POINTS;i++){
            float strength=scan_strength[o][i];if(strength<.12f)continue;
            Color c=Fade(ColorFromHSV(250-240*strength,.73f,1),strength*.22f);
            data[4*n]=scan_cloud[i].x;data[4*n+1]=scan_cloud[i].y;data[4*n+2]=scan_cloud[i].z;data[4*n+3]=(1.1f+strength*.9f)*.872f;
            rgba[4*n]=c.r;rgba[4*n+1]=c.g;rgba[4*n+2]=c.b;rgba[4*n+3]=c.a;n++;
        }
        flash_discs[o]=lab_discs_make(data,rgba,n);
    }
}
static void scan_flash_at(Vector3 p,float fade,float carrier,bool occupied);
static void scan_flash(Vector3 p,float u,bool occupied){
    float fade=ease(u/.12f)*(1-ease((u-.84f)/.16f)),carrier=cosf(8*PI*u);
    scan_flash_at(p,fade,carrier,occupied);
}
/* One flash: fade is the field's envelope; carrier (-1..1) turns the arrows and sets the brightness. */
static void scan_flash_at(Vector3 p,float fade,float carrier,bool occupied){
    scan_field_init();
    if(tune.skip&SKIP_FLASH||fade<=0)return;
    if(!lab_view_box(xyz(p.x-37,p.y-37,-28),xyz(p.x+37,p.y+37,48)))return;
    float amplitude=.2f+.8f*fabsf(carrier);
    p.z=.85f;int o=occupied?1:0;
    rlDisableBackfaceCulling();rlDisableDepthMask();
    const LabStatic *baked=tune.static_flash?scan_flash_baked(o):NULL;
    float cloud=fade*amplitude,paths=fade*(.30f+.42f*amplitude);
    if(baked){
        Matrix place=MatrixTranslate(p.x,p.y,p.z);
        if(tune.flash_discs&&flash_discs[o].vao)lab_discs_draw(&flash_discs[o],place,cloud);
        else lab_static_draw(baked,place,WHITE,cloud,LAB_STATIC_TRIANGLES);
        lab_static_draw(baked,place,WHITE,paths,LAB_STATIC_LINES);
    }
    scan_flash_parts(p,o,cloud,paths,fade*.85f,carrier,baked?FLASH_ARROWS:FLASH_FIXED|FLASH_ARROWS);
    if(occupied)circle_xy(xyz(p.x,p.y,TOP_Z+.6f),12.7f,Fade(gold,fade*(.3f+.6f*amplitude)));
    rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
}
static void move_arrow(Vector3 from,Vector3 to,float alpha){
    from.z=to.z=TOP_Z+2;Vector3 dir=Vector3Normalize(Vector3Subtract(to,from));
    Vector3 end=Vector3Subtract(to,Vector3Scale(dir,17));
    Color c=Fade(gold,alpha);
    for(int i=-1;i<=1;i++){
        Vector3 offset=xyz(-dir.y*i*.65f,dir.x*i*.65f,0);
        DrawLine3D(Vector3Add(from,offset),Vector3Add(end,offset),c);
    }
    Vector3 side=xyz(-dir.y*5,dir.x*5,0),back=Vector3Subtract(end,Vector3Scale(dir,9));
    DrawLine3D(end,Vector3Add(back,side),c);DrawLine3D(end,Vector3Subtract(back,side),c);
}
/* ---- the scan at the firmware's pace (scan.board_ms_per_s; original 0: one modelled 15 s sweep) ----
 * The model is acquisition_model.c's (the second display runs the same one): the reads' steps and their
 * lengths, where each chain is at a board time, when a square's first read ends. */
float full_board_board_ms_per_s(void){return acq_board_ms_per_s();}
static FullBoardRead chain_read(const char board[64],int chain,double ms){FullBoardRead r;acq_chain_read(board,chain,ms,&r);return r;}
static double read_ms(bool tag){return acq_read_ms(tag);}
/* The board time at a SCAN time t (the sweeps run from 5 s to 20 s); -1 before. */
static double scan_board_ms(double t,float ms_per_s){return acq_board_ms(t-5,ms_per_s);}
static double first_read_end_ms(const char board[64],int sq){return acq_first_read_end_ms(board,sq);}
/* How lit a read's SPI and I2C lanes are now. SPI: the field-off command at the start of the read, the
 * field-on command when the guard starts (each a few bytes at 2 MHz: drawn 0.4 ms long) and the whole
 * WUPA exchange; I2C: the S0/S1 write. Each fades over 1.5 ms of board time after it ends (a few frames
 * at the scan's pace), so a short burst is never lost between two frames. */
void full_board_read_activity(const FullBoardRead *r,float *spi,float *i2c){
    *spi=*i2c=0;
    if(!r||r->read<0)return;
    float step[FULL_BOARD_STEPS];for(int i=0;i<FULL_BOARD_STEPS;i++)step[i]=acq_step_ms(r->tag,i);
    double select=step[FULL_BOARD_OFF],guard=select+step[FULL_BOARD_SELECT]+step[FULL_BOARD_SETTLE],wupa=guard+step[FULL_BOARD_GUARD],at=r->read_ms;
    const double blip=.4,fade=1.5;
    double since_spi=at<blip?0:at<guard?at-blip:at<guard+blip?0:at<wupa?at-guard-blip:0;
    double since_i2c=at<select?1e9:at<select+step[FULL_BOARD_SELECT]?0:at-select-step[FULL_BOARD_SELECT];
    *spi=(float)fmax(0,1-since_spi/fade);*i2c=(float)fmax(0,1-since_i2c/fade);
}
void full_board_chain_reads(const char board[64],double board_ms,FullBoardRead out[4]){
    for(int c=0;c<4;c++)out[c]=chain_read(board,c,board_ms);
}
int full_board_scan_reads(const LabSnapshot *s,FullBoardRead out[4]){
    float ms_per_s=full_board_board_ms_per_s();
    if(!s||ms_per_s<=0)return 0;
    double ms=scan_board_ms(fmax(0,fmin(LAB_SCAN_SECONDS,s->phase_time)),ms_per_s);
    if(ms<0)return 0;
    for(int c=0;c<4;c++)out[c]=chain_read(s->final_board,c,ms);
    return 4;
}
bool full_board_init(Font body,Font mono){
    body_font=body;mono_font=mono;
    PcbEntry entries[PCB_MAX_BOARDS];int n=pcb_catalog("visual_lab/assets/boards",entries,PCB_MAX_BOARDS);
    for(int i=0;i<n;i++)if(!strcmp(entries[i].id,"rfid")){
        if(!pcb_load(&board,&entries[i]))return false;pcb_upload(&board);break;
    }
    if(board.valid){
        /* A shallow copy shares the primitives; only its meshes are new. */
        PcbBoard copy=board;
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far(&copy);memcpy(far_layers,copy.layers,sizeof(far_layers));far_ready=true;
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_mid(&copy);memcpy(mid_layers,copy.layers,sizeof(mid_layers));mid_ready=true;
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far_trimmed(&copy);memcpy(trim_layers,copy.layers,sizeof(trim_layers));trim_ready=true;
        for(int l=0;l<copy.layer_count;l++){memset(copy.layers[l].mesh,0,sizeof(copy.layers[l].mesh));memset(copy.layers[l].uploaded,0,sizeof(copy.layers[l].uploaded));}
        pcb_upload_far_merged(&copy,.5f);memcpy(merged_layers,copy.layers,sizeof(merged_layers));merged_ready=true;
    }
    if(!board.valid||!chess_models_init()){full_board_close();return false;}
    copper=LoadMaterialDefault();ready=true;
    /* The scan field and both flash sets are made here: done at the first flash
     * they held one frame for 45 ms and a later one for 20 ms (Pi 5). */
    scan_field_init();scan_flash_baked(0);scan_flash_baked(1);scan_flash_discs_init();
    int triangles=0;for(int l=0;l<board.layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(board.layers[l].uploaded[g])triangles+=board.layers[l].mesh[g].triangleCount;
    printf("Full board: 16 shared native PCB mesh instances, %d triangles/module; 110 mm module pitch / 55 mm square pitch.\n",triangles);
    int near=0,far=0,corners=0,mid=0,mid_corners=0,trimmed=0,merged=0;
    for(int l=0;l<board.layer_count;l++)if(board.layers[l].copper)for(int g=0;g<=PCB_VIA;g++){
        if(board.layers[l].uploaded[g])near+=board.layers[l].mesh[g].triangleCount;
        if(far_layers[l].uploaded[g]){far+=far_layers[l].mesh[g].triangleCount;corners+=far_layers[l].mesh[g].vertexCount;}
        if(mid_layers[l].uploaded[g]){mid+=mid_layers[l].mesh[g].triangleCount;mid_corners+=mid_layers[l].mesh[g].vertexCount;}
        if(trim_layers[l].uploaded[g])trimmed+=trim_layers[l].mesh[g].triangleCount;
        if(merged_layers[l].uploaded[g])merged+=merged_layers[l].mesh[g].triangleCount;
    }
    printf("Full board: copper drawn per module %d triangles, %d (%d shared corners) when small (pcb.lod_px), %d (%d) at middle detail (pcb.mid_px), %d trimmed far (pcb.far_trim), %d merged (pcb.overview_px).\n",near,far,corners,mid,mid_corners,trimmed,merged);
    return true;
}
Rectangle full_board_end_viewport(int w,int h){return(Rectangle){24,72,w-48,h-210};}
Camera3D full_board_end_camera(int w,int h,float ox,float oy,float zoom,const LabSnapshot *s){
    int hero=s&&s->move_to>=0&&s->move_to<64?s->move_to:0;
    return camera_for(LAB_SCAN_SECONDS,hero,w,h,ox,oy,zoom);
}
void full_board_world(const LabSnapshot *s,double scan_time,int layer_rank,float opacity,bool show_chess_surface){
    if(!ready||!s||opacity<=0)return;
    opacity=clamp01(opacity);double t=fmax(0,fmin(LAB_SCAN_SECONDS,scan_time));
    int hero=s->move_to>=0&&s->move_to<64?s->move_to:0;
    char piece=s->final_board[hero];if(!valid_piece(piece))piece='P';
    float reveal=ease((float)(t-2)/3),rotation=board_rotation(hero);
    int selected_module=square_module(hero);
    tune.static_vias=lab_quality("scan.static_vias",0)>=.5f;tune.static_flash=lab_quality("scan.static_flash",0)>=.5f;
    tune.lod_px=lab_quality("pcb.lod_px",0);tune.mid_px=lab_quality("pcb.mid_px",0);tune.far_trim=lab_quality("pcb.far_trim",0)>=.5f;tune.no_depth=lab_quality("pcb.copper_no_depth",0)>=.5f;tune.flash_discs=lab_quality("scan.flash_discs",0)>=.5f;tune.overview_px=lab_quality("pcb.overview_px",0);tune.skip=(int)lab_quality("debug.skip_parts",0);
    tune.via_lines_px=lab_quality("scan.via_lines_px",0);tune.mounted=lab_quality("scan.mounted_turn",0)>=.5f;
    tune.flat=lab_quality("pcb.flat_shader",0)>=.5f;lab_static_flat(tune.flat);
    chess_models_strokes(lab_quality("stroke.instanced",0)>=.5f,lab_quality("stroke.simple_px",0),lab_quality("stroke.ribbon",0)>=.5f);chess_models_debug_skip(tune.skip);
    AcqSnapshot acquisition;acq_snapshot(s->final_board,t-5,&acquisition);
    float ms_per_s=full_board_board_ms_per_s();double board_ms=ms_per_s>0?scan_board_ms(t,ms_per_s):-1;   /* scan.board_ms_per_s */
    Matrix inverse=MatrixInvert(rlGetMatrixModelview());
    Vector3 camera_position={inverse.m12,inverse.m13,inverse.m14};
    for(int i=0;i<16;i++)board_mesh(i,module_turn(rotation,i==selected_module,reveal),opacity*(i==selected_module?1:reveal),layer_rank);
    if(show_chess_surface&&!(tune.skip&SKIP_SURFACE)&&lab_view_box(xyz(-221,-221,TOP_Z-.5f),xyz(221,221,TOP_Z+.5f)))draw_chess_surface(ease((float)(t-20)/2)*opacity);
    lab_probe_mark(1);
    Vector3 hp=full_board_square_center(hero);
    if(t<2){
        circle_xy(hp,12.7f,Fade(gold,.8f*opacity));
        if(((int)(t*5)&1)==0)mystery_piece(hp,.46f*opacity);
        else chess_models_draw(piece,hp,28,.78f*opacity,true);
    }else{
        /* Piece order by camera distance makes alpha reveal deterministic. */
        int order[64];for(int i=0;i<64;i++)order[i]=i;
        for(int i=1;i<64;i++){int a=order[i],j=i;float d=Vector3DistanceSqr(camera_position,full_board_square_center(a));while(j>0&&Vector3DistanceSqr(camera_position,full_board_square_center(order[j-1]))<d){order[j]=order[j-1];j--;}order[j]=a;}
        for(int i=0;i<64;i++){
            int sq=order[i];char p=ms_per_s>0?s->final_board[sq]:acquisition.pieces[sq];if(sq==hero)p=s->final_board[sq];
            if(!valid_piece(p)||(tune.skip&SKIP_PIECES))continue;
            bool identified=sq==hero&&s->move_from>=0;   /* a live board (the talk) has no move: move_from -1 */
            double read_end=ms_per_s>0?first_read_end_ms(s->final_board,sq):0;   /* paced: the piece appears as its first read ends */
            if(!identified&&(ms_per_s>0?board_ms<read_end:!(acquisition.revealed&(UINT64_C(1)<<sq))))continue;
            float enter=identified?1:ms_per_s>0?ease((float)((t-5-read_end/ms_per_s)/.16)):ease((float)((t-5)-acq_batch_for_square(sq)*(15.0/16)-.30f)/.16f);
            Vector3 at=full_board_square_center(sq);at.z+=.35f+(1-enter)*4;
            /* A full diameter either side: no model reaches past its own base that far. */
            if(!lab_view_box(xyz(at.x-30,at.y-30,at.z-2),xyz(at.x+30,at.y+30,at.z+chess_models_height(p,28)+2)))continue;
            chess_models_draw(p,at,28,enter*opacity,false);
        }
    }
    lab_probe_mark(2);
    if(t>=5&&t<20&&ms_per_s>0){
        /* paced: each chain's own read. The board its chip select picks is outlined; the field on (guard and
         * WUPA): the flash; from the S0/S1 write until the field comes on (select, settle): the square the
         * select lines now point at, outlined; while the field is first off, before the write, nothing. */
        rlDisableDepthMask();rlDisableBackfaceCulling();
        for(int chain=0;chain<4;chain++){
            FullBoardRead r=chain_read(s->final_board,chain,board_ms);if(r.read<0)continue;
            /* the board its chip select picks (CS = read / 4 along the chain's two files), outlined */
            Vector3 m=full_board_module_center((r.read/4)*4+chain);square_outline(xyz(m.x,m.y,TOP_Z+.4f),104,Fade(mint,.5f));
            Vector3 p=full_board_square_center(r.square);
            if(r.step>=FULL_BOARD_GUARD){
                double on=acq_step_ms(r.tag,FULL_BOARD_GUARD)+acq_step_ms(r.tag,FULL_BOARD_WUPA);
                double into=r.read_ms-(read_ms(r.tag)-on),left=read_ms(r.tag)-r.read_ms;
                float fade=(float)(fmin(1,into/.6)*fmin(1,left/.6));   /* a short ramp each way: 0.6 ms of board time */
                scan_flash_at(p,fade,1,r.tag);
                rlDisableDepthMask();rlDisableBackfaceCulling();
            }else if(r.step!=FULL_BOARD_OFF)square_outline(xyz(p.x,p.y,TOP_Z+.5f),SQUARE_MM-6,Fade(cyan,.9f));
        }
        for(int sq=0;sq<64;sq++)if(board_ms>=first_read_end_ms(s->final_board,sq)){
            Vector3 p=full_board_square_center(sq);circle_xy(xyz(p.x-22,p.y-22,TOP_Z+.3f),1.1f,Fade(mint,.7f));
        }
        rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
    }else if(t>=5&&t<20){
        for(int chain=0;chain<4;chain++){
            int active=acq_square_for_batch(acquisition.batch,chain);
            scan_flash(full_board_square_center(active),(float)acquisition.batch_fraction,valid_piece(s->final_board[active]));
        }
        for(int sq=0;sq<64;sq++)if(acquisition.revealed&(UINT64_C(1)<<sq)){
            Vector3 p=full_board_square_center(sq);circle_xy(xyz(p.x-22,p.y-22,TOP_Z+.3f),1.1f,Fade(mint,.7f));
        }
    }
    if(t>=20&&s->move_from>=0&&s->move_from<64){
        float a=ease((float)(t-20)/.6f)*opacity;Vector3 from=full_board_square_center(s->move_from),to=full_board_square_center(hero);
        rlDisableDepthMask();rlDisableBackfaceCulling();
        square_xy(from,SQUARE_MM-1,Fade(gold,.08f*a));square_outline(from,SQUARE_MM-1,Fade(gold,.8f*a));
        square_xy(to,SQUARE_MM-1,Fade(gold,.13f*a));square_outline(to,SQUARE_MM-1,Fade(gold,a));move_arrow(from,to,a);
        rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
    }
    rlDrawRenderBatchActive();
    lab_probe_mark(3);
}
static Rectangle scan_viewport(double time,int w,int h){
    float reveal=ease((float)(time-2)/3);
    return(Rectangle){24*reveal,98+(72-98)*reveal,1080+((w-48)-1080)*reveal,860+((h-210)-860)*reveal};
}
int full_board_pick(const LabSnapshot*s,int w,int h,float ox,float oy,float zoom,Vector2 pointer){
    if(!s||s->phase_time<2)return -1;
    int hero=s->move_to>=0&&s->move_to<64?s->move_to:0;
    Rectangle area=scan_viewport(s->phase_time,w,h);
    if(!CheckCollisionPointRec(pointer,area))return -1;
    Camera3D camera=lab_camera_apply(camera_for(s->phase_time,hero,w,h,ox,oy,zoom));
    Ray ray=GetScreenToWorldRayEx((Vector2){pointer.x-area.x,pointer.y-area.y},camera,(int)area.width,(int)area.height);
    if(fabsf(ray.direction.z)<1e-7f)return -1;
    float distance=(3.6f-ray.position.z)/ray.direction.z;
    if(distance<0)return -1;
    Vector3 hit=Vector3Add(ray.position,Vector3Scale(ray.direction,distance));
    for(int i=0;i<16;i++){
        Vector3 c=full_board_module_center(i);
        if(fabsf(hit.x-c.x)<=50&&fabsf(hit.y-c.y)<=50)return i;
    }
    return -1;
}
void full_board_draw(const LabSnapshot *s,int w,int h,float ox,float oy,float zoom){
    if(!ready||!s)return;
    lab_probe_begin(); /* measurement only (debug.scene_probe) */
    double t=fmax(0,fmin(LAB_SCAN_SECONDS,s->phase_time));
    int hero=s->move_to>=0&&s->move_to<64?s->move_to:0;
    float reveal=ease((float)(t-2)/3);
    AcqSnapshot acquisition;acq_snapshot(s->final_board,t-5,&acquisition);int count=acquisition.completed;
    ClearBackground(BLACK);
    Camera3D camera=lab_camera_apply(camera_for(t,hero,w,h,ox,oy,zoom));
    /* Expand the old field viewport into the full-board viewport along with
     * the camera pullback. The final viewport leaves labels and scan facts
     * clear of geometry rather than allowing them to cover the near rank. */
    Rectangle area=scan_viewport(t,w,h);
    rlDrawRenderBatchActive();rlViewport((int)area.x,(int)(h-area.y-area.height),(int)area.width,(int)area.height);
    BeginMode3D(camera);rlSetMatrixProjection(MatrixPerspective(camera.fovy*DEG2RAD,area.width/area.height,.1,2000));
    lab_view_begin(area.height);
    system_scene_prepare(s); /* the next phase's cables, a little each frame */
    lab_probe_mark(0);
    /* debug.skip_world: measurement only (see system_scene_draw). */
    if(lab_quality("debug.skip_world",0)<.5f)full_board_world(s,t,s->manual_layer<0?0:s->manual_layer,1,true);
    EndMode3D();rlViewport(0,0,w,h);
    const char *stage=t<2?"IDENTIFY":t<5?"BOARD REVEAL":t<20?"SCAN BOARD":s->move_from>=0?"MOVE FOUND":"BOARD READ";
    DrawRectangle(24,12,234,39,(Color){56,32,13,255});DrawRectangleLinesEx((Rectangle){24,12,234,39},1,(Color){210,135,64,255});
    label(mono_font,stage,36,20,23,(Color){255,179,93,255});
    if(t>=5){
        for(int file=0;file<8;file++){
            Vector2 p=GetWorldToScreenEx(xyz((file-3.5f)*55,-233,TOP_Z),camera,(int)area.width,(int)area.height);p.x+=area.x;p.y+=area.y;
            char c[2]={(char)('a'+file),0};label(mono_font,c,p.x-7,p.y,23,Fade(muted,reveal));
        }
        for(int rank=0;rank<8;rank++){
            Vector2 p=GetWorldToScreenEx(xyz(-233,(rank-3.5f)*55,TOP_Z),camera,(int)area.width,(int)area.height);p.x+=area.x;p.y+=area.y;
            char c[2]={(char)('1'+rank),0};label(mono_font,c,p.x-16,p.y-10,23,Fade(muted,reveal));
        }
    }
    DrawRectangle(24,h-106,w-48,82,(Color){7,24,17,240});DrawRectangleLinesEx((Rectangle){24,h-106,w-48,82},1,(Color){33,73,49,255});
    int occupied=acquisition.occupied;
    float ms_per_s=full_board_board_ms_per_s();double board_ms=ms_per_s>0?scan_board_ms(t,ms_per_s):-1;   /* scan.board_ms_per_s */
    if(ms_per_s>0){
        count=occupied=0;
        for(int sq=0;sq<64;sq++)if(board_ms>=0&&board_ms>=first_read_end_ms(s->final_board,sq)){count++;occupied+=valid_piece(s->final_board[sq]);}
    }
    label(mono_font,TextFormat("%02d / 64 SQUARES",count),45,h-91,26,mint);
    label(body_font,TextFormat("%d pieces identified",occupied),45,h-54,23,muted);
    if(ms_per_s<=0){   /* paced, the bar keeps the squares and the board's time only (the user, 2026-12-07) */
        label(mono_font,"4 CHAINS / 4 READERS ACTIVE",405,h-91,24,ink);
        label(body_font,"16 scan batches / NFC-A UID selection",405,h-54,23,muted);
    }
    if(t>=20&&s->move_from>=0&&s->move_from<64){
        char from[3]={(char)('a'+s->move_from%8),(char)('1'+s->move_from/8),0};
        char to[3]={(char)('a'+hero%8),(char)('1'+hero/8),0};
        label(mono_font,TextFormat("%s > %s  %s",from,to,s->detected_san[0]?s->detected_san:s->pv_san[0]),1060,h-91,25,gold);
    }else{
        if(ms_per_s>0&&t>=5){
            label(mono_font,TextFormat("%5.1f ms ON THE BOARD",board_ms),1060,h-91,25,cyan);
            label(body_font,"each read: 2 + 2 + 5 ms, then WUPA",1060,h-54,22,muted);
        }else{
            label(mono_font,t<5?"LOCAL > FULL BOARD":TextFormat("%04.1f / 15.0 s",fmax(0,t-5)),1060,h-91,25,cyan);
            if(t>=5)label(body_font,"Modeled scan / slowed carrier",1060,h-54,22,muted);
        }
    }
    lab_probe_mark(7);lab_probe_end(LAB_PHASE_SCAN,s->phase_time);
}
bool full_board_pcb(int detail,PcbBoard *out){
    if(!board.valid||!out)return false;
    *out=board;
    if(detail==1&&mid_ready)memcpy(out->layers,mid_layers,sizeof(mid_layers));
    return true;
}
void full_board_close(void){
    if(far_ready)for(int l=0;l<board.layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(far_layers[l].uploaded[g])UnloadMesh(far_layers[l].mesh[g]);
    if(mid_ready)for(int l=0;l<board.layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(mid_layers[l].uploaded[g])UnloadMesh(mid_layers[l].mesh[g]);
    if(trim_ready)for(int l=0;l<board.layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(trim_layers[l].uploaded[g])UnloadMesh(trim_layers[l].mesh[g]);
    if(merged_ready)for(int l=0;l<board.layer_count;l++)for(int g=0;g<PCB_GROUPS;g++)if(merged_layers[l].uploaded[g])UnloadMesh(merged_layers[l].mesh[g]);
    far_ready=mid_ready=trim_ready=merged_ready=false;
    if(board.valid)pcb_unload(&board);
    for(int i=0;i<4;i++){lab_static_unload(&module_baked[i]);module_baked_tried[i]=false;lab_static_unload(&module_lines[i]);module_lines_tried[i]=false;}
    for(int i=0;i<2;i++){lab_static_unload(&flash_baked[i]);flash_baked_tried[i]=false;lab_discs_unload(&flash_discs[i]);}
    if(copper.maps){UnloadMaterial(copper);memset(&copper,0,sizeof(copper));}
    chess_models_close();ready=false;
}

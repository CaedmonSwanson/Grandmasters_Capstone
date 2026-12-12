// Calculated retarded magnetic flux density. Render units mm; physics uses SI.
/* The RFID scene: one real RFID board (its copper from the team's PCB file), its reader's field as a
 * cloud, field lines and arrows, the tag above the active antenna and the panels that read out the
 * exchange. The field is the model of rfid_physics.c, computed live or played from the precomputed
 * file (rfid_baked_player.inc, knob rfid.field_source).
 *
 * The talk (CONTRACT.md 5.16) hides the [C] CLOUD and [F] LINES buttons (rfid_set_toggles), asks which
 * field is shown (rfid_field_state), and places its call-outs with the camera of the last draw
 * (rfid_project) on the board's parts (rfid_part). The old show never calls them. */
#include "rfid.h"
#include "camera_control.h"
#include "rfid_model.h"
#include "rfid_physics.h"
#include "rfid_diagnostics.h"
#include "rfid_field_math.h"
#include "rfid_camera_motion.h"
#include "rfid_bake.h"
#include "rfid_slice.h"
#include "../quality.h"
#include "../pcb/pcb.h"
#include "raymath.h"
#include "rlgl.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif
#define NX 40
#define NY 40
#define NZ 36
#define NS (NX*NY*NZ)
#define RF_TAU 6.2831853071795864769
static PcbBoard board;
static PcbView view;
static RfidModel model;
static Font body,mono;
static bool loaded,show_cloud=true,show_lines=true;
static bool toggles_shown=true;         /* the [C] CLOUD and [F] LINES buttons (rfid_set_toggles) */
static Camera3D drawn_camera;           /* the camera and 3D viewport of the last draw (rfid_project) */
static Rectangle drawn_area;static bool drawn;
static float load_view_blend;
static Vector2 pointer={-100,-100};
static Vector3 coil={-27.5f,-27.5f,.7756f};
static float tag_z;
static RfpKernel *kernels;
static RfpField *field;
static Shader cloud_shader;
static unsigned cloud_vao;
static unsigned volume_texture;
static float *gradient_data,*delta_gradient_data;
static double peak_gradient,peak_delta_gradient;
static float delta_reference_b;
static float *volume_data;
static double playback_factor=1;
static double last_time=-1,peak_b,peak_delta,peak_instant,peak_instant_delta;
static bool rms_mode,subcarrier_average;
static float rms_blend,average_blend,last_rms_blend=-1,last_average_blend=-1;
static double *rms_total,*rms_delta;
static float log_span=4,reference_b=2e-4f;
static const float lo[3]={-.039f,-.039f,-.031f},hi[3]={.039f,.039f,.043f};
static const Color ink={206,233,219,255},muted={107,149,129,255},mint={103,238,167,255},cyan={91,204,236,255},gold={250,199,108,255};
static const Color panel={6,20,16,245},rule={28,63,47,255};
static bool difference_visible(void){return load_view_blend>=.999f;}
static float sat(float x){return fmaxf(0,fminf(1,x));}
static Vector3 v3(float x,float y,float z){return(Vector3){x,y,z};}
static Vector3 world(RfpVec3 p){return v3(coil.x+(float)p.x*1000,coil.y+(float)p.y*1000,coil.z+(float)p.z*1000);}
static double norm(RfpVec3 p){return sqrt(p.x*p.x+p.y*p.y+p.z*p.z);}
static RfpVec3 add(RfpVec3 a,RfpVec3 b){return(RfpVec3){a.x+b.x,a.y+b.y,a.z+b.z};}
static RfpVec3 scale(RfpVec3 a,double s){return(RfpVec3){a.x*s,a.y*s,a.z*s};}
static void txt(Font f,const char*s,float x,float y,float size,Color c){DrawTextEx(f,s,(Vector2){x,y},size,.4f,c);}
static int index3(int x,int y,int z){return (z*NY+y)*NX+x;}
static RfpVec3 grid_point(int x,int y,int z){return(RfpVec3){lo[0]+(hi[0]-lo[0])*x/(NX-1),lo[1]+(hi[1]-lo[1])*y/(NY-1),lo[2]+(hi[2]-lo[2])*z/(NZ-1)};}
#include "rfid_field_views.inc"
/* The live field path: 77.6 MB of kernels and about a second of start-up work.
 * Built at start only when the live path is selected, otherwise on first need. */
static bool live_init(void){
    kernels=calloc(NS,sizeof(*kernels));field=calloc(NS,sizeof(*field));
    if(!kernels||!field)return false;
    int failures=0;
    for(int z=0;z<NZ;z++)for(int y=0;y<NY;y++)for(int x=0;x<NX;x++){
        int id=index3(x,y,z);RfpVec3 p=grid_point(x,y,z);if(!rfp_kernel_init(&kernels[id],p))failures++;
    }
    if(failures){fprintf(stderr,"RF volume: %d invalid kernels.\n",failures);return false;}
    cloud_shader=LoadShaderFromMemory(cloud_vs,cloud_fs);
    if(!cloud_shader.id||cloud_shader.id==rlGetShaderIdDefault())return false;
    volume_data=calloc(NS*4,sizeof(float));gradient_data=calloc(NS,sizeof(float));delta_gradient_data=calloc(NS,sizeof(float));rms_total=calloc(NS,sizeof(double));rms_delta=calloc(NS,sizeof(double));if(!volume_data||!gradient_data||!delta_gradient_data||!rms_total||!rms_delta)return false;
    glGenTextures(1,&volume_texture);glBindTexture(GL_TEXTURE_3D,volume_texture);
    glTexImage3D(GL_TEXTURE_3D,0,GL_RGBA32F,NX,NY,NZ,0,GL_RGBA,GL_FLOAT,volume_data);
    glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);glBindTexture(GL_TEXTURE_3D,0);
    printf("RF volume: %d samples, %.1f MB retarded kernels.\n",NS,NS*sizeof(*kernels)/1048576.0);return cloud_vao&&volume_texture;
}
#include "rfid_baked_player.inc"
static void update_fields(double time){
    if(time==last_time&&rms_blend==last_rms_blend&&average_blend==last_average_blend)return;
    RfpPreparedFrame instant,frame,quadrature,on,quad_on;double phase=-RF_TAU*RFID_CARRIER_HZ*time;
    double duty=.5*rfp_state(time).load_gate;
    rfp_prepare_frame(&instant,time);
    if(rms_blend>0){rfp_prepare_phase(&frame,time,phase);rfp_prepare_phase(&quadrature,time,phase+RF_TAU*.25);}
    RfpPreparedFrame off,quad_off;
    if(average_blend>0){
        rfp_prepare_load_phase(&off,time,phase,0);rfp_prepare_load_phase(&quad_off,time,phase+RF_TAU*.25,0);
        rfp_prepare_load_phase(&on,time,phase,1);rfp_prepare_load_phase(&quad_on,time,phase+RF_TAU*.25,1);
    }
    peak_b=peak_delta=peak_instant=peak_instant_delta=0;
    for(int i=0;i<NS;i++){
        // Vector direction is ALWAYS the sampled instantaneous field, even when
        // carrier reversal aliases at display rate. Only scalar intensity averages.
        field[i]=rfp_kernel_apply(&kernels[i],&instant);
        double a=norm(field[i].total_t),d=norm(field[i].delta_t);peak_instant=fmax(peak_instant,a);peak_instant_delta=fmax(peak_instant_delta,d);a*=a;d*=d;
        if(rms_blend>0){
            RfpField f=rfp_kernel_apply(&kernels[i],&frame),q=rfp_kernel_apply(&kernels[i],&quadrature);
            double fa=norm(f.total_t),qa=norm(q.total_t),fd=norm(f.delta_t),qd=norm(q.delta_t);
            double ra=(fa*fa+qa*qa)*.5,rd=(fd*fd+qd*qd)*.5;
            if(average_blend>0){
                RfpField o=rfp_kernel_apply(&kernels[i],&off),qo=rfp_kernel_apply(&kernels[i],&quad_off);
                RfpField n=rfp_kernel_apply(&kernels[i],&on),qn=rfp_kernel_apply(&kernels[i],&quad_on);
                double oa=norm(o.total_t),ob=norm(qo.total_t),od=norm(o.delta_t),oe=norm(qo.delta_t);
                double na=norm(n.total_t),nb=norm(qn.total_t),nd=norm(n.delta_t),ne=norm(qn.delta_t);
                double aa=((1-duty)*(oa*oa+ob*ob)+duty*(na*na+nb*nb))*.5;
                double ad=((1-duty)*(od*od+oe*oe)+duty*(nd*nd+ne*ne))*.5;
                ra+=(aa-ra)*average_blend;rd+=(ad-rd)*average_blend;
            }
            a+=(ra-a)*rms_blend;d+=(rd-d)*rms_blend;
        }
        rms_total[i]=sqrt(fmax(0,a));rms_delta[i]=sqrt(fmax(0,d));
        peak_b=fmax(peak_b,rms_total[i]);peak_delta=fmax(peak_delta,rms_delta[i]);
    }
    last_time=time;last_rms_blend=rms_blend;last_average_blend=average_blend;
}
static void prepare_volume(double time){
    // Two separate scalar fields and scales. The GPU crossfades their rendered
    // images; it never interpolates them into a fictitious magnetic quantity.
    log_span=3.f;reference_b=1e-4f;
    if(time<1e-6)reference_b=(float)fmin(1e-4,fmax(1e-12,1e-10*pow(time/.2e-9,2)));
    delta_reference_b=(float)fmax(1e-12,1.2*peak_delta);
    peak_gradient=rfv_gradient_grid(rms_total,gradient_data,NX,NY,NZ,lo,hi);
    peak_delta_gradient=rfv_gradient_grid(rms_delta,delta_gradient_data,NX,NY,NZ,lo,hi);
    for(int i=0;i<NS;i++){
        volume_data[4*i]=(float)rms_total[i];volume_data[4*i+1]=(float)rms_delta[i];
        volume_data[4*i+2]=gradient_data[i];volume_data[4*i+3]=delta_gradient_data[i];
    }
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_3D,volume_texture);glTexSubImage3D(GL_TEXTURE_3D,0,0,0,0,NX,NY,NZ,GL_RGBA,GL_FLOAT,volume_data);
    glBindTexture(GL_TEXTURE_3D,0);
}
static void draw_cloud(Camera3D camera,int width,int height,double time){
    (void)time;if(!show_cloud)return;
    rlDrawRenderBatchActive();rlDisableDepthMask();rlDisableDepthTest();
    rlEnableShader(cloud_shader.id);
    Vector3 eye=Vector3Scale(Vector3Subtract(camera.position,coil),.001f),forward=Vector3Normalize(Vector3Subtract(camera.target,camera.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,camera.up)),up=Vector3CrossProduct(right,forward);
    float aspect=(float)width/height,tan_fov=tanf(camera.fovy*DEG2RAD*.5f);int unit=0;
    rlSetUniform(GetShaderLocation(cloud_shader,"eye"),&eye,SHADER_UNIFORM_VEC3,1);rlSetUniform(GetShaderLocation(cloud_shader,"forward"),&forward,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"right"),&right,SHADER_UNIFORM_VEC3,1);rlSetUniform(GetShaderLocation(cloud_shader,"up"),&up,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"low"),lo,SHADER_UNIFORM_VEC3,1);rlSetUniform(GetShaderLocation(cloud_shader,"high"),hi,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"aspect"),&aspect,SHADER_UNIFORM_FLOAT,1);rlSetUniform(GetShaderLocation(cloud_shader,"tanFov"),&tan_fov,SHADER_UNIFORM_FLOAT,1);

    rlSetUniform(GetShaderLocation(cloud_shader,"logSpan"),&log_span,SHADER_UNIFORM_FLOAT,1);
    float gradient_top=reference_b*.3f,delta_top=delta_reference_b*.3f;
    rlSetUniform(GetShaderLocation(cloud_shader,"gradientTop"),&gradient_top,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"deltaTop"),&delta_top,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"loadBlend"),&load_view_blend,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(GetShaderLocation(cloud_shader,"fieldVolume"),&unit,SHADER_UNIFORM_INT,1);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_3D,volume_texture);
    rlEnableVertexArray(cloud_vao);glDrawArrays(GL_TRIANGLES,0,3);rlDisableVertexArray();glBindTexture(GL_TEXTURE_3D,0);rlDisableShader();rlEnableDepthTest();rlEnableDepthMask();
}
static RfpVec3 interpolate(RfpVec3 p,bool difference){
    double f[3]={(p.x-lo[0])/(hi[0]-lo[0])*(NX-1),(p.y-lo[1])/(hi[1]-lo[1])*(NY-1),(p.z-lo[2])/(hi[2]-lo[2])*(NZ-1)};
    int q[3]={(int)floor(f[0]),(int)floor(f[1]),(int)floor(f[2])};
    if(q[0]<0||q[0]>=NX-1||q[1]<0||q[1]>=NY-1||q[2]<0||q[2]>=NZ-1)return(RfpVec3){0};
    for(int k=0;k<3;k++)f[k]-=q[k];RfpVec3 result={0};
    for(int z=0;z<2;z++)for(int y=0;y<2;y++)for(int x=0;x<2;x++){
        double weight=(x?f[0]:1-f[0])*(y?f[1]:1-f[1])*(z?f[2]:1-f[2]);
        RfpField a=field[index3(q[0]+x,q[1]+y,q[2]+z)];result=add(result,scale(difference?a.delta_t:a.total_t,weight));
    }
    return result;
}
static void arrow3(Vector3 p,Vector3 d,float size,Color color){
    d=Vector3Normalize(d);Vector3 right=Vector3CrossProduct(d,v3(0,0,1));
    if(Vector3Length(right)<.05f)right=Vector3CrossProduct(d,v3(0,1,0));right=Vector3Scale(Vector3Normalize(right),size*.3f);
    Vector3 back=Vector3Subtract(p,Vector3Scale(d,size));DrawLine3D(p,Vector3Add(back,right),color);DrawLine3D(p,Vector3Subtract(back,right),color);
}
static void draw_field_lines(void){
    if(!show_lines)return;
    // RK2 integral curves of the current vector grid. Finite plot boundaries
    // truncate lines; they do not indicate magnetic monopoles or moving matter.
    for(int seed=0;seed<32;seed++){
        double a=RF_TAU*(seed%16)/16,rr=(.012+(seed/16)*.004)/fmax(fabs(cos(a)),fabs(sin(a)));RfpVec3 start={rr*cos(a),rr*sin(a),.002};
        for(int direction=-1;direction<=1;direction+=2){RfpVec3 p=start;
            for(int step=0;step<210;step++){
                RfpVec3 b=interpolate(p,false);double mag=norm(b);if(mag<1e-18)break;
                RfpVec3 mid=add(p,scale(b,direction*.000375/mag));b=interpolate(mid,false);mag=norm(b);if(mag<1e-18)break;
                RfpVec3 q=add(p,scale(b,direction*.00075/mag));
                if(q.x<lo[0]||q.x>hi[0]||q.y<lo[1]||q.y>hi[1]||q.z<lo[2]||q.z>hi[2])break;
                float opacity=.07f+.10f*sat((float)(log10(fmax(mag,1e-18)/2e-8)/4));
                Vector3 wp=world(p),wq=world(q);DrawLine3D(wp,wq,Fade(ink,opacity));
                if(step%44==22)arrow3(wq,Vector3Scale(Vector3Subtract(wq,wp),(float)direction),1.7f,Fade(mint,.5f));
                p=q;if(step>20&&norm(add(p,scale(start,-1)))<.001)break;
            }
        }
    }
}
static void draw_volume_arrows(void){
    // 6 x 6 x 6 = 216 samples in actual 3D space, not one planar slice.
    // The automatic difference view changes only the cloud; vectors stay total B.
    double vector_top=last_time<1e-6?fmin(1e-4,fmax(1e-12,1e-10*pow(last_time/.2e-9,2))):1e-4;
    for(int z=0;z<6;z++)for(int y=0;y<6;y++)for(int x=0;x<6;x++){
        RfpVec3 p={-.030+x*.012,-.030+y*.012,-.023+z*.012};
        RfpVec3 b=interpolate(p,false);double strength=norm(b);if(strength<1e-24)continue;
        float visible=sat(1+(float)log10(fmax(strength/vector_top,1e-25))/log_span);
        Vector3 d=v3((float)(b.x/strength),(float)(b.y/strength),(float)(b.z/strength));
        Vector3 base=world(p),end=Vector3Add(base,Vector3Scale(d,2.1f+2.6f*visible));
        Color color=Fade(b.z>=0?mint:cyan,.20f+.48f*visible);
        DrawLine3D(base,end,color);arrow3(end,d,1.1f+.3f*visible,color);
    }
}
static void circle(float x,float y,float z,float r,Color color){
    Vector3 previous=v3(x+r,y,z);for(int k=1;k<=96;k++){float a=(float)RF_TAU*k/96;Vector3 q=v3(x+r*cosf(a),y+r*sinf(a),z);DrawLine3D(previous,q,color);previous=q;}
}
static void tag_geometry(RfpState state){
    const RfpParameters *p=rfp_parameters();
    circle(coil.x,coil.y,tag_z,12.7f,Fade(gold,.65f));circle(coil.x,coil.y,tag_z+.2f,12.7f,Fade(gold,.2f));
    for(int i=0;i<p->tag_turns;i++)circle(coil.x,coil.y,tag_z,(float)(p->tag_outer_radius_m-i*p->tag_turn_pitch_m)*1000,Fade(gold,.78f));
    Vector3 chip=v3(coil.x,coil.y-8,tag_z+.4f);DrawCube(chip,2.9f,2.1f,.7f,(Color){13,31,25,255});DrawCubeWires(chip,2.9f,2.1f,.7f,state.load_switch>.5?cyan:gold);
    Vector3 a=v3(chip.x-1.2f,chip.y+2.2f,chip.z),b=v3(chip.x+1.2f,chip.y+2.2f,chip.z);DrawLine3D(a,Vector3Add(b,v3(0,state.load_switch>.5?0:1.6f,0)),cyan);
    const float zz[]={.8f,2,4,7,18,23,28,33,37,39},rr[]={14,14,11,7,5,7,5,7,5,0};
    for(int j=0;j<10;j++)circle(coil.x,coil.y,tag_z+zz[j],rr[j],Fade(mint,.09f));
    for(int k=0;k<12;k++){float a=k*(float)RF_TAU/12;for(int j=0;j<9;j++)DrawLine3D(v3(coil.x+rr[j]*cosf(a),coil.y+rr[j]*sinf(a),tag_z+zz[j]),v3(coil.x+rr[j+1]*cosf(a),coil.y+rr[j+1]*sinf(a),tag_z+zz[j+1]),Fade(mint,.08f));}
}
static void button(Rectangle r,const char *label,bool active){
    bool over=CheckCollisionPointRec(pointer,r);DrawRectangleRec(r,active?(Color){19,57,40,255}:over?(Color){17,37,29,255}:panel);
    DrawRectangleLinesEx(r,1,active?(Color){67,151,107,255}:rule);txt(mono,label,r.x+11,r.y+8,20,active?mint:muted);
}
void rfid_interact(Vector2 mouse,bool clicked){
    pointer=mouse;
    if(IsKeyPressed(KEY_C)||(clicked&&CheckCollisionPointRec(mouse,(Rectangle){232,12,160,34})))show_cloud=!show_cloud;
    if(IsKeyPressed(KEY_F)||(clicked&&CheckCollisionPointRec(mouse,(Rectangle){404,12,160,34})))show_lines=!show_lines;
}
void rfid_set_playback(double factor){playback_factor=fmax(0,factor);}
static int manual_copper=-1;
void rfid_set_layer(int layer){manual_copper=layer;}
double rfid_delta_reference(void){return delta_reference_b;}
const char *rfid_title(void){return "Magnetic field / antenna and tag";}
const char *rfid_phase(float t){return rfp_stage_name(rfp_timeline(t).stage);}
Camera3D rfid_camera(float t,int w,int h,float ox,float oy,float zoom){
    RfvMotion motion=rfv_camera_motion(t,RFP_ANIMATION_SECONDS);
    float az=(float)motion.azimuth+ox,elev=Clamp((float)motion.elevation+oy,-1.49f,1.49f),distance=(float)motion.distance*Clamp(zoom,.25f,4.f);
    float focus_height=10+7*sat(((float)motion.distance-35/.75)/(112-35/.75));
    float inspection=(float)rfv_layer_inspection(t);
    Vector3 target=v3(coil.x*(1-inspection),coil.y*(1-inspection),coil.z+focus_height*(1-inspection));Camera3D camera={0};camera.target=target;camera.up=v3(0,0,1);camera.fovy=2*atanf(tanf(21*DEG2RAD)*(float)h/w*(1080.f/585))*RAD2DEG+inspection*12;camera.projection=CAMERA_PERSPECTIVE;
    camera.position=Vector3Add(target,v3(sinf(az)*cosf(elev)*distance,-cosf(az)*cosf(elev)*distance,sinf(elev)*distance));return camera;
}
bool rfid_init(Font font,Font mono_font){
    body=font;mono=mono_font;rfid_model_init(&model);if(!rfp_init(&model))return false;
    PcbEntry entries[PCB_MAX_BOARDS];int count=pcb_catalog("visual_lab/assets/boards",entries,PCB_MAX_BOARDS);
    for(int i=0;i<count;i++)if(!strcmp(entries[i].id,"rfid")){
        if(!pcb_load(&board,&entries[i]))return false;pcb_upload(&board);pcb_view_reset(&view,&board);
        view.visible=(1u<<board.copper_count)-1;view.separation=0;view.labels=false;view.grid=false;view.substrate=false;view.pours=true;view.selected_net=-1;view.tilt=45;
        int top=pcb_layer_index(&board,1);coil.z=top>=0?board.layers[top].z:board.thickness*.5f;tag_z=coil.z+(float)rfp_parameters()->tag_height_m*1000;
        rfid_diagnostics_init(body,mono);cloud_vao=rlLoadVertexArray();rfid_slice_set_source(baked_section);
        /* With the precomputed field in use the live tables are not built at all. */
        if(lab_quality("rfid.field_source",0)>=.5f)bake_open();
        loaded=bake?cloud_vao!=0:(live_ready=live_init());return loaded;
    }
    return false;
}
void rfid_close(void){
    rfid_slice_set_source(NULL);bake_release();
    if(board.valid)pcb_unload(&board);if(cloud_vao)rlUnloadVertexArray(cloud_vao);
    if(cloud_shader.id&&cloud_shader.id!=rlGetShaderIdDefault())UnloadShader(cloud_shader);
    if(volume_texture)glDeleteTextures(1,&volume_texture);
    free(volume_data);free(gradient_data);free(delta_gradient_data);volume_data=NULL;gradient_data=delta_gradient_data=NULL;
    free(kernels);free(field);free(rms_total);free(rms_delta);kernels=NULL;field=NULL;loaded=live_ready=false;
}
static const char *field_unit(double b){if(b>=1e-6)return TextFormat("%.3f uT",b*1e6);if(b>=1e-9)return TextFormat("%.3f nT",b*1e9);if(b>=1e-12)return TextFormat("%.3f pT",b*1e12);return TextFormat("%.2e T",b);}
static const char *stage_badge(RfpStage stage){
    switch(stage){
    case RFP_STARTUP_FRONT:case RFP_RING_UP:return "POWER UP";
    case RFP_ENERGIZE:return "ENERGIZE";
    case RFP_COMMAND:return "READ REQUEST";
    case RFP_TURNAROUND:return "TURNAROUND";
    case RFP_LOAD_FRONT:return "LOAD EDGE";
    case RFP_FIRST_BITS:return "FIRST BITS";
    case RFP_REPLY:return "DATA TRANSMIT";
    default:return "COMPLETE";
    }
}
static float easing(float x){x=sat(x);return x*x*(3-2*x);}
static void rfid_scene_draw(float t,int w,int h,float ox,float oy,float zoom);
/* Measurement only (rfid.cost_log=1, never in the settings file): the render
 * thread's CPU time spent building the RFID scene, including raylib's batch
 * flush, printed once a second as the mean and the worst frame. */
static double thread_seconds(void){struct timespec now;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&now);return (double)now.tv_sec+now.tv_nsec*1e-9;}
static double stage_mark[4];static bool stage_on;
#define RFID_STAGE(i) do{if(stage_on){rlDrawRenderBatchActive();stage_mark[i]=thread_seconds();}}while(0)
void rfid_scene(float t,int w,int h,float ox,float oy,float zoom){
    if(lab_quality("rfid.cost_log",0)<=0){rfid_scene_draw(t,w,h,ox,oy,zoom);return;}
    static struct { unsigned frames; double cpu,cpu_max,wall,wall_max,next,stage[5],stage_max[5]; } cost;
    double cpu=thread_seconds(),wall=GetTime();
    memset(stage_mark,0,sizeof(stage_mark));stage_on=true;
    rfid_scene_draw(t,w,h,ox,oy,zoom);rlDrawRenderBatchActive();stage_on=false;
    double end=thread_seconds(),stage[5]={0};
    if(stage_mark[0]>0&&stage_mark[1]>0&&stage_mark[2]>0&&stage_mark[3]>0){
        stage[0]=stage_mark[0]-cpu;for(int i=1;i<4;i++)stage[i]=stage_mark[i]-stage_mark[i-1];stage[4]=end-stage_mark[3];
    }
    cpu=end-cpu;wall=GetTime()-wall;
    cost.frames++;cost.cpu+=cpu;cost.wall+=wall;if(cpu>cost.cpu_max)cost.cpu_max=cpu;if(wall>cost.wall_max)cost.wall_max=wall;
    for(int i=0;i<5;i++){cost.stage[i]+=stage[i];if(stage[i]>cost.stage_max[i])cost.stage_max[i]=stage[i];}
    double now=GetTime();if(now<cost.next)return;
    printf("RFID cost t=%.2f: %u frames, cpu %.2f ms mean %.2f worst, wall %.2f mean %.2f worst; stages (field and cloud pass, board and tag, cloud composite, lines arrows tag, panels) mean",t,cost.frames,
        1e3*cost.cpu/cost.frames,1e3*cost.cpu_max,1e3*cost.wall/cost.frames,1e3*cost.wall_max);
    for(int i=0;i<5;i++)printf(" %.2f",1e3*cost.stage[i]/cost.frames);
    printf(" worst");for(int i=0;i<5;i++)printf(" %.2f",1e3*cost.stage_max[i]);printf("\n");fflush(stdout);
    memset(&cost,0,sizeof(cost));cost.next=now+1;
}
static void rfid_scene_draw(float t,int w,int h,float ox,float oy,float zoom){
    if(!loaded){txt(body,"RF field model failed to initialize. See terminal diagnostics.",35,40,25,gold);return;}
    RfpTime time=rfp_timeline(t);
    load_view_blend=(float)rfp_load_view_blend(t);
    double per_frame=time.physical_rate*fmax(playback_factor,1)/60;
    rms_blend=easing((float)(log10(fmax(1e-15,per_frame*RFID_CARRIER_HZ))+.95)/1.05f);
    average_blend=time.rx_cells>=0?easing((float)(log10(fmax(1e-15,per_frame*RFID_SUBCARRIER_HZ))+.95)/1.05f):0;
    rms_mode=rms_blend>.5;subcarrier_average=average_blend>.5;
    time.physical_rate*=playback_factor;RfpState state=rfp_state(time.physical_s);
    Rectangle area={0,98,1080,860};if(w<1500)area.width=w*.68f;Camera3D camera=lab_camera_apply(rfid_camera(t,(int)area.width,(int)area.height,ox,oy,zoom));
    drawn_camera=camera;drawn_area=area;drawn=true;
    /* Either a stored frame is looked up and its cloud rendered ahead of the
     * scene, or the field is computed here as it always was. */
    row=baked_select(t);
    /* Measurement only (rfid.test_skip, never in the settings file): 1 cloud, 2 board, 4 lines and arrows, 8 tag, 16 panels. */
    int skip=(int)lab_quality("rfid.test_skip",0);bool cloud_shown=show_cloud;if(skip&1)show_cloud=false;
    if(row)baked_cloud_prepare(camera,(int)area.width,(int)area.height,w,h);
    else{
        if(!live_ready&&!(live_ready=live_init())){txt(body,"RF field model failed to initialize. See terminal diagnostics.",35,40,25,gold);return;}
        update_fields(time.physical_s);prepare_volume(time.physical_s);
    }
    Color orange={255,169,67,255};DrawRectangle(24,12,185,34,(Color){78,42,11,255});DrawRectangleLinesEx((Rectangle){24,12,185,34},1,orange);
    txt(mono,time.complete_coded_bits==162?"CRC CHECK":stage_badge(time.stage),36,19,22,orange);
    if(toggles_shown){button((Rectangle){232,12,160,34},"[C] CLOUD",show_cloud);button((Rectangle){404,12,160,34},"[F] LINES",show_lines);}
    Color mode_color=load_view_blend>0?cyan:muted;
    DrawCircleLines(815,29,10,mode_color);DrawCircle(815,29,6,Fade(cyan,load_view_blend));
    txt(mono,load_view_blend<=0?"LOAD DELTA OFF":load_view_blend>=1?"LOAD DELTA ON":"LOAD VIEW FADE",835,19,20,mode_color);
    int copper=manual_copper<0?rfv_copper_layer(t):manual_copper;
    view.visible=copper?1u<<(copper-1):(1u<<board.copper_count)-1;
    txt(mono,"COPPER",24,65,20,muted);
    for(int i=0;i<=4;i++){
        float x=130+i*83;Color c=copper==i?mint:muted;
        txt(mono,i?TextFormat("L%d",i):"ALL",x,65,20,c);
        if(copper==i)DrawRectangle((int)x,89,47,2,c);
    }
    RFID_STAGE(0);
    rlDrawRenderBatchActive();rlViewport((int)area.x,(int)(h-area.y-area.height),(int)area.width,(int)area.height);
    BeginMode3D(camera);rlSetMatrixProjection(MatrixPerspective(camera.fovy*DEG2RAD,area.width/area.height,.1,2000));
    view.tilt=acosf(Vector3Normalize(Vector3Subtract(camera.position,camera.target)).z)*RAD2DEG;if(!(skip&2))pcb_scene(&board,&view,body);if(!(skip&8))tag_geometry(state);
    RFID_STAGE(1);
    if(row)baked_cloud_draw(camera,(int)area.width,(int)area.height);else draw_cloud(camera,(int)area.width,(int)area.height,time.physical_s);
    show_cloud=cloud_shown;RFID_STAGE(2);
    rlDisableBackfaceCulling();rlDisableDepthMask();
    if(skip&4){}else if(row){baked_field_lines();baked_volume_arrows();}else{draw_field_lines();draw_volume_arrows();}
    if(!(skip&8))tag_geometry(state);rlDrawRenderBatchActive();rlEnableDepthMask();rlEnableBackfaceCulling();
    EndMode3D();rlViewport(0,0,w,h);RFID_STAGE(3);
    if(skip&16)return;
    DrawRectangle(24,944,1046,70,panel);
    bool fading=load_view_blend>0&&load_view_blend<1;
    txt(mono,fading?"View crossfade / total field <-> load change":"Spatial slope |grad |B|| / arrows: total B",38,951,21,difference_visible()?cyan:mint);
    char peak[110],range[110];
    if(fading){
        snprintf(peak,sizeof(peak),"Total %s/mm",field_unit(peak_gradient));
        snprintf(range,sizeof(range),"Load %s/mm",field_unit(peak_delta_gradient));
    }else{
        snprintf(peak,sizeof(peak),"Peak %s/mm",field_unit(difference_visible()?peak_delta_gradient:peak_gradient));
        snprintf(range,sizeof(range),"Scale top %s/mm",field_unit((difference_visible()?delta_reference_b:reference_b)*.3));
    }
    txt(mono,peak,38,981,20,ink);txt(mono,range,420,981,20,muted);
    txt(mono,fading?"CROSSFADE":difference_visible()?"LOAD CHANGE":"TOTAL FIELD",867,982,17,difference_visible()?cyan:muted);
    if(time.stage==RFP_LOAD_FRONT){
        const RfpParameters *p=rfp_parameters();DrawRectangle(754,150,314,119,panel);DrawRectangleLinesEx((Rectangle){754,150,314,119},1,rule);
        txt(mono,"LOAD RESPONSE",770,161,22,cyan);
        txt(mono,TextFormat("dG  %.5f uS",(1/state.load_ohms-1/p->tag_load_off_ohm)*1e6),770,198,21,ink);
        txt(mono,TextFormat("dIr %+.3f nA",(state.reader_a-state.reader_reference_a)*1e9),770,232,21,mint);
    }
    rfid_diagnostics_draw(&time,&model,w,h);
}
/* ---- the talk (rfid.h; CONTRACT.md 5.16) ---- */
void rfid_set_toggles(bool shown){toggles_shown=shown;}
/* Which field the slide shows: the precomputed file once it is all in memory, the live model while the
 * file is still being read or when it is not used (knob off, missing, made from another model). */
int rfid_field_state(void){
    if(!bake||lab_quality("rfid.field_source",0)<.5f)return 0;
    return rfb_ready(bake)?2:rfb_failed(bake)?0:1;
}
/* A board point (millimetres, the frame the scene draws the board in: centred, top copper at coil.z) on
 * the scene's own canvas, through the camera and viewport of the last draw. False before the first
 * draw and behind the camera. */
bool rfid_project(Vector3 board_mm,Vector2 *canvas){
    if(!drawn||!canvas)return false;
    if(Vector3DotProduct(Vector3Subtract(board_mm,drawn_camera.position),Vector3Subtract(drawn_camera.target,drawn_camera.position))<=0)return false;
    Vector2 at=GetWorldToScreenEx(board_mm,drawn_camera,(int)drawn_area.width,(int)drawn_area.height);
    *canvas=(Vector2){drawn_area.x+at.x,drawn_area.y+at.y};
    return true;
}
/* A part of the RFID board by its designator (the instance-th one of that name, from 0), on the top
 * copper. False when the board is not loaded or has no such part. */
bool rfid_part(const char *designator,int instance,Vector3 *board_mm){
    if(!board.valid||!designator||!board_mm||instance<0)return false;
    for(int i=0;i<board.component_count;i++)if(!strcmp(board.components[i].designator,designator)&&instance--==0){
        *board_mm=v3(board.components[i].x,board.components[i].y,coil.z);
        return true;
    }
    return false;
}

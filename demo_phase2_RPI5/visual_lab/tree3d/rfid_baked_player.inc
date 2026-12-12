/* Playing the precomputed field (rfid_bake.h). Included by rfid.c.
 *
 * Per frame: find the stored frame for the phase time, upload its volume only
 * if no texture holds it yet, and ray-march it. Nothing of the field model runs
 * here. The live path in rfid.c stays as it was and is what is shown when the
 * knob rfid.field_source is 0 (the original), when the file is missing or was
 * baked from a different model, and until the file has been read into memory. */
#define RING 6            /* volume textures. An upload never touches one a recent frame's GPU job may still read:
                             on this driver that would make the render thread wait for the job. */
#define LUT_WIDTH 1024
#define LUT_LOW -3.1f     /* decades relative to the scale top covered by the lookup texture; */
#define LUT_HIGH 2.5f     /* nothing is drawn below -3, and no frame is brighter than +2 */
#define CLOUD_W 1080      /* the 3D viewport: the cloud target is never larger */
#define CLOUD_H 860
typedef struct {
    Shader shader;
    int eye,forward,right,up,march_low,march_high,tex_scale,tex_bias,aspect,tan_fov,step,adaptive,level_map,weight,bands,volume_a,volume_b,lut;
} BakedProgram;
static RfbFile *bake;
static bool bake_refused,bake_announced,live_ready;
static BakedProgram baked_program[2];             /* one view; both views during the crossfade */
static Shader composite_shader;static int composite_image,composite_region;
static unsigned ring_texture[RING],ring_used[RING],ring_clock=1;static int ring_volume[RING];
static unsigned lut_texture,cloud_target,cloud_image;static float lut_step=-1;
static float tex_scale[3],tex_bias[3];
static const RfbFrame *row;                       /* the stored frame on screen; NULL while the field is computed live */
static int row_index;
static struct { bool any,offscreen,bounded;int width,height,view[2],slot[2];float rect[4]; } cloud_pass;
/* What the cloud target was last rendered from. An untouched paused view asks
 * for the same image every frame; it is then only composited again. */
static struct { int row,width,height,target_width,target_height;unsigned settings;Camera3D camera; } cloud_image_of={.row=-1};
static void arrow3(Vector3 p,Vector3 d,float size,Color color);

static void bake_release(void){
    for(int i=0;i<2;i++)if(baked_program[i].shader.id&&baked_program[i].shader.id!=rlGetShaderIdDefault()){UnloadShader(baked_program[i].shader);baked_program[i].shader.id=0;}
    if(composite_shader.id&&composite_shader.id!=rlGetShaderIdDefault()){UnloadShader(composite_shader);composite_shader.id=0;}
    if(ring_texture[0]){glDeleteTextures(RING,ring_texture);memset(ring_texture,0,sizeof(ring_texture));}
    if(lut_texture){glDeleteTextures(1,&lut_texture);lut_texture=0;}
    if(cloud_target){rlUnloadFramebuffer(cloud_target);cloud_target=0;}
    if(cloud_image){glDeleteTextures(1,&cloud_image);cloud_image=0;}
    rfb_close(bake);bake=NULL;row=NULL;lut_step=-1;cloud_image_of.row=-1;
}
static bool baked_program_load(BakedProgram *p,const char *defines){
    static char source[8192];snprintf(source,sizeof(source),"%s%s%s",baked_fs_head,defines,baked_fs_body);
    p->shader=LoadShaderFromMemory(cloud_vs,source);
    if(!p->shader.id||p->shader.id==rlGetShaderIdDefault())return false;
    p->eye=GetShaderLocation(p->shader,"eye");p->forward=GetShaderLocation(p->shader,"forward");p->right=GetShaderLocation(p->shader,"right");p->up=GetShaderLocation(p->shader,"up");
    p->march_low=GetShaderLocation(p->shader,"marchLow");p->march_high=GetShaderLocation(p->shader,"marchHigh");
    p->tex_scale=GetShaderLocation(p->shader,"texScale");p->tex_bias=GetShaderLocation(p->shader,"texBias");
    p->aspect=GetShaderLocation(p->shader,"aspect");p->tan_fov=GetShaderLocation(p->shader,"tanFov");p->step=GetShaderLocation(p->shader,"stepLength");
    p->adaptive=GetShaderLocation(p->shader,"adaptive");p->level_map=GetShaderLocation(p->shader,"levelMap");p->weight=GetShaderLocation(p->shader,"weight");
    p->bands=GetShaderLocation(p->shader,"stepBands");p->volume_a=GetShaderLocation(p->shader,"volumeA");p->volume_b=GetShaderLocation(p->shader,"volumeB");
    p->lut=GetShaderLocation(p->shader,"levelLut");
    return true;
}
/* Textures, programs and the cloud's own render target. May run while a render
 * texture is active (the knob can be switched during the show), so every
 * binding it disturbs is put back. */
static bool bake_resources(void){
    const RfbHeader *h=rfb_header(bake);bool legacy=h->encoding==RFB_LEGACY;
    /* rfid.cloud_lod0: fetch at level 0 explicitly (the volumes and the lookup
     * have no smaller levels, so texture() samples level 0 as well; this only
     * spares the GPU working out which level). Read when the programs are built. */
    char single[96],dual[96];bool lod0=lab_quality("rfid.cloud_lod0",0)>=.5f;
    /* rfid.cloud_pipeline: fetch the next step's volume sample before this
     * step's lookup (same samples, same order: see PIPELINE). Read here too. */
    bool pipeline=lab_quality("rfid.cloud_pipeline",0)>=.5f;
    snprintf(single,sizeof(single),"%s%s%s",legacy?"#define LEGACY\n":"",lod0?"#define LOD0\n":"",pipeline?"#define PIPELINE\n":"");
    snprintf(dual,sizeof(dual),"%s#define DUAL\n",single);
    if(!baked_program_load(&baked_program[0],single)||!baked_program_load(&baked_program[1],dual))return false;
    composite_shader=LoadShaderFromMemory(cloud_vs,composite_fs);
    if(!composite_shader.id||composite_shader.id==rlGetShaderIdDefault())return false;
    composite_image=GetShaderLocation(composite_shader,"cloudImage");composite_region=GetShaderLocation(composite_shader,"region");
    /* Texture coordinates are linear in position. A mirrored quadrant has its
     * first texel half a grid step from the box centre; a full grid maps nodes
     * to texel centres as the live view does. */
    for(int k=0;k<3;k++){
        float nodes=(float)h->full[k],length=h->high[k]-h->low[k];
        if(h->mirrored&&k<2){tex_scale[k]=(nodes-1)/(length*h->stored[k]);tex_bias[k]=-.5f*(h->low[k]+h->high[k])*tex_scale[k];}
        else{tex_scale[k]=(nodes-1)/(length*nodes);tex_bias[k]=(.5f-h->low[k]*(nodes-1)/length)/nodes;}
    }
    unsigned framebuffer=rlGetActiveFramebuffer();int alignment=4;glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glGenTextures(RING,ring_texture);
    for(int i=0;i<RING;i++){
        glBindTexture(GL_TEXTURE_3D,ring_texture[i]);
        glTexImage3D(GL_TEXTURE_3D,0,legacy?GL_R32F:GL_R8,(int)h->stored[0],(int)h->stored[1],(int)h->stored[2],0,GL_RED,legacy?GL_FLOAT:GL_UNSIGNED_BYTE,NULL);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        int wrap=h->mirrored?GL_MIRRORED_REPEAT:GL_CLAMP_TO_EDGE;
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_S,wrap);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_T,wrap);glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
        ring_volume[i]=-1;ring_used[i]=0;
    }
    glBindTexture(GL_TEXTURE_3D,0);
    glGenTextures(1,&lut_texture);glGenTextures(1,&cloud_image);glBindTexture(GL_TEXTURE_2D,cloud_image);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,CLOUD_W,CLOUD_H,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);glBindTexture(GL_TEXTURE_2D,0);
    cloud_target=rlLoadFramebuffer();rlFramebufferAttach(cloud_target,cloud_image,RL_ATTACHMENT_COLOR_CHANNEL0,RL_ATTACHMENT_TEXTURE2D,0);
    bool complete=rlFramebufferComplete(cloud_target);
    rlEnableFramebuffer(framebuffer);glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    return complete&&ring_texture[0]&&lut_texture;
}
static void bake_open(void){
    char path[512],reason[700];const char *chosen=getenv("LAB_RF_BAKE");
    if(chosen&&*chosen)snprintf(path,sizeof(path),"%s",chosen);
    else snprintf(path,sizeof(path),"visual_lab/assets/rfid_bake/field_L%d.rfb",(int)lab_quality("rfid.bake_level",2));
    bake=rfb_open(path,reason,sizeof(reason));
    if(!bake){bake_refused=true;printf("RF bake: %s. The field is computed live instead.\n",reason);fflush(stdout);return;}
    const RfbHeader *h=rfb_header(bake);
    printf("RF bake: %s: %u x %u x %u voxels a volume (%s), %u volumes, %.1f MB; reading it in the background.\n",path,h->stored[0],h->stored[1],h->stored[2],
        h->encoding==RFB_LEGACY?"float, full grid":"8-bit, one quadrant",h->volume_count,h->file_bytes/1048576.0);fflush(stdout);
    if(!bake_resources()){
        printf("RF bake: the player's shaders or textures could not be created. The field is computed live instead.\n");fflush(stdout);
        bake_release();bake_refused=true;return;
    }
    /* Captures and benchmarks start inside the phase; they may ask to wait for the file. */
    float wait=lab_quality("rfid.bake_wait_s",0);if(wait>0)rfb_wait(bake,wait);
}
static const RfbFrame *baked_select(float t){
    if(lab_quality("rfid.field_source",0)<.5f)return NULL;
    if(!bake&&!bake_refused)bake_open();
    if(!bake)return NULL;
    if(!rfb_ready(bake)){
        if(rfb_failed(bake)){bake_release();bake_refused=true;}
        else if(!bake_announced){bake_announced=true;printf("RF bake: not in memory yet at RFID %.1f s; the field is computed live until it is.\n",t);fflush(stdout);}
        return NULL;
    }
    const RfbHeader *h=rfb_header(bake);
    row_index=(int)lroundf(t*(float)h->fps);if(row_index<0)row_index=0;if(row_index>=(int)h->frame_count)row_index=(int)h->frame_count-1;
    const RfbFrame *frame=rfb_frame(bake,row_index);
    /* The legend and the companion display read these; they used to come from the volume. */
    peak_gradient=frame->peak[0];peak_delta_gradient=frame->peak[1];delta_reference_b=frame->delta_reference;
    reference_b=rfv_total_reference(frame->physical_s);log_span=RFV_LOG_SPAN;
    return frame;
}
static void lut_update(float step_m){
    if(step_m==lut_step)return;
    /* Premultiplied colour and opacity of rfid_field_views.inc's gradientColor(), by
     * level, for one, two and four step lengths. Half-float: opacity per step goes
     * down to 1e-5, far below what eight bits hold. */
    static float texel[3*LUT_WIDTH*4];
    for(int k=0;k<3;k++)for(int j=0;j<LUT_WIDTH;j++){
        float level=LUT_LOW+(LUT_HIGH-LUT_LOW)*(j+.5f)/LUT_WIDTH,slope=sat(1+level/RFV_LOG_SPAN),contour=.62f+.38f*cosf(level*12.5663706f);
        float hue=level*.48f+.62f;hue-=floorf(hue);
        float alpha=-expm1f(-350*powf(slope,3.5f)*step_m*(float)(1<<k)),*out=&texel[(k*LUT_WIDTH+j)*4];
        const float shift[3]={0,4,2};
        for(int c=0;c<3;c++)out[c]=(sat(fabsf(fmodf(hue*6+shift[c],6)-3)-1)*.88f+.12f)*(.58f+.42f*contour)*alpha;
        out[3]=alpha;
    }
    glBindTexture(GL_TEXTURE_2D,lut_texture);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,LUT_WIDTH,3,0,GL_RGBA,GL_FLOAT,texel);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);glBindTexture(GL_TEXTURE_2D,0);
    lut_step=step_m;
}
/* The texture that holds a stored volume, uploading it into the least recently used one if none does. */
static int ring_slot(int volume){
    int oldest=0;
    for(int i=0;i<RING;i++){
        if(ring_volume[i]==volume){ring_used[i]=ring_clock;return i;}
        if(ring_used[i]<ring_used[oldest])oldest=i;
    }
    const RfbHeader *h=rfb_header(bake);int alignment=4;glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_3D,ring_texture[oldest]);
    glTexSubImage3D(GL_TEXTURE_3D,0,0,0,0,(int)h->stored[0],(int)h->stored[1],(int)h->stored[2],GL_RED,h->encoding==RFB_LEGACY?GL_FLOAT:GL_UNSIGNED_BYTE,rfb_volume(bake,volume));
    glBindTexture(GL_TEXTURE_3D,0);glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    ring_volume[oldest]=volume;ring_used[oldest]=ring_clock;return oldest;
}
/* One viewport triangle that marches the views chosen by baked_cloud_prepare(),
 * into whatever target and blend state the caller has set. */
static void baked_march(Camera3D camera,int width,int height){
    const RfbHeader *h=rfb_header(bake);bool legacy=h->encoding==RFB_LEGACY,dual=cloud_pass.view[1]>=0;BakedProgram *p=&baked_program[dual];
    /* rfid.cloud_adaptive: 0 keeps every step the same length; otherwise steps are
     * twice as long more than that many decades below the scale top, and four times
     * as long a decade further down. */
    float step_m=lab_quality("rfid.cloud_step_mm",.72f)*.001f,double_below=lab_quality("rfid.cloud_adaptive",0),adaptive=!legacy&&double_below>0?1:0;
    bool tight=lab_quality("rfid.cloud_tight_bounds",0)>=.5f;
    if(!legacy)lut_update(step_m);
    rlEnableShader(p->shader.id);
    Vector3 eye=Vector3Scale(Vector3Subtract(camera.position,coil),.001f),forward=Vector3Normalize(Vector3Subtract(camera.target,camera.position));
    Vector3 right=Vector3Normalize(Vector3CrossProduct(forward,camera.up)),up=Vector3CrossProduct(right,forward);
    float aspect=(float)width/height,tan_fov=tanf(camera.fovy*DEG2RAD*.5f),span=LUT_HIGH-LUT_LOW;
    float weight[2]={0,0},map[4]={0,0,0,0},low[3],high[3];
    for(int k=0;k<3;k++){low[k]=h->low[k];high[k]=h->high[k];}
    for(int n=0;n<2&&cloud_pass.view[n]>=0;n++){
        int v=cloud_pass.view[n];weight[n]=v==RFB_TOTAL?1-row->load_blend:row->load_blend;
        if(legacy)map[2*n]=powf(10,row->offset[v]);
        else{map[2*n]=h->code_range/span;map[2*n+1]=(row->offset[v]-h->code_range-LUT_LOW)/span;}
        if(tight)for(int k=0;k<3;k++){
            low[k]=n?fminf(low[k],row->march_low[v][k]):row->march_low[v][k];high[k]=n?fmaxf(high[k],row->march_high[v][k]):row->march_high[v][k];
        }
    }
    float bands[2]={(-double_below-LUT_LOW)/span,(-double_below-1-LUT_LOW)/span};int unit_a=0,unit_b=1,unit_lut=2;
    rlSetUniform(p->eye,&eye,SHADER_UNIFORM_VEC3,1);rlSetUniform(p->forward,&forward,SHADER_UNIFORM_VEC3,1);rlSetUniform(p->right,&right,SHADER_UNIFORM_VEC3,1);rlSetUniform(p->up,&up,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(p->march_low,low,SHADER_UNIFORM_VEC3,1);rlSetUniform(p->march_high,high,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(p->tex_scale,tex_scale,SHADER_UNIFORM_VEC3,1);rlSetUniform(p->tex_bias,tex_bias,SHADER_UNIFORM_VEC3,1);
    rlSetUniform(p->aspect,&aspect,SHADER_UNIFORM_FLOAT,1);rlSetUniform(p->tan_fov,&tan_fov,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(p->step,&step_m,SHADER_UNIFORM_FLOAT,1);rlSetUniform(p->adaptive,&adaptive,SHADER_UNIFORM_FLOAT,1);
    rlSetUniform(p->level_map,map,SHADER_UNIFORM_VEC4,1);rlSetUniform(p->weight,weight,SHADER_UNIFORM_VEC2,1);rlSetUniform(p->bands,bands,SHADER_UNIFORM_VEC2,1);
    rlSetUniform(p->volume_a,&unit_a,SHADER_UNIFORM_INT,1);rlSetUniform(p->volume_b,&unit_b,SHADER_UNIFORM_INT,1);rlSetUniform(p->lut,&unit_lut,SHADER_UNIFORM_INT,1);
    glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,lut_texture);
    glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_3D,ring_texture[cloud_pass.slot[dual?1:0]]);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_3D,ring_texture[cloud_pass.slot[0]]);
    rlEnableVertexArray(cloud_vao);glDrawArrays(GL_TRIANGLES,0,3);rlDisableVertexArray();
    glBindTexture(GL_TEXTURE_3D,0);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_3D,0);
    glActiveTexture(GL_TEXTURE2);glBindTexture(GL_TEXTURE_2D,0);glActiveTexture(GL_TEXTURE0);rlDisableShader();
}
/* The part of the 3D viewport the march box covers, as a fraction of the
 * viewport (x0,y0,x1,y1 from the lower left); false when a corner is behind
 * the eye or the box fills the view anyway. Outside it every ray misses the box
 * and the cloud is exactly transparent, so nothing there needs marching or
 * compositing (rfid.cloud_scissor). */
static bool baked_cloud_bounds(Camera3D camera,int width,int height,float rect[4]){
    const RfbHeader *h=rfb_header(bake);bool tight=lab_quality("rfid.cloud_tight_bounds",0)>=.5f;
    float low[3],high[3];
    for(int k=0;k<3;k++){low[k]=h->low[k];high[k]=h->high[k];}
    if(tight){
        bool any=false;
        for(int n=0;n<2&&cloud_pass.view[n]>=0;n++){int v=cloud_pass.view[n];
            for(int k=0;k<3;k++){low[k]=any?fminf(low[k],row->march_low[v][k]):row->march_low[v][k];high[k]=any?fmaxf(high[k],row->march_high[v][k]):row->march_high[v][k];}
            any=true;}
    }
    Matrix view=MatrixLookAt(camera.position,camera.target,camera.up),projection=MatrixPerspective(camera.fovy*DEG2RAD,(double)width/height,.1,2000);
    Matrix m=MatrixMultiply(view,projection);
    float x0=1,y0=1,x1=-1,y1=-1;
    for(int i=0;i<8;i++){
        Vector3 p=v3(coil.x+(i&1?high[0]:low[0])*1000,coil.y+(i&2?high[1]:low[1])*1000,coil.z+(i&4?high[2]:low[2])*1000);
        float w=m.m3*p.x+m.m7*p.y+m.m11*p.z+m.m15;if(w<=.001f)return false;
        float x=(m.m0*p.x+m.m4*p.y+m.m8*p.z+m.m12)/w,y=(m.m1*p.x+m.m5*p.y+m.m9*p.z+m.m13)/w;
        x0=fminf(x0,x);x1=fmaxf(x1,x);y0=fminf(y0,y);y1=fmaxf(y1,y);
    }
    rect[0]=fmaxf(0,(x0+1)*.5f);rect[1]=fmaxf(0,(y0+1)*.5f);rect[2]=fminf(1,(x1+1)*.5f);rect[3]=fminf(1,(y1+1)*.5f);
    return rect[2]>rect[0]&&rect[3]>rect[1]&&(rect[2]-rect[0])*(rect[3]-rect[1])<.97f;
}
/* A pixel rectangle around rect in a target of w x h pixels, widened by margin pixels. */
static void baked_scissor(const float rect[4],int x,int y,int w,int h,float margin){
    int ax=(int)floorf(rect[0]*w-margin),ay=(int)floorf(rect[1]*h-margin),bx=(int)ceilf(rect[2]*w+margin),by=(int)ceilf(rect[3]*h+margin);
    ax=ax<0?0:ax;ay=ay<0?0:ay;bx=bx>w?w:bx;by=by>h?h:by;
    rlEnableScissorTest();rlScissor(x+ax,y+ay,bx>ax?bx-ax:0,by>ay?by-ay:0);
}
/* Before anything of the scene is drawn: choose the views, bring their volumes
 * to the GPU and, unless the cloud is drawn at full resolution, render it into
 * its own smaller target. Doing this first keeps the scene's own GPU job whole. */
static void baked_cloud_prepare(Camera3D camera,int width,int height,int scene_w,int scene_h){
    cloud_pass.any=false;cloud_pass.view[0]=cloud_pass.view[1]=-1;ring_clock++;
    if(!show_cloud)return;
    int views=0,stored=(int)rfb_header(bake)->volume_count;
    if(row->load_blend<1&&row->volume[RFB_TOTAL]>=0&&row->volume[RFB_TOTAL]<stored)cloud_pass.view[views++]=RFB_TOTAL;
    if(row->load_blend>0&&row->volume[RFB_LOAD]>=0&&row->volume[RFB_LOAD]<stored)cloud_pass.view[views++]=RFB_LOAD;
    if(!views)return;
    for(int n=0;n<views;n++)cloud_pass.slot[n]=ring_slot(row->volume[cloud_pass.view[n]]);
    /* A constant number of cloud pixels per millimetre at the camera's target,
     * so the cloud is equally sharp near and far. 0 keeps the full resolution. */
    float per_mm=lab_quality("rfid.cloud_px_per_mm",0),scale=1;
    if(per_mm>0){
        float full=.5f*height/(Vector3Distance(camera.position,camera.target)*tanf(camera.fovy*DEG2RAD*.5f));
        scale=Clamp(per_mm/full,Clamp(lab_quality("rfid.cloud_scale_min",.2f),.05f,1),1);
    }
    /* rfid.cloud_max_px: at most this many cloud pixels (0: no limit). Every
     * pixel marches its own ray, so this caps the pass's cost; it only bites in
     * the far views, where the image at the density above is largest. */
    float most=lab_quality("rfid.cloud_max_px",0);
    /* rfid.cloud_dual_share: while the two views crossfade every ray marches
     * both volumes, so the cap is scaled by this (1 = the same pixel cap). */
    if(most>0&&views==2)most*=Clamp(lab_quality("rfid.cloud_dual_share",1),.1f,1);
    if(most>0&&scale*scale*width*height>most)scale=fmaxf(.05f,sqrtf(most/((float)width*height)));
    cloud_pass.any=true;cloud_pass.offscreen=scale<.999f&&width<=CLOUD_W&&height<=CLOUD_H;
    cloud_pass.bounded=lab_quality("rfid.cloud_scissor",0)>=.5f&&baked_cloud_bounds(camera,width,height,cloud_pass.rect);
    if(!cloud_pass.offscreen)return;
    cloud_pass.width=(int)ceilf(width*scale);cloud_pass.height=(int)ceilf(height*scale);
    unsigned settings=lab_quality_generation();
    if(cloud_image_of.row==row_index&&cloud_image_of.settings==settings&&cloud_image_of.width==width&&cloud_image_of.height==height&&
       cloud_image_of.target_width==cloud_pass.width&&cloud_image_of.target_height==cloud_pass.height&&!memcmp(&cloud_image_of.camera,&camera,sizeof(camera)))return;
    cloud_image_of.row=row_index;cloud_image_of.settings=settings;cloud_image_of.width=width;cloud_image_of.height=height;
    cloud_image_of.target_width=cloud_pass.width;cloud_image_of.target_height=cloud_pass.height;cloud_image_of.camera=camera;
    rlDrawRenderBatchActive();unsigned framebuffer=rlGetActiveFramebuffer();
    rlEnableFramebuffer(cloud_target);rlViewport(0,0,cloud_pass.width,cloud_pass.height);
    /* rfid.cloud_clear: the march overwrites every pixel it is given, so the
     * target's old content is not needed; a clear spares the GPU reading it back. */
    if(lab_quality("rfid.cloud_clear",0)>=.5f){glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT);}
    /* The scissor keeps the GPU's work to the part of the target that is used.
     * Bounded, the march must cover every texel the composite can read: it is
     * scissored 2 texels + 2 screen pixels around the rectangle and filters
     * bilinearly, so it reads up to 2.5 + 2.5 x scale texels out. Texels outside
     * the march keep an older image (the previous loop's last RFID frame at the
     * phase's start), which showed as a thin line at the rectangle's edge. */
    if(cloud_pass.bounded)baked_scissor(cloud_pass.rect,0,0,cloud_pass.width,cloud_pass.height,4+2*(float)cloud_pass.width/width);
    else{rlEnableScissorTest();rlScissor(0,0,cloud_pass.width,cloud_pass.height);}
    rlDisableColorBlend();rlDisableDepthTest();rlDisableDepthMask();
    baked_march(camera,width,height);
    rlEnableDepthMask();rlEnableColorBlend();rlDisableScissorTest();rlEnableFramebuffer(framebuffer);rlViewport(0,0,scene_w,scene_h);
}
/* Where the live cloud is drawn: blend the cloud over the scene. The live shader
 * emits (colour/opacity, opacity) under raylib's alpha blend, which adds the
 * premultiplied colour and writes opacity*opacity + (1-opacity)*destination into
 * the alpha channel; these factors do exactly that with premultiplied input. */
static void baked_cloud_draw(Camera3D camera,int width,int height){
    if(!cloud_pass.any)return;
    rlDrawRenderBatchActive();rlDisableDepthMask();rlDisableDepthTest();
    if(cloud_pass.bounded){ /* the viewport is where the cloud goes: scissor in the same pixels */
        int viewport[4];glGetIntegerv(GL_VIEWPORT,viewport);
        float scale=cloud_pass.offscreen?(float)cloud_pass.width/width:1;
        baked_scissor(cloud_pass.rect,viewport[0],viewport[1],viewport[2],viewport[3],2/scale+2);
    }
    rlSetBlendFactorsSeparate(RL_ONE,RL_ONE_MINUS_SRC_ALPHA,RL_SRC_ALPHA,RL_ONE_MINUS_SRC_ALPHA,RL_FUNC_ADD,RL_FUNC_ADD);rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
    if(cloud_pass.offscreen){
        float region[4]={(float)cloud_pass.width/CLOUD_W,(float)cloud_pass.height/CLOUD_H,.5f/CLOUD_W,.5f/CLOUD_H};int unit=0;
        rlEnableShader(composite_shader.id);rlSetUniform(composite_region,region,SHADER_UNIFORM_VEC4,1);rlSetUniform(composite_image,&unit,SHADER_UNIFORM_INT,1);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,cloud_image);
        rlEnableVertexArray(cloud_vao);glDrawArrays(GL_TRIANGLES,0,3);rlDisableVertexArray();glBindTexture(GL_TEXTURE_2D,0);rlDisableShader();
    }else baked_march(camera,width,height);
    if(cloud_pass.bounded)rlDisableScissorTest();
    rlSetBlendMode(RL_BLEND_ALPHA);rlEnableDepthTest();rlEnableDepthMask();
}
static Vector3 baked_point(const RfbLinePoint *p){
    const RfbHeader *h=rfb_header(bake);const int16_t q[3]={p->x,p->y,p->z};float m[3];
    for(int k=0;k<3;k++)m[k]=h->low[k]+(h->high[k]-h->low[k])*(q[k]+32767)/65534.f;
    return v3(coil.x+m[0]*1000,coil.y+m[1]*1000,coil.z+m[2]*1000);
}
/* draw_field_lines() from stored curves. A set was traced in one frame's field;
 * this frame's field is that one times line_scale, which only changes how bright
 * the curves are and which way the arrowheads point. */
static void baked_field_lines(void){
    if(!show_lines||row->line_set<0)return;
    const uint8_t *data=NULL;size_t bytes=0;const RfbLineSet *set=rfb_line_set(bake,row->line_set,&data,&bytes);if(!set)return;
    float shift=log10f(fmaxf(fabsf(row->line_scale),1e-30f)),sign=row->line_scale<0?-1:1;const uint8_t *end=data+bytes;
    for(uint32_t line=0;line<set->lines;line++){
        const RfbLineHead *head=(const RfbLineHead*)data;const RfbLinePoint *point=(const RfbLinePoint*)(data+sizeof(*head));
        if(data+sizeof(*head)>end||(const uint8_t*)(point+head->points)>end)break; /* a damaged file must not be read past its end */
        Vector3 wp=baked_point(&point[0]);
        for(int k=1;k<head->points;k++){
            Vector3 wq=baked_point(&point[k]);float opacity=.07f+.10f*sat((point[k].strength*.01f+shift-log10f(2e-8f))/4);
            DrawLine3D(wp,wq,Fade(ink,opacity));
            if((k-1)%44==22)arrow3(wq,Vector3Scale(Vector3Subtract(wq,wp),head->direction*sign),1.7f,Fade(mint,.5f));
            wp=wq;
        }
        data+=sizeof(*head)+sizeof(*point)*head->points;
    }
}
/* draw_volume_arrows() from the stored directions and visibilities. */
static void baked_volume_arrows(void){
    const RfbArrow *arrow=rfb_arrows(bake,row_index);
    for(int z=0;z<6;z++)for(int y=0;y<6;y++)for(int x=0;x<6;x++,arrow++){
        if(!arrow->x&&!arrow->y&&!arrow->z)continue;
        float visible=(arrow->visible&127)/127.f;Vector3 d=Vector3Normalize(v3(arrow->x,arrow->y,arrow->z));
        Vector3 base=v3(coil.x+(-.030f+x*.012f)*1000,coil.y+(-.030f+y*.012f)*1000,coil.z+(-.023f+z*.012f)*1000),end=Vector3Add(base,Vector3Scale(d,2.1f+2.6f*visible));
        Color color=Fade(arrow->visible&128?mint:cyan,.20f+.48f*visible);
        DrawLine3D(base,end,color);arrow3(end,d,1.1f+.3f*visible,color);
    }
}
/* The companion display's section for this instant, from the file: what
 * rfid_slice_compute() would have evaluated (1440 kernels, up to seven
 * applications each). Leaves `out` untouched for an unchanged frame, as the
 * live module does, so the link sends a section only when it is new. */
static bool baked_section(float wall_time,double playback,RfidSlice *out){
    if(lab_quality("rfid.field_source",0)<.5f||!bake||!rfb_ready(bake))return false;
    const RfbHeader *h=rfb_header(bake);
    int index=(int)lroundf(wall_time*(float)h->fps);if(index<0)index=0;if(index>=(int)h->frame_count)index=(int)h->frame_count-1;
    const RfbSection *section=rfb_section(bake,index);if(!section)return false;
    double physical=rfb_frame(bake,index)->physical_s;
    if(out->valid&&out->physical_s==physical&&out->playback==playback){out->wall_time=wall_time;return true;}
    for(int c=0;c<RFID_SLICE_CELLS;c++){
        out->total_gradient[c]=section->total[c]?(float)pow(10,section->total[c]/RFB_SECTION_STEPS-RFB_SECTION_FLOOR):0;
        out->delta_gradient[c]=section->delta[c]?(float)pow(10,section->delta[c]/RFB_SECTION_STEPS-RFB_SECTION_FLOOR):0;
    }
    memcpy(out->arrow_x,section->arrow_x,sizeof(out->arrow_x));memcpy(out->arrow_z,section->arrow_z,sizeof(out->arrow_z));
    out->valid=true;out->wall_time=wall_time;out->playback=playback;out->physical_s=physical;out->peak_delta=section->peak_delta;
    return true;
}

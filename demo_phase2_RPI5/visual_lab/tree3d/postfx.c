#include "postfx.h"
#include "../quality.h"
#include "../display.h"
#include "rlgl.h"
#include <stddef.h>
static RenderTexture2D a,b;
static Shader extract,extract4,blur,monochrome,compose,mono_ui;
static int direction_location,texel_location,compose_glow,compose_strength,compose_mono,mono_ui_colour;
static bool mono_on;static Color mono_channel; /* pipeline.mono_in_canvas: set by lab_glow_mono */
static bool ready;
static int full_w,full_h;
/* Glow settings (visual_lab/quality.h); the values here are the original ones. */
static struct {unsigned generation;bool enabled,skip_zero,depthless,extract4,one_pass;float scale;int passes;} glow={0,true,false,false,false,false,.5f,2};
static const char *monochrome_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;"
"void main(){vec3 c=texture(texture0,fragTexCoord).rgb;float light=max(c.r,max(c.g,c.b));finalColor=vec4(light*fragColor.rgb,1.0);}";
static const char *extract_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;\n"
"void main(){vec3 c=texture(texture0,fragTexCoord).rgb;float l=max(c.r,max(c.g,c.b));"
"float k=smoothstep(.22,.8,l);finalColor=vec4(c*k,1.0);}\n";
/* For glow pictures under half size: the mean of the four half-size extract
 * values a quarter-size texel covers (each a bilinear 2x2 average of the source
 * through the same threshold), i.e. exactly the 2x2 box average of the
 * half-size extract. Sampling only the texel centre would skip three quarters
 * of the source and let the halo of thin lines flicker as they move. */
static const char *extract4_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;uniform vec2 texel;\n"
"vec3 part(vec2 at){vec3 c=texture(texture0,at).rgb;return c*smoothstep(.22,.8,max(c.r,max(c.g,c.b)));}\n"
"void main(){vec3 c=part(fragTexCoord+vec2(-texel.x,-texel.y))+part(fragTexCoord+vec2(texel.x,-texel.y))"
"+part(fragTexCoord+vec2(-texel.x,texel.y))+part(fragTexCoord+vec2(texel.x,texel.y));finalColor=vec4(c*.25,1.0);}\n";
/* The glow composite in one pass (pipeline.glow_one_pass): what the copy of the
 * scene onto the cleared canvas and the additive glow quad leave, computed in
 * the shader and written with blending off. The copy blends the scene (s) over
 * (0,0,0,1): rgb s.rgb*s.a, alpha s.a*s.a+1-s.a; the additive quad adds
 * glow*strength to rgb and strength*strength to alpha. Only the rounding
 * between the two steps is gone. */
static const char *compose_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;uniform sampler2D glowTexture;uniform float strength;\n"
"uniform vec4 mono;\n"
"void main(){vec4 s=texture(texture0,fragTexCoord);vec3 g=texture(glowTexture,fragTexCoord).rgb;\n"
"vec4 r=clamp(vec4(s.rgb*s.a+g*strength,s.a*s.a+1.0-s.a+strength*strength),0.0,1.0);\n"
/* pipeline.mono_in_canvas: the channel picture lab_color_present would make of this pixel: the composite as
 * the 8-bit canvas holds it, its largest channel times the channel colour, alpha 1. */
"if(mono.a>0.5){vec3 q=floor(r.rgb*255.0+0.5)/255.0;r=vec4(max(q.r,max(q.g,q.b))*mono.rgb,1.0);}\n"
"finalColor=r;}\n";
/* pipeline.mono_in_canvas: the canvas pass's 2D drawing (panels, buttons, text, timeline) in the channel
 * picture: each fragment's largest channel times the channel colour, blended as before into the colour
 * channels; the canvas alpha is kept (1), as lab_color_present leaves it. */
static const char *mono_ui_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;uniform vec4 colDiffuse;uniform vec3 monoColour;\n"
"void main(){vec4 c=texture(texture0,fragTexCoord)*colDiffuse*fragColor;finalColor=vec4(max(c.r,max(c.g,c.b))*monoColour,c.a);}\n";
static const char *blur_fs=
"#version 330\n"
"in vec2 fragTexCoord;in vec4 fragColor;out vec4 finalColor;uniform sampler2D texture0;uniform vec2 direction;\n"
"void main(){vec3 c=texture(texture0,fragTexCoord).rgb*.227027;"
"c+=texture(texture0,fragTexCoord+direction*1.384615).rgb*.316216;"
"c+=texture(texture0,fragTexCoord-direction*1.384615).rgb*.316216;"
"c+=texture(texture0,fragTexCoord+direction*3.230769).rgb*.070270;"
"c+=texture(texture0,fragTexCoord-direction*3.230769).rgb*.070270;"
"finalColor=vec4(c,1.0);}\n";
static void texture(Texture2D t,int w,int h,Color c){
    DrawTexturePro(t,(Rectangle){0,0,t.width,-t.height},(Rectangle){0,0,w,h},(Vector2){0,0},0,c);
}
/* LoadRenderTexture always adds a depth buffer. A tile-based GPU clears it and
 * writes it back to memory on every pass, although nothing 2D ever reads it. */
RenderTexture2D lab_color_target(int width,int height){
    RenderTexture2D target={0};
    target.id=rlLoadFramebuffer();
    if(!target.id)return target;
    rlEnableFramebuffer(target.id);
    target.texture=(Texture2D){rlLoadTexture(NULL,width,height,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,1),width,height,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    rlFramebufferAttach(target.id,target.texture.id,RL_ATTACHMENT_COLOR_CHANNEL0,RL_ATTACHMENT_TEXTURE2D,0);
    bool complete=rlFramebufferComplete(target.id);
    rlDisableFramebuffer();
    if(!complete){UnloadRenderTexture(target);target=(RenderTexture2D){0};}
    return target;
}
static bool glow_targets(void){
    if(a.id)UnloadRenderTexture(a);if(b.id)UnloadRenderTexture(b);
    int w=(int)(full_w*glow.scale+.5f),h=(int)(full_h*glow.scale+.5f);
    a=glow.depthless?lab_color_target(w,h):LoadRenderTexture(w,h);b=glow.depthless?lab_color_target(w,h):LoadRenderTexture(w,h);
    if(!a.id||!b.id)return false;
    SetTextureFilter(a.texture,TEXTURE_FILTER_BILINEAR);SetTextureFilter(b.texture,TEXTURE_FILTER_BILINEAR);return true;
}
static void glow_settings(void){
    if(glow.generation==lab_quality_generation())return;
    glow.generation=lab_quality_generation();
    glow.enabled=lab_quality("pipeline.glow",1)>.5f;
    glow.skip_zero=lab_quality("pipeline.glow_skip_zero",0)>.5f;
    glow.extract4=lab_quality("pipeline.glow_extract4",0)>.5f;
    glow.one_pass=lab_quality("pipeline.glow_one_pass",0)>.5f;
    glow.passes=(int)lab_quality("pipeline.glow_passes",2);
    if(glow.passes<0)glow.passes=0;if(glow.passes>4)glow.passes=4;
    float scale=lab_quality("pipeline.glow_scale",.5f);if(!(scale>=.1f))scale=.1f;if(scale>1)scale=1;
    bool depthless=lab_quality("pipeline.depthless_targets",0)>.5f;
    if(scale==glow.scale&&depthless==glow.depthless&&a.id)return;
    glow.scale=scale;glow.depthless=depthless;
    bool shaders=extract.id!=rlGetShaderIdDefault()&&blur.id!=rlGetShaderIdDefault()&&monochrome.id!=rlGetShaderIdDefault();
    ready=glow_targets()&&shaders;
}
bool lab_glow_init(int w,int h){
    full_w=w;full_h=h;
    extract=LoadShaderFromMemory(NULL,extract_fs);blur=LoadShaderFromMemory(NULL,blur_fs);monochrome=LoadShaderFromMemory(NULL,monochrome_fs);
    extract4=LoadShaderFromMemory(NULL,extract4_fs);texel_location=GetShaderLocation(extract4,"texel");
    compose=LoadShaderFromMemory(NULL,compose_fs);compose_glow=GetShaderLocation(compose,"glowTexture");compose_strength=GetShaderLocation(compose,"strength");
    compose_mono=GetShaderLocation(compose,"mono");
    mono_ui=LoadShaderFromMemory(NULL,mono_ui_fs);mono_ui_colour=GetShaderLocation(mono_ui,"monoColour");
    direction_location=GetShaderLocation(blur,"direction");
    glow_settings();return ready;
}
/* pipeline.glow_discard_depth (original 0; scenes_b), only with the platform's pipeline.discard_depth:
 * the destination (the canvas, which has depth for the scene route) has its depth cleared by this pass
 * and never read, so it need not be stored at the end of the pass nor loaded by the canvas pass after it. */
static bool discard_destination_depth(RenderTexture2D destination){
    static int on=-1;
    if(on<0)on=lab_quality("pipeline.discard_depth",0)>.5f&&lab_quality("pipeline.glow_discard_depth",0)>.5f;
    return on&&destination.depth.id;
}
void lab_glow_present(RenderTexture2D source,RenderTexture2D destination,float strength){
    glow_settings();
    /* A strength under 1/255 reaches the additive pass as alpha 0 and adds nothing. */
    bool lit=ready&&glow.enabled&&!(glow.skip_zero&&Fade(WHITE,strength).a==0);
    if(lit){
        /* Under half size the four-tap extract (pipeline.glow_extract4, original 0). */
        bool four=glow.scale<.49f&&glow.extract4&&extract4.id!=rlGetShaderIdDefault();
        if(four){float texel[2]={1.0f/full_w,1.0f/full_h};SetShaderValue(extract4,texel_location,texel,SHADER_UNIFORM_VEC2);}
        BeginTextureMode(a);ClearBackground(BLACK);BeginShaderMode(four?extract4:extract);texture(source.texture,a.texture.width,a.texture.height,WHITE);EndShaderMode();EndTextureMode();
        /* The blur radius is fixed on the screen: the original half-size targets set it in their own texels. */
        float texel_w=full_w*.5f,texel_h=full_h*.5f;
        for(int pass=0;pass<glow.passes;pass++){
            float horizontal[2]={(1.3f+pass*1.7f)/texel_w,0},vertical[2]={0,(1.3f+pass*1.7f)/texel_h};
            SetShaderValue(blur,direction_location,horizontal,SHADER_UNIFORM_VEC2);
            BeginTextureMode(b);ClearBackground(BLACK);BeginShaderMode(blur);texture(a.texture,b.texture.width,b.texture.height,WHITE);EndShaderMode();EndTextureMode();
            SetShaderValue(blur,direction_location,vertical,SHADER_UNIFORM_VEC2);
            BeginTextureMode(a);ClearBackground(BLACK);BeginShaderMode(blur);texture(b.texture,a.texture.width,a.texture.height,WHITE);EndShaderMode();EndTextureMode();
        }
    }
    /* The additive quad's alpha is that of Fade(WHITE,strength): strength in 8 bits. */
    float quantized=Fade(WHITE,strength).a/255.0f;
    /* pipeline.mono_in_canvas: the channel picture is made here, with or without a glow (strength 0 adds nothing). */
    bool mono=mono_on&&lab_glow_can_mono();
    if(mono&&!lit)quantized=0;
    if(mono||(lit&&glow.one_pass&&compose.id!=rlGetShaderIdDefault()&&compose_glow>=0)){
        float channel[4]={mono_channel.r/255.0f,mono_channel.g/255.0f,mono_channel.b/255.0f,mono?1.0f:0.0f};
        BeginTextureMode(destination);ClearBackground(BLACK);rlDisableColorBlend();BeginShaderMode(compose);
        SetShaderValueTexture(compose,compose_glow,a.texture);SetShaderValue(compose,compose_strength,&quantized,SHADER_UNIFORM_FLOAT);
        if(compose_mono>=0)SetShaderValue(compose,compose_mono,channel,SHADER_UNIFORM_VEC4);
        texture(source.texture,destination.texture.width,destination.texture.height,WHITE);
        EndShaderMode();rlEnableColorBlend();
        if(discard_destination_depth(destination))lab_display_discard_depth();
        EndTextureMode();
        return;
    }
    BeginTextureMode(destination);ClearBackground(BLACK);texture(source.texture,destination.texture.width,destination.texture.height,WHITE);
    if(lit){BeginBlendMode(BLEND_ADDITIVE);texture(a.texture,destination.texture.width,destination.texture.height,Fade(WHITE,strength));EndBlendMode();}
    if(discard_destination_depth(destination))lab_display_discard_depth();
    EndTextureMode();
}
bool lab_glow_can_mono(void){
    return ready&&compose.id&&compose.id!=rlGetShaderIdDefault()&&compose_glow>=0&&compose_mono>=0&&mono_ui.id&&mono_ui.id!=rlGetShaderIdDefault()&&mono_ui_colour>=0;
}
void lab_glow_mono(const Color *channel){mono_on=channel!=NULL;if(channel)mono_channel=*channel;}
void lab_mono_ui_begin(Color channel){
    float colour[3]={channel.r/255.0f,channel.g/255.0f,channel.b/255.0f};
    BeginShaderMode(mono_ui);SetShaderValue(mono_ui,mono_ui_colour,colour,SHADER_UNIFORM_VEC3);
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA,RL_ONE_MINUS_SRC_ALPHA,RL_ZERO,RL_ONE,RL_FUNC_ADD,RL_FUNC_ADD);BeginBlendMode(BLEND_CUSTOM_SEPARATE);
}
void lab_mono_ui_end(void){EndBlendMode();EndShaderMode();}
void lab_color_present(RenderTexture2D source,RenderTexture2D destination,Color channel){
    BeginTextureMode(destination);ClearBackground(BLACK);BeginShaderMode(monochrome);
    texture(source.texture,destination.texture.width,destination.texture.height,channel);
    EndShaderMode();EndTextureMode();
}
void lab_glow_close(void){
    if(a.id)UnloadRenderTexture(a);if(b.id)UnloadRenderTexture(b);a=b=(RenderTexture2D){0};
    if(extract.id&&extract.id!=rlGetShaderIdDefault())UnloadShader(extract);
    if(monochrome.id&&monochrome.id!=rlGetShaderIdDefault())UnloadShader(monochrome);
    if(blur.id&&blur.id!=rlGetShaderIdDefault())UnloadShader(blur);
    if(extract4.id&&extract4.id!=rlGetShaderIdDefault())UnloadShader(extract4);
    if(compose.id&&compose.id!=rlGetShaderIdDefault())UnloadShader(compose);
    if(mono_ui.id&&mono_ui.id!=rlGetShaderIdDefault())UnloadShader(mono_ui);ready=false;
}

/* On-device proof that the direct-to-display program (no X) sends the Pi 5's
 * CRT adapter board exactly the bytes the X desktop sent it.
 *
 *   make colour_check        (Linux; runs offscreen on the GPU's render node,
 *                             so it needs neither the display nor X)
 *
 * Until now, on the Pi 5:
 *   the program drew its canvas (RGBA8, translucent drawing leaves alpha < 1)
 *   over black into its X window (blending: colour times alpha), or, with
 *   pipeline.direct_window, drew straight into the window and multiplied the
 *   window by its own alpha; the desktop compositor (patched picom,
 *   demo/pi5/desktop/picom-dac.patch of the earlier demo) then packed every
 *   8-bit colour into the RGB888 bus: RGB666 in the low 18 bits.
 * Now: visual_lab/display.c's final pass reads the canvas and does both, colour
 * times alpha in the shader and the packing, in one pass (dac_encode.h).
 *
 * Checked here, on the GPU that shows the picture:
 *   A  every (colour, alpha) pair, per channel: the blend unit's product (both
 *      X routes) then picom's packing, against the program's shader.
 *   B  every 8-bit RGB colour (2^24): picom's packing against the program's
 *      shader against the bit arithmetic on the CPU (visual_lab/dac_encode.h).
 * Exit status 0 only if everything is identical. It also lists the GL
 * extensions that matter for the frame pipeline (framebuffer fetch). */
#define _GNU_SOURCE
#define EGL_NO_X11
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/glcorearb.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../visual_lab/dac_encode.h"

static void die(const char *message){fprintf(stderr,"colour_check: %s\n",message);exit(2);}

static GLuint compile(GLenum kind,const char *source){
    GLuint shader=glCreateShader(kind);glShaderSource(shader,1,&source,NULL);glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048];glGetShaderInfoLog(shader,sizeof(log),NULL,log);fprintf(stderr,"%s\n%s\n",source,log);die("shader did not compile");}
    return shader;
}
static GLuint program(const char *fragment){
    /* One triangle covering the viewport; fragTexCoord is (x+0.5)/w at pixel x, a texel centre. */
    static const char *vertex="#version 330\nout vec2 fragTexCoord;\n"
        "void main(){vec2 p=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*2.0;fragTexCoord=p;gl_Position=vec4(p*2.0-1.0,0.0,1.0);}\n";
    GLuint p=glCreateProgram();glAttachShader(p,compile(GL_VERTEX_SHADER,vertex));glAttachShader(p,compile(GL_FRAGMENT_SHADER,fragment));
    glLinkProgram(p);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok)die("program did not link");return p;
}
static GLuint texture(int w,int h,const unsigned char *pixels){
    GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    return t;
}
static GLuint target(GLuint tex){
    GLuint f;glGenFramebuffers(1,&f);glBindFramebuffer(GL_FRAMEBUFFER,f);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
    if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)die("render target incomplete");
    return f;
}
static void draw(GLuint prog,GLuint source,int w,int h){
    glUseProgram(prog);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,source);
    GLint loc=glGetUniformLocation(prog,"texture0");if(loc>=0)glUniform1i(loc,0);
    loc=glGetUniformLocation(prog,"tex");if(loc>=0)glUniform1i(loc,0);
    glViewport(0,0,w,h);glDrawArrays(GL_TRIANGLES,0,3);
}
static unsigned char *read_back(GLuint fbo,int w,int h){
    unsigned char *p=malloc((size_t)w*h*4);if(!p)die("out of memory");
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);glPixelStorei(GL_PACK_ALIGNMENT,1);glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,p);return p;
}
static int dac_version=LAB_DAC_FLOAT;
static GLuint dac_program(float repack,float pack_alpha){
    char source[4096];lab_dac_shader_source_ex(source,sizeof(source),false,dac_version);GLuint p=program(source);glUseProgram(p);
    glUniform1f(glGetUniformLocation(p,"reverseBits"),0);glUniform1f(glGetUniformLocation(p,"repackBits"),repack);
    glUniform1f(glGetUniformLocation(p,"packAlpha"),pack_alpha);return p;
}
/* demo/pi5/desktop/picom-dac.patch, dummy_frag, the encoding branch, verbatim
 * apart from its texture coordinate (picom's is in pixels, as gl_FragCoord here). */
static const char *picom_fragment="#version 330\nuniform sampler2D tex;\nout vec4 o;\nvoid main(){\n"
    "  vec4 c = texelFetch(tex, ivec2(gl_FragCoord.xy), 0);\n"
    "  vec3 n = floor(floor(clamp(c.rgb, 0.0, 1.0)*255.0 + 0.5)/4.0);\n"
    "  vec3 carrier = vec3(floor(n.r/16.0), mod(n.r,16.0)*16.0 + floor(n.g/4.0),\n"
    "                     mod(n.g,4.0)*64.0 + n.b);\n"
    "  c = vec4(carrier/255.0, 1.0);\n  o = c;\n}\n";
static const char *copy_fragment="#version 330\nuniform sampler2D texture0;\nin vec2 fragTexCoord;\nout vec4 o;\n"
    "void main(){o=texture(texture0,fragTexCoord);}\n";
static const char *white_fragment="#version 330\nout vec4 o;\nvoid main(){o=vec4(1.0);}\n";
static const char *colour_fragment="#version 330\nuniform vec4 colour;\nout vec4 o;\nvoid main(){o=colour;}\n";

static long differ(const unsigned char *a,const unsigned char *b,long pixels,bool rgb_only,const char *what){
    long count=0;
    for(long i=0;i<pixels;i++)for(int c=0;c<(rgb_only?3:4);c++)if(a[i*4+c]!=b[i*4+c]){
        if(count<5)fprintf(stderr,"  %s: pixel %ld channel %d: %d against %d\n",what,i,c,a[i*4+c],b[i*4+c]);
        count++;break;
    }
    return count;
}

int main(void){
    const char *node=getenv("COLOUR_CHECK_NODE");int fd=open(node&&*node?node:"/dev/dri/renderD128",O_RDWR);
    if(fd<0)die("cannot open the GPU render node");
    struct gbm_device *gbm=gbm_create_device(fd);if(!gbm)die("no GBM device");
    PFNEGLGETPLATFORMDISPLAYEXTPROC get_display=(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDisplay dpy=get_display?get_display(EGL_PLATFORM_GBM_KHR,gbm,NULL):eglGetDisplay((EGLNativeDisplayType)gbm);
    EGLint major,minor;if(!eglInitialize(dpy,&major,&minor))die("eglInitialize failed");
    if(!eglBindAPI(EGL_OPENGL_API))die("no desktop OpenGL through EGL");
    EGLint config_attributes[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_NONE},count=0;EGLConfig config=0;
    eglChooseConfig(dpy,config_attributes,&config,1,&count);
    EGLint context_attributes[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,EGL_NONE};
    EGLContext context=eglCreateContext(dpy,count?config:(EGLConfig)0,EGL_NO_CONTEXT,context_attributes);
    if(context==EGL_NO_CONTEXT)die("no OpenGL 3.3 core context (run with MESA_GL_VERSION_OVERRIDE=3.3)");
    if(!eglMakeCurrent(dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,context))die("surfaceless context refused");
    printf("GL: %s / %s / %s\n",glGetString(GL_VENDOR),glGetString(GL_RENDERER),glGetString(GL_VERSION));
    GLint extensions=0;glGetIntegerv(GL_NUM_EXTENSIONS,&extensions);printf("GL extensions of interest:");
    for(int i=0;i<extensions;i++){const char *e=(const char*)glGetStringi(GL_EXTENSIONS,i);
        if(strstr(e,"fetch")||strstr(e,"barrier")||strstr(e,"invalidate")||strstr(e,"framebuffer_no_attachments"))printf(" %s",e);}
    printf("\n");
    GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);glDisable(GL_DITHER);glDisable(GL_FRAMEBUFFER_SRGB);
    GLuint copy=program(copy_fragment),white=program(white_fragment),picom=program(picom_fragment);
    int failures=0;
    static const char *const version_names[3]={"float reference","integer","Pi 5 built-in"};
    for(dac_version=LAB_DAC_FLOAT;dac_version<=LAB_DAC_PI5;dac_version++){
    printf("== final pass version: %s\n",version_names[dac_version]);
    GLuint dac_alpha=dac_program(1,1),dac_plain=dac_program(1,0);

    /* A: every colour value against every alpha, in each channel. */
    enum{N=256};unsigned char *canvas=malloc(N*N*4);if(!canvas)die("out of memory");
    for(int y=0;y<N;y++)for(int x=0;x<N;x++){unsigned char *p=canvas+(y*N+x)*4;p[0]=(unsigned char)x;p[1]=(unsigned char)(x*167+13);p[2]=(unsigned char)(x*91+200);p[3]=(unsigned char)y;}
    GLuint canvas_tex=texture(N,N,canvas);
    GLuint window_tex=texture(N,N,NULL),window=target(window_tex);  /* X, canvas route: canvas over black */
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);glEnable(GL_BLEND);glBlendEquation(GL_FUNC_ADD);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    draw(copy,canvas_tex,N,N);glDisable(GL_BLEND);
    GLuint direct_tex=texture(N,N,NULL),direct=target(direct_tex);  /* X, direct route: window times its own alpha */
    draw(copy,canvas_tex,N,N);glEnable(GL_BLEND);glBlendFunc(GL_ZERO,GL_DST_ALPHA);draw(white,0,N,N);glDisable(GL_BLEND);
    GLuint packed_tex=texture(N,N,NULL),packed=target(packed_tex);draw(picom,window_tex,N,N);
    GLuint packed_direct_tex=texture(N,N,NULL),packed_direct=target(packed_direct_tex);draw(picom,direct_tex,N,N);
    GLuint ours_tex=texture(N,N,NULL),ours=target(ours_tex);draw(dac_alpha,canvas_tex,N,N);
    unsigned char *w=read_back(window,N,N),*d=read_back(direct,N,N),*px=read_back(packed,N,N),*pd=read_back(packed_direct,N,N),*po=read_back(ours,N,N);
    long exact_product=0,measured_rule=0;
    for(int i=0;i<N*N;i++)for(int c=0;c<3;c++){int v=canvas[i*4+c],a=canvas[i*4+3];
        if(w[i*4+c]!=(v*a+127)/255)exact_product++;
        if(w[i*4+c]!=((v*a*257+32768)>>16))measured_rule++;}
    const char *dump=getenv("COLOUR_CHECK_DUMP"); /* the canvas and the blend unit's result, raw RGBA, for study */
    if(dump&&*dump){FILE *f=fopen(dump,"wb");if(f){fwrite(canvas,1,N*N*4,f);fwrite(w,1,N*N*4,f);fclose(f);}}
    long a1=differ(w,d,N*N,true,"blend: over black / times own alpha");
    long a2=differ(px,po,N*N,true,"X canvas route / this program");
    long a3=differ(pd,po,N*N,true,"X direct route / this program");
    printf("A  65536 (colour, alpha) pairs x 3 channels:\n"
           "   blend unit product = colour*alpha/255 rounded: %s (%ld channel values differ)\n"
           "   blend unit product = (colour*alpha*257 + 32768) >> 16: %s (%ld differ; dac_encode.h relies on it)\n"
           "   canvas over black = canvas times its own alpha: %ld pixels differ\n"
           "   X canvas route then picom packing vs this program: %ld pixels differ\n"
           "   X direct route then picom packing vs this program: %ld pixels differ\n",
           exact_product?"NO":"yes",exact_product,measured_rule?"NO":"yes",measured_rule,a1,a2,a3);
    failures+=a2!=0||a3!=0;

    /* C: the scene drawn straight into the canvas (pipeline.scene_in_canvas). Until now
     * the scene was drawn into its own target, cleared to the scene's background,
     * and that target was then blended over the canvas's background (bg). Now the
     * scene is drawn in place and bg is blended under it afterwards with the
     * factors (1 - destination alpha, destination alpha): the same two products.
     * Every (colour, alpha) pair, all four channels, both backgrounds in use. */
    GLuint colour=program(colour_fragment);long c_total=0;
    const unsigned char backgrounds[2][3]={{4,13,11},{0,0,0}};
    for(int k=0;k<2;k++){
        const unsigned char *bg=backgrounds[k];
        GLuint old_tex=texture(N,N,NULL),old_fbo=target(old_tex);
        glClearColor(bg[0]/255.f,bg[1]/255.f,bg[2]/255.f,1);glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);draw(copy,canvas_tex,N,N);glDisable(GL_BLEND);
        GLuint new_tex=texture(N,N,NULL),new_fbo=target(new_tex);
        draw(copy,canvas_tex,N,N);
        glUseProgram(colour);glUniform4f(glGetUniformLocation(colour,"colour"),bg[0]/255.f,bg[1]/255.f,bg[2]/255.f,1);
        glEnable(GL_BLEND);glBlendFunc(GL_ONE_MINUS_DST_ALPHA,GL_DST_ALPHA);draw(colour,0,N,N);glDisable(GL_BLEND);
        unsigned char *o=read_back(old_fbo,N,N),*n=read_back(new_fbo,N,N);
        c_total+=differ(o,n,N*N,false,"scene over bg / bg under scene");
        free(o);free(n);
    }
    printf("C  scene over the background, drawn in place and blended under (2 backgrounds x 65536 pairs):\n"
           "   %ld pixels differ (all four channels)\n",c_total);
    failures+=c_total!=0;

    /* B: every 8-bit RGB colour, opaque. */
    enum{S=4096};unsigned char *all=malloc((size_t)S*S*4);if(!all)die("out of memory");
    for(long i=0;i<(long)S*S;i++){all[i*4]=(unsigned char)(i>>16);all[i*4+1]=(unsigned char)(i>>8);all[i*4+2]=(unsigned char)i;all[i*4+3]=255;}
    GLuint all_tex=texture(S,S,all);
    GLuint b1_tex=texture(S,S,NULL),b1=target(b1_tex);draw(picom,all_tex,S,S);
    GLuint b2_tex=texture(S,S,NULL),b2=target(b2_tex);draw(dac_alpha,all_tex,S,S);
    GLuint b3_tex=texture(S,S,NULL),b3=target(b3_tex);draw(dac_plain,all_tex,S,S);
    unsigned char *r1=read_back(b1,S,S),*r2=read_back(b2,S,S),*r3=read_back(b3,S,S),*cpu=malloc((size_t)S*S*4);if(!cpu)die("out of memory");
    for(long i=0;i<(long)S*S;i++){lab_dac_pack_rgb888(all+i*4,cpu+i*4);cpu[i*4+3]=255;}
    long b12=differ(r1,r2,(long)S*S,false,"picom / program (alpha on)");
    long b13=differ(r1,r3,(long)S*S,false,"picom / program (alpha off)");
    long b1c=differ(r1,cpu,(long)S*S,false,"picom / bit arithmetic");
    printf("B  16777216 RGB colours:\n"
           "   picom packing vs this program's shader: %ld differ (alpha step on), %ld (off)\n"
           "   picom packing vs RGB666 in the low 18 bits on the CPU: %ld differ\n",b12,b13,b1c);
    failures+=b12!=0||b13!=0||b1c!=0;
    free(r1);free(r2);free(r3);free(cpu);free(all);free(w);free(d);free(px);free(pd);free(po);free(canvas);
    }
    printf("%s\n",failures?"COLOUR CHECK FAILED":"COLOUR CHECK PASSED: identical bytes on the bus");
    return failures?1:0;
}

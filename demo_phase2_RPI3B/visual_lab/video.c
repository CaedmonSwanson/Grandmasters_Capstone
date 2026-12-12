/* Video playback inside our own frame: see video.h. */
#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "video.h"
#include "rlgl.h"
#if defined(__APPLE__)
/* A Mac has no ffmpeg: its own AVFoundation decodes the file in this process
 * (video_avf.h) and hands the reader thread the same frames ffmpeg's pipe does. */
#include "video_avf.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
#define RING 6      /* decoded frames held ahead of the display */
#define SETS 3      /* texture sets: the one being filled is never one a frame still in the GPU may draw */

typedef struct { Texture2D y,u,v; } PlaneSet;
struct LabVideo {
    char path[1024],decoder[32],name[32];
    pthread_mutex_t lock;pthread_cond_t space;
    /* probe */
    pthread_t probe_thread;bool probe_started,probe_done,probe_ok;LabVideoInfo info;
    /* decoding */
    pid_t child;int fd;pthread_t reader;bool reader_started,stopping,eof,failed;
    size_t frame_bytes;int width,height;
    unsigned char *slot[RING];long index[RING];int head,count;
    long next_index,first_index,end_index;
    /* display */
    PlaneSet set[SETS];int current;bool textures;
    Shader shader;int loc_u,loc_v;bool shader_ready;
    long shown;bool have_frame;
    LabVideoStats stats;double stats_since;
#if defined(__APPLE__)
    LabAvfSource *avf;           /* the probed file (probe thread), kept for every part played */
    volatile int avf_cancel;     /* lab_video_stop: the reader thread stops between two frames */
    bool avf_failed;char avf_error[256];
#endif
};

static double now_seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
#if !defined(__APPLE__)
static bool hardware(const LabVideo *v){return !strcmp(v->decoder,"v4l2m2m");}
#endif

/* ---- child processes -------------------------------------------------------
 * The pipe is close-on-exec, and on Linux every other descriptor is closed in
 * the child, so a decoder never holds a socket, a display device or another
 * decoder's pipe open. */
#if !defined(__APPLE__)
static bool make_pipe(int fds[2]){
#if defined(__linux__)
    return pipe2(fds,O_CLOEXEC)==0;
#else
    if(pipe(fds))return false;
    fcntl(fds[0],F_SETFD,FD_CLOEXEC);fcntl(fds[1],F_SETFD,FD_CLOEXEC);return true;
#endif
}
static pid_t spawn_reading(char *const argv[],int *out_fd,const char *errors){
    int fds[2];if(!make_pipe(fds))return -1;
    posix_spawn_file_actions_t actions;posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions,STDIN_FILENO,"/dev/null",O_RDONLY,0);
    posix_spawn_file_actions_adddup2(&actions,fds[1],STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions,STDERR_FILENO,errors?errors:"/dev/null",O_WRONLY|O_CREAT|O_TRUNC,0644);
#if defined(__GLIBC__)&&(__GLIBC__>2||(__GLIBC__==2&&__GLIBC_MINOR__>=34))
    posix_spawn_file_actions_addclosefrom_np(&actions,3);
#endif
    pid_t pid=-1;int rc=posix_spawnp(&pid,argv[0],&actions,NULL,argv,environ);
    posix_spawn_file_actions_destroy(&actions);close(fds[1]);
    if(rc){close(fds[0]);errno=rc;return -1;}
    *out_fd=fds[0];return pid;
}
#endif
static void reap(pid_t pid){int status;while(waitpid(pid,&status,0)<0&&errno==EINTR){}}

/* ---- probe ------------------------------------------------------------------ */
#if defined(__APPLE__)
static void *probe_main(void *arg){
    LabVideo *v=arg;
    LabAvfInfo found={0};char why[256]="";
    LabAvfSource *source=lab_avf_open(v->path,&found,why,sizeof(why));
    LabVideoInfo info={0};
    if(source){
        info.width=found.width;info.height=found.height;info.duration=found.duration;
        info.fps=found.fps>1&&found.fps<241?found.fps:30;
        snprintf(info.codec,sizeof(info.codec),"%s",found.codec);snprintf(info.pix_fmt,sizeof(info.pix_fmt),"%s",found.pix_fmt);
    }
    bool ok=source&&info.width>0&&info.height>0&&info.width<=8192&&info.height<=8192&&info.duration>0;
    if(!ok&&source){lab_avf_close(source);source=NULL;}
    pthread_mutex_lock(&v->lock);v->avf=source;v->info=info;v->probe_ok=ok;v->probe_done=true;pthread_mutex_unlock(&v->lock);
    printf("Video %s: %s%s %dx%d %s %.3f fps %.3f s (%s, AVFoundation)%s%s\n",v->name,ok?"":"NOT USABLE ",v->path,info.width,info.height,
        info.pix_fmt,info.fps,info.duration,info.codec[0]?info.codec:"-",why[0]?": ":"",why);
    fflush(stdout);
    return NULL;
}
#else
static double fraction(const char *text){
    double a=0,b=1;if(sscanf(text,"%lf/%lf",&a,&b)==2&&b>0)return a/b;
    return atof(text);
}
static void *probe_main(void *arg){
    LabVideo *v=arg;
    char *argv[]={"ffprobe","-v","error","-select_streams","v:0",
        "-show_entries","stream=codec_name,width,height,pix_fmt,r_frame_rate,avg_frame_rate:format=duration",
        "-of","default=noprint_wrappers=1",v->path,NULL};
    int fd=-1;pid_t pid=spawn_reading(argv,&fd,NULL);
    LabVideoInfo info={0};char text[4096];size_t n=0;
    if(pid>0){
        for(;;){
            char scratch[512];char *to=n+1<sizeof(text)?text+n:scratch;size_t room=n+1<sizeof(text)?sizeof(text)-1-n:sizeof(scratch);
            ssize_t k=read(fd,to,room);
            if(k<0&&errno==EINTR)continue;
            if(k<=0)break;
            if(to==text+n)n+=(size_t)k;
        }
        close(fd);reap(pid);
    }
    text[n]=0;double r_rate=0,avg_rate=0;
    for(char *line=strtok(text,"\n");line;line=strtok(NULL,"\n")){
        char *eq=strchr(line,'=');if(!eq)continue;*eq=0;const char *value=eq+1;
        if(!strcmp(line,"width"))info.width=atoi(value);
        else if(!strcmp(line,"height"))info.height=atoi(value);
        else if(!strcmp(line,"codec_name"))snprintf(info.codec,sizeof(info.codec),"%s",value);
        else if(!strcmp(line,"pix_fmt"))snprintf(info.pix_fmt,sizeof(info.pix_fmt),"%s",value);
        else if(!strcmp(line,"r_frame_rate"))r_rate=fraction(value);
        else if(!strcmp(line,"avg_frame_rate"))avg_rate=fraction(value);
        else if(!strcmp(line,"duration")&&strcmp(value,"N/A"))info.duration=atof(value);
    }
    info.fps=r_rate>1&&r_rate<241?r_rate:avg_rate>1&&avg_rate<241?avg_rate:30;
    bool ok=info.width>0&&info.height>0&&info.width<=8192&&info.height<=8192&&info.duration>0;
    pthread_mutex_lock(&v->lock);v->info=info;v->probe_ok=ok;v->probe_done=true;pthread_mutex_unlock(&v->lock);
    printf("Video %s: %s%s %dx%d %s %.3f fps %.3f s\n",v->name,ok?"":"NOT USABLE ",v->path,info.width,info.height,info.pix_fmt,info.fps,info.duration);
    fflush(stdout);
    return NULL;
}
#endif

LabVideo *lab_video_create(const char *path,const char *decoder,const char *name){
    LabVideo *v=calloc(1,sizeof(*v));if(!v)return NULL;
    snprintf(v->path,sizeof(v->path),"%s",path?path:"");snprintf(v->name,sizeof(v->name),"%s",name?name:"video");
    snprintf(v->decoder,sizeof(v->decoder),"%s",decoder&&!strcmp(decoder,"v4l2m2m")?"v4l2m2m":"software");
    pthread_mutex_init(&v->lock,NULL);pthread_cond_init(&v->space,NULL);
    v->child=-1;v->fd=-1;v->shown=-1;v->stats_since=now_seconds();
    if(!pthread_create(&v->probe_thread,NULL,probe_main,v))v->probe_started=true;
    else{v->probe_done=true;v->probe_ok=false;}
    return v;
}
bool lab_video_info(LabVideo *v,LabVideoInfo *info){
    if(!v)return false;
    pthread_mutex_lock(&v->lock);bool ok=v->probe_done&&v->probe_ok;if(ok&&info)*info=v->info;pthread_mutex_unlock(&v->lock);
    return ok;
}
bool lab_video_probe_failed(LabVideo *v){
    if(!v)return true;
    pthread_mutex_lock(&v->lock);bool failed=v->probe_done&&!v->probe_ok;pthread_mutex_unlock(&v->lock);
    return failed;
}

/* ---- decoding -------------------------------------------------------------- */
#if defined(__APPLE__)
/* The Mac's reader thread decodes the frames itself (AVFoundation) where the
 * Pis' reads them from ffmpeg's pipe: the same ring, the same frame numbers. */
static void *reader_main(void *arg){
    LabVideo *v=arg;char why[256]="";
    LabAvfReader *reader=lab_avf_start(v->avf,v->first_index,v->end_index,why,sizeof(why));
    if(!reader){
        pthread_mutex_lock(&v->lock);v->avf_failed=true;snprintf(v->avf_error,sizeof(v->avf_error),"%s",why);v->eof=true;pthread_mutex_unlock(&v->lock);
        return NULL;
    }
    for(;;){
        pthread_mutex_lock(&v->lock);
        double idle=now_seconds();bool waited=false;
        while(!v->stopping&&v->count==RING){pthread_cond_wait(&v->space,&v->lock);waited=true;}
        if(waited)v->stats.reader_idle+=now_seconds()-idle;
        if(v->stopping){pthread_mutex_unlock(&v->lock);break;}
        int slot=(v->head+v->count)%RING; /* the tail slot stays the tail while the render thread takes from the head */
        pthread_mutex_unlock(&v->lock);
        double started=now_seconds();long index=-1;
        int got=v->avf_cancel?0:lab_avf_next(reader,v->slot[slot],&index,&v->avf_cancel,why,sizeof(why));
        pthread_mutex_lock(&v->lock);
        v->stats.reader_wait+=now_seconds()-started;
        if(got!=1||v->stopping){
            if(got<0&&!v->stopping){v->avf_failed=true;snprintf(v->avf_error,sizeof(v->avf_error),"%s",why);}
            v->eof=true;pthread_mutex_unlock(&v->lock);break;
        }
        v->index[slot]=index;v->next_index=index+1;v->count++;v->stats.decoded++;
        pthread_mutex_unlock(&v->lock);
    }
    lab_avf_finish(reader);
    return NULL;
}
#else
static void *reader_main(void *arg){
    LabVideo *v=arg;
    for(;;){
        pthread_mutex_lock(&v->lock);
        double idle=now_seconds();bool waited=false;
        while(!v->stopping&&v->count==RING){pthread_cond_wait(&v->space,&v->lock);waited=true;}
        if(waited)v->stats.reader_idle+=now_seconds()-idle;
        if(v->stopping){pthread_mutex_unlock(&v->lock);break;}
        /* The tail slot stays the tail while the render thread takes from the head. */
        int slot=(v->head+v->count)%RING;long index=v->next_index;
        pthread_mutex_unlock(&v->lock);
        double started=now_seconds();size_t got=0;
        while(got<v->frame_bytes){
            ssize_t n=read(v->fd,v->slot[slot]+got,v->frame_bytes-got);
            if(n>0)got+=(size_t)n;
            else if(n<0&&errno==EINTR)continue;
            else break;
        }
        pthread_mutex_lock(&v->lock);
        v->stats.reader_wait+=now_seconds()-started;
        if(got<v->frame_bytes||v->stopping){v->eof=true;pthread_mutex_unlock(&v->lock);break;}
        v->index[slot]=index;v->next_index++;v->count++;v->stats.decoded++;
        pthread_mutex_unlock(&v->lock);
    }
    return NULL;
}
#endif
void lab_video_stop(LabVideo *v){
    if(!v)return;
    if(v->child>0)kill(v->child,SIGKILL); /* nothing to save; its pipe then ends the reader's read */
#if defined(__APPLE__)
    v->avf_cancel=1; /* the Mac's decoding thread stops before its next frame */
#endif
    pthread_mutex_lock(&v->lock);v->stopping=true;pthread_cond_broadcast(&v->space);pthread_mutex_unlock(&v->lock);
    if(v->reader_started){pthread_join(v->reader,NULL);v->reader_started=false;}
    if(v->fd>=0){close(v->fd);v->fd=-1;}
    if(v->child>0){reap(v->child);v->child=-1;}
    v->failed=false;
#if defined(__APPLE__)
    v->avf_cancel=0;v->avf_failed=false;v->avf_error[0]=0;
#endif
    pthread_mutex_lock(&v->lock);v->head=v->count=0;v->eof=false;v->stopping=false;pthread_mutex_unlock(&v->lock);
}
/* Render thread, after the decoder's output has ended: a clean exit means the
 * part (or the file) is over; a crash, a kill or a decoder error is a failure,
 * which lab_video_lag then reports as lag so that the caller restarts it. */
#if defined(__APPLE__)
static void collect(LabVideo *v,long last){
    /* The Mac's decoder is a thread of this process: reader_main noted any failure. */
    pthread_mutex_lock(&v->lock);bool failed=v->avf_failed;char why[256];snprintf(why,sizeof(why),"%s",v->avf_error);pthread_mutex_unlock(&v->lock);
    if(failed&&!v->failed){v->failed=true;printf("Video %s: the decoder failed (%s) after frame %ld\n",v->name,why[0]?why:"AVFoundation",last);fflush(stdout);}
}
#else
static void collect(LabVideo *v,long last){
    if(v->child<=0)return;
    int status;if(waitpid(v->child,&status,WNOHANG)!=v->child)return; /* still exiting */
    v->child=-1;v->failed=!WIFEXITED(status)||WEXITSTATUS(status)!=0;
    if(v->failed){
        printf("Video %s: the decoder failed (%s %d) after frame %ld\n",v->name,WIFEXITED(status)?"exit status":"signal",
            WIFEXITED(status)?WEXITSTATUS(status):WTERMSIG(status),last);fflush(stdout);
    }
}
#endif
bool lab_video_running(LabVideo *v){return v&&v->reader_started;}
bool lab_video_play(LabVideo *v,double start,double end){
    if(!v)return false;
    lab_video_stop(v);
    LabVideoInfo info;if(!lab_video_info(v,&info))return false;
    if(start<0)start=0;
    if(end>info.duration||end<=0)end=info.duration;
    if(end<=start)return false;
    int w=info.width,h=info.height,cw=(w+1)/2,ch=(h+1)/2;
    size_t bytes=(size_t)w*h+(size_t)cw*ch*2;
    if(bytes!=v->frame_bytes||w!=v->width||h!=v->height){
        for(int i=0;i<RING;i++){free(v->slot[i]);v->slot[i]=malloc(bytes);if(!v->slot[i]){v->frame_bytes=0;return false;}}
        v->frame_bytes=bytes;v->width=w;v->height=h;
    }
#if defined(__APPLE__)
    /* The reader thread opens the decoder (a few ms) so that this call never waits. */
    pthread_mutex_lock(&v->lock);
    v->head=v->count=0;v->eof=false;v->stopping=false;v->shown=-1;v->have_frame=false;
    v->first_index=v->next_index=(long)ceil(start*info.fps-1e-3);v->end_index=(long)ceil(end*info.fps-1e-3);
    pthread_mutex_unlock(&v->lock);
    if(pthread_create(&v->reader,NULL,reader_main,v)){lab_video_stop(v);return false;}
    v->reader_started=true;
    printf("Video %s: decoding %.3f-%.3f s (frames %ld-%ld) with AVFoundation (VideoToolbox)\n",v->name,start,end,v->first_index,v->end_index-1);
    fflush(stdout);
    return true;
#else
    char ss[32],tt[32],errors[96];
    snprintf(ss,sizeof(ss),"%.3f",start);snprintf(tt,sizeof(tt),"%.3f",end-start);
    snprintf(errors,sizeof(errors),"/tmp/ece453-video-%s.log",v->name);
    /* -ss before -i seeks accurately: the first frame out is the first at or
     * after start. Raw frames have no timestamps: the file is constant 30 fps,
     * so frame n of the output is frame first_index + n of the file. */
    char *argv[48];int a=0;
    argv[a++]="ffmpeg";argv[a++]="-hide_banner";argv[a++]="-nostdin";argv[a++]="-loglevel";argv[a++]="error";
    if(hardware(v)){argv[a++]="-c:v";argv[a++]="h264_v4l2m2m";}
    argv[a++]="-ss";argv[a++]=ss;argv[a++]="-i";argv[a++]=v->path;argv[a++]="-t";argv[a++]=tt;
    argv[a++]="-map";argv[a++]="0:v:0";argv[a++]="-an";argv[a++]="-sn";argv[a++]="-dn";
    argv[a++]="-fps_mode";argv[a++]="passthrough";
    /* yuv420p: also the Pi 3B+ hardware decoder's own output (asking it for
     * NV12 made ffmpeg convert: 82 instead of 110 frames a second). */
    argv[a++]="-pix_fmt";argv[a++]="yuv420p";argv[a++]="-f";argv[a++]="rawvideo";argv[a++]="pipe:1";argv[a]=NULL;
    int fd=-1;pid_t pid=spawn_reading(argv,&fd,errors);
    if(pid<0){printf("Video %s: cannot start ffmpeg: %s\n",v->name,strerror(errno));fflush(stdout);return false;}
#if defined(F_SETPIPE_SZ)
    fcntl(fd,F_SETPIPE_SZ,1<<20); /* fewer, larger reads */
#endif
    pthread_mutex_lock(&v->lock);
    v->child=pid;v->fd=fd;v->head=v->count=0;v->eof=false;v->stopping=false;v->shown=-1;v->have_frame=false;
    v->first_index=v->next_index=(long)ceil(start*info.fps-1e-3);v->end_index=(long)ceil(end*info.fps-1e-3);
    pthread_mutex_unlock(&v->lock);
    if(pthread_create(&v->reader,NULL,reader_main,v)){lab_video_stop(v);return false;}
    v->reader_started=true;
    printf("Video %s: decoding %.3f-%.3f s (frames %ld-%ld) with %s\n",v->name,start,end,v->first_index,v->end_index-1,hardware(v)?"h264_v4l2m2m":"ffmpeg's software decoder");
    fflush(stdout);
    return true;
#endif
}
double lab_video_lag(LabVideo *v,double t){
    if(!v||!v->reader_started)return 0;
    LabVideoInfo info;if(!lab_video_info(v,&info))return 0;
    long due=(long)floor(t*info.fps+1e-3);
    pthread_mutex_lock(&v->lock);
    long oldest=v->count?v->index[v->head]:v->next_index,newest=v->count?v->index[(v->head+v->count-1)%RING]:v->next_index-1;
    bool eof=v->eof;long end=v->end_index,last=v->next_index-1;
    pthread_mutex_unlock(&v->lock);
    /* Earlier than anything it can still deliver. A step back of a few frames
     * (the secondary's estimate of the master clock is refined now and then)
     * keeps the frame on screen instead. */
    if(due<v->first_index||(due<oldest&&due<v->shown-(long)(info.fps*.5)))return -1;
    if(due>=end)return 0;
    /* Its output ended: finished, or failed part way (then it is behind like
     * a slow decoder, and is restarted instead of freezing the picture). */
    if(eof){collect(v,last);if(!v->failed)return 0;}
    if(v->shown>newest)newest=v->shown;
    return due>newest?(due-newest)/info.fps:0;
}

/* ---- display --------------------------------------------------------------- */
static const char *yuv_shader(void){
    /* BT.709, limited range: Y 16-235, Cb/Cr 16-240 (scaled 255/219 and 255/224). */
    static char source[2048];int version=rlGetVersion();
    bool gl21=version==RL_OPENGL_21,es2=version==RL_OPENGL_ES_20;
    snprintf(source,sizeof(source),
        "%s\n%s%s vec2 fragTexCoord;\n%s\n"
        "uniform sampler2D texture0;\nuniform sampler2D planeU;\nuniform sampler2D planeV;\n"
        "void main(){\n"
        "  float y=1.164383*(%s(texture0,fragTexCoord).r-0.062745);\n"
        "  float cb=%s(planeU,fragTexCoord).r-0.501961,cr=%s(planeV,fragTexCoord).r-0.501961;\n"
        "  %s=vec4(y+1.792741*cr,y-0.213249*cb-0.532909*cr,y+2.112402*cb,1.0);\n"
        "}\n",
        es2?"#version 100":gl21?"#version 120":"#version 330",es2?"precision mediump float;\n":"",gl21||es2?"varying":"in",
        gl21||es2?"":"out vec4 finalColor;",gl21||es2?"texture2D":"texture",
        gl21||es2?"texture2D":"texture",gl21||es2?"texture2D":"texture",gl21||es2?"gl_FragColor":"finalColor");
    return source;
}
static Texture2D plane(int w,int h,int format){
    Texture2D t={rlLoadTexture(NULL,w,h,format,1),w,h,1,format};
    if(t.id){SetTextureFilter(t,TEXTURE_FILTER_BILINEAR);SetTextureWrap(t,TEXTURE_WRAP_CLAMP);}
    return t;
}
static void free_textures(LabVideo *v){
    for(int s=0;s<SETS;s++){
        if(v->set[s].y.id)rlUnloadTexture(v->set[s].y.id);if(v->set[s].u.id)rlUnloadTexture(v->set[s].u.id);if(v->set[s].v.id)rlUnloadTexture(v->set[s].v.id);
        v->set[s]=(PlaneSet){0};
    }
    v->textures=false;v->have_frame=false;
}
static bool ensure_display(LabVideo *v){
    if(!v->frame_bytes)return false;
    if(v->textures&&(v->set[0].y.width!=v->width||v->set[0].y.height!=v->height))free_textures(v);
    if(!v->textures){
        int cw=(v->width+1)/2,ch=(v->height+1)/2;
        for(int s=0;s<SETS;s++){
            v->set[s].y=plane(v->width,v->height,PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
            v->set[s].u=plane(cw,ch,PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);v->set[s].v=plane(cw,ch,PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
            if(!v->set[s].y.id||!v->set[s].u.id||!v->set[s].v.id){free_textures(v);return false;}
        }
        v->textures=true;
    }
    if(!v->shader_ready){
        Shader shader=LoadShaderFromMemory(NULL,yuv_shader());
        if(!shader.id||shader.id==rlGetShaderIdDefault()){printf("Video %s: the colour conversion shader was rejected\n",v->name);fflush(stdout);return false;}
        v->shader=shader;v->loc_u=GetShaderLocation(shader,"planeU");v->loc_v=GetShaderLocation(shader,"planeV");
        v->shader_ready=true;
    }
    return true;
}
static void upload(LabVideo *v,const unsigned char *frame){
    double started=now_seconds();
    int next=(v->current+1)%SETS;PlaneSet *p=&v->set[next];
    size_t luma=(size_t)v->width*v->height,chroma=(size_t)((v->width+1)/2)*((v->height+1)/2);
    UpdateTexture(p->y,frame);UpdateTexture(p->u,frame+luma);UpdateTexture(p->v,frame+luma+chroma);
    v->current=next;v->have_frame=true;
    double ms=(now_seconds()-started)*1000;
    v->stats.uploads++;v->stats.upload_ms_sum+=ms;if(ms>v->stats.upload_ms_max)v->stats.upload_ms_max=ms;
}
bool lab_video_update(LabVideo *v,double t){
    if(!v)return false;
    LabVideoInfo info;if(!lab_video_info(v,&info)||!v->reader_started)return v->have_frame;
    if(!ensure_display(v))return false;
    long due=(long)floor(t*info.fps+1e-3);
    if(due>=v->end_index)due=v->end_index-1;
    int pick=-1;long pick_index=-1;
    pthread_mutex_lock(&v->lock);
    /* Frames older than the newest one that is due will never be shown. */
    while(v->count>0&&v->index[v->head]<=due){
        int next=(v->head+1)%RING;
        if(v->count>1&&v->index[next]<=due){v->head=next;v->count--;v->stats.skipped++;pthread_cond_signal(&v->space);continue;}
        pick=v->head;pick_index=v->index[pick];break;
    }
    pthread_mutex_unlock(&v->lock);
    if(pick>=0){
        if(pick_index!=v->shown){upload(v,v->slot[pick]);v->shown=pick_index;v->stats.shown++;}
        /* On the texture now: the slot can be decoded into again. */
        pthread_mutex_lock(&v->lock);
        if(v->count>0&&v->head==pick){v->head=(v->head+1)%RING;v->count--;pthread_cond_signal(&v->space);}
        pthread_mutex_unlock(&v->lock);
    }
    if(v->have_frame&&v->shown<due&&due>=v->first_index){
        v->stats.late++;int behind=(int)(due-v->shown);if(behind>v->stats.behind_max)v->stats.behind_max=behind;
    }
    return v->have_frame;
}
void lab_video_draw(LabVideo *v,Rectangle dest){
    if(!v||!v->have_frame||!v->shader_ready)return;
    PlaneSet *p=&v->set[v->current];
    float scale=fminf(dest.width/v->width,dest.height/v->height),w=v->width*scale,h=v->height*scale;
    Rectangle to={dest.x+(dest.width-w)*.5f,dest.y+(dest.height-h)*.5f,w,h};
    BeginShaderMode(v->shader);
    SetShaderValueTexture(v->shader,v->loc_u,p->u);SetShaderValueTexture(v->shader,v->loc_v,p->v);
    DrawTexturePro(p->y,(Rectangle){0,0,(float)v->width,(float)v->height},to,(Vector2){0,0},0,WHITE);
    EndShaderMode();
}
void lab_video_stats(LabVideo *v,LabVideoStats *out,bool reset){
    if(!v){memset(out,0,sizeof(*out));return;}
    double now=now_seconds();
    pthread_mutex_lock(&v->lock);
    *out=v->stats;out->seconds=now-v->stats_since;
    if(reset){memset(&v->stats,0,sizeof(v->stats));v->stats_since=now;}
    pthread_mutex_unlock(&v->lock);
}
long lab_video_shown_frame(LabVideo *v){return v?v->shown:-1;}
void lab_video_destroy(LabVideo *v){
    if(!v)return;
    lab_video_stop(v);
    if(v->probe_started)pthread_join(v->probe_thread,NULL);
#if defined(__APPLE__)
    lab_avf_close(v->avf);v->avf=NULL;
#endif
    free_textures(v);if(v->shader_ready)UnloadShader(v->shader);
    for(int i=0;i<RING;i++)free(v->slot[i]);
    pthread_mutex_destroy(&v->lock);pthread_cond_destroy(&v->space);free(v);
}

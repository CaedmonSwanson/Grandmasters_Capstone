/* The show's interlude: schedule (master) and drawing (both displays). See show.h. */
#include "show.h"
#include "../video.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pwd.h>
#include <time.h>
#include <unistd.h>

static const char *const TITLE_FORMAT="Color Test %d/%d";
static const char *const TITLE_LINES[2]={
    "Really just an excuse to finally edit some of this footage",
    "Shoutout Thomas Scoles for always being down for these epics"};
static const char *const TITLE_FONT="visual_lab/assets/fonts/LiberationSans-Regular.ttf";

/* ---- settings -------------------------------------------------------------- */
static void expand_home(char *out,size_t size,const char *path){
    const char *home=getenv("HOME");
    if(!home||!*home){struct passwd *user=getpwuid(getuid());home=user?user->pw_dir:NULL;} /* a service may start without HOME */
    if(path[0]=='~'&&path[1]=='/'&&home)snprintf(out,size,"%s%s",home,path+1);
    else snprintf(out,size,"%s",path);
}
void lab_show_config_defaults(LabShowConfig *c,bool primary){
    memset(c,0,sizeof(*c));
    expand_home(c->video,sizeof(c->video),primary?"~/Desktop/phase2_media/capstone_1600x1200.mp4":"~/Desktop/phase2_media/capstone_1024x768.mp4");
    /* Pi 3B+, 600 frames of its 1024x768 file: ffmpeg's software decoder 51 fps
     * on three cores (58 ms of CPU a frame), the hardware decoder 110 fps
     * (28 ms of CPU a frame, mostly copying out of its buffers). */
    snprintf(c->decoder,sizeof(c->decoder),"%s",primary?"software":"v4l2m2m");
    c->loops=2;c->black_seconds=1;c->title_seconds=8;c->cut_seconds=260;c->prefetch_seconds=6;c->join_seconds=2;
}
bool lab_show_config_load(LabShowConfig *c,const char *path){
    FILE *f=fopen(path,"r");if(!f)return false;
    char line[1200];
    while(fgets(line,sizeof(line),f)){
        char key[64],value[1100];
        if(line[0]=='#'||line[0]==';'||sscanf(line," %63[^= \t] = %1099[^\r\n]",key,value)!=2)continue;
        size_t n=strlen(value);while(n&&(value[n-1]==' '||value[n-1]=='\t'))value[--n]=0;
        double number=atof(value);
        if(!strcmp(key,"show_video"))expand_home(c->video,sizeof(c->video),value);
        else if(!strcmp(key,"show_decoder"))snprintf(c->decoder,sizeof(c->decoder),"%s",value);
        else if(!strcmp(key,"show_loops")&&number>=1&&number<=1000)c->loops=(int)number;
        else if(!strcmp(key,"show_black_seconds")&&number>=0&&number<=60)c->black_seconds=number;
        else if(!strcmp(key,"show_title_seconds")&&number>=0&&number<=600)c->title_seconds=number;
        else if(!strcmp(key,"show_cut_seconds")&&number>0)c->cut_seconds=number;
        else if(!strcmp(key,"show_prefetch_seconds")&&number>=0&&number<=60)c->prefetch_seconds=number;
        else if(!strcmp(key,"show_join_seconds")&&number>=0&&number<=10)c->join_seconds=number;
    }
    fclose(f);return true;
}

/* ---- the interlude's timeline ---------------------------------------------- */
double lab_show_length(const LinkShow *s){return s->black_seconds+s->title_seconds+fmax(0,s->video_end-s->video_start);}
int lab_show_stage(const LinkShow *s,double t){
    if(!s->active)return LAB_SHOW_NONE;
    if(t<s->black_seconds)return LAB_SHOW_BLACK;
    if(t<s->black_seconds+s->title_seconds)return LAB_SHOW_TITLE;
    if(t<lab_show_length(s))return LAB_SHOW_VIDEO;
    return LAB_SHOW_DONE;
}
double lab_show_video_time(const LinkShow *s,double t){
    double v=s->video_start+(t-s->black_seconds-s->title_seconds);
    return v<s->video_start?s->video_start:v>s->video_end?s->video_end:v;
}
const char *lab_show_stage_name(int stage){
    return stage==LAB_SHOW_BLACK?"black":stage==LAB_SHOW_TITLE?"title":stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE?"video":"none";
}

/* ---- master ------------------------------------------------------------------ */
/* Which part comes next survives a restart of the program (crash, service
 * restart) but not a reboot: from power-on the show begins with part 1. */
static const char *const NEXT_PART_FILE="/dev/shm/ece453-show-next-part";
void lab_show_master_init(LabShowMaster *m,const LabShowConfig *c,bool enabled,bool persist){
    memset(m,0,sizeof(*m));m->config=*c;m->enabled=enabled;m->persist=enabled&&persist;m->next_segment=1;
    /* Interludes are numbered from a different start by every run of the
     * master, so a display never takes a restarted master's first interlude
     * for the one it was already playing. */
    m->state.epoch=((uint32_t)time(NULL)<<8)^((uint32_t)getpid()<<20);
    FILE *f=m->persist?fopen(NEXT_PART_FILE,"r"):NULL;int part=0;
    if(f){if(fscanf(f,"%d",&part)==1&&(part==1||part==2))m->next_segment=part;fclose(f);}
}
bool lab_show_master_due(const LabShowMaster *m){return m->enabled&&!m->state.active&&m->loops_done+1>=m->config.loops;}
bool lab_show_master_loop_done(LabShowMaster *m){
    if(!m->enabled||m->state.active)return false;
    if(++m->loops_done<m->config.loops)return false;
    m->loops_done=0;return true;
}
void lab_show_master_begin(LabShowMaster *m,uint64_t now_us,double video_seconds){
    LinkShow *s=&m->state;uint32_t epoch=s->epoch+1;
    memset(s,0,sizeof(*s));m->resume_after_seek=false;
    s->active=1;s->segment=(uint8_t)m->next_segment;s->segments=2;s->epoch=epoch?epoch:1;
    s->base_us=now_us;s->base_seconds=0;s->rate=1;
    s->black_seconds=m->config.black_seconds;s->title_seconds=m->config.title_seconds;
    double cut=fmin(m->config.cut_seconds,video_seconds);
    if(video_seconds<=0)s->video_start=s->video_end=0; /* no file: the title alone */
    else if(s->segment==1){s->video_start=0;s->video_end=cut;}
    else{s->video_start=cut;s->video_end=video_seconds;}
    snprintf(s->title,sizeof(s->title),TITLE_FORMAT,s->segment,s->segments);
    snprintf(s->line1,sizeof(s->line1),"%s",TITLE_LINES[0]);snprintf(s->line2,sizeof(s->line2),"%s",TITLE_LINES[1]);
    printf("Show: interlude %u, %s, video %.3f-%.3f s\n",s->epoch,s->title,s->video_start,s->video_end);fflush(stdout);
}
bool lab_show_master_active(const LabShowMaster *m){return m->state.active!=0;}
double lab_show_master_time(const LabShowMaster *m,uint64_t now_us){return link_show_time(&m->state,now_us);}
void lab_show_master_pause(LabShowMaster *m,bool paused,uint64_t now_us){
    LinkShow *s=&m->state;if(!s->active)return;
    m->resume_after_seek=false; /* a pause or resume replaces a seek's own wait */
    if(paused&&s->rate>0){s->base_seconds=link_show_time(s,now_us);s->base_us=now_us;s->rate=0;}
    else if(!paused&&s->rate<=0){s->base_us=now_us;s->rate=1;}
}
/* While a seek waits for the decoder the clock stands still, but the show is not paused. */
bool lab_show_master_paused(const LabShowMaster *m){return m->state.active&&m->state.rate<=0&&!m->resume_after_seek;}
void lab_show_master_skip(LabShowMaster *m,uint64_t now_us){
    LinkShow *s=&m->state;if(!s->active)return;
    double t=link_show_time(s,now_us),title_end=s->black_seconds+s->title_seconds;
    s->base_seconds=t<title_end?title_end:lab_show_length(s);s->base_us=now_us;
}
#define SEEK_WAIT_US 4000000u
void lab_show_master_seek(LabShowMaster *m,double seconds,uint64_t now_us){
    LinkShow *s=&m->state;if(!s->active||!isfinite(seconds))return;
    double last=fmax(0,lab_show_length(s)-.25),t=seconds<0?0:seconds>last?last:seconds;
    bool playing=s->rate>0||m->resume_after_seek;
    uint32_t epoch=s->epoch+1;s->epoch=epoch?epoch:1;
    s->base_seconds=t;s->base_us=now_us;s->rate=0;
    m->resume_after_seek=playing;m->seek_us=now_us;
    printf("Show: seek to %.2f s of interlude %u (video %.2f s)%s\n",t,s->epoch,lab_show_video_time(s,t),playing?"":", paused");fflush(stdout);
}
void lab_show_master_buffered(LabShowMaster *m,bool ready,uint64_t now_us){
    if(!m->resume_after_seek||!m->state.active)return;
    if(ready||(now_us>=m->seek_us&&now_us-m->seek_us>=SEEK_WAIT_US)){m->resume_after_seek=false;m->state.base_us=now_us;m->state.rate=1;}
}
bool lab_show_master_seeking(const LabShowMaster *m){return m->state.active&&m->resume_after_seek;}
double lab_show_restart_from(const LinkShow *s,double t,double join_seconds,double fps){
    if(lab_show_stage(s,t)!=LAB_SHOW_VIDEO)return s->video_start;
    double vt=lab_show_video_time(s,t);
    if(!(s->rate>0)&&fps>0){double f=floor(vt*fps+1e-3)/fps;return f<s->video_start?s->video_start:f;}
    return fmin(vt+join_seconds,s->video_end-.001);
}
void lab_show_master_end(LabShowMaster *m){
    if(!m->state.active)return;
    printf("Show: interlude %u over\n",m->state.epoch);fflush(stdout);
    m->state.active=0;m->next_segment=m->next_segment==1?2:1;m->loops_done=0;m->resume_after_seek=false;
    FILE *f=m->persist?fopen(NEXT_PART_FILE,"w"):NULL;if(f){fprintf(f,"%d\n",m->next_segment);fclose(f);}
}

/* ---- both displays ------------------------------------------------------------ */
struct LabShowView {
    LabShowConfig config;char name[16];int width,height;
    LabVideo *video;
    Font big,small;bool fonts;
    uint32_t epoch;bool decoding;double grace_until;int segment;unsigned restarts;double decoding_end;
    double vt;int stage;
    unsigned captured;char capture_path[600];
    double stop_at;   /* the decoder of a finished interlude is stopped a moment later, not in the frame that cuts away */
    FILE *frame_log;long logged_frame;
};
static float fitted(Font f,const char *text,float size,float width){
    Vector2 m=MeasureTextEx(f,text,size,0);return m.x>width?size*width/m.x:size;
}
/* The fonts are rasterised at exactly the size they are drawn: "Color Test"
 * as large as fits (22 % of the height, 90 % of the width), the two lines a
 * little smaller, one size for both. */
static void load_fonts(LabShowView *v){
    if(!FileExists(TITLE_FONT)){printf("Show: no %s; the title uses the built-in font\n",TITLE_FONT);return;}
    char title[64];snprintf(title,sizeof(title),TITLE_FORMAT,2,2);
    Font probe=LoadFontEx(TITLE_FONT,100,NULL,0);if(!probe.glyphCount)return;
    float w=v->width*.9f;
    float big=fitted(probe,title,v->height*.22f,w);
    float small=v->height*.043f;
    for(int i=0;i<2;i++)small=fminf(small,fitted(probe,TITLE_LINES[i],v->height*.043f,w));
    UnloadFont(probe);
    int codepoints[96],count=0;for(int c=32;c<127;c++)codepoints[count++]=c;
    v->big=LoadFontEx(TITLE_FONT,(int)floorf(big),codepoints,count);
    v->small=LoadFontEx(TITLE_FONT,(int)floorf(small),codepoints,count);
    v->fonts=v->big.glyphCount>0&&v->small.glyphCount>0;
    if(v->fonts){SetTextureFilter(v->big.texture,TEXTURE_FILTER_BILINEAR);SetTextureFilter(v->small.texture,TEXTURE_FILTER_BILINEAR);}
    printf("Show: title fonts %d and %d px\n",v->big.baseSize,v->small.baseSize);fflush(stdout);
}
LabShowView *lab_show_view_create(const LabShowConfig *c,int width,int height,const char *name){
    LabShowView *v=calloc(1,sizeof(*v));if(!v)return NULL;
    v->config=*c;v->width=width;v->height=height;snprintf(v->name,sizeof(v->name),"%s",name);
    load_fonts(v);
    v->video=lab_video_create(c->video,c->decoder,name);
    const char *log=getenv("LAB_SHOW_FRAME_LOG");v->logged_frame=-1;
    if(log&&*log&&(v->frame_log=fopen(log,"w")))setvbuf(v->frame_log,NULL,_IOLBF,0);
    return v;
}
double lab_show_view_video_seconds(LabShowView *v){LabVideoInfo info;return v&&lab_video_info(v->video,&info)?info.duration:0;}
bool lab_show_view_ready(LabShowView *v,const LinkShow *s){
    if(!v||!s->active||s->video_end<=s->video_start)return true;   /* no video: nothing to wait for */
    if(v->epoch!=s->epoch)return false;                              /* its next update restarts the decoder there */
    if(v->stage!=LAB_SHOW_VIDEO||!v->decoding)return true;           /* black or title, or no decoder */
    return lab_video_shown_frame(v->video)>=0;                       /* the restarted decoder has a frame up */
}
static void report(LabShowView *v){
    LabVideoStats s;lab_video_stats(v->video,&s,true);
    printf("Show: video part %d on the %s display: %u frames decoded, %u shown, %u skipped, %u late refreshes (worst %d frames behind), %u restarts; "
           "decoder busy %.0f%% of the time, ahead (ring full) %.0f%%; texture upload %.2f ms mean, %.2f ms worst\n",
        v->segment,v->name,s.decoded,s.shown,s.skipped,s.late,s.behind_max,v->restarts,
        s.seconds>0?100*s.reader_wait/s.seconds:0,s.seconds>0?100*s.reader_idle/s.seconds:0,
        s.uploads?s.upload_ms_sum/s.uploads:0,s.upload_ms_max);
    fflush(stdout);
}
int lab_show_view_update(LabShowView *v,const LinkShow *s,uint64_t master_now_us){
    if(!v)return LAB_SHOW_NONE;
    if(!s->active){
        /* Stopping ffmpeg (kill, join, reap a process with a large address space)
         * takes milliseconds: not in the frame of the cut into the next turn. */
        if(v->decoding){
            double now=GetTime();
            if(!v->stop_at)v->stop_at=now+1;
            else if(now>=v->stop_at){report(v);v->restarts=0;lab_video_stop(v->video);v->decoding=false;v->stop_at=0;}
        }
        v->stage=LAB_SHOW_NONE;return LAB_SHOW_NONE;
    }
    v->stop_at=0;
    double t=link_show_time(s,master_now_us),vt=lab_show_video_time(s,t);
    int stage=lab_show_stage(s,t);
    /* The master ends the interlude on time. Still "active" well after that
     * means it is gone (no STATE): back to this display's own view. */
    if(stage==LAB_SHOW_DONE&&t>lab_show_length(s)+2){
        if(v->decoding){report(v);v->restarts=0;lab_video_stop(v->video);v->decoding=false;}
        v->stage=LAB_SHOW_NONE;return LAB_SHOW_NONE;
    }
    if(s->video_end>s->video_start){
        double now=GetTime();
        bool fresh=v->epoch!=s->epoch||!v->decoding||v->segment!=s->segment||v->decoding_end!=s->video_end;
        /* Normally started during the title, so the first frame is waiting
         * when the video begins. Joining mid-video starts a little ahead. */
        double lag=fresh?0:stage==LAB_SHOW_VIDEO&&now>v->grace_until?lab_video_lag(v->video,vt):0;
        if(fresh||lag<0||lag>2){
            if(v->decoding&&v->epoch!=s->epoch){report(v);v->restarts=0;}
            /* Paused (also while a seek waits for this frame): start at the frame due now. */
            LabVideoInfo info;double fps=lab_video_info(v->video,&info)?info.fps:0;
            double from=lab_show_restart_from(s,t,v->config.join_seconds,fps);
            if(fresh){LabVideoStats discard;lab_video_stats(v->video,&discard,true);} /* figures per part */
            if(lab_video_play(v->video,from,s->video_end)){
                if(!fresh){v->restarts++;printf("Show: %s display restarted the video at %.2f s (it was %.2f s behind)\n",v->name,from,lag);}
                else if(stage==LAB_SHOW_VIDEO){printf("Show: %s display joined the video at %.2f s\n",v->name,from);}
                /* The grace covers the lead: until `from` is due, the lag check
                 * would call the new decoder "behind nothing" and restart it. */
                v->decoding=true;v->epoch=s->epoch;v->segment=s->segment;v->decoding_end=s->video_end;v->grace_until=now+fmax(3,from-vt+1);
            }else if(fresh){v->epoch=s->epoch;v->decoding=false;} /* no file or no ffmpeg: the title and black */
        }
        if(stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE)lab_video_update(v->video,vt);
        /* LAB_SHOW_FRAME_LOG=FILE: "master_clock_us frame" whenever the frame on
         * screen changes, to compare the two displays afterwards. */
        long shown=lab_video_shown_frame(v->video);
        if(v->frame_log&&shown!=v->logged_frame&&(stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE)){
            fprintf(v->frame_log,"%llu %ld\n",(unsigned long long)master_now_us,shown);v->logged_frame=shown;
        }
    }
    v->vt=vt;v->stage=stage;return stage;
}
static void centered(Font f,const char *text,float size,float y,int width){
    float w=width*.9f,s=fitted(f,text,size,w);
    Vector2 m=MeasureTextEx(f,text,s,0);
    DrawTextEx(f,text,(Vector2){floorf((width-m.x)*.5f),floorf(y+(size-s)*.5f)},s,0,WHITE);
}
void lab_show_view_draw(LabShowView *v,const LinkShow *s,int stage,int width,int height){
    if(!v)return;
    if(stage==LAB_SHOW_TITLE){
        Font big=v->fonts?v->big:GetFontDefault(),small=v->fonts?v->small:GetFontDefault();
        float bs=v->fonts?(float)big.baseSize:height*.12f,ss=v->fonts?(float)small.baseSize:height*.03f;
        float gap1=height*.07f,gap2=ss*.7f,total=bs+gap1+ss+gap2+ss,y=floorf((height-total)*.5f);
        centered(big,s->title,bs,y,width);y+=bs+gap1;
        centered(small,s->line1,ss,y,width);y+=ss+gap2;
        centered(small,s->line2,ss,y,width);
    }else if(stage==LAB_SHOW_VIDEO||stage==LAB_SHOW_DONE)lab_video_draw(v->video,(Rectangle){0,0,(float)width,(float)height});
}
const char *lab_show_view_capture(LabShowView *v,const LinkShow *s,int stage,uint64_t master_now_us){
    const char *prefix=getenv("LAB_SHOW_CAPTURE");
    if(!v||!prefix||!*prefix||(stage!=LAB_SHOW_TITLE&&stage!=LAB_SHOW_VIDEO))return NULL;
    unsigned bit=stage==LAB_SHOW_TITLE?1:2;if(v->captured&bit)return NULL;
    double t=link_show_time(s,master_now_us),into=stage==LAB_SHOW_TITLE?t-s->black_seconds:t-s->black_seconds-s->title_seconds;
    if(into<1.5)return NULL;
    v->captured|=bit;snprintf(v->capture_path,sizeof(v->capture_path),"%s_%s.png",prefix,stage==LAB_SHOW_TITLE?"title":"video");
    printf("Show: capture of the %s at %.3f s of the interlude (video %.3f s, frame %ld) -> %s\n",lab_show_stage_name(stage),t,v->vt,lab_video_shown_frame(v->video),v->capture_path);
    fflush(stdout);return v->capture_path;
}
void lab_show_view_note(LabShowView *v,char *out,size_t size){
    if(!v||v->stage==LAB_SHOW_NONE){if(size)out[0]=0;return;}
    LabVideoStats s;lab_video_stats(v->video,&s,false);
    snprintf(out,size," show=%s video_time=%.2f video_frame=%ld video_shown=%u video_skipped=%u video_late=%u video_behind_max=%d video_upload_max_ms=%.2f",
        lab_show_stage_name(v->stage),v->vt,lab_video_shown_frame(v->video),s.shown,s.skipped,s.late,s.behind_max,s.upload_ms_max);
}
void lab_show_view_destroy(LabShowView *v){
    if(!v)return;
    if(v->decoding)report(v);
    lab_video_destroy(v->video);if(v->frame_log)fclose(v->frame_log);
    if(v->fonts){UnloadFont(v->big);UnloadFont(v->small);}
    free(v);
}

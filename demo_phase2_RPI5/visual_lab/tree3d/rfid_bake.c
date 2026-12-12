/* Reader for the precomputed RFID field. See rfid_bake.h. */
#include "rfid_bake.h"
#include "rfid_physics.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct RfbFile {
    RfbHeader header;
    char path[512];
    int fd;
    uint8_t *data;          /* the whole file; the render thread reads it only once `state` says ready */
    pthread_t thread;bool thread_started;
    pthread_mutex_t lock;pthread_cond_t changed;
    atomic_int state;       /* 0 loading, 1 ready, 2 failed */
    atomic_bool cancel;
    double load_seconds;
};

static double seconds_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static uint64_t mix(uint64_t hash,const char *text){for(;*text;text++){hash^=(unsigned char)*text;hash*=1099511628211ull;}return hash;}

uint64_t rfb_fingerprint(void){
    /* The physics inputs, then every display rule the bake applies on the
     * live view's behalf. The numbers are compile-time constants of this header,
     * so they are identical on the machine that bakes and the one that plays. */
    const float low[3]=RFV_BOX_LOW,high[3]=RFV_BOX_HIGH;char text[256];
    uint64_t hash=rfp_fingerprint();
    snprintf(text,sizeof(text),"format%d display%d box%.9g,%.9g,%.9g,%.9g,%.9g,%.9g span%.9g slope%.9g lines%d,%d,%.9g arrows%d section%d,%d,%d",
        RFB_VERSION,RFV_DISPLAY_REVISION,low[0],low[1],low[2],high[0],high[1],high[2],(double)RFV_LOG_SPAN,(double)RFV_GRADIENT_PER_FIELD,
        RFV_LINE_SEEDS,RFV_LINE_STEPS,RFV_LINE_STEP_M,RFB_ARROWS,RFID_SLICE_X,RFID_SLICE_Z,RFID_SLICE_ARROWS);
    hash=mix(hash,text);
    /* Computed values are rounded well inside float precision: compilers may round the last bit differently. */
    snprintf(text,sizeof(text),"ref%.5g,%.5g ease%.5g",(double)rfv_total_reference(1e-7),(double)rfv_delta_reference(1e-9),(double)rfv_ease(.3f));
    return mix(hash,text);
}

static void *load(void *argument){
    RfbFile *file=argument;double started=seconds_now();
    /* Plain reads into our own memory, not a mapping: once this thread is done
     * the render thread can never be made to wait for the SD card by a page
     * that was dropped from the cache. */
    uint64_t total=file->header.file_bytes,done=0;bool ok=true;
    while(done<total&&!atomic_load(&file->cancel)){
        size_t want=(size_t)(total-done<(4u<<20)?total-done:(4u<<20));
        ssize_t got=pread(file->fd,file->data+done,want,(off_t)done);
        if(got<=0){ok=false;break;}
        done+=(uint64_t)got;
    }
    ok=ok&&done==total;
    close(file->fd);file->fd=-1;
    file->load_seconds=seconds_now()-started;
    if(ok)printf("RF bake: %s in memory, %.1f MB in %.2f s (%.0f MB/s).\n",file->path,total/1048576.0,file->load_seconds,total/1048576.0/fmax(file->load_seconds,1e-6));
    else if(!atomic_load(&file->cancel))fprintf(stderr,"RF bake: reading %s failed after %.1f MB; the field is computed live instead.\n",file->path,done/1048576.0);
    fflush(stdout);
    pthread_mutex_lock(&file->lock);atomic_store(&file->state,ok?1:2);pthread_cond_broadcast(&file->changed);pthread_mutex_unlock(&file->lock);
    return NULL;
}

RfbFile *rfb_open(const char *path,char *reason,size_t reason_size){
#define REFUSE(...) do{snprintf(reason,reason_size,__VA_ARGS__);if(fd>=0)close(fd);return NULL;}while(0)
    int fd=open(path,O_RDONLY);
    if(fd<0)REFUSE("%s is missing",path);
    RfbHeader header;struct stat st;
    if(read(fd,&header,sizeof(header))!=(ssize_t)sizeof(header)||memcmp(header.magic,RFB_MAGIC,8))REFUSE("%s is not a field bake",path);
    if(header.version!=RFB_VERSION||header.header_bytes!=sizeof(header))REFUSE("%s has format %u, this program reads %d",path,header.version,RFB_VERSION);
    if(fstat(fd,&st)||(uint64_t)st.st_size!=header.file_bytes)REFUSE("%s is incomplete (%lld of %llu bytes)",path,(long long)st.st_size,(unsigned long long)header.file_bytes);
    uint64_t expected=rfb_fingerprint();
    if(header.fingerprint!=expected)REFUSE("%s is STALE: baked from model %016llx, this program's model is %016llx (run: make bake)",path,(unsigned long long)header.fingerprint,(unsigned long long)expected);
    if(header.encoding>RFB_LEGACY||!header.frame_count||!header.fps||!header.volume_bytes||
       header.frames_offset+(uint64_t)header.frame_count*sizeof(RfbFrame)>header.file_bytes||
       header.volumes_offset+(uint64_t)header.volume_count*header.volume_bytes>header.file_bytes||
       header.arrows_offset+(uint64_t)header.frame_count*RFB_ARROWS*sizeof(RfbArrow)>header.file_bytes||
       header.sections_offset+(uint64_t)header.section_count*sizeof(RfbSection)>header.file_bytes||
       header.line_index_offset+(uint64_t)header.line_set_count*sizeof(RfbLineSet)>header.file_bytes||
       header.line_data_offset+header.line_data_bytes>header.file_bytes)REFUSE("%s has an inconsistent table of contents",path);
    RfbFile *file=calloc(1,sizeof(*file));
    if(file)file->data=malloc((size_t)header.file_bytes);
    if(!file||!file->data){free(file);REFUSE("no memory for %s (%.0f MB)",path,header.file_bytes/1048576.0);}
#undef REFUSE
    file->header=header;file->fd=fd;snprintf(file->path,sizeof(file->path),"%s",path);
    pthread_mutex_init(&file->lock,NULL);pthread_cond_init(&file->changed,NULL);
    if(pthread_create(&file->thread,NULL,load,file)==0)file->thread_started=true;
    else load(file); /* no thread: read it here rather than lose the bake */
    return file;
}
bool rfb_ready(RfbFile *file){return file&&atomic_load(&file->state)==1;}
bool rfb_failed(RfbFile *file){return !file||atomic_load(&file->state)==2;}
double rfb_load_seconds(RfbFile *file){return file?file->load_seconds:0;}
bool rfb_wait(RfbFile *file,double seconds){
    if(!file)return false;
    struct timespec until;clock_gettime(CLOCK_REALTIME,&until);
    until.tv_sec+=(time_t)seconds;until.tv_nsec+=(long)((seconds-floor(seconds))*1e9);
    if(until.tv_nsec>=1000000000L){until.tv_sec++;until.tv_nsec-=1000000000L;}
    pthread_mutex_lock(&file->lock);
    while(!atomic_load(&file->state))if(pthread_cond_timedwait(&file->changed,&file->lock,&until))break;
    pthread_mutex_unlock(&file->lock);
    return rfb_ready(file);
}
void rfb_close(RfbFile *file){
    if(!file)return;
    atomic_store(&file->cancel,true);
    if(file->thread_started)pthread_join(file->thread,NULL);
    if(file->fd>=0)close(file->fd);
    pthread_mutex_destroy(&file->lock);pthread_cond_destroy(&file->changed);
    free(file->data);free(file);
}
const RfbHeader *rfb_header(const RfbFile *file){return &file->header;}
const RfbFrame *rfb_frame(const RfbFile *file,int index){
    if(index<0)index=0;
    if(index>=(int)file->header.frame_count)index=(int)file->header.frame_count-1;
    return (const RfbFrame*)(file->data+file->header.frames_offset)+index;
}
const void *rfb_volume(const RfbFile *file,int volume){
    if(volume<0||volume>=(int)file->header.volume_count)return NULL;
    return file->data+file->header.volumes_offset+(uint64_t)volume*file->header.volume_bytes;
}
const RfbArrow *rfb_arrows(const RfbFile *file,int frame){
    if(frame<0)frame=0;
    if(frame>=(int)file->header.frame_count)frame=(int)file->header.frame_count-1;
    return (const RfbArrow*)(file->data+file->header.arrows_offset)+(size_t)frame*RFB_ARROWS;
}
const RfbSection *rfb_section(const RfbFile *file,int frame){
    if(!file->header.section_count)return NULL;
    if(frame<0)frame=0;
    if(frame>=(int)file->header.section_count)frame=(int)file->header.section_count-1;
    return (const RfbSection*)(file->data+file->header.sections_offset)+frame;
}
const RfbLineSet *rfb_line_set(const RfbFile *file,int set,const uint8_t **data,size_t *bytes){
    if(set<0||set>=(int)file->header.line_set_count)return NULL;
    const RfbLineSet *entry=(const RfbLineSet*)(file->data+file->header.line_index_offset)+set;
    if(entry->offset>file->header.line_data_bytes)return NULL;
    *data=file->data+file->header.line_data_offset+entry->offset;*bytes=(size_t)(file->header.line_data_bytes-entry->offset);
    return entry;
}

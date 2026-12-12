#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "lab_paths.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach/mach.h>
#endif
#if defined(__linux__)
#include <sched.h>
#endif

static bool has_assets(const char *root){
    char path[PATH_MAX];struct stat st;
    return snprintf(path,sizeof(path),"%s/visual_lab/assets",root)<(int)sizeof(path)&&!stat(path,&st)&&S_ISDIR(st.st_mode);
}
static bool executable_path(const char *argv0,char out[PATH_MAX]){
#if defined(__linux__)
    ssize_t n=readlink("/proc/self/exe",out,PATH_MAX-1);
    if(n>0){out[n]=0;return true;}
#elif defined(__APPLE__)
    char raw[PATH_MAX];uint32_t size=sizeof(raw);
    if(!_NSGetExecutablePath(raw,&size)&&realpath(raw,out))return true;
#endif
    return argv0&&realpath(argv0,out);
}
bool lab_paths_enter_project(const char *argv0){
    char root[PATH_MAX];const char *override=getenv("LAB_PROJECT_ROOT");
    if(override&&*override){
        if(has_assets(override)&&!chdir(override))return true;
        fprintf(stderr,"LAB_PROJECT_ROOT=%s has no visual_lab/assets\n",override);return false;
    }
    if(executable_path(argv0,root)){
        /* <root>/build/<program>: try the program's folder, then up to two parents. */
        for(int up=0;up<3;up++){
            char *slash=strrchr(root,'/');
            if(!slash||slash==root)break;
            *slash=0;
            if(has_assets(root)){
                if(chdir(root)){perror(root);return false;}
                return true;
            }
        }
    }
    if(has_assets("."))return true; /* already started from the project root */
    fprintf(stderr,"Cannot find the project root (visual_lab/assets). Run from the project folder or set LAB_PROJECT_ROOT.\n");
    return false;
}
void lab_platform_apply_cpus(const char *variable){
#if defined(__linux__)
    const char *text=getenv(variable);
    if(!text||!*text)return;
    cpu_set_t set;CPU_ZERO(&set);int chosen=0;
    for(const char *p=text;*p;){
        char *end;long first=strtol(p,&end,10);
        if(end==p)break;
        long last=first;
        if(*end=='-'){p=end+1;last=strtol(p,&end,10);if(end==p)break;}
        for(long cpu=first;cpu<=last&&cpu<CPU_SETSIZE;cpu++)if(cpu>=0){CPU_SET((int)cpu,&set);chosen++;}
        p=*end==','?end+1:end;
        if(*end&&*end!=',')break;
    }
    if(!chosen||sched_setaffinity(0,sizeof(set),&set))fprintf(stderr,"%s=%s could not be applied; using every CPU\n",variable,text);
    else{printf("CPU affinity from %s: %s\n",variable,text);fflush(stdout);}
#else
    (void)variable;
#endif
}
unsigned lab_platform_rss_kb(void){
#if defined(__linux__)
    FILE *f=fopen("/proc/self/statm","r");unsigned long total=0,resident=0;
    if(!f)return 0;
    int got=fscanf(f,"%lu %lu",&total,&resident);fclose(f);
    return got==2?(unsigned)(resident*(unsigned long)sysconf(_SC_PAGESIZE)/1024):0;
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info;mach_msg_type_number_t count=MACH_TASK_BASIC_INFO_COUNT;
    if(task_info(mach_task_self(),MACH_TASK_BASIC_INFO,(task_info_t)&info,&count)!=KERN_SUCCESS)return 0;
    return (unsigned)(info.resident_size/1024);
#else
    return 0;
#endif
}
void *lab_read_file(const char *path,size_t limit,size_t *size){
    FILE *f=fopen(path,"rb");if(!f)return NULL;
    unsigned char *data=malloc(limit+1);size_t n=data?fread(data,1,limit+1,f):0;fclose(f);
    if(!data||n>limit){free(data);return NULL;}
    *size=n;return data;
}

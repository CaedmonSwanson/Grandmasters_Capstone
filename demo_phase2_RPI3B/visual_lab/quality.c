/* Named picture-quality settings. See quality.h. */
#include "quality.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_KNOBS 256 /* 125 names are asked for by the two programs with the talk's knobs; past the end a knob keeps its original */
typedef struct { const char *key; char name[56]; float original,value; } Knob;      /* knobs the code has asked for */
typedef struct { char name[56]; float value; } Setting;                              /* values given by the file or environment */
static Knob knobs[MAX_KNOBS];static int knob_count;
static Setting settings[MAX_KNOBS];static int setting_count;
static char file_path[512];
static bool started,preset_original,forced_original,toggled_original;
static long file_mtime=-1,file_size=-1;static double next_check;static unsigned generation=1;

static bool truth(const char *text,float *out){
    if(!strcmp(text,"on")||!strcmp(text,"yes")||!strcmp(text,"true")){*out=1;return true;}
    if(!strcmp(text,"off")||!strcmp(text,"no")||!strcmp(text,"false")){*out=0;return true;}
    char *end=NULL;float value=strtof(text,&end);if(end==text)return false;
    while(*end&&isspace((unsigned char)*end))end++;
    if(*end)return false;
    *out=value;return true;
}
static void put(const char *name,const char *text){
    if(!strcmp(name,"preset")){preset_original=!strcmp(text,"original");return;}
    float value;if(!truth(text,&value)){printf("Quality: ignoring %s = %s (not a number)\n",name,text);return;}
    for(int i=0;i<setting_count;i++)if(!strcmp(settings[i].name,name)){settings[i].value=value;return;}
    if(setting_count==MAX_KNOBS||strlen(name)>=sizeof(settings[0].name))return;
    snprintf(settings[setting_count].name,sizeof(settings[0].name),"%s",name);settings[setting_count++].value=value;
}
static void put_pair(char *pair){ /* "name = value", spaces optional */
    char *equals=strchr(pair,'=');if(!equals)return;
    *equals=0;char *name=pair,*value=equals+1;
    while(*name&&isspace((unsigned char)*name))name++;
    for(char *end=name+strlen(name);end>name&&isspace((unsigned char)end[-1]);)*--end=0;
    while(*value&&isspace((unsigned char)*value))value++;
    for(char *end=value+strlen(value);end>value&&isspace((unsigned char)end[-1]);)*--end=0;
    if(*name&&*value)put(name,value);
}
static bool use_original(void){return preset_original||forced_original||toggled_original;}
static float resolve(const Knob *knob){
    for(int i=0;i<setting_count;i++)if(!strcmp(settings[i].name,knob->name))return settings[i].value;
    return knob->original;
}
/* Re-read every source and refresh the knobs already in use. Returns the number that changed. */
static int load(void){
    setting_count=0;preset_original=false;
    FILE *f=fopen(file_path,"r");
    if(f){
        char line[256];
        while(fgets(line,sizeof(line),f)){char *comment=strchr(line,'#');if(comment)*comment=0;put_pair(line);}
        fclose(f);
    }
    const char *extra=getenv("LAB_QUALITY");
    if(extra&&*extra){
        char copy[1024];snprintf(copy,sizeof(copy),"%s",extra);
        for(char *save=NULL,*pair=strtok_r(copy,",",&save);pair;pair=strtok_r(NULL,",",&save))put_pair(pair);
    }
    const char *preset=getenv("LAB_QUALITY_PRESET");forced_original=preset&&!strcmp(preset,"original");
    int changed=0;
    for(int i=0;i<knob_count;i++){float value=resolve(&knobs[i]);if(value!=knobs[i].value){knobs[i].value=value;changed++;}}
    return changed;
}
static void remember_file(void){struct stat st;if(stat(file_path,&st)==0){file_mtime=(long)st.st_mtime;file_size=(long)st.st_size;}else file_mtime=file_size=-1;}

void lab_quality_init(const char *path){
    const char *chosen=getenv("LAB_QUALITY_FILE");
    snprintf(file_path,sizeof(file_path),"%s",chosen&&*chosen?chosen:path?path:"config/quality.conf");
    started=true;load();remember_file();
    printf("Quality settings: %s, %d value%s%s\n",file_path,setting_count,setting_count==1?"":"s",use_original()?", ORIGINAL preset (nothing tuned is applied)":"");
}
float lab_quality(const char *name,float original){
    if(!started)lab_quality_init(NULL);
    for(int i=0;i<knob_count;i++)if(knobs[i].key==name)return use_original()?knobs[i].original:knobs[i].value; /* same call site */
    for(int i=0;i<knob_count;i++)if(!strcmp(knobs[i].name,name)){knobs[i].key=name;return use_original()?knobs[i].original:knobs[i].value;}
    if(knob_count==MAX_KNOBS||strlen(name)>=sizeof(knobs[0].name))return original;
    Knob *knob=&knobs[knob_count++];knob->key=name;snprintf(knob->name,sizeof(knob->name),"%s",name);knob->original=original;knob->value=resolve(knob);
    return use_original()?knob->original:knob->value;
}
bool lab_quality_poll(double now_seconds){
    if(!started)lab_quality_init(NULL);
    if(now_seconds<next_check)return false;
    next_check=now_seconds+1.0;
    struct stat st;long mtime=-1,size=-1;if(stat(file_path,&st)==0){mtime=(long)st.st_mtime;size=(long)st.st_size;}
    if(mtime==file_mtime&&size==file_size)return false;
    bool was_original=use_original();int changed=load();remember_file();
    if(!changed&&was_original==use_original())return false;
    generation++;printf("Quality settings reloaded from %s: %d knob%s changed%s\n",file_path,changed,changed==1?"":"s",use_original()?", ORIGINAL preset":"");fflush(stdout);
    return true;
}
unsigned lab_quality_generation(void){return generation;}
void lab_quality_toggle_original(void){
    if(!started)lab_quality_init(NULL);
    toggled_original=!toggled_original;generation++;
    printf("Quality: %s\n",use_original()?"ORIGINAL values (as before optimization)":"tuned values");fflush(stdout);
}
bool lab_quality_is_original(void){return use_original();}
void lab_quality_log(void){
    printf("Quality knobs in use (%d)%s:\n",knob_count,use_original()?", ORIGINAL preset active":"");
    for(int i=0;i<knob_count;i++)printf("  %-40s %g%s (original %g)\n",knobs[i].name,use_original()?knobs[i].original:knobs[i].value,
        knobs[i].value!=knobs[i].original&&!use_original()?"  *":"",knobs[i].original);
    fflush(stdout);
}

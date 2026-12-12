#ifndef LAB_NAVIGATION_H
#define LAB_NAVIGATION_H
#include "system_timeline.h"
#include <stdbool.h>

/* A PCB selection seeks the one presentation clock. It never creates a
 * separate paused inspection timeline on the companion display. */
static inline bool lab_select_board_at(int selection,double tree_seconds,double *time,bool *paused,uint32_t *generation){
    if(selection<0||selection>=SYS_COUNT+16)return false;
    double local;
    if(selection==SYS_RFID||selection>=SYS_COUNT)*time=tree_seconds;
    else{
        local=selection==SYS_DAC?63.5:selection==SYS_CRT?113.1:lab_system_stage_begin(selection)+2.25;
        *time=tree_seconds+LAB_RFID_SECONDS+LAB_SCAN_SECONDS+local;
    }
    *paused=true;(*generation)++;return true;
}
static inline bool lab_select_board(int selection,double*time,bool*paused,uint32_t*generation){return lab_select_board_at(selection,LAB_TREE_SECONDS,time,paused,generation);}
enum { LAB_COMPANION_SCOPE=4 };
static inline int lab_companion_view(const LabSnapshot*s){
    if(s->phase==LAB_PHASE_SYSTEM&&s->phase_time>=VGA_RGB_BEGIN&&s->phase_time<VGA_SCOPE_END)return LAB_COMPANION_SCOPE;
    return s->phase;
}
#endif

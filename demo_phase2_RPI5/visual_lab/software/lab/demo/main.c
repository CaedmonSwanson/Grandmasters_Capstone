// macOS prototype first, with a fixed CRT canvas and resizable outer window
#define _XOPEN_SOURCE 700
#include "raylib.h"
#undef WHITE
#undef BLACK
#include "demo.h"
#include "crt_viewport.h"
#include "../ui.h"
#include <limits.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static bool number(const char *text, int minimum, int *value){
    char *end;
    long parsed = strtol(text,&end,10);
    if(!*text || *end || parsed < minimum || parsed > INT_MAX) return false;
    *value = (int)parsed;
    return true;
}

int main(int argc, char **argv){
    zobrist_init();
    if(argc == 3 && strcmp(argv[1],"--bot-worker") == 0) return bot_worker_main(argv[2]);
    char executable[PATH_MAX];
    if(!realpath(argv[0],executable) || !fight_project_directory(executable)) return 1;
    const char *directory = "demo";
    bool fresh = false, headless = false, paused = false;
    int seconds = 0, games = 0;
    const char *capture = NULL;
    for(int i = 1; i < argc; i++){
        if(strcmp(argv[i],"--fresh") == 0) fresh = true;
        if(strcmp(argv[i],"--state-dir") == 0 && i+1 < argc) directory = argv[++i];
    }
    Demo *demo = calloc(1,sizeof(*demo));
    if(!demo || !demo_init(demo,executable,directory,fresh)){
        fprintf(stderr,"Cannot initialize demo\n");
        free(demo);
        return 1;
    }
    FightOptions saved = demo->options;
    int saved_opponent = demo->opponent;
    for(int i = 1; i < argc; i++){
        const char *flag = argv[i];
        if(strcmp(flag,"--fresh") == 0) continue;
        if(strcmp(flag,"--headless") == 0){ headless = true; continue; }
        if(strcmp(flag,"--paused") == 0){ paused = true; continue; }
        if(strcmp(flag,"--help") == 0){
            puts("make demo ARGS=\"--bot NAME --opponent 'Stockfish 2000' --depth 30 --time-ms 2000\"\n"
                 "Options: --opponent-depth N --opponent-ms N --delay-ms N --hold-ms N\n"
                 "         --paused --fresh --state-dir PATH --headless --games N --seconds N --capture PNG");
            free(demo);
            return 0;
        }
        if(i+1 == argc){ fprintf(stderr,"Missing value for %s\n",flag); free(demo); return 1; }
        const char *value = argv[++i];
        bool valid = false;
        if(strcmp(flag,"--state-dir") == 0) valid = true;
        else if(strcmp(flag,"--capture") == 0){ capture = value; valid = true; }
        else if(strcmp(flag,"--bot") == 0){
            const BotEntry *bot = bot_find(value);
            if(bot){ demo->options.bot_index = (int)(bot-bot_entries); valid = true; }
        }
        else if(strcmp(flag,"--opponent") == 0){
            for(int j = 0; j < demo->catalog.opponent_count; j++){
                if(strcmp(value,demo->catalog.opponents[j].name) == 0){ demo->opponent = j; valid = true; }
            }
        }
        else if(strcmp(flag,"--depth") == 0) valid = number(value,1,&demo->options.depth);
        else if(strcmp(flag,"--time-ms") == 0) valid = number(value,0,&demo->options.bot_ms);
        else if(strcmp(flag,"--opponent-depth") == 0){
            int depth;
            valid = number(value,1,&depth);
            if(valid) for(int j = 0; j < FIGHT_MAX_OPPONENTS; j++) demo->options.opponent_depth[j] = depth;
        }
        else if(strcmp(flag,"--opponent-ms") == 0){
            int ms;
            valid = number(value,0,&ms);
            if(valid){
                demo->options.opponent_ms = ms > 0 ? ms : 10;
                for(int j = 0; j < FIGHT_MAX_OPPONENTS; j++) demo->options.opponent_time_ms[j] = ms;
            }
        }
        else if(strcmp(flag,"--delay-ms") == 0) valid = number(value,0,&demo->options.move_delay_ms);
        else if(strcmp(flag,"--hold-ms") == 0) valid = number(value,0,&demo->hold_ms);
        else if(strcmp(flag,"--seconds") == 0) valid = number(value,1,&seconds);
        else if(strcmp(flag,"--games") == 0) valid = number(value,1,&games);
        if(!valid){ fprintf(stderr,"Invalid option: %s %s\n",flag,value); free(demo); return 1; }
    }
    char lock_path[640];
    snprintf(lock_path,sizeof(lock_path),"%s/.lock",demo->state_dir);
    int lock = open(lock_path,O_CREAT|O_RDWR|O_CLOEXEC,0600);
    struct flock guard = {.l_type = F_WRLCK, .l_whence = SEEK_SET};
    if(lock < 0 || fcntl(lock,F_SETLK,&guard) != 0){
        fprintf(stderr,"A demo already uses this state folder, or the folder is not writable\n");
        free(demo);
        if(lock >= 0) close(lock);
        return 1;
    }
    bool changed = saved_opponent != demo->opponent || saved.bot_index != demo->options.bot_index ||
        saved.depth != demo->options.depth || saved.bot_ms != demo->options.bot_ms || saved.opponent_ms != demo->options.opponent_ms ||
        saved.opponent_depth[demo->opponent] != demo->options.opponent_depth[demo->opponent] ||
        saved.opponent_time_ms[demo->opponent] != demo->options.opponent_time_ms[demo->opponent];
    if(!demo_start(demo,changed)){ fprintf(stderr,"%s\n",demo->message); demo_shutdown(demo); free(demo); return 1; }
    demo->paused = paused;
    demo->paused_at = fight_now();
    DemoView view;
    demo_view_init(&view,demo);
    double started = fight_now();
    uint64_t initial_errors = demo->errors;
    uint64_t before = demo->wins+demo->draws+demo->losses;
    if(!headless){
        if(!crt_view_open(DEMO_WIDTH,DEMO_HEIGHT,"Team05 - Caedmon Swanson")){
            demo_shutdown(demo);
            free(demo);
            close(lock);
            return 1;
        }
        if(!getenv("CRT_FULLSCREEN") || atoi(getenv("CRT_FULLSCREEN")) == 0){
            int monitor = GetCurrentMonitor();
            int width = GetMonitorWidth(monitor)-80, height = GetMonitorHeight(monitor)-100;
            SetWindowSize(width < DEMO_WIDTH ? width : DEMO_WIDTH,height < DEMO_HEIGHT ? height : DEMO_HEIGHT);
            SetWindowMinSize(800,600);
        }
    }
    while(headless || !crt_view_should_close()){
        demo_tick(demo);
        if(seconds && fight_now()-started >= seconds) break;
        if(games && demo->wins+demo->draws+demo->losses-before >= (uint64_t)games) break;
        if(headless){
            if(demo->paused) break;
            struct timespec wait = {.tv_nsec = 1000000};
            nanosleep(&wait,NULL);
            continue;
        }
        if(IsKeyPressed(KEY_SPACE)) demo_pause(demo);
        crt_view_input();
        crt_view_begin();
        ClearBackground(ui_background);
        demo_draw(&view,demo);
        crt_view_end();
        if(capture && fight_now()-started > .5){
            Image image = LoadImageFromScreen();
            ExportImage(image,capture);
            UnloadImage(image);
            capture = NULL;
        }
    }
    printf("Demo: W=%llu D=%llu L=%llu errors=%llu\n",(unsigned long long)demo->wins,(unsigned long long)demo->draws,(unsigned long long)demo->losses,(unsigned long long)demo->errors);
    demo_shutdown(demo);
    if(!headless) crt_view_close();
    int status = demo->errors > initial_errors ? 1 : 0;
    free(demo);
    close(lock);
    return status;
}

// Infinite playback uses the existing game scheduler, workers and recordings
#define _POSIX_C_SOURCE 200809L
#include "demo.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void demo_save(Demo *demo){
    char path[640], temp[660];
    snprintf(path,sizeof(path),"%s/state.txt",demo->state_dir);
    snprintf(temp,sizeof(temp),"%s.tmp",path);
    FILE *file = fopen(temp,"w");
    if(!file){ snprintf(demo->message,sizeof(demo->message),"Cannot save demo settings"); return; }
    fprintf(file,"ECE453_DEMO_1\n%s\n%s\n",bot_entries[demo->options.bot_index].name,demo->catalog.opponents[demo->opponent].name);
    fprintf(file,"%d %d %d %d %d %d\n",demo->options.depth,demo->options.bot_ms,
            demo->options.opponent_depth[demo->opponent],demo->options.opponent_ms,
            demo->options.opponent_time_ms[demo->opponent],demo->options.move_delay_ms);
    fprintf(file,"%" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %d\n",
            demo->wins,demo->draws,demo->losses,demo->errors,demo->next_id,demo->opening);
    bool ok = !ferror(file) && fflush(file) == 0 && fsync(fileno(file)) == 0;
    if(fclose(file) != 0) ok = false;
    if(!ok || rename(temp,path) != 0) snprintf(demo->message,sizeof(demo->message),"Cannot save demo settings");
}

static void load(Demo *demo){
    char path[640], version[32], bot[96], opponent[96];
    snprintf(path,sizeof(path),"%s/state.txt",demo->state_dir);
    FILE *file = fopen(path,"r");
    if(!file) return;
    bool ok = fgets(version,sizeof(version),file) && strcmp(version,"ECE453_DEMO_1\n") == 0;
    ok = ok && fgets(bot,sizeof(bot),file) && fgets(opponent,sizeof(opponent),file);
    int depth, ms, other_depth, sf_ms, other_ms, delay, opening;
    uint64_t wins, draws, losses, errors, next_id;
    ok = ok && fscanf(file,"%d %d %d %d %d %d",&depth,&ms,&other_depth,&sf_ms,&other_ms,&delay) == 6;
    ok = ok && fscanf(file,"%" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %d",&wins,&draws,&losses,&errors,&next_id,&opening) == 6;
    fclose(file);
    if(!ok || depth < 1 || ms < 0 || other_depth < 1 || sf_ms < 10 || other_ms < 0 || delay < 0 || opening < 0) return;
    bot[strcspn(bot,"\r\n")] = '\0';
    opponent[strcspn(opponent,"\r\n")] = '\0';
    const BotEntry *entry = bot_find(bot);
    int index = -1;
    for(int i = 0; i < demo->catalog.opponent_count; i++){
        if(strcmp(opponent,demo->catalog.opponents[i].name) == 0) index = i;
    }
    if(!entry || index < 0) return;
    demo->options.bot_index = (int)(entry-bot_entries);
    demo->opponent = index;
    demo->options.depth = depth;
    demo->options.bot_ms = ms;
    demo->options.opponent_ms = sf_ms;
    demo->options.opponent_depth[index] = other_depth;
    demo->options.opponent_time_ms[index] = other_ms;
    demo->options.move_delay_ms = delay;
    demo->wins = wins; demo->draws = draws; demo->losses = losses;
    demo->errors = errors; demo->next_id = next_id;
    demo->opening = opening%demo->catalog.opening_count;
}

bool demo_init(Demo *demo, const char *executable, const char *state_dir, bool fresh){
    *demo = (Demo){.next_id = 1, .hold_ms = 2200, .hold_record = -1};
    if(!fight_catalog_load(&demo->catalog)) return false;
    snprintf(demo->state_dir,sizeof(demo->state_dir),"%s",state_dir);
    mkdir(state_dir,0755);
    demo->options = (FightOptions){.depth = 30, .bot_ms = 2000, .opponent_ms = 2000,
        .openings = 1, .both_colors = true, .concurrency = 1, .move_delay_ms = 250};
    const BotEntry *bot = bot_find("pc_tb_killer_TT_ID_PV_SEE");
    if(bot) demo->options.bot_index = (int)(bot-bot_entries);
    for(int i = 0; i < demo->catalog.opponent_count; i++){
        demo->options.opponent_depth[i] = 6;
        demo->options.opponent_time_ms[i] = 2000;
        if(demo->catalog.opponents[i].elo == 2000) demo->opponent = i;
    }
    if(!fresh) load(demo);
    demo->round_catalog = demo->catalog;
    demo->round_catalog.opening_count = 1;
    fight_session_init(&demo->session,&demo->round_catalog,executable);
    return true;
}

bool demo_start(Demo *demo, bool reset_scores){
    fight_cancel(&demo->session);
    if(reset_scores){
        demo->wins = demo->draws = demo->losses = demo->errors = 0;
        demo->opening = 0;
    }
    demo->round_catalog.openings[0] = demo->catalog.openings[demo->opening];
    memset(demo->options.enabled,0,sizeof(demo->options.enabled));
    demo->options.enabled[demo->opponent] = true;
    if(!fight_start(&demo->session,&demo->options)){
        snprintf(demo->message,sizeof(demo->message),"%s",demo->session.message);
        demo->paused = true;
        return false;
    }
    demo->pair_id = demo->next_id;
    demo->next_id += 2;
    demo->counted = 0;
    memset(demo->logged_plies,0,sizeof(demo->logged_plies));
    demo->hold_record = -1;
    demo->hold_until = 0;
    demo->paused = false;
    demo->message[0] = '\0';
    demo_save(demo);
    return true;
}

const FightRecord *demo_record(const Demo *demo){
    const FightSession *s = &demo->session;
    if(demo->hold_record >= 0 && fight_now() < demo->hold_until) return &s->records[demo->hold_record];
    if(s->games && s->games[0].record) return s->games[0].record;
    return s->next_game ? &s->records[s->next_game-1] : NULL;
}

void demo_tick(Demo *demo){
    if(demo->paused || fight_now() < demo->hold_until) return;
    if(demo->session.phase == FIGHT_COMPLETE){
        demo->opening = (demo->opening+1)%demo->catalog.opening_count;
        if(!demo_start(demo,false)) return;
    }
    fight_tick(&demo->session);
    // Save A's final counters per move before the next search can reset them
    for(int game = 0; game < demo->session.next_game; game++){
        const FightRecord *r = &demo->session.records[game];
        for(int ply = demo->logged_plies[game]; ply < r->board.count; ply++){
            if(r->samples[ply].source != 1) continue;
            char path[640];
            snprintf(path,sizeof(path),"%s/searches_v2.tsv",demo->state_dir);
            FILE *file = fopen(path,"a");
            if(!file) continue;
            if(ftell(file) == 0) fprintf(file,"game\tply\tseconds\tdepth\tcompleted\tnodes\tskipped\tleaves\test_pruned\ttt_new\ttt_returns\ttt_updates\ttt_evictions\toverrun_s\tlast_iteration_s\ttt_hints\n");
            const BotStats *s = &r->bot_stats;
            fprintf(file,"%" PRIu64 "\t%d\t%.6f\t%d\t%d\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%" PRIu64 "\t%.6f\t%.6f\t%" PRIu64 "\n",
                demo->pair_id+r->id,ply+1,s->seconds,s->current_depth,s->completed_depth,s->nodes_visited,s->nodes_pruned,s->leaves_visited,
                s->estimated_leaves_pruned,s->tt_nodes,s->tt_hits,s->tt_updates,s->tt_evictions,s->overrun_seconds,s->last_iteration_seconds,s->tt_hints);
            fclose(file);
        }
        demo->logged_plies[game] = r->board.count;
    }
    while(demo->counted < demo->session.completed){
        int index = demo->counted++;
        const FightRecord *r = &demo->session.records[index];
        if(r->status == GAME_ERROR){
            demo->errors++;
            demo->paused = true;
            snprintf(demo->message,sizeof(demo->message),"%.240s",r->reason);
        }
        else if(r->board.state.game_result == 3) demo->draws++;
        else if(r->board.state.game_result == r->my_color+1) demo->wins++;
        else demo->losses++;
        demo->hold_record = index;
        demo->hold_until = fight_now()+demo->hold_ms/1000.0;
        char path[640];
        snprintf(path,sizeof(path),"%s/games.tsv",demo->state_dir);
        FILE *file = fopen(path,"a");
        if(file){
            fprintf(file,"%" PRIu64 "\t%s\t%s/game_%03d.pgn\n",demo->pair_id+r->id,fight_outcome(r),demo->session.result_path,r->id+1);
            fclose(file);
        }
        demo_save(demo);
    }
}

void demo_pause(Demo *demo){
    double now = fight_now();
    if(!demo->paused){
        // Abort only the in-flight searches, leaving the current board intact
        if(demo->session.games){
            FightGame *game = &demo->session.games[0];
            bot_worker_cancel(&game->worker);
            uci_close(&game->opponent);
            game->waiting = WAIT_NONE;
        }
        demo->paused = true;
        demo->paused_at = now;
        return;
    }
    if(demo->session.phase == FIGHT_COMPLETE){
        demo->paused = false;
        demo->hold_until = now+demo->hold_ms/1000.0;
        return;
    }
    if(demo->session.phase != FIGHT_RUNNING) return;
    FightGame *game = &demo->session.games[0];
    const FightOpponent *opponent = &demo->catalog.opponents[demo->opponent];
    if(game->record){
        game->record->started += now-demo->paused_at;
        if(!opponent->local){
            char log[640];
            snprintf(log,sizeof(log),"%s/resume.stderr.txt",demo->session.result_path);
            if(!uci_start(&game->opponent,opponent->path,opponent->elo,log)){
                snprintf(demo->message,sizeof(demo->message),"%s",game->opponent.error);
                return;
            }
        }
        game->next_action = now;
    }
    if(demo->hold_until > demo->paused_at) demo->hold_until += now-demo->paused_at;
    demo->session.run_started += now-demo->paused_at;
    demo->paused = false;
}

void demo_shutdown(Demo *demo){
    demo_save(demo);
    fight_shutdown(&demo->session);
}

// One logical 1024x768 canvas keeps the CRT layout and mouse coordinates aligned
#include "raylib.h"
#undef WHITE
#undef BLACK
#include "demo.h"
#include "../ui.h"
#include <inttypes.h>
#include <stdio.h>

static const Color panel = {16,29,21,255}, edge = {48,76,54,255};
enum { RIGHT = 602, INNER = 616, PANEL_W = 406, CONTENT = 378 };

static void fitted(const char *text, int x, int y, int size, int width, Color ink){
    while(size > 14 && MeasureText(text,size) > width) size--;
    DrawText(text,x,y,size,ink);
}

static void box(int y, int height){
    DrawRectangle(RIGHT,y,PANEL_W,height,panel);
    DrawRectangleLines(RIGHT,y,PANEL_W,height,edge);
}

static void bar(int x, int y, int width, double fraction, Color color){
    DrawRectangle(x,y,width,8,edge);
    DrawRectangle(x,y,(int)(fmin(1,fmax(0,fraction))*width),8,color);
}

static void stepper(int x, int y, int width, int *value, int minimum, int maximum, int step, bool enabled){
    int64_t change = step;
    if(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) change *= 10;
    int64_t next = *value;
    if(ui_button((Rectangle){x,y,28,30},"-",enabled)) next -= change;
    if(ui_button((Rectangle){x+width-28,y,28,30},"+",enabled)) next += change;
    *value = (int)fmin(maximum,fmax(minimum,next));
    const char *text = TextFormat("%d",*value);
    DrawText(text,x+(width-MeasureText(text,20))/2,y+5,20,ui_text);
}

// Both dropdowns use the same rows and consume clicks before any buttons
static const char *item_name(const Demo *demo, int menu, int index){
    return menu == 1 ? bot_entries[index].name : demo->catalog.opponents[index].name;
}

static bool menu_input(DemoView *view, const Demo *demo, int menu, Rectangle field){
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    Vector2 mouse = GetMousePosition();
    if(click && CheckCollisionPointRec(mouse,field)){
        view->menu = view->menu == menu ? 0 : menu;
        return true;
    }
    if(view->menu != menu) return false;
    int count = menu == 1 ? bot_count : demo->catalog.opponent_count;
    int rows = count < 7 ? count : 7;
    int *scroll = menu == 1 ? &view->bot_scroll : &view->opponent_scroll;
    Rectangle list = {field.x,field.y+field.height,field.width,rows*32};
    if(CheckCollisionPointRec(mouse,list)) *scroll -= (int)GetMouseWheelMove();
    if(*scroll < 0) *scroll = 0;
    if(*scroll > count-rows) *scroll = count-rows;
    if(click){
        if(CheckCollisionPointRec(mouse,list)){
            int index = *scroll+(int)(mouse.y-list.y)/32;
            if(menu == 1) view->options.bot_index = index;
            else view->opponent = index;
        }
        view->menu = 0;
    }
    return true;
}

static void menu_draw(const DemoView *view, const Demo *demo, int menu, Rectangle field){
    int index = menu == 1 ? view->options.bot_index : view->opponent;
    DrawRectangleRec(field,panel);
    DrawRectangleLinesEx(field,1,ui_accent);
    DrawText(menu == 1 ? "A" : "B",field.x+8,field.y+8,18,ui_warning);
    fitted(item_name(demo,menu,index),field.x+30,field.y+9,16,field.width-60,ui_text);
    DrawText(view->menu == menu ? "^" : "v",field.x+field.width-22,field.y+8,18,ui_accent);
    if(view->menu != menu) return;
    int count = menu == 1 ? bot_count : demo->catalog.opponent_count;
    int rows = count < 7 ? count : 7;
    int scroll = menu == 1 ? view->bot_scroll : view->opponent_scroll;
    Rectangle list = {field.x,field.y+field.height,field.width,rows*32};
    DrawRectangleRec(list,panel);
    DrawRectangleLinesEx(list,1,ui_accent);
    for(int row = 0; row < rows; row++){
        int value = scroll+row;
        Rectangle item = {list.x,list.y+row*32,list.width,32};
        if(value == index || CheckCollisionPointRec(GetMousePosition(),item)) DrawRectangleRec(item,(Color){35,61,40,255});
        fitted(item_name(demo,menu,value),item.x+10,item.y+8,16,item.width-28,ui_text);
    }
    if(count > rows){
        float height = list.height*rows/count;
        DrawRectangle(list.x+list.width-6,list.y+(list.height-height)*scroll/(count-rows),5,height,ui_accent);
    }
}

void demo_view_init(DemoView *view, const Demo *demo){
    *view = (DemoView){.options = demo->options, .opponent = demo->opponent};
    view->bot_scroll = view->options.bot_index > 5 ? view->options.bot_index-5 : 0;
    view->opponent_scroll = view->opponent > 5 ? view->opponent-5 : 0;
}

static void config(DemoView *view, Demo *demo){
    box(68,236);
    DrawText("MATCH CONFIG",INNER,79,20,ui_accent);
    Rectangle a = {INNER,106,CONTENT,32}, b = {INNER,181,CONTENT,32};
    bool used = false;
    if(view->menu == 2) used = menu_input(view,demo,2,b);
    else if(view->menu == 1) used = menu_input(view,demo,1,a);
    else used = menu_input(view,demo,1,a) || menu_input(view,demo,2,b);
    bool enabled = !used && view->menu == 0;
    DrawText("PLY",INNER,151,16,ui_muted);
    DrawText("MS",816,151,16,ui_muted);
    stepper(650,143,144,&view->options.depth,1,64,1,enabled);
    stepper(842,143,152,&view->options.bot_ms,0,600000,100,enabled);
    bool local = demo->catalog.opponents[view->opponent].local;
    DrawText("PLY",INNER,226,16,ui_muted);
    DrawText("MS",816,226,16,ui_muted);
    stepper(650,218,144,&view->options.opponent_depth[view->opponent],1,64,1,enabled && local);
    int *ms = local ? &view->options.opponent_time_ms[view->opponent] : &view->options.opponent_ms;
    stepper(842,218,152,ms,local ? 0 : 10,600000,100,enabled);
    if(ui_button((Rectangle){INNER,262,180,30},demo->paused ? "RESUME" : "PAUSE",enabled)) demo_pause(demo);
    if(ui_button((Rectangle){806,262,188,30},"APPLY / NEW",enabled)){
        bool changed = view->options.bot_index != demo->options.bot_index || view->opponent != demo->opponent ||
            view->options.depth != demo->options.depth || view->options.bot_ms != demo->options.bot_ms ||
            view->options.opponent_ms != demo->options.opponent_ms ||
            view->options.opponent_depth[view->opponent] != demo->options.opponent_depth[view->opponent] ||
            view->options.opponent_time_ms[view->opponent] != demo->options.opponent_time_ms[view->opponent];
        // Cancel using the old settings before replacing the selected matchup
        fight_cancel(&demo->session);
        demo->options = view->options;
        demo->opponent = view->opponent;
        demo_start(demo,changed);
    }
    // Draw popovers after the stats panel in demo_draw
}

static void count_cell(const char *label, uint64_t count, int x, int y){
    char plain[24], text[32];
    snprintf(plain,sizeof(plain),"%" PRIu64,count);
    int length = (int)strlen(plain), out = 0;
    for(int i = 0; i < length; i++){
        if(i > 0 && (length-i)%3 == 0) text[out++] = ',';
        text[out++] = plain[i];
    }
    text[out] = '\0';
    DrawText(label,x,y,16,ui_muted);
    fitted(text,x,y+18,20,178,ui_text);
}

static void stats(const Demo *demo, const FightRecord *record){
    const BotStats empty = {0};
    const BotStats *s = record ? &record->bot_stats : &empty;
    const FightGame *game = demo->session.games;
    bool live_record = record && game && game->record == record;
    bool live = !demo->paused && live_record && game->waiting == WAIT_LOCAL;
    bool other = !demo->paused && live_record && game->waiting == WAIT_OPPONENT;
    box(318,436);
    DrawText(live ? "A / LIVE SEARCH" : "A / HELD SEARCH",INNER,331,20,ui_accent);
    if(record && record->has_eval){
        int score = record->my_color == WHITE ? record->eval_white : -record->eval_white;
        const char *text = ui_score(score);
        DrawText(text,994-MeasureText(text,20),331,20,ui_warning);
    }
    DrawText(s->current_depth > 0 ? TextFormat("DEPTH %d / DONE %d / CAP %d",s->current_depth,s->completed_depth,demo->session.options.depth)
             : TextFormat("FIXED DEPTH %d / NO ID",demo->session.options.depth),INNER,360,18,ui_text);
    double spent = s->seconds, budget = demo->session.options.bot_ms/1000.0;
    const char *who = "A / LAST";
    if(live) who = "A / THINKING";
    if(other){
        who = demo->catalog.opponents[demo->opponent].local ? "B / LOCAL" : "B / STOCKFISH";
        spent = fight_now()-game->think_started;
        budget = (demo->catalog.opponents[demo->opponent].local ? demo->options.opponent_time_ms[demo->opponent] : demo->options.opponent_ms)/1000.0;
        if(demo->catalog.opponents[demo->opponent].local && !game->worker.stats.budget_active) budget = 0;
    }
    else if(!s->budget_active && s->seconds > 0) budget = 0;
    DrawText(budget > 0 ? TextFormat("%s  %.2f / %.2f s",who,spent,budget) : TextFormat("%s  %.2f s / NO LIMIT",who,spent),INNER,386,18,ui_text);
    double progress = budget > 0 ? spent/budget : 0;
    bar(INNER,411,CONTENT,progress,other ? ui_warning : ui_accent);
    DrawText(TextFormat("ITER %.3fs / LAST %.3fs",s->iteration_seconds,s->last_iteration_seconds),INNER,430,16,ui_muted);
    double over_percent = demo->session.options.bot_ms > 0 ? s->overrun_seconds*100000/demo->session.options.bot_ms : 0;
    DrawText(TextFormat("A %.3fs / OVER +%.3fs (%.1f%%)",s->seconds,s->overrun_seconds,over_percent),INNER,451,16,ui_muted);
    count_cell("NODES VISITED",s->nodes_visited,INNER,480);
    count_cell("SKIPPED CHILDREN",s->nodes_pruned,812,480);
    count_cell("LEAVES VISITED",s->leaves_visited,INNER,523);
    count_cell("EST LEAVES PRUNED",s->estimated_leaves_pruned,812,523);
    count_cell("TT NEW SLOTS",s->tt_nodes,INNER,566);
    count_cell("TT HITS",s->tt_hits,812,566);
    count_cell("TT UPDATES",s->tt_updates,INNER,609);
    count_cell("TT EVICTIONS",s->tt_evictions,812,609);
    long double searched = (long double)s->nodes_visited+s->tt_hits;
    double skip = searched+s->nodes_pruned > 0 ? s->nodes_pruned*100.0L/(searched+s->nodes_pruned) : 0;
    double tt = searched > 0 ? s->tt_hits*100.0L/searched : 0;
    count_cell("TT HINTS",s->tt_hints,INNER,652);
    DrawText("TT HIT RATE",812,652,16,ui_muted);
    DrawText(TextFormat("%.1f%%",tt),812,670,20,ui_accent);
    long double writes = (long double)s->tt_nodes+s->tt_updates+s->tt_evictions;
    double evictions = writes > 0 ? s->tt_evictions*100.0L/writes : 0;
    DrawText(TextFormat("SKIP %.1f%%     EVICT %.1f%%",skip,evictions),INNER,704,18,ui_text);
    double rate = s->seconds > 0 ? s->nodes_visited/s->seconds : 0;
    double micros = s->nodes_visited ? s->seconds*1e6/s->nodes_visited : 0;
    DrawText(TextFormat("%.0f N/s    %.3f us/main node",rate,micros),INNER,729,16,ui_text);
}

void demo_draw(DemoView *view, Demo *demo){
    const FightRecord *record = demo_record(demo);
    chess_state_t initial;
    if(!record) chess_init(&initial);
    fitted("Team05 - Caedmon Swanson",24,17,28,552,ui_accent);
    DrawText("SPACE pause / ESC exit / SHIFT x10",INNER,17,16,ui_muted);
    fitted(TextFormat("OPENING %d / %s",demo->opening+1,demo->catalog.openings[demo->opening].name),INNER,41,16,CONTENT,ui_muted);
    uint64_t id = demo->pair_id+(record ? record->id : 0);
    DrawText(TextFormat("GAME %06" PRIu64 " / MOVE %d",id,record ? record->board.count/2+1 : 1),24,54,18,ui_text);
    const BotStats *s = record ? &record->bot_stats : NULL;
    long double total = powl(30.0L,demo->session.options.depth);
    long double coverage = s ? ((long double)s->leaves_visited+s->estimated_leaves_pruned)/total : 0;
    DrawText(TextFormat("30^%d = %.3Lg LEAVES / %.3f%%",demo->session.options.depth,total,(double)coverage*100),64,79,16,ui_muted);
    const char *a = bot_entries[demo->session.options.bot_index].name;
    const char *b = demo->catalog.opponents[demo->opponent].name;
    int color = record ? record->my_color : WHITE;
    fitted(TextFormat("BLACK / %s%s",color == BLACK ? "* " : "",color == BLACK ? a : b),64,109,17,512,ui_text);
    ui_board_at(record ? &record->board.state : &initial,(Rectangle){64,128,512,512},record ? record->last_move : (chess_move_t){0},record && record->has_last_move);
    for(int i = 0; i < 8; i++){
        DrawText(TextFormat("%c",'A'+i),89+i*64,650,16,ui_muted);
        DrawText(TextFormat("%d",8-i),48,153+i*64,16,ui_muted);
    }
    int score = record && record->has_eval ? record->eval_white : 0;
    int split = 128+(int)((0.5f-fminf(1000,fmaxf(-1000,score))/2000)*512);
    DrawRectangle(26,128,14,512,edge);
    DrawRectangle(26,split,14,640-split,ui_text);
    DrawRectangleLines(26,128,14,512,ui_accent);
    DrawLine(23,split,43,split,ui_warning);
    int arrow_y = color == WHITE ? 608 : 160;
    DrawTriangle((Vector2){19,arrow_y},(Vector2){5,arrow_y-10},(Vector2){5,arrow_y+10},ui_warning);
    fitted(TextFormat("WHITE / %s%s",color == WHITE ? "* " : "",color == WHITE ? a : b),64,674,17,512,ui_text);
    uint64_t games = demo->wins+demo->draws+demo->losses;
    DrawText(TextFormat("W %" PRIu64 "     D %" PRIu64 "     L %" PRIu64,demo->wins,demo->draws,demo->losses),64,705,23,ui_accent);
    DrawText(TextFormat("WIN %.1f%% / SCORE %.1f%% / %" PRIu64 " GAMES",games ? demo->wins*100.0/games : 0,games ? (demo->wins+demo->draws*0.5)*100/games : 0,games),64,735,16,ui_muted);
    if(record && record->status == GAME_FINISHED){
        DrawRectangle(64,354,512,54,panel);
        DrawText(TextFormat("A %s / %s",fight_outcome(record),record->reason),80,370,22,ui_warning);
    }
    if(demo->message[0]){
        DrawRectangle(64,344,512,100,panel);
        DrawText(demo->paused ? "DEMO STOPPED" : "DEMO NOTICE",80,355,22,ui_warning);
        fitted(demo->message,80,392,16,476,ui_text);
    }
    stats(demo,record);
    config(view,demo);
    if(view->menu == 1){
        menu_draw(view,demo,2,(Rectangle){INNER,181,CONTENT,32});
        menu_draw(view,demo,1,(Rectangle){INNER,106,CONTENT,32});
    }
    else{
        menu_draw(view,demo,1,(Rectangle){INNER,106,CONTENT,32});
        menu_draw(view,demo,2,(Rectangle){INNER,181,CONTENT,32});
    }
}

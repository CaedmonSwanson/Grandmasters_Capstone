// Drawing only. The main loop owns game state and all input decisions.
#include "raylib.h"
#include "pieces.h"
#undef WHITE
#undef BLACK
#include "ui.h"
#include "bot_registry.h"
#include <inttypes.h>
#include <stdio.h>

const Color ui_background = {9, 17, 13, 255};
const Color ui_text = {221, 239, 213, 255};
const Color ui_accent = {124, 215, 128, 255};
const Color ui_muted = {126, 151, 131, 255};
const Color ui_warning = {238, 184, 95, 255};
static const Color panel = {16, 29, 21, 255};
static const Color edge = {48, 76, 54, 255};

const char *ui_score(int centipawns){
    if(abs(centipawns) >= 30000){
        int moves = (32000-abs(centipawns)+1)/2;
        return TextFormat("%sM%d",centipawns < 0 ? "-" : "+",moves);
    }
    return TextFormat("%+.2f",centipawns/100.0);
}

bool ui_bot_menu_input(Rectangle rect, BotChoice *choice){
    Vector2 mouse = GetMousePosition();
    if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, rect)){
        choice->open = !choice->open;
        return true;
    }
    if(!choice->open) return false;
    int rows = bot_count < 6 ? bot_count : 6;
    Rectangle menu = {rect.x, rect.y+rect.height, rect.width, rows*32};
    if(CheckCollisionPointRec(mouse, menu)){
        choice->scroll -= (int)GetMouseWheelMove();
        int last = bot_count - rows;
        if(choice->scroll < 0) choice->scroll = 0;
        if(choice->scroll > last) choice->scroll = last;
    }
    if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)){
        if(CheckCollisionPointRec(mouse, menu)){
            int row = (int)(mouse.y-menu.y) / 32;
            if(row < rows) choice->index = choice->scroll + row;
        }
        choice->open = false;
        return true; // Also consume clicks that close the menu.
    }
    return false;
}

void ui_bot_menu(Rectangle rect, const BotChoice *choice){
    DrawRectangleRec(rect, panel);
    DrawRectangleLinesEx(rect, 1, ui_accent);
    const char *name = bot_entries[choice->index].name;
    int font = 17;
    while(font > 8 && MeasureText(name,font) > rect.width-40) font--;
    DrawText(name, rect.x+12, rect.y+(rect.height-font)/2, font, ui_text);
    DrawText(choice->open ? "^" : "v", rect.x+rect.width-23, rect.y+13, 18, ui_accent);
    if(!choice->open) return;
    int rows = bot_count < 6 ? bot_count : 6;
    Rectangle menu = {rect.x, rect.y+rect.height, rect.width, rows*32};
    DrawRectangleRec(menu, panel);
    DrawRectangleLinesEx(menu, 1, ui_accent);
    for(int row = 0; row < rows; row++){
        int index = choice->scroll + row;
        Rectangle item = {menu.x, menu.y+row*32, menu.width, 32};
        if(index == choice->index || CheckCollisionPointRec(GetMousePosition(), item)){
            DrawRectangleRec(item, (Color){35,61,40,255});
        }
        const char *label = bot_entries[index].name;
        int size = 16;
        while(size > 8 && MeasureText(label,size) > item.width-24) size--;
        DrawText(label, item.x+12, item.y+8, size, ui_text);
    }
}

bool ui_button(Rectangle rect, const char *label, bool enabled){
    bool hover = enabled && CheckCollisionPointRec(GetMousePosition(), rect);
    DrawRectangleRec(rect, hover ? (Color){35, 61, 40, 255} : panel);
    DrawRectangleLinesEx(rect, 1, enabled ? ui_accent : edge);
    int font_size = 18;
    while(font_size > 12 && MeasureText(label,font_size) > rect.width-20) font_size--;
    int width = MeasureText(label, font_size);
    DrawText(label, (int)(rect.x + (rect.width - width) / 2),
             (int)(rect.y + (rect.height-font_size)/2), font_size,
             enabled ? ui_text : ui_muted);
    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

int ui_mouse_square(void){
    Vector2 mouse = GetMousePosition();
    Rectangle board = {BOARD_X, BOARD_Y, BOARD_SIZE, BOARD_SIZE};
    if(!CheckCollisionPointRec(mouse, board)) return -1;
    int file = (int)(mouse.x - BOARD_X) / TILE;
    int rank = 7 - (int)(mouse.y - BOARD_Y) / TILE;
    return rank * 8 + file;
}

void ui_board(const chess_state_t *state, int selected,
              chess_move_t last_move, bool has_last_move){
    for(int rank = 0; rank < 8; rank++){
        for(int file = 0; file < 8; file++){
            int square = rank * 8 + file;
            int x = BOARD_X + file * TILE;
            int y = BOARD_Y + (7 - rank) * TILE;
            Color tile = ((rank + file) % 2 == 0)
                ? (Color){22, 41, 30, 255} : (Color){49, 73, 49, 255};
            DrawRectangle(x, y, TILE, TILE, tile);
            if(has_last_move && (square == last_move.from || square == last_move.to)){
                DrawRectangle(x, y, TILE, TILE, (Color){133, 177, 83, 45});
            }
            draw_piece(state->board[square], x, y, TILE);
            if(square == selected){
                DrawRectangleLinesEx((Rectangle){x+2, y+2, TILE-4, TILE-4},
                                     3, ui_warning);
            }
        }
    }
    DrawRectangleLines(BOARD_X-1, BOARD_Y-1, BOARD_SIZE+2, BOARD_SIZE+2, edge);
    for(int i = 0; i < 8; i++){
        DrawText(TextFormat("%c", 'A'+i), BOARD_X+i*TILE+30,
                 BOARD_Y+BOARD_SIZE+10, 18, ui_muted);
        DrawText(TextFormat("%d", 8-i), BOARD_X-22,
                 BOARD_Y+i*TILE+27, 18, ui_muted);
    }
}

void ui_evaluation(int centipawns){
    // Linear display scale: +/-10 pawns fills the bar. The numeric score
    // remains unclamped; +1.00 always means White ahead one pawn.
    float clipped = fminf(1000, fmaxf(-1000, centipawns));
    float white_share = 0.5f + clipped / 2000;
    int split = BOARD_Y + (int)((1-white_share) * BOARD_SIZE);
    int x = 14, width = 14;
    DrawRectangle(x, BOARD_Y, width, BOARD_SIZE, panel);
    DrawRectangle(x, split, width, BOARD_Y+BOARD_SIZE-split, ui_text);
    DrawRectangleLines(x, BOARD_Y, width, BOARD_SIZE, ui_accent);
    DrawLine(x-3, split, x+width+3, split, ui_warning);
    DrawText("EVAL", 5, BOARD_Y+BOARD_SIZE+10, 14, ui_muted);
    const char *label = centipawns >= 30000 ? "+MATE"
        : centipawns <= -30000 ? "-MATE"
        : TextFormat("%+.2f", centipawns / 100.0);
    DrawText(label, 4, 121, 15, ui_warning);
}

// Exact integer counters, with thousands separators for human readability.
static void count_text(uint64_t count, char result[32]){
    char plain[24];
    snprintf(plain, sizeof(plain), "%" PRIu64, count);
    int length = (int)strlen(plain), out = 0;
    for(int i = 0; i < length; i++){
        if(i > 0 && (length-i) % 3 == 0) result[out++] = ',';
        result[out++] = plain[i];
    }
    result[out] = '\0';
}

// Compact cells keep search and TT counts side by side.
static void counter(const char *label, uint64_t value, int x, int y, int width){
    char number[32];
    count_text(value, number);
    DrawText(label, x, y, 13, ui_muted);
    int font = 18;
    while(font > 10 && MeasureText(number,font) > width) font--;
    DrawText(number, x, y+17, font, ui_text);
}

void ui_stats(const BotWorker *worker, int depth, bool failed){
    const BotStats *stats = &worker->stats;
    int x = PANEL_X+20, width = PANEL_WIDTH-40;
    DrawRectangle(PANEL_X, BOARD_Y, PANEL_WIDTH, WINDOW_HEIGHT-BOARD_Y-48, panel);
    DrawRectangleLines(PANEL_X, BOARD_Y, PANEL_WIDTH, WINDOW_HEIGHT-BOARD_Y-48, edge);
    const char *status = worker->running ? "LIVE SEARCH"
        : failed ? "SEARCH ERROR" : stats->seconds > 0 ? "LAST SEARCH" : "READY";
    DrawText(status,x,166,21,failed ? ui_warning : ui_accent);
    const char *name = worker->bot_name[0] ? worker->bot_name : "Choose a bot and make a move";
    int font = 15;
    while(font > 9 && MeasureText(name,font) > width) font--;
    DrawText(name,x,197,font,ui_muted);

    DrawText("ITERATIVE DEEPENING",x,230,15,ui_accent);
    DrawText(stats->current_depth > 0
        ? TextFormat("Depth %d / max %d   done %d",stats->current_depth,depth,stats->completed_depth)
        : TextFormat("Max depth %d / no ID reported",depth),x,255,17,ui_text);
    DrawText(TextFormat("Iteration %.3fs / last %.3fs",
        stats->iteration_seconds,stats->last_iteration_seconds),x,283,14,ui_muted);
    DrawText(TextFormat("Total search time  %.3fs",stats->seconds),x,308,17,ui_text);

    double budget = worker->time_ms/1000.0;
    double fraction = budget > 0 && stats->budget_active ? stats->budget_seconds/budget : 0;
    DrawText(budget > 0 ? TextFormat("BUDGET %.3fs / %.1f%%",budget,fraction*100)
                       : "BUDGET UNLIMITED",x,340,15,ui_muted);
    DrawRectangle(x,364,width,12,edge);
    DrawRectangle(x,364,(int)(fmin(1,fmax(0,fraction))*width),12,
                  fraction > 1 ? ui_warning : ui_accent);
    DrawText(stats->budget_active
        ? TextFormat("Overshoot +%.3fs / +%.1f%%",stats->overrun_seconds,
                     budget > 0 ? stats->overrun_seconds/budget*100 : 0)
        : budget > 0 ? "Budget not active / bot may ignore it" : "Overshoot -- / no time limit",
        x,386,14,stats->overrun_seconds > 0 ? ui_warning : ui_muted);
    DrawText("ID completes its current depth before stopping.",x,409,12,ui_muted);
    DrawLine(x,433,x+width,433,edge);

    long double total = powl(30.0L, depth);
    char label[64];
    if(!isfinite(total)) snprintf(label,sizeof label,"30^%d",depth);
    else snprintf(label,sizeof label,"%.3Lg",total);
    DrawText(TextFormat("EST. LEAVES / 30^MAX: %s",label),x,447,13,ui_muted);
    long double coverage = isfinite(total)
        ? ((long double)stats->leaves_visited + stats->estimated_leaves_pruned)/total : 0;
    DrawRectangle(x,471,width,8,edge);
    DrawRectangle(x,471,(int)(fminl(1,fmaxl(0,coverage))*width),8,ui_accent);
    DrawText(TextFormat("%.2f%% / cumulative counts, rough estimate",(double)coverage*100),x,487,12,ui_muted);
    int column = (width-24)/2;
    int right = x+column+24;
    DrawText("SEARCH COUNTS",x,514,16,ui_accent);
    DrawText("TRANSPOSITION TABLE",right,514,16,ui_accent);
    counter("NODES VISITED",stats->nodes_visited,x,540,column);
    counter("SKIPPED CHILDREN",stats->nodes_pruned,x,578,column);
    counter("LEAVES VISITED",stats->leaves_visited,x,616,column);
    counter("EST. LEAVES PRUNED",stats->estimated_leaves_pruned,x,654,column);
    counter("TT NODES / NEW SLOTS",stats->tt_nodes,right,540,column);
    counter("TT HITS",stats->tt_hits,right,578,column);
    counter("TT UPDATES",stats->tt_updates,right,616,column);
    counter("TT EVICTIONS",stats->tt_evictions,right,654,column);
    DrawLine(x,701,x+width,701,edge);
    double rate = stats->seconds > 0 ? stats->nodes_visited/stats->seconds : 0;
    double micros = stats->nodes_visited ? stats->seconds*1e6/stats->nodes_visited : 0;
    DrawText(TextFormat("%.0f nodes/s / %.3f us/node",rate,micros),x,716,15,ui_text);
    DrawText("Counts accumulate across ID iterations, including the live one.",x,744,12,ui_muted);
    DrawText("Eval is the last completed depth for ID bots.",x,762,12,ui_muted);
}

Rectangle ui_promotion_button(int index){
    return (Rectangle){BOARD_X+14+index*140, 376, 128, 110};
}

void ui_promotion(const chess_state_t *state){
    DrawRectangle(BOARD_X, BOARD_Y, BOARD_SIZE, BOARD_SIZE, (Color){0,0,0,190});
    DrawRectangle(BOARD_X+6, 318, BOARD_SIZE-12, 205, panel);
    DrawRectangleLines(BOARD_X+6, 318, BOARD_SIZE-12, 205, ui_accent);
    DrawText("PROMOTE PAWN", BOARD_X+20, 338, 23, ui_accent);
    const int types[4] = {4,3,2,1};
    const char *labels[4] = {"Queen [4]", "Rook [3]", "Bishop [2]", "Knight [1]"};
    for(int i = 0; i < 4; i++){
        Rectangle button = ui_promotion_button(i);
        Color ink = CheckCollisionPointRec(GetMousePosition(), button)
            ? ui_warning : ui_accent;
        DrawRectangleLinesEx(button, 1, ink);
        draw_piece((state->turn<<3)|(types[i]+1), button.x+28, button.y+2, 72);
        DrawText(labels[i], button.x+9, button.y+82, 17, ink);
    }
    DrawText("Choose a piece. Right-click / Backspace cancels.",
             BOARD_X+20, 501, 15, ui_muted);
}

const char *ui_result(const chess_state_t *state){
    if(state->game_result == 1) return "WHITE WINS / CHECKMATE";
    if(state->game_result == 2) return "BLACK WINS / CHECKMATE";
    if(state->game_reason == 2) return "DRAW / STALEMATE";
    if(state->game_reason == 3) return "DRAW / THREEFOLD REPETITION";
    return "DRAW / GAME OVER";
}

// Variable-size board for the four live tiles and replay. No input handling.
void ui_board_at(const chess_state_t *state, Rectangle rect,
                 chess_move_t last, bool highlight){
    int tile = (int)rect.width/8;
    for(int rank = 0; rank < 8; rank++){
        for(int file = 0; file < 8; file++){
            int sq = rank*8+file;
            int x = (int)rect.x+file*tile, y = (int)rect.y+(7-rank)*tile;
            Color color = (rank+file)%2 ? (Color){49,73,49,255} : (Color){22,41,30,255};
            DrawRectangle(x,y,tile,tile,color);
            if(highlight && (sq == last.from || sq == last.to)){
                DrawRectangle(x,y,tile,tile,(Color){133,177,83,55});
            }
            draw_piece(state->board[sq],x,y,tile);
        }
    }
    DrawRectangleLines(rect.x,rect.y,tile*8,tile*8,edge);
}

void ui_captures(const uint8_t *pieces, int count, int x, int y, int width){
    int spacing = count > 0 ? width/count : 26;
    if(spacing > 26) spacing = 26;
    for(int i = 0; i < count; i++) draw_piece(pieces[i],x+i*spacing,y,26);
    if(count == 0) DrawText("--",x+2,y+5,14,ui_muted);
}

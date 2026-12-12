// Human vs your bot. Chess rules/search stay in chess.c and search.c.
#include "raylib.h"
#include "pieces.h"
#undef WHITE
#undef BLACK
#include "ui.h"
#include "bot_registry.h"
#include <limits.h>
#include <stdio.h>

typedef struct {
    chess_move_t move;
    chess_move_undo_t undo;
    int previous_eval;
    uint8_t captured;
} HistoryEntry;

typedef struct {
    chess_state_t state;
    chess_move_list_t moves;
    BotWorker worker;
    BotChoice bot_choice;
    chess_move_t last_move;
    bool has_last_move;
    bool bot_failed;
    int selected;
    int promotion_from, promotion_to;
    int depth;
    int time_ms;
    bool editing_depth, editing_time;
    int eval_score, last_eval_score;
    char depth_text[12];
    const char *message;
    HistoryEntry history[CHESS_HISTORY_CAP];
    int history_count;
} Game;

static const Rectangle new_game_button = {BOARD_X, 70, 148, 42};
static const Rectangle undo_button = {BOARD_X+156, 70, 110, 42};
static const Rectangle bot_field = {BOARD_X+278, 70, BOARD_SIZE-278, 42};
static const Rectangle minus_button = {PANEL_X, 70, 46, 42};
static const Rectangle depth_field = {PANEL_X+56, 70, PANEL_WIDTH-112, 42};
static const Rectangle plus_button = {PANEL_X+PANEL_WIDTH-46, 70, 46, 42};
static const Rectangle time_minus = {PANEL_X, 116, 46, 26};
static const Rectangle time_field = {PANEL_X+56, 116, PANEL_WIDTH-112, 26};
static const Rectangle time_plus = {PANEL_X+PANEL_WIDTH-46, 116, 46, 26};

static bool clicked(Rectangle rect){
    return IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
           CheckCollisionPointRec(GetMousePosition(), rect);
}

static void refresh_moves(Game *game){
    generate_legal_moves(&game->state, &game->moves);
    update_game_result(&game->state, &game->moves);
    if(game->state.game_result != 0){
        game->eval_score = game->state.game_result == 1 ? 32000
            : game->state.game_result == 2 ? -32000 : 0;
        game->last_eval_score = game->eval_score;
    }
}

static void new_game(Game *game){
    bot_worker_cancel(&game->worker);
    game->worker.stats = (BotStats){0};
    game->state = (chess_state_t){0};
    chess_init(&game->state);
    refresh_moves(game);
    game->selected = -1;
    game->promotion_from = -1;
    game->has_last_move = false;
    game->bot_failed = false;
    game->editing_depth = false;
    game->editing_time = false;
    game->bot_choice.open = false;
    game->message = NULL;
    game->eval_score = game->last_eval_score = 0;
    game->history_count = 0;
}

static void undo_turn(Game *game){
    if(game->history_count == 0) return;
    bot_worker_cancel(&game->worker);
    // Rewind the bot's reply AND your preceding move. If it is still
    // thinking, only your move has been committed, so rewind just that.
    do{
        HistoryEntry *entry = &game->history[--game->history_count];
        undo_bot_move(&game->state,entry->move,entry->undo);
        game->eval_score = game->last_eval_score = entry->previous_eval;
    }while(game->state.turn != WHITE && game->history_count > 0);
    game->has_last_move = game->history_count > 0;
    if(game->has_last_move) game->last_move = game->history[game->history_count-1].move;
    game->worker.stats = (BotStats){0};
    game->selected = game->promotion_from = -1;
    game->bot_failed = false;
    game->message = "Undid your last turn.";
    refresh_moves(game);
}

static void change_depth(Game *game, int depth){
    if(depth < 1 || depth == game->depth) return;
    // Discard the old process and its result BEFORE launching a new job.
    // No bot move is committed until a complete result is polled below.
    bot_worker_cancel(&game->worker);
    game->worker.stats = (BotStats){0};
    game->depth = depth;
    game->bot_failed = false;
    game->message = NULL;
    game->eval_score = game->last_eval_score;
}

static void change_time(Game *game, int time_ms){
    if(time_ms < 0 || time_ms == game->time_ms) return;
    bot_worker_cancel(&game->worker);
    game->worker.stats = (BotStats){0};
    game->time_ms = time_ms;
    game->bot_failed = false;
    game->message = NULL;
    game->eval_score = game->last_eval_score;
}

static bool commit_move(Game *game, chess_move_t move){
    if(game->history_count >= CHESS_HISTORY_CAP-1) return false;
    bool legal = false;
    for(int i = 0; i < game->moves.count; i++){
        chess_move_t candidate = game->moves.moves[i];
        if(candidate.from == move.from && candidate.to == move.to &&
           candidate.type == move.type) legal = true;
    }
    if(!legal) return false;
    uint8_t captured = game->state.board[move.to];
    if(move.type == 32) captured = PAWN | ((!game->state.turn)<<3);
    HistoryEntry *entry = &game->history[game->history_count++];
    *entry = (HistoryEntry){.move = move, .captured = captured,
        .previous_eval = game->last_eval_score};
    entry->undo = make_bot_move(&game->state,move);
    game->last_move = move;
    game->has_last_move = true;
    game->selected = -1;
    game->promotion_from = -1;
    game->message = NULL;
    refresh_moves(game);
    return true;
}

static void board_click(Game *game, int square){
    if(game->selected >= 0 && square >= 0){
        for(int i = 0; i < game->moves.count; i++){
            chess_move_t move = game->moves.moves[i];
            if(move.from != game->selected || move.to != square) continue;
            if(move.type >= 1 && move.type <= 4){
                game->promotion_from = move.from;
                game->promotion_to = move.to;
                return;
            }
            commit_move(game, move);
            return;
        }
        game->message = "That destination is not legal.";
    }
    game->selected = -1;
    if(square >= 0){
        uint8_t piece = game->state.board[square];
        if(piece != EMPTY && (piece>>3) == WHITE){
            game->selected = square;
            game->message = NULL;
        }
    }
}

static void promotion_input(Game *game){
    if(IsKeyPressed(KEY_BACKSPACE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)){
        game->promotion_from = -1;
        return;
    }
    const int types[4] = {4,3,2,1};
    for(int i = 0; i < 4; i++){
        if(!clicked(ui_promotion_button(i)) &&
           !IsKeyPressed(KEY_ONE + types[i]-1)) continue;
        for(int m = 0; m < game->moves.count; m++){
            chess_move_t move = game->moves.moves[m];
            if(move.from == game->promotion_from &&
               move.to == game->promotion_to && move.type == types[i]){
                commit_move(game, move);
                return;
            }
        }
    }
}

// Returns true when controls consumed a click, so it cannot hit the board.
static bool controls(Game *game){
    if(clicked(undo_button) || (!game->editing_depth && !game->editing_time && IsKeyPressed(KEY_U))){
        undo_turn(game);
        return true;
    }
    int previous = game->bot_choice.index;
    if(ui_bot_menu_input(bot_field, &game->bot_choice)){
        if(previous != game->bot_choice.index){
            // Restart only the bot search; keep the real board/history.
            bot_worker_cancel(&game->worker);
            game->worker.stats = (BotStats){0};
            game->bot_failed = false;
            game->message = NULL;
            game->eval_score = game->last_eval_score;
        }
        return true;
    }
    if(IsKeyPressed(KEY_R) || clicked(new_game_button)){
        new_game(game);
        return true;
    }
    if(clicked(depth_field)){
        game->editing_depth = true;
        game->editing_time = false;
        snprintf(game->depth_text, sizeof(game->depth_text), "%d", game->depth);
        return true;
    }
    if(clicked(time_field)){
        game->editing_time = true;
        game->editing_depth = false;
        snprintf(game->depth_text, sizeof game->depth_text, "%d", game->time_ms);
        return true;
    }
    if(game->editing_depth || game->editing_time){
        int character;
        while((character = GetCharPressed()) != 0){
            size_t length = strlen(game->depth_text);
            if(character >= '0' && character <= '9' && length < 10){
                game->depth_text[length] = (char)character;
                game->depth_text[length+1] = '\0';
            }
        }
        if(IsKeyPressed(KEY_BACKSPACE)){
            size_t length = strlen(game->depth_text);
            if(length > 0) game->depth_text[length-1] = '\0';
        }
        if(IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)){
            long value = strtol(game->depth_text, NULL, 10);
            if(value >= (game->editing_time ? 0 : 1) && value <= INT_MAX && game->depth_text[0]){
                if(game->editing_time) change_time(game, (int)value);
                else change_depth(game, (int)value);
                game->editing_depth = game->editing_time = false;
            }
            else game->message = "Enter a valid limit. Time 0 = unlimited; depth >= 1.";
        }
        // Clicking +/- also exits text editing and adjusts immediately.
        if(!clicked(minus_button) && !clicked(plus_button) &&
           !clicked(time_minus) && !clicked(time_plus)) return true;
        game->editing_depth = game->editing_time = false;
    }
    int time_step = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) ? 1000 : 100;
    if(clicked(time_minus)){
        change_time(game, game->time_ms > time_step ? game->time_ms-time_step : 0);
        return true;
    }
    if(clicked(time_plus)){
        change_time(game, game->time_ms <= INT_MAX-time_step ? game->time_ms+time_step : INT_MAX);
        return true;
    }
    if(clicked(minus_button) || IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_MINUS)){
        change_depth(game, game->depth-1);
        return true;
    }
    if(clicked(plus_button) || IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_EQUAL)){
        if(game->depth < INT_MAX) change_depth(game, game->depth+1);
        return true;
    }
    return false;
}

static void update_bot(Game *game, const char *executable){
    chess_move_t move;
    bool found;
    BotStatus status = bot_worker_poll(&game->worker, &move, &found);
    if((status == BOT_RUNNING || status == BOT_DONE) && game->worker.stats.has_score){
        game->eval_score = game->worker.stats.best_score;
    }
    if(status == BOT_DONE){
        if(found){
            int completed_eval = game->eval_score;
            if(!commit_move(game, move)){
                game->bot_failed = true;
                game->message = "Bot returned an illegal move. Change depth or reset.";
            }
            else if(game->state.game_result == 0){
                game->eval_score = game->last_eval_score = completed_eval;
            }
        }
        else{
            refresh_moves(game);
            if(game->state.game_result == 0){
                game->bot_failed = true;
                game->message = "Bot chose no move in an active game. Change bot or reset.";
            }
        }
    }
    else if(status == BOT_FAILED){
        game->bot_failed = true;
        game->eval_score = game->last_eval_score;
        game->message = "Search process failed. Change depth or reset.";
    }
    if(game->state.game_result == 0 && game->state.turn == BLACK &&
       !game->worker.running && !game->bot_failed){
        game->selected = -1;
        if(!bot_worker_start_limited(&game->worker, executable, &game->state,
                                  game->depth, game->time_ms,
                                  bot_entries[game->bot_choice.index].name)){
            game->bot_failed = true;
            game->message = "Could not start search process. Try New Game.";
        }
    }
}

int main(int argc, char **argv){
    // Initialize identical keys in this process, including search workers.
    zobrist_init();
    // Workers execute the same binary but never initialize graphics.
    if(argc == 3 && strcmp(argv[1], "--bot-worker") == 0){
        return bot_worker_main(argv[2]);
    }
    InitWindow(WINDOW_WIDTH, WINDOW_HEIGHT, "ECE453 / Play your chess bot");
    SetTargetFPS(60);
    Game game = {.depth = 4};
    new_game(&game);

    while(!WindowShouldClose()){
        // Process cancellation controls BEFORE consuming a completed result.
        bool consumed = controls(&game);
        if(!consumed && game.state.game_result == 0 && game.state.turn == WHITE){
            if(game.promotion_from >= 0) promotion_input(&game);
            else if(IsMouseButtonPressed(MOUSE_BUTTON_LEFT)){
                board_click(&game, ui_mouse_square());
            }
            else if(IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) game.selected = -1;
        }
        update_bot(&game, argv[0]);

        BeginDrawing();
        ClearBackground(ui_background);
        DrawText("ECE453 / CHESS LAB", BOARD_X, 24, 28, ui_accent);
        DrawText("YOUR ENGINE. YOUR BOT.", PANEL_X, 30, 17, ui_muted);
        ui_button(new_game_button, "NEW GAME [R]", true);
        ui_button(undo_button, "UNDO [U]", game.history_count > 0);
        ui_button(minus_button, "-", game.depth > 1);
        ui_button(plus_button, "+", game.depth < INT_MAX);
        DrawRectangleRec(depth_field, (Color){16,29,21,255});
        DrawRectangleLinesEx(depth_field, 1, game.editing_depth ? ui_warning : ui_accent);
        DrawText(game.editing_depth ? TextFormat("%s_  / Enter", game.depth_text)
                                   : TextFormat("MAX PLY   %d", game.depth),
                 depth_field.x+12, depth_field.y+13, 18, ui_text);
        ui_button(time_minus, "-", game.time_ms > 0);
        ui_button(time_plus, "+", game.time_ms < INT_MAX);
        DrawRectangleRec(time_field, (Color){16,29,21,255});
        DrawRectangleLinesEx(time_field, 1, game.editing_time ? ui_warning : ui_accent);
        DrawText(game.editing_time ? TextFormat("%s_ ms / Enter", game.depth_text)
            : game.time_ms ? TextFormat("BUDGET %d ms", game.time_ms) : "BUDGET 0 / UNLIMITED",
            time_field.x+10,time_field.y+6,14,ui_text);

        const char *status = game.state.game_result ? ui_result(&game.state)
            : game.worker.running ? "BLACK / BOT THINKING..."
            : game.bot_failed ? "BOT STOPPED"
            : "WHITE / YOUR TURN";
        DrawText(status, BOARD_X, 121, 18,
                 game.state.game_result ? ui_warning : ui_accent);
        ui_board(&game.state, game.selected, game.last_move, game.has_last_move);
        ui_evaluation(game.eval_score);
        ui_stats(&game.worker, game.depth, game.bot_failed);
        uint8_t captured[2][32];
        int counts[2] = {0};
        for(int i = 0; i < game.history_count; i++){
            uint8_t piece = game.history[i].captured;
            if(piece && counts[!(piece>>3)] < 32){
                int captor = !(piece>>3);
                captured[captor][counts[captor]++] = piece;
            }
        }
        DrawText("BLACK TOOK",BOARD_X+320,124,11,ui_muted);
        ui_captures(captured[BLACK],counts[BLACK],BOARD_X+400,115,176);
        DrawText("WHITE TOOK",BOARD_X,756,12,ui_muted);
        ui_captures(captured[WHITE],counts[WHITE],BOARD_X+90,746,BOARD_SIZE-90);
        DrawText(game.message ? game.message : game.state.game_result
                             ? "Game over. Choose New Game to play again."
                             : "Click a piece, then its destination. No move hints.",
                 BOARD_X, 775, 16, game.message ? ui_warning : ui_text);
        DrawText("Click limits to type. Shift +/-: 10 steps. Changing limits restarts the search.",
                 BOARD_X, WINDOW_HEIGHT-25, 14, ui_muted);
        if(game.promotion_from >= 0) ui_promotion(&game.state);
        ui_bot_menu(bot_field, &game.bot_choice);
        EndDrawing();
    }
    bot_worker_cancel(&game.worker);
    CloseWindow();
    return 0;
}

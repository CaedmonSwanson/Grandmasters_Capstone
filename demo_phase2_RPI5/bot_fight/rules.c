// Adapt coordinate moves to your special-move types and record standard SAN.
#define _POSIX_C_SOURCE 200809L
#include "rules.h"
#include <stdio.h>

void fight_board_init(FightBoard *board){
    *board = (FightBoard){0};
    chess_init(&board->state);
}

void fight_move_text(chess_move_t move, char text[6]){
    text[0] = 'a' + (move.from & 7);
    text[1] = '1' + (move.from >> 3);
    text[2] = 'a' + (move.to & 7);
    text[3] = '1' + (move.to >> 3);
    text[4] = '\0'; text[5] = '\0';
    if(move.type >= 1 && move.type <= 4) text[4] = " nbrq"[move.type];
}

bool fight_parse_move(chess_state_t *state, const char *text, chess_move_t *move){
    chess_move_list_t legal;
    generate_legal_moves(state, &legal);
    for(int i = 0; i < legal.count; i++){
        char candidate[6];
        fight_move_text(legal.moves[i], candidate);
        if(strcmp(text, candidate) == 0){ *move = legal.moves[i]; return true; }
    }
    return false;
}

static void san_before(chess_state_t *state, chess_move_t move,
                       const chess_move_list_t *legal, char text[16]){
    if(move.type == 16 || move.type == 17){
        snprintf(text, 16, "%s", move.type == 16 ? "O-O" : "O-O-O");
        return;
    }
    int piece = state->board[move.from] & 7;
    bool capture = state->board[move.to] != EMPTY || move.type == 32;
    int length = 0;
    if(piece != PAWN){
        text[length++] = " PNBRQK"[piece];
        bool other = false, same_file = false, same_rank = false;
        for(int i = 0; i < legal->count; i++){
            chess_move_t alternative = legal->moves[i];
            if(alternative.to != move.to || alternative.from == move.from) continue;
            if((state->board[alternative.from] & 7) != piece) continue;
            other = true;
            same_file |= (alternative.from & 7) == (move.from & 7);
            same_rank |= (alternative.from >> 3) == (move.from >> 3);
        }
        if(other){
            if(!same_file || same_rank) text[length++] = 'a' + (move.from & 7);
            if(same_file) text[length++] = '1' + (move.from >> 3);
        }
    }
    else if(capture) text[length++] = 'a' + (move.from & 7);
    if(capture) text[length++] = 'x';
    text[length++] = 'a' + (move.to & 7);
    text[length++] = '1' + (move.to >> 3);
    if(move.type >= 1 && move.type <= 4){
        text[length++] = '=';
        text[length++] = " NBRQ"[move.type];
    }
    text[length] = '\0';
}

// Only proven dead-material cases. K+NN vs K is NOT automatically dead.
static bool dead_material(const chess_state_t *state){
    if(state->piece_bitmask[0] || state->piece_bitmask[3] || state->piece_bitmask[4]) return false;
    uint64_t knights = state->piece_bitmask[1], bishops = state->piece_bitmask[2];
    if(bishops == 0) return __builtin_popcountll(knights) <= 1;
    if(knights != 0) return false;
    uint64_t dark = UINT64_C(0x55aa55aa55aa55aa);
    return (bishops & dark) == 0 || (bishops & ~dark) == 0;
}

bool fight_board_play(FightBoard *board, chess_move_t move){
    chess_state_t *state = &board->state;
    if(state->game_result != 0 || board->count >= FIGHT_MAX_PLIES) return false;
    chess_move_list_t legal;
    generate_legal_moves(state, &legal);
    bool valid = false;
    for(int i = 0; i < legal.count; i++){
        chess_move_t item = legal.moves[i];
        if(item.from == move.from && item.to == move.to && item.type == move.type) valid = true;
    }
    if(!valid) return false;
    bool reset_clock = (state->board[move.from] & 7) == PAWN ||
                       state->board[move.to] != EMPTY || move.type == 32;
    char *san = board->san[board->count];
    san_before(state, move, &legal, san);
    if(!make_move(state, move)) return false;
    fight_move_text(move, board->uci[board->count]);
    board->count++;
    board->halfmove_clock = reset_clock ? 0 : board->halfmove_clock+1;
    // Preserve mate/stalemate/repetition from your engine first.
    if(state->game_result == 0){
        int reason = dead_material(state) ? 5 : board->halfmove_clock >= 100 ? 4
                     : board->count >= FIGHT_MAX_PLIES ? 6 : 0;
        if(reason){ state->game_result = 3; state->game_reason = (uint8_t)reason; }
    }
    chess_move_t unused = {0};
    if(under_attack(state, state->king_sq[state->turn], unused, false)){
        strcat(san, state->game_reason == 1 ? "#" : "+");
    }
    return true;
}

bool fight_opening_play(FightBoard *board, const char *moves){
    fight_board_init(board);
    char copy[1024];
    snprintf(copy, sizeof(copy), "%s", moves);
    char *save;
    for(char *text = strtok_r(copy, " ", &save); text; text = strtok_r(NULL, " ", &save)){
        chess_move_t move;
        if(!fight_parse_move(&board->state, text, &move) || !fight_board_play(board, move)) return false;
    }
    return board->state.game_result == 0;
}

void fight_position_text(const FightBoard *board, char text[4096]){
    size_t used = 0;
    text[0] = '\0';
    for(int i = 0; i < board->count; i++){
        int count = snprintf(text+used, 4096-used, "%s%s", i ? " " : "", board->uci[i]);
        used += (size_t)count;
    }
}

const char *fight_result_reason(const chess_state_t *state){
    switch(state->game_reason){
        case 1: return "Checkmate";
        case 2: return "Stalemate";
        case 3: return "Threefold repetition";
        case 4: return "50-move rule";
        case 5: return "Dead material";
        case 6: return "512-ply match cap";
        default: return "Active";
    }
}

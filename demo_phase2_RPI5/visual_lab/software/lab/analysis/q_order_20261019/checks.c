#include "chess.h"
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){
    zobrist_init();
    srand(45319);
    int checked = 0;
    for(int game = 0; game < 150; game++){
        chess_state_t state;
        chess_init(&state);
        for(int ply = 0; ply < 150; ply++){
            chess_move_list_t moves;
            generate_legal_moves(&state, &moves);
            chess_state_t before = state;
            assert(has_any_legal_move(&state) == (moves.count != 0));
            assert(memcmp(&before, &state, offsetof(chess_state_t, repetition_keys)) == 0);
            checked++;
            if(moves.count == 0 || state.game_result != 0) break;
            make_bot_move(&state, moves.moves[rand() % moves.count]);
        }
    }
    printf("PASS legal-existence equivalence and board restoration: %d random reachable positions\n", checked);
}

#ifndef FIGHT_RULES_H
#define FIGHT_RULES_H
#include "../chess.h"

enum {FIGHT_MAX_PLIES = 512};
// Match bookkeeping stays outside your chess engine/search.
typedef struct {
    chess_state_t state;
    char uci[FIGHT_MAX_PLIES][6];
    char san[FIGHT_MAX_PLIES][16];
    int count, halfmove_clock;
} FightBoard;

void fight_board_init(FightBoard *board);
void fight_move_text(chess_move_t move, char text[6]);
bool fight_parse_move(chess_state_t *state, const char *text, chess_move_t *move);
bool fight_board_play(FightBoard *board, chess_move_t move);
bool fight_opening_play(FightBoard *board, const char *moves);
void fight_position_text(const FightBoard *board, char text[4096]);
const char *fight_result_reason(const chess_state_t *state);
#endif

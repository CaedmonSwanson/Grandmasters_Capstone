#include "chess.h"
#include "search.h"
#include <math.h>


#define FLIP(sq) ((sq)^56)


// Public function declarations
void init_piece_tables();
int piece_table_eval(const chess_state_t *state);
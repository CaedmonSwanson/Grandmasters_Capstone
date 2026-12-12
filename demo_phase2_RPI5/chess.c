/**
 * @file chess.c
 * @author Caedmon Swanson
 * @brief
 *
 * @version 0.2
 * 
 * Handcoded chess game state engine. Designed to be lightweight and high performance for certain public functions,
 * namely generate_legal_moves() to list all legal moves for bots. Initial version is designed to control core
 * engine mechanics with some lightweight basic bot interface, later rounds will include a deeper toolset, taylored
 * to provide futher optimization for certain algorithms, implementing Zobrist hashing for example. System is designed
 * around a dense data structures, uint64_t piece_bitmask[6] which stores bitmasks per piece type (both colors), 
 * uint64_t color_bitmask[2] for piece colors, then also seperately a uint8_t board[64] which contains both, generally
 * quite useful, allows any square to be looked up. Both are used and maintained throughout, total of ~130 bytes for a
 * game state position, so you can store a few million board states in device memory (8GB RPI).
 * 
 * Last key consideration is the operations themselves, primarily raw bit shifting, masking, and only very limited fixed
 * power of 2 multiplications which compliers optimize for. Any loops are heavily critiqued and should be running optimal
 * code, intial draft relied on a heavy king safety check to filter all possible moves, 415 ns to generate all legal moves
 * from a position (300 unique position avg), but the king safety check was doing 8-directional ray scans for checks
 * for every canidate move, a more optimized under_check_vectors() which only considered new open lines cut the time from
 * 415ns down to 150ns, permitting roughly 2.6 times as many positions to be searched. 
 *
 * @version 0.3
 * Added support for castling, pawn promition, and en-passant. Also added end check for checkmate and stalemate, although only
 * through the slower player make_move() as doing checkmate and stalemate checks every time in make_bot_move() would slow down
 * search pretty drastically, instead search will need to manually check for checkmate/stalemate by seeing if generate_legal_moves()
 * returns an empty list, which is prefered since that needs to be called once per search node anyways.
 * 
 * @version 0.4
 * Created undo_bot_move() which allows bots to much more rapidly traverse search trees, copying entire board states at each
 * node would add up, instead we can just revert moves so a single copy of the chess state can be reused for an entire tree
 * traversal, means in the future parallel threads can be used much more effectively. Also added the 3-repeat position draw
 * condition, that is the last major rule needed, at this point all logic has been thoroughly checked across hundreds of 
 * thousands of positions, pretty confident it's a stable system with no flaws (AI assisted in checking but not patching bugs).
 * 
 * 
 * @date 2025-10-02
 *
 *
 */

#include "chess.h"

// Forward declaration
static uint8_t repetition_ep(chess_state_t *state);


/********************* Private functions *************************/


// Static pseudo-random keys used for Zobrist hashing, color, piece and square
static uint64_t piece_keys[2][6][64];
static uint64_t side_key;        // XOR in when Black is to move
static uint64_t castle_keys[16]; // castling-rights combination
static uint64_t ep_keys[8];      // legal en-passant file

static uint64_t random_state = UINT64_C(453);

// Pseudo-random number generator
static uint64_t random_u64(void){
    uint64_t z = (random_state += UINT64_C(0x9e3779b97f4a7c15));

    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);

    return z ^ (z >> 31);
}

void zobrist_init(void){
    // Init piece_keys
    for(int color = 0; color < 2; color++){
        for(int type = 0; type < 6; type++){
            for(int sq = 0; sq < 64; sq++){
                piece_keys[color][type][sq] = random_u64();
            }
        }
    }

    // init other keys:
    side_key = random_u64();

    for(int i = 0; i < 16; i++){
        castle_keys[i] = random_u64();
    }
    
    for(int i = 0; i < 8; i++){
        ep_keys[i] = random_u64();
    }
}

// Zobrist hashing function
static uint64_t zobrist_hash(chess_state_t *chess_state){
    // We XOR the key with the pseudo-random number associated with every possiblity
    uint64_t key = 0;

    for(int sq = 0; sq < 64; sq++){
        uint8_t piece = chess_state->board[sq];
        if(piece == EMPTY) continue; // Skip empty squares

        // XOR piece_keys value associated with this piece
        key ^= piece_keys[piece>>3][(piece&7) - 1][sq];
    }

    // XOR with side_key if it's black's turn
    if(chess_state->turn == BLACK) key ^= side_key;

    // XOR with castling rights
    key ^= castle_keys[chess_state->castling_rights];

    // XOR en-passent if there is one
    if(chess_state->en_passant_sq != 0){
        // Only distinguish EP when it changes the legal moves
        uint8_t ep = repetition_ep(chess_state);
        if(ep != 0){
            key ^= ep_keys[ep & 7]; // File: A=0 through H=7
        }
    }
    
    return key;
}

// Incremental zobrist hashing, avoids rescanning all 64 squares to compute the zobrist hash
// every time a move is made
static void set_square(chess_state_t *state, uint64_t *key, int sq, uint8_t new_piece){
    uint8_t old_piece = state->board[sq];

    // Remove whatever occupied this square
    if(old_piece != EMPTY){
        *key ^= piece_keys[old_piece >> 3][(old_piece & 7) - 1][sq];
    }

    // Add whatever now occupies this square
    if(new_piece != EMPTY){
        *key ^= piece_keys[new_piece >> 3][(new_piece & 7) - 1][sq];
    }

    state->board[sq] = new_piece;
}


// Returns if en-passant is actually possible in a chess state. Used by repetion_key()
// Needed because 
static uint8_t repetition_ep(chess_state_t *state){
    int ep = state->en_passant_sq;
    if(ep == 0) return 0;

    // At most two neighboring pawns could capture
    for(int offset = -1; offset <= 1; offset += 2){
        int from = ep + offset;
        if(from < 0 || from >= 64) continue;
        if((from >> 3) != (ep >> 3)) continue;
        if(state->board[from] != (PAWN | (state->turn << 3))){
            continue;
        }

        int to = ep + (state->turn == WHITE ? 8 : -8);
        chess_move_t move = {(uint8_t)from, (uint8_t)to, 32};

        // Check en-passant is legal, might open king check
        if(!under_attack(state, state->king_sq[state->turn], move, true)){
            return (uint8_t)ep;
        }
    }

    return 0;
}

// Creates piece_bitmask and color_bitmask from board, only called during init not regularly
static void build_bitmasks(chess_state_t *chess_state){
    for(int sq = 0; sq < 64; sq++){
        if(chess_state->board[sq] != EMPTY){
            chess_state->piece_bitmask[(chess_state->board[sq] & 7)-1] |= UINT64_C(1) << sq; // Bits [0,2] hold piece type
            chess_state->color_bitmask[(chess_state->board[sq] & 8) >> 3] |= UINT64_C(1) << sq;     // Bit 3 holds color
        }
    }
}

// Private helper function to add all legal moves along a path. Pass the direction:
// horizontal = {+/- 1, 0}, vertical = {0, +/- 1} or diagonal {+/- 1, +/- 1}
// Note that direction is delta {x, y} = {col, row}
// We tranverse the board in this direction until we hit a piece, which may be captured given the color.
// All squares visited on the path are added to *legal_moves, checks for king safety not done here
void add_path_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves, uint8_t square, int8_t direction[2]){
    // 7 squares is the most we will ever traverse
    for(int i = 1; i < 8; i++){
        int8_t row = (square >> 3) + i*direction[1];
        int8_t col = (square & 7) + i*direction[0];
        if(row < 0 || row > 7 || col < 0 || col > 7) break; // Out of board, we've finished the path

        // Legal move if square is empty
        if(chess_state->board[square + i*direction[0] + i*8*direction[1]] == EMPTY){
            legal_moves->moves[legal_moves->count].from = square;
            legal_moves->moves[legal_moves->count].to = square + i*direction[0] + i*8*direction[1];
            legal_moves->moves[legal_moves->count].type = 0;
            legal_moves->count++;
        }
        // If piece is occupying square, legal if enemy piece and we can capture:
        else{
            // If the enemy bitmap (color_bitmask[!chess_state->turn]) has a 1 for the target square (square + i*direction[0] + i*8*direction[1])
            // then it is a piece we can capture, legal move, otherwise we're blocked and search has ended
            if(chess_state->color_bitmask[!chess_state->turn] & (UINT64_C(1) << (square + i*direction[0] + i*8*direction[1]))){
                legal_moves->moves[legal_moves->count].from = square;
                legal_moves->moves[legal_moves->count].to = square + i*direction[0] + i*8*direction[1];
                legal_moves->moves[legal_moves->count].type = 0;
                legal_moves->count++;
            }
            
            break; // Friendly piece or enemy piece, done with our path search
            
        }
    }
}


// Private helper funtion to generate all legal moves for a piece on square. Adds all possible moves for piece on square 
// to the buffer *legal_moves, no "king is in check?" done here, that final pass is done in generate_legal_moves
void generate_piece_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves, uint8_t square){
    uint8_t piece = chess_state->board[square];
    int8_t row = square >> 3;
    int8_t col = square & 7;
    int8_t enemy = (chess_state->turn == WHITE) ? BLACK : WHITE;

    int8_t directions[8][2] = {
        {-1, 0},
        {1, 0},
        {0, -1},
        {0, 1},
        {-1, 1},
        {-1, -1},
        {1, -1},
        {1, 1}
    };
 
    switch(piece & 7){ // &7 removes piece color
        case PAWN: {
            int8_t dir = (chess_state->turn == WHITE) ? 1 : -1;

            // If square infront of pawn is free, legal move:
            if(chess_state->board[square + (8*dir)] == EMPTY){
                // Promotion:
                if((row == 6 && dir == 1) || (row == 1 && dir == -1)){
                    // Add 4 legal moves, one per promotion choice:
                    for(uint8_t prom_choice = 1; prom_choice <= 4; prom_choice ++){
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = square + (8*dir);
                        legal_moves->moves[legal_moves->count].type = prom_choice; 
                        legal_moves->count++;
                    }
                    
                }
                else{
                    legal_moves->moves[legal_moves->count].from = square;
                    legal_moves->moves[legal_moves->count].to = square + (8*dir);
                    legal_moves->moves[legal_moves->count].type = 0;
                    legal_moves->count++;
                }

                // If pawn is on home row and square 2 rows up is empty, legal move:
                if(((row == 1 && dir == 1) || (row == 6 && dir == -1)) && chess_state->board[square + (16*dir)] == EMPTY){
                    legal_moves->moves[legal_moves->count].from = square;
                    legal_moves->moves[legal_moves->count].to = square + (16*dir);
                    legal_moves->moves[legal_moves->count].type = 0;
                    legal_moves->count++;
                }
            }

            // Check for legal captures on diagonals:
            for(int diagonal = -1; diagonal <= 1; diagonal += 2){ // two possible diagonal moves
                // Check if diagonal move is in bounds and there is an enemy piece on that square
                if(col + diagonal >= 0 && col + diagonal < 8 && chess_state->color_bitmask[enemy]&(UINT64_C(1) << (square + (8*dir) + diagonal))){
                    if((row == 6 && dir == 1) || (row == 1 && dir == -1)){
                        // Add 4 legal moves, one per promotion choice:
                        for(uint8_t prom_choice = 1; prom_choice <= 4; prom_choice++){
                            legal_moves->moves[legal_moves->count].from = square;
                            legal_moves->moves[legal_moves->count].to = square + (8*dir) + diagonal;
                            legal_moves->moves[legal_moves->count].type = prom_choice; 
                            legal_moves->count++;
                        }
                    }
                    // Normal capture
                    else{
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = square + (8*dir) + diagonal;
                        legal_moves->moves[legal_moves->count].type = 0;
                        legal_moves->count++;
                    }
                }
            }

            // Check for legal en-passant:
            // If recorded as available and it's on a neighboring column, then it's a possible move
            // Note en-passant clears after 1 turn, cleared/set in make_move
            if((chess_state->en_passant_sq == square-1 || chess_state->en_passant_sq == square+1) &&
            ((chess_state->en_passant_sq >> 3) == (square >> 3))){ // col and rank check otherwise wrap-around on sides
                legal_moves->moves[legal_moves->count].from = square;
                legal_moves->moves[legal_moves->count].to = chess_state->en_passant_sq + 8*dir;
                // Used so make_move can detect it's a special case and capture:
                legal_moves->moves[legal_moves->count].type = 32; 
                legal_moves->count++;
            }

            break;
        }

        case KNIGHT: {
            // All possible knight moves, offset {col, row}, as in delta {x, y}
            int8_t knight_directions[8][2] = {
                {-2, -1},
                {-2, 1},
                {-1, -2},
                {-1, 2},
                {1, -2},
                {1, 2},
                {2, -1},
                {2, 1}
            };

            // Check all possible moves:
            for(int i = 0; i < 8; i++){
                int8_t col_canidate = col + knight_directions[i][0];
                int8_t row_canidate = row + knight_directions[i][1];

                // If move is within board bounds
                if(row_canidate >= 0 && row_canidate < 8 && col_canidate >= 0 && col_canidate < 8){
                    // If the canidate square is not occupied by friendly piece, legal move:
                    if(!(chess_state->color_bitmask[chess_state->turn]&(UINT64_C(1) << (row_canidate*8 + col_canidate)))){
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = row_canidate*8 + col_canidate;
                        legal_moves->moves[legal_moves->count].type = 0;
                        legal_moves->count++;
                    }
                }
            }

            break;
        }

        case BISHOP: {
            // For all 4 diagonals, add every legal move
            for(int i = 4; i < 8; i++){
                add_path_moves(chess_state, legal_moves, square, directions[i]);
            }

            break;
        }

        case ROOK: {
            // For all 4 horzontal/vertical directions, add every legal move
            for(int i = 0; i < 4; i++){
                add_path_moves(chess_state, legal_moves, square, directions[i]);
            }

            break;
        }
        case QUEEN: {
            // For for all 4 diagonal and all 4 vert/horz directions, add every legal move
            for(int i = 0; i < 8; i++){
                add_path_moves(chess_state, legal_moves, square, directions[i]);
            }

            break;
        }
        case KING: {
            for(int i = 0; i < 8; i++){
                int8_t canidate_row = row + directions[i][1];
                int8_t canidate_col = col + directions[i][0];

                // Check bounds
                if(canidate_row >= 0 && canidate_row < 8 && canidate_col >= 0 && canidate_col < 8){
                    // If canidate square is empty or canidate square is an enemy piece, legal move:
                    if(chess_state->board[canidate_row*8 + canidate_col] == EMPTY || 
                    (chess_state->color_bitmask[!chess_state->turn] & (UINT64_C(1) << (canidate_row*8 + canidate_col)))){
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = canidate_row*8 + canidate_col;
                        legal_moves->moves[legal_moves->count].type = 0;
                        legal_moves->count++;
                    }
                }
            }

            // Sloppy placeholder, does nothing
            chess_move_t temp = {0};

            // Special move: castling, recall castling_rights are stored WK=bit0, WQ=bit1, BK=bit2, BQ=bit3
            // Only possible if not under check:
            if((chess_state->castling_rights & (3u << (2 * chess_state->turn))) &&
            !under_attack(chess_state, chess_state->king_sq[chess_state->turn], temp, false)){
                if(chess_state->castling_rights & (1 + 3*chess_state->turn)){ // bit 0 or 2 (1 or 4)
                    // King side castling available, check if path clear:
                    bool path_clear = true;
                    for(int i = 5; i <= 6; i++){ // Check F and G row 1 or 8 (5,6 or 62,63)
                        // If path is not clear, not possible
                        if(chess_state->board[i + (56*chess_state->turn)] != EMPTY){
                            path_clear = false;
                            break;
                        }

                        // If any of the squares on the path is under attack, invalid
                        if(under_attack(chess_state, i + 56*chess_state->turn, temp, false)){
                            path_clear = false;
                            break;
                        }
                    }

                    // King-side castling valid, add move:
                    if(path_clear){
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = 6 + (56*chess_state->turn);
                        // Used so make_move can detect it's a special case and cmove rook too:
                        legal_moves->moves[legal_moves->count].type = 16; 
                        legal_moves->count++;
                    }
                }

                // Queen side castling:
                if(chess_state->castling_rights & (2 + 6*chess_state->turn)){ // bit 1 or 3
                    // Queen side castling available, check if path clear:
                    bool path_clear = true;
                    for(int i = 1; i <= 3; i++){ // Check C, D row 1 or 8 (1,2,3 or 57,58,59)
                        // If path is not clear, not possible
                        if(chess_state->board[i + (56*chess_state->turn)] != EMPTY){
                            path_clear = false;
                            break;
                        }

                        // If any of the squares on the path is under attack, invalid
                        // NOTE: queen-side castling still allowed if B1 or B8 is under attack, but must still be clear
                        if(i != 1 && under_attack(chess_state, i + 56*chess_state->turn, temp, false)){
                            path_clear = false;
                            break;
                        }
                    }

                    // Queen-side castling valid, add move:
                    if(path_clear){
                        legal_moves->moves[legal_moves->count].from = square;
                        legal_moves->moves[legal_moves->count].to = 2 + (56*chess_state->turn);
                        // Used so make_move can detect it's a special case and cmove rook too:
                        legal_moves->moves[legal_moves->count].type = 17; 
                        legal_moves->count++;
                    }
                }

            }

            break;
        }
        default: break; // Invalid
    }
}

// Helper function which makes chess_move_t move if apply_move asserted, and returns if the
// square is under attack
// NOTE: Don't use or edit bitmasks here, temp board edits only, under_attack should never mutate *chess_state
bool under_attack(chess_state_t *chess_state, uint8_t square, chess_move_t move, bool apply_move){
    // Initial performance testing showed memcpy was potencial biggest bottleneck, instead 
    // just carefully track and restore game state (NO BITMASKS)
    uint8_t to_piece;
    
    if(apply_move){
        to_piece = chess_state->board[move.to];
        chess_state->board[move.to] = chess_state->board[move.from];
        chess_state->board[move.from] = EMPTY;

        // Remove captured pawn for en-passant
        if(move.type == 32){
            chess_state->board[chess_state->en_passant_sq] = EMPTY; // Will restore later
        }
    }

    // Note: V1 of this function was under_check, generalized for all squares now
    int8_t king_row = square >> 3;
    int8_t king_col = square & 7;
    
    uint8_t enemy = chess_state->turn == WHITE ? BLACK : WHITE;

    // Cheap inital check for pawns, 2 square check:
    int8_t pawn_attack_row = king_row + (enemy == WHITE ? -1 : 1);
    if(pawn_attack_row >= 0 && pawn_attack_row < 8){ // If possible attack row is in bounds
        for(int col_delta = -1; col_delta <= 1; col_delta += 2){ // Check both diagonals
            // If diagonal in bounds, and if there's a pawn, and if it's an enemy pawn, we're in check
            if(col_delta+king_col >= 0 && col_delta+king_col < 8 &&
                (chess_state->board[pawn_attack_row*8 + col_delta+king_col]&7) == PAWN &&
                (chess_state->board[pawn_attack_row*8 + col_delta+king_col] >> 3) == enemy) goto restore_return;
        }
    }

    // All possible horz/vert/diag directions to scan
    int8_t directions[8][2] = {
        {-1, 0},
        {1, 0},
        {0, -1},
        {0, 1},
        {-1, 1},
        {-1, -1},
        {1, -1},
        {1, 1}
    };

    // Scan outward from the king in all directions, seeing if any enemy piece is on a path
    for(int dir = 0; dir < 8; dir++){
        for(int i = 1; i < 8; i++){ // Max 7 squares scanned in each dir
            int8_t row = king_row + i*directions[dir][1];
            int8_t col = king_col + i*directions[dir][0];

            if(row < 0 || row > 7 || col < 0 || col > 7) break; // Out of bounds

            // Piece on the path:
            if(chess_state->board[row*8 + col] != EMPTY){
                // Enemy, check for check:
                if(chess_state->board[row*8 + col] >> 3 == enemy){
                    switch(chess_state->board[row*8 + col] & 7){ // &7 removes color
                        case PAWN: {
                            break; // Already checked for attacking pawns, so here it must be blocking path
                        }
                        case ROOK: {
                            if(dir <= 3) goto restore_return; // Horz/vert, rook is attacking king
                            break;
                        }
                        case BISHOP: {
                            if(dir >= 4) goto restore_return; // Diagonal, bishop is attacking king
                            break;
                        }
                        case QUEEN: {
                            goto restore_return; // Queen can check king on all directions
                        }
                        case KING: {
                            if (i == 1) goto restore_return; // King touching king, counts as a check here (invalid move)
                            break;
                        }

                        default: break;
                    }
                }

                break; // Friendly or enemy piece blocking any further path check on directions[dir]
            }
        }
    }
    
    // Knights
    int8_t knight_directions[8][2] = {
        {-1, 2},
        {-1, -2},
        {1, 2},
        {1, -2},
        {-2, -1},
        {-2, 1},
        {2, -1},
        {2, 1}
    };

    // Check all possible knight attack positions
    for(int8_t dir = 0; dir < 8; dir++){
        int8_t row = king_row + knight_directions[dir][1];
        int8_t col = king_col + knight_directions[dir][0];

        // Enemy knight on the square
        if(row >= 0 && row < 8 && col >= 0 && col < 8 && 
            (chess_state->board[row*8 + col]&7) == KNIGHT && 
            (chess_state->board[row*8 + col] >> 3) == enemy) goto restore_return;
    }

    // Done with check search, no possible checks, restore game state precisely
    if(apply_move){
        chess_state->board[move.from] = chess_state->board[move.to];
        chess_state->board[move.to] = to_piece;

        // Restore pawn if we took one via en_passant
        if(move.type == 32){
            chess_state->board[chess_state->en_passant_sq] = PAWN | ((!chess_state->turn) << 3);
        }
    }

    // No need to restore chess_state->king_sq since we used a private temp copy

    // No checks found
    return false;

    restore_return:
        // Found check, restore and return true
        if(apply_move){
            chess_state->board[move.from] = chess_state->board[move.to];
            chess_state->board[move.to] = to_piece;

            // Restore pawn if we took one via en_passant
            if(move.type == 32){
                chess_state->board[chess_state->en_passant_sq] = PAWN | ((!chess_state->turn) << 3);
            }
        }
        return true;
}

// Helper function designed to help optimize iterative under check searches. Applies move to *chess_state, and
// and populates *attack_vectors
void get_attack_vectors(chess_state_t *chess_state, chess_attack_vectors_t *attack_vectors, uint8_t square, chess_move_t move, bool apply_move){
    attack_vectors->count = 0; // Clear vectors
    
    uint8_t to_piece;

    if(apply_move){
        to_piece = chess_state->board[move.to];
        
        chess_state->board[move.to] = chess_state->board[move.from];
        chess_state->board[move.from] = EMPTY;
    }

    // Note, V1 of this was meant to just check for attacks on king (check), updated to be
    // more general now for any square but still uses the term king

    int8_t king_row = square >> 3;
    int8_t king_col = square & 7;
    
    uint8_t enemy = chess_state->turn == WHITE ? BLACK : WHITE;

    // Cheap inital check for pawns, 2 square check:
    int8_t pawn_attack_row = king_row + (enemy == WHITE ? -1 : 1);
    if(pawn_attack_row >= 0 && pawn_attack_row < 8){ // If possible attack row is in bounds
        for(int col_delta = -1; col_delta <= 1; col_delta += 2){ // Check both diagonals
            // If diagonal in bounds, and if there's a pawn, and if it's an enemy pawn, we're in check
            if(col_delta+king_col >= 0 && col_delta+king_col < 8 &&
                (chess_state->board[pawn_attack_row*8 + col_delta+king_col]&7) == PAWN &&
                (chess_state->board[pawn_attack_row*8 + col_delta+king_col] >> 3) == enemy){
                    attack_vectors->vector_squares[attack_vectors->count] = pawn_attack_row*8 + col_delta+king_col;
                    attack_vectors->count++;
                }
        }
    }

    // All possible horz/vert/diag directions to scan
    int8_t directions[8][2] = {
        {-1, 0},
        {1, 0},
        {0, -1},
        {0, 1},
        {-1, 1},
        {-1, -1},
        {1, -1},
        {1, 1}
    };

    // Scan outward from the king in all directions, seeing if any enemy piece is on a path
    for(int dir = 0; dir < 8; dir++){
        for(int i = 1; i < 8; i++){ // Max 7 squares scanned in each dir
            int8_t row = king_row + i*directions[dir][1];
            int8_t col = king_col + i*directions[dir][0];

            if(row < 0 || row > 7 || col < 0 || col > 7) break; // Out of bounds

            // Piece on the path:
            if(chess_state->board[row*8 + col] != EMPTY){
                // Enemy, check for check:
                if(chess_state->board[row*8 + col] >> 3 == enemy){
                    switch(chess_state->board[row*8 + col] & 7){ // &7 removes color
                        case PAWN: {
                            break; // Already checked for attacking pawns, so here it must be blocking path
                        }
                        case ROOK: {
                            // Horz/vert, rook is attacking king
                            if(dir <= 3){
                                attack_vectors->vector_squares[attack_vectors->count] = row*8 + col;
                                attack_vectors->count++;
                            }
                            break;
                        }
                        case BISHOP: {
                            // Diagonal, bishop is attacking king
                            if(dir >= 4){
                                attack_vectors->vector_squares[attack_vectors->count] = row*8 + col;
                                attack_vectors->count++;
                            }
                            break;
                        }
                        case QUEEN: {
                            attack_vectors->vector_squares[attack_vectors->count] = row*8 + col;
                            attack_vectors->count++;
                            break;
                        }
                        case KING: {
                            // King touching king, counts as a check here (invalid move)
                            if (i == 1){
                                attack_vectors->vector_squares[attack_vectors->count] = row*8 + col;
                                attack_vectors->count++;
                            }
                            break;
                        }

                        default: break;
                    }
                }

                break; // Friendly or enemy piece blocking any further path check on directions[dir]
            }
        }
    }
    
    // Knights
    int8_t knight_directions[8][2] = {
        {-1, 2},
        {-1, -2},
        {1, 2},
        {1, -2},
        {-2, -1},
        {-2, 1},
        {2, -1},
        {2, 1}
    };

    // Check all possible knight attack positions
    for(int8_t dir = 0; dir < 8; dir++){
        int8_t row = king_row + knight_directions[dir][1];
        int8_t col = king_col + knight_directions[dir][0];

        // Enemy knight on the square
        if(row >= 0 && row < 8 && col >= 0 && col < 8 && 
            (chess_state->board[row*8 + col]&7) == KNIGHT && 
            (chess_state->board[row*8 + col] >> 3) == enemy){
                attack_vectors->vector_squares[attack_vectors->count] = row*8 + col;
                attack_vectors->count++;
            }
    }

    if(apply_move){
        // Done with check search, restore game state precisely
        chess_state->board[move.from] = chess_state->board[move.to];
        chess_state->board[move.to] = to_piece;
    }
}


// A higher performance loop of the under_check function. Key insight is that full path check
// search for every iteration is redundant, 90% of path results will be identical, all that changes
// is the chosen move, so we search exclusively for checks along known check_vectors which might have
// changed between iterations.
void under_check_vectors(chess_state_t *chess_state, chess_move_list_t *canidate_moves){
    if(canidate_moves->count == 0) return; // No canidate moves?

    uint16_t keep = 0;

    bool under_check_base = under_attack(chess_state, chess_state->king_sq[chess_state->turn], canidate_moves->moves[0], false);

    // Check all moves
    for(uint16_t move_i = 0; move_i < canidate_moves->count; move_i++){
        
        // If the king moved, or the king was already under check, or en-passant, we need to do a full path search
        if((chess_state->board[canidate_moves->moves[move_i].from]&7) == KING || under_check_base || canidate_moves->moves[move_i].type == 32){
             uint8_t king_pos = (chess_state->board[canidate_moves->moves[move_i].from] & 7) == KING ? canidate_moves->moves[move_i].to : chess_state->king_sq[chess_state->turn];

            // Check for sure if legal move (full ray search):
            if(!under_attack(chess_state, king_pos, canidate_moves->moves[move_i], true)){
                canidate_moves->moves[keep] = canidate_moves->moves[move_i];
                keep++;
            }
        }
        // Not under check before, non king piece moved, we only need to check a single vector opened be old piece
        else{
            // Get the move.from col and row deltas to king
            int8_t dr = (canidate_moves->moves[move_i].from >>3) - (chess_state->king_sq[chess_state->turn] >> 3);
            int8_t dc = (canidate_moves->moves[move_i].from & 7) - (chess_state->king_sq[chess_state->turn] & 7);
             
            bool aligned = dr == 0 || dc == 0 || abs(dr) == abs(dc);

            // We may only be in check if the piece that moved was aligned with the king,
            // and there may only be a single possible attack vector along that path which was opened
            if(aligned){
                // Save temp to_piece and execute the move
                uint8_t to_piece = chess_state->board[canidate_moves->moves[move_i].to];
                chess_state->board[canidate_moves->moves[move_i].to] = chess_state->board[canidate_moves->moves[move_i].from];
                chess_state->board[canidate_moves->moves[move_i].from] = EMPTY;

                // Convert delta offsets to {0, -1, 1} for vector scan
                dr = (dr > 0) - (dr < 0);
                dc = (dc > 0) - (dc < 0);

                // Start ray search along the path 
                for(uint8_t step = 1; step <= 8; step++){
                    // Note: we start ray search from king, not from move.from, because
                    // there may be another blocking piece between king and move.from
                    uint8_t piece_row = (chess_state->king_sq[chess_state->turn] >> 3) + dr*step;
                    uint8_t piece_col = (chess_state->king_sq[chess_state->turn] & 7) + dc*step;
                    
                    // If we're out of bounds, then no check on this vector
                    if(piece_row < 0 || piece_row >= 8 || piece_col < 0 || piece_col >= 8){
                        canidate_moves->moves[keep] = canidate_moves->moves[move_i];
                        keep++;
                        break; // Exit step loop
                    }
                    uint8_t piece = chess_state->board[(piece_row << 3) + piece_col];
                    
                    // Hey there's a piece
                    if((piece & 7) != EMPTY){
                        // If the piece is friendly, it's blocking vector ray, cannot be in check
                        if((piece >> 3) == chess_state->turn){
                            canidate_moves->moves[keep] = canidate_moves->moves[move_i];
                            keep++;
                            break; // Exit step loop
                        }
                        // Enemy piece, check if it's able to attack on this vector
                        else{
                            // Ignoring checks from pawns, kings and knights, since any check from one of those
                            // would not apply here, this is a vector we're checking, ranged
                            // attacks only, pawn, king or knight check would be caught in the first
                            // get_check_vectors() call at the top of this function
                            
                            // We check for inverse here, enter this statement IFF the enemy piece is
                            // once which cannot check us along {dr, dc} vector, otherwise we're in check,
                            // falling through without incrementing keep
                            if(((piece&7) == ROOK && (dc != 0 && dr != 0)) ||        // Rook but it's on a diagonal
                                ((piece&7) == BISHOP && (dc == 0 || dr == 0)) ||     // Bishop but it's on horz/vert
                                (piece&7) == PAWN || (piece&7) == KNIGHT || (piece&7) == KING){ // As long as not queen
                                    // Enemy piece blocking ray, valid move:
                                    canidate_moves->moves[keep] = canidate_moves->moves[move_i];
                                    keep++;
                                    break; // Exit step loop
                                }
                        
                            // Enemy peice is checking us, fall through without incrementing keep and saving move
                            break;
                        }
                    }
                }

                // Restore board state
                chess_state->board[canidate_moves->moves[move_i].from] = chess_state->board[canidate_moves->moves[move_i].to];
                chess_state->board[canidate_moves->moves[move_i].to] = to_piece;
            }
            // Not aligned, no checks possible, legal move:
            else{
                canidate_moves->moves[keep] = canidate_moves->moves[move_i];
                keep++;
            }
        }
    }
        

    // Done with all check searches, update legal count
    canidate_moves->count = keep;
}



/************************* Public functions ************************/
// Default chess setup position
void chess_init(chess_state_t *chess_state)
{
    memset(chess_state, 0, sizeof(*chess_state));
    
    chess_state->turn = WHITE;
    chess_state->game_result = 0;
    chess_state->game_reason = 0;
    chess_state->castling_rights = 15; // 15 = 0x0000_1111 which is both sides have rights

    // New board pieces
    chess_state->board[0] = chess_state->board[7] = chess_state->board[56] = chess_state->board[63] = ROOK;
    chess_state->board[1] = chess_state->board[6] = chess_state->board[57] = chess_state->board[62] = KNIGHT;
    chess_state->board[2] = chess_state->board[5] = chess_state->board[58] = chess_state->board[61] = BISHOP;
    chess_state->board[3] = chess_state->board[59] = QUEEN;
    chess_state->board[4] = chess_state->board[60] = KING;

    for (int col = 0; col < 8; col++) {
        chess_state->board[8+col] = PAWN | (WHITE << 3); // White pawns
        chess_state->board[48+col] = PAWN | (BLACK << 3); // Black pawns
    }

    // Caching king positions useful for searches and checks
    chess_state->king_sq[0] = 4;
    chess_state->king_sq[1] = 60;

    // Set piece colors (pawns already done)
    for (int col = 0; col < 8; col++) {
        chess_state->board[col] = chess_state->board[col] | (WHITE << 3);
        chess_state->board[56+col] = chess_state->board[56+col] | (BLACK << 3);
    }

    // Generate bitmasks
    build_bitmasks(chess_state);

    // Initial position counts as appearance #1
    chess_state->repetition_keys[0] = zobrist_hash(chess_state);
}


// Returns a list of all legal moves for the current player in *chess_state, returned into legal_moves buffer
void generate_legal_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves){
    // Reset buffer counter
    legal_moves->count = 0;

    // Temp copy of color_bitmask
    uint64_t pieces = chess_state->color_bitmask[chess_state->turn];

    // Parse through every piece
    while (pieces != 0) {
        //__builtin_ctzll finds first non-zero bit, efficient bitscan op, returns the piece square index
        unsigned square = __builtin_ctzll(pieces);
        pieces &= pieces - 1; // Remove piece for next loop iteration

        generate_piece_moves(chess_state, legal_moves, (uint8_t)square);
    }

    // We now have the full list of all possible moves, although some may not be legal if the king is in check
    // Call optimized vector search
    under_check_vectors(chess_state, legal_moves);
}

// Call with legal moves generated for the CURRENT player
void update_game_result(chess_state_t *state, const chess_move_list_t *legal_moves){
    // Preserve an existing result, including a repetition draw
    // Having any legal move rules out both checkmate and stalemate
    if(state->game_result != 0 || legal_moves->count != 0) return;

    // No legal moves: determine whether the current king is attacked
    chess_move_t unused = {0};
    bool in_check = under_attack(state, state->king_sq[state->turn], unused, false);

    if(in_check){
        // The current player is checkmated, the OTHER player wins
        // 1 = White won, 2 = Black won
        state->game_result = state->turn == WHITE ? 2 : 1;
        state->game_reason = 1; // CHECKMATE
    }
    else{
        // No moves, but not attacked: stalemate
        state->game_result = 3; // TIE
        state->game_reason = 2; // STALEMATE
    }
}


// Public bot move interface. Assumes move is valid and just updates chess_state, returns chess_move_undo_t
chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move){
    // Explicit capacity guard
    if(chess_state->ply_count + 1 >= CHESS_HISTORY_CAP) abort();

    // Read the old position
    uint64_t key = chess_state->repetition_keys[chess_state->ply_count];

    // Remove old metadata, piece keys remain in the hash
    key ^= castle_keys[chess_state->castling_rights];

    uint8_t old_ep = repetition_ep(chess_state);
    if(old_ep != 0){
        key ^= ep_keys[old_ep & 7];
    }

    // Used to clear repetition history, pawn moves and captures reset 3-pos-repeat draw
    bool irreversible = (chess_state->board[move.from] & 7) == PAWN || chess_state->board[move.to] != EMPTY || move.type == 32;

    // Store these states so we can undo move later:
    chess_move_undo_t undo;
    undo.castling_rights = chess_state->castling_rights;
    undo.en_passant_sq = chess_state->en_passant_sq;
    undo.captured_sq = chess_state->board[move.to];
    undo.game_result = chess_state->game_result;
    undo.game_reason = chess_state->game_reason;
    undo.repetition_start = chess_state->repetition_start;

    // Piece captured, update that piece's bitmask:
    if(chess_state->board[move.to] != EMPTY){
        // Clear capture piece bitmask
        chess_state->piece_bitmask[(chess_state->board[move.to]&7) - 1] &= ~(UINT64_C(1) << move.to);
        chess_state->color_bitmask[!chess_state->turn] &= ~(UINT64_C(1) << move.to);
        
        // Need to clear castling rights too fml
        if((chess_state->board[move.to]&7) == ROOK){
            // I'm not checking if it's the correct color because it doesn't change the game state, still fine to double clear
            if(move.to == 0 && (chess_state->castling_rights & 2))
                chess_state->castling_rights &= ~(2);
            if(move.to == 7 && (chess_state->castling_rights & 1))
                chess_state->castling_rights &= ~(1);
            if(move.to == 56 && (chess_state->castling_rights & 8))
                chess_state->castling_rights &= ~(8);
            if(move.to == 63 && (chess_state->castling_rights & 4))
                chess_state->castling_rights &= ~(4);
        }
    }

    // Update player's color_bitmask
    chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << move.from);
    chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << move.to);
    
    // Update piece_bitmask
    chess_state->piece_bitmask[(chess_state->board[move.from]&7) - 1] &= ~(UINT64_C(1) << move.from);
    chess_state->piece_bitmask[(chess_state->board[move.from]&7) - 1] |= (UINT64_C(1) << move.to);

    // Update cached king position if moved
    if((chess_state->board[move.from]&7) == KING){
        chess_state->king_sq[chess_state->turn] = move.to;
        // Also update castling rights:
        // &12 clears white (1100), &3 clears black (0011), see chess.h for bits
        chess_state->castling_rights &= (12 - 9*chess_state->turn);
    }

    // Take the old key, apply incrementatal update to create new Zobrist hash key
    uint8_t moving_piece = chess_state->board[move.from];

    // set_square also makes the move
    set_square(chess_state, &key, move.from, EMPTY);
    set_square(chess_state, &key, move.to, moving_piece);

    // Special cases: castling, promotion and en-passant
    if(move.type != 0){
        // Promotion
        if(move.type < 5){
            // Overwrite the move to location to have the correct type
            chess_state->board[move.to] = (chess_state->turn << 3) | (move.type + 1);

            // Clear the pawn bitmask, add to the new piece bitmask:
            chess_state->piece_bitmask[0] &= ~(UINT64_C(1) << move.to);
            chess_state->piece_bitmask[move.type] |= (UINT64_C(1) << move.to);
        }

        // King side castling
        if(move.type == 16){
            // Remove old rook:
            chess_state->board[7 + 56*chess_state->turn] = EMPTY;
            chess_state->piece_bitmask[3] &= ~(UINT64_C(1) << (7 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << (7 + 56*chess_state->turn));

            // Add rook:
            chess_state->board[5 + 56*chess_state->turn] = (chess_state->turn << 3) | ROOK;
            chess_state->piece_bitmask[3] |= (UINT64_C(1) << (5 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << (5 + 56*chess_state->turn));
        }

        // Queen side castling
        if(move.type == 17){
            // Remove old rook:
            chess_state->board[56*chess_state->turn] = EMPTY;
            chess_state->piece_bitmask[3] &= ~(UINT64_C(1) << (56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << (56*chess_state->turn));

            // Add rook:
            chess_state->board[3 + 56*chess_state->turn] = (chess_state->turn << 3) | ROOK;
            chess_state->piece_bitmask[3] |= (UINT64_C(1) << (3 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << (3 + 56*chess_state->turn));
        }

        // If castling was executed, we need to clear permissions to castle
        if(move.type & 16){
            // &12 clears white (1100), &3 clears black (0011), see chess.h for bits
            chess_state->castling_rights &= (12 - 9*chess_state->turn);
        }

        // En-passant:
        if(move.type == 32){
            // Remove captured pawn:
            chess_state->piece_bitmask[0] &= ~(UINT64_C(1) << chess_state->en_passant_sq);
            chess_state->color_bitmask[!chess_state->turn] &= ~(UINT64_C(1) << chess_state->en_passant_sq);
            chess_state->board[chess_state->en_passant_sq] = EMPTY;
        }
    }

    // If we moved a pawn forward 2 off home row, then en_passant_sq becomes live, otherwise 0:
    if((chess_state->board[move.to]&7) == PAWN && (move.to >> 3) == (3 + chess_state->turn) &&
        (move.from >> 3) == (1 + 5*chess_state->turn)){
            chess_state->en_passant_sq = move.to;
    }
    else{
        chess_state->en_passant_sq = 0; // No en-passant possible for them
     }

     // If rook moved off home square, we need to clear castling rights for that side:
     if((chess_state->board[move.to]&7) == ROOK){
        // Yes I know this catches a lot of other cases in later game but no hard in
        // reclearing these bits, and technically this logic is sound
        if(move.from == (0 + 56*chess_state->turn)){ // Queen side
            // Clears bits 1 or 3, see chess.h
            chess_state->castling_rights &= ~(2 + 6*chess_state->turn);
        }
        else if(move.from == (7 + 56*chess_state->turn)){ // King side
             // Clears bits 0 or 2, see chess.h
             chess_state->castling_rights &= ~(1 + 3*chess_state->turn);
        }
     }

    chess_state->turn = !chess_state->turn; // New turn!

    // Board, turn, castling rights and EP are now finalized
    chess_state->ply_count++;

    // Pawn moves, captures and lost castling rights are irreversible
    if(irreversible || chess_state->castling_rights != undo.castling_rights){
        chess_state->repetition_start = chess_state->ply_count;
    }


    // All board changes, rights, EP and turn are now finalized
    // For special moves we outright compute the new zobrist_hash from scratch (full board scan):
    if(move.type != 0){
        key = zobrist_hash(chess_state);
    }
    else{
        // Ordinary moves already updated the piece keys above
        key ^= side_key;
        key ^= castle_keys[chess_state->castling_rights];

        uint8_t new_ep = repetition_ep(chess_state);
        if(new_ep != 0){
            key ^= ep_keys[new_ep & 7];
        }
    }

    // Store the repetition key
    chess_state->repetition_keys[chess_state->ply_count] = key;

    // Check for 3-fold repetition (automatic draw):
    int matches = 1; // Include the current position
    for(int i = (int)chess_state->ply_count - 2; i >= chess_state->repetition_start; i -= 2){
        // Step by two: compare only the same player's turn
        if(chess_state->repetition_keys[i] == key){
            matches++;

            if(matches == 3){
                chess_state->game_result = 3; // TIE
                chess_state->game_reason = 3; // REPETITION
                break;
            }
        }
    }


    return undo;
}


// Key for efficient search algos, no need to clone a full copy of chess_state for each level, instead just
// store move made for each node, and undo when moving up tree
void undo_bot_move(chess_state_t *chess_state, chess_move_t move, chess_move_undo_t undo){
    assert(chess_state->ply_count > 0);

    // Remove the position we are leaving
    chess_state->repetition_keys[chess_state->ply_count] = 0;
    chess_state->ply_count--;

    // Restore the previous search boundary and game status
    chess_state->repetition_start = undo.repetition_start;
    chess_state->game_result = undo.game_result;
    chess_state->game_reason = undo.game_reason;

    // Simple state restore:
    chess_state->en_passant_sq = undo.en_passant_sq;
    chess_state->castling_rights = undo.castling_rights;
    // Revert turn right away, keep this in mind for all the times we use chess_state->turn below 
    chess_state->turn = !chess_state->turn;


    // If king moved, restore cached king location:
    if((chess_state->board[move.to]&7) == KING){
        chess_state->king_sq[chess_state->turn] = move.from;
    }

    // Restore player's color bitmask:
    chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << (move.to)); // Clear
    chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << (move.from)); // Set

    // Undo the board state, may be overwritten in special cases
    chess_state->board[move.from] = chess_state->board[move.to];
    chess_state->board[move.to] = undo.captured_sq;

    // Restore player's piece bitmasks, may be overwritten in special cases
    chess_state->piece_bitmask[(chess_state->board[move.from]&7)-1] &= ~(UINT64_C(1) << (move.to));
    chess_state->piece_bitmask[(chess_state->board[move.from]&7)-1] |= (UINT64_C(1) << (move.from));

    // If special move, more to restore:
    if(move.type != 0){
        // Promotion
        if(move.type < 5){
            // Overwrite the move.from location to have the correct type (pawn)
            chess_state->board[move.from] = (chess_state->turn << 3) | PAWN;

            // Set pawn bitmask
            chess_state->piece_bitmask[0] |= (UINT64_C(1) << move.from);

            // We actually restored to the wrong piece bitmask just before if(move.type != 0),
            // (chess_state->board[move.from]&7) give the promoted type right now, clear that piece bitmask
            chess_state->piece_bitmask[move.type] &= ~(UINT64_C(1) << (move.from));
        }

        // King side castling
        if(move.type == 16){
            // Remove old rook:
            chess_state->board[5 + 56*chess_state->turn] = EMPTY;
            chess_state->piece_bitmask[3] &= ~(UINT64_C(1) << (5 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << (5 + 56*chess_state->turn));

            // Add rook:
            chess_state->board[7 + 56*chess_state->turn] = (chess_state->turn << 3) | ROOK;
            chess_state->piece_bitmask[3] |= (UINT64_C(1) << (7 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << (7 + 56*chess_state->turn));
        }

        // Queen side castling
        if(move.type == 17){
            // Remove old rook:
            chess_state->board[3 + 56*chess_state->turn] = EMPTY;
            chess_state->piece_bitmask[3] &= ~(UINT64_C(1) << (3 + 56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] &= ~(UINT64_C(1) << (3 + 56*chess_state->turn));

            // Add rook:
            chess_state->board[56*chess_state->turn] = (chess_state->turn << 3) | ROOK;
            chess_state->piece_bitmask[3] |= (UINT64_C(1) << (56*chess_state->turn));
            chess_state->color_bitmask[chess_state->turn] |= (UINT64_C(1) << (56*chess_state->turn));
        }

        // En-passant:
        if(move.type == 32){
            // Restore captured pawn:
            chess_state->piece_bitmask[0] |= (UINT64_C(1) << chess_state->en_passant_sq);
            chess_state->color_bitmask[!chess_state->turn] |= (UINT64_C(1) << chess_state->en_passant_sq);
            chess_state->board[chess_state->en_passant_sq] = ((!chess_state->turn) << 3) | PAWN;
        }
    }

    // If there was a capture, we need to restore enemy bitmasks too:
    if(undo.captured_sq != EMPTY){
        chess_state->color_bitmask[!chess_state->turn] |= (UINT64_C(1) << (move.to));
        chess_state->piece_bitmask[(undo.captured_sq&7)-1] |= (UINT64_C(1) << (move.to));
    }
    
}

// Public PLAYER move interface, rejects invalid moves, commits valid moves
// NOTE: This function calls generate_legal_moves and does a linear traversal
// to check if move is legal or not, creating a 514 byte chess_move_list_t buffer.
// More than fast enough to check if a human player's move is legal, but not meant
// to be called by chess bots. Chess bots should already call and cache generate_legal_moves,
// so any move selected by a bot can be assumed to be valid, bots should call make_bot_move()
// which commits a move with no validity checks.
bool make_move(chess_state_t *chess_state, chess_move_t move){
    if(chess_state->game_result != 0) return false;

    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    // Linear traverse of all legal moves
    for(int i = 0; i < legal_moves.count; i++){
        // Hey we got a match, legal move!
        if(legal_moves.moves[i].from == move.from && 
            legal_moves.moves[i].to == move.to
            && legal_moves.moves[i].type == move.type){
            // make_bot_move just makes move with no validity checks:
            make_bot_move(chess_state, move);

            // Move made, we update the game state quick here for checkmate or statemate
            generate_legal_moves(chess_state, &legal_moves);
            update_game_result(chess_state, &legal_moves);

            return true;
        }
    }

    return false; // Not found in legal moves, rejected
}

// Used for Static Exchange Evaluation, returns if a simple capture move is legal
// No special moves, king was not under check before, so only possible check is on the
// line exposed by our piece's move, single ray search for enemy piece
bool SEE_under_check(uint8_t side, uint8_t board[64], uint8_t exposed_row, uint8_t exposed_col, uint8_t target_sq,
     uint8_t our_king, bool king_move){
    // Get the exposed row/col deltas to king
    int8_t king_row = (our_king >> 3);
    int8_t king_col = (our_king & 7);

    // Move has not been made yet, just remove our piece that moved:
    uint8_t piece_moved = board[(exposed_row<<3) + exposed_col];
    uint8_t piece_taken = board[target_sq];
    board[(exposed_row<<3) + exposed_col] = EMPTY;
    board[target_sq] = piece_moved;
    
    // If the king did not move, we can do a targeted ray scan, much more efficient
    if(!king_move){
        int8_t dr = exposed_row - king_row;
        int8_t dc = exposed_col - king_col;
            
        bool aligned = dr == 0 || dc == 0 || abs(dr) == abs(dc);

        // No possible check in king if not aligned
        if(!aligned){
            board[(exposed_row<<3) + exposed_col] = piece_moved;
            board[target_sq] = piece_taken;
            return false;
        }

        // We may only be in check if the piece that moved was aligned with the king,
        // and there may only be a single possible attack vector along that path which was opened

        // Convert delta offsets to {0, -1, 1} for vector scan
        dr = (dr > 0) - (dr < 0);
        dc = (dc > 0) - (dc < 0);

        for(int i = 1; i < 8; i++){
            int8_t row = king_row + i*dr;
            int8_t col = king_col + i*dc;
            if(row < 0 || col < 0 || row > 7 || col > 7) break;

            int8_t square = board[(row<<3) + col];

            // Hit a piece
            if(square != EMPTY){
                // One of our pieces is blocking all possible attacks
                if((square >> 3) == side){
                    board[(exposed_row<<3) + exposed_col] = piece_moved; 
                    board[target_sq] = piece_taken;
                    return false;
                }
                // enemy piece, check if it's attacking the king:
                else{
                    uint8_t type = square&7;
                    if(type == QUEEN){
                        board[(exposed_row<<3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return true;
                    }
                    else if(type == KNIGHT){
                        board[(exposed_row<<3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return false; // Knight cannot attack on vector
                    }
                    else if(type == BISHOP){
                        board[(exposed_row<<3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return dr != 0 && dc != 0;
                    }
                    else if(type == ROOK){
                        board[(exposed_row<<3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return dr == 0 || dc == 0;
                    }
                    // Since king was not under check before, and vectored search is along path
                    // where we moved our piece, there's no possible pawn checks here
                    else if(type == PAWN){
                        board[(exposed_row<<3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return false;  
                    }
                    else if (type == KING) {
                        board[(exposed_row << 3) + exposed_col] = piece_moved;
                        board[target_sq] = piece_taken;
                        return i == 1; // Only adjacent king can be attacking
                    }
                }
            }
        }

        // No piece along vector!
        board[(exposed_row<<3) + exposed_col] = piece_moved; 
        board[target_sq] = piece_taken;
        return false;
    }

    // King was the one to capture, we need to do a full ray scan to see if enemy pieces can attack
    else{
        if((piece_moved & 7) == KING){
            king_row = target_sq >> 3;
            king_col = target_sq & 7;
        }

        uint8_t enemy = side == WHITE ? BLACK : WHITE;

        // Cheap inital check for pawns, 2 square check:
        int8_t pawn_attack_row = king_row + (enemy == WHITE ? -1 : 1);
        if(pawn_attack_row >= 0 && pawn_attack_row < 8){ // If possible attack row is in bounds
            for(int col_delta = -1; col_delta <= 1; col_delta += 2){ // Check both diagonals
                // If diagonal in bounds, and if there's a pawn, and if it's an enemy pawn, we're in check
                if(col_delta+king_col >= 0 && col_delta+king_col < 8 &&
                    (board[pawn_attack_row*8 + col_delta+king_col]&7) == PAWN &&
                    (board[pawn_attack_row*8 + col_delta+king_col] >> 3) == enemy) goto restore_return;
            }
        }

        // All possible horz/vert/diag directions to scan
        int8_t directions[8][2] = {
            {-1, 0},
            {1, 0},
            {0, -1},
            {0, 1},
            {-1, 1},
            {-1, -1},
            {1, -1},
            {1, 1}
        };

        // Scan outward from the king in all directions, seeing if any enemy piece is on a path
        for(int dir = 0; dir < 8; dir++){
            for(int i = 1; i < 8; i++){ // Max 7 squares scanned in each dir
                int8_t row = king_row + i*directions[dir][1];
                int8_t col = king_col + i*directions[dir][0];

                if(row < 0 || row > 7 || col < 0 || col > 7) break; // Out of bounds

                // Piece on the path:
                if(board[row*8 + col] != EMPTY){
                    // Enemy, check for check:
                    if(board[row*8 + col] >> 3 == enemy){
                        switch(board[row*8 + col] & 7){ // &7 removes color
                            case PAWN: {
                                break; // Already checked for attacking pawns, so here it must be blocking path
                            }
                            case ROOK: {
                                if(dir <= 3) goto restore_return; // Horz/vert, rook is attacking king
                                break;
                            }
                            case BISHOP: {
                                if(dir >= 4) goto restore_return; // Diagonal, bishop is attacking king
                                break;
                            }
                            case QUEEN: {
                                goto restore_return; // Queen can check king on all directions
                            }
                            case KING: {
                                if (i == 1) goto restore_return; // King touching king, counts as a check here (invalid move)
                                break;
                            }

                            default: break;
                        }
                    }

                    break; // Friendly or enemy piece blocking any further path check on directions[dir]
                }
            }
        }

        // Knights
        int8_t knight_directions[8][2] = {
            {-1, 2},
            {-1, -2},
            {1, 2},
            {1, -2},
            {-2, -1},
            {-2, 1},
            {2, -1},
            {2, 1}
        };

        // Check all possible knight attack positions
        for(int8_t dir = 0; dir < 8; dir++){
            int8_t row = king_row + knight_directions[dir][1];
            int8_t col = king_col + knight_directions[dir][0];

            // Enemy knight on the square
            if(row >= 0 && row < 8 && col >= 0 && col < 8 &&
                (board[row*8 + col]&7) == KNIGHT &&
                (board[row*8 + col] >> 3) == enemy) goto restore_return;
        }

        // Done with check search, no possible checks, restore game state precisely
        board[(exposed_row<<3) + exposed_col] = piece_moved;
        board[target_sq] = piece_taken;

        // No checks found
        return false;

        restore_return:
            // Found check, restore and return true
            board[(exposed_row<<3) + exposed_col] = piece_moved;
            board[target_sq] = piece_taken;
            return true;
    }

}

// Annoying edge case: if the king is under check due to recapture, we may need to do a full
// ray scan then, but we don't want to by defualt. This handles that, we may call SEE_under_check
// with king_move = true ONCE per call to SEE_reply to resolve this
static bool SEE_capture_leaves_check(uint8_t side, uint8_t board[64], uint8_t row, uint8_t col, uint8_t target_sq, 
    uint8_t our_king, bool *known, bool *in_check){
    if(SEE_under_check(side, board, row, col, target_sq, our_king, false)) return true;

    if(!*known){
        *in_check = SEE_under_check(side, board, our_king >> 3, our_king & 7, our_king, our_king, true);
        *known = true;
    }

    if(!*in_check) return false;
    return SEE_under_check(side, board, row, col, target_sq, our_king, true);
}

// Used for Static Exchange Evaluation
// Simple function, designed to be highly optimal as it will be called extremely frequently
// Consider's target square for side, and returns a single move: the least valuable piece which
// may capture the target_square. Returns true if there is one, false if not
bool SEE_reply(uint8_t side, uint8_t board[64], uint8_t target_square, uint8_t our_king, chess_move_t *move){
    //int8_t king_row = our_king >> 3;
    //int8_t king_col = our_king & 7;

    int8_t target_row = target_square >> 3;
    int8_t target_col = target_square & 7;

    bool check_known = false;
    bool in_check = false;

    // Always true for SEE
    move->to = target_square;
    move->type = 0;
    

    // Cheap inital check for pawns, 2 square check:
    int8_t pawn_attack_row = target_row + (side == WHITE ? -1 : 1);
    // promotion captures excluded from SEE
    bool promotion_capture = (side == WHITE && target_row == 7) || (side == BLACK && target_row == 0);

    if(!promotion_capture && pawn_attack_row >= 0 && pawn_attack_row < 8){ // If possible attack row is in bounds
        for(int col_delta = -1; col_delta <= 1; col_delta += 2){ // Check both diagonals
            // If diagonal in bounds, and if there's a pawn, and if it's an our pawn: 
            // target square may be captured by pawn
            if(col_delta+target_col >= 0 && col_delta+target_col < 8 &&
                (board[pawn_attack_row*8 + col_delta+target_col]&7) == PAWN &&
                (board[pawn_attack_row*8 + col_delta+target_col] >> 3) == side){

                    // Target square may be captured by pawn, return move if legal:
                    if(!SEE_capture_leaves_check(side, board, pawn_attack_row, col_delta+target_col, target_square, our_king, &check_known, &in_check)){
                        move->from = pawn_attack_row*8 + col_delta+target_col;
                        return true;
                    }
                }
        }
    }

    // All possible knight moves, offset {col, row}, as in delta {x, y}
    int8_t knight_directions[8][2] = {
        {-2, -1},
        {-2, 1},
        {-1, -2},
        {-1, 2},
        {1, -2},
        {1, 2},
        {2, -1},
        {2, 1}
    };

    // Check all possible knight positions that could attack target_square:
    for(int i = 0; i < 8; i++){
        int8_t col_canidate = target_col + knight_directions[i][0];
        int8_t row_canidate = target_row + knight_directions[i][1];

        // If move is within board bounds
        if(row_canidate >= 0 && row_canidate < 8 && col_canidate >= 0 && col_canidate < 8){
            // If the canidate square occupied by one of our knights, then it can capture target_square:
            uint8_t knight_sq = board[row_canidate*8 + col_canidate];
            if((knight_sq&7) == KNIGHT && (knight_sq>>3) == side){
                // Target square may be captured by our knight, return move if legal:
                if(!SEE_capture_leaves_check(side, board, row_canidate, col_canidate, target_square, our_king, &check_known, &in_check)){
                    move->from = row_canidate*8 + col_canidate;
                    return true;
                }
            }
        }
    }

    // Used to scan for bishops, rooks and queens which might be able to capture
    // Bishops returned first
    int8_t directions[8][2] = {
        {-1, 1},
        {-1, -1},
        {1, -1},
        {1, 1},
        {-1, 0},
        {1, 0},
        {0, -1},
        {0, 1}
    };

    bool queen_capture = false;
    uint8_t queen_square;
    bool king_capture = false;
    uint8_t king_square;

    // For every direction:
    for(int dir = 0; dir < 8; dir++){
        // 7 squares is the most we will ever traverse
        for(int depth = 1; depth < 8; depth++){
            int8_t row = (target_square >> 3) + depth*directions[dir][1];
            int8_t col = (target_square & 7) + depth*directions[dir][0];
            if(row < 0 || row > 7 || col < 0 || col > 7) break; // Out of board, we've finished the path

            uint8_t piece = board[(row<<3) + col];
            if(piece == EMPTY) continue;

            // If our piece is occupying square:
            if(piece>>3 == side){
                switch(piece & 7){
                    // If we've got a bishop, by now it's for sure the lowest value piece that
                    // can capture, so just return if it's legal
                    case BISHOP:{
                        if(dir < 4 && !SEE_capture_leaves_check(side, board, row, col, target_square, our_king, &check_known, &in_check)){
                            move->from = row*8 + col;
                            return true;
                        }
                        break;
                    }

                    // Rook is 2nd lowest possible, but if we've discovered a rook, than means
                    // all diagonals were already scanned, so no bishops, so rook is now lowest:
                    case ROOK:{
                        if(dir >=4 && !SEE_capture_leaves_check(side, board, row, col, target_square, our_king, &check_known, &in_check)){
                            move->from = row*8 + col;
                            return true;
                        }
                        break;
                    }

                    // Queen is 3rd lowest possible, if our queen can capture, store it for later
                    case QUEEN:{
                        if(!queen_capture && !SEE_capture_leaves_check(side, board, row, col, target_square, our_king, &check_known, &in_check)){
                            queen_capture = true;
                            queen_square = row*8 + col;
                        }
                        break;
                    }

                    // King captures are chosen last:
                    case KING:{
                        if(depth != 1) break;
                        // No SEE_under_check() yet, because SEE_under_check is very cheap for other pieces,
                        // not cheap if king captures, a full ray scan is needed then
                        king_capture = true;
                        king_square = row*8 + col;
                    }
                    
                }
                // One of our pieces is blocking ray
                break;
            }
            // Enemy piece occupying square, no possible capture for us on this dir:
            else break;
        }
    }

    // By now we know that no pawns, bishops or rooks may capture the target square
    // Return queen/king captures if they exist
    if(queen_capture){
        move->from = queen_square;
        return true;
    }

    // King is the only piece that could capture, we waited until now to do a full ray scan
    if(king_capture){
        if(!SEE_under_check(side, board, king_square >> 3, king_square & 7, target_square, king_square, true)){
            move->from = king_square;
            return true;
        }
    }

    // No piece can legally capture target_square
    return false;

}


bool has_any_legal_move(chess_state_t *state){
    uint64_t pieces = state->color_bitmask[state->turn];

    while(pieces){
        unsigned square = __builtin_ctzll(pieces);
        pieces &= pieces - 1;

        chess_move_list_t moves;
        moves.count = 0;

        generate_piece_moves(state, &moves, square);
        under_check_vectors(state, &moves);

        // We only need one legal move to rule out stalemate
        if(moves.count != 0) return true;
    }

    return false;
}
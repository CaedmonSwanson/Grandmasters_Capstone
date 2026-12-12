#include <stdbool.h> 
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>

#ifndef CHESS_H
#define CHESS_H

#define WHITE 0
#define BLACK 1

// Piece values
#define EMPTY 0
#define PAWN 1
#define KNIGHT 2
#define BISHOP 3
#define ROOK 4
#define QUEEN 5
#define KING 6

#define CHESS_HISTORY_CAP 4096

typedef struct {
    uint64_t piece_bitmask[6];  // board bitmasks for each piece (both colors)
    uint64_t color_bitmask[2];  // color bitmasks, [0] is white, [1] is black
    uint8_t board[64];          // Full board, each square is a byte containing piece (bits 0-2) + color information (bit 3)
    uint8_t king_sq[2];         // King positions are convienient to have cached (under_check() used heavily)
    uint8_t turn;               // 0 = white, 1 = black
    uint8_t castling_rights;    // WK=bit0, WQ=bit1, BK=bit2, BQ=bit3
    uint16_t ply_count;         // ply is one side's move, used to track repetition
    uint8_t game_result;        // 0 = ACTIVE, 1 = WHITE_WON, 2 = BLACK_WON, 3 = TIE
    uint8_t game_reason;        // 0 = ACTIVE, 1 = CHECKMATE, 2 = STALEMATE, 3 = REPETION
    uint8_t en_passant_sq;      // Used to track if en-passant move can be made, if 0 assume NA
    uint64_t repetition_keys[CHESS_HISTORY_CAP]; // Shared by the whole search, not copied at each depth
    uint16_t repetition_start; // Ignore positions before this index
    uint8_t reserved[4];   // zero, makes alignment explicit
} chess_state_t;

typedef struct {
    uint8_t from;
    uint8_t to;
    // type covers special moves: promotion, castling, en-passant 
    // Promotion: 1 = knight, 2 = bishop, 3 = rook, 4 = queen
    // Castling: 16 = king side, 17 = queen side (bit 4 always set)
    // En-passant: 32 (bit 5)
    uint8_t type;
} chess_move_t;

// Efficient search needs the ability to undo a move. chess_move_t already contains most
// of the information needed to undo a move, this adds the remaining elements needed to
// keep state consistant.
typedef struct {
    uint8_t captured_sq;
    uint8_t en_passant_sq;
    uint8_t castling_rights;
    uint8_t game_result;
    uint8_t game_reason;
    uint16_t repetition_start;
} chess_move_undo_t;

// Buffer to be passed by chess bot to recieve legal move list
typedef struct {
    chess_move_t moves[256];
    uint16_t count;
} chess_move_list_t;

typedef struct{
    uint8_t vector_squares[16];
    uint8_t count;
} chess_attack_vectors_t;

// Function declarations:
bool make_move(chess_state_t *chess_state, chess_move_t move);
chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move);
void undo_bot_move(chess_state_t *chess_state, chess_move_t move, chess_move_undo_t undo);
void generate_legal_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves);
void chess_init(chess_state_t *chess_state);
bool under_attack(chess_state_t *chess_state, uint8_t square, chess_move_t move, bool apply_move);
void generate_piece_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves, uint8_t square);
void add_path_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves, uint8_t square, int8_t direction[2]);
void under_check_vectors(chess_state_t *chess_state, chess_move_list_t *canidate_moves);
void get_attack_vectors(chess_state_t *chess_state, chess_attack_vectors_t *attack_vectors, uint8_t square, chess_move_t move, bool apply_move);
void update_game_result(chess_state_t *state, const chess_move_list_t *legal_moves);
void zobrist_init(void);
bool SEE_reply(uint8_t side, uint8_t board[64], uint8_t target_square, uint8_t our_king, chess_move_t *move);
bool SEE_under_check(uint8_t side, uint8_t board[64], uint8_t exposed_row, uint8_t exposed_col, uint8_t target_square, uint8_t our_king, bool king_moved);
bool has_any_legal_move(chess_state_t *state);
#endif 

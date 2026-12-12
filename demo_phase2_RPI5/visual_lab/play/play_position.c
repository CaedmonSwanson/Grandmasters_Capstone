/*
 * play_position.c - a position the game can start from (see play_position.h).
 *
 * The state is built the way chess_init() builds the start position: the squares,
 * the piece and colour bitmasks, the kings' squares, the side to move and the
 * castling rights. One field cannot be made exactly: the position's Zobrist key,
 * because the engine's hash function is private to chess.c. The key chess_init()
 * gave the start position stays. That is safe: make_move() derives each key from
 * the one before by XOR, so every key of the game is off by the same constant until
 * a castling, promotion or en passant move hashes the board afresh (and no position
 * before such a move can come back after it). Equal positions still have equal
 * keys, which is all the keys are used for: repetitions and the search's table.
 */
#include "play_position.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char piece_letters[] = "pnbrqk";      /* PAWN (1) ... KING (6), as Black writes them */
static const char castle_letters[] = "KQkq";       /* castling rights bits 0 ... 3 */

static uint8_t piece(int type, int colour) { return (uint8_t)(type | colour << 3); }

void play_position_state(const uint8_t board[64], int turn, chess_state_t *s)
{
    chess_init(s);
    memcpy(s->board, board, 64);
    memset(s->piece_bitmask, 0, sizeof s->piece_bitmask);
    memset(s->color_bitmask, 0, sizeof s->color_bitmask);
    for (int sq = 0; sq < 64; sq++) {
        uint8_t p = board[sq];
        if (p == EMPTY) continue;
        s->piece_bitmask[(p & 7) - 1] |= UINT64_C(1) << sq;
        s->color_bitmask[p >> 3 & 1] |= UINT64_C(1) << sq;
        if ((p & 7) == KING) s->king_sq[p >> 3 & 1] = (uint8_t)sq;
    }
    s->turn = (uint8_t)turn;
    s->castling_rights = 0;                         /* WK bit 0, WQ bit 1, BK bit 2, BQ bit 3 */
    if (board[4] == piece(KING, WHITE)) {
        if (board[7] == piece(ROOK, WHITE)) s->castling_rights |= 1;
        if (board[0] == piece(ROOK, WHITE)) s->castling_rights |= 2;
    }
    if (board[60] == piece(KING, BLACK)) {
        if (board[63] == piece(ROOK, BLACK)) s->castling_rights |= 4;
        if (board[56] == piece(ROOK, BLACK)) s->castling_rights |= 8;
    }
}

const char *play_position_problem(const uint8_t board[64], int turn)
{
    int kings[2] = { 0, 0 };
    for (int sq = 0; sq < 64; sq++) {
        uint8_t p = board[sq];
        if ((p & 7) == KING) kings[p >> 3 & 1]++;
        if ((p & 7) == PAWN && (sq < 8 || sq >= 56)) return "A pawn stands on the first or last rank.";
    }
    if (kings[WHITE] != 1) return kings[WHITE] ? "There are two white kings." : "The white king is missing.";
    if (kings[BLACK] != 1) return kings[BLACK] ? "There are two black kings." : "The black king is missing.";

    static chess_state_t s;                          /* 33 KB: not on the stack */
    chess_move_t none = { 0 };
    int other = turn == WHITE ? BLACK : WHITE;
    play_position_state(board, other, &s);           /* under_attack() looks from the side to move */
    if (under_attack(&s, s.king_sq[other], none, false))
        return turn == WHITE ? "Black's king is in check, but White is to move." : "White's king is in check, but Black is to move.";
    play_position_state(board, turn, &s);
    chess_move_list_t legal;
    generate_legal_moves(&s, &legal);
    if (legal.count == 0)
        return under_attack(&s, s.king_sq[turn], none, false) ? "That is checkmate already." : "That is stalemate already.";
    return NULL;
}

void play_position_fen(const chess_state_t *s, char *out, size_t size)
{
    char fen[100];
    size_t n = 0;
    for (int rank = 7; rank >= 0; rank--) {
        int empty = 0;
        for (int file = 0; file < 8; file++) {
            uint8_t p = s->board[rank * 8 + file];
            if (p == EMPTY) { empty++; continue; }
            if (empty) fen[n++] = (char)('0' + empty);
            empty = 0;
            char c = piece_letters[(p & 7) - 1];
            fen[n++] = (p >> 3 & 1) == BLACK ? c : (char)toupper((unsigned char)c);
        }
        if (empty) fen[n++] = (char)('0' + empty);
        if (rank) fen[n++] = '/';
    }
    fen[n] = 0;
    char castling[5] = "";
    for (int i = 0; i < 4; i++) if (s->castling_rights >> i & 1) strncat(castling, &castle_letters[i], 1);
    snprintf(out, size, "%s %c %s - 0 1", fen, s->turn == WHITE ? 'w' : 'b', castling[0] ? castling : "-");
}

bool play_position_from_fen(const char *fen, chess_state_t *out)
{
    uint8_t board[64] = { 0 };
    int rank = 7, file = 0;
    const char *p = fen;
    for (; *p && *p != ' '; p++) {
        if (*p == '/') {
            if (file != 8 || rank == 0) return false;
            rank--;
            file = 0;
        } else if (*p >= '1' && *p <= '8') {
            file += *p - '0';
            if (file > 8) return false;
        } else {
            const char *letter = strchr(piece_letters, tolower((unsigned char)*p));
            if (!letter || !*letter || file > 7) return false;
            board[rank * 8 + file++] = piece((int)(letter - piece_letters) + 1, islower((unsigned char)*p) ? BLACK : WHITE);
        }
    }
    if (rank != 0 || file != 8 || *p != ' ' || (p[1] != 'w' && p[1] != 'b')) return false;
    play_position_state(board, p[1] == 'w' ? WHITE : BLACK, out);
    uint8_t rights = 0;                              /* the FEN's castling, where the board allows it */
    for (p += 2; *p == ' '; p++) {}
    for (; *p && *p != ' '; p++) {
        const char *r = strchr(castle_letters, *p);
        if (r && *r) rights |= (uint8_t)(1u << (r - castle_letters));
    }
    out->castling_rights &= rights;
    return true;
}

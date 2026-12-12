/*
 * engine_story.h - the storyboard of the slide engine_vectors: one real position from the bot's
 * games, every candidate move in it, and what each of the engine's two legality tests reads.
 *
 * The position is game g038 of tools/engine_bench_data/games.txt after 14 plies (the bot, Black,
 * has just played 7...Ne4; its bishop on b4 pins White's knight on c3). engine_story_build replays
 * the game with the handwritten chess.c, lists the candidates exactly as generate_legal_moves'
 * piece loop makes them (chess.c:890-899), runs both tests through the mirror of engine_trace.h,
 * and checks every verdict against the engine's own under_attack and under_check_vectors, so the
 * slide can only show what the engine really does. engine_excerpt reads the lines of chess.c and
 * chess.h the slide quotes and checks that each still says what the slide expects. Pure C, no
 * raylib (chess.h's WHITE and BLACK clash with raylib's colours).
 */
#ifndef ENGINE_STORY_H
#define ENGINE_STORY_H

#include <stdbool.h>
#include <stddef.h>

#define ENGINE_GAMES_FILE "tools/engine_bench_data/games.txt"
#define ENGINE_STORY_GAME "g038"
#define ENGINE_STORY_PLIES 14

typedef struct {
    unsigned char from, to, type, piece, capture, klass, illegal, king_after;
    signed char dr, dc;                          /* chess.c:759-760 (0 for a full scan) */
    unsigned char naive_n, vector_n, naive_sq[40], vector_sq[40];
    char text[10];                               /* "Nc3xe4", "Ke1-d2", "a2-a4", "O-O" */
} EngineStoryMove;

typedef struct {
    char cells[65];                              /* presentation.h's letters, a1 first, ' ' empty */
    unsigned char bytes[64];                     /* chess_state_t.board as the engine holds it */
    unsigned long long colour_mask[2], piece_mask[6];
    int turn, king, pieces;                      /* side to move, its king's square, its piece count */
    int in_check;                                /* the scan of chess.c:741 found an attacker */
    unsigned char piece_order[16], first_move[17];   /* bit-scan order; each piece's first candidate */
    int moves, legal, rejected, klass_count[3];
    EngineStoryMove move[64];
    int base_n; unsigned char base_sq[40];       /* the one scan of chess.c:741 */
    int naive_total, vector_total;               /* vector_total includes base_n */
    unsigned char heat_naive[64], heat_vector[64];   /* how often each square was read */
    int show[3];                                 /* the moves the slide plays: not aligned, pinned, king */
    char note[200];                              /* where the position comes from, built from games.txt */
    char last_move[16];                          /* the move just played, "7...Ne4" */
} EngineStory;

/* Builds the storyboard from ENGINE_GAMES_FILE. False with a reason when the file, the game or the
 * engine's agreement is missing. The engine's zobrist keys must be ready (zobrist_init). */
bool engine_story_build(EngineStory *out, char *why, size_t size);
bool engine_story_build_from(const char *games_path, EngineStory *out, char *why, size_t size);

typedef struct { int number; char text[160]; } EngineCodeLine;
/* Reads the numbered lines of a file (from 1), removes their common indent, and checks that each
 * line holds its anchor text (NULL: no check). Returns count, or -1 when the file cannot be read
 * or an anchor is not on its line. */
int engine_excerpt(const char *path, const int *numbers, const char *const *anchors, int count, EngineCodeLine *out);

#endif

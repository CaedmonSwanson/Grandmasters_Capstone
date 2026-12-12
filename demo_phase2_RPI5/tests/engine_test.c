/*
 * engine_test.c - make check_engine: the engine slides' pure parts, held to the handwritten engine.
 *
 * (a) The mirror of the two legality tests (visual_lab/talk/engine_trace.c) gives under_attack's
 * verdict for every candidate move of every sample position of the corpus (the position after
 * plies 8, 12, 16 ... of each of the 23 games, and every position with a legal en passant), and its
 * filter keeps exactly what under_check_vectors and generate_legal_moves keep, move for move.
 * (b) The storyboard of engine_vectors (engine_story.c) has the numbers engine.md 2.5.1 found:
 * 44 candidates, 37 legal, 7 illegal, 15 pieces, the mask 0x000000100C04E3BD, classes 2 / 26 / 16,
 * the base scan of 14 squares, 610 against 109 squares, and the three shown moves with 14 / 0,
 * 10 / 3 and 18 / 18 squares. (c) Every quoted line of chess.c and chess.h still says what the
 * slide expects. No window; run from demo_phase2_RPI5. The results reader has its own test
 * (tests/engine_results_test.c).
 */
#define _POSIX_C_SOURCE 200809L
#include "../chess.h"
#include "../bot_fight/rules.h"
#include "../visual_lab/talk/engine_story.h"
#include "../visual_lab/talk/engine_trace.h"

#include <stdio.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- (a) the mirror against the engine, over the corpus ---- */

static void naive_filter(chess_state_t *s, chess_move_list_t *list)
{
    uint16_t keep = 0;
    for (uint16_t i = 0; i < list->count; i++) {
        chess_move_t m = list->moves[i];
        uint8_t king = (s->board[m.from] & 7) == KING ? m.to : s->king_sq[s->turn];
        if (!under_attack(s, king, m, true)) list->moves[keep++] = m;
    }
    list->count = keep;
}

static bool same_list(const chess_move_list_t *a, const chess_move_list_t *b)
{
    if (a->count != b->count) return false;
    for (int i = 0; i < a->count; i++)
        if (a->moves[i].from != b->moves[i].from || a->moves[i].to != b->moves[i].to || a->moves[i].type != b->moves[i].type) return false;
    return true;
}

static int positions, candidates, en_passant_positions;

static void check_position(chess_state_t *s)
{
    chess_move_list_t cand = { .count = 0 };
    uint64_t pieces = s->color_bitmask[s->turn];
    while (pieces) {
        unsigned sq = (unsigned)__builtin_ctzll(pieces);
        pieces &= pieces - 1;
        generate_piece_moves(s, &cand, (uint8_t)sq);
    }
    int king = s->king_sq[s->turn];
    unsigned char read[ENGINE_TRACE_MAX];
    bool in_check;
    engine_trace_scan(s->board, !s->turn, king, read, &in_check);
    chess_move_t none = { 0 };
    CHECK(in_check == under_attack(s, (uint8_t)king, none, false), "base scan verdict differs at ply %d", s->ply_count);
    int kept = 0;
    for (int i = 0; i < cand.count; i++) {
        chess_move_t m = cand.moves[i];
        bool naive, vector;
        int klass;
        engine_trace_naive(s->board, s->turn, king, s->en_passant_sq, m.from, m.to, m.type, read, &naive);
        engine_trace_vector(s->board, s->turn, king, s->en_passant_sq, in_check, m.from, m.to, m.type, read, &vector, &klass);
        uint8_t target = (s->board[m.from] & 7) == KING ? m.to : (uint8_t)king;
        bool engine = under_attack(s, target, m, true);
        CHECK(naive == engine && vector == engine, "move %d-%d: mirror %d/%d, engine %d", m.from, m.to, naive, vector, engine);
        kept += !engine;
        candidates++;
    }
    chess_move_list_t vectors = cand, naive = cand, legal;
    under_check_vectors(s, &vectors);
    naive_filter(s, &naive);
    generate_legal_moves(s, &legal);
    CHECK(same_list(&vectors, &legal) && same_list(&naive, &legal) && kept == legal.count,
          "filters differ: vectors %d, naive %d, legal %d, mirror %d", vectors.count, naive.count, legal.count, kept);
    positions++;
}

static bool en_passant_legal(chess_state_t *s)
{
    chess_move_list_t legal;
    generate_legal_moves(s, &legal);
    for (int i = 0; i < legal.count; i++)
        if (legal.moves[i].type == 32) return true;
    return false;
}

static void test_corpus(void)
{
    FILE *f = fopen(ENGINE_GAMES_FILE, "r");
    CHECK(f != NULL, "%s cannot be read", ENGINE_GAMES_FILE);
    if (!f) return;
    static char line[16384];
    static chess_state_t s;
    int games = 0;
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "game ", 5)) continue;
        char id[16], white[64], black[64], result[16];
        int book, used = 0;
        if (sscanf(line, "game %15s %63s %63s %15s %d %n", id, white, black, result, &book, &used) < 5) continue;
        games++;
        chess_init(&s);
        char *at = line + used, uci[8];
        for (int ply = 1; sscanf(at, "%7s%n", uci, &used) == 1; ply++) {
            at += used;
            chess_move_t m;
            CHECK(fight_parse_move(&s, uci, &m), "game %s: %s at ply %d is not legal", id, uci, ply);
            make_bot_move(&s, m);
            bool ep = en_passant_legal(&s);
            if (ply >= 8 && (ply % 4 == 0 || ep)) check_position(&s);
            en_passant_positions += ep;
        }
    }
    fclose(f);
    CHECK(games == 23, "games.txt holds %d games, not 23", games);
    printf("mirror: %d positions of %d games, %d candidates, %d positions with a legal en passant: every verdict equals the engine's\n",
           positions, games, candidates, en_passant_positions);
}

/* ---- (b) the storyboard ---- */

static int find_move(const EngineStory *s, const char *text)
{
    for (int i = 0; i < s->moves; i++)
        if (!strcmp(s->move[i].text, text)) return i;
    return -1;
}

static void test_story(void)
{
    static EngineStory s;
    char why[200] = "";
    bool ok = engine_story_build(&s, why, sizeof why);
    CHECK(ok, "the story did not build: %s", why);
    if (!ok) return;
    CHECK(s.moves == 44 && s.legal == 37 && s.rejected == 7, "moves %d legal %d rejected %d", s.moves, s.legal, s.rejected);
    CHECK(s.pieces == 15, "pieces %d", s.pieces);
    CHECK(s.colour_mask[WHITE] == 0x000000100C04E3BDull, "mask %016llX", s.colour_mask[WHITE]);
    CHECK(s.klass_count[ENGINE_FULL_SCAN] == 2 && s.klass_count[ENGINE_ONE_RAY] == 26 && s.klass_count[ENGINE_NOT_ALIGNED] == 16,
          "classes %d / %d / %d", s.klass_count[0], s.klass_count[1], s.klass_count[2]);
    CHECK(s.base_n == 14 && !s.in_check, "base scan %d, in check %d", s.base_n, s.in_check);
    CHECK(s.naive_total == 610 && s.vector_total == 109, "totals %d / %d", s.naive_total, s.vector_total);
    static const char *const shown[3] = { "Nd4-f5", "Nc3xe4", "Ke1-d2" };
    static const int naive[3] = { 14, 10, 18 }, vector[3] = { 0, 3, 18 };
    for (int i = 0; i < 3; i++) {
        const EngineStoryMove *m = s.show[i] >= 0 ? &s.move[s.show[i]] : NULL;
        CHECK(m && !strcmp(m->text, shown[i]), "shown move %d is %s, not %s", i, m ? m->text : "none", shown[i]);
        if (m) CHECK(m->naive_n == naive[i] && m->vector_n == vector[i], "%s: %d / %d squares", shown[i], m->naive_n, m->vector_n);
    }
    int b = find_move(&s, "Nc3xe4");
    CHECK(b >= 0 && s.move[b].illegal && s.move[b].naive_sq[s.move[b].naive_n - 1] == 25, "Nc3xe4's naive scan ends on b4");
    CHECK(!strcmp(s.last_move, "7...Ne4"), "last move %s", s.last_move);
    CHECK(strstr(s.note, "GAME 38 OF THE BOT'S 100 GAMES AGAINST STOCKFISH 17.1 (UCI_Elo 2000), 2026-10-19") != NULL, "note: %s", s.note);
    printf("story: %s\n", s.note);
    printf("story: %d candidates, %d legal, %d illegal; squares %d against %d\n", s.moves, s.legal, s.rejected, s.naive_total, s.vector_total);
}

/* ---- (c) the quoted lines ---- */

static void test_excerpts(void)
{
    static const int c_lines[] = { 732, 736, 741, 747, 759, 760, 762, 885, 890, 893, 895, 896, 898 };
    static const char *const c_anchors[] = { "Key insight", "void under_check_vectors(", "under_check_base", "== KING", "int8_t dr",
                                             "int8_t dc", "bool aligned", "void generate_legal_moves(", "color_bitmask", "while (pieces",
                                             "__builtin_ctzll", "pieces &= pieces - 1", "generate_piece_moves" };
    EngineCodeLine out[13];
    CHECK(engine_excerpt("chess.c", c_lines, c_anchors, 13, out) == 13, "chess.c's quoted lines moved (the slide names line 736)");
    static const int strip[] = { 741, 747, 759, 760, 762 };         /* the slide's code strip */
    CHECK(engine_excerpt("chess.c", strip, NULL, 5, out) == 5 && strlen(out[1].text) == 139,
          "line 747 in the strip is %zu characters, not 139", strlen(out[1].text));
    static const int h_lines[] = { 25, 26, 27, 28 };
    static const char *const h_anchors[] = { "piece_bitmask[6]", "color_bitmask[2]", "board[64]", "king_sq[2]" };
    CHECK(engine_excerpt("chess.h", h_lines, h_anchors, 4, out) == 4, "chess.h's quoted lines moved");
    static const char *const wrong[] = { "no such text" };
    CHECK(engine_excerpt("chess.c", c_lines, wrong, 1, out) == -1, "a wrong anchor is not refused");
}

int main(void)
{
    zobrist_init();
    test_corpus();
    test_story();
    test_excerpts();
    if (failures) { printf("engine_test: %d FAILED\n", failures); return 1; }
    printf("engine_test: all passed\n");
    return 0;
}

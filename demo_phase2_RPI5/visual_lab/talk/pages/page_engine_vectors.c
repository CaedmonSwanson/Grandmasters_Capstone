/*
 * page_engine_vectors.c - the page of the slide engine_vectors, "Engine: vector search"
 * (engine.md 2.5): how the handwritten engine decides that a move is legal, on a real position.
 *
 * Game 38 of the bot's match against Stockfish, after the bot's 7...Ne4 (its bishop on b4 pins
 * White's knight on c3). The slide is five steps, Space between them (the user's feedback of
 * 2026-12-07: slow, one idea at a time): 1, 6 s, the board becomes the 64 bytes chess.c keeps and
 * the colour mask; 2, 10 s, the bit scan of generate_legal_moves hops from piece to piece (15
 * pieces in 15 steps, not 64 squares), then the knight on d4 is lit; 3, 5 s, is a move of that
 * knight legal? First the left board, the first draft's way: a full scan out from the king for the
 * move; then the right, under_check_vectors: d4 is on none of the king's lines, so nothing is
 * scanned; 4, 5 s, the knight on c3: the full scan again, then the one line it is on, walked out to
 * the bishop: every move of it is illegal; 5, 8 s, all the candidate moves through both tests,
 * where the reads fell and the measured cost of both from the benchmark's results file. The code
 * strip quotes the lines of chess.c being shown, as written. The four chips at the top name the
 * parts (steps 3 and 4 are part 3).
 *
 * Every fact is the engine's: the story is replayed and checked against under_attack and
 * under_check_vectors in load (engine_story.c), the quoted lines are read from chess.c and chess.h
 * and checked by their text, and the two measured tiles read engine_results (without a file they
 * say so, and the rest of the slide stands). draw is a pure function of t; nothing is allocated or
 * read from disk while drawing.
 */
#include "../talk_page.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "../engine_trace.h"
#include "../../tree3d/inspect_position.h"
#include "engine_draw.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The parts on the slide's clock; Space starts each one. The slide waits STEP_GAP before a part begins
 * (TalkPage.steps), so the picture it holds is the last of the part before. */
#define STEP_GAP 0.05
#define STEP_LOOP 6.0           /* 2: the piece loop */
#define STEP_D4 16.0            /* 3: the knight on d4 */
#define STEP_C3 21.0            /* 4: the knight on c3 */
#define STEP_ALL 26.0           /* 5: every move */
#define LENGTH 34.0
#define HOP0 6.4                /* the bit scan's first piece */
#define HOP 0.6                 /* seconds a piece */
#define SWEEP0 26.4             /* the first of every move */
#define SWEEP 0.1               /* seconds a move */

/* the layout (engine.md 2.5.2); page coordinates, 1600 x 1030 */
#define LEFT_X 32
#define RIGHT_X 960
#define BOARD_Y 122
#define BOARD_W 608
#define MID_X 656
#define MID_W 288
#define TEXT_W 262              /* the middle column's text: clear of the rank digits at x 940 */
#define TILE_Y 764
#define TILE_H 80

static EngineStory story;
static bool story_ok;
static char story_why[200];
static EngineCodeLine code_h[4], code_loop[5], code_vec[5], code_key[5];
static bool code_ok;
static double naive_ns, vector_ns;
static bool measured;
static const EngineResults *bench;
static int knight_hop[2];       /* the bit scan's index of the two knights the slide checks: d4 (not on a king's
                                   line, story.show[0]) and c3 (pinned, story.show[1]) */

static const Color byte_empty = { 58, 84, 71, 255 };
static const Color light_square = { 52, 78, 64, 255 }, dark_square = { 25, 42, 34, 255 };   /* the kit's (play_screen.c:23) */

static KitBoard left_board, right_board;

/* ---- small helpers ---- */

static float seg(double t, double a, double b)          /* 0..1 from a to b */
{
    return kit_seg(t, a, b - a);
}

static Vector2 centre(const KitBoard *b, int sq)
{
    Rectangle r = kit_board_square(b, sq);
    return (Vector2){ r.x + r.width / 2, r.y + r.height / 2 };
}

static void square_name(int sq, char *out)
{
    out[0] = (char)('a' + (sq & 7));
    out[1] = (char)('1' + (sq >> 3));
    out[2] = 0;
}

static const char *piece_word(int piece)
{
    static const char *const word[7] = { "", "pawn", "knight", "bishop", "rook", "queen", "king" };
    return word[piece & 7];
}

/* A square covered in its own colour: hides its piece while the pieces fade in. */
static void cover_square(const KitBoard *b, int sq, float a)
{
    if (!(a > 0)) return;
    Color c = ((sq >> 3) + (sq & 7)) % 2 ? light_square : dark_square;
    DrawRectangleRec(kit_board_square(b, sq), kit_alpha(c, a));
}

/* A frame inside a square that leaves what is drawn there alone (the right board's bytes). */
static void ring(const KitBoard *b, int sq, Color c, float thick)
{
    Rectangle r = kit_board_square(b, sq);
    DrawRectangleLinesEx((Rectangle){ r.x + 2, r.y + 2, r.width - 4, r.height - 4 }, thick, c);
}

/* The board's coordinates: files under it, ranks left of it. */
static void coordinates(const KitBoard *b, float rank_x, float a)
{
    const TalkKit *k = kit();
    for (int i = 0; i < 8; i++) {
        char file[2] = { (char)('a' + i), 0 }, rank[2] = { (char)('1' + i), 0 };
        Rectangle f = kit_board_square(b, i), r = kit_board_square(b, i * 8);
        kit_text_centered(k->mono, file, f.x + f.width / 2, b->rect.y + b->rect.height + 4, KIT_NOTE, kit_alpha(k->muted, a));
        kit_text_centered(k->mono, rank, rank_x, r.y + (r.height - KIT_NOTE) / 2, KIT_NOTE, kit_alpha(k->muted, a));
    }
}

/* The squares a test has read by time t: each lights at t0 + i * step, bright when just read,
 * then held at 0.55. Returns how many are lit. */
static int lit_scan(const KitBoard *b, const unsigned char *sq, int n, double t0, double step, double t, Color c)
{
    int shown = 0;
    for (int i = 0; i < n; i++) {
        double at = t0 + i * step;
        if (t < at) break;
        float fresh = 1 - kit_seg(t, at, 0.3);
        kit_board_tint(b, 1ull << sq[i], c, 0.55f + 0.35f * fresh);
        shown++;
    }
    return shown;
}

/* ---- load ---- */

static bool vectors_load(void)
{
    lab_inspect_engine_init();                          /* zobrist_init, once for the whole program */
    story_ok = engine_story_build(&story, story_why, sizeof story_why);
    if (!story_ok) { printf("engine_vectors: %s\n", story_why); return false; }
    static const int h[] = { 25, 26, 27, 28 }, loop[] = { 890, 893, 895, 896, 898 }, vec[] = { 741, 747, 759, 760, 762 },
                     key[] = { 732, 733, 734, 735, 762 };
    static const char *const h_a[] = { "piece_bitmask[6]", "color_bitmask[2]", "board[64]", "king_sq[2]" };
    static const char *const loop_a[] = { "color_bitmask", "while (pieces", "__builtin_ctzll", "pieces &= pieces - 1", "generate_piece_moves" };
    static const char *const vec_a[] = { "under_check_base", "== KING", "int8_t dr", "int8_t dc", "bool aligned" };
    static const char *const key_a[] = { "Key insight", "redundant", "check_vectors", "between iterations", "bool aligned" };
    code_ok = engine_excerpt("chess.h", h, h_a, 4, code_h) == 4 && engine_excerpt("chess.c", loop, loop_a, 5, code_loop) == 5 &&
              engine_excerpt("chess.c", vec, vec_a, 5, code_vec) == 5 && engine_excerpt("chess.c", key, key_a, 5, code_key) == 5;
    if (!code_ok) { printf("engine_vectors: the quoted lines of chess.c or chess.h moved\n"); return false; }
    for (int i = 0; i < 2; i++) {
        knight_hop[i] = -1;
        for (int p = 0; p < story.pieces; p++)
            if (story.piece_order[p] == story.move[story.show[i]].from) knight_hop[i] = p;
    }
    if (knight_hop[0] < 0 || knight_hop[1] < 0) { printf("engine_vectors: the story's pieces are not in its bit scan\n"); return false; }
    bench = engine_results(ENGINE_BENCH);
    measured = engine_results_number(bench, "walk.naive_filter_ns", &naive_ns) &&
               engine_results_number(bench, "walk.vector_filter_ns", &vector_ns) && naive_ns > 0 && vector_ns > 0;
    engine_draw_load();
    left_board = (KitBoard){ .rect = { LEFT_X, BOARD_Y, BOARD_W, BOARD_W }, .cells = story.cells };
    right_board = (KitBoard){ .rect = { RIGHT_X, BOARD_Y, BOARD_W, BOARD_W }, .cells = story.cells };
    return true;
}

static void vectors_unload(void)
{
    engine_draw_unload();
}

/* ---- the steps ---- */

/* Stage 2's hop: the piece the scan is on (-1 before it starts, story.pieces once every piece is done). */
static int hop_of(double t)
{
    if (t < HOP0) return -1;
    return (int)fmin(story.pieces, floor((t - HOP0) / HOP));
}

/* Steps 3 and 4: which knight is checked (0: d4, 1: c3; -1: neither) and where its step starts. */
static int knight_of(double t, double *t0)
{
    if (t < STEP_D4 || t >= STEP_ALL) return -1;
    *t0 = t < STEP_C3 ? STEP_D4 : STEP_C3;
    return t < STEP_C3 ? 0 : 1;
}

/* Steps 3 and 4, one knight, in the order the user tells it: first the left board (the first version's
 * full scan out from the king, 1.8 s), then the right (the king's lines; the one the knight is on walked
 * out to an attacker, a square every 0.25 s; then every move of the knight). Slide times. */
typedef struct { const EngineStoryMove *m; double scan, scan_step, scan_done, lines, walk, walk_done, moves; } KnightTimes;

static KnightTimes knight_times(int knight, double t0)
{
    KnightTimes k;
    k.m = &story.move[story.show[knight]];
    k.scan = t0 + 0.6;
    k.scan_step = k.m->naive_n > 0 ? 1.8 / k.m->naive_n : 0.1;
    k.scan_done = k.scan + k.scan_step * k.m->naive_n;
    k.lines = t0 + 2.5;
    k.walk = t0 + 3.0;
    k.walk_done = k.m->klass == ENGINE_ONE_RAY ? k.walk + 0.25 * k.m->vector_n : k.walk;
    k.moves = k.walk_done + 0.15;
    return k;
}

/* Step 5: the move flashing at t (-1 when none). */
static int sweep_move(double t)
{
    if (t < SWEEP0 || t >= SWEEP0 + SWEEP * story.moves) return -1;
    return (int)floor((t - SWEEP0) / SWEEP);
}

static double sweep_end(void)
{
    return SWEEP0 + SWEEP * story.moves;
}

/* ---- the header band: stage chips, the source ---- */

static int stage_of(double t)
{
    return t < STEP_LOOP ? 1 : t < STEP_D4 ? 2 : t < STEP_ALL ? 3 : 4;
}

static void header(double t)
{
    const TalkKit *k = kit();
    static const Rectangle chip[4] = { { 32, 12, 184, 38 }, { 224, 12, 154, 38 }, { 386, 12, 113, 38 }, { 507, 12, 140, 38 } };
    static const char *const name[4] = { "1 BYTES + MASKS", "2 PIECE LOOP", "3 LEGAL?", "4 ALL MOVES" };
    int stage = stage_of(t);
    for (int i = 0; i < 4; i++) kit_chip(chip[i], name[i], k->mint, stage == i + 1 && t >= 0.6);
    kit_text_right(k->mono, "chess.c  under_check_vectors()  line 736", 1568, 20, KIT_NOTE, k->muted);
}

/* ---- the captions over the boards ---- */

static void captions(double t)
{
    const TalkKit *k = kit();
    const char *left, *right;
    char count[48];
    double swap_at = 0;
    if (t < STEP_LOOP) { left = "The position"; right = "What the engine stores"; }
    else if (t < STEP_D4) {
        int hop = hop_of(t), pieces = hop < 0 ? 0 : hop >= story.pieces ? story.pieces : hop + 1;
        int moves = story.first_move[pieces];
        snprintf(count, sizeof count, "%d candidate move%s", moves, moves == 1 ? "" : "s");
        left = count;
        right = "The bit scan, piece by piece";
        swap_at = STEP_LOOP;
    } else if (t < STEP_ALL) {
        left = talk_text_or("engine.caption_first", "First version: scan out from the king");
        right = talk_text_or("engine.caption_ray", "Now: only the king's line it is on");
        swap_at = STEP_D4;
    } else {
        left = talk_text_or("engine.caption_naive", "Full scan for every move");
        right = talk_text_or("engine.caption_vector", "under_check_vectors(): one line");
        swap_at = STEP_ALL;
    }
    float swap = swap_at > 0 ? kit_ease(seg(t, swap_at, swap_at + 0.4)) : 1;
    kit_text(k->body, left, LEFT_X, 84, KIT_BODY, kit_alpha(k->ink, swap));
    kit_text(k->body, right, RIGHT_X, 84, KIT_BODY, kit_alpha(k->ink, swap));
}

/* ---- the two boards ---- */

/* The bytes of the board, mono 34: white pieces ink, black cyan, empty squares dim; rank 1 first,
 * a rank every 0.35 s from 0.6 s. */
static void board_bytes(const KitBoard *b, double t, float a)
{
    const TalkKit *k = kit();
    for (int sq = 0; sq < 64; sq++) {
        double at = 0.6 + 0.35 * (sq >> 3);
        float shown = seg(t, at, at + 0.3) * a;
        if (!(shown > 0)) continue;
        unsigned char v = story.bytes[sq];
        char text[4];
        snprintf(text, sizeof text, "%02X", v);
        Color c = v == 0 ? byte_empty : (v & 8) ? k->cyan : k->ink;
        Rectangle r = kit_board_square(b, sq);
        kit_text_centered(k->mono, text, r.x + r.width / 2, r.y + (r.height - 34) / 2, 34, kit_alpha(c, shown));
    }
}

static void move_arrow(const KitBoard *b, const EngineStoryMove *m, Color c, float k, float a)
{
    kit_arrow(centre(b, m->from), centre(b, m->to), 6, kit_alpha(c, 0.95f * a), k);
}

/* The line from the attacker to the king, in alarm. */
static void attack_line(const KitBoard *b, int attacker, int king, float a)
{
    if (attacker < 0 || !(a > 0)) return;
    kit_arrow(centre(b, attacker), centre(b, king), 5, kit_alpha(kit()->alarm, a), 1);
    kit_board_ring(b, attacker, kit_alpha(kit()->alarm, a), 4);
}

/* The heat map of step 5: a square's tint is its share of the reads. */
static void heat(const KitBoard *b, const unsigned char *count, Color c, float a)
{
    int most = 1;
    for (int sq = 0; sq < 64; sq++) most = count[sq] > most ? count[sq] : most;
    for (int sq = 0; sq < 64; sq++)
        if (count[sq]) kit_board_tint(b, 1ull << sq, c, a * (0.12f + 0.78f * (float)count[sq] / (float)most));
}

/* The squares and the pieces fading in, the coordinates. */
static void board_base(const KitBoard *b, double t, float pieces, float rank_x)
{
    const TalkKit *k = kit();
    float squares = kit_ease(seg(t, 0, 0.3));
    kit_board(b);
    for (int sq = 0; sq < 64; sq++)
        if (story.cells[sq] != ' ') cover_square(b, sq, 1 - pieces);
    if (squares < 1) DrawRectangleRec(b->rect, kit_alpha(k->bg, 1 - squares));
    coordinates(b, rank_x, squares);
}

/* Steps 3 and 4 on the left board: the first draft's full scan out from the king for one move of the
 * knight, square by square, and its verdict. */
static void left_knight(double t, int knight, double t0)
{
    const TalkKit *k = kit();
    const KitBoard *b = &left_board;
    KnightTimes at = knight_times(knight, t0);
    const EngineStoryMove *m = at.m;
    move_arrow(b, m, k->cyan, kit_ease_out(seg(t, t0 + 0.2, t0 + 0.6)), 1);
    if (t >= at.scan) kit_board_ring(b, m->king_after, k->cyan, 4);       /* where the scan starts */
    lit_scan(b, m->naive_sq, m->naive_n, at.scan, at.scan_step, t, k->gold);
    if (m->illegal && t >= at.scan_done)
        attack_line(b, m->naive_sq[m->naive_n - 1], m->king_after, kit_ease(seg(t, at.scan_done, at.scan_done + 0.3)));
}

/* Steps 3 and 4 on the right board: the king's lines, the knight on one of them or on none; on one,
 * that line is walked out from the king; then every move of the knight, legal in mint, illegal in alarm. */
static void right_knight(double t, int knight, double t0, double idle, bool held)
{
    const TalkKit *k = kit();
    const KitBoard *b = &right_board;
    KnightTimes at = knight_times(knight, t0);
    const EngineStoryMove *m = at.m;
    Vector2 kc = centre(b, story.king);
    float lines = kit_ease(seg(t, at.lines, at.lines + 0.4));
    static const int dir[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
    int sign_r = m->dr > 0 ? 1 : m->dr < 0 ? -1 : 0, sign_c = m->dc > 0 ? 1 : m->dc < 0 ? -1 : 0;
    for (int d = 0; d < 8; d++) {
        int r = story.king >> 3, c = story.king & 7, last = -1;
        for (int s = 1; s < 8; s++) {
            int rr = r + dir[d][1] * s, cc = c + dir[d][0] * s;
            if (rr < 0 || rr > 7 || cc < 0 || cc > 7) break;
            last = rr * 8 + cc;
        }
        bool its_line = m->klass == ENGINE_ONE_RAY && dir[d][1] == sign_r && dir[d][0] == sign_c;
        if (last >= 0) DrawLineEx(kc, centre(b, last), its_line ? 4 : 2, kit_alpha(its_line ? k->gold : k->mint, (its_line ? 0.9f : 0.45f) * lines));
    }
    kit_board_ring(b, story.king, kit_alpha(k->cyan, lines), 4);
    float pulse = held ? 0.75f + 0.25f * sinf((float)(idle * 3.14159265)) : 1;
    kit_board_ring(b, m->from, kit_alpha(m->klass == ENGINE_ONE_RAY ? k->gold : k->cyan, lines * pulse), 5);

    /* on a line: walk it out from the king to the attacker */
    if (m->klass == ENGINE_ONE_RAY) {
        lit_scan(b, m->vector_sq, m->vector_n, at.walk, 0.25, t, k->mint);
        if (m->illegal && t >= at.walk_done)
            attack_line(b, m->vector_sq[m->vector_n - 1], story.king, kit_ease(seg(t, at.walk_done, at.walk_done + 0.3)));
    }
    /* every move of the knight, one after another */
    int hop = knight_hop[knight];
    for (int i = story.first_move[hop]; i < story.first_move[hop + 1]; i++) {
        double shown = at.moves + 0.1 * (i - story.first_move[hop]);
        if (t < shown) break;
        move_arrow(b, &story.move[i], story.move[i].illegal ? k->alarm : k->mint, kit_ease_out(seg(t, shown, shown + 0.3)), 1);
    }
}

static void left_side(double t, double idle, bool held)
{
    const TalkKit *k = kit();
    const KitBoard *b = &left_board;
    board_base(b, t, kit_ease(seg(t, 0.2, 0.6)), 12 + 4);

    /* step 2: the piece the scan found, its candidate targets as dots; then the knight on d4 */
    int hop = hop_of(t);
    float dots = t < STEP_D4 ? 1 : 1 - seg(t, STEP_D4, STEP_D4 + 0.4);
    if (hop >= 0 && dots > 0) {
        bool done = hop >= story.pieces;
        int lit = done ? knight_hop[0] : hop;
        float settle = done ? kit_ease(seg(t, HOP0 + HOP * story.pieces, HOP0 + HOP * story.pieces + 0.4)) : 0;
        for (int p = 0; p <= (done ? story.pieces - 1 : hop); p++)
            for (int i = story.first_move[p]; i < story.first_move[p + 1]; i++) {
                float alpha = p == lit ? 1.0f : 0.4f * (1 - 0.6f * settle);
                DrawCircleV(centre(b, story.move[i].to), p == lit ? 11 : 9, kit_alpha(k->gold, alpha * dots));
            }
        float pulse = done && held ? 0.75f + 0.25f * sinf((float)(idle * 3.14159265)) : 1;
        kit_board_ring(b, story.piece_order[lit], kit_alpha(done ? k->gold : k->cyan, dots * pulse), done ? 6 : 4);
    }

    /* steps 3 and 4: the full scan for one move of the knight */
    double t0;
    int knight = knight_of(t, &t0);
    if (knight >= 0) left_knight(t, knight, t0);

    /* step 5: every move, then where the reads fell */
    int s = sweep_move(t);
    if (s >= 0) {
        const EngineStoryMove *e = &story.move[s];
        for (int j = 0; j < e->naive_n; j++) kit_board_tint(b, 1ull << e->naive_sq[j], k->gold, 0.7f);
        move_arrow(b, e, k->cyan, 1, 0.9f);
    }
    double end = sweep_end();
    if (t >= end) {
        heat(b, story.heat_naive, k->gold, kit_ease(seg(t, end, end + 0.8)));
        const EngineStoryMove *pin = &story.move[story.show[1]];
        float breathe = held ? 0.75f + 0.25f * sinf((float)(idle * 3.14159265)) : 1;
        attack_line(b, pin->naive_sq[pin->naive_n - 1], story.king, kit_ease(seg(t, end + 0.8, end + 1.2)) * breathe);
    }
}

static void right_side(double t, double idle, bool held)
{
    const TalkKit *k = kit();
    const KitBoard *b = &right_board;
    /* the bytes stay through the piece loop and cross-fade to pieces as step 3 begins */
    float pieces = t < STEP_D4 ? 0 : kit_ease(seg(t, STEP_D4, STEP_D4 + 0.4));
    board_base(b, t, pieces, RIGHT_X - 20);
    if (pieces < 1) board_bytes(b, t, 1 - pieces);

    /* step 1: gold rings on the set bits of the colour mask; step 2: the scan hops along them */
    double rings = 3.6;
    if (t >= rings && t < STEP_D4) {
        int hop = hop_of(t);
        for (int i = 0; i < story.pieces; i++) {
            double at = rings + 1.6 * i / story.pieces;
            if (t < at) break;
            Color c = hop >= 0 && i < hop ? kit_alpha(k->muted, 0.8f) : k->gold;
            if (i != hop) ring(b, story.piece_order[i], c, 3);
        }
        if (hop >= 0 && hop < story.pieces) ring(b, story.piece_order[hop], k->cyan, 5);
    }

    /* steps 3 and 4: the king's lines and the knight */
    double t0;
    int knight = knight_of(t, &t0);
    if (knight >= 0) right_knight(t, knight, t0, idle, held);

    /* step 5 */
    int s = sweep_move(t);
    if (s >= 0) {
        const EngineStoryMove *e = &story.move[s];
        for (int j = 0; j < e->vector_n; j++) kit_board_tint(b, 1ull << e->vector_sq[j], k->mint, 0.7f);
        move_arrow(b, e, k->cyan, 1, 0.9f);
    }
    double end = sweep_end();
    if (t >= end) {
        heat(b, story.heat_vector, k->mint, kit_ease(seg(t, end, end + 0.8)));
        const EngineStoryMove *pin = &story.move[story.show[1]];
        float breathe = held ? 0.75f + 0.25f * sinf((float)(idle * 3.14159265)) : 1;
        attack_line(b, pin->vector_sq[pin->vector_n - 1], story.king, kit_ease(seg(t, end + 0.8, end + 1.2)) * breathe);
    }
}

/* ---- the middle column ---- */

/* Steps 3 and 4: the knight, the move the left board scans, whether it is on a king's line, the verdict. */
static void middle_knight(double t, int knight, double t0)
{
    const TalkKit *k = kit();
    KnightTimes at = knight_times(knight, t0);
    const EngineStoryMove *m = at.m;
    char line[96], from[3], attacker_at[3];
    float y = BOARD_Y, a = kit_ease(seg(t, t0, t0 + 0.4));
    square_name(m->from, from);
    snprintf(line, sizeof line, "THE KNIGHT ON %s", from);
    kit_label(line, MID_X, y, kit_alpha(k->muted, a));
    kit_text_fit(k->body, m->text, MID_X, y + 28, 60, 40, MID_W, kit_alpha(k->ink, a));
    float b = kit_ease(seg(t, at.lines, at.lines + 0.4));
    kit_label("ON A LINE OF THE KING?", MID_X, y + 116, kit_alpha(k->muted, b));
    bool aligned = m->klass == ENGINE_ONE_RAY;
    const char *way = !aligned ? "NO" : m->dr == 0 ? "RANK" : m->dc == 0 ? "FILE" : "DIAGONAL";
    kit_text_fit(k->body, way, MID_X, y + 146, 60, 40, TEXT_W, kit_alpha(aligned ? k->gold : k->mint, b));
    int hop = knight_hop[knight], moves = story.first_move[hop + 1] - story.first_move[hop];
    float c = kit_ease(seg(t, at.moves, at.moves + 0.4));
    if (aligned && m->illegal && m->vector_n > 0) {
        int attacker = m->vector_sq[m->vector_n - 1];
        square_name(attacker, attacker_at);
        snprintf(line, sizeof line, "a %s on %s: all %d moves illegal", piece_word(story.bytes[attacker]), attacker_at, moves);
    } else {
        snprintf(line, sizeof line, "nothing to scan: all %d moves legal", moves);
    }
    kit_paragraph(k->body, line, (Rectangle){ MID_X, y + 232, TEXT_W, 160 }, 28, kit_alpha(m->illegal ? k->alarm : k->mint, c));
}

static void middle(double t)
{
    const TalkKit *k = kit();
    char line[200], name[8], from[3];
    float y = BOARD_Y;
    if (t >= 0.6 && t < STEP_LOOP) {
        /* chess.h:25-27: 64 bytes, one a square; 6 + 2 masks of 64 bits */
        float a = kit_ease(seg(t, 0.6, 1.0)), b = kit_ease(seg(t, 3.4, 3.8));
        kit_label("THE BOARD IN MEMORY", MID_X, y, kit_alpha(k->muted, a));
        kit_text(k->body, "64 bytes", MID_X, y + 34, 60, kit_alpha(k->ink, a));
        kit_text(k->body, "one a square", MID_X, y + 100, 28, kit_alpha(k->muted, a));
        kit_text(k->body, "8 masks", MID_X, y + 160, 60, kit_alpha(k->gold, b));
        kit_text(k->body, "of 64 bits each", MID_X, y + 226, 28, kit_alpha(k->muted, b));
        kit_paragraph(k->mono, "a byte: the piece in bits 0-2, its colour in bit 3", (Rectangle){ MID_X, y + 300, TEXT_W, 120 }, KIT_NOTE,
                      kit_alpha(k->muted, kit_ease(seg(t, 1.6, 2.0))));
        return;
    }
    if (t >= HOP0 && t < STEP_D4) {
        int hop = hop_of(t);
        bool done = hop >= story.pieces;
        int p = done ? knight_hop[0] : hop;
        int sq = story.piece_order[p], moves = story.first_move[p + 1] - story.first_move[p];
        square_name(sq, from);
        if (done) snprintf(line, sizeof line, "THE KNIGHT ON %s", from);
        else snprintf(line, sizeof line, "PIECE %d OF %d", hop + 1, story.pieces);
        kit_label(line, MID_X, y, done ? k->gold : k->muted);
        char letter[2] = { " PNBRQK"[story.bytes[sq] & 7], 0 };
        snprintf(name, sizeof name, "%s%s", letter[0] == 'P' ? "" : letter, from);
        kit_text_fit(k->body, name, MID_X, y + 28, 60, 40, MID_W, done ? k->gold : k->cyan);
        snprintf(line, sizeof line, "%d move%s", moves, moves == 1 ? "" : "s");
        kit_text(k->body, line, MID_X, y + 104, 40, k->ink);
        double last = HOP0 + HOP * (story.pieces - 1);
        if (t >= last) {
            snprintf(line, sizeof line, "%d pieces in %d steps, not 64 squares", story.pieces, story.pieces);
            kit_paragraph(k->body, line, (Rectangle){ MID_X, y + 236, TEXT_W, 200 }, 28, kit_alpha(k->mint, kit_ease(seg(t, last, last + 0.4))));
        }
        return;
    }
    double t0;
    int knight = knight_of(t, &t0);
    if (knight >= 0) { middle_knight(t, knight, t0); return; }
    int s = sweep_move(t);
    double end = sweep_end();
    if (t >= SWEEP0 && t < end) {
        snprintf(line, sizeof line, "MOVE %d OF %d", s + 1, story.moves);
        kit_label(line, MID_X, y, k->muted);
        kit_text_fit(k->body, story.move[s].text, MID_X, y + 28, 60, 40, MID_W, k->ink);
    }
    if (t >= SWEEP0) {
        /* the ticks: mint legal, alarm illegal, filled as the sweep goes */
        int n = s < 0 ? story.moves : s + 1;
        float w = (float)MID_W / story.moves;
        for (int i = 0; i < n; i++)
            DrawRectangleRec((Rectangle){ MID_X + i * w + 1, 560, w - 2, 24 }, story.move[i].illegal ? k->alarm : k->mint);
        DrawRectangleLinesEx((Rectangle){ MID_X - 2, 558, MID_W + 4, 28 }, 1, k->rule);
        int illegal = 0;
        for (int i = 0; i < n; i++) illegal += story.move[i].illegal;
        snprintf(line, sizeof line, "LEGAL %d   ILLEGAL %d", n - illegal, illegal);
        kit_label(line, MID_X, 596, k->muted);
    }
    if (t >= end) kit_label("WHERE THE READS FELL", MID_X, y, kit_alpha(k->muted, kit_ease(seg(t, end, end + 0.4))));
}

/* ---- the tiles under the boards ---- */

/* Steps 3 and 4: the squares each test read for the knight's move, and the verdicts. */
static void tiles_knight(double t, int knight, double t0)
{
    const TalkKit *k = kit();
    KnightTimes at = knight_times(knight, t0);
    const EngineStoryMove *m = at.m;
    char value[32];
    int ln = (int)fmin(m->naive_n, fmax(0, floor((t - at.scan) / at.scan_step) + 1));
    snprintf(value, sizeof value, "%d squares", ln);
    engine_draw_tile((Rectangle){ LEFT_X, TILE_Y, 296, TILE_H }, "FULL SCAN", value, k->gold, seg(t, at.scan - 0.2, at.scan));
    if (t >= at.scan_done)
        engine_draw_tile((Rectangle){ LEFT_X + 312, TILE_Y, 296, TILE_H }, "VERDICT", m->illegal ? "ILLEGAL" : "LEGAL",
                         m->illegal ? k->alarm : k->mint, seg(t, at.scan_done, at.scan_done + 0.2));
    bool aligned = m->klass == ENGINE_ONE_RAY;
    int rn = aligned ? (int)fmin(m->vector_n, fmax(0, floor((t - at.walk) / 0.25) + 1)) : 0;
    snprintf(value, sizeof value, "%d square%s", rn, rn == 1 ? "" : "s");
    engine_draw_tile((Rectangle){ RIGHT_X, TILE_Y, 296, TILE_H }, aligned ? "ONE LINE" : "NO LINE", value, k->mint,
                     seg(t, at.lines, at.lines + 0.4));
    if (t >= at.walk_done)
        engine_draw_tile((Rectangle){ RIGHT_X + 312, TILE_Y, 296, TILE_H }, "VERDICT", m->illegal ? "ILLEGAL" : "LEGAL",
                         m->illegal ? k->alarm : k->mint, seg(t, at.walk_done, at.walk_done + 0.2));
}

static void tiles(double t)
{
    const TalkKit *k = kit();
    char value[64];
    /* steps 1 and 2: the mask, across the right tiles */
    if (t >= 3.6 && t < STEP_D4) {
        unsigned long long mask = story.colour_mask[story.turn];
        if (t < HOP0) {
            snprintf(value, sizeof value, "color_bitmask[%s] = 0x%016llX", story.turn ? "BLACK" : "WHITE", mask);
            kit_typed(k->mono, value, RIGHT_X, TILE_Y + 24, 26, k->gold, seg(t, 3.6, 5.2));
        } else {
            int hop = hop_of(t);
            for (int i = 0; i <= hop && i < story.pieces; i++) mask &= mask - 1;
            snprintf(value, sizeof value, "pieces = 0x%016llX", mask);
            kit_text(k->mono, value, RIGHT_X, TILE_Y + 22, 30, k->cyan);
            kit_label("pieces &= pieces - 1: the lowest set bit goes", RIGHT_X, TILE_Y + 62, k->muted);
        }
    }
    double t0;
    int knight = knight_of(t, &t0);
    if (knight >= 0) tiles_knight(t, knight, t0);
    /* step 5: the totals count up, then the measured cost of both filters */
    double end = sweep_end();
    if (t >= SWEEP0 && t < end + 0.8) {
        int s = sweep_move(t), n = s < 0 ? story.moves : s + 1, naive = 0, vector = story.base_n;
        for (int j = 0; j < n; j++) { naive += story.move[j].naive_n; vector += story.move[j].vector_n; }
        char label[48];
        snprintf(value, sizeof value, "%d squares", naive);
        snprintf(label, sizeof label, "ALL %d MOVES", story.moves);
        engine_draw_tile((Rectangle){ LEFT_X, TILE_Y, 296, TILE_H }, label, value, k->gold, 1);
        snprintf(value, sizeof value, "%d squares", vector);
        snprintf(label, sizeof label, "ALL %d MOVES + 1 SCAN", story.moves);
        engine_draw_tile((Rectangle){ RIGHT_X, TILE_Y, 296, TILE_H }, label, value, k->mint, 1);
        int illegal = 0;
        for (int j = 0; j < n; j++) illegal += story.move[j].illegal;
        snprintf(value, sizeof value, "%d", illegal);
        engine_draw_tile((Rectangle){ LEFT_X + 312, TILE_Y, 296, TILE_H }, "ILLEGAL", value, k->alarm, 1);
        engine_draw_tile((Rectangle){ RIGHT_X + 312, TILE_Y, 296, TILE_H }, "ILLEGAL", value, k->alarm, 1);
    }
    if (t >= end + 0.8) {
        float b = seg(t, end + 1.4, end + 1.8);       /* the totals stay; the measured cost arrives */
        char label[48];
        snprintf(label, sizeof label, "SQUARES SCANNED, %d MOVES", story.moves);
        snprintf(value, sizeof value, "%d", story.naive_total);
        engine_draw_tile((Rectangle){ LEFT_X, TILE_Y, 296, TILE_H }, label, value, k->gold, 1);
        snprintf(value, sizeof value, "%d", story.vector_total);
        engine_draw_tile((Rectangle){ RIGHT_X, TILE_Y, 296, TILE_H }, label, value, k->mint, 1);
        if (measured) {
            engine_draw_tile((Rectangle){ LEFT_X + 312, TILE_Y, 296, TILE_H }, "MEASURED PER POSITION", kit_si(naive_ns * 1e-9, "s"), k->gold, b);
            engine_draw_tile((Rectangle){ RIGHT_X + 312, TILE_Y, 296, TILE_H }, "MEASURED PER POSITION", kit_si(vector_ns * 1e-9, "s"), k->mint, b);
            float r = kit_ease(seg(t, end + 2.2, end + 2.6));
            if (r > 0) {
                double ratio = naive_ns / vector_ns;
                snprintf(value, sizeof value, ratio < 100 ? "%.1fx" : "%.0fx", ratio);
                kit_text_centered(k->mono, value, MID_X + MID_W / 2, TILE_Y - 4, 56, kit_alpha(k->cyan, r));
                kit_text_centered(k->mono, "LESS TIME", MID_X + MID_W / 2, TILE_Y + 56, KIT_NOTE, kit_alpha(k->muted, r));
            }
        } else if (b > 0) {
            kit_missing((Rectangle){ LEFT_X + 312, TILE_Y, 296, TILE_H }, "TIME", "make engine_bench");
            kit_missing((Rectangle){ RIGHT_X + 312, TILE_Y, 296, TILE_H }, "TIME", "make engine_bench");
        }
    }
}

/* ---- the code strip: one block of code a part, its lines lit as they are shown ---- */

static void code(double t)
{
    Rectangle strip = { 32, 850, 1536, 174 };
    if (t < 0.6) { engine_draw_code(strip, "", NULL, 0, 0, 0); return; }
    if (t < STEP_LOOP) {
        engine_draw_code(strip, "chess.h", code_h, 4, t < 3.4 ? 1 << 2 : 1 << 1, seg(t, 0.6, 0.9));
        return;
    }
    if (t < STEP_D4) {
        int hop = hop_of(t);
        int lit = hop < 0 ? 1 << 0 : hop >= story.pieces ? 1 << 4 : (1 << 2) | (1 << 3) | (1 << 4);
        engine_draw_code(strip, "chess.c  generate_legal_moves()", code_loop, 5, lit, seg(t, STEP_LOOP, STEP_LOOP + 0.3));
        return;
    }
    double end = sweep_end();
    if (t < end) {
        double t0;
        int knight = knight_of(t, &t0), lit = 1 << 4;
        if (knight >= 0 && story.move[story.show[knight]].klass == ENGINE_ONE_RAY) lit = (1 << 2) | (1 << 3) | (1 << 4);
        engine_draw_code(strip, "chess.c  under_check_vectors()", code_vec, 5, lit, seg(t, STEP_D4, STEP_D4 + 0.4));
        return;
    }
    engine_draw_code(strip, "chess.c  the author's comment above under_check_vectors()", code_key, 5, 0xF, seg(t, end, end + 0.4));
    engine_draw_origin(measured ? bench : NULL, 1548, 856);
}

/* ---- the page ---- */

static void vectors_draw(const TalkPageContext *ctx)
{
    double t = ctx->t > LENGTH ? LENGTH : ctx->t, idle = ctx->preview ? ctx->t : ctx->idle;
    bool held = ctx->held || ctx->t >= LENGTH;
    header(t);
    captions(t);
    left_side(t, idle, held);
    right_side(t, idle, held);
    middle(t);
    tiles(t);
    code(t);
}

const TalkPage page_engine_vectors = { .id = "engine_vectors", .length = LENGTH, .steps = { STEP_LOOP - STEP_GAP, STEP_D4 - STEP_GAP,
                                                                                             STEP_C3 - STEP_GAP, STEP_ALL - STEP_GAP },
                                       .load = vectors_load, .draw = vectors_draw, .unload = vectors_unload,
                                       .needs = "tools/engine_bench_data/games.txt (game g038), chess.c, chess.h" };

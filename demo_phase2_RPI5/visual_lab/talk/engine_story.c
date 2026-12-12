/*
 * engine_story.c - the storyboard of the slide engine_vectors (engine_story.h): game g038 of the
 * corpus replayed with chess.c to ply 14, every candidate move with the squares both legality
 * tests read, the three moves the slide plays, and the quoted lines of chess.c and chess.h.
 *
 * Every fact comes from the engine: the moves are replayed with fight_parse_move and
 * make_bot_move (so castling, en passant and the repetition history are the engine's own), the
 * candidates come from generate_piece_moves in the bit-scan order of generate_legal_moves, and
 * each verdict of the mirror (engine_trace.c) must equal under_attack's, and the kept list must
 * equal under_check_vectors' and generate_legal_moves', or the build fails and the slide shows its
 * "not available" card instead of a wrong picture.
 */
#include "engine_story.h"
#include "engine_trace.h"
#include "../../chess.h"
#include "../../bot_fight/rules.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static bool fail(char *why, size_t size, const char *format, ...)
{
    if (why && size) {
        va_list ap;
        va_start(ap, format);
        vsnprintf(why, size, format, ap);
        va_end(ap);
    }
    return false;
}

static void square_name(int sq, char *out)
{
    out[0] = (char)('a' + (sq & 7));
    out[1] = (char)('1' + (sq >> 3));
    out[2] = 0;
}

/* "Nc3xe4", "Ke1-d2", "a2-a4", "e7-e8=Q", "O-O" */
static void move_text(const chess_state_t *s, chess_move_t m, char *out, size_t size)
{
    int type = s->board[m.from] & 7;
    if (m.type == 16 || m.type == 17) { snprintf(out, size, "%s", m.type == 16 ? "O-O" : "O-O-O"); return; }
    char from[3], to[3];
    square_name(m.from, from);
    square_name(m.to, to);
    bool capture = s->board[m.to] != EMPTY || m.type == 32;
    static const char *const promotion[5] = { "", "=N", "=B", "=R", "=Q" };
    char letter[2] = { type == PAWN ? 0 : " PNBRQK"[type], 0 };
    snprintf(out, size, "%s%s%c%s%s", letter, from, capture ? 'x' : '-', to, m.type <= 4 ? promotion[m.type] : "");
}

/* The move just played, as a reader of the game writes it: "7...Ne4", "12.Bxf7". */
static void last_move_text(const chess_state_t *before, chess_move_t m, int ply, char *out, size_t size)
{
    int type = before->board[m.from] & 7;
    char to[3];
    square_name(m.to, to);
    bool capture = before->board[m.to] != EMPTY || m.type == 32;
    char piece[3] = { 0 };
    if (type == PAWN) {
        if (capture) { piece[0] = (char)('a' + (m.from & 7)); }
    } else {
        piece[0] = " PNBRQK"[type];
    }
    snprintf(out, size, "%d%s%s%s%s", (ply + 1) / 2, ply % 2 ? "." : "...", piece, capture ? "x" : "", to);
}

/* One line of games.txt: "game <id> <White> <Black> <result> <book plies> <moves...>". */
typedef struct { char id[16], white[64], black[64], result[16]; int book; const char *moves; } GameLine;

static bool parse_game(char *line, GameLine *g)
{
    int used = 0;
    if (sscanf(line, "game %15s %63s %63s %15s %d %n", g->id, g->white, g->black, g->result, &g->book, &used) < 5 || !used) return false;
    g->moves = line + used;
    return true;
}

static void header_value(const char *line, const char *key, char *out, size_t size)
{
    size_t n = strlen(key);
    if (strncmp(line, key, n) || strncmp(line + n, " = ", 3)) return;
    snprintf(out, size, "%s", line + n + 3);
    out[strcspn(out, "\r\n")] = 0;
}

static void upper(char *s)
{
    for (; *s; s++) *s = (char)toupper((unsigned char)*s);
}

bool engine_story_build(EngineStory *out, char *why, size_t size)
{
    return engine_story_build_from(ENGINE_GAMES_FILE, out, why, size);
}

bool engine_story_build_from(const char *games_path, EngineStory *out, char *why, size_t size)
{
    memset(out, 0, sizeof *out);
    FILE *f = fopen(games_path, "r");
    if (!f) return fail(why, size, "%s cannot be read", games_path);
    static char line[16384];
    char games[16] = "", opponent[96] = "", date[32] = "";
    GameLine g = { 0 };
    bool found = false;
    while (fgets(line, sizeof line, f)) {
        header_value(line, "match.games", games, sizeof games);
        header_value(line, "match.opponent", opponent, sizeof opponent);
        header_value(line, "match.date", date, sizeof date);
        if (!strncmp(line, "game " ENGINE_STORY_GAME " ", 10) && parse_game(line, &g)) { found = true; break; }
    }
    fclose(f);
    if (!found) return fail(why, size, "game %s is not in %s", ENGINE_STORY_GAME, games_path);

    /* replay the game with the engine to the story's ply */
    static chess_state_t st, before;
    chess_init(&st);
    const char *at = g.moves;
    chess_move_t m = { 0 };
    for (int ply = 0; ply < ENGINE_STORY_PLIES; ply++) {
        char uci[8] = "";
        int used = 0;
        if (sscanf(at, "%7s%n", uci, &used) != 1) return fail(why, size, "game %s ends before ply %d", g.id, ENGINE_STORY_PLIES);
        at += used;
        if (!fight_parse_move(&st, uci, &m)) return fail(why, size, "game %s: move %s at ply %d is not legal here", g.id, uci, ply + 1);
        before = st;
        make_bot_move(&st, m);
    }
    last_move_text(&before, m, ENGINE_STORY_PLIES, out->last_move, sizeof out->last_move);

    /* the board as the engine holds it */
    out->turn = st.turn;
    out->king = st.king_sq[st.turn];
    memcpy(out->bytes, st.board, 64);
    for (int sq = 0; sq < 64; sq++) {
        int p = st.board[sq] & 7;
        char c = p ? " PNBRQK"[p] : ' ';
        out->cells[sq] = (char)(p && (st.board[sq] & 8) ? tolower((unsigned char)c) : c);
    }
    out->cells[64] = 0;
    for (int i = 0; i < 2; i++) out->colour_mask[i] = st.color_bitmask[i];
    for (int i = 0; i < 6; i++) out->piece_mask[i] = st.piece_bitmask[i];

    /* the candidates, piece by piece in bit-scan order (chess.c:890-899) */
    chess_move_list_t cand = { .count = 0 };
    unsigned long long pieces = st.color_bitmask[st.turn];
    while (pieces && out->pieces < 16) {
        unsigned sq = (unsigned)__builtin_ctzll(pieces);
        pieces &= pieces - 1;
        out->piece_order[out->pieces] = (unsigned char)sq;
        out->first_move[out->pieces++] = (unsigned char)cand.count;
        generate_piece_moves(&st, &cand, (uint8_t)sq);
    }
    out->first_move[out->pieces] = (unsigned char)cand.count;
    if (cand.count > 64) return fail(why, size, "%d candidates: more than the slide holds", cand.count);
    out->moves = cand.count;

    /* the one scan before the loop (chess.c:741) */
    bool in_check = false;
    unsigned char read[ENGINE_TRACE_MAX];
    out->base_n = engine_trace_scan(st.board, !st.turn, out->king, read, &in_check);
    memcpy(out->base_sq, read, (size_t)out->base_n);
    chess_move_t none = { 0 };
    if (in_check != under_attack(&st, (uint8_t)out->king, none, false)) return fail(why, size, "the mirror disagrees with under_attack on the king");
    out->in_check = in_check;
    for (int i = 0; i < out->base_n; i++) out->heat_vector[out->base_sq[i]]++;
    out->vector_total = out->base_n;

    /* both tests on every candidate, each verdict checked against the engine */
    for (int i = 0; i < cand.count; i++) {
        chess_move_t c = cand.moves[i];
        EngineStoryMove *e = &out->move[i];
        bool bad_naive, bad_vector;
        int klass;
        e->from = c.from; e->to = c.to; e->type = c.type;
        e->piece = st.board[c.from];
        e->capture = c.type == 32 ? 1 : st.board[c.to] != EMPTY;
        e->king_after = (unsigned char)((st.board[c.from] & 7) == KING ? c.to : out->king);
        e->naive_n = (unsigned char)engine_trace_naive(st.board, st.turn, out->king, st.en_passant_sq, c.from, c.to, c.type, e->naive_sq, &bad_naive);
        e->vector_n = (unsigned char)engine_trace_vector(st.board, st.turn, out->king, st.en_passant_sq, in_check, c.from, c.to, c.type,
                                                         e->vector_sq, &bad_vector, &klass);
        bool engine = under_attack(&st, e->king_after, c, true);
        if (engine != bad_naive || engine != bad_vector)
            return fail(why, size, "the mirror disagrees with under_attack on move %d", i + 1);
        e->illegal = engine;
        e->klass = (unsigned char)klass;
        if (klass == ENGINE_ONE_RAY || klass == ENGINE_NOT_ALIGNED) {
            e->dr = (signed char)((c.from >> 3) - (out->king >> 3));
            e->dc = (signed char)((c.from & 7) - (out->king & 7));
        }
        move_text(&st, c, e->text, sizeof e->text);
        out->klass_count[klass]++;
        out->rejected += engine;
        out->naive_total += e->naive_n;
        out->vector_total += e->vector_n;
        for (int k = 0; k < e->naive_n; k++) out->heat_naive[e->naive_sq[k]]++;
        for (int k = 0; k < e->vector_n; k++) out->heat_vector[e->vector_sq[k]]++;
    }
    out->legal = out->moves - out->rejected;

    /* the engine's own filter keeps exactly the moves the mirror calls legal */
    chess_move_list_t kept = cand, legal;
    under_check_vectors(&st, &kept);
    generate_legal_moves(&st, &legal);
    if (kept.count != out->legal || legal.count != out->legal)
        return fail(why, size, "under_check_vectors keeps %d moves, the mirror %d", kept.count, out->legal);

    /* the three moves the slide plays (engine.md 2.4) */
    out->show[0] = out->show[1] = out->show[2] = -1;
    int best = -1;
    for (int i = 0; i < out->moves; i++) {
        const EngineStoryMove *e = &out->move[i];
        if (e->klass == ENGINE_NOT_ALIGNED && (e->piece & 7) == KNIGHT &&
            (best < 0 || (e->to & 7) > (out->move[best].to & 7) || ((e->to & 7) == (out->move[best].to & 7) && e->to > out->move[best].to)))
            best = i;
    }
    out->show[0] = best;
    for (int pass = 0; pass < 2 && out->show[1] < 0; pass++)
        for (int i = 0; i < out->moves && out->show[1] < 0; i++)
            if (out->move[i].klass == ENGINE_ONE_RAY && out->move[i].illegal && (pass || out->move[i].capture)) out->show[1] = i;
    for (int pass = 0; pass < 2 && out->show[2] < 0; pass++)
        for (int i = 0; i < out->moves && out->show[2] < 0; i++)
            if ((out->move[i].piece & 7) == KING && (pass || out->move[i].illegal)) out->show[2] = i;
    if (out->show[0] < 0 || out->show[1] < 0 || out->show[2] < 0)
        return fail(why, size, "game %s at ply %d has no pinned piece to show", g.id, ENGINE_STORY_PLIES);

    /* where the position comes from, in the slide's words */
    int number = atoi(g.id + 1);
    bool bot_black = strstr(g.black, "pc_tb") || strstr(g.black, "bot");
    char opp[96];
    snprintf(opp, sizeof opp, "%s", opponent);
    upper(opp);
    char *elo = strstr(opp, "UCI_ELO");                 /* the option's own spelling */
    if (elo) memcpy(elo, "UCI_Elo", 7);
    snprintf(out->note, sizeof out->note, "A REAL POSITION: GAME %d OF THE BOT'S %s GAMES AGAINST %s, %s. THE BOT, %s, HAS JUST PLAYED %s.",
             number, games, opp, date, bot_black ? "BLACK" : "WHITE", out->last_move);
    return true;
}

int engine_excerpt(const char *path, const int *numbers, const char *const *anchors, int count, EngineCodeLine *out)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    int number = 0, found = 0;
    for (int i = 0; i < count; i++) { out[i].number = numbers[i]; out[i].text[0] = 0; }
    while (fgets(line, sizeof line, f) && found < count) {
        number++;
        line[strcspn(line, "\r\n")] = 0;
        for (int i = 0; i < count; i++)
            if (numbers[i] == number) {
                for (char *p = line; *p; p++) if (*p == '\t') *p = ' ';
                snprintf(out[i].text, sizeof out[i].text, "%s", line);
                found++;
            }
    }
    fclose(f);
    if (found < count) return -1;
    /* the common indent of the non-empty lines goes */
    size_t indent = (size_t)-1;
    for (int i = 0; i < count; i++) {
        size_t n = strspn(out[i].text, " ");
        if (out[i].text[n] && n < indent) indent = n;
    }
    for (int i = 0; i < count; i++) {
        if (indent != (size_t)-1 && strlen(out[i].text) >= indent) memmove(out[i].text, out[i].text + indent, strlen(out[i].text + indent) + 1);
        if (anchors && anchors[i] && !strstr(out[i].text, anchors[i])) return -1;
    }
    return count;
}

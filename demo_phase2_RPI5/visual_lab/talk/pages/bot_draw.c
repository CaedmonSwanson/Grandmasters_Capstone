/*
 * bot_draw.c - what the bot pages share (bot_draw.h; bot.md 2.5): the frame, the large digits,
 * scores and their colours, move chips, boards with pieces, the second display's publish.
 *
 * Text and panels go through the drawing kit (talk_kit.h), so they look like every other slide.
 * Boards are drawn here because the bot pages want the evaluation view's neutral squares
 * (eval_view.c:71) and pieces that can fade and slide: the twelve pieces of pieces.c are painted
 * once into an atlas (piece_atlas.c) at four whole scales, and a square then takes one textured
 * quad at the largest scale that fits it. The pages draw inside the loop's kit_begin block, whose
 * matrix moves these raylib calls with the kit's own (the bot pages are drawn on the Pi 5 only,
 * where fast_lines is off). load and unload are counted, as every bot page shares them.
 */
#include "bot_draw.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "../../tree3d/piece_atlas.h"
#include "../../tree3d/search_context.h"
#include "../../../pieces.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ATLAS_ROWS 4
static const int atlas_scale[ATLAS_ROWS] = { 2, 3, 4, 5 };   /* 35 to 82 px squares */

static struct {
    int users;                  /* pages that loaded the shared parts */
    Font digits;                /* the code font at 112 px, digits and signs only */
    bool digits_ready;
    PieceAtlas atlas;
    bool atlas_ready;
} D;

static const Color light_square = { 47, 56, 53, 255 }, dark_square = { 28, 35, 33, 255 };   /* eval_view.c:71 */

/* ---- loading ---- */

static void load_digits(void)
{
    static int glyphs[] = { '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '-', '.', ',', '%', 'x', ' ' };
    const char *paths[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", "/System/Library/Fonts/Monaco.ttf",
                            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", NULL };
    for (int i = 0; paths[i]; i++) {
        if (!FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], 112, glyphs, (int)(sizeof glyphs / sizeof glyphs[0]));
        if (f.glyphCount > 0 && f.texture.id && f.texture.id != GetFontDefault().texture.id) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            D.digits = f;
            D.digits_ready = true;
            return;
        }
    }
}

static int border_of(int scale) { return scale > 3 ? scale / 3 : 1; }   /* pieces.c's outline */

bool bot_draw_load(void)
{
    if (D.users++ > 0) return true;
    load_digits();
    int cells[ATLAS_ROWS];
    for (int i = 0; i < ATLAS_ROWS; i++) cells[i] = 14 * atlas_scale[i] + 2 * border_of(atlas_scale[i]) + 2;
    D.atlas_ready = piece_atlas_build(&D.atlas, cells, atlas_scale, NULL, ATLAS_ROWS);
    return true;    /* without the font or the atlas the pages still draw: the mono face, pieces.c */
}

void bot_draw_unload(void)
{
    if (D.users <= 0 || --D.users > 0) return;
    if (D.digits_ready) UnloadFont(D.digits);
    if (D.atlas_ready) piece_atlas_free(&D.atlas);
    D.digits_ready = D.atlas_ready = false;
}

/* ---- the frame ---- */

void bot_frame(const TalkPageContext *ctx, const char *kicker, const char *tag, const char *line_key,
               const char *line_default, const char *source)
{
    (void)ctx;
    const TalkKit *k = kit();
    if (kicker) kit_label(kicker, 48, 20, k->mint);
    if (tag) kit_text_right(k->mono, tag, 1552, 20, KIT_NOTE, k->muted);
    const char *line = line_key ? talk_text_or(line_key, line_default) : line_default;
    bool has_line = line && *line, has_source = source && *source;
    if (!has_line && !has_source) return;       /* nothing under the picture: no rule either */
    kit_rule(48, 1552, 896, k->rule);
    if (has_line) kit_text_fit(k->body, line, 48, 910, 40, 32, 1504, k->ink);
    if (has_source) kit_paragraph(k->mono, source, (Rectangle){ 50, 968, 1502, 0 }, KIT_NOTE, k->muted);
}

/* ---- numbers ---- */

void bot_digits(const char *s, float x, float y, float px, Color c)
{
    kit_text(D.digits_ready ? D.digits : kit()->mono, s, x, y, px, c);
}

float bot_digits_width(const char *s, float px)
{
    return kit_measure(D.digits_ready ? D.digits : kit()->mono, s, px).x;
}

const char *bot_score(int cp, BotBound b)
{
    static char buffer[8][32];
    static int next;
    char *out = buffer[next++ & 7];
    const char *bound = b == BOT_AT_MOST ? "AT MOST " : b == BOT_AT_LEAST ? "AT LEAST " : "";
    if (cp >= 31000 || cp <= -31000) snprintf(out, sizeof buffer[0], "%sMATE", bound);
    else snprintf(out, sizeof buffer[0], "%s%+.2f", bound, cp / 100.0);
    return out;
}

/* tree_geometry.inc's tree_branch_color: yellow-green at 0, towards green (White) or orange (Black). */
Color bot_score_colour(int cp)
{
    float amount = tanhf(fabsf((float)cp) / 150.0f);
    Color neutral = { 180, 207, 65, 255 }, end = cp < 0 ? BOT_BAD : BOT_GOOD;
    return kit_mix(neutral, end, amount);
}

/* ---- chips ---- */

void bot_chip(Rectangle r, const char *san, Color accent, float k)
{
    if (!(k > 0)) return;
    if (k > 1) k = 1;
    const TalkKit *t = kit();
    float grow = 0.86f + 0.14f * kit_ease_out(k), a = kit_ease(fminf(1, k * 1.6f)) * accent.a / 255.0f;
    Rectangle s = { r.x + r.width * (1 - grow) / 2, r.y + r.height * (1 - grow) / 2, r.width * grow, r.height * grow };
    DrawRectangleRec(s, kit_alpha(t->panel, a));
    DrawRectangleLinesEx(s, 1, kit_alpha(accent, a));
    if (!san || !*san) return;
    float px = (r.height >= 48 ? 24 : KIT_NOTE) * grow, w = kit_measure(t->mono, san, px).x;
    Color ink = kit_alpha(kit_mix(t->ink, accent, 0.35f), a);
    if (w <= s.width - 10) kit_text(t->mono, san, s.x + (s.width - w) / 2, s.y + (s.height - px) / 2, px, ink);
    else kit_text_fit(t->mono, san, s.x + 5, s.y + (s.height - px) / 2, px, 16, s.width - 10, ink);
}

/* A tree's node: raylib's DrawCircleV takes 36 triangles; a disc this small reads the same with 12. */
void bot_dot(Vector2 centre, float radius, Color c)
{
    DrawCircleSector(centre, radius, 0, 360, radius > 8 ? 24 : 12, c);
}

/* ---- boards ---- */

Rectangle bot_square(Rectangle board, int square)
{
    if (square < 0 || square > 63) return (Rectangle){ 0, 0, 0, 0 };
    int file = square & 7, row = 7 - (square >> 3);
    float x0 = floorf(board.x + board.width * file / 8 + 0.5f), x1 = floorf(board.x + board.width * (file + 1) / 8 + 0.5f);
    float y0 = floorf(board.y + board.height * row / 8 + 0.5f), y1 = floorf(board.y + board.height * (row + 1) / 8 + 0.5f);
    return (Rectangle){ x0, y0, x1 - x0, y1 - y0 };
}

static unsigned char piece_byte(char cell)
{
    static const char types[] = "PNBRQK";
    for (int i = 0; i < 6; i++) {
        if (cell == types[i]) return (unsigned char)(i + 1);
        if (cell == types[i] + ('a' - 'A')) return (unsigned char)((i + 1) | 8);
    }
    return 0;
}

/* The piece of cell in a square-sized box at (x, y): from the atlas at the largest scale whose art and
 * outline fit with a pixel to spare on each side, else pieces.c itself. */
static void piece_at(char cell, float x, float y, float size, float alpha)
{
    unsigned char p = piece_byte(cell);
    if (!p || !(alpha > 0)) return;
    int row = -1;
    for (int i = 0; i < ATLAS_ROWS; i++)
        if (14 * atlas_scale[i] + 2 * border_of(atlas_scale[i]) + 2 <= (int)size) row = i;
    if (!D.atlas_ready || row < 0) {                    /* no atlas: pieces.c's own rectangles, opaque */
        int scale = row < 0 ? 1 : atlas_scale[row];
        if (alpha >= 0.5f) draw_piece_scaled(p, (int)x, (int)y, (int)size, scale);
        return;
    }
    int cell_px = D.atlas.row[row].cell;
    Rectangle src = piece_atlas_source(&D.atlas, row, p);
    Rectangle dest = { floorf(x + (size - cell_px) / 2 + 0.5f), floorf(y + (size - cell_px) / 2 + 0.5f), (float)cell_px, (float)cell_px };
    DrawTexturePro(D.atlas.target.texture, src, dest, (Vector2){ 0, 0 }, 0, kit_alpha(WHITE, alpha));
}

void bot_piece(Rectangle square, char cell, float alpha)
{
    piece_at(cell, square.x, square.y, fminf(square.width, square.height), alpha);
}

void bot_board(Rectangle r, const char cells[64], float alpha)
{
    if (!(alpha > 0)) return;
    const TalkKit *k = kit();
    DrawRectangleLinesEx((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 1, kit_alpha(k->rule, alpha));
    for (int sq = 0; sq < 64; sq++)
        DrawRectangleRec(bot_square(r, sq), kit_alpha(((sq >> 3) + (sq & 7)) % 2 ? light_square : dark_square, alpha));
    if (!cells) return;
    for (int sq = 0; sq < 64; sq++) {
        Rectangle s = bot_square(r, sq);
        piece_at(cells[sq], s.x, s.y, fminf(s.width, s.height), alpha);
    }
}

static Vector2 centre(Rectangle s) { return (Vector2){ s.x + s.width / 2, s.y + s.height / 2 }; }

void bot_board_move(Rectangle r, const BotMove *m, Color c, float k)
{
    if (!m || m->from < 0 || m->to < 0 || !(k > 0)) return;
    Rectangle a = bot_square(r, m->from), b = bot_square(r, m->to);
    float tint = 0.30f * fminf(1, k * 2);
    DrawRectangleRec(a, kit_alpha(c, tint * 0.7f));
    DrawRectangleRec(b, kit_alpha(c, tint));
    float thick = fmaxf(4, a.width * 0.09f);
    kit_arrow(centre(a), centre(b), thick, kit_alpha(c, 0.92f * c.a / 255.0f), kit_ease_out(k));
}

void bot_piece_slide(Rectangle r, const BotMove *m, char cell, float k)
{
    if (!m || m->from < 0 || m->to < 0) return;
    Rectangle a = bot_square(r, m->from), b = bot_square(r, m->to);
    float e = kit_ease(k < 0 ? 0 : k > 1 ? 1 : k);
    piece_at(cell, a.x + (b.x - a.x) * e, a.y + (b.y - a.y) * e, fminf(a.width, a.height), 1);
}

/* ---- words ---- */

const char *bot_takes(const BotMove *m)
{
    static const char *const name[7] = { "", "PAWN", "KNIGHT", "BISHOP", "ROOK", "QUEEN", "KING" };
    static char buffer[4][48];
    static int next;
    if (!m || m->victim < 1 || m->victim > 6 || m->piece < 1 || m->piece > 6) return "";
    char *out = buffer[next++ & 3];
    snprintf(out, sizeof buffer[0], "%s TAKES %s", name[m->piece], name[m->victim]);
    return out;
}

const char *bot_source_line(const BotCuts *c, int depth)
{
    static char out[2][256];
    static int next;
    char *s = out[next++ & 1];
    if (!c) { snprintf(s, sizeof out[0], "NO STORED SEARCH (make talk_session) AND NO RECORDED FIXTURE"); return s; }
    char pass[32] = "";
    if (depth > 0) snprintf(pass, sizeof pass, ", DEPTH %d PASS", depth);
    if (!c->source.session) snprintf(s, sizeof out[0], "FROM THE RECORDED FIXTURE, DEPTH %d (visual_lab/assets/search_trace.tsv)%s",
                                     c->counts.depth, depth != c->counts.depth ? pass : "");
    else {      /* the bot by its raw C function name (the user's ruling: no short names) */
        char of[80] = "";
        if (c->source.bot[0]) snprintf(of, sizeof of, " OF %s", c->source.bot);
        const char *label = c->source.label[0] ? c->source.label : "THE BOT'S OWN SEARCH";
        if (c->source.machine[0]) snprintf(s, sizeof out[0], "FROM THE STORED SEARCH%s: %s%s / RECORDED ON %s", of, label, pass, c->source.machine);
        else snprintf(s, sizeof out[0], "FROM THE STORED SEARCH%s: %s%s", of, label, pass);
    }
    return s;
}

/* ---- the second display and the cuts ---- */

void bot_page_publish(const TalkPageContext *ctx, LabSnapshot *state)
{
    if (!ctx || !ctx->data || !state || !ctx->data->trace) return;
    const LabLiveState *s = ctx->data->session;
    if (s && s->completed_depth > 0) {
        int d = (int)s->completed_depth;
        search_context_fill_live(state, 4.0 * d - 1e-6, 0, d);      /* the last pass, not pass 1 (bot.md 2.15) */
    } else {
        search_context_fill(state, 15, 0);
    }
}

const BotCuts *bot_cuts_for(const TalkPageContext *ctx)
{
    static bool asked;
    const BotCuts *c = bot_cuts();
    if (c || asked || !ctx || !ctx->data || !ctx->data->trace) return c;
    asked = true;       /* once: the start-up builds it; this is only for a loop that has not */
    const LabLiveState *s = ctx->data->session;
    bot_cuts_build(ctx->data->trace, s, s ? talk_setting_text("session", "talk_session") : NULL,
                   s ? NULL : "visual_lab/assets/search_trace.tsv");
    return bot_cuts();
}

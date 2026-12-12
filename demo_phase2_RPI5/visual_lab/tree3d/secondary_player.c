/* secondary_player.c - the visitor's game on the second CRT (see secondary_player.h).
 *
 * One 1024 x 768 picture in the show's colours and its two fonts (both loaded at 48 px, ASCII), drawn
 * in five passes so that the Pi 3B+'s GPU gets five large draws instead of hundreds of small ones
 * (fast_lines.h): shapes under the pieces, the pieces (one atlas texture, piece_atlas.c), shapes over
 * them, the body font's text, the mono font's text. Every colour is opaque: the canvas reaches the
 * CRT multiplied by its own alpha (display.c), so a tint is a mix worked out here, and the blend
 * keeps the canvas alpha at 255 under the text's soft edges too (as the talk's kit does).
 *
 * Rectangles, sizes and words are second.md 2.4's, with the review's changes (LANES.md, lane player):
 * the eval source and the link text at 18 px, nothing under 18 px, the offline notice that does not
 * claim the game is paused, and the bottom row's hint; and the segment A review's: everything 8 px
 * higher (the band 100 px), so the bottom row keeps 12 px from the CRT's edge, the clock the next
 * game starts with before a game, no step or GO hint while GO cannot work, no alarm frame on a move
 * that waits for GO, a gold mark for a tag the board cannot name, 2 px piece outlines. The motion (a
 * new title, a piece sliding to its square, the bar gliding, the breathing step, GAME RESUMED) is a
 * pure function of `now` and of what the last frame showed, so a test can draw any moment and get
 * the same picture twice.
 */
#include "secondary_player.h"
#include "piece_atlas.h"
#include "fast_lines.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The show's palette (main.c:61-62, play_screen.c:20-24, tree_ui.c:93-95). */
static const Color bg = { 4, 13, 11, 255 }, band = { 5, 18, 13, 255 }, line_colour = { 36, 73, 53, 255 };
static const Color outline = { 33, 66, 49, 255 }, ink = { 203, 235, 219, 255 }, muted = { 104, 148, 127, 255 };
static const Color mint = { 108, 247, 172, 255 }, gold = { 255, 209, 115, 255 }, alarm = { 255, 92, 76, 255 };
static const Color light_square = { 52, 78, 64, 255 }, dark_square = { 25, 42, 34, 255 };
static const Color led_red = { 235, 60, 45, 255 }, led_green = { 60, 225, 110, 255 }, led_both = { 245, 180, 40, 255 };
static const Color chip_off = { 9, 25, 19, 255 }, offline_band = { 37, 23, 9, 255 };   /* the stale banner's colour */
static const Color card_fill = { 3, 14, 9, 255 }, unread_piece = { 166, 166, 166, 255 };

/* The layout, in canvas pixels (second.md 2.4 has it with a picture; everything below the band sits
 * 8 px higher than there, so the bottom row ends at y 755: a CRT's overscan cuts the bottom and left
 * edges first, and the other second-display pictures keep 11 px or more there). Below the band each
 * part follows the one above it, 8 px apart. */
enum {
    W = 1024, H = 768,
    BAND_H = 100,                                   /* the status band: 0 .. 100, its rule on the last row */
    TEXT_X = 20, TITLE_Y = 4, SENTENCE_Y = 52,      /* the house margin; the title (capitals from y 12), the sentence */
    STEPS_RULE_X = 704, STEPS_X = 716,              /* how to play: a rule, then three numbered steps */
    STEPS_Y = 12, STEP_PITCH = 28, BADGE = 24,      /* the steps' badges: y 12 .. 92 */
    SQ = 76, BOARD_X = 72, BOARD_Y = BAND_H + 8, BOARD = 8 * SQ,   /* the board: 608 x 608, y 108 .. 716 */
    BAR_X = 24, BAR_W = 24,                         /* the eval bar, as tall as the board */
    LABEL_Y = BOARD_Y + BOARD + 3,                  /* the file letters and the bar's number */
    FOOT_Y = LABEL_Y + 20, HINT_X = 140,            /* the bottom row: eval source, the hint, the lamps */
    PANEL_X = 696, PANEL_W = 312, PAD = 12,         /* the right column: x 696 .. 1008 */
    PLATE_H = 112, BOT_Y = BOARD_Y,                 /* the bot's name plate, level with the board */
    MOVES_Y = BOT_Y + PLATE_H + 8, MOVES_H = 152, MOVE_ROWS = 5,   /* the moves (before a game: the settings) */
    SEARCH_Y = MOVES_Y + MOVES_H + 8, SEARCH_H = 230,               /* the bot's search in numbers */
    YOU_Y = SEARCH_Y + SEARCH_H + 8,                /* the player's name plate, y 626 .. 738 */
    ROW_BIG = 0, ROW_SMALL = 1, SMALL = 32,         /* atlas rows: 76 px cells (art scale 5), 32 px (scale 2) */
    CARD_W = 440,                                   /* GAME RESUMED, over the middle of the board */
};
/* Both atlas rows outline the pieces 2 px wide; pieces.c's own outline is 1 px at scales 5 and 2. A
 * black piece's fill (pieces.c 23,47,32) is nearly the dark square's colour (25,42,34), so its outline
 * is what shows of it, and a CRT's beam softens a 1 px line (the 1600 x 1200 play screen draws 2 px).
 * 1 here gives pieces.c's own outline back. */
static const int piece_outline = 2;
#define UNKNOWN_TAG 7           /* a square whose tag the chessboard cannot name (chessboard.h CHESSBOARD_UNKNOWN) */
#define SP 0.5f                 /* letter spacing, as play_screen.c */
#define MIN_TEXT 18.0f          /* nothing on the second CRT is smaller (DECISIONS 5.8) */
#define SLIDE_SECONDS 0.30      /* a moved piece slides to its square */
#define TITLE_SECONDS 0.25      /* a new status title rises into place */
#define EVAL_SECONDS 0.25       /* the eval bar's time constant */
#define RESUMED_SECONDS 3.0     /* GAME RESUMED stays this long */
#define FLASH_HZ 2.5            /* an alert title flashes, as play_screen.c */
#define FRESH_GAP 0.5           /* a frame after a longer gap starts no motion (the view was away) */
#define PULSE_STEP 0.1          /* with secondary.player_skip_idle the pulses step at 10 Hz */

static const char *const offline_title = "MAIN COMPUTER NOT ANSWERING";   /* ruling 56 */
static const char *const offline_line = "This screen comes back by itself.";

typedef enum { PASS_UNDER, PASS_PIECES, PASS_OVER, PASS_BODY, PASS_MONO, PASS_COUNT } Pass;

static struct {
    Font body, mono;
    PieceAtlas atlas;
    bool ready;
    /* what the last frame showed: motion starts when it changes */
    bool seen;
    double last_draw;
    int game_id, move_count, slide_from, slide_to;
    double slide_at;
    char title[sizeof(((PlayView *)0)->title)];
    double title_at;
    float eval_shown;
    double resumed_at;
    bool resumed_held;
    /* the search tree's motion: when it came on screen, and each row's fan and bar as drawn */
    double tree_at;
    bool tree_was;
    struct { char san[8]; float searched, cut, bar; } row[PLAY_TREE_MOVES];
    /* for secondary_player_dirty: the picture's inputs at the last draw */
    PlayView key;
    bool key_talk, key_offline;
    int key_offline_seconds, key_flash;
    char key_link[200];
    SecondaryPlayerCost cost;
    unsigned last_texture;
    float plate_taken_end[2];   /* where each plate's captured pieces end (x): its material follows */
} P;

/* ---- drawing helpers (through fast_lines.h: the same pixels as raylib's own calls) ---------------- */

static void count_quad(unsigned texture)
{
    P.cost.quads++;
    if (texture != P.last_texture) { P.cost.runs++; P.last_texture = texture; }
}

static void rect(float x, float y, float w, float h, Color c)
{
    if (w <= 0 || h <= 0) return;
    fast_rect((Rectangle){ x, y, w, h }, c);
    count_quad(rlGetTextureIdDefault());
}

static void frame(float x, float y, float w, float h, float thick, Color c)
{
    rect(x, y, w, thick, c);
    rect(x, y + h - thick, w, thick, c);
    rect(x, y + thick, thick, h - 2 * thick, c);
    rect(x + w - thick, y + thick, thick, h - 2 * thick, c);
}

static void sprite(Rectangle source, float x, float y, Color tint)
{
    if (source.width == 0) return;
    fast_texture(P.atlas.target.texture, source, (Rectangle){ x, y, fabsf(source.width), fabsf(source.height) }, tint);
    count_quad(P.atlas.target.texture.id);
}

/* MeasureTextEx's arithmetic for one line of ASCII, with fast_lines.h's cached glyph lookup. */
static float text_w(Font f, const char *s, float size)
{
    float width = 0;
    int n = 0;
    for (const unsigned char *c = (const unsigned char *)s; *c; c++, n++) {
        int i = fast_lines_glyph(f, *c);
        width += f.glyphs[i].advanceX > 0 ? (float)f.glyphs[i].advanceX : f.recs[i].width + (float)f.glyphs[i].offsetX;
    }
    return n ? width * (size / (float)f.baseSize) + (float)(n - 1) * SP : 0;
}

/* From the top of a line of text to its baseline (a flat-bottomed capital sits on it), so that
 * texts of different sizes on one row share a baseline. */
static float baseline(Font f, float size)
{
    int i = fast_lines_glyph(f, 'H');
    return ((float)f.glyphs[i].offsetY + f.recs[i].height) * size / (float)f.baseSize;
}

static void text(Font f, const char *s, float x, float y, float size, Color c)
{
    if (!s[0]) return;
    fast_text(f, s, (Vector2){ x, y }, size, SP, c);
    P.cost.text_calls++;
    if (P.cost.smallest_text == 0 || size < P.cost.smallest_text) P.cost.smallest_text = size;
    for (const char *p = s; *p; p++) if (*p != ' ') { P.cost.glyphs++; count_quad(f.texture.id); }
}

static void text_right(Font f, const char *s, float right, float y, float size, Color c) { text(f, s, right - text_w(f, s, size), y, size, c); }
static void text_center(Font f, const char *s, float cx, float y, float size, Color c) { text(f, s, cx - text_w(f, s, size) / 2, y, size, c); }

/* The size at which s is no wider than width: size itself when it fits, never under MIN_TEXT.
 * (Width is linear in size plus the fixed letter spacing, so the scale is exact.) */
static float fit(Font f, const char *s, float size, float width)
{
    float w = text_w(f, s, size), gaps = (float)((int)strlen(s) - 1) * SP;
    float fitted = w > width && w > gaps ? size * (width - gaps) / (w - gaps) : size;
    return fitted < MIN_TEXT ? MIN_TEXT : fitted;
}

/* s, or as much of it as fits in width followed by "..." (four rotating buffers). */
static const char *clip(Font f, const char *s, float size, float width)
{
    if (text_w(f, s, size) <= width) return s;
    static char ring[4][160];
    static int next;
    char *out = ring[next++ & 3];
    int n = (int)strlen(s);
    if (n > (int)sizeof ring[0] - 4) n = (int)sizeof ring[0] - 4;
    for (; n > 0; n--) {
        while (n > 0 && s[n - 1] == ' ') n--;
        snprintf(out, sizeof ring[0], "%.*s...", n, s);
        if (text_w(f, out, size) <= width) return out;
    }
    return "";
}

/* Words wrapped to a width, at most max lines of up to 159 characters; returns the line count.
 * *whole is false when the text needed more lines than max (the last line then ends in "..."). */
static int wrap(Font f, const char *s, float size, float width, char lines[][160], int max, bool *whole)
{
    int count = 0;
    char current[160] = "", word[64];
    const char *p = s;
    *whole = true;
    while (*p) {
        int n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && n < 63) word[n++] = *p++;
        while (*p && *p != ' ') p++;                    /* a word over 63 characters: its tail is dropped */
        word[n] = 0;
        if (!n) break;
        char trial[160];
        snprintf(trial, sizeof trial, "%s%s%s", current, current[0] ? " " : "", word);
        if (current[0] && text_w(f, trial, size) > width) {
            if (count == max - 1) {                     /* no line left: the last one says there is more */
                *whole = false;
                snprintf(trial, sizeof trial, "%s ...", current);
                snprintf(lines[count++], 160, "%s", clip(f, trial, size, width));
                return count;
            }
            snprintf(lines[count++], 160, "%s", clip(f, current, size, width));
            snprintf(current, sizeof current, "%s", word);
        } else snprintf(current, sizeof current, "%s", trial);
    }
    if (current[0] && count < max) snprintf(lines[count++], 160, "%s", clip(f, current, size, width));
    return count;
}

/* The sentence under the title: one line, or two. Of the breaks that fit, the one taken has the
 * shortest longer line, counting a break after a sentence (or a colon) as a quarter of the width
 * shorter, after a comma an eighth, and inside brackets a quarter longer: so the lines are even,
 * no word stands alone, and a sentence starts the second line where one can. At 18 px when two
 * lines at 22 do not hold it, cut with "..." when even that is too long. Returns the line count
 * and the size used. */
static int sentence_lines(const char *s, float room, char lines[2][160], float *size)
{
    static const float sizes[2] = { 22, MIN_TEXT };
    for (int k = 0; k < 2; k++) {
        *size = sizes[k];
        if (text_w(P.body, s, *size) <= room) { snprintf(lines[0], 160, "%s", s); return s[0] ? 1 : 0; }
        int best = -1, open = 0;
        float best_score = 1e9f;
        for (int i = 1; s[i] && i < 159; i++) {
            open += (s[i - 1] == '(') - (s[i - 1] == ')');
            if (s[i] != ' ') continue;
            char first[160];
            snprintf(first, sizeof first, "%.*s", i, s);
            float a = text_w(P.body, first, *size), b = text_w(P.body, s + i + 1, *size);
            if (a > room || b > room) continue;
            char end = s[i - 1];
            float score = (a > b ? a : b) - (end == '.' || end == '!' || end == '?' || end == ':' ? room / 4 : end == ',' ? room / 8 : 0)
                          + (open > 0 ? room / 4 : 0);
            if (score < best_score) { best_score = score; best = i; }
        }
        if (best > 0) {
            snprintf(lines[0], 160, "%.*s", best, s);
            snprintf(lines[1], 160, "%s", s + best + 1);
            return 2;
        }
    }
    bool whole;
    return wrap(P.body, s, MIN_TEXT, room, lines, 2, &whole);
}

/* LinkInfo.text is made of parts joined by " / " ("WAITING FOR MASTER 10.45.3.5:45353 / master
 * stopped"): each part starts a line, a long part wraps, and at most `max` lines are drawn. */
static int link_lines(const char *s, float width, char lines[][160], int max)
{
    int count = 0;
    while (*s && count < max) {
        const char *end = strstr(s, " / ");
        int n = end ? (int)(end - s) : (int)strlen(s);
        char part[200];
        snprintf(part, sizeof part, "%.*s", n, s);
        bool whole;
        count += wrap(P.mono, part, MIN_TEXT, width, lines + count, max - count, &whole);
        s = end ? end + 3 : s + n;
    }
    if (*s && count) {                                  /* parts left over: the last line says so */
        char last[200];
        snprintf(last, sizeof last, "%s ...", lines[count - 1]);
        snprintf(lines[count - 1], 160, "%s", clip(P.mono, last, MIN_TEXT, width));
    }
    return count;
}

static void count_text(uint64_t value, char out[32])
{
    char plain[24];
    snprintf(plain, sizeof plain, "%" PRIu64, value);
    int length = (int)strlen(plain), n = 0;
    for (int i = 0; i < length; i++) {
        if (i > 0 && (length - i) % 3 == 0) out[n++] = ',';
        out[n++] = plain[i];
    }
    out[n] = 0;
}

static void clock_text(double seconds, char *out, size_t size)
{
    int s = (int)ceil(seconds - 1e-6);
    if (s < 0) s = 0;
    snprintf(out, size, "%d:%02d", s / 60, s % 60);
}

static float smooth(float t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return t * t * (3 - 2 * t); }
static float clamp01(float t) { return t < 0 ? 0 : t > 1 ? 1 : t; }

/* A tint worked out before drawing: the colour `amount` of the way from under to over, opaque. */
static Color mix(Color under, Color over, float amount)
{
    amount = clamp01(amount);
    return (Color){ (unsigned char)(under.r + (over.r - under.r) * amount + 0.5f), (unsigned char)(under.g + (over.g - under.g) * amount + 0.5f),
                    (unsigned char)(under.b + (over.b - under.b) * amount + 0.5f), 255 };
}

/* ---- what the phase means for the picture ----------------------------------------------------- */

static bool in_game(const PlayView *v) { return v->phase >= PLAY_YOUR_TURN && v->phase <= PLAY_PUT_BACK; }
static bool bot_thinks(const PlayView *v) { return v->phase == PLAY_BOT_THINKING && !v->alert; }
/* A fixed-depth bot has no time limit (link minor 8): its thinking time is greyed out and unused. */
static bool untimed(const PlayView *v) { return v->bot_flags & PLAY_BOT_UNTIMED; }
/* While the bot thinks: its seconds left, or for a bot with no time limit the seconds it has thought
 * (whole seconds from 100 s on, so the text keeps its width). */
static void bot_time_text(const PlayView *v, char out[16])
{
    if (!untimed(v)) snprintf(out, 16, "%.1f s", v->bot_left > 0 ? v->bot_left : 0.0);
    else snprintf(out, 16, v->bot_elapsed < 99.95 ? "%.1f s" : "%.0f s", v->bot_elapsed > 0 ? v->bot_elapsed : 0.0);
}
static int bot_colour(const PlayView *v) { return v->options.color == PLAY_BLACK ? PLAY_WHITE : PLAY_BLACK; }
static bool result_shown(const PlayView *v) { return v->phase == PLAY_OVER && v->result > PLAY_RESULT_NONE && v->result <= PLAY_RESULT_DRAW; }
static bool white_won(const PlayView *v) { return (v->result == PLAY_RESULT_PLAYER) == (v->options.color != PLAY_BLACK); }
/* The steps' pulse (the lit badge breathes once a second) and the ladder's (the depth being searched). */
static bool pulsing(const PlayView *v, const SecondaryPlayerLink *link)
{
    const char *label[3];
    if (link->offline) return false;
    return (link->talk && secondary_player_steps(v, label) >= 0) || (bot_thinks(v) && v->bot_working > 0);
}

/* GO cannot work now: the presenter has the input board for a slide (game.md 2.8; a take-over's hold
 * stops only the clock, GO and the board go on, 2.7), or a board does not answer. Every step needs
 * both boards: the chessboard reads the pieces, GO is on the input board, and the chessboard talks
 * through the input board. */
static bool go_blocked(const PlayView *v)
{
    return v->held == PLAY_HELD_INPUT_SLIDE || !v->input_board || !v->chessboard_online;
}

int secondary_player_steps(const PlayView *v, const char *label[3])
{
    static const char *const before[3] = { "SET UP THE PIECES", "PRESS GO TO START", "PLAY THE BOT" };
    static const char *const during[3] = { "MOVE A PIECE", "PRESS GO", "MAKE THE BOT'S MOVE" };
    static const char *const after[3] = { "PRESS GO", "SET UP THE PIECES", "PRESS GO TO START" };
    const char *const *set = v->phase == PLAY_OVER ? after : in_game(v) ? during : before;
    for (int i = 0; i < 3; i++) label[i] = set[i];
    if (go_blocked(v)) return -1;                        /* no step is the visitor's to take */
    switch (v->phase) {
    case PLAY_IDLE:      return 0;
    case PLAY_SETUP:     return v->can_start ? 1 : 0;
    case PLAY_YOUR_TURN: return v->lamps & 2u ? 1 : 0;   /* the lamp beside GO is lit: a legal move waits */
    case PLAY_BOT_MOVE:  return 2;
    case PLAY_OVER:      return 0;
    default:             return -1;                      /* the bot thinks, or the board is put back */
    }
}

const char *secondary_player_hint(const PlayView *v, const SecondaryPlayerLink *link)
{
    if (link && link->offline) return "";               /* the main computer may not hear GO: no advice */
    if (v->held == PLAY_HELD_INPUT_SLIDE) return "GO comes back after this slide.";
    if (!v->input_board || !v->chessboard_online) return "";   /* the lamps at the right say which board is off */
    /* In talk mode GO ends a game when the pieces stand on their start squares, and GO again starts
     * the next (game.md 2.5); without the visitor's flow (--play) GO only plays moves. */
    if (link && link->talk && in_game(v)) return "New game: set up the start position, press GO twice.";
    if (v->phase == PLAY_SETUP && v->setup_row) return "Turn the dial to change; push it for the next setting. LEFT: back.";
    return "GO is the right-hand button on the input board.";
}

/* The seconds the player's plate shows. Before a game the game sends 0 (no game has started) or the
 * last game's leftover, so the plate shows the clock the next game starts with. */
static double shown_clock(const PlayView *v)
{
    return v->phase == PLAY_IDLE || v->phase == PLAY_SETUP ? v->options.clock_minutes * 60.0 : v->clock;
}

void secondary_player_clock_text(const PlayView *v, char out[16])
{
    if (v->timed) clock_text(shown_clock(v), out, 16);
    else out[0] = 0;
}

const char *secondary_player_search_title(const PlayView *v)
{
    if (bot_thinks(v)) return "BOT / SEARCHING NOW";
    if (v->bot_depth > 0) return "BOT / LAST SEARCH";
    if (v->phase == PLAY_IDLE || v->phase == PLAY_SETUP || !v->moves[0]) return "BOT / NO SEARCH YET";
    return "BOT / SEARCH";                              /* moves were played, its numbers did not come */
}

int secondary_player_board_reads(const PlayView *v, char out[32])
{
    if (!v->chessboard_online || v->phase != PLAY_SETUP) { snprintf(out, 32, "--"); return 0; }
    int pieces = 0, unknown = 0;
    for (int sq = 0; sq < 64; sq++) {
        int type = v->board[sq] & 7;
        if (type == UNKNOWN_TAG) unknown++;
        else if (type) pieces++;
    }
    const char *s = pieces == 1 ? "" : "S";
    if (!unknown) snprintf(out, 32, "%d PIECE%s", pieces, s);
    else if (!pieces) snprintf(out, 32, "%d UNKNOWN", unknown);
    else snprintf(out, 32, "%d PIECE%s, %d UNKNOWN", pieces, s, unknown);
    return unknown;
}

/* Squares to put right get the alarm frame: set-up's marks, a wrong move or pieces out of place (the
 * game's alert), the board being put back. While the visitor makes a move, or a legal move waits for
 * GO, the game still sends the squares that differ from the diagram; they are no mistake, and the
 * move's own LEDs, mirrored on the squares, show it already. */
static bool marks_shown(const PlayView *v)
{
    return v->alert || (v->phase != PLAY_YOUR_TURN && v->phase != PLAY_BOT_MOVE);
}

void secondary_player_eval_text(const PlayView *v, char number[16], char source[16])
{
    if (result_shown(v)) {
        snprintf(number, 16, "%s", v->result == PLAY_RESULT_DRAW ? "1/2" : white_won(v) ? "1-0" : "0-1");
        snprintf(source, 16, "RESULT");
    } else if (v->eval_source == PLAY_EVAL_SEARCH || v->eval_source == PLAY_EVAL_STATIC) {
        int cp = v->eval_cp < -32000 ? -32000 : v->eval_cp > 32000 ? 32000 : v->eval_cp, a = cp < 0 ? -cp : cp;
        if (a >= 30000) snprintf(number, 16, "%cM%d", cp < 0 ? '-' : '+', (32000 - a + 1) / 2);   /* mate in n, as ui.c */
        else snprintf(number, 16, "%+.2f", cp / 100.0);
        if (v->eval_source == PLAY_EVAL_STATIC) snprintf(source, 16, "STATIC");
        else if (v->eval_depth > 0) snprintf(source, 16, "SEARCH d%d", v->eval_depth);
        else snprintf(source, 16, "SEARCH");
    } else {
        snprintf(number, 16, "--");
        snprintf(source, 16, "NO EVAL");
    }
}

/* The bar's scale: White's share is 0.5 + 0.5 tanh(centipawns / EVAL_SCALE_CP), so an ordinary game's
 * scores move it (a pawn: a quarter of the half, 74 px), a decisive one nearly fills it and a mate fills
 * it. The bar marks 1, 2 and 5 pawns on both halves, so the scale reads honestly. (The Chess Lab's was
 * linear, +-10 pawns full: second.md 2.4, OPEN.md 56; a game's +-0.5 hardly moved it.) */
#define EVAL_SCALE_CP 400.0f
static const int eval_marks[3] = { 1, 2, 5 };           /* pawns */

float secondary_player_eval_share_of(int cp)
{
    if (cp > 32000) cp = 32000;
    if (cp < -32000) cp = -32000;
    return 0.5f + 0.5f * tanhf((float)cp / EVAL_SCALE_CP);
}

float secondary_player_eval_share(const PlayView *v)
{
    if (result_shown(v)) return v->result == PLAY_RESULT_DRAW ? 0.5f : white_won(v) ? 1.0f : 0.0f;
    if (v->eval_source != PLAY_EVAL_SEARCH && v->eval_source != PLAY_EVAL_STATIC) return -1;
    int cp = v->eval_cp, a = cp < 0 ? -cp : cp;
    if (a >= 30000) return cp > 0 ? 1.0f : 0.0f;        /* a mate fills it */
    return secondary_player_eval_share_of(cp);
}

int secondary_player_move_rows(const char *moves, SecondaryPlayerMoveRow *rows, int max, int *total, int *number)
{
    enum { KEEP = 16 };
    SecondaryPlayerMoveRow ring[KEEP];
    if (max > KEEP) max = KEEP;
    int seen = 0, column = 2;                           /* column: where the newest row's next move goes; 2: none */
    for (const char *p = moves ? moves : ""; *p;) {
        char token[16];
        int n = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && n < 15) token[n++] = *p++;
        while (*p && *p != ' ') p++;                    /* a longer token: its tail is dropped */
        token[n] = 0;
        if (!n) break;
        if (token[n - 1] == '.') {                      /* "12." starts a row; "1..." is Black's move first */
            SecondaryPlayerMoveRow *row = &ring[seen++ % KEEP];
            row->number = atoi(token);
            row->white[0] = row->black[0] = 0;
            bool dots = n >= 3 && token[n - 2] == '.';
            if (dots) snprintf(row->white, sizeof row->white, "...");
            column = dots ? 1 : 0;
        } else if (seen && column < 2) {
            SecondaryPlayerMoveRow *row = &ring[(seen - 1) % KEEP];
            snprintf(column ? row->black : row->white, sizeof row->white, "%s", token);
            column++;
        }
    }
    int keep = seen < max ? seen : max;
    for (int i = 0; i < keep; i++) rows[i] = ring[(seen - keep + i) % KEEP];
    if (total) *total = seen;
    if (number) *number = seen ? ring[(seen - 1) % KEEP].number : 0;
    return keep;
}

/* ---- the parts -------------------------------------------------------------------------------- */

static void status_band(const PlayView *v, Pass pass, double now, const SecondaryPlayerLink *link)
{
    bool offline = link->offline, right_part = link->talk || offline;
    float room = (right_part ? STEPS_RULE_X - 16 : W - 20) - TEXT_X;
    if (pass == PASS_UNDER) {
        rect(0, 0, W, BAND_H, offline ? offline_band : band);
        rect(0, BAND_H - 1, W, 1, offline ? gold : line_colour);
        if (right_part) rect(STEPS_RULE_X, STEPS_Y, 1, 2 * STEP_PITCH + BADGE, offline ? mix(offline_band, gold, 0.5f) : line_colour);
    }
    if (offline) {                                      /* the last game stays below; nothing moves */
        if (pass == PASS_BODY) {
            float size = fit(P.body, offline_title, 48, room);
            text(P.body, offline_title, TEXT_X, TITLE_Y + (48 - size) / 2, size, gold);
            text(P.body, offline_line, TEXT_X, SENTENCE_Y, 22, ink);
        } else if (pass == PASS_MONO) {                 /* capitals level with the title's, at y 12 */
            char age[48];
            snprintf(age, sizeof age, "NO DATA FOR %.0f s", link->offline_seconds > 0 ? link->offline_seconds : 0.0);
            text(P.mono, age, STEPS_X, STEPS_Y - 4, 18, gold);
            if (link->link_text && link->link_text[0]) {
                char lines[3][160];
                int count = link_lines(link->link_text, W - 16 - STEPS_X, lines, 3);
                for (int i = 0; i < count; i++) text(P.mono, lines[i], STEPS_X, STEPS_Y + 20 + i * 21, 18, muted);
            }
        }
        return;
    }
    /* how to play: three steps, the visitor's one lit and breathing */
    if (link->talk) {
        const char *label[3];
        int lit = secondary_player_steps(v, label);
        for (int i = 0; i < 3; i++) {
            float y = STEPS_Y + i * STEP_PITCH;
            bool on = i == lit;
            if (pass == PASS_UNDER) {
                if (on) rect(STEPS_X, y, BADGE, BADGE, mix(band, mint, 0.78f + 0.22f * (float)sin(now * 6.283185307)));
                else frame(STEPS_X, y, BADGE, BADGE, 1, outline);
            } else if (pass == PASS_MONO) {
                char digit[2] = { (char)('1' + i), 0 };
                text_center(P.mono, digit, STEPS_X + BADGE / 2, y + 3, 18, on ? bg : muted);
                text(P.mono, label[i], STEPS_X + BADGE + 10, y + 3, 18, on ? mint : muted);
            }
        }
    }
    /* the status: the title in large letters (the bot's countdown beside it), the sentence below */
    float appear = smooth((float)((now - P.title_at) / TITLE_SECONDS));
    bool flash_on = fmod(now * FLASH_HZ, 1.0) < 0.5;
    Color title_colour = v->alert ? (flash_on ? alarm : gold) : v->phase == PLAY_OVER ? gold : mint;
    char countdown[16] = "";
    if (bot_thinks(v)) bot_time_text(v, countdown);
    float count_w = countdown[0] ? text_w(P.mono, "00.0 s", 40) + 20 : 0;
    float size = fit(P.body, v->title, 48, room - count_w);
    const char *title = clip(P.body, v->title, size, room - count_w);
    float y = TITLE_Y + (48 - size) / 2;
    if (pass == PASS_BODY) {
        text(P.body, title, TEXT_X, y + (1 - appear) * 8, size, mix(band, title_colour, appear));
        char lines[2][160];
        float detail;
        int count = sentence_lines(v->detail, room, lines, &detail);
        for (int i = 0; i < count; i++) text(P.body, lines[i], TEXT_X, SENTENCE_Y + i * (detail > MIN_TEXT ? 23 : 20), detail, ink);
    } else if (pass == PASS_MONO && countdown[0]) {
        float x = TEXT_X + text_w(P.body, title, size) + 20;
        text(P.mono, countdown, x, y + baseline(P.body, size) - baseline(P.mono, 40), 40, mint);
    }
}

static void square_xy(const PlayView *v, int sq, float *x, float *y)
{
    bool black = v->options.color == PLAY_BLACK;
    int file = sq & 7, rank = sq >> 3;
    *x = (float)(BOARD_X + (black ? 7 - file : file) * SQ);
    *y = (float)(BOARD_Y + (black ? rank : 7 - rank) * SQ);
}

static void board(const PlayView *v, Pass pass, double now, bool offline)
{
    bool black = v->options.color == PLAY_BLACK, marks = marks_shown(v);
    float slide = smooth((float)((now - P.slide_at) / SLIDE_SECONDS));
    bool sliding = slide < 1 && P.slide_to >= 0 && P.slide_from >= 0 && v->board[P.slide_to];
    int checked = -1;                                   /* the king in check, found on the diagram */
    if (v->in_check && (in_game(v) || v->phase == PLAY_OVER))
        for (int sq = 0; sq < 64; sq++) if (v->board[sq] == (6 | (v->side_to_move == PLAY_BLACK ? 8 : 0))) checked = sq;
    if (pass == PASS_UNDER) frame(BOARD_X - 1, BOARD_Y - 1, BOARD + 2, BOARD + 2, 1, line_colour);
    if (pass == PASS_UNDER || pass == PASS_PIECES || pass == PASS_OVER) {
        for (int sq = 0; sq < 64; sq++) {
            float x, y;
            square_xy(v, sq, &x, &y);
            bool red = !offline && (v->red >> sq & 1), green = !offline && (v->green >> sq & 1);
            bool unread = v->chessboard_online && !(v->sensed >> sq & 1);   /* no working reader under it */
            if (pass == PASS_UNDER) {
                Color tile = ((sq >> 3) + (sq & 7)) % 2 ? light_square : dark_square;
                if (red || green) tile = mix(tile, red && green ? led_both : red ? led_red : led_green, 0.55f);   /* its LED */
                if (sq == checked) tile = mix(tile, alarm, 0.45f);
                if (unread) tile = mix(tile, BLACK, 0.35f);
                rect(x, y, SQ, SQ, tile);
                if (sq == v->last_from || sq == v->last_to) frame(x + 3, y + 3, SQ - 6, SQ - 6, 3, mix(tile, gold, 0.8f));
            } else if (pass == PASS_PIECES) {             /* a tag the board cannot name: the atlas's gold mark */
                if (v->board[sq] && !(sliding && sq == P.slide_to))
                    sprite(piece_atlas_source(&P.atlas, ROW_BIG, v->board[sq]), x, y, unread ? unread_piece : WHITE);
            } else if (!offline && marks && (v->wrong >> sq & 1)) {
                frame(x, y, SQ, SQ, 5, alarm);         /* a square to put right */
            }
        }
    }
    if (pass == PASS_PIECES && sliding) {               /* the moved piece on its way, above the others */
        float x0, y0, x1, y1;                           /* on whole pixels, so its pixel art stays sharp */
        square_xy(v, P.slide_from, &x0, &y0);
        square_xy(v, P.slide_to, &x1, &y1);
        sprite(piece_atlas_source(&P.atlas, ROW_BIG, v->board[P.slide_to]), floorf(x0 + (x1 - x0) * slide + 0.5f),
               floorf(y0 + (y1 - y0) * slide + 0.5f), WHITE);
    }
    if (pass == PASS_MONO) {
        for (int i = 0; i < 8; i++) {
            char label[2] = { (char)('a' + (black ? 7 - i : i)), 0 };
            text_center(P.mono, label, BOARD_X + i * SQ + SQ / 2, LABEL_Y, 18, muted);
            label[0] = (char)('1' + (black ? i : 7 - i));
            text_center(P.mono, label, BOARD_X - 11, BOARD_Y + i * SQ + SQ / 2 - 9, 18, muted);
        }
    }
}

static void eval_bar(const PlayView *v, Pass pass)
{
    bool known = secondary_player_eval_share(v) >= 0, black = v->options.color == PLAY_BLACK;
    if (pass == PASS_UNDER) {
        rect(BAR_X, BOARD_Y, BAR_W, BOARD, chip_off);
        float split = 0;
        if (known) {
            float white = clamp01(P.eval_shown) * BOARD;  /* White's share, at White's side of the board */
            split = black ? BOARD_Y + white : BOARD_Y + BOARD - white;
            rect(BAR_X, black ? BOARD_Y : split, BAR_W, white, ink);
            rect(BAR_X - 4, BOARD_Y + BOARD / 2 - 1, 4, 2, muted);           /* the even mark, both sides */
            rect(BAR_X + BAR_W, BOARD_Y + BOARD / 2 - 1, 4, 2, muted);
        }
        frame(BAR_X - 1, BOARD_Y - 1, BAR_W + 2, BOARD + 2, 1, known ? outline : line_colour);
        if (known && !result_shown(v))                  /* the pawn marks: a notch each side of the bar (none on a result) */
            for (int k = 0; k < 3; k++)
                for (int side = -1; side <= 1; side += 2) {
                    float at = BOARD_Y + BOARD / 2 - side * (secondary_player_eval_share_of(100 * eval_marks[k]) - 0.5f) * BOARD;
                    float y = floorf(at);
                    bool on_white = black ? y < split : y > split;
                    rect(BAR_X, y, 5, 1, on_white ? mix(ink, bg, 0.55f) : outline);
                    rect(BAR_X + BAR_W - 5, y, 5, 1, on_white ? mix(ink, bg, 0.55f) : outline);
                }
        if (known) rect(BAR_X - 5, split - 1, BAR_W + 10, 3, gold);         /* the split, across the frame */
    } else if (pass == PASS_MONO) {
        char number[16], source[16];                    /* the number under the bar, never left of the margin */
        secondary_player_eval_text(v, number, source);
        float x = BAR_X + BAR_W / 2.0f - text_w(P.mono, number, 18) / 2;
        text(P.mono, number, x < TEXT_X ? TEXT_X : x, LABEL_Y, 18, known ? gold : muted);
        text(P.mono, source, TEXT_X, FOOT_Y, 18, muted);
        if (secondary_player_eval_share(v) >= 0 && !result_shown(v)) {
            /* the marks' pawns, in the bar: a digit beside each mark, on the bar's middle side */
            float split = black ? BOARD_Y + clamp01(P.eval_shown) * BOARD : BOARD_Y + BOARD - clamp01(P.eval_shown) * BOARD;
            for (int k = 0; k < 3; k++)
                for (int side = -1; side <= 1; side += 2) {
                    float at = floorf(BOARD_Y + BOARD / 2 - side * (secondary_player_eval_share_of(100 * eval_marks[k]) - 0.5f) * BOARD);
                    float ty = side > 0 ? at + 3 : at - 19;          /* toward the bar's middle */
                    bool on_white = black ? ty + 9 < split : ty + 9 > split;
                    char digit[4];
                    snprintf(digit, sizeof digit, "%d", eval_marks[k]);
                    text_center(P.mono, digit, BAR_X + BAR_W / 2.0f, ty, 18, on_white ? mix(ink, bg, 0.6f) : muted);
                }
        }
    }
}

int secondary_player_material(const PlayView *v)
{
    static const int value[8] = { 0, 1, 3, 3, 5, 9, 0, 0 };   /* pawn, knight, bishop, rook, queen: the usual chess count */
    int sum = 0;
    for (int sq = 0; sq < 64; sq++) sum += (v->board[sq] & 8 ? -1 : 1) * value[v->board[sq] & 7];   /* a promoted piece counts as what it is */
    return sum;
}

/* The bot's thinking time in this game, as a clock ("0:42", "12:05"). */
static void minutes_text(double seconds, char out[16])
{
    int s = (int)floor(seconds + 1e-6);
    if (s < 0) s = 0;
    snprintf(out, 16, "%d:%02d", s / 60, s % 60);
}

/* A name plate: who (the bot above, the player below), their colour, clock and captures. Its rows,
 * from the plate's top: the label beside the colour chip, the bot's name (its C function, the only
 * name the bots have: the whole name, made smaller to fit) or the player's clock, the bot's time (its
 * countdown while it thinks, its thinking in this game after; in the visitor's set-up, how to change
 * the bot), the captured pieces (their art's top; with the 2 px outline they keep 2 px from the row
 * above and from the thinking bar), and along the bottom the bot's thinking time. */
enum { PLATE_LABEL = 8, PLATE_CHIP = 10, PLATE_MAIN = 28, PLATE_FUNCTION = 57, PLATE_TAKEN = 77, PLATE_BAR = 107 };

static void plate(const PlayView *v, Pass pass, bool bot, bool offline)
{
    float x = PANEL_X, y = bot ? BOT_Y : YOU_Y, left = PANEL_X + PAD, right = PANEL_X + PANEL_W - PAD;
    int colour = bot ? bot_colour(v) : (v->options.color == PLAY_BLACK ? PLAY_BLACK : PLAY_WHITE);
    bool to_move = !offline && (bot ? v->phase == PLAY_BOT_THINKING : v->phase == PLAY_YOUR_TURN);
    bool won = v->phase == PLAY_OVER && v->result == (bot ? PLAY_RESULT_BOT : PLAY_RESULT_PLAYER);
    bool checked = v->in_check && in_game(v) && v->side_to_move == colour;   /* after the game the king's square says it */
    bool thinking = bot && !offline && bot_thinks(v);
    bool used = bot && !thinking && (in_game(v) || v->phase == PLAY_OVER) && v->bot_total > 0;   /* its clock: its thinking in this game */
    const char *name = v->bot_function[0] ? v->bot_function : "THE BOT";
    bool marked = bot && v->phase == PLAY_SETUP && v->setup_row == PLAY_ROW_BOT;   /* the dial turns the bot */
    float name_room = right - left, name_size = fit(P.body, name, 26, name_room);
    int material = in_game(v) || v->phase == PLAY_OVER ? secondary_player_material(v) * (colour == PLAY_WHITE ? 1 : -1) : 0;   /* its lead */
    float name_y = y + PLATE_MAIN + (28 - name_size) / 2;
    if (pass == PASS_UNDER) {
        if (marked) rect(x + 1, y + 1, PANEL_W - 2, PLATE_H - 2, mix(bg, mint, 0.10f));
        frame(x, y, PANEL_W, PLATE_H, won || marked ? 2 : 1, won ? gold : to_move || marked ? mint : outline);
        if (to_move || marked) rect(x + 1, y + 1, 4, PLATE_H - 2, mint);
        rect(left, y + PLATE_CHIP, 14, 14, colour == PLAY_WHITE ? ink : chip_off);     /* the side's colour */
        frame(left, y + PLATE_CHIP, 14, 14, 1, ink);
        if (thinking && v->options.bot_seconds > 0 && !untimed(v)) {    /* the bot's thinking time, used up (none: no limit) */
            float used = clamp01(1 - (float)(v->bot_left / v->options.bot_seconds));
            rect(left, y + PLATE_BAR, right - left, 2, outline);
            rect(left, y + PLATE_BAR, floorf((right - left) * used + 0.5f), 2, mint);
        }
    } else if (pass == PASS_PIECES) {
        /* what this side has captured, in the order taken; closer together when there are many. A piece's
         * art, 24 x 28 px, is centred in its 32 px atlas cell: the art starts at the plate's padding. */
        const uint8_t *taken = v->taken[colour];
        const float inset_x = (SMALL - 24) / 2, inset_y = (SMALL - 28) / 2;
        int count = 0;
        while (count < PLAY_TAKEN_MAX - 1 && taken[count]) count++;
        float step = count > 10 ? floorf((right - left - 24) / (float)(count - 1)) : 26;
        for (int i = 0; i < count; i++)
            sprite(piece_atlas_source(&P.atlas, ROW_SMALL, taken[i]), left - inset_x + i * step, y + PLATE_TAKEN - inset_y, WHITE);
        P.plate_taken_end[bot] = count ? left + (count - 1) * step + 24 : left;
    } else if (pass == PASS_BODY) {
        if (bot) text(P.body, clip(P.body, name, name_size, name_room), left, name_y, name_size, marked ? mint : ink);
        else if (!v->timed) text(P.body, "NO CLOCK", left, y + PLATE_MAIN + 6, 28, muted);
    } else if (pass == PASS_MONO) {
        char label[40];
        snprintf(label, sizeof label, bot ? "THE BOT / %s" : "YOU / %s", colour == PLAY_WHITE ? "WHITE" : "BLACK");
        text(P.mono, label, left + 22, y + PLATE_LABEL, 18, to_move ? mint : muted);
        const char *tag = won ? "WINNER" : checked ? "CHECK" : !bot && v->held ? "PAUSED" : "";
        char elo[24] = "";
        if (bot && !tag[0] && v->bot_elo > 0)          /* a ballpark Elo ("+": a floor, past the table's deepest depth) */
            snprintf(elo, sizeof elo, "EST. %d%s", v->bot_elo, v->bot_flags & PLAY_BOT_ELO_FLOOR ? "+" : "");
        text_right(P.mono, tag[0] ? tag : elo, right, y + PLATE_LABEL, 18, won ? gold : checked ? alarm : gold);
        char value[32];
        if (bot) {
            float row = y + PLATE_FUNCTION - 2;          /* the bot's time, under its name */
            if (thinking) {                              /* its countdown, or with no time limit the time so far */
                bot_time_text(v, value);
                text(P.mono, untimed(v) ? "THINKING, NO TIME LIMIT" : "THINKING", left, row + baseline(P.mono, 22) - baseline(P.mono, 18), 18, muted);
                text_right(P.mono, value, right, row, 22, mint);
            } else if (used) {                           /* its clock: what it has thought in this game, its moves together */
                minutes_text(v->bot_total, value);
                text(P.mono, "THOUGHT", left, row + baseline(P.mono, 22) - baseline(P.mono, 18), 18, muted);
                text_right(P.mono, value, right, row, 22, ink);
            } else if (marked) text(P.mono, "TURN THE DIAL: ANOTHER BOT", left, row + 2, 18, mint);
        } else if (v->timed) {                         /* before a game: the clock the next game starts with */
            secondary_player_clock_text(v, value);
            bool running = to_move && !v->held;
            double seconds = shown_clock(v);
            Color digits = !running ? ink : seconds < 10 ? alarm : seconds < 60 ? gold : mint;   /* the last minute warns */
            text(P.mono, value, left, y + PLATE_MAIN, 40, digits);
            snprintf(value, sizeof value, "OF %d MIN", v->options.clock_minutes);
            text_right(P.mono, value, right, y + PLATE_MAIN + baseline(P.mono, 40) - baseline(P.mono, 18), 18, muted);
        }
        if (material > 0) {                              /* ahead in material: "+3" after the pieces taken */
            snprintf(value, sizeof value, "+%d", material);
            text(P.mono, value, P.plate_taken_end[bot] + 8, y + PLATE_TAKEN + 4, 18, ink);
        }
    }
}

/* The game so far, newest rows last; before a game, the settings in force. */
static void moves(const PlayView *v, Pass pass)
{
    float x = PANEL_X, y = MOVES_Y, left = PANEL_X + PAD, right = PANEL_X + PANEL_W - PAD;
    static const int dial_row[5] = { PLAY_ROW_DEPTH, PLAY_ROW_COLOR, PLAY_ROW_CLOCK, PLAY_ROW_THINK, PLAY_ROW_NONE };   /* the rows below */
    enum { ROW0 = 32, PITCH = 23 };
    bool settings = v->phase == PLAY_IDLE || v->phase == PLAY_SETUP;
    if (pass == PASS_UNDER) {
        frame(x, y, PANEL_W, MOVES_H, 1, outline);
        for (int i = 0; i < 4 && settings && v->setup_row; i++)   /* the setting the dial turns: lit, with a bar */
            if (v->setup_row == dial_row[i]) {
                rect(x + 1, y + ROW0 + i * PITCH, PANEL_W - 2, PITCH, mix(bg, mint, 0.10f));
                rect(x + 1, y + ROW0 + i * PITCH, 4, PITCH, mint);
            }
    }
    if (pass != PASS_MONO) return;
    char value[32];
    if (settings) {
        text(P.mono, "THIS GAME", left, y + 9, 18, mint);
        if (v->setup_row) text_right(P.mono, "PUSH: NEXT", right, y + 9, 18, muted);
        static const char *const label[5] = { "BOT DEPTH", "YOU PLAY", "YOUR CLOCK", "BOT THINKS", "BOARD READS" };
        for (int i = 0; i < 5; i++) {
            bool marked = v->setup_row && v->setup_row == dial_row[i];
            int unknown = 0;                            /* tags the board cannot name: counted apart, in gold */
            if (i == 0 && v->options.depth > 0) snprintf(value, sizeof value, "UP TO %d", v->options.depth);
            else if (i == 0) snprintf(value, sizeof value, "--");
            else if (i == 1) snprintf(value, sizeof value, "%s", v->options.color == PLAY_BLACK ? "BLACK" : "WHITE");
            else if (i == 2 && v->options.clock_minutes > 0) snprintf(value, sizeof value, "%d MIN", v->options.clock_minutes);
            else if (i == 2) snprintf(value, sizeof value, "NO CLOCK");
            else if (i == 3 && untimed(v)) snprintf(value, sizeof value, "NO TIME LIMIT");   /* greyed: it searches to its depth */
            else if (i == 3) snprintf(value, sizeof value, "%d s A MOVE", v->options.bot_seconds);
            else unknown = secondary_player_board_reads(v, value);
            /* a long value ("32 PIECES, 1 UNKNOWN") gets a little smaller to keep 12 px from its label */
            float size = fit(P.mono, value, 20, right - left - text_w(P.mono, label[i], 18) - 12);
            text(P.mono, label[i], left, y + ROW0 + 4 + i * PITCH, 18, marked ? mint : muted);
            bool greyed = i == 3 && untimed(v);
            text_right(P.mono, value, right, y + ROW0 + 3 + i * PITCH + baseline(P.mono, 20) - baseline(P.mono, size), size,
                       greyed ? muted : marked ? mint : !strcmp(value, "--") ? muted : unknown ? gold : ink);
        }
        return;
    }
    SecondaryPlayerMoveRow row[MOVE_ROWS];
    int total, number, rows = secondary_player_move_rows(v->moves, row, MOVE_ROWS, &total, &number);
    snprintf(value, sizeof value, "MOVE %d", number ? number : 1);
    text(P.mono, "MOVES", left, y + 9, 18, muted);
    text_right(P.mono, value, right, y + 9, 18, muted);
    if (!rows) { text(P.mono, "No moves yet.", left, y + 38, 18, muted); return; }
    for (int i = 0; i < rows; i++) {
        float ry = y + 36 + i * 22.5f;
        bool last = i == rows - 1;
        snprintf(value, sizeof value, "%d.", row[i].number);
        text_right(P.mono, value, left + 48, ry, 20, muted);
        text(P.mono, row[i].white, left + 60, ry, 20, last && !row[i].black[0] && strcmp(row[i].white, "...") ? gold : ink);
        text(P.mono, row[i].black, left + 176, ry, 20, last ? gold : ink);
    }
}

/* The bot's newest search of this game, in the engine's own numbers (nothing shown is estimated): six rows,
 * then its best line in two. */
enum { SEARCH_ROW0 = 35, SEARCH_PITCH = 22, SEARCH_LINE_Y = 168 };
static void search(const PlayView *v, Pass pass, double now, bool offline)
{
    float x = PANEL_X, y = SEARCH_Y, left = PANEL_X + PAD, right = PANEL_X + PANEL_W - PAD;
    bool thinking = bot_thinks(v), have = v->bot_depth > 0;
    /* Iterative deepening as a ladder: a step for each depth up to the bot's limit, lit when done,
     * pulsing while searched. It sits between the DEPTH label and its value, so its step narrows
     * for a deep limit; past 12 depths the row says it in words. */
    int cap = v->bot_depth_cap > 0 && v->bot_depth_cap <= 12 ? v->bot_depth_cap : 0;
    float step = cap ? floorf(fminf(18, 180.0f / (float)cap)) : 0, box = step - 4;
    if (pass == PASS_UNDER) {
        frame(x, y, PANEL_W, SEARCH_H, 1, thinking && !offline ? mint : outline);
        for (int d = 1; d <= cap; d++) {
            float sx = right - 34 - (float)(cap - d + 1) * step, sy = y + SEARCH_ROW0 + 4 + floorf((14 - box) / 2);
            bool done = d <= v->bot_depth, working = thinking && d == v->bot_working;
            float pulse = offline ? 0.5f : 0.5f + 0.5f * (float)sin(now * 6.911503838);   /* 1.1 Hz */
            if (done) rect(sx, sy, box, box, mint);
            else if (working) rect(sx, sy, box, box, mix(bg, mint, 0.25f + 0.55f * pulse));
            else frame(sx, sy, box, box, 1, outline);
        }
        return;
    }
    if (pass != PASS_MONO) return;
    text(P.mono, secondary_player_search_title(v), left, y + 9, 18, thinking || have ? mint : muted);
    static const char *const label[6] = { "DEPTH", "SCORE", "POSITIONS", "PER SECOND", "TABLE HITS", "TIME" };
    char value[6][40];
    for (int i = 0; i < 6; i++) snprintf(value[i], sizeof value[0], "--");
    if (cap && (have || thinking)) snprintf(value[0], sizeof value[0], "%d", v->bot_depth);
    else if (thinking && v->bot_working > v->bot_depth) snprintf(value[0], sizeof value[0], "%d DONE / ON %d", v->bot_depth, v->bot_working);
    else if (have) snprintf(value[0], sizeof value[0], "%d", v->bot_depth);
    /* the score of that search (White-relative, as the bar): it is the bar's while it stands for the position */
    if (v->eval_source == PLAY_EVAL_SEARCH && v->bot_depth > 0) {
        char number[16], source[16];
        secondary_player_eval_text(v, number, source);
        snprintf(value[1], sizeof value[0], "%s", number);
    }
    if (v->bot_nodes > 0) count_text(v->bot_nodes, value[2]);           /* running while the bot thinks */
    if (v->bot_nps > 0) count_text((uint64_t)(v->bot_nps + 0.5), value[3]);
    if (have) count_text(v->bot_tt_hits, value[4]);
    bool time_known = thinking || v->bot_used > 0;
    if (untimed(v)) {                                   /* no time limit: the time it takes, and no "OF" */
        if (thinking) snprintf(value[5], sizeof value[0], "%.1f s, NO LIMIT", v->bot_elapsed);
        else if (v->bot_used > 0) snprintf(value[5], sizeof value[0], v->bot_used < 1 ? "%.2f s, NO LIMIT" : "%.1f s, NO LIMIT", v->bot_used);
        else snprintf(value[5], sizeof value[0], "NO TIME LIMIT");
    } else if (thinking) snprintf(value[5], sizeof value[0], "%.1f OF %d s", fmax(0, v->options.bot_seconds - v->bot_left), v->options.bot_seconds);
    else if (v->bot_used > 0)                           /* a search under a second keeps two decimals */
        snprintf(value[5], sizeof value[0], v->bot_used < 1 ? "%.2f OF %d s" : "%.1f OF %d s", v->bot_used, v->options.bot_seconds);
    else snprintf(value[5], sizeof value[0], "%d s A MOVE", v->options.bot_seconds);
    for (int i = 0; i < 6; i++) {
        text(P.mono, label[i], left, y + SEARCH_ROW0 + 1 + i * SEARCH_PITCH, 18, muted);
        text_right(P.mono, value[i], right, y + SEARCH_ROW0 + i * SEARCH_PITCH, 20,
                   !strcmp(value[i], "--") || (i == 5 && !time_known) ? muted : i == 1 ? gold : ink);
    }
    text(P.mono, "BEST LINE", left, y + SEARCH_LINE_Y, 18, muted);
    if (v->bot_line[0]) {
        char lines[2][160];
        bool whole;
        int count = wrap(P.mono, v->bot_line, 18, right - left, lines, 2, &whole);
        for (int i = 0; i < count; i++) text(P.mono, lines[i], left, y + SEARCH_LINE_Y + 22 + i * 20, 18, ink);
    } else text_right(P.mono, "--", right, y + SEARCH_LINE_Y - 1, 20, muted);
}

/* The bottom row: the hint (the eval source is the bar's), and the two boards' lamps at the right. */
static void footer(const PlayView *v, Pass pass, const SecondaryPlayerLink *link)
{
    bool offline = link->offline;
    char board_text[40];
    if (v->chessboard_online) snprintf(board_text, sizeof board_text, "CHESSBOARD %d/64", v->squares_sensed);
    else snprintf(board_text, sizeof board_text, "CHESSBOARD OFF");
    const char *input_text = v->input_board ? "INPUT BOARD" : "INPUT BOARD OFF";
    float right = PANEL_X + PANEL_W, input_x = right - text_w(P.mono, input_text, 18);
    float board_x = input_x - 34 - text_w(P.mono, board_text, 18);
    if (pass == PASS_UNDER) {
        rect(board_x - 18, FOOT_Y + 4, 10, 10, offline ? muted : v->chessboard_online ? led_green : led_red);
        rect(input_x - 18, FOOT_Y + 4, 10, 10, offline ? muted : v->input_board ? led_green : led_red);
    } else if (pass == PASS_BODY) {
        const char *hint = secondary_player_hint(v, link);       /* on the mono texts' baseline; may be "" */
        text(P.body, clip(P.body, hint, 18, board_x - 18 - 24 - HINT_X), HINT_X, FOOT_Y + baseline(P.mono, 18) - baseline(P.body, 18), 18, muted);
    } else if (pass == PASS_MONO) {
        text(P.mono, board_text, board_x, FOOT_Y, 18, offline ? muted : v->chessboard_online ? ink : gold);
        text(P.mono, input_text, input_x, FOOT_Y, 18, offline ? muted : v->input_board ? ink : gold);
    }
}

/* GAME RESUMED, over the middle of the board, for RESUMED_SECONDS after the view came back. */
/* The card's rectangle now (false: no card). It opens from its middle line in 0.15 s and closes the
 * same way in the last 0.3 s. */
static bool resumed_card(double now, Rectangle *card, float *full)
{
    double t = now - P.resumed_at;
    if (P.resumed_at <= 0 || t < 0 || t >= RESUMED_SECONDS) return false;
    float open = smooth((float)(t / 0.15)) * (1 - smooth((float)((t - (RESUMED_SECONDS - 0.3)) / 0.3)));
    *full = P.resumed_held ? 116 : 80;
    float h = floorf(*full * open + 0.5f);
    *card = (Rectangle){ BOARD_X + (BOARD - CARD_W) / 2, BOARD_Y + floorf((BOARD - h) / 2), CARD_W, h };
    return h >= 6;
}

/* Is the point under the GAME RESUMED card? (Words drawn in a later pass than the card must not show
 * through it: the search tree's.) */
static bool under_card(double now, float x0, float x1, float y)
{
    Rectangle card;
    float full;
    return resumed_card(now, &card, &full) && x1 > card.x && x0 < card.x + card.width && y + 22 > card.y && y < card.y + card.height;
}

static void resumed(Pass pass, double now)
{
    Rectangle card;
    float full;
    if (!resumed_card(now, &card, &full)) return;
    /* Its words rise into place and come up from the card's own colour, so nothing in it is translucent. */
    double t = now - P.resumed_at;
    float words = smooth((float)((t - 0.1) / 0.2)) * (1 - smooth((float)((t - (RESUMED_SECONDS - 0.5)) / 0.3)));
    float rise = (1 - smooth((float)((t - 0.1) / 0.2))) * 6;
    float x = card.x, y = card.y, h = card.height;
    if (pass == PASS_OVER && h >= 6) {
        rect(x, y, CARD_W, h, card_fill);
        frame(x, y, CARD_W, h, 2, gold);
    } else if (pass == PASS_MONO && h >= full) {
        text_center(P.mono, "GAME RESUMED", x + CARD_W / 2, y + 18 + rise, 36, mix(card_fill, gold, words));
    } else if (pass == PASS_BODY && P.resumed_held && h >= full) {
        text_center(P.body, "Your clock was stopped meanwhile.", x + CARD_W / 2, y + 70 + rise, 22, mix(card_fill, ink, words));
    }
}

/* ---- the bot's search tree, in the board's place while it thinks ------------------------------- */

/* The tree's places, in the board's square: a header row, then one row a root move. The root sits at
 * the left; a line goes to each of the bot's moves (a dot and its name); from each move a fan of the
 * visitor's replies opens to the right (searched ones long, the ones alpha-beta cut off short and red);
 * then a bar of the positions searched below the move, their share of its depth, and its score. */
enum {
    TREE_HEAD_Y = BOARD_Y + 8,                      /* the header's capitals */
    TREE_TOP = BOARD_Y + 40, TREE_BOTTOM = BOARD_Y + BOARD - 6,   /* the rows */
    TREE_ROWS = 30,                                 /* rows with a name; more moves share the last row */
    ROOT_X = BOARD_X + 36,
    MOVE_X = BOARD_X + 132,                         /* the moves' dots; their names right of them */
    FAN_X = MOVE_X + 84, FAN_LEN = 130,             /* the replies, a tick each, 3 px apart up to 43 of them */
    SHARE_X = FAN_X + FAN_LEN + 12, SHARE_LEN = 100,    /* the positions searched below a move */
    SCORE_RIGHT = BOARD_X + BOARD - 8,
};
#define TREE_SECONDS 0.45       /* the tree grows out of its root when it comes on screen */
#define TREE_GLIDE 0.12         /* a row's fan and bar glide to new counts with this time constant */
static const Color cut_red = { 255, 40, 40, 255 };      /* the 3D tree's colours (tree_geometry.inc, bot_draw.h) */
static const Color searched_green = { 46, 222, 116, 255 }, black_better = { 255, 133, 30, 255 };

static bool tree_shown(const PlayView *v, bool offline)
{
    return !offline && bot_thinks(v) && v->tree.depth > 0 && v->tree.count > 0;
}

/* The 3D tree's score colour (tree_branch_color): yellow-green at 0, green as White gains, orange as Black does. */
static Color score_colour(int cp)
{
    float amount = tanhf(fabsf((float)cp) / 150.0f);
    return mix((Color){ 180, 207, 65, 255 }, cp < 0 ? black_better : searched_green, amount);
}

/* "+0.35", a bound "<=+0.10" / ">=+0.10" (the move was refuted: it is at most / at least this for White),
 * a mate "+M3"; "" before the move has a result. */
void secondary_player_tree_score(const PlayTreeMove *m, char out[16])
{
    if (m->state != PLAY_TREE_DONE) { out[0] = 0; return; }
    const char *bound = m->bound == PLAY_TREE_AT_MOST ? "<=" : m->bound == PLAY_TREE_AT_LEAST ? ">=" : "";
    int cp = m->score, a = cp < 0 ? -cp : cp;
    if (a >= 30000) snprintf(out, 16, "%s%cM%d", bound, cp < 0 ? '-' : '+', (32000 - a + 1) / 2);
    else snprintf(out, 16, "%s%+.2f", bound, cp / 100.0);
}

int secondary_player_tree_rows(const PlayTree *t, int *summary)
{
    int moves = t->count + t->more, named = moves > TREE_ROWS ? TREE_ROWS - 1 : t->count;
    if (named > t->count) named = t->count;
    if (summary) *summary = moves - named;
    return named;
}

/* What a row's positions are a share of: its own depth's total (a row from the depth before keeps that
 * depth's). 0..1; 0 when the total is not known. */
static float row_share(const PlayTree *t, const PlayTreeMove *m)
{
    uint32_t total = m->flags & PLAY_TREE_OLDER ? t->completed_positions : t->positions;
    return total ? clamp01((float)m->positions / (float)total) : 0;
}

/* The fans and bars glide to what the newest tree says; a row whose move changed starts from nothing. */
static void tree_track(const PlayView *v, double now, double dt, bool fresh)
{
    bool shown = tree_shown(v, false);
    if (shown && fresh) P.tree_at = now - 10;           /* a fresh view is complete at once (second.md 2.4) */
    else if (shown && !P.tree_was) P.tree_at = now;     /* the bot began to think: the tree grows from its root */
    P.tree_was = shown;
    if (!shown) return;
    float k = fresh ? 1 : dt > 0 ? (float)(1 - exp(-dt / TREE_GLIDE)) : 0;   /* no time passed: nothing moves */
    for (int i = 0; i < v->tree.count; i++) {
        const PlayTreeMove *m = &v->tree.move[i];
        if (strncmp(P.row[i].san, m->san, sizeof m->san) || fresh) {
            snprintf(P.row[i].san, sizeof P.row[i].san, "%s", m->san);
            P.row[i].searched = P.row[i].cut = P.row[i].bar = 0;
        }
        P.row[i].searched += ((float)m->searched - P.row[i].searched) * k;
        P.row[i].cut += ((float)m->cut - P.row[i].cut) * k;
        P.row[i].bar += (row_share(&v->tree, m) - P.row[i].bar) * k;
    }
}

static bool tree_moving(const PlayView *v, double now)
{
    if (!tree_shown(v, false)) return false;
    if (now - P.tree_at < TREE_SECONDS + 0.4) return true;
    for (int i = 0; i < v->tree.count; i++) {
        const PlayTreeMove *m = &v->tree.move[i];
        if (fabsf(P.row[i].searched - m->searched) > 0.05f || fabsf(P.row[i].cut - m->cut) > 0.05f ||
            fabsf(P.row[i].bar - row_share(&v->tree, m)) > 0.002f) return true;
    }
    return false;
}

/* A bound's sign, drawn as the fonts have none: "less or equal" or "greater or equal", 9 px wide, its
 * angle on the row's centre line (y) and its bar under it. */
enum { BOUND_W = 9, BOUND_GAP = 5 };
static void bound_sign(int bound, float x, float y, Color c)
{
    float tip = bound == PLAY_TREE_AT_MOST ? x : x + BOUND_W - 1, open = bound == PLAY_TREE_AT_MOST ? x + BOUND_W - 1 : x;
    fast_line((Vector2){ open, y - 4 }, (Vector2){ tip, y + 0.5f }, 1.5f, c);
    fast_line((Vector2){ tip, y + 0.5f }, (Vector2){ open, y + 5 }, 1.5f, c);
    rect(x, y + 7, BOUND_W, 1.5f, c);
    P.cost.quads += 2;
}

/* Row i's centre line, on a whole pixel row. */
static float tree_row_y(float top, float pitch, int i) { return floorf(top + pitch * ((float)i + 0.5f)); }

static void search_tree(const PlayView *v, Pass pass, double now)
{
    const PlayTree *t = &v->tree;
    int summary, rows = secondary_player_tree_rows(t, &summary), lines = rows + (summary > 0);
    float pitch = fminf(26, (float)(TREE_BOTTOM - TREE_TOP) / (float)lines);
    float top = TREE_TOP + floorf(((float)(TREE_BOTTOM - TREE_TOP) - pitch * (float)lines) / 2);
    float root_y = floorf(top + pitch * (float)lines / 2);
    float grow = smooth((float)((now - P.tree_at) / TREE_SECONDS));   /* 0 .. 1 as the tree comes on screen */
    float pulse = 0.5f + 0.5f * (float)sin(now * 6.911503838);       /* the move being searched, 1.1 Hz */
    float detail = smooth(grow * 1.6f - 0.6f);                         /* the combs, bars and words follow the lines */
    bool any_older = false;
    for (int i = 0; i < rows; i++) any_older |= (t->move[i].flags & PLAY_TREE_OLDER) != 0;
    static const char *const legend[4] = { "SEARCHED", "CUT OFF", "BEST", "NOW" };
    char words[64];

    if (pass == PASS_UNDER) {
        frame(BOARD_X - 1, BOARD_Y - 1, BOARD + 2, BOARD + 2, 1, line_colour);
        rect(BOARD_X, BOARD_Y, BOARD, 32, band);                     /* the header's band */
        rect(BOARD_X, BOARD_Y + 32, BOARD, 1, line_colour);
        if (t->searching >= 0 && t->searching < rows)                 /* the row being searched, lit */
            rect(BOARD_X + 1, tree_row_y(top, pitch, t->searching) - floorf(pitch / 2), BOARD - 2, floorf(pitch),
                 mix(bg, mint, 0.07f + 0.05f * pulse));
    }
    for (int i = 0; i < rows; i++) {
        const PlayTreeMove *m = &t->move[i];
        float y = tree_row_y(top, pitch, i);
        float reach = smooth(grow * 1.6f - (float)i / (float)(lines + 4) * 0.6f);   /* rows grow in from the top */
        bool older = m->flags & PLAY_TREE_OLDER, best = m->flags & PLAY_TREE_BEST, now_row = i == t->searching;
        bool done = m->state == PLAY_TREE_DONE, exact = m->bound == PLAY_TREE_EXACT;
        float dim = older ? 0.42f : 1;
        Color tone = done ? score_colour(m->score) : now_row ? mint : outline;
        if (done && !exact) tone = mix(bg, tone, 0.72f);
        if (best) tone = gold;
        tone = mix(bg, tone, dim);
        if (pass == PASS_UNDER) {
            /* the line from the root: a gentle S from the root's height to the row's */
            float x0 = ROOT_X + 8, x1 = MOVE_X - 5, ex = x0 + (x1 - x0) * reach;
            Vector2 a = { x0, root_y + 0.5f };
            for (int k = 1; k <= 6; k++) {
                float u = (float)k / 6, xu = x0 + (x1 - x0) * u;
                if (xu > ex) { xu = ex; u = (ex - x0) / (x1 - x0); }
                Vector2 b = { xu, root_y + 0.5f + (y - root_y) * smooth(u) };
                fast_line(a, b, best ? 2.5f : now_row ? 2 : 1, tone);
                count_quad(rlGetTextureIdDefault());
                a = b;
                if (xu >= ex) break;
            }
            if (reach < 0.99f) continue;
            float r = best || now_row ? 4 : 3;                         /* the move's dot */
            rect(MOVE_X - r, y - r + 1, 2 * r, 2 * r, now_row ? mix(bg, mint, 0.55f + 0.45f * pulse) : tone);
            /* the visitor's replies, one tick each in search order: searched (tall, green; on the best move
             * its best reply gold), still to search (a dot, on the move being searched), never searched
             * because alpha-beta cut them off (short, red). Ticks appear as they are counted. */
            if (m->replies > 0 && detail > 0) {
                float step = fminf(3, floorf((float)FAN_LEN / (float)m->replies * 2) / 2), tall = fmaxf(4, floorf(pitch * 0.62f));
                int shown_s = (int)floorf(P.row[i].searched + 0.5f), shown_c = (int)floorf(P.row[i].cut + 0.5f);
                int ticks = (int)ceilf((float)m->replies * detail);
                bool run = step < 3;                     /* past 43 replies the cut ones are one line: ticks 2 px apart merge */
                for (int k = 0; k < ticks; k++) {
                    float x = FAN_X + floorf((float)k * step);
                    if (k < m->searched && k < shown_s) {
                        bool gold_tick = best && k == m->best_reply;
                        rect(x, y - floorf(tall / 2) + 1, gold_tick ? 2 : 1, tall, mix(bg, gold_tick ? gold : mix(bg, searched_green, 0.85f), dim));
                    } else if (k >= m->searched && k < m->searched + m->cut) {
                        int c = k - m->searched, n = shown_c < m->cut ? shown_c : m->cut;
                        if (run && c == 0 && n > 0) rect(x, y, floorf((float)(n - 1) * step) + 1, 2, mix(bg, cut_red, dim * 0.9f));
                        else if (!run && c < shown_c) rect(x, y - 1, 1, 4, mix(bg, cut_red, dim * 0.9f));
                    } else if (now_row || k < m->searched) rect(x, y, 1, 2, mix(bg, outline, dim));
                }
            }
            /* the positions searched below it, as a share of its depth's */
            if (m->positions > 0 && detail > 0) {
                float w = fmaxf(2, floorf(SHARE_LEN * P.row[i].bar * detail + 0.5f)), h = fmaxf(3, floorf(pitch * 0.36f));
                rect(SHARE_X, y - floorf(h / 2) + 1, w, h, mix(bg, best ? gold : done ? ink : mint, dim * (best ? 1 : 0.62f)));
            }
            if (done && !exact) {                                     /* a bound: its sign before the number */
                char score[16];
                secondary_player_tree_score(m, score);
                bound_sign(m->bound, SCORE_RIGHT - text_w(P.mono, score + 2, 18) - BOUND_GAP - BOUND_W, y - 1, mix(bg, muted, dim));
            }
        } else if (pass == PASS_MONO && reach >= 0.99f && detail > 0.5f) {   /* each word, unless GAME RESUMED covers it */
            Color name = best ? gold : now_row ? mint : done ? ink : muted;
            if (!under_card(now, MOVE_X, MOVE_X + 90, y - 9)) text(P.mono, m->san, MOVE_X + 10, y - 9, 18, mix(bg, name, dim));
            char score[16];
            secondary_player_tree_score(m, score);
            if (under_card(now, SCORE_RIGHT - text_w(P.mono, score[0] ? score : "...", 18), SCORE_RIGHT, y - 9)) {}
            else if (score[0] && exact) text_right(P.mono, score, SCORE_RIGHT, y - 9, 18, mix(bg, best ? gold : score_colour(m->score), dim));
            else if (score[0]) text_right(P.mono, score + 2, SCORE_RIGHT, y - 9, 18, mix(bg, muted, dim));   /* its sign is drawn */
            else if (now_row) text_right(P.mono, "...", SCORE_RIGHT, y - 9, 18, mint);
            float share = row_share(t, m), px = SHARE_X + fmaxf(2, floorf(SHARE_LEN * P.row[i].bar + 0.5f)) + 6;
            if (m->positions > 0 && share >= 0.01f && pitch >= 17 && !under_card(now, px, px + 50, y - 9)) {
                snprintf(words, sizeof words, "%d%%", (int)(share * 100 + 0.5f));
                text(P.mono, words, px, y - 9, 18, mix(bg, muted, dim));
            }
        }
    }
    if (summary > 0) {                                                /* the moves past the named rows, a square each */
        float y = tree_row_y(top, pitch, rows);
        if (pass == PASS_UNDER)
            for (int k = 0; k < summary && k < 40; k++) {
                int i = rows + k;
                Color c = outline;
                if (i < t->count) {
                    const PlayTreeMove *m = &t->move[i];
                    c = m->state == PLAY_TREE_DONE ? score_colour(m->score) : i == t->searching ? mint : outline;
                    if (m->flags & PLAY_TREE_OLDER) c = mix(bg, c, 0.42f);
                }
                rect(FAN_X + (float)k * 9, y - 2, 6, 6, c);
            }
        else if (pass == PASS_MONO && !under_card(now, MOVE_X, MOVE_X + 100, y - 9)) {
            snprintf(words, sizeof words, "+%d MORE", summary);
            text(P.mono, words, MOVE_X + 10, y - 9, 18, muted);
        }
    }
    if (pass == PASS_UNDER) {
        /* the root: a ring around a dot, the position after the visitor's last move */
        rect(ROOT_X - 7, root_y - 6, 14, 14, mint);
        rect(ROOT_X - 5, root_y - 4, 10, 10, bg);
        rect(ROOT_X - 3, root_y - 2, 6, 6, ink);
        /* the legend's swatches, in the file letters' row */
        float x = BOARD_X;
        const Color swatch[4] = { mix(bg, searched_green, 0.85f), cut_red, gold, mint };
        for (int k = 0; k < 4; k++) {
            if (k == 0) for (int j = 0; j < 5; j++) rect(x + j * 3, LABEL_Y + 3, 1, 12, swatch[k]);
            else if (k == 1) for (int j = 0; j < 5; j++) rect(x + j * 3, LABEL_Y + 7, 1, 4, swatch[k]);
            else rect(x, LABEL_Y + (k == 2 ? 8 : 5), 14, k == 2 ? 2 : 8, swatch[k]);
            x += 22 + text_w(P.mono, legend[k], 18) + 22;
        }
    } else if (pass == PASS_MONO) {
        SecondaryPlayerMoveRow last;                      /* the root's caption: AFTER and the move it follows */
        int total, number;
        if (secondary_player_move_rows(v->moves, &last, 1, &total, &number) == 1) {
            const char *san = last.black[0] ? last.black : strcmp(last.white, "...") ? last.white : "";
            if (san[0] && !under_card(now, ROOT_X - 40, ROOT_X + 40, root_y - 34) && !under_card(now, ROOT_X - 40, ROOT_X + 40, root_y + 16)) {
                text_center(P.mono, "AFTER", ROOT_X, root_y - 34, 18, muted);
                text_center(P.mono, san, ROOT_X, root_y + 16, 18, gold);
            }
        }
        text(P.mono, "THE BOT'S MOVES AND YOUR REPLIES", BOARD_X + 12, TREE_HEAD_Y, 18, mint);
        if (t->searching >= 0) snprintf(words, sizeof words, "DEPTH %d  MOVE %d OF %d", t->depth, t->searching + 1, t->count + t->more);
        else snprintf(words, sizeof words, "DEPTH %d", t->depth);
        text_right(P.mono, words, BOARD_X + BOARD - 12, TREE_HEAD_Y, 18, ink);
        float x = BOARD_X;
        for (int k = 0; k < 4; k++) {
            text(P.mono, legend[k], x + 22, LABEL_Y, 18, muted);
            x += 22 + text_w(P.mono, legend[k], 18) + 22;
        }
        if (any_older) {
            snprintf(words, sizeof words, "DIM: DEPTH %d", t->completed > 0 ? t->completed : t->depth - 1);
            text_right(P.mono, words, BOARD_X + BOARD, LABEL_Y, 18, muted);
        }
    }
}

/* ---- the calls -------------------------------------------------------------------------------- */

bool secondary_player_init(Font body, Font mono)
{
    static const int cells[2] = { SQ, SMALL }, scales[2] = { 5, 2 };   /* a 988 x 108 texture (13 cells a row) */
    const int outlines[2] = { piece_outline, piece_outline };
    secondary_player_close();
    P.body = body;
    P.mono = mono;
    P.ready = piece_atlas_build(&P.atlas, cells, scales, outlines, 2);
    secondary_player_reset();
    return P.ready;
}

void secondary_player_close(void)
{
    piece_atlas_free(&P.atlas);
    P.ready = false;
}

void secondary_player_reset(void)
{
    P.seen = false;
    P.resumed_at = 0;
    P.tree_was = false;                                 /* the search tree's motion starts afresh too */
}

void secondary_player_resumed(const PlayView *v, double now, bool clock_was_held)
{
    if (!v || !in_game(v)) return;                      /* nothing was interrupted */
    P.resumed_at = now > 0 ? now : 1e-9;
    P.resumed_held = clock_was_held;
}

SecondaryPlayerCost secondary_player_cost(void) { return P.cost; }

/* The game as far as the picture shows it: the clock to the second (as the plate shows it), the
 * countdown to the tenth. */
static void picture_key(const PlayView *v, PlayView *key)
{
    memcpy(key, v, sizeof *key);
    key->clock = ceil(shown_clock(v) - 1e-6);
    key->bot_left = floor(v->bot_left * 10 + 0.5) / 10;
    key->bot_elapsed = floor(v->bot_elapsed * 10 + 0.5) / 10;   /* shown to the tenth (no time limit) */
}

static int flash_phase(const PlayView *v, double now) { return v->alert ? (int)floor(now * FLASH_HZ * 2) : 0; }

bool secondary_player_dirty(const PlayView *v, double now, const SecondaryPlayerLink *link)
{
    static const SecondaryPlayerLink none = { 0 };
    static PlayView key;
    if (!link) link = &none;
    if (!v || !P.seen || now < P.last_draw) return true;
    picture_key(v, &key);
    if (memcmp(&key, &P.key, sizeof key)) return true;
    if (link->talk != P.key_talk || link->offline != P.key_offline) return true;
    if (link->offline && ((int)(link->offline_seconds + 0.5) != P.key_offline_seconds ||
                          strncmp(link->link_text ? link->link_text : "", P.key_link, sizeof P.key_link - 1))) return true;
    if (flash_phase(v, now) != P.key_flash) return true;
    /* motion still running */
    if (now - P.title_at < TITLE_SECONDS || now - P.slide_at < SLIDE_SECONDS) return true;
    if (P.resumed_at > 0 && now - P.resumed_at < RESUMED_SECONDS) return true;
    if (!link->offline && tree_moving(v, now)) return true;
    float target = secondary_player_eval_share(v);
    if (target >= 0 && fabsf(target - P.eval_shown) > 0.0005f) return true;
    return pulsing(v, link) && now - P.last_draw >= PULSE_STEP;
}

/* What changed since the last frame starts the motion: a new move, a new title, a new evaluation. */
static void track(const PlayView *v, double now, const SecondaryPlayerLink *link)
{
    double dt = P.seen ? now - P.last_draw : 0;
    bool fresh = !P.seen || dt < 0 || dt > FRESH_GAP || v->game_id != P.game_id;   /* first frame, or the view was away */
    if (fresh || v->move_count != P.move_count) {
        bool one_more = !fresh && v->move_count == P.move_count + 1 && v->last_from >= 0 && v->last_from < 64 &&
                        v->last_to >= 0 && v->last_to < 64 && v->last_from != v->last_to;
        P.slide_from = one_more ? v->last_from : -1;
        P.slide_to = one_more ? v->last_to : -1;
        P.slide_at = one_more ? now : now - 10;
    }
    if (fresh || strncmp(v->title, P.title, sizeof P.title)) {
        snprintf(P.title, sizeof P.title, "%.*s", (int)sizeof P.title - 1, v->title);
        P.title_at = fresh ? now - 10 : now;
    }
    float target = secondary_player_eval_share(v);     /* the bar glides to a new value */
    if (fresh || target < 0 || P.eval_shown < 0) P.eval_shown = target;
    else P.eval_shown += (target - P.eval_shown) * (float)(1 - exp(-dt / EVAL_SECONDS));
    tree_track(v, now, dt, fresh);
    P.game_id = v->game_id;
    P.move_count = v->move_count;
    P.last_draw = now;
    P.seen = true;
    picture_key(v, &P.key);
    P.key_talk = link->talk;
    P.key_offline = link->offline;
    P.key_offline_seconds = (int)(link->offline_seconds + 0.5);
    snprintf(P.key_link, sizeof P.key_link, "%s", link->link_text ? link->link_text : "");
    P.key_flash = flash_phase(v, now);
}

void secondary_player_draw(const PlayView *v, double now, const SecondaryPlayerLink *link)
{
    static const PlayView empty = { .last_from = -1, .last_to = -1 };
    static const SecondaryPlayerLink none = { 0 };
    if (!v) v = &empty;
    if (!link) link = &none;
    bool offline = link->offline;
    ClearBackground(bg);
    P.cost = (SecondaryPlayerCost){ 0 };
    if (!P.ready) return;
    track(v, now, link);
    P.last_texture = 0;
    /* Soft text edges blend their colour but leave the canvas alpha alone (talk_kit.c's kit_begin):
     * the display multiplies colour by alpha, so a lowered alpha would darken every letter's rim. */
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD, RL_FUNC_ADD);
    rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
    fast_lines_begin();
    bool tree = tree_shown(v, offline);                 /* while the bot thinks: its search tree in the board's place */
    for (Pass pass = PASS_UNDER; pass < PASS_COUNT; pass++) {
        status_band(v, pass, now, link);
        if (tree) search_tree(v, pass, now);
        else board(v, pass, now, offline);
        eval_bar(v, pass);
        plate(v, pass, true, offline);
        moves(v, pass);
        search(v, pass, now, offline);
        plate(v, pass, false, offline);
        footer(v, pass, link);
        if (!offline) resumed(pass, now);
    }
    fast_lines_end();
    rlSetBlendMode(RL_BLEND_ALPHA);
}

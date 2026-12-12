/*
 * game_window.c - the GAME window of the talk (game_window.h): the presenter's view of
 * the visitor's game and every control of it, over the right half of the main CRT.
 *
 * It shows the player's board as the chessboard shows it (play_diagram: the LEDs' tints,
 * the last move, the squares to put right), the player's clock, the bot's time, the
 * evaluation, the last move and the bot's newest search, the game's words, and the
 * controls: START, UNDO, NEW GAME, READ TAGS, BACK TO GAME, and the game's options. The
 * options are the same PlayOptions the visitor turns with the input board's dial (the row
 * the dial turns now is lit here too); the colour and the clock wait for set-up, the bot
 * its time and its depth limit can change at any move. The bots are named by their C functions
 * only, each with its ballpark Elo ESTIMATE at the depth it plays at (play_bots.h, bot_elo.txt).
 * A fixed-depth bot has no time limit: its time row is greyed out, reads NO TIME LIMIT and takes
 * no click, and the bot's time reads NO LIMIT (while it thinks: the seconds it has thought).
 * Everything is drawn from play_view() and play_local() each frame, opaque, with the
 * canvas alpha kept at 255; a click calls the game (play_game.h) at once. Layout: game.md
 * 2.6, with the bot's row a list stepped by arrows (its names are too long for buttons).
 */
#include "game_window.h"
#include "play_game.h"
#include "play_parts.h"
#include "play_bots.h"
#include "rlgl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define FLASH_HZ 2.5            /* an alert title changes colour this often (as play_screen.c) */

static const Rectangle win = { GAME_WINDOW_X, GAME_WINDOW_Y, GAME_WINDOW_W, GAME_WINDOW_H };
static const Rectangle close_box = { 1536, 96, 64, 64 };
static const Rectangle back_box = { 1324, 108, 196, 40 };
enum { ACTION_Y = 748, ROW_X = 1032, ROW_W = 536, ROW_H = 44, BOT_ARROW = 52 };
enum { ROW_COLOR, ROW_CLOCK, ROW_THINK, ROW_BOT, ROW_DEPTH, OPTION_ROWS };
static const int row_y[OPTION_ROWS] = { 812, 860, 908, 956, 1004 };
static const int row_dial[OPTION_ROWS] = { PLAY_ROW_COLOR, PLAY_ROW_CLOCK, PLAY_ROW_THINK, PLAY_ROW_BOT, PLAY_ROW_DEPTH };
static const char *const row_label[OPTION_ROWS] = { "YOU PLAY", "CLOCK min", "BOT TIME s", "THE BOT", "BOT DEPTH" };
enum { ACT_START, ACT_UNDO, ACT_NEW, ACT_READ, ACTIONS };
static const char *const action_label[ACTIONS] = { "START", "UNDO", "NEW GAME", "READ TAGS" };

static struct {
    Font body, mono;
    bool fonts, open, blocked, pressed_in;
    bool button_shown;
    Rectangle button;
} W;

static bool inside(Vector2 p, Rectangle r) { return p.x >= r.x && p.x < r.x + r.width && p.y >= r.y && p.y < r.y + r.height; }
static Rectangle action_rect(int i) { return (Rectangle){ 840 + i * 188, ACTION_Y, 172, 56 }; }
/* Choice i of n across the option row, 8 px apart. */
static Rectangle choice_rect(int row, int i, int n)
{
    float w = floorf((ROW_W - (n - 1) * 8) / (float)n);
    return (Rectangle){ ROW_X + i * (w + 8), (float)row_y[row], w, ROW_H };
}
/* A row stepped by arrows (the bot, its depth): the left arrow, the middle, the right arrow. */
static Rectangle step_left(int row) { return (Rectangle){ ROW_X, (float)row_y[row], BOT_ARROW, ROW_H }; }
static Rectangle step_middle(int row) { return (Rectangle){ ROW_X + BOT_ARROW + 8, (float)row_y[row], ROW_W - 2 * (BOT_ARROW + 8), ROW_H }; }
static Rectangle step_right(int row) { return (Rectangle){ ROW_X + ROW_W - BOT_ARROW, (float)row_y[row], BOT_ARROW, ROW_H }; }

static bool action_enabled(int i, const PlayView *v)
{
    switch (i) {
    case ACT_START: return v->phase == PLAY_SETUP && v->chessboard_online;   /* play_start says whether it can */
    case ACT_UNDO:  return v->can_undo;
    case ACT_READ:  return v->chessboard_online;
    default:        return true;
    }
}

/* ---- TalkTool -------------------------------------------------------------------------- */

void game_window_init(Font body, Font mono)
{
    W.body = body;
    W.mono = mono;
    W.fonts = true;
    play_parts_init(body, mono);
}

void game_window_set_button(Rectangle where, bool shown) { W.button = where; W.button_shown = shown; }
bool game_window_escape(void)
{
    if (!W.open) return false;
    W.open = false;
    return true;
}
bool game_window_wants_keys(void) { return false; }
bool game_window_is_open(void) { return W.open; }
void game_window_set_open(bool open) { W.open = open; }

/* A click inside the open window: the control under it acts. */
static void click(Vector2 m)
{
    const PlayView *v = play_view();
    double now = GetTime();
    PlayOptions o = v->options;
    bool setup = v->phase == PLAY_SETUP || v->phase == PLAY_IDLE;
    if (inside(m, close_box)) { W.open = false; return; }
    if (inside(m, back_box) && play_local()->can_resume) { play_back_to_game(now); return; }
    for (int i = 0; i < ACTIONS; i++) {
        if (!inside(m, action_rect(i)) || !action_enabled(i, v)) continue;
        if (i == ACT_START) play_start(now);
        else if (i == ACT_UNDO) play_undo(now);
        else if (i == ACT_NEW) play_new_game();
        else play_read_tags();
        return;
    }
    for (int i = 0; i < 2 && setup; i++)
        if (inside(m, choice_rect(ROW_COLOR, i, 2))) { o.color = i ? PLAY_BLACK : PLAY_WHITE; play_set_options(o); return; }
    for (int i = 0; i < PLAY_CLOCK_STEPS && setup; i++)
        if (inside(m, choice_rect(ROW_CLOCK, i, PLAY_CLOCK_STEPS))) { o.clock_minutes = play_clock_steps[i]; play_set_options(o); return; }
    for (int i = 0; i < PLAY_THINK_STEPS && !play_bot(o.bot)->fixed; i++)   /* greyed out for a bot with no time limit */
        if (inside(m, choice_rect(ROW_THINK, i, PLAY_THINK_STEPS))) {   /* as the dial would turn it */
            int at = 0;
            for (int k = 0; k < PLAY_THINK_STEPS; k++) if (play_think_steps[k] == o.bot_seconds) at = k;
            play_set_options(play_turn_setting(o, PLAY_ROW_THINK, i - at));
            return;
        }
    if (inside(m, step_left(ROW_BOT))) play_set_options(play_turn_setting(o, PLAY_ROW_BOT, -1));
    else if (inside(m, step_middle(ROW_BOT)) || inside(m, step_right(ROW_BOT))) play_set_options(play_turn_setting(o, PLAY_ROW_BOT, 1));
    else if (inside(m, step_left(ROW_DEPTH))) play_set_options(play_turn_setting(o, PLAY_ROW_DEPTH, -1));
    else if (inside(m, step_right(ROW_DEPTH))) play_set_options(play_turn_setting(o, PLAY_ROW_DEPTH, 1));
}

bool game_window_update(Vector2 mouse, bool blocked)
{
    W.blocked = blocked;
    bool press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT), held = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    bool on_button = W.button_shown && inside(mouse, W.button);
    if (blocked) {
        if (!held) W.pressed_in = false;
        return W.pressed_in && held;
    }
    if (press && on_button) {                 /* the header's GAME button opens and closes it */
        W.open = !W.open;
        W.pressed_in = true;
        return true;
    }
    if (!W.open) {
        if (!held) W.pressed_in = false;
        return on_button || (W.pressed_in && held);
    }
    bool over = inside(mouse, win);
    if (press) {
        W.pressed_in = over;
        if (over) click(mouse);
    }
    if (!held) W.pressed_in = false;
    return over || on_button || (W.pressed_in && held);
}

/* ---- drawing ---------------------------------------------------------------------------- */

static void text(Font f, const char *s, float x, float y, float size, Color c) { play_text(f, s, x, y, size, c); }

/* 1546053 as "1,546,053". */
static void grouped(uint64_t n, char *out, size_t size)
{
    char digits[32];
    int len = snprintf(digits, sizeof digits, "%llu", (unsigned long long)n), k = 0;
    for (int i = 0; i < len && k + 2 < (int)size; i++) {
        if (i && (len - i) % 3 == 0) out[k++] = ',';
        out[k++] = digits[i];
    }
    out[k] = 0;
}

static void eval_text(const PlayView *v, char number[16], char source[16])
{
    if (v->phase == PLAY_OVER && v->result) {
        bool white_won = (v->result == PLAY_RESULT_PLAYER) == (v->options.color != PLAY_BLACK);
        snprintf(number, 16, "%s", v->result == PLAY_RESULT_DRAW ? "1/2" : white_won ? "1-0" : "0-1");
        snprintf(source, 16, "RESULT");
        return;
    }
    if (v->eval_source == PLAY_EVAL_NONE) { snprintf(number, 16, "--"); source[0] = 0; return; }
    int cp = v->eval_cp, mate = 32000 - (cp < 0 ? -cp : cp);
    if (mate >= 0 && mate < 200) snprintf(number, 16, "%sM%d", cp < 0 ? "-" : "+", (mate + 1) / 2);
    else snprintf(number, 16, "%+.2f", cp / 100.0);
    if (v->eval_source == PLAY_EVAL_SEARCH) snprintf(source, 16, "SEARCH d%d", v->eval_depth);
    else snprintf(source, 16, "STATIC");
}

static void numbers(const PlayView *v, double now)
{
    const PlayLocal *l = play_local();
    char value[64];
    float x = 1292;
    bool game = v->phase >= PLAY_YOUR_TURN && v->phase <= PLAY_PUT_BACK;
    /* the player's clock */
    text(W.mono, "YOUR CLOCK", x, 180, 22, play_muted);
    if (v->held) text(W.mono, "HELD", 1488, 180, 22, play_gold);
    else if (l->resumed_for >= 0) {
        float fade = l->resumed_for < 2.4 ? 1 : (float)((3.0 - l->resumed_for) / 0.6);
        text(W.mono, "RESUMED", 1452, 180, 22, Fade(play_gold, fade < 0 ? 0 : fade));
    }
    if (v->timed) play_clock_text(v->phase == PLAY_SETUP || v->phase == PLAY_IDLE ? v->options.clock_minutes * 60.0 : v->clock, value, sizeof value);
    else snprintf(value, sizeof value, "NO CLOCK");
    bool running = v->phase == PLAY_YOUR_TURN && !v->held;
    text(W.mono, value, x, 206, 48, v->held && game ? play_gold : running ? play_mint : play_ink);
    /* the bot's time */
    text(W.mono, "THE BOT", x, 268, 22, play_muted);
    if (v->bot_elo > 0) {                             /* its ballpark Elo where it plays (play_bots.h) */
        snprintf(value, sizeof value, "EST. %d%s", v->bot_elo, v->bot_flags & PLAY_BOT_ELO_FLOOR ? "+" : "");
        text(W.mono, value, 1580 - MeasureTextEx(W.mono, value, 22, 0.5f).x, 268, 22, play_gold);
    }
    bool thinking = v->phase == PLAY_BOT_THINKING && !v->alert, untimed = v->bot_flags & PLAY_BOT_UNTIMED;
    if (thinking && untimed) snprintf(value, sizeof value, v->bot_elapsed < 99.95 ? "%.1f s" : "%.0f s", v->bot_elapsed);   /* counting up */
    else if (thinking) snprintf(value, sizeof value, "%.1f s", v->bot_left);
    else if (untimed) snprintf(value, sizeof value, "NO LIMIT");
    else snprintf(value, sizeof value, "%d s", v->options.bot_seconds);
    text(W.mono, value, x, 294, 48, thinking ? play_mint : untimed ? play_muted : play_ink);
    if (thinking && untimed) text(W.mono, "NO LIMIT", 1580 - MeasureTextEx(W.mono, "NO LIMIT", 22, 0.5f).x, 318, 22, play_muted);
    /* the evaluation */
    char number[16], source[16];
    eval_text(v, number, source);
    text(W.mono, "EVAL (WHITE +)", x, 356, 22, play_muted);
    text(W.mono, number, x, 382, 36, play_ink);
    text(W.mono, source, 1428, 396, 22, play_muted);
    /* the last move */
    text(W.mono, "LAST MOVE", x, 432, 22, play_muted);
    if (l->last_san[0]) snprintf(value, sizeof value, "%s %s", l->last_by_bot ? "bot" : "you", l->last_san);
    else snprintf(value, sizeof value, "--");
    text(W.mono, value, x, 458, 30, l->last_by_bot ? play_gold : play_ink);
    /* the bot's newest search */
    text(W.mono, "BOT'S SEARCH", x, 504, 22, play_muted);
    if (v->bot_depth > 0 || v->bot_working > 0) {
        snprintf(value, sizeof value, "depth %d of %d", v->bot_depth, v->bot_depth_cap);
        text(W.mono, value, x, 530, 22, play_ink);
        char count[32];
        grouped(v->bot_nodes, count, sizeof count);
        snprintf(value, sizeof value, "%s nodes", count);
        text(W.mono, value, x, 556, 22, play_ink);
        grouped((uint64_t)(v->bot_nps + 0.5), count, sizeof count);
        snprintf(value, sizeof value, "%s /s", count);
        text(W.mono, value, x, 582, 22, play_ink);
    } else text(W.mono, "none yet", x, 530, 22, play_muted);
    (void)now;
}

static void controls(const PlayView *v, Vector2 mouse)
{
    bool setup = v->phase == PLAY_SETUP || v->phase == PLAY_IDLE;
    char label[48];
    for (int i = 0; i < ACTIONS; i++) play_button(action_rect(i), action_label[i], 24, false, action_enabled(i, v), mouse);
    bool untimed = v->bot_flags & PLAY_BOT_UNTIMED;   /* a fixed-depth bot: no time limit */
    for (int r = 0; r < OPTION_ROWS; r++) {
        bool lit = v->setup_row && v->setup_row == row_dial[r];   /* the row the visitor's dial turns now */
        if (lit) DrawRectangle(834, row_y[r] + 12, 4, 28, play_mint);
        text(W.mono, r == ROW_THINK && untimed ? "NO TIME LIMIT" : row_label[r], 846, row_y[r] + 11, 22, lit ? play_mint : play_muted);
    }
    for (int i = 0; i < 2; i++)
        play_button(choice_rect(ROW_COLOR, i, 2), i ? "BLACK" : "WHITE", 22, v->options.color == (i ? PLAY_BLACK : PLAY_WHITE), setup, mouse);
    for (int i = 0; i < PLAY_CLOCK_STEPS; i++) {
        if (play_clock_steps[i]) snprintf(label, sizeof label, "%d", play_clock_steps[i]);
        else snprintf(label, sizeof label, "NONE");
        play_button(choice_rect(ROW_CLOCK, i, PLAY_CLOCK_STEPS), label, 22, v->options.clock_minutes == play_clock_steps[i], setup, mouse);
    }
    for (int i = 0; i < PLAY_THINK_STEPS; i++) {        /* greyed out, none chosen, for a bot with no time limit */
        snprintf(label, sizeof label, "%d", play_think_steps[i]);
        play_button(choice_rect(ROW_THINK, i, PLAY_THINK_STEPS), label, 22, !untimed && v->options.bot_seconds == play_think_steps[i],
                    !untimed, mouse);
    }
    play_button(step_left(ROW_BOT), "<", 22, false, true, mouse);
    play_button(step_middle(ROW_BOT), v->bot_function, 22, true, true, mouse);
    play_button(step_right(ROW_BOT), ">", 22, false, true, mouse);
    /* its depth limit (1 to 16 for every bot) and its ballpark Elo where it plays: a fixed-depth bot at
     * its depth, an iterative-deepening one at the depth it is expected to reach in its time on the Pi 5 */
    int rated = play_bot_rated_depth(v->options.bot, v->options.depth, v->options.bot_seconds);
    if (untimed || rated >= v->options.depth)
        snprintf(label, sizeof label, "%d   EST. %d%s", v->options.depth, v->bot_elo, v->bot_flags & PLAY_BOT_ELO_FLOOR ? "+" : "");
    else snprintf(label, sizeof label, "%d   EST. %d (d%d in %d s)", v->options.depth, v->bot_elo, rated, v->options.bot_seconds);
    play_button(step_left(ROW_DEPTH), "<", 22, false, v->options.depth > 1, mouse);
    play_button(step_middle(ROW_DEPTH), label, 22, true, true, mouse);
    play_button(step_right(ROW_DEPTH), ">", 22, false, v->options.depth < PLAY_DEPTH_MAX, mouse);
    /* what the bot's function sets up, in words (play_bots.c, from its own lines in search.c) */
    snprintf(label, sizeof label, "%d of %d: ", v->options.bot + 1, PLAY_BOT_COUNT);
    text(W.body, label, 840, 1060, 22, play_muted);
    text(W.body, play_bot(v->options.bot)->adds, 840 + MeasureTextEx(W.body, label, 22, 0.5f).x, 1060, 22, play_muted);
    /* the two boards */
    DrawCircle(848, 1108, 7, v->input_board ? play_led_green : play_led_red);
    text(W.body, v->input_board ? "Input board" : "Input board: off", 864, 1097, 22, play_ink);
    if (v->chessboard_online) snprintf(label, sizeof label, "Chessboard: %d squares read", v->squares_sensed);
    else snprintf(label, sizeof label, "Chessboard: off");
    DrawCircle(1130, 1108, 7, v->chessboard_online ? play_led_green : play_led_red);
    text(W.body, label, 1146, 1097, 22, play_ink);
}

void game_window_draw(Vector2 mouse)
{
    if (!W.open || !W.fonts) return;
    if (W.blocked) mouse = (Vector2){ -10000, -10000 };
    const PlayView *v = play_view();
    double now = GetTime();
    /* opaque over whatever the slide left (its alpha too); then everything with the canvas alpha kept */
    rlDrawRenderBatchActive();
    rlSetBlendMode(RL_BLEND_ALPHA);
    DrawRectangleRec(win, play_bg);
    rlDrawRenderBatchActive();
    rlSetBlendFactorsSeparate(RL_SRC_ALPHA, RL_ONE_MINUS_SRC_ALPHA, RL_ZERO, RL_ONE, RL_FUNC_ADD, RL_FUNC_ADD);
    rlSetBlendMode(RL_BLEND_CUSTOM_SEPARATE);
    DrawRectangleLinesEx(win, 2, play_line);
    /* the title bar: the game's state, BACK TO GAME, the close box */
    DrawRectangle(GAME_WINDOW_X + 2, GAME_WINDOW_Y + 2, GAME_WINDOW_W - 4, 62, play_band);
    DrawRectangle(GAME_WINDOW_X, 160, GAME_WINDOW_W, 2, play_line);
    text(W.mono, "GAME", 828, 115, 26, play_mint);
    char state[64];
    bool game = v->phase >= PLAY_YOUR_TURN && v->phase <= PLAY_PUT_BACK;
    if (game) snprintf(state, sizeof state, "You: %s   move %d", v->options.color == PLAY_BLACK ? "Black" : "White", v->move_count / 2 + 1);
    else snprintf(state, sizeof state, "%s", v->phase == PLAY_OVER ? "Game over" : "Set-up");
    text(W.body, state, 928, 115, 26, play_ink);
    if (play_local()->can_resume) play_button(back_box, "BACK TO GAME", 22, false, true, mouse);
    if (inside(mouse, close_box)) DrawRectangleRec(close_box, (Color){ 19, 42, 32, 255 });
    DrawLineEx((Vector2){ 1558, 118 }, (Vector2){ 1578, 138 }, 2, play_ink);
    DrawLineEx((Vector2){ 1578, 118 }, (Vector2){ 1558, 138 }, 2, play_ink);
    /* the board, the numbers, the words, the controls */
    play_diagram(v, 848, 180, 52, 3, 22);
    numbers(v, now);
    bool flash = v->alert && fmod(now * FLASH_HZ, 1.0) < 0.5;
    text(W.body, v->title, 840, 632, 40, v->alert ? (flash ? play_alarm : play_gold) : play_mint);
    play_wrapped(W.body, v->detail, 840, 682, 22, 720, play_ink, 740, false);
    controls(v, mouse);
    rlDrawRenderBatchActive();
    rlSetBlendMode(RL_BLEND_ALPHA);
}

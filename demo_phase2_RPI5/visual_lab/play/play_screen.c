/*
 * play_screen.c - the CRT side of the person-vs-bot game (V1). See play_screen.h.
 *
 * Everything is laid out for the primary's 1600 x 1200 picture in the show's
 * colours. The button rectangles below are shared by the drawing and the click
 * handling, so they always agree. The diagram mirrors the chessboard: a square
 * whose LED is lit is tinted red, green or (both) amber, and squares without an
 * RFID reader are dimmed. When the player plays Black it is drawn from Black's
 * side. The colours, text, buttons, wrapped words and the diagram are the parts in
 * play_parts.c, which the talk's GAME window draws with too; this file is the
 * screen's layout.
 */
#include "play_screen.h"
#include "play_parts.h"

#include <math.h>
#include <stdio.h>

/* Layout: the header's buttons, the diagram, the panel on the right. */
static const Rectangle new_game_button = { 1180, 28, 190, 42 }, undo_button = { 1390, 28, 174, 42 };
static const Rectangle start_button = { 980, 770, 280, 64 }, read_tags_button = { 1280, 770, 280, 64 };
#define BOARD_X 70
#define BOARD_Y 150
#define SQUARE 105
#define PANEL_X 980
#define PANEL_W 580

/* The new game options: a row of buttons each (the choices are play_parts.c's). */
static const int option_count[3] = { 2, PLAY_CLOCK_CHOICES, PLAY_THINK_CHOICES };
static const char *const option_label[3] = { "YOU PLAY", "YOUR CLOCK (MINUTES)", "THE BOT THINKS (SECONDS)" };

static Rectangle option_button(int row, int i)
{
    float gap = 10, w = (PANEL_W - gap * (option_count[row] - 1)) / option_count[row];
    return (Rectangle){ PANEL_X + i * (w + gap), 412 + row * 115, w, 52 };
}

static bool option_chosen(const PlayOptions *o, int row, int i)
{
    if (row == 0) return o->color == (i == 0 ? PLAY_WHITE : PLAY_BLACK);
    if (row == 1) return o->clock_minutes == play_clock_choices[i];
    return o->bot_seconds == play_think_choices[i];
}

static void option_text(int row, int i, char *out, size_t size)
{
    if (row == 0) snprintf(out, size, "%s", i == 0 ? "WHITE" : "BLACK");
    else if (row == 1) snprintf(out, size, play_clock_choices[i] ? "%d" : "NONE", play_clock_choices[i]);
    else snprintf(out, size, "%d", play_think_choices[i]);
}

/* The old screen's buttons: label size by the button's height (play_button's 0). */
static void button(Rectangle r, const char *label, bool chosen, bool enabled, Vector2 mouse)
{
    play_button(r, label, 0, chosen, enabled, mouse);
}

/* ---- the parts -------------------------------------------------------------------- */

static void header(const PlayView *v, int width, Vector2 mouse)
{
    DrawRectangle(0, 0, width, 96, play_band);
    DrawLine(32, 95, width - 32, 95, play_line);
    play_text(play_mono_font(), "ECE453 / CHESSBOT", 36, 14, 18, play_mint);
    char what[96] = "Play the bot";
    if (v->phase != PLAY_IDLE && v->phase != PLAY_SETUP) {
        char minutes[16];
        snprintf(minutes, sizeof minutes, v->options.clock_minutes ? "%d min" : "no clock", v->options.clock_minutes);
        snprintf(what, sizeof what, "You play %s  /  %s  /  the bot thinks %d s",
                 v->options.color == PLAY_WHITE ? "White" : "Black", minutes, v->options.bot_seconds);
    }
    play_text(play_body_font(), what, 35, 47, 30, play_ink);
    button(new_game_button, "NEW GAME", v->phase == PLAY_SETUP, true, mouse);
    button(undo_button, "UNDO", false, v->can_undo, mouse);
}

static void options(const PlayView *v, Vector2 mouse)
{
    for (int row = 0; row < 3; row++) {
        play_text(play_mono_font(), option_label[row], PANEL_X, 382 + row * 115, 18, play_muted);
        for (int i = 0; i < option_count[row]; i++) {
            char label[16];
            option_text(row, i, label, sizeof label);
            button(option_button(row, i), label, option_chosen(&v->options, row, i), true, mouse);
        }
    }
    button(start_button, "START", v->can_start, v->can_start, mouse);
    button(read_tags_button, "READ TAGS", false, v->chessboard_online, mouse);
    play_wrapped(play_body_font(), "Every piece is known by its tag, from the fixed table visual_lab/play/piece_tags.tsv, wherever "
                                   "it stands. READ TAGS reads all the tags on the board again.",
                 PANEL_X, 860, 20, PANEL_W, play_muted, 960, false);
}

static void clocks(const PlayView *v)
{
    Font mono = play_mono_font();
    char value[32];
    play_text(mono, "YOUR CLOCK", PANEL_X, 380, 18, play_muted);
    if (v->timed) play_clock_text(v->clock, value, sizeof value); else snprintf(value, sizeof value, "--:--");
    play_text(mono, value, PANEL_X, 408, 64, v->phase == PLAY_YOUR_TURN ? play_mint : play_ink);
    play_text(mono, "THE BOT", PANEL_X + 320, 380, 18, play_muted);
    if (v->phase == PLAY_BOT_THINKING) snprintf(value, sizeof value, "%.1f s", v->bot_left);
    else snprintf(value, sizeof value, "%d s", v->options.bot_seconds);
    play_text(mono, value, PANEL_X + 320, 408, 64, v->phase == PLAY_BOT_THINKING ? play_mint : play_ink);
}

static void hardware(const PlayView *v, int height)
{
    Font body = play_body_font();
    float y = height - 70;
    DrawCircle(PANEL_X + 8, (int)y + 12, 7, v->input_board ? play_led_green : play_led_red);
    play_text(body, v->input_board ? "Input board" : "Input board: no answer", PANEL_X + 24, y, 22, play_ink);
    DrawCircle(PANEL_X + 268, (int)y + 12, 7, v->chessboard_online ? play_led_green : play_led_red);
    char what[64];
    if (v->chessboard_online) snprintf(what, sizeof what, "Chessboard: %d squares read", v->squares_sensed);
    else snprintf(what, sizeof what, "Chessboard: no answer");
    play_text(body, what, PANEL_X + 284, y, 22, play_ink);
}

/* ---- the calls -------------------------------------------------------------------- */

void play_screen_init(Font body_font, Font mono_font)
{
    play_parts_init(body_font, mono_font);
}

void play_screen_draw(const PlayView *v, int width, int height, Vector2 mouse, double now)
{
    Font body = play_body_font();
    ClearBackground(play_bg);
    header(v, width, mouse);
    play_diagram(v, BOARD_X, BOARD_Y, SQUARE, 6, 22);
    bool flash_on = fmod(now * 2.5, 1.0) < 0.5;
    play_text(body, v->title, PANEL_X, 150, 52, v->alert ? (flash_on ? play_alarm : play_gold) : play_mint);
    play_wrapped(body, v->detail, PANEL_X, 222, 27, PANEL_W, play_ink, 360, false);
    if (v->phase == PLAY_SETUP) options(v, mouse);
    else if (v->phase != PLAY_IDLE) {
        clocks(v);
        play_text(play_mono_font(), "MOVES", PANEL_X, 520, 18, play_muted);
        play_wrapped(play_mono_font(), v->moves, PANEL_X, 550, 24, PANEL_W, play_ink, height - 100, true);
    }
    hardware(v, height);
    play_text(body, "GO is the input board's right-hand button.", BOARD_X, height - 70, 22, play_muted);
}

void play_screen_draw_bar(const PlayView *v, int width, int height, Vector2 mouse, double now)
{
    (void)now;
    Font mono = play_mono_font();
    DrawRectangle(0, 0, width, height, play_band);
    DrawLine(32, height - 1, width - 32, height - 1, play_line);
    play_text(mono, "BOT THINKING", 36, 14, 18, play_mint);
    char value[48];
    snprintf(value, sizeof value, "%.2f s", v->bot_left);
    play_text(mono, value, 35, 38, 46, play_mint);
    if (v->timed) {
        char clock[16];
        play_clock_text(v->clock, clock, sizeof clock);
        snprintf(value, sizeof value, "YOUR CLOCK %s", clock);
        play_text(mono, value, 420, 50, 28, play_ink);
    }
    button(new_game_button, "NEW GAME", false, true, mouse);
    button(undo_button, "UNDO", false, v->can_undo, mouse);
}

PlayClick play_screen_click(const PlayView *v, Vector2 mouse, PlayOptions *options)
{
    if (CheckCollisionPointRec(mouse, new_game_button)) return PLAY_CLICK_NEW_GAME;
    if (CheckCollisionPointRec(mouse, undo_button)) return PLAY_CLICK_UNDO;
    if (v->phase != PLAY_SETUP) return PLAY_CLICK_NONE;
    if (CheckCollisionPointRec(mouse, start_button)) return PLAY_CLICK_START;
    if (CheckCollisionPointRec(mouse, read_tags_button)) return PLAY_CLICK_READ_TAGS;
    for (int row = 0; row < 3; row++) {
        for (int i = 0; i < option_count[row]; i++) {
            if (!CheckCollisionPointRec(mouse, option_button(row, i))) continue;
            *options = v->options;
            if (row == 0) options->color = i == 0 ? PLAY_WHITE : PLAY_BLACK;
            if (row == 1) options->clock_minutes = play_clock_choices[i];
            if (row == 2) options->bot_seconds = play_think_choices[i];
            return PLAY_CLICK_OPTIONS;
        }
    }
    return PLAY_CLICK_NONE;
}

#ifndef UI_H
#define UI_H

#include "bot_worker.h"

// raylib.h must be included before this header; its WHITE/BLACK macros
// are undefined by the UI translation units in favor of chess's side IDs.
enum {
    TILE = 72, BOARD_X = 72, BOARD_Y = 148, BOARD_SIZE = 8 * TILE,
    PANEL_X = 684, PANEL_WIDTH = 516, WINDOW_WIDTH = 1240,
    WINDOW_HEIGHT = 824
};

extern const Color ui_background, ui_text, ui_accent, ui_muted, ui_warning;

typedef struct {
    int index, scroll;
    bool open;
} BotChoice;

// Input is separate from drawing so menu clicks cannot also move a piece.
bool ui_bot_menu_input(Rectangle rect, BotChoice *choice);
void ui_bot_menu(Rectangle rect, const BotChoice *choice);

bool ui_button(Rectangle rect, const char *label, bool enabled);
int ui_mouse_square(void);
void ui_board(const chess_state_t *state, int selected,
              chess_move_t last_move, bool has_last_move);
void ui_board_at(const chess_state_t *, Rectangle, chess_move_t, bool);
void ui_captures(const uint8_t *pieces, int count, int x, int y, int width);
const char *ui_score(int centipawns);
void ui_stats(const BotWorker *worker, int depth, bool failed);
void ui_evaluation(int centipawns);
Rectangle ui_promotion_button(int index);
void ui_promotion(const chess_state_t *state);
const char *ui_result(const chess_state_t *state);

#endif

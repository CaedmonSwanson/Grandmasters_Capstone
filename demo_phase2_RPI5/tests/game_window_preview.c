/* game_window_preview.c - the GAME window (visual_lab/play/game_window.c) drawn from real game states in
 * a hidden window, each state saved as a picture and checked (lane game-settings).
 *
 * The game runs as in the talk: play_game.c with the visitor's flow, against play_test.c's model of the
 * chessboard and the input board behind a pseudo-terminal (play_board.inc), and the window draws
 * play_view() as the talk does. The states: set-up on the start position with the visitor's dial on the
 * bot's row; a move waiting for GO; the bot thinking (no number of its search yet: none is made up here);
 * the bot's move to make; set-up after NEW GAME with BACK TO GAME offered; the game taken up again and
 * waiting for the board (GAME RESTORED). Checks: every pixel inside the window has alpha 255 (the canvas
 * reaches the CRT multiplied by its alpha), nothing is drawn outside it, every state is its own picture.
 *
 *   build/game_window_check [--captures DIR]   DIR gets game_window_<state>.png (1600 x 1200)
 * Run from the project folder (the fonts, the piece table): make check_game_window.
 */
#if defined(__APPLE__)
#define _DARWIN_C_SOURCE
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "../visual_lab/play/play_game.h"
#include "../visual_lab/play/play_rules.h"
#include "../visual_lab/play/play_position.h"
#include "../visual_lab/play/chessboard.h"
#include "../visual_lab/play/piece_tags.h"
#include "../visual_lab/board_io/board_link.h"
#include "../piece_tables.h"
#undef WHITE                     /* chess.h's sides; raylib's colours from here on (none of them is used here) */
#undef BLACK
#include "raylib.h"
#include "../visual_lab/play/game_window.h"
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static int sq(const char *name) { return (name[0] - 'a') + (name[1] - '1') * 8; }
static uint8_t start[64];

#include "play_board.inc"

enum { W = 1600, H = 1200, STATES = 8 };
static const char *const names[STATES] = { "setup_dial", "press_go", "bot_thinking", "bot_move", "back_to_game", "restored",
                                           "fixed_setup", "fixed_thinking" };

/* The window over a transparent canvas, read back top row first. */
static Image draw_window(RenderTexture2D target)
{
    BeginTextureMode(target);
    ClearBackground((Color){ 0, 0, 0, 0 });
    game_window_draw((Vector2){ -1000, -1000 });
    EndTextureMode();
    Image image = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&image);
    return image;
}

static uint64_t hash(const Color *p)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < (size_t)W * H; i++) { h ^= (uint64_t)p[i].r | (uint64_t)p[i].g << 8 | (uint64_t)p[i].b << 16; h *= 1099511628211ull; }
    return h;
}

static void heartbeat(void) { line("@HB 1000 42 0 0 3 10 0"); board_link_poll(now); }

int main(int argc, char **argv)
{
    const char *captures = argc > 2 && !strcmp(argv[1], "--captures") ? argv[2] : NULL;
    zobrist_init();
    static chess_state_t s;
    chess_init(&s);
    memcpy(start, s.board, 64);
    if (!open_port()) { printf("game_window_check: no pseudo-terminal\n"); return 1; }
    load_tags();
    init_piece_tables();

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN);
    InitWindow(64, 64, "game_window_check");
    Font body = LoadFontEx("visual_lab/assets/fonts/LiberationSans-Regular.ttf", 48, NULL, 0);
    Font mono = LoadFontEx("visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", 48, NULL, 0);
    SetTextureFilter(body.texture, TEXTURE_FILTER_BILINEAR);
    SetTextureFilter(mono.texture, TEXTURE_FILTER_BILINEAR);
    RenderTexture2D target = LoadRenderTexture(W, H);
    game_window_init(body, mono);
    game_window_set_open(true);

    /* the talk's game: the start position, the visitor's flow, set-up; the input board answers */
    begin(start);
    play_set_visitor(true);
    play_set_options((PlayOptions){ PLAY_WHITE, 10, 5, 1, 0 });
    come_online();
    settle(1);
    play_setup_quiet();
    settle(1.1);
    heartbeat();
    step(0.02);
    const PlayView *v = play_view();
    uint64_t hashes[STATES];
    for (int state = 0; state < STATES; state++) {
        switch (state) {
        case 0: CHECK(v->phase == PLAY_SETUP && v->setup_row == PLAY_ROW_BOT, "set-up, the dial on the bot's row"); break;
        case 1: press_go(); move_on_board("e2", "e4"); CHECK(v->phase == PLAY_YOUR_TURN && v->lamps == 2, "a move waits for GO"); break;
        case 2: press_go(); CHECK(v->phase == PLAY_BOT_THINKING, "the bot thinks"); break;
        case 3: {
            unsigned id = 0; char moves[4096]; int ms = 0;
            play_search_wanted(&id, moves, sizeof moves, &ms);
            play_search_done(id, "e7e5");
            step(0.02);
            CHECK(v->phase == PLAY_BOT_MOVE, "the bot's move to make");
            break;
        }
        case 4: move_on_board("e7", "e5"); play_new_game(); step(0.02);
            CHECK(v->phase == PLAY_SETUP && play_local()->can_resume, "NEW GAME: BACK TO GAME offered"); break;
        case 5: arrange(start); step(0.02); play_back_to_game(now); step(0.02); step(0.02);
            CHECK(v->phase == PLAY_PUT_BACK && play_local()->restored, "the game back, waiting for the board"); break;
        case 6: {   /* lane bots-depth: a fixed-depth bot has no time limit; its depth past the estimates' deepest */
            play_new_game();
            step(0.02);
            PlayOptions o = v->options;
            o.bot = 5;
            o.depth = 12;
            play_set_options(o);
            settle(1.1);
            CHECK(v->phase == PLAY_SETUP && v->bot_flags == (PLAY_BOT_UNTIMED | PLAY_BOT_ELO_FLOOR) && v->options.depth == 12 &&
                  v->options.bot_seconds == 5 && !strcmp(v->bot_function, "pc_tb_MVV_LVA"),
                  "set-up with pc_tb_MVV_LVA at depth 12: no time limit (its 5 s kept, unused), the estimate a floor");
            break;
        }
        case 7: press_go(); move_on_board("e2", "e4"); press_go(); settle(40);
            CHECK(v->phase == PLAY_BOT_THINKING && v->bot_left == 0 && v->bot_elapsed > 39.9 && strstr(v->detail, "no time limit"),
                  "pc_tb_MVV_LVA thinks 40 s, 8 times its old 5 s: no time limit, the seconds counting up (%.1f s)", v->bot_elapsed);
            break;
        }
        Image image = draw_window(target);
        const Color *p = image.data;
        int thin = 0, outside = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                bool in = x >= GAME_WINDOW_X && x < GAME_WINDOW_X + GAME_WINDOW_W && y >= GAME_WINDOW_Y && y < GAME_WINDOW_Y + GAME_WINDOW_H;
                uint8_t a = p[(size_t)y * W + x].a;
                if (in && a != 255) thin++;
                if (!in && a != 0) outside++;
            }
        CHECK(thin == 0, "%s: %d pixels inside the window are not opaque", names[state], thin);
        CHECK(outside == 0, "%s: %d pixels drawn outside the window", names[state], outside);
        hashes[state] = hash(p);
        for (int k = 0; k < state; k++) CHECK(hashes[k] != hashes[state], "%s looks exactly like %s", names[state], names[k]);
        if (captures) {
            char path[1024];
            snprintf(path, sizeof path, "%s/game_window_%s.png", captures, names[state]);
            CHECK(ExportImage(image, path), "%s: not saved", path);
        }
        UnloadImage(image);
    }
    UnloadRenderTexture(target);
    UnloadFont(body);
    UnloadFont(mono);
    CloseWindow();
    printf("game_window_check: %d checks, %d failures (%d states%s%s)\n", checks, failures, STATES, captures ? "; pictures in " : "",
           captures ? captures : "");
    return failures ? 1 : 0;
}

/* The PCB window's rules without a window (visual_lab/tree3d/pcb_view_logic.c), fed through the
 * real control board link (visual_lab/board_io/board_link.c) with the lines the input board
 * sends: the dial's first look only primes, detents both ways are counted once, a burst of
 * 30 detents in one frame loses none of the newest 24, other events are ignored, a link that
 * starts again is read from its start; pcb_wrap both ways; the slide table. make check_pcb_logic. */
#include "../visual_lab/tree3d/pcb_view_logic.h"
#include "../visual_lab/board_io/board_link.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                              printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now;
static void line(const char *text)
{
    char buffer[96];
    int n = snprintf(buffer, sizeof buffer, "%s\n", text);
    now += 0.01;
    board_link_feed(buffer, (size_t)n, now);
}

static void dial(void)
{
    board_link_reset();
    PcbDial d = { 0 };
    line("@HELLO ece453-ctl 1 F1 0");
    line("@DET 100 +1 1");
    CHECK(pcb_dial_steps(&d, board_link_state()) == 0, "the first look only primes (a detent before it is not replayed)");
    CHECK(pcb_dial_steps(&d, board_link_state()) == 0, "nothing new, nothing counted");
    line("@DET 200 +1 2");
    line("@DET 201 +1 3");
    CHECK(pcb_dial_steps(&d, board_link_state()) == 2, "two clockwise detents");
    line("@DET 300 -1 2");
    CHECK(pcb_dial_steps(&d, board_link_state()) == -1, "one detent back");
    line("@DET 400 +1 3");
    line("@DET 401 -1 2");
    line("@BTN 402 DIAL 1");
    line("@ENC 403 2");
    CHECK(pcb_dial_steps(&d, board_link_state()) == 0, "one up and one down cancel; a push and an edge are not detents");
    char text[48];
    for (int i = 0; i < 30; i++) {                 /* more lines in one frame than the 24 events kept */
        snprintf(text, sizeof text, "@DET %d +1 %d", 500 + i, 3 + i);
        line(text);
    }
    CHECK(pcb_dial_steps(&d, board_link_state()) == 24, "a burst: the newest 24 detents are counted");
    board_link_reset();                            /* the link starts again: sequence numbers from 1 */
    line("@HELLO ece453-ctl 1 F1 0");
    line("@DET 10 -1 0");
    line("@DET 11 -1 0");
    CHECK(pcb_dial_steps(&d, board_link_state()) == -2, "after a reset the new events are read from their start");
    CHECK(pcb_dial_steps(&d, board_link_state()) == 0, "and only once");
    PcbDial fresh = { 0 };
    LabBoardIO empty;
    memset(&empty, 0, sizeof empty);
    CHECK(pcb_dial_steps(&fresh, &empty) == 0 && fresh.primed, "no events: primed at 0");
    CHECK(pcb_dial_steps(NULL, &empty) == 0 && pcb_dial_steps(&fresh, NULL) == 0, "no dial or no board: 0");
}

static void wrap(void)
{
    CHECK(pcb_wrap(0, 5) == 0 && pcb_wrap(4, 5) == 4 && pcb_wrap(5, 5) == 0, "inside and one past the end");
    CHECK(pcb_wrap(-1, 5) == 4 && pcb_wrap(-6, 5) == 4 && pcb_wrap(12, 5) == 2, "both directions, more than a turn");
    CHECK(pcb_wrap(-1, 3) == 2, "one back from ALL on a two-layer board (ALL, L1, L2) is L2");
    CHECK(pcb_wrap(7, 0) == 0 && pcb_wrap(7, -2) == 0, "an empty list gives 0");
}

static void slides(void)
{
    static const struct { const char *slide, *board; } want[] = {
        { "rfid_board", "rfid" }, { "rfid_field", "rfid" }, { "rfid_smith", "rfid" }, { "rfid_bode", "rfid" },
        { "ctrl_scan", "chessboard" }, { "ctrl_board", "chessboard" }, { "input_live", "sensor" },
        { "power_board", "power" }, { "vga_adapter", "dac" },
    };
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        const char *got = pcb_board_for_slide(want[i].slide);
        CHECK(got && !strcmp(got, want[i].board), "%s shows %s (got %s)", want[i].slide, want[i].board, got ? got : "none");
    }
    CHECK(!pcb_board_for_slide("title") && !pcb_board_for_slide("sys_blocks") && !pcb_board_for_slide("bot_tt") &&
          !pcb_board_for_slide("rfid") && !pcb_board_for_slide(NULL), "other slides name no board");
}

int main(void)
{
    dial();
    wrap();
    slides();
    printf("pcb_logic_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

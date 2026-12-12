# game-run.lists.mk - what lane game-run adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). play_run.c runs the visitor's game
# inside the talk's frame loop (talk_game.c calls it); it is the program's only. make
# check_play_run drives it with the real search worker and no window; its test program is
# one the Pis' Linux can build too.
RENDER_SOURCES += visual_lab/play/play_run.c
CHECKS += check_play_run
LINUX_CHECK_TARGETS += build/play_run_test

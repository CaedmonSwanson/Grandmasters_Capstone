# game-run.rules.mk - lane game-run's own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_play_run   tests/play_run_test.c: the visitor's game as the talk runs it
#                         (visual_lab/play/play_run.c), against a model of the chessboard
#                         and the real search worker, no window: GO starts, a move and GO,
#                         the bot's numbers arriving while it thinks, its move, the two holds
#                         of the talk. About 10 s. It prints the longest frame call; the
#                         target is 1 ms, the bound here 10 ms (LAB_PLAY_RUN_STRICT=1: the
#                         target, for a quiet machine; LANES.md 1.1).
PLAY_RUN_TEST = $(sort tests/play_run_test.c visual_lab/play/play_run.c visual_lab/play/bot_search.c \
    visual_lab/live/live_io.c $(filter-out tests/play_test.c,$(PLAY_TEST_SOURCES)))
build/play_run_test: $(PLAY_RUN_TEST) tests/play_board.inc visual_lab/play/play_run.h visual_lab/play/play_game.h visual_lab/play/bot_search.h \
        visual_lab/play/play_rules.h visual_lab/play/chessboard.h visual_lab/play/play_bots.h visual_lab/live/live_data.h \
        visual_lab/board_io/board_link.h visual_lab/tree3d/presentation.h chess.h piece_tables.h bot_fight/rules.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(PLAY_RUN_TEST) -lm -lpthread -o $@
.PHONY: check_play_run
check_play_run: build/play_run_test build/live_game_worker
	./build/play_run_test
build/play_test: tests/play_board.inc          # (the chessboard model both tests include)

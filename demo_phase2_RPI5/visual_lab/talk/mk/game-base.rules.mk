# game-base.rules.mk - lane game-base's own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_bot_search   tests/bot_search_test.c: the visitor's game's search client
#                           (visual_lab/play/bot_search.c) against the real search worker, no
#                           window: each offered bot at a 1.5 s limit, the running count of
#                           progress.txt, a dropped search, an overrun (the worker frozen), the
#                           failures, and the worker's refusal of a bot that is not offered.
#                           About 12 s. It prints the longest time of each frame call; the target
#                           is 0.1 ms, the bound here 1 ms (LAB_BOT_SEARCH_STRICT=1: the target,
#                           for a quiet machine; LANES.md 1.1).
BOT_SEARCH_TEST = tests/bot_search_test.c visual_lab/play/bot_search.c visual_lab/play/play_bots.c \
    visual_lab/live/live_io.c chess.c bot_fight/rules.c
build/bot_search_test: $(BOT_SEARCH_TEST) visual_lab/play/bot_search.h visual_lab/play/play_bots.h \
        visual_lab/live/live_data.h visual_lab/tree3d/presentation.h chess.h bot_fight/rules.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(BOT_SEARCH_TEST) -lm -lpthread -o $@
.PHONY: check_bot_search
check_bot_search: build/bot_search_test build/live_game_worker
	./build/bot_search_test

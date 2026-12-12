# game-settings.rules.mk - lane game-settings' own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_game_window [ARGS="--captures DIR"]
#       tests/game_window_preview.c: the GAME window (visual_lab/play/game_window.c) drawn in a hidden
#       window from six real states of the game (set-up with the dial's row, a move waiting for GO, the
#       bot thinking, its move to make, BACK TO GAME, GAME RESTORED), played against the chessboard model
#       of the game's tests; every pixel inside the window opaque, nothing outside it, every state its own
#       picture. DIR receives game_window_<state>.png (1600 x 1200).
GAME_WINDOW_CHECK = $(sort tests/game_window_preview.c visual_lab/play/game_window.c visual_lab/play/play_parts.c pieces.c \
    $(filter-out tests/play_test.c,$(PLAY_TEST_SOURCES)))
build/game_window_check: $(GAME_WINDOW_CHECK) tests/play_board.inc visual_lab/play/game_window.h visual_lab/play/play_game.h \
        visual_lab/play/play_parts.h visual_lab/play/play_store.h pieces.h $(HEADERS) $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GAME_WINDOW_CHECK) $(RAYLIB) $(LDLIBS) -o $@
.PHONY: check_game_window
check_game_window: build/game_window_check
	LAB_HIDDEN_WINDOW=1 ./build/game_window_check $(ARGS)

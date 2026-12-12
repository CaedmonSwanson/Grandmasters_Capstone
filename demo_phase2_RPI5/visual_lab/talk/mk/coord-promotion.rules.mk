# coord-promotion.rules.mk - the coordinator's checks for the game's promotion and en passant fixes
# (2026-12-06, found by the soak test of the visitor's game). Read at the end of the Makefile.
#
#   make check_play_promotion   tests/play_promotion_test.c and tests/play_en_passant_test.c: the
#                               game across a pawn promotion (the board still reads the pawn's tag
#                               where the game has a queen, or the piece the visitor put down), the
#                               bot's under-promotion made with the pawn, and the bot's en passant
#                               (the taken pawn lights). The fake chessboard of tests/play_board.inc;
#                               no window, no worker; under a second.
PLAY_PROMOTION_BASE = $(filter-out tests/play_test.c,$(PLAY_TEST_SOURCES))
build/play_promotion_test: tests/play_promotion_test.c $(PLAY_PROMOTION_BASE) tests/play_board.inc visual_lab/play/play_game.h \
        visual_lab/play/play_rules.h visual_lab/play/chessboard.h chess.h piece_tables.h
	@mkdir -p build
	$(CC) -I. -Itests $(PLATFORM_DEFINES) $(CFLAGS) tests/play_promotion_test.c $(PLAY_PROMOTION_BASE) -lm -lpthread -o $@
build/play_en_passant_test: tests/play_en_passant_test.c $(PLAY_PROMOTION_BASE) tests/play_board.inc visual_lab/play/play_game.h \
        visual_lab/play/play_rules.h visual_lab/play/chessboard.h chess.h piece_tables.h
	@mkdir -p build
	$(CC) -I. -Itests $(PLATFORM_DEFINES) $(CFLAGS) tests/play_en_passant_test.c $(PLAY_PROMOTION_BASE) -lm -lpthread -o $@
.PHONY: check_play_promotion
check_play_promotion: build/play_promotion_test build/play_en_passant_test
	./build/play_promotion_test
	./build/play_en_passant_test

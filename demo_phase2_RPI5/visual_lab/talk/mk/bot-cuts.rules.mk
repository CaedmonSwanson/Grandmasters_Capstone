# bot-cuts.rules.mk - the cuts of the stored search, tested without a window (bot.md T1).
#
#   make check_bot_cuts [ARGS="SESSION_DIR ..."]
#        cuts the recorded fixture, the lane copy's own talk_session/ when it holds a stored search,
#        and every folder in ARGS, as the talk cuts them at start-up, and checks them against the
#        engine and the record (tests/bot_cuts_test.c); prints bot_cuts_print for each.
# Read at the end of the Makefile, when every list is complete.
BOT_CUTS_TEST_SOURCES = tests/bot_cuts_test.c visual_lab/talk/bot_cuts.c visual_lab/tree3d/inspect_position.c \
    visual_lab/live/live_io.c visual_lab/talk/talk_deck.c visual_lab/talk/talk_text.c chess.c search.c piece_tables.c bot_fight/rules.c
build/bot_cuts_test: $(BOT_CUTS_TEST_SOURCES) visual_lab/talk/bot_cuts.h visual_lab/tree3d/inspect_position.h \
        visual_lab/tree3d/live_view.c visual_lab/talk/talk_deck.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(BOT_CUTS_TEST_SOURCES) -lm -pthread -o $@
.PHONY: check_bot_cuts
check_bot_cuts: build/bot_cuts_test
	./build/bot_cuts_test $(if $(wildcard talk_session/turn-000000/state.bin),talk_session) $(ARGS)

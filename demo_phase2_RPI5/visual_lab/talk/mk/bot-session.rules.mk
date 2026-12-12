# bot-session.rules.mk - make talk_session: records the stored search on this machine (bot.md 2.3).
#
#   make talk_session [ARGS="--conf FILE --out DIR"]
#        runs build/live_game_worker on config/talk_session.conf's position into talk_session.new,
#        checks it, writes session.txt and puts it in place of talk_session/ (in .gitignore, never
#        deployed). A failure leaves the old folder. About 5 s on this Mac, about 20 s on the Pi 5.
# Read at the end of the Makefile, when every list is complete.
TALK_SESSION_SOURCES = tools/talk_session.c visual_lab/live/live_io.c bot_fight/rules.c chess.c
build/talk_session: $(TALK_SESSION_SOURCES) visual_lab/live/live_data.h bot_fight/rules.h chess.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(TALK_SESSION_SOURCES) -lm -o $@
.PHONY: talk_session
talk_session: build/talk_session build/live_game_worker
	./build/talk_session $(ARGS)

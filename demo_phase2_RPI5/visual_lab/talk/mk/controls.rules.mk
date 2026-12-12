# controls.rules.mk - lane controls' own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_talk_controls   tests/talk_controls_test.c: what every key and click on the main CRT
#                              means (CONTRACT.md 5.4), every rectangle of the GUI and the strip of
#                              ticks, against the real deck and the slide engine. No window: raylib's
#                              header is read for its key numbers, nothing of raylib is linked.
TALK_CONTROLS_TEST = tests/talk_controls_test.c visual_lab/talk/talk_controls.c visual_lab/talk/talk_deck.c \
    visual_lab/talk/talk_engine.c visual_lab/talk/talk_text.c
build/talk_controls_test: $(TALK_CONTROLS_TEST) $(wildcard visual_lab/talk/*.h)
	@mkdir -p build
	$(CC) -I. -I$(RAYLIB_DIR) $(PLATFORM_DEFINES) $(CFLAGS) $(TALK_CONTROLS_TEST) -lm -o $@
.PHONY: check_talk_controls
check_talk_controls: build/talk_controls_test
	./build/talk_controls_test

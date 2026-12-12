# eng-trace.rules.mk - make check_engine: the mirror of the two legality tests against the engine
# over the corpus, the storyboard's numbers, the quoted lines of chess.c and chess.h
# (tests/engine_test.c; engine.md test E1). No window. Read at the end of the Makefile.
ENGINE_TEST_SOURCES = tests/engine_test.c visual_lab/talk/engine_trace.c visual_lab/talk/engine_story.c \
    chess.c bot_fight/rules.c
build/engine_test: $(ENGINE_TEST_SOURCES) visual_lab/talk/engine_trace.h visual_lab/talk/engine_story.h $(ENGINE_HEADERS)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(ENGINE_TEST_SOURCES) -lm -o $@
.PHONY: check_engine
check_engine: build/engine_test
	./build/engine_test

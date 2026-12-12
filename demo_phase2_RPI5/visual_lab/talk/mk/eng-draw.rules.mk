# eng-draw.rules.mk - the test of what the two engine pages share (tests/engine_draw_preview.c), in a
# hidden window, this Mac only.
#
#   make check_engine_draw [ARGS="--captures DIR"]   the digit face at 168 px, the code strip of chess.c
#        741-762 whole at 22 px, the origin line with this machine's file and another's; ARGS keeps the
#        sheet as DIR/engine_draw_sheet.png
# Read at the end of the Makefile, when every list is complete.
ENGINE_DRAW_TEST_SOURCES = tests/engine_draw_preview.c visual_lab/talk/pages/engine_draw.c visual_lab/talk/talk_kit.c \
    visual_lab/talk/engine_results.c visual_lab/talk/engine_story.c visual_lab/talk/engine_trace.c visual_lab/quality.c pieces.c \
    chess.c bot_fight/rules.c
build/engine_draw_preview: $(ENGINE_DRAW_TEST_SOURCES) $(HEADERS) $(ENGINE_HEADERS) pieces.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(ENGINE_DRAW_TEST_SOURCES) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
.PHONY: check_engine_draw
check_engine_draw: build/engine_draw_preview
	./build/engine_draw_preview $(ARGS)

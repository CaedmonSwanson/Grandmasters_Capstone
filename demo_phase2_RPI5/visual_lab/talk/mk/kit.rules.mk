# kit.rules.mk - the drawing kit's test (tests/talk_kit_preview.c), in hidden windows, this Mac only.
#
#   make check_talk_kit [ARGS="--captures DIR"] [OUT=DIR]
#        the kit's checks twice: built against the Pi 3B+ project's raylib (OpenGL 2.1, as that Pi
#        draws) and against this project's (OpenGL 3.3, as the Pi 5); the second run compares its
#        held kit sheet with the first's, byte for byte. ARGS="--captures DIR" keeps the 3.3 pictures.
#   make check_talk_kit_page [OUT=DIR]
#        the kit_sheet page as phase2_primary draws it (hidden, --single, the environment of
#        CONTRACT.md 10.3), its page band compared with the test's sheet. Not in make check: a later
#        loop change (a dissolve at entry) may legitimately change that capture.
# Read at the end of the Makefile, when every list is complete.
KIT_TEST_SOURCES = tests/talk_kit_preview.c visual_lab/talk/talk_kit.c visual_lab/talk/pages/page_kit_sheet.c \
    visual_lab/talk/talk_text.c visual_lab/quality.c pieces.c
KIT_RAYLIB21_DIR = ../demo_phase2_RPI3B/vendor/raylib/src
KIT_RAYLIB21 = $(KIT_RAYLIB21_DIR)/libraylib.a
KIT_OUT = $(or $(OUT),build/captures/talk_kit)
build/talk_kit_preview: $(KIT_TEST_SOURCES) $(HEADERS) pieces.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(KIT_TEST_SOURCES) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
build/talk_kit_preview21: $(KIT_TEST_SOURCES) $(HEADERS) pieces.h $(KIT_RAYLIB21)
	@mkdir -p build
	$(CC) -I$(KIT_RAYLIB21_DIR) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(KIT_TEST_SOURCES) $(KIT_RAYLIB21) \
	    $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
$(KIT_RAYLIB21):
	$(MAKE) -C ../demo_phase2_RPI3B deps
.PHONY: check_talk_kit check_talk_kit_page
check_talk_kit: build/talk_kit_preview build/talk_kit_preview21
	@mkdir -p $(KIT_OUT)/gl21
	./build/talk_kit_preview21 --captures $(KIT_OUT)/gl21
	./build/talk_kit_preview --expect-same $(KIT_OUT)/gl21/kit_sheet.png $(ARGS)
KIT_RUN = $(abspath $(KIT_OUT))/run
KIT_FONT = visual_lab/assets/fonts/LiberationSans-Regular.ttf
check_talk_kit_page: build/phase2_primary build/talk_kit_preview
	@mkdir -p $(KIT_RUN)/cfg $(KIT_RUN)/state $(KIT_RUN)/live
	LAB_HIDDEN_WINDOW=1 LAB_DISPLAY_CONFIG_DIR=$(KIT_RUN)/cfg LAB_STATS_FILE=off LAB_BOARD_PORT=none \
	    LAB_TALK_STATE_DIR=$(KIT_RUN)/state LAB_TALK_CAPTURE=$(KIT_RUN) LAB_TREE_CONF=$(KIT_RUN)/cfg/tree.conf \
	    LAB_LIVE_DIR=$(KIT_RUN)/live LAB_FONT_BODY=$(KIT_FONT) LAB_TALK_DECK_ALL=1 \
	    ./build/phase2_primary --talk --single --talk-fresh --talk-slide kit_sheet --talk-at 4 --capture $(KIT_OUT)/kit_sheet_page.png
	LAB_FONT_BODY=$(KIT_FONT) ./build/talk_kit_preview --page $(KIT_OUT)/kit_sheet_page.png

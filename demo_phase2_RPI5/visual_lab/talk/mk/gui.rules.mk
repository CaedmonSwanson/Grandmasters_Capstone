# gui.rules.mk - the talk GUI's test (tests/talk_gui_preview.c), in a hidden window, this Mac only.
#
#   make check_talk_gui [ARGS="--captures DIR"]
#        the header, the footer, the cards and the loading card drawn into a 1600 x 1200 canvas as
#        the talk's loop draws them, from slide engines built by hand in every state: each button's
#        colours for its state, the 2ND switch's four states, every state twice byte-identical, the
#        canvas alpha 255, the label widths, the motion, the keys and clicks through raylib's own
#        automation events, AUTO's hint, NEW GAME's question, the quit card under systemd, the loading
#        card, the cost of a frame. The floating slides are drawn over a real SYSTEM picture, the old
#        show's at T = 127 from the reference pictures, when that file is there. The body face is
#        Liberation Sans, as on the Pis. ARGS="--captures DIR" keeps every picture there.
# Read at the end of the Makefile, when every list is complete.
GUI_TEST_SOURCES = tests/talk_gui_preview.c visual_lab/talk/talk_gui.c visual_lab/talk/talk_kit.c \
    visual_lab/talk/talk_controls.c visual_lab/talk/talk_engine.c visual_lab/talk/talk_deck.c \
    visual_lab/talk/talk_text.c visual_lab/tree3d/curves_ui.c visual_lab/output_map.c visual_lab/test_patterns.c \
    visual_lab/quality.c pieces.c
GUI_BACKDROP ?= ../../talk-ref-shots/run1/ref_127.png
build/talk_gui_preview: $(GUI_TEST_SOURCES) $(HEADERS) pieces.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(GUI_TEST_SOURCES) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
.PHONY: check_talk_gui
check_talk_gui: build/talk_gui_preview
	LAB_FONT_BODY=visual_lab/assets/fonts/LiberationSans-Regular.ttf ./build/talk_gui_preview \
	    $(if $(wildcard $(GUI_BACKDROP)),--backdrop $(GUI_BACKDROP)) $(ARGS)

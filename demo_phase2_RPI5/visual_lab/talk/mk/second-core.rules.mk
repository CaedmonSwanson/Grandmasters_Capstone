# second-core.rules.mk - lane second-core's targets: the second display's view selector, its
# companions and the tools that draw them (second.md 2.3, 2.5, section 4; platform.md 2.3.4, 2.4).
#
#   make check_second_view   the view selector against second.md 2.3's table: all 1,024
#                            combinations of its inputs, no window
#   make check_rpi3b         the Pi 3B+ project built here for OpenGL 2.1; its companion preview
#                            draws every companion at t 0, 5 and 3600 and checks them; then the
#                            Pi 3B+ project's own render checks (hidden windows)
#   make check_companions    the deck's companions are all in the build; every companion drawn and
#                            checked, with the header's paused line; the test card from the
#                            OpenGL 2.1 and 3.3 builds, byte for byte (hidden windows)
#   build/companion_preview  OUT_DIR NAME|all [--times 0,5,3600] [--rate R] [--slide ID] [--held]
#                            [--bench N]: a companion as PNG files, or timed (this project's build:
#                            OpenGL 3.3, the deck linked in; tools/companion_preview.c says more)
#   build/talk_sheet         OUT.png "TITLE" IN.png ...: pictures on one contact sheet, no window
# OUT=DIR keeps the pictures under DIR (default build/captures). The tools take the Pis' body
# font here (LAB_FONT_BODY), so the pictures are the CRTs' own.
SECOND_VIEW_TEST = tests/second_view_test.c visual_lab/tree3d/second_view.c
build/second_view_test: $(SECOND_VIEW_TEST) visual_lab/tree3d/second_view.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SECOND_VIEW_TEST) -o $@

# Every object of the second display program but its main(), and the deck for --check-deck (once:
# the second display has the deck too since lane takeover-toggle, and an object linked twice fails).
COMPANION_PREVIEW_OBJECTS = $(sort $(filter-out build/obj/visual_lab/tree3d/secondary_main.o,$(SECONDARY_OBJECTS)) \
    $(PLATFORM_OBJECTS) build/obj/visual_lab/talk/talk_deck.o)
build/companion_preview: tools/companion_preview.c $(COMPANION_PREVIEW_OBJECTS) $(HEADERS) $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -DCOMPANION_PREVIEW_DECK tools/companion_preview.c $(COMPANION_PREVIEW_OBJECTS) $(RAYLIB) $(LDLIBS) -o $@
build/talk_sheet: tools/talk_sheet.c build/obj/visual_lab/link/lab_paths.o $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) tools/talk_sheet.c build/obj/visual_lab/link/lab_paths.o $(RAYLIB) $(LDLIBS) -o $@

P3_PROJECT = ../demo_phase2_RPI3B
COMPANION_RUN = LAB_HIDDEN_WINDOW=1 LAB_FONT_BODY=visual_lab/assets/fonts/LiberationSans-Regular.ttf
COMPANION_OUT = $(abspath $(or $(OUT),build/captures))
TESTCARD_SHOTS = testcard_t0000.00 testcard_t0000.25 testcard_t0002.50 testcard_t3600.00 testcard_paused_t0002.50
.PHONY: check_second_view check_rpi3b check_companions rpi3b_build
check_second_view: build/second_view_test
	./build/second_view_test
# The Pi 3B+ project, in step and built, once for both checks below (make -j runs it once).
rpi3b_build:
	$(PYTHON) tools/sync_rpi3b.py --check
	$(MAKE) -C $(P3_PROJECT) --no-print-directory all build/companion_preview
check_rpi3b: rpi3b_build
	$(COMPANION_RUN) $(P3_PROJECT)/build/companion_preview $(COMPANION_OUT)/rpi3b all --times 0,5,3600
	$(COMPANION_RUN) $(P3_PROJECT)/build/companion_preview --check
	$(MAKE) -C $(P3_PROJECT) --no-print-directory check_render ARGS="$(ARGS)"
check_companions: build/companion_preview rpi3b_build
	./build/companion_preview --check-deck
	$(COMPANION_RUN) ./build/companion_preview --check
	@rm -rf $(COMPANION_OUT)/gl21 $(COMPANION_OUT)/gl33
	$(COMPANION_RUN) ./build/companion_preview $(COMPANION_OUT)/gl33 testcard --times 0,0.25,2.5,3600
	$(COMPANION_RUN) ./build/companion_preview $(COMPANION_OUT)/gl33 testcard --times 2.5 --held
	$(COMPANION_RUN) $(P3_PROJECT)/build/companion_preview $(COMPANION_OUT)/gl21 testcard --times 0,0.25,2.5,3600
	$(COMPANION_RUN) $(P3_PROJECT)/build/companion_preview $(COMPANION_OUT)/gl21 testcard --times 2.5 --held
	@for shot in $(TESTCARD_SHOTS); do \
	    if cmp -s $(COMPANION_OUT)/gl21/$$shot.png $(COMPANION_OUT)/gl33/$$shot.png; then echo "$$shot: OpenGL 2.1 and 3.3 byte-identical"; \
	    else echo "$$shot: OpenGL 2.1 and 3.3 DIFFER"; exit 1; fi; done

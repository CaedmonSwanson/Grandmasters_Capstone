# pcb-view.rules.mk - the PCB window's tests (pcb.md section 4). Read at the end of the Makefile.
#
#   make check_pcb_logic   tests/pcb_logic_test.c: the dial's detents through the real board link,
#                          pcb_wrap, the slide table (no raylib, no window)
#   make check_pcb_view [ARGS="--captures DIR"]
#                          tests/pcb_view_test.c: the whole window in a hidden 1600 x 1200 canvas on boards
#                          it loads itself (T3): every board on every tab and view draws, each picture
#                          differs from the others, the same state twice gives the same picture, alpha 255,
#                          the script words and the state line, the dial. ARGS="--captures DIR" keeps them.
.PHONY: check_pcb_logic check_pcb_view
build/pcb_logic_test: tests/pcb_logic_test.c visual_lab/tree3d/pcb_view_logic.c visual_lab/tree3d/pcb_view_logic.h \
    visual_lab/board_io/board_link.c visual_lab/board_io/board_link.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/pcb_logic_test.c visual_lab/tree3d/pcb_view_logic.c \
	    visual_lab/board_io/board_link.c -o $@
check_pcb_logic: build/pcb_logic_test
	./build/pcb_logic_test
PCB_VIEW_TEST_SOURCES = tests/pcb_view_test.c visual_lab/tree3d/pcb_view.c visual_lab/tree3d/pcb_view_logic.c \
    visual_lab/pcb/render.c visual_lab/pcb/data.c visual_lab/pcb/bom.c visual_lab/schematic/schematic.c visual_lab/quality.c
build/pcb_view_test: $(PCB_VIEW_TEST_SOURCES) $(HEADERS) $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PCB_VIEW_TEST_SOURCES) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
check_pcb_view: build/pcb_view_test
	./build/pcb_view_test $(ARGS)

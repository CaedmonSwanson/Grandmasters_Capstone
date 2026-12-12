# player.rules.mk - lane player's own target: the player's view checked in a hidden window.
#
#   make check_secondary_player [ARGS="--captures DIR"]
#       visual_lab/tree3d/tests/secondary_player_test.c: the view's arithmetic, 24 scenes drawn and
#       checked pixel by pixel (cost, 18 px text, LEDs, orientation, nothing invented, alpha, motion,
#       the redraw rule), and the search board view on the shared piece atlas. OpenGL 3.3 on this
#       Mac; the Pi 3B+ project builds the same test for OpenGL 2.1 (make -C ../demo_phase2_RPI3B
#       check_render, player.p3.mk). DIR receives player_<scene>.png as the CRT shows them.
# Read at the end of the Makefile, when every list is complete.
PLAYER_CHECK = visual_lab/tree3d/tests/secondary_player_test.c visual_lab/tree3d/secondary_player.c \
    visual_lab/tree3d/piece_atlas.c visual_lab/tree3d/secondary_board.c visual_lab/tree3d/acquisition_model.c \
    visual_lab/tree3d/rfid_model.c visual_lab/quality.c pieces.c
build/secondary_player_check: $(PLAYER_CHECK) $(HEADERS) pieces.h $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PLAYER_CHECK) $(RAYLIB) $(LDLIBS) -o $@
.PHONY: check_secondary_player
check_secondary_player: build/secondary_player_check
	LAB_HIDDEN_WINDOW=1 ./build/secondary_player_check $(ARGS)

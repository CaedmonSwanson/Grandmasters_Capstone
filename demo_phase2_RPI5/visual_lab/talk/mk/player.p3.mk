# player.p3.mk - lane player: the player's view test, built by the Pi 3B+ project for OpenGL 2.1.
#
# Written in ../demo_phase2_RPI5/visual_lab/talk/mk and copied here by tools/sync_rpi3b.py there.
# It is the Pi 5 project's check_secondary_player (player.rules.mk) on this project's raylib, which
# is built for the Pi 3B+'s OpenGL 2.1, so the pictures are the ones its CRT gets. This Mac only:
#   make check_render ARGS="--captures DIR"    (hidden window; DIR receives player_<scene>.png)
PLAYER_CHECK = visual_lab/tree3d/tests/secondary_player_test.c visual_lab/tree3d/secondary_player.c \
    visual_lab/tree3d/piece_atlas.c visual_lab/tree3d/secondary_board.c visual_lab/tree3d/acquisition_model.c \
    visual_lab/tree3d/rfid_model.c visual_lab/quality.c pieces.c
build/secondary_player_check: $(PLAYER_CHECK) $(HEADERS) $(RAYLIB) $(MAC_VIDEO)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PLAYER_CHECK) $(RAYLIB) $(LDLIBS) -o $@
.PHONY: check_secondary_player
check_secondary_player: build/secondary_player_check
	LAB_HIDDEN_WINDOW=1 ./build/secondary_player_check $(ARGS)
P3_RENDER_CHECKS += check_secondary_player

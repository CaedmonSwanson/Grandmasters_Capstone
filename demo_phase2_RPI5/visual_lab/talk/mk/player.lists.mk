# player.lists.mk - lane player: the visitor's game on the second display (second.md 2.4, 2.6).
#
# secondary_player.c draws the player's view on the Pi 3B+. piece_atlas.c paints the chess pieces
# once into a texture for that view and for the search board (secondary_board.c), and on the Pi 5
# for the bot pages (bot.md 2.5), so both programs compile it. The headers and the render test go
# to the Pi 3B+ project too, which builds the same test for OpenGL 2.1 (player.p3.mk).
# Read by the Makefile before any rule (only "+=" here, CONTRACT.md 4.3).
SECONDARY_RENDER += visual_lab/tree3d/secondary_player.c visual_lab/tree3d/piece_atlas.c
RENDER_SOURCES += visual_lab/tree3d/piece_atlas.c
RPI3B_SHARED += visual_lab/tree3d/secondary_player.h visual_lab/tree3d/piece_atlas.h \
    visual_lab/tree3d/tests/secondary_player_test.c
CHECKS_MAC += check_secondary_player

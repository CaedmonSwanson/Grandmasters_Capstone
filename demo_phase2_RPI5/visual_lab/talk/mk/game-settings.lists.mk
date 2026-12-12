# game-settings.lists.mk - what lane game-settings adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). play_store.c writes the visitor's game
# to disk and reads it back at start (the talk's game survives a restart); the program links it,
# and the game's tests (make check_play, check_play_run) write and read it back.
RENDER_SOURCES += visual_lab/play/play_store.c
PLAY_TEST_SOURCES += visual_lab/play/play_store.c
CHECKS_MAC += check_game_window

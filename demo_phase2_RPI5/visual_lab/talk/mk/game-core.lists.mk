# game-core.lists.mk - what the game-core lanes add to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The player view's static evaluation
# is the engine's own piece_table_eval (piece_tables.c, read only, never edited), so the
# game's test (make check_play) links that file too; the program already does.
PLAY_TEST_SOURCES += piece_tables.c

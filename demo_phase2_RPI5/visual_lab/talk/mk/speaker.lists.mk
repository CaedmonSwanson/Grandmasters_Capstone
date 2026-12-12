# speaker.lists.mk - what lane speaker adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). visual_lab/board_io/speaker.c beeps on
# the team's speaker when a game starts and ends: the primary's only, beside the board link.
# play_game.c calls it, so the game's tests link it too.
BOARD_SOURCES += visual_lab/board_io/speaker.c
PLAY_TEST_SOURCES += visual_lab/board_io/speaker.c
CHECKS += check_speaker
LINUX_CHECK_TARGETS += build/speaker_test build/speaker_try

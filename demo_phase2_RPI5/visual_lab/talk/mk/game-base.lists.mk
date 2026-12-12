# game-base.lists.mk - what lane game-base adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The bots a visitor can play
# (play_bots.c) are linked into the program, the search worker (which refuses any other bot)
# and the game's test; the search client (bot_search.c) into the program. The play screen's
# parts (play_parts.c) are drawn by both programs: the Pi 3B+ still builds the old play
# screen, so the file and its header go to that project too (tools/sync_rpi3b.py).
# make check_bot_search runs the client against the real worker, no window; its test
# program is one the Pis' Linux can build too.
RENDER_SOURCES += visual_lab/play/play_bots.c visual_lab/play/bot_search.c visual_lab/play/play_parts.c
SECONDARY_RENDER += visual_lab/play/play_parts.c
WORKER_PLAIN += visual_lab/play/play_bots.c
WORKER_HEADERS += visual_lab/play/play_bots.h
PLAY_TEST_SOURCES += visual_lab/play/play_bots.c
RPI3B_SHARED += visual_lab/play/play_parts.h
CHECKS += check_bot_search
LINUX_CHECK_TARGETS += build/bot_search_test

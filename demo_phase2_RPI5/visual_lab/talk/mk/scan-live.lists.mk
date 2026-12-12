# scan-live.lists.mk - what lane scan-live adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The live chessboard in the talk's chessboard
# scenes (visual_lab/talk/live_board.c): the main program's pages call it; the second display gets
# the board it puts into the snapshot over the link.
RENDER_SOURCES += visual_lab/talk/live_board.c
CHECKS += check_scan_live

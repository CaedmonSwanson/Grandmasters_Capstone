# code.lists.mk - what the SOURCE CODE window adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). code_view.c is already in the primary's sources
# (Makefile); its pure model joins it here. The window is the Pi 5's alone: nothing goes to the Pi 3B+
# project. Its test, check_code_view, runs on every machine (no window).
RENDER_SOURCES += visual_lab/tree3d/code_view_model.c

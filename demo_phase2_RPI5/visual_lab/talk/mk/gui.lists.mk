# gui.lists.mk - what lane gui adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). talk_gui.c is already compiled into the primary
# by foundation.lists.mk, and curves_ui.c by the Makefile's own list; the GUI is the Pi 5's alone, so
# nothing goes to the Pi 3B+ project. This lane adds its test, which draws in a hidden window and so
# runs on this Mac only.
CHECKS_MAC += check_talk_gui

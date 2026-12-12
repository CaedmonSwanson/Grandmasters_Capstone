# hw-captions.lists.mk - what lane hw-captions adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The caption pieces of the hardware window
# slides (visual_lab/talk/hw_captions.c) are drawn by the overlay pages of the main program only;
# the pages themselves are found by the pages wildcard, and the second display draws none of it.
RENDER_SOURCES += visual_lab/talk/hw_captions.c

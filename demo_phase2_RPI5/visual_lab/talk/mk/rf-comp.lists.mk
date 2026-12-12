# rf-comp.lists.mk - what lane rf-comp adds to the build's lists (CONTRACT.md 4.3; rf.md 2.7).
#
# Read before any rule (only "+=" here). The two RF companions (found by the companions wildcard)
# draw the matching network's schematic on the second display, so its drawing file is compiled into
# the second display's program and its header goes to the Pi 3B+ project. The data file's reader is
# lane rf-data's (rf-data.lists.mk) and is not listed again.
SECONDARY_RENDER += visual_lab/rf/rf_schematic.c
RPI3B_SHARED += visual_lab/rf/rf_schematic.h

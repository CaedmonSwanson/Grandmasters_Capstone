# kit.lists.mk - what lane kit adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). talk_kit.c itself is in the foundation's lists (both
# programs compile it) and the kit_sheet page is found by the pages wildcard. The kit's counters
# header goes to the Pi 3B+ project, whose copy of talk_kit.c includes it. The kit's test runs in
# a hidden window, so on this Mac only.
CHECKS_MAC += check_talk_kit
RPI3B_SHARED += visual_lab/talk/talk_kit_stats.h

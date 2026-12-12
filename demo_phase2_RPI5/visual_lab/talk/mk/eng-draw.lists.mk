# eng-draw.lists.mk - what lane eng-draw adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). engine_draw.c is in visual_lab/talk/pages, which the build
# compiles by itself; its test runs in a hidden window, so on this Mac only.
CHECKS_MAC += check_engine_draw

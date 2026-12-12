# rf-smith.lists.mk - what lane rf-smith adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The RF pages' shared drawing pieces (fonts with the
# engineering signs, glow curves, the claim strip) run on the main display only; the two pages
# themselves are found by the pages wildcard.
RENDER_SOURCES += visual_lab/rf/rf_draw.c

# plat-mode.lists.mk - what lane plat-mode adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The Pi 5 shows the talk, the earlier
# show or the earlier play mode (platform/phase2_mode.py, chosen with make talk / make show /
# make play or display.ini). make check_mode tests that choice without a window. The launcher,
# which both Pis share, imports the module, so the Pi 3B+ project gets a copy of it too
# (tools/sync_rpi3b.py).
CHECKS += check_mode
RPI3B_SHARED += platform/phase2_mode.py

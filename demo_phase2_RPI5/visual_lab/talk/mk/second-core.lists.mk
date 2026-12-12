# second-core.lists.mk - what lane second-core adds to the build's lists (CONTRACT.md 4.3).
#
# The second display's view selector (visual_lab/tree3d/second_view.c, pure C) is compiled into
# the second display program of both projects; its header and the companion preview tool's
# source go to the Pi 3B+ project too, which builds the tool with its own rule (OpenGL 2.1).
# The selector's table test runs everywhere; the companion checks draw in hidden windows, so
# they run on this Mac only. The Linux check compiles the test and the two tools as well.
SECONDARY_RENDER += visual_lab/tree3d/second_view.c
RPI3B_SHARED += visual_lab/tree3d/second_view.h tools/companion_preview.c
CHECKS += check_second_view
CHECKS_MAC += check_rpi3b check_companions
LINUX_CHECK_TARGETS += build/second_view_test build/companion_preview build/talk_sheet

# pcb-view.lists.mk - what the PCB window's lanes add to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). pcb_view.c and pcb_view_boards.c are already
# compiled into the primary by foundation.lists.mk; the window's pure rules (pcb_view_logic.c: the dial,
# wrapping, the slide's board) go in here. The window is the Pi 5's alone, so nothing goes to the Pi 3B+
# project. Its tests: check_pcb_logic (no window, every machine) and check_pcb_view (a hidden window,
# this Mac only).
RENDER_SOURCES += visual_lab/tree3d/pcb_view_logic.c
CHECKS += check_pcb_logic
CHECKS_MAC += check_pcb_view
LINUX_CHECK_TARGETS += build/pcb_logic_test

# second-warm.lists.mk - what lane second-warm adds to the build's lists (CONTRACT.md 4.3).
#
# The lane fits the second display program (visual_lab/tree3d/secondary_main.c, secondary_rfid.c,
# secondary_system.c, all compiled already) to the Pi 3B+: the warm-up at start, the RFID view that keeps
# the Pi 5's last field section while a slide holds, the power screen's banner behind its knob, the idle
# skip of the visitor's view and the scope's adapter board. The hold's rule is pure and has a test that
# runs everywhere, the Pi 3B+ project's make check too (second-warm.p3.mk), and on the Pis through the Linux
# check; the pair check runs the Pi 3B+ program in hidden windows, so on this Mac only.
# Read by the Makefile before any rule (only "+=" here).
RPI3B_SHARED += tests/rfid_hold_test.c
CHECKS += check_rfid_hold
CHECKS_MAC += check_second_warm
LINUX_CHECK_TARGETS += build/rfid_hold_test

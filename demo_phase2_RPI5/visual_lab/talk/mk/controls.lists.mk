# controls.lists.mk - what lane controls adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). talk_controls.c itself is compiled into
# the primary by foundation.lists.mk; this lane adds its test: make check_talk_controls runs in
# make check, and the test's program is one of the targets the Linux check compiles for the Pis.
CHECKS += check_talk_controls
LINUX_CHECK_TARGETS += build/talk_controls_test

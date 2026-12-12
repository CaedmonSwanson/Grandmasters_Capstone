# script.lists.mk - what lane script adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). talk_script.c itself is compiled into the
# primary by foundation.lists.mk; this lane adds its test: make check_talk_script runs in make check
# (no window), and the test's program is one of the targets the Linux check compiles for the Pis.
CHECKS += check_talk_script
LINUX_CHECK_TARGETS += build/talk_script_test

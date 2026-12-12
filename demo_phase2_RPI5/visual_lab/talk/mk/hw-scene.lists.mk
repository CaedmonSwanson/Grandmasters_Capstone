# hw-scene.lists.mk - what lane hw-scene adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The scene files this lane changed are in the
# Makefile's own lists already, and the facts table (visual_lab/talk/hw_facts.h) is a header the
# pages include. The lane adds its check: make check_talk_hw runs in make check, and its test program
# is one of the targets the Linux check compiles for the Pis.
CHECKS += check_talk_hw
LINUX_CHECK_TARGETS += build/talk_hw_test

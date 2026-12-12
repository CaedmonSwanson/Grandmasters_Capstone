# loop-c.lists.mk - what lane loop-c adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The talk loop's timing rules that need no
# window (visual_lab/talk/talk_loop_rules.c: the dissolve's curve, the GUI's fade on TALK_CLEAN slides,
# the video slide's clock) go into the primary, which alone draws the talk; their test joins make check
# and the Linux check. Nothing goes to the Pi 3B+ project.
RENDER_SOURCES += visual_lab/talk/talk_loop_rules.c
CHECKS += check_talk_loop_rules
LINUX_CHECK_TARGETS += build/talk_loop_rules_test

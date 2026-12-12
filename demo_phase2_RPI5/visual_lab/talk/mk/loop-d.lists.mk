# loop-d.lists.mk - what lane loop-d (start-up, loading card, warm-up, recovery) adds to the build's lists
# (CONTRACT.md 4.3).
#
# The lane's code is all in the primary's main.c and talk_loop.inc, compiled already. Its check runs the
# talk in hidden windows, killed and started again, so it runs on this Mac only (CHECKS_MAC).
# Read by the Makefile before any rule (only "+=" here).
CHECKS_MAC += check_talk_restart

# second-main.lists.mk - what lane second-main adds to the build's lists (CONTRACT.md 4.3).
#
# The second display program (visual_lab/tree3d/secondary_main.c, already in the Makefile's list)
# follows the talk; its rule for GAME RESUMED (second_resume.c, pure C) is compiled into it in both
# projects. That rule's header and test and the test master's source (second_feed.c) go to the Pi 3B+
# project too, which builds both (second-main.p3.mk; the deploy builds build/second_feed there). The
# rule's test runs everywhere; the pair check runs the Pi 3B+ program in hidden windows, so on this
# Mac only. The Linux check compiles the test and the master for the Pis.
# Read by the Makefile before any rule (only "+=" here).
SECONDARY_RENDER += visual_lab/tree3d/second_resume.c
RPI3B_SHARED += visual_lab/tree3d/second_resume.h tests/second_resume_test.c visual_lab/tree3d/tests/second_feed.c
CHECKS += check_second_resume
CHECKS_MAC += check_second_talk
LINUX_CHECK_TARGETS += build/second_resume_test build/second_feed

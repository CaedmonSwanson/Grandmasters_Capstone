# second-main.p3.mk - lane second-main: the test master and the GAME RESUMED rule's test, built by the
# Pi 3B+ project.
#
# Written in ../demo_phase2_RPI5/visual_lab/talk/mk and copied here by tools/sync_rpi3b.py there.
#   make build/second_feed     a test master for this display without the Pi 5 program (no window; the
#                              deploy builds it, "make all" does not). On the Pi 3B+, second.md section 4
#                              test 6: build/second_feed --hold bot_thinking & then the display with
#                              --master 127.0.0.1 --port 47331 and LAB_FRAME_TIMING=1. --list names the rest.
#   make check_second_resume   in make check: when GAME RESUMED shows (second_resume.c), no window
SECOND_FEED_SOURCES = visual_lab/tree3d/tests/second_feed.c visual_lab/link/link_proto.c visual_lab/link/link_timeline.c \
    visual_lab/link/link_net.c visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/second_feed: $(SECOND_FEED_SOURCES) $(HEADERS)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SECOND_FEED_SOURCES) -lm -lpthread -o $@
SECOND_RESUME_TEST = tests/second_resume_test.c visual_lab/tree3d/second_resume.c
build/second_resume_test: $(SECOND_RESUME_TEST) visual_lab/tree3d/second_resume.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SECOND_RESUME_TEST) -o $@
.PHONY: check_second_resume
check_second_resume: build/second_resume_test
	./build/second_resume_test
P3_CHECKS += check_second_resume

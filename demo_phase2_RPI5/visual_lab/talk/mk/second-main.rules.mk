# second-main.rules.mk - lane second-main's targets: the second display program in talk mode.
#
#   make check_second_resume   tests/second_resume_test.c: when the second display shows GAME RESUMED
#                              (visual_lab/tree3d/second_resume.c), story by story, without a window
#   build/second_feed          a test master for the second display without the Pi 5 program, no window:
#                              build/second_feed --list | --script NAME | --hold NAME [--port N]
#                              (visual_lab/tree3d/tests/second_feed.c)
#   make check_second_talk [OUT=DIR]
#                              the Pi 3B+ project's second display program (OpenGL 2.1), hidden, fed by
#                              build/second_feed on loopback ports with the takeover and held scripts; its
#                              pictures (LAB_SECOND_SHOTS and the offline capture) checked pixel by pixel and
#                              its log line by line (visual_lab/tree3d/tests/second_feed_check.py). The
#                              pictures stay in OUT/second_talk (default build/captures/second_talk).
# Read at the end of the Makefile, when every list is complete.
SECOND_RESUME_TEST = tests/second_resume_test.c visual_lab/tree3d/second_resume.c
build/second_resume_test: $(SECOND_RESUME_TEST) visual_lab/tree3d/second_resume.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SECOND_RESUME_TEST) -o $@
SECOND_FEED_SOURCES = visual_lab/tree3d/tests/second_feed.c visual_lab/link/link_proto.c visual_lab/link/link_timeline.c \
    visual_lab/link/link_net.c visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/second_feed: $(SECOND_FEED_SOURCES) $(HEADERS)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SECOND_FEED_SOURCES) -lm -lpthread -o $@
.PHONY: check_second_resume check_second_talk
check_second_resume: build/second_resume_test
	./build/second_resume_test
# The Pi 3B+ project is built once for this and second-core's checks (rpi3b_build, second-core.rules.mk).
check_second_talk: build/second_feed rpi3b_build
	$(PYTHON) visual_lab/tree3d/tests/second_feed_check.py --feed build/second_feed \
	    --secondary ../demo_phase2_RPI3B/build/phase2_secondary --out $(abspath $(or $(OUT),build/captures))/second_talk

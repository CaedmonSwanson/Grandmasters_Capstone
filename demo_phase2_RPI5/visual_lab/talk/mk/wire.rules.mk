# wire.rules.mk - the link's own checks besides tests/link_test.c (lane wire; CONTRACT.md 5.14).
#
# make check_link (the Makefile's target, in make check) runs two more things first:
#   check_link_oversize   build/link_oversize_test: the link built with LINK_STATE_MAX_BYTES = 4096, so a long
#                         game's STATE no longer fits. The master must say so (its log and stderr once a second,
#                         LinkInfo.oversize and its text), the display goes stale and comes back when a STATE fits.
#   check_link_conf       the Pi 5's config/link.conf read by the program's own reader: allow = 10.45.3.0/24,
#                         discovery = no, bind = any (ruling 61: the link stays on the Ethernet cable).
# LAB_LINK_TEST_STRICT=1 make check_link holds the two timed checks of build/link_test to their targets
# (a view switch within 20 ms, the slide clocks within 2 ms) instead of ten times them: for a quiet machine.
# Read at the end of the Makefile, when every list is complete.
LINK_OVERSIZE_SOURCES = tests/link_oversize_test.c visual_lab/link/link_proto.c visual_lab/link/link_timeline.c \
    visual_lab/link/link_net.c visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/link_oversize_test: $(LINK_OVERSIZE_SOURCES) $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -DLINK_STATE_MAX_BYTES=4096 $(LINK_OVERSIZE_SOURCES) -lm -lpthread -o $@
.PHONY: check_link_oversize check_link_conf
check_link_oversize: build/link_oversize_test
	./build/link_oversize_test
check_link_conf: build/link_test
	./build/link_test --master-conf config/link.conf
check_link: check_link_oversize check_link_conf

# scan-live.rules.mk - lane scan-live's own targets (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_scan_live   tests/scan_live_test.c, no window: the live board's cells and its publish hook
#                          (against a stand-in chessboard), and the paced scan both CRTs run: a start-
#                          position sweep of 191.4 ms, 5.0 s at the talk's pace, the second display's
#                          snapshot on the main CRT's reads at every moment, the old model at knob 0.
SCAN_LIVE_TEST = tests/scan_live_test.c visual_lab/talk/live_board.c visual_lab/tree3d/acquisition_model.c \
    visual_lab/tree3d/rfid_model.c visual_lab/quality.c
build/scan_live_test: $(SCAN_LIVE_TEST) $(HEADERS) $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SCAN_LIVE_TEST) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
.PHONY: check_scan_live
check_scan_live: build/scan_live_test
	./build/scan_live_test

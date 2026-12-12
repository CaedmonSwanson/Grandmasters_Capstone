# second-warm.rules.mk - lane second-warm's targets: the second display warmed, held and fitted to its board.
#
#   make check_rfid_hold       tests/rfid_hold_test.c: where the second display's RFID view takes its field
#                              from (rfid_secondary_source, visual_lab/tree3d/secondary_rfid.h): a held slide
#                              keeps the Pi 5's last section, never the local field model; no window
#   make check_second_warm [OUT=DIR]
#                              the Pi 3B+ project's second display program (OpenGL 2.1), hidden, fed by
#                              build/second_feed and by this project's primary running the old show paused:
#                              the warm-up's log line, no slow frame at a take-over at once, the RFID hold,
#                              the idle skip and its pictures, the power screen's banner on and off
#                              (visual_lab/tree3d/tests/second_warm_check.py). The pictures and logs stay in
#                              OUT/second_warm (default build/captures/second_warm).
# Read at the end of the Makefile, when every list is complete.
build/rfid_hold_test: tests/rfid_hold_test.c visual_lab/tree3d/secondary_rfid.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/rfid_hold_test.c -lm -o $@
.PHONY: check_rfid_hold check_second_warm
check_rfid_hold: build/rfid_hold_test
	./build/rfid_hold_test
# The Pi 3B+ project is built once for this and the other second display checks (rpi3b_build, second-core.rules.mk).
check_second_warm: build/second_feed build/phase2_primary rpi3b_build
	$(PYTHON) visual_lab/tree3d/tests/second_warm_check.py --feed build/second_feed --primary build/phase2_primary \
	    --secondary ../demo_phase2_RPI3B/build/phase2_secondary --out $(abspath $(or $(OUT),build/captures))/second_warm

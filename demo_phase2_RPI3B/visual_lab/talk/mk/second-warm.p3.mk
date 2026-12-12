# second-warm.p3.mk - lane second-warm: the RFID hold rule's test, built and run by the Pi 3B+ project.
#
# Written in ../demo_phase2_RPI5/visual_lab/talk/mk and copied here by tools/sync_rpi3b.py there.
#   make check_rfid_hold   in make check: where the RFID view takes its field from (secondary_rfid.h's
#                          rfid_secondary_source): a held slide keeps the Pi 5's last section; no window
build/rfid_hold_test: tests/rfid_hold_test.c visual_lab/tree3d/secondary_rfid.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/rfid_hold_test.c -lm -o $@
.PHONY: check_rfid_hold
check_rfid_hold: build/rfid_hold_test
	./build/rfid_hold_test
P3_CHECKS += check_rfid_hold

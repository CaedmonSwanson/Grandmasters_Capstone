# rf-model.rules.mk - the matching network's model and its test (rf.md 2.5, 4 T1; rf_check.md 2, 3).
#
#   make check_rf     build/rf_match_test: the Smith path at 13.56 MHz node by node, the resonance
#                     figures with and without R301 / R305, the power balance, the ladder walked
#                     backwards, a textbook series RLC, the copper's coil, and the team's own Qucs
#                     simulation within 4 ohm and 80 kHz (it prints both). No window, no file.
# Read at the end of the Makefile, when every list is complete.
RF_MODEL = visual_lab/rf/rf_match.c visual_lab/rf/rf_match.h
build/rf_match_test: tests/rf_match_test.c $(RF_MODEL)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/rf_match_test.c visual_lab/rf/rf_match.c -lm -o $@
.PHONY: check_rf
check_rf: build/rf_match_test
	./build/rf_match_test

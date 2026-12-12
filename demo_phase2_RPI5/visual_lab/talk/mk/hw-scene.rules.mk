# hw-scene.rules.mk - lane hw-scene's own targets (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_talk_hw   tests/talk_hw_test.c, no window: every window of the deck inside its scene's
#                        phase, input_live in [24.0, 35.9], the VGA loop in [103, 110]; the scan's two
#                        orders, the measured one against the chessboard firmware's own table
#                        (source/app/board_map.c); the VGA model's two boards. Then
#                        tools/check_talk_facts.py, on made-up tables first (it must fail where it
#                        should), then on visual_lab/talk/hw_facts.h: every fact the hardware captions
#                        state is still in the file it comes from. The chessboard firmware is
#                        LAB_CHESSBOARD_FW, else ../../../chessboard_play or ../chessboard_play (the
#                        places the source viewer looks); without it the check fails and says so.
#   make check_talk_words   this Mac only, not in CHECKS (it runs the talk twice, about half a minute, and
#                        reads the old pictures' reference, as check_old_pictures does): the talk's
#                        SYSTEM and RFID window slides must not show the old show's words that the talk
#                        hides (the scene's panel and strip: "Click a PCB to open its animation", "push
#                        the dial to pause", "No KitProg3 serial port ..."; the RFID scene's "[C] CLOUD"
#                        and "[F] LINES"). tools/talk_words.swift reads pictures with the Mac's own text
#                        recognition: first the reference's old-show pictures, which must show those
#                        words (the recognition reads that type), then tests/talk/hw-scene_words.talk's
#                        pictures (no board) and hw-scene_words_live.talk's (the dial's stand-in live),
#                        which must not. Its pictures and runs: OUT/talk_words (default build/captures).
# Read at the end of the Makefile, when every list is complete.
TALK_HW_TEST = tests/talk_hw_test.c visual_lab/talk/talk_deck.c visual_lab/talk/talk_text.c \
    visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c visual_lab/tree3d/vga_signal.c \
    visual_lab/output_map.c visual_lab/quality.c
HW_CHESSBOARD = $(firstword $(LAB_CHESSBOARD_FW) $(wildcard ../../../chessboard_play ../chessboard_play))
build/talk_hw_test: $(TALK_HW_TEST) $(HEADERS) $(RAYLIB_TEST_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TALK_HW_TEST) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
.PHONY: check_talk_hw check_talk_words
check_talk_hw: build/talk_hw_test
	./build/talk_hw_test --chessboard "$(HW_CHESSBOARD)"
	$(PYTHON) -B tools/check_talk_facts.py --self-test
	$(PYTHON) -B tools/check_talk_facts.py $(if $(HW_CHESSBOARD),--chessboard "$(HW_CHESSBOARD)")
TALK_WORDS_OUT = $(abspath $(or $(OUT),build/captures))/talk_words
TALK_WORDS_REF = $(REF_SHOTS)/run1
build/talk_words: tools/talk_words.swift
	@mkdir -p build
	@if [ "$(UNAME)" != Darwin ]; then echo "talk_words: macOS only (it reads pictures with Apple's Vision)"; exit 2; fi
	swiftc -O tools/talk_words.swift -o $@
check_talk_words: build/phase2_primary build/talk_words
	./build/talk_words --expect "$(TALK_WORDS_REF)/ref_40.png" CLOUD "[F] LINES"
	./build/talk_words --expect "$(TALK_WORDS_REF)/ref_117.png" "SIGNAL PATH" "Click a PCB" "open its animation" "RJ45 SPI"
	./build/talk_words --expect "$(TALK_WORDS_REF)/ref_127.png" "CONTROL BOARD / LIVE SIGNALS" "No KitProg3 serial port" "LAB_BOARD_PORT names one"
	@mkdir -p "$(TALK_WORDS_OUT)"
	$(PYTHON) tools/talk_run.py --out "$(TALK_WORDS_OUT)/no_board" --file tests/talk/hw-scene_words.talk
	$(PYTHON) tools/talk_run.py --out "$(TALK_WORDS_OUT)/live_board" --file tests/talk/hw-scene_words_live.talk
	@grep -q '> @HELLO' "$(TALK_WORDS_OUT)/live_board/sim.log" || \
	    { echo "check_talk_words: FAIL: the dial's stand-in never answered the program (live_board/sim.log)"; exit 1; }
	./build/talk_words "$(TALK_WORDS_OUT)"/no_board/shots/*.png "$(TALK_WORDS_OUT)"/live_board/shots/*.png

# speaker.rules.mk - lane speaker's own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_speaker   tests/speaker_test.c: visual_lab/board_io/speaker.c with the board link,
#                        the speaker's TONE lines going through the link's writer from the helper
#                        thread: first against the test's own stand-in for the input board behind
#                        a pseudo-terminal (the question after HELLO, each tune's TONE lines, a
#                        tune cut by a newer one, nothing with speaker = 0, nothing to a firmware
#                        without TONE or a silent board), then against control_board_fw's
#                        pty_board, the firmware's own parser (built here when ../control_board_fw
#                        is beside this folder and builds; part 2 is skipped otherwise). About 15 s.
SPEAKER_TEST_SOURCES = tests/speaker_test.c visual_lab/board_io/speaker.c visual_lab/board_io/board_link.c
build/speaker_test: $(SPEAKER_TEST_SOURCES) visual_lab/board_io/speaker.h visual_lab/board_io/board_link.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SPEAKER_TEST_SOURCES) -lpthread -o $@
.PHONY: check_speaker
check_speaker: build/speaker_test
	@if [ -f ../control_board_fw/Makefile ]; then $(MAKE) --no-print-directory -C ../control_board_fw pty-board || \
	    echo "check_speaker: pty_board did not build here (make -C ../control_board_fw pty-board): part 2 is skipped"; fi
	./build/speaker_test
build/play_test: visual_lab/board_io/speaker.h
#   make speaker-try     the five tunes one after the other on the input board's speaker (the Pi 5
#                        with the talk stopped: the talk holds the board's port), through the board
#                        link and speaker.c as the talk plays them.
build/speaker_try: tests/speaker_try.c visual_lab/board_io/speaker.c visual_lab/board_io/speaker.h visual_lab/board_io/board_link.c
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/speaker_try.c visual_lab/board_io/speaker.c visual_lab/board_io/board_link.c -lpthread -o $@
.PHONY: speaker-try
speaker-try: build/speaker_try
	./build/speaker_try

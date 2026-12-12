# foundation.rules.mk - the talk's foundation's own targets (CONTRACT.md 4.3, 10.5).
#
#   make check_talk           the deck, the texts and the engine without a window (tests/talk_test.c),
#                             then the program's own check of the deck, its pages and companions
#   make check_old_pictures   the old show at seven times and the play screen, against the reference
#                             pictures made at the build's base (tools/old_pictures.sh; this Mac only,
#                             not in make check: it needs the reference). OUT=DIR keeps the pictures there.
# Read at the end of the Makefile, when every list is complete.
TALK_PURE = visual_lab/talk/talk_deck.c visual_lab/talk/talk_engine.c visual_lab/talk/talk_text.c
build/talk_test: tests/talk_test.c $(TALK_PURE) $(wildcard visual_lab/talk/*.h)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/talk_test.c $(TALK_PURE) -lm -o $@
.PHONY: check_talk check_old_pictures
check_talk: build/talk_test build/phase2_primary
	./build/talk_test
	./build/phase2_primary --talk-validate
REF_SHOTS ?= ../../talk-ref-shots
REF_QUALITY ?= ../../talk-ref/demo_phase2_RPI5/config/quality.conf
check_old_pictures: build/phase2_primary
	tools/old_pictures.sh "$(REF_SHOTS)" "$(REF_QUALITY)" "$(or $(OUT),build/captures/old_pictures)"

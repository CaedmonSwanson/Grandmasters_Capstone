# loop-c.rules.mk - lane loop-c's own target.
#
#   make check_talk_loop_rules   the talk loop's timing rules without a window (tests/talk_loop_rules_test.c):
#                                the dissolve, the GUI's fade on TALK_CLEAN slides, the video slide's clock
# Read at the end of the Makefile, when every list is complete.
LOOP_RULES_SOURCES = tests/talk_loop_rules_test.c visual_lab/talk/talk_loop_rules.c
build/talk_loop_rules_test: $(LOOP_RULES_SOURCES) $(HEADERS)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(LOOP_RULES_SOURCES) -lm -o $@
.PHONY: check_talk_loop_rules
check_talk_loop_rules: build/talk_loop_rules_test
	./build/talk_loop_rules_test

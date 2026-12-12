# code.rules.mk - the test of the SOURCE CODE window's model (design code.md test T1; CONTRACT.md 4.3).
#
#   make check_code_view   tests/code_view_test.c with visual_lab/tree3d/code_view_model.c, built without
#                          raylib (no window): the parser, the path resolver, the folder tree, a file's text,
#                          the real manifest, and every slide's SOURCE CODE link (the deck is linked in)
.PHONY: check_code_view
CODE_VIEW_TEST = tests/code_view_test.c visual_lab/tree3d/code_view_model.c visual_lab/talk/talk_deck.c visual_lab/talk/talk_text.c
build/code_view_test: $(CODE_VIEW_TEST) visual_lab/tree3d/code_view_model.h visual_lab/talk/talk_deck.h
	@mkdir -p build
	$(CC) -I. $(CFLAGS) -DCODE_VIEW_TEST_DECK $(CODE_VIEW_TEST) -lm -o $@
check_code_view: build/code_view_test
	./build/code_view_test

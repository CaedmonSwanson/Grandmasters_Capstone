# eng-trace.lists.mk - what lane eng-trace adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The mirror of the legality tests (engine_trace.c) and the
# storyboard of engine_vectors (engine_story.c) are linked into the main program, which already
# links the handwritten chess.c and bot_fight/rules.c they call. Their test needs no window.
RENDER_SOURCES += visual_lab/talk/engine_trace.c visual_lab/talk/engine_story.c
CHECKS += check_engine
LINUX_CHECK_TARGETS += build/engine_test

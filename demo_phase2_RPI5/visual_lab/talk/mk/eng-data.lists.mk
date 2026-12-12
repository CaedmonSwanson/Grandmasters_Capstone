# eng-data.lists.mk - what lane eng-data adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The results reader (engine_results.c) is linked into the
# main program, where the engine pages read every measured number through it. Its test needs no
# window, so it is in make check and in the Linux check.
RENDER_SOURCES += visual_lab/talk/engine_results.c
CHECKS += check_engine_results
LINUX_CHECK_TARGETS += build/engine_results_test

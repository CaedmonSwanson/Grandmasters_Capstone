# eng-data.rules.mk - the engine results reader's test, and the corpus.
#
#   make check_engine_results   the reader: a sample file, missing keys, the three places in order,
#                               LAB_ENGINE_RESULTS, another machine's file (tests/engine_results_test.c)
#   make engine_corpus          writes tools/engine_bench_data/games.txt again from the Chess Lab's
#                               match record (software/chess_engine, read only); the file is committed
# Read at the end of the Makefile, when every list is complete.
build/engine_results_test: tests/engine_results_test.c visual_lab/talk/engine_results.c visual_lab/talk/engine_results.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/engine_results_test.c visual_lab/talk/engine_results.c -o $@
.PHONY: check_engine_results engine_corpus
check_engine_results: build/engine_results_test
	./build/engine_results_test
engine_corpus:
	$(PYTHON) -I tools/engine_corpus.py

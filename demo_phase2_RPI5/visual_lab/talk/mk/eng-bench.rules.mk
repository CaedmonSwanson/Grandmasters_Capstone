# eng-bench.rules.mk - the engine benchmark behind the engine slides (tools/engine_bench.c; engine.md 2.2).
#
#   make engine_bench [ARGS=...]   measures this machine: config/engine_bench.txt (never in git, never
#                                  deployed); on this Mac also visual_lab/talk/data/engine_bench_mac.txt
#                                  (tools/engine_bench.sh: on a Pi it refuses while the show runs, pins CPU 3)
#   make engine_ladder [ARGS=...]  every bot of the registry on the lab's 18 study positions at depth 6, each
#                                  search killed after 240 s (ARGS overrides: --ladder-depth 4): config/engine_ladder.txt,
#                                  on this Mac also visual_lab/talk/data/engine_ladder_mac.txt (the bot slides read it)
#   make engine_plan               writes tools/engine_bench_data/plan.txt again (exactly 1,000,000 positions)
#   make check_engine_smoke        a short run that checks the plan, both filters and perft (in make check)
# The tool links the worker's plain chess.o, rules.o, play_position.o and bot registry, and search.c
# and the piece tables compiled plain into build/bench (the worker's own copies carry
# -finstrument-functions). Read at the end of the
# Makefile, when every list is complete.
build/bench/%.o: %.c chess.h search.h piece_tables.h
	@mkdir -p $(@D)
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -c $< -o $@
ENGINE_BENCH_OBJECTS = build/worker/chess.o build/worker/bot_fight/rules.o build/worker/visual_lab/play/play_position.o \
    build/worker/bot_registry.o build/bench/search.o build/bench/piece_tables.o
build/engine_bench: tools/engine_bench.c visual_lab/talk/engine_results.c visual_lab/talk/engine_results.h $(ENGINE_BENCH_OBJECTS)
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) '-DENGINE_BENCH_FLAGS="$(CFLAGS)"' tools/engine_bench.c visual_lab/talk/engine_results.c \
	    $(ENGINE_BENCH_OBJECTS) $(WORKER_LIBS) -o $@
.PHONY: engine_bench engine_ladder engine_plan check_engine_smoke
engine_bench: build/engine_bench
	tools/engine_bench.sh bench $(ARGS)
ENGINE_LADDER_DEFAULTS = --ladder-depth 6 --ladder-file tools/engine_bench_data/ladder18.txt --ladder-timeout 240
engine_ladder: build/engine_bench
	tools/engine_bench.sh ladder $(ENGINE_LADDER_DEFAULTS) $(ARGS)
engine_plan: build/engine_bench
	./build/engine_bench --make-plan
check_engine_smoke: build/engine_bench
	./build/engine_bench --smoke --out /dev/null

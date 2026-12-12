# eng-bench.lists.mk - what lanes eng-bench-a and eng-bench-b add to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The benchmark's smoke run (one round over the first 20,000
# positions of the plan, perft one ply less; about a second) is in make check: it proves the plan,
# both filters and perft still agree with the engine.
CHECKS += check_engine_smoke
# The Pi 5 builds the tool for make engine_bench: the Linux check compiles it for the Pis' Linux.
LINUX_CHECK_TARGETS += build/engine_bench

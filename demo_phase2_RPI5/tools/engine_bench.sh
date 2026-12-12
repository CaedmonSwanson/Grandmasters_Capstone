#!/bin/bash
# engine_bench.sh - runs the engine benchmark on this machine and puts its results file where the
# engine slides look for it (engine.md 2.2.9). make engine_bench calls it.
#
# The file goes to config/engine_bench.txt (this machine's own: never in git, never deployed); on a
# Mac it is also copied to visual_lab/talk/data/engine_bench_mac.txt, the committed file the slides
# fall back on (with the gold NOT THIS COMPUTER tag) on a machine that has none of its own. On Linux
# (the Pi 5) it refuses while the show or the search worker runs, because a measurement beside the
# show would be wrong (ENGINE_BENCH_BUSY=1 measures anyway and the file says host.show_running = yes),
# and it pins the run to CPU 3 (worker_cpus in platform/display.ini). The engine's id is the first 16
# hex digits of the sha256 of the six engine files. Run from demo_phase2_RPI5.
#
#   tools/engine_bench.sh bench [engine_bench arguments...]
#   tools/engine_bench.sh ladder [--ladder-depth N --ladder-file F --ladder-timeout S]
#   tools/engine_bench.sh python [engine_python.py arguments...]
set -u
cd "$(dirname "$0")/.." || exit 1
mode=${1:-bench}
shift || true

# python: the same walk with python-chess (tools/engine_python.py). ENGINE_PYTHON is the interpreter
# (the Chess Lab's rules_reference_env holds python-chess on the Mac); ENGINE_CHESS_PATH a folder with
# the chess package (on the Pi 5: ~/Desktop/phase2_bench/python_chess, copied there by hand).
if [ "$mode" = python ]; then
    py=${ENGINE_PYTHON:-}
    for try in ../chess_engine/build/rules_reference_env/bin/python3 ../../../chess_engine/build/rules_reference_env/bin/python3; do
        [ -z "$py" ] && [ -x "$try" ] && py=$try
    done
    py=${py:-python3}
    chess_path=${ENGINE_CHESS_PATH:-}
    [ -z "$chess_path" ] && [ -d "$HOME/Desktop/phase2_bench/python_chess" ] && chess_path=$HOME/Desktop/phase2_bench/python_chess
    pargs=()
    [ -n "$chess_path" ] && pargs+=(--chess-path "$chess_path")
    [ "$(uname)" = Linux ] && pargs+=(--cpu 3)
    mkdir -p config
    "$py" -I tools/engine_python.py ${pargs[@]+"${pargs[@]}"} "$@" --out config/engine_python.txt || exit 1
    if [ "$(uname)" = Darwin ]; then
        mkdir -p visual_lab/talk/data
        cp config/engine_python.txt visual_lab/talk/data/engine_python_mac.txt
        echo "engine_bench.sh: copied to visual_lab/talk/data/engine_python_mac.txt"
    fi
    exit 0
fi
[ "$mode" = bench ] || [ "$mode" = ladder ] || { echo "engine_bench.sh: modes are bench, ladder and python"; exit 2; }

ENGINE_BENCH_ENGINE_ID=$(cat chess.c chess.h search.c search.h piece_tables.c piece_tables.h | { shasum -a 256 2>/dev/null || sha256sum; } | cut -c1-16)
export ENGINE_BENCH_ENGINE_ID
args=()
if [ "$(uname)" = Linux ]; then
    if pgrep -x phase2_primary >/dev/null || pgrep -x phase2_primary_ >/dev/null || pgrep -x live_game_worke >/dev/null; then
        if [ "${ENGINE_BENCH_BUSY:-0}" != 1 ]; then
            echo "engine_bench.sh: the show or the search worker is running: make stop first (ENGINE_BENCH_BUSY=1 measures anyway)"
            exit 1
        fi
        export ENGINE_BENCH_SHOW_RUNNING=yes
    fi
    args+=(--cpu 3)
fi
# bench: the walk, perft and the bot's search; ladder: every bot on the ladder's positions
[ "$mode" = ladder ] && args+=(--only ladder)
mkdir -p config
./build/engine_bench ${args[@]+"${args[@]}"} "$@" --out "config/engine_$mode.txt" || exit 1     # written only when every check passed
if [ "$(uname)" = Darwin ]; then
    mkdir -p visual_lab/talk/data
    cp "config/engine_$mode.txt" "visual_lab/talk/data/engine_${mode}_mac.txt"
    echo "engine_bench.sh: copied to visual_lab/talk/data/engine_${mode}_mac.txt"
fi

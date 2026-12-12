#!/bin/bash
# engine_python_pack.sh - copies python-chess to a Raspberry Pi for make engine_python there
# (engine.md 2.3). The Pi 5 has no network for pip, and python-chess (GPL-3.0) must never enter this
# repository or the deployed project folder, so this copies the Chess Lab's own pure-Python copy (the
# chess package and its metadata, about 600 KB of .py files) to ~/Desktop/phase2_bench/python_chess on
# the Pi, outside the project. tools/engine_bench.sh python finds it there by itself.
# Run once, from this Mac:   tools/engine_python_pack.sh crt-pi5
set -eu
host=${1:?usage: tools/engine_python_pack.sh HOST (the Pi 5 is crt-pi5)}
here=$(cd "$(dirname "$0")/.." && pwd)
site=""
for try in "$here/../chess_engine/build/rules_reference_env" "$here/../../../chess_engine/build/rules_reference_env"; do
    [ -z "$site" ] && [ -d "$try" ] && site=$(ls -d "$try"/lib/python3*/site-packages 2>/dev/null | head -1)
done
[ -n "$site" ] && [ -d "$site/chess" ] || { echo "engine_python_pack: the Chess Lab's python-chess was not found"; exit 1; }
meta=$(cd "$site" && ls -d chess-*.dist-info chess-*.egg-info 2>/dev/null | head -1)
tarball=$(mktemp -t python_chess.XXXXXX)
trap 'rm -f "$tarball"' EXIT
tar -C "$site" --exclude '__pycache__' -czf "$tarball" chess ${meta:+"$meta"}
ssh -o BatchMode=yes -o ConnectTimeout=15 "$host" 'mkdir -p ~/Desktop/phase2_bench/python_chess'
scp -o BatchMode=yes -o ConnectTimeout=15 -q "$tarball" "$host:Desktop/phase2_bench/python_chess.tgz"
ssh -o BatchMode=yes -o ConnectTimeout=15 "$host" \
    'cd ~/Desktop/phase2_bench && tar -xzf python_chess.tgz -C python_chess && rm python_chess.tgz &&
     python3 -I -c "import sys; sys.path.insert(0, \"python_chess\"); import chess; print(\"python-chess\", chess.__version__, \"on\", sys.version.split()[0])"'
echo "engine_python_pack: python-chess is in ~/Desktop/phase2_bench/python_chess on $host (make engine_python finds it)"

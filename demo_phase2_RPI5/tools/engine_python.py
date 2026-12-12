#!/usr/bin/env python3
"""engine_python.py - the engine benchmark's walk, done again with python-chess (engine.md 2.3).

The same 1,000,000 positions as build/engine_bench (tools/engine_bench_data/plan.txt: whole subtrees
below positions of the bot's games in games.txt), walked in one thread with python-chess: at every
position board.push(move) and list(board.legal_moves), later board.pop(). python-chess has no
evaluation function, so its walk is make and generate only; the slide sets it against our full walk
(evaluation included, the smaller and safe ratio) and prints the like-for-like ratio small. Every
entry's count must equal the plan's, or no file is written. It also checks the six perft positions
one ply less than the C tool (the reference agrees with the published counts too).

python-chess (GPL-3.0) is never in this repository: it is imported from the Chess Lab's own copy
(software/chess_engine/build/rules_reference_env), or from --chess-path DIR (on the Pi 5, a copy
outside the project). The results are "key = value" lines (engine.md 2.2.8), written under a
temporary name and renamed when every check passed; the slides read them through
visual_lab/talk/engine_results.c. Run with python3 -I from demo_phase2_RPI5.

  python3 -I tools/engine_python.py --out FILE [--chess-path DIR] [--positions N] [--cpu N]
"""
import argparse
import os
import platform
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "engine_bench_data")
PERFT = [   # name, FEN (None: the start), depth (one less than the C tool), expected count at that depth
    ("start", None, 4, 197281),
    ("kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 3, 97862),
    ("position3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, 43238),
    ("position4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 3, 9467),
    ("position5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379),
    ("position6", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 3, 89890),
]


def host():
    """The same machine key and name the C side writes (engine_results.c engine_host)."""
    if sys.platform == "darwin":
        def sysctl(name):
            try:
                return subprocess.run(["sysctl", "-n", name], capture_output=True, text=True, check=True).stdout.strip()
            except (OSError, subprocess.CalledProcessError):
                return ""
        brand, model = sysctl("machdep.cpu.brand_string") or "Mac", sysctl("hw.model")
        return "mac", brand + (" (%s)" % model if model else "")
    try:
        with open("/proc/device-tree/model", "rb") as f:
            name = f.read().split(b"\0")[0].decode("ascii", "replace")
    except OSError:
        name = "Linux"
    key = "pi5" if "Raspberry Pi 5" in name else "pi3b" if "Raspberry Pi 3" in name else "linux"
    return key, name or "Linux"


def read_games():
    games = {}
    with open(os.path.join(DATA, "games.txt"), encoding="ascii") as f:
        for line in f:
            if line.startswith("game "):
                cells = line.split()
                games[cells[1]] = cells[6:]
    return games


def read_plan():
    plan = []
    with open(os.path.join(DATA, "plan.txt"), encoding="ascii") as f:
        for line in f:
            if line.startswith("entry "):
                _, game, ply, depth, count = line.split()
                plan.append((game, int(ply), int(depth), int(count)))
    return plan


def walk(board, moves, depth):
    """Positions 1 to depth plies below board (moves: its legal moves): each one made and its own
    legal moves listed, as the C walk makes and generates every position."""
    n = 0
    for move in moves:
        board.push(move)
        replies = list(board.legal_moves)
        n += 1
        if depth > 1:
            n += walk(board, replies, depth - 1)
        board.pop()
    return n


def perft(board, depth):
    if depth == 1:
        return board.legal_moves.count()
    n = 0
    for move in list(board.legal_moves):
        board.push(move)
        n += perft(board, depth - 1)
        board.pop()
    return n


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", required=True)
    ap.add_argument("--chess-path", help="a folder that holds the chess package (put first in sys.path)")
    ap.add_argument("--positions", type=int, default=0, help="walk only the first entries up to this many (a smoke test)")
    ap.add_argument("--cpu", type=int, default=-1)
    args = ap.parse_args()
    if args.chess_path:
        sys.path.insert(0, os.path.abspath(args.chess_path))
    import chess  # noqa: E402  (GPL-3: imported from outside the repository)
    if args.chess_path and not os.path.abspath(chess.__file__).startswith(os.path.abspath(args.chess_path)):
        sys.exit("engine_python: chess was not imported from %s" % args.chess_path)
    if args.cpu >= 0 and hasattr(os, "sched_setaffinity"):
        os.sched_setaffinity(0, {args.cpu})

    games, plan = read_games(), read_plan()
    if args.positions:
        kept, total = [], 0
        for e in plan:
            if total >= args.positions:
                break
            kept.append(e)
            total += e[3]
        plan = kept
    roots = []
    for game, ply, depth, count in plan:
        board = chess.Board()
        for uci in games[game][:ply]:
            board.push_uci(uci)
        roots.append((board, depth, count))

    agree, walked = True, 0
    started = time.perf_counter()
    counts = [walk(board, list(board.legal_moves), depth) for board, depth, _ in roots]
    seconds = time.perf_counter() - started
    for (_, _, expect), got in zip(roots, counts):
        agree = agree and got == expect
        walked += got
    if not agree:
        sys.exit("engine_python: python-chess counts other positions than the plan; no file written")

    perft_ok = {}
    for name, fen, depth, expect in PERFT:
        perft_ok[name] = perft(chess.Board(fen) if fen else chess.Board(), depth) == expect

    key, machine = host()
    complete = walked == 1000000 and not args.positions
    lines = [
        "# The python-chess side of the engine benchmark (tools/engine_python.py; engine.md 2.3). Read by the engine slides.",
        "format = engine-python 1",
        "host.key = " + key,
        "host.machine = " + machine,
        "host.os = " + platform.system(),
        "host.pinned_cpu = " + (str(args.cpu) if args.cpu >= 0 else "none"),
        "when.local = " + time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "when.unix = %d" % int(time.time()),
        "python.version = " + platform.python_version(),
        "python.implementation = " + platform.python_implementation(),
        "chess.version = " + chess.__version__,
        "plan.positions = %d" % sum(e[3] for e in plan),
        "walk.positions = %d" % walked,
        "walk.seconds = %.3f" % seconds,
        "walk.complete = " + ("yes" if complete else "no"),
        "walk.counts_agree = yes",
        "walk.positions_per_second = %.0f" % (walked / seconds),
    ]
    lines += ["perft.%s.ok = %s" % (name, "yes" if ok else "no") for name, ok in perft_ok.items()]
    lines.append("perft.all_ok = " + ("yes" if all(perft_ok.values()) else "no"))
    with open(args.out + ".new", "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(args.out + ".new", args.out)
    print("engine_python: %d positions in %.3f s (%.0f a second); counts agree; %s" % (walked, seconds, walked / seconds, args.out))


if __name__ == "__main__":
    main()

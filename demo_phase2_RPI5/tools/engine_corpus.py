#!/usr/bin/env python3
"""engine_corpus.py - the games the engine slides and the benchmark use, made once from the
Chess Lab's own record of the bot's match against Stockfish.

The record is software/chess_engine/bot_fight/results/run_20261019_095032_69346_1: 100 games
played on 2026-10-19 by pc_tb_killer_TT_ID_PV_SEE at 200 ms a move against Stockfish 17.1
limited to UCI_Elo 2000 (its summary.txt). This script keeps 23 of them (games 3, 8, 13 ... 98,
and 31, 60 and 100, which hold en passant captures) and writes tools/engine_bench_data/games.txt:
a few "key = value" header lines that say where the games come from, then one line a game,
"game <id> <White> <Black> <result> <book plies> <moves in UCI>". The engine pages replay game
g038 from this file (engine.md 2.2.2, 2.5.1); the benchmark builds its million positions from all
of them. It also writes tools/engine_bench_data/ladder.txt, the 12 positions the bot's search is
timed on, and ladder18.txt, the lab's 18 study positions of October (analysis/id_pv_20261018) on
which every bot of the registry is measured for the bot slides. Standard library only; it reads the
lab's folder and never writes there.

Usage: python3 -I tools/engine_corpus.py [--lab DIR] [--out tools/engine_bench_data/games.txt]
"""
import argparse
import os
import re
import sys

RUN = "bot_fight/results/run_20261019_095032_69346_1"
GAMES = list(range(3, 99, 5)) + [31, 60, 100]      # 20 spread games and the en passant ones
STUDY = "analysis/id_pv_20261018/data/positions.tsv"    # the lab's 18 study positions (the ladder)


def write(path, lines):
    with open(path + ".new", "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(path + ".new", path)
    print("engine_corpus: %d lines written to %s" % (sum(1 for x in lines if not x.startswith("#")), path))


def find_lab(given):
    """The lab's folder: the one given, else beside the project (two checkout layouts)."""
    here = os.path.dirname(os.path.abspath(__file__))
    tries = [given] if given else [os.path.join(here, "..", "..", "chess_engine"),
                                   os.path.join(here, "..", "..", "..", "..", "chess_engine")]
    for path in tries:
        if path and os.path.isdir(os.path.join(path, RUN)):
            return os.path.normpath(path)
    sys.exit("engine_corpus: the lab's match record %s was not found (use --lab)" % RUN)


def pgn_tags(path):
    tags = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = re.match(r'\[(\w+) "(.*)"\]', line.strip())
            if m:
                tags[m.group(1)] = m.group(2)
    return tags


def game_moves(path):
    """The moves in UCI and how many of them came from the opening book (source 0)."""
    moves, book = [], 0
    with open(path, encoding="utf-8") as f:
        header = f.readline().rstrip("\n").split("\t")
        col_uci, col_source = header.index("uci"), header.index("source")
        for line in f:
            cells = line.rstrip("\n").split("\t")
            if len(cells) <= max(col_uci, col_source):
                break
            moves.append(cells[col_uci])
            if cells[col_source] == "0" and len(moves) == book + 1:
                book += 1
    return moves, book


def summary_score(path):
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = re.search(r"score ([0-9.]+)%", line)
            if m:
                return m.group(1)
    return "NA"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--lab", help="software/chess_engine")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "engine_bench_data", "games.txt"))
    args = ap.parse_args()
    lab = find_lab(args.lab)
    run = os.path.join(lab, RUN)
    first = pgn_tags(os.path.join(run, "game_001.pgn"))
    lines = [
        "# The games of the engine slides and the benchmark (tools/engine_corpus.py; engine.md 2.2.2).",
        "# One line a game: game <id> <White> <Black> <result> <book plies> <moves in UCI>.",
        "match.source = chess_engine/" + RUN,
        "match.date = " + first.get("Date", "").replace(".", "-"),
        "match.games = 100",
        "match.bot = " + (first.get("PlayerA") or ""),
        "match.opponent = %s (UCI_Elo %s)" % (first.get("WhiteEngineName") or first.get("BlackEngineName") or "",
                                             first.get("OpponentEloTarget", "")),
        "match.bot_ms = " + first.get("BlackMoveBudgetMs", first.get("WhiteMoveBudgetMs", "")),
        "match.score = " + summary_score(os.path.join(run, "summary.txt")),
    ]
    count = 0
    for g in sorted(GAMES):
        tags = pgn_tags(os.path.join(run, "game_%03d.pgn" % g))
        moves, book = game_moves(os.path.join(run, "game_%03d.moves.tsv" % g))
        white, black = tags["White"].replace(" ", "_"), tags["Black"].replace(" ", "_")
        lines.append("game g%03d %s %s %s %d %s" % (g, white, black, tags["Result"], book, " ".join(moves)))
        count += 1
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out + ".new", "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(args.out + ".new", args.out)
    print("engine_corpus: %d games written to %s" % (count, args.out))

    # The bot's search is timed on 12 positions of the first four games: after ply 12, after ply 40, and
    # after ply 80 (or twelve plies before the end of a shorter game) (engine.md 2.2.7). One line a
    # position: "position <name> <the moves from the start, in UCI>".
    ladder = ["# The 12 positions the bot's search is timed on (tools/engine_corpus.py; engine.md 2.2.7).",
              "# One line a position: position <name> <the moves from the start position, in UCI>."]
    first = [line.split()[1:] for line in lines if line.startswith("game ")][:4]
    for when in ("12", "40", "end"):
        for cells in first:
            moves = cells[5:]
            ply = int(when) if when != "end" else min(80, len(moves) - 12)
            ladder.append("position %s_p%d %s" % (cells[0], ply, " ".join(moves[:ply])))
    write(os.path.join(os.path.dirname(args.out), "ladder.txt"), ladder)

    # The ladder of the bot slides: the lab's own 18 study positions of October (bot.md 2.12), in the
    # same format, so the tool repeats the user's study node for node.
    study = os.path.join(lab, STUDY)
    ladder18 = ["# The 18 positions of the Chess Lab's October search study, chess_engine/" + STUDY + " (bot.md 2.12).",
                "# One line a position: position <name> <the moves from the start position, in UCI>."]
    with open(study, encoding="ascii") as f:
        for line in f:
            cells = line.rstrip("\n").split("\t")
            if len(cells) >= 3:
                ladder18.append("position %s %s" % (cells[1], cells[2]))
    write(os.path.join(os.path.dirname(args.out), "ladder18.txt"), ladder18)


if __name__ == "__main__":
    main()

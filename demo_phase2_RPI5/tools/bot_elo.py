#!/usr/bin/env python3
"""bot_elo.py - ballpark Elo estimates for the eight bots of search.c, at each depth.

Reads the user's own match results (software/chess_engine/bot_fight/results: one folder per
run, summary.txt and games.tsv, as bot_fight/archive.c writes them), never edits them, and
writes two files that are committed:
  visual_lab/play/bot_elo.txt    the table, with its source and method in its header
  visual_lab/play/bot_elo_data.h the same numbers as a C table (play_bots.c includes it)
The build does not run this tool (the results are not on the Pis):
  python3 tools/bot_elo.py [--results DIR]

Method (all of it in the header of bot_elo.txt):
 1. Every finished game (WIN, LOSS, DRAW; errors and cancelled games are left out) is one
    result of a "cell": a bot at a depth. A fixed-depth bot's cell is its Depth. An
    iterative-deepening bot ran with a move budget and a large Depth: its cell is the mean
    depth it completed in that run (the summary's "OUR ID ... mean depth"), rounded.
 2. Opponents of known strength: "Stockfish N" and "Fairy-SF N" are N (their UCI_Elo
    strength setting: a target, not a measured rating). Opponents that are our own bots
    are cells too, so games between the bots tie the cells together.
 3. Each cell's rating solves expected score = actual score (logistic Elo, 400 scale) over
    its games, every opponent at its rating; the Stockfish ratings stay fixed and the cells
    are solved again until nothing moves (a Bradley-Terry fit anchored on Stockfish). One
    virtual draw against the cell's average opponent keeps a 100% or 0% score finite.
 4. A per-depth model where the runs do not reach: Elo(bot, d) = A(bot) + K * ln(d), fitted
    by weighted least squares (weight: games) over the rated cells; a bot without rated
    cells takes the offset of the bot it shares an evaluation with (named in the table).
 5. Each table entry: the model, pulled toward the cell's own rating by its games
    (n / (n + 20) of the way), made non-decreasing with depth (pool adjacent violators),
    rounded to 25. Labelled EST. on every screen.
 What the screens show (play_bots.c, play_bot_elo; lane bots-depth): a fixed-depth bot's entry at
 its depth; an iterative-deepening bot's at the depth it is expected to complete in its thinking
 time on the Pi 5 (the ladder times, never its 16-ply limit). The table stops at depth 10: past it
 the runs hold 23 games (the killer bot's cells at 11 and 12, none for a fixed-depth bot past 8), too
 few to trust the model there, so it is not extended; a deeper depth shows depth 10's entry as a
 floor ("+").
"""
import argparse
import math
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BOTS = [  # play_bots.c's order: strongest first; (name, fixed depth?, shares the evaluation of)
    ("pc_tb_killer_TT_ID_PV_SEE", False, None),
    ("pc_tb_MVV_LVA_TT_ID_PV_SEE", False, None),
    ("pc_tb_MVV_LVA_q_TT_ID_PV", False, None),
    ("pc_tb_MVV_LVA_q_TT", True, "pc_tb_MVV_LVA_q"),
    ("pc_tb_MVV_LVA_q", True, None),
    ("pc_tb_MVV_LVA", True, "pc_tb_base"),
    ("pc_tb_base", True, None),
    ("bot_v1", True, None),
]
MAX_DEPTH = 10   # the table's deepest depth (PLAY_DEPTH_MAX is 16: deeper shows depth 10's entry as "N+")
# Older names of the same functions in the earliest runs (renamed in search.c since).
ALIASES = {"bot_v1_make_move": "bot_v1", "bot_piece_sq_v1_make_move": "pc_tb_base",
           "piece_tables_MVV_LVA": "pc_tb_MVV_LVA"}
KNOWN = re.compile(r"^(?:Stockfish|Fairy-SF) (\d+)$")
PRIOR_GAMES = 20.0


def expected(a, b):
    return 1.0 / (1.0 + 10 ** ((b - a) / 400.0))


def parse_run(folder):
    summary = (folder / "summary.txt").read_text(errors="replace")
    games = folder / "games.tsv"
    if not games.exists():
        return None
    m = re.search(r"^Bot: (\S+)", summary, re.M)
    d = re.search(r"^Depth: (\d+)", summary, re.M)
    if not m or not d:
        return None
    bot = ALIASES.get(m.group(1), m.group(1))
    depth = int(d.group(1))
    budget = re.search(r"^Our move budget: (\d+) ms", summary, re.M)
    budget = int(budget.group(1)) if budget else 0
    # Per opponent block: the local opponent's depth and our completed ID depth.
    blocks = {}
    current = None
    for line in summary.splitlines():
        head = re.match(r"^(\S.*?): \d+ scored", line)
        if head:
            current = head.group(1)
            blocks[current] = {"opp_depth": None, "opp_budget": 0, "id_moves": 0, "id_depth": 0.0}
            continue
        if current is None:
            continue
        od = re.match(r"^\s+Opponent max depth: (\d+); budget: (\d+) ms", line)
        if od:
            blocks[current]["opp_depth"] = int(od.group(1))
            blocks[current]["opp_budget"] = int(od.group(2))
        our = re.match(r"^\s+OUR ID: (\d+) moves; mean depth ([\d.]+)", line)
        if our:
            blocks[current]["id_moves"] = int(our.group(1))
            blocks[current]["id_depth"] = float(our.group(2))
    rows = []
    lines = games.read_text(errors="replace").splitlines()
    if not lines:
        return None
    header = lines[0].split("\t")
    try:
        opp_i, res_i = header.index("opponent"), header.index("result")
    except ValueError:
        return None
    for line in lines[1:]:
        f = line.split("\t")
        if len(f) <= max(opp_i, res_i):
            continue
        result = f[res_i]
        if result not in ("WIN", "LOSS", "DRAW"):
            continue
        rows.append((f[opp_i], {"WIN": 1.0, "DRAW": 0.5, "LOSS": 0.0}[result]))
    return {"folder": folder.name, "bot": bot, "depth": depth, "budget": budget, "blocks": blocks, "games": rows}


def cell_of(bot, depth, budget, block, fixed):
    """The depth a game was played at: a fixed-depth bot's Depth; an ID bot's mean completed depth."""
    if fixed.get(bot, True):
        return depth
    if block and block["id_moves"] > 0 and block["id_depth"] > 0:
        return max(1, int(round(block["id_depth"])))
    if budget == 0:
        return depth          # no budget: the ID bot completes its Depth
    return None               # a budget and no depth reported: not placed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--results", default=str(ROOT.parents[2] / "chess_engine" / "bot_fight" / "results"))
    args = ap.parse_args()
    results = Path(args.results)
    if not results.is_dir():
        sys.exit(f"bot_elo: no results folder at {results}")
    names = [b[0] for b in BOTS]
    fixed = {b[0]: b[1] for b in BOTS}
    runs = [r for r in (parse_run(p) for p in sorted(results.iterdir()) if (p / "summary.txt").exists()) if r]
    # games: (cell, opponent: ("elo", N) or ("cell", cell), score)
    games = []
    skipped = defaultdict(int)
    for run in runs:
        if run["bot"] not in fixed:
            skipped["bot not in search.c: " + run["bot"]] += len(run["games"])
            continue
        for opponent, score in run["games"]:
            block = run["blocks"].get(opponent)
            cell = cell_of(run["bot"], run["depth"], run["budget"], block, fixed)
            if cell is None:
                skipped["no completed depth reported"] += 1
                continue
            known = KNOWN.match(opponent)
            if known:
                games.append(((run["bot"], cell), ("elo", int(known.group(1))), score))
                continue
            opp = ALIASES.get(opponent, opponent)
            if opp not in fixed or not block or block["opp_depth"] is None:
                skipped["opponent not placed: " + opponent] += 1
                continue
            if not fixed[opp] and block["opp_budget"] > 0:
                skipped["ID opponent with a budget (depth unknown)"] += 1
                continue
            games.append(((run["bot"], cell), ("cell", (opp, block["opp_depth"])), score))
    # 3. Anchored fit
    cells = sorted({g[0] for g in games} | {g[1][1] for g in games if g[1][0] == "cell"})
    by_cell = defaultdict(list)
    for cell, opp, score in games:
        by_cell[cell].append((opp, score))
        if opp[0] == "cell":
            by_cell[opp[1]].append((("cell", cell), 1.0 - score))
    anchored = set()
    frontier = {c for c in cells if any(o[0] == "elo" for o, _ in by_cell[c])}
    while frontier:  # cells connected to Stockfish through games
        anchored |= frontier
        frontier = {o[1] for c in frontier for o, _ in by_cell[c] if o[0] == "cell"} - anchored
    rating = {c: 1500.0 for c in anchored}

    def opp_rating(o):
        return float(o[1]) if o[0] == "elo" else rating[o[1]]

    for _ in range(400):
        moved = 0.0
        for c in anchored:
            played = by_cell[c]
            mean_opp = sum(opp_rating(o) for o, _ in played) / len(played)
            total = sum(s for _, s in played) + 0.5
            lo, hi = -1000.0, 4500.0
            for _ in range(60):
                mid = (lo + hi) / 2
                e = sum(expected(mid, opp_rating(o)) for o, _ in played) + expected(mid, mean_opp)
                lo, hi = (mid, hi) if e < total else (lo, mid)
            new = (lo + hi) / 2
            moved = max(moved, abs(new - rating[c]))
            rating[c] = new
        if moved < 0.05:
            break
    count = {c: len(by_cell[c]) for c in anchored}
    # 4. Model: Elo = A(bot) + K ln(d)
    rated = [(c, rating[c], count[c]) for c in anchored if c[0] in fixed and 1 <= c[1] <= 40]
    bots_rated = sorted({c[0] for c, _, _ in rated})
    # weighted least squares with one offset per rated bot and a shared K
    cols = len(bots_rated) + 1
    ata = [[0.0] * cols for _ in range(cols)]
    atb = [0.0] * cols
    for (bot, d), r, n in rated:
        x = [0.0] * cols
        x[bots_rated.index(bot)] = 1.0
        x[-1] = math.log(d)
        for i in range(cols):
            atb[i] += n * x[i] * r
            for j in range(cols):
                ata[i][j] += n * x[i] * x[j]
    # solve (Gauss-Jordan)
    m = [row[:] + [atb[i]] for i, row in enumerate(ata)]
    for i in range(cols):
        p = max(range(i, cols), key=lambda k: abs(m[k][i]))
        m[i], m[p] = m[p], m[i]
        for k in range(cols):
            if k != i and m[i][i]:
                f = m[k][i] / m[i][i]
                m[k] = [a - f * b for a, b in zip(m[k], m[i])]
    sol = [m[i][-1] / m[i][i] for i in range(cols)]
    K = sol[-1]
    offset = {b: sol[i] for i, b in enumerate(bots_rated)}
    for name, _, shares in BOTS:
        if name not in offset:
            if shares in offset:
                offset[name] = offset[shares]
            else:
                sys.exit(f"bot_elo: no rated games for {name} or {shares}")
    table = {}
    for name, _, _ in BOTS:
        values, weights = [], []
        for d in range(1, MAX_DEPTH + 1):
            model = offset[name] + K * math.log(d)
            n = count.get((name, d), 0)
            values.append(model if not n else (n * rating[(name, d)] + PRIOR_GAMES * model) / (n + PRIOR_GAMES))
            weights.append(n + PRIOR_GAMES)
        # 6. Never weaker one depth deeper: pool adjacent violators (weights: games + the prior)
        blocks = []
        for v, w in zip(values, weights):
            blocks.append([v, w, 1])
            while len(blocks) > 1 and blocks[-2][0] > blocks[-1][0]:
                v2, w2, c2 = blocks.pop()
                blocks[-1] = [(blocks[-1][0] * blocks[-1][1] + v2 * w2) / (blocks[-1][1] + w2), blocks[-1][1] + w2, blocks[-1][2] + c2]
        monotone = [b[0] for b in blocks for _ in range(b[2])]
        for d in range(1, MAX_DEPTH + 1):
            n = count.get((name, d), 0)
            table[(name, d)] = (int(round(monotone[d - 1] / 25.0)) * 25, n, rating.get((name, d)))
    total_games = len(games)
    # bot_elo.txt
    out = []
    out.append("# bot_elo.txt - ballpark Elo ESTIMATES for the eight bots of search.c, at each search depth.")
    out.append("# Generated by tools/bot_elo.py (python3 tools/bot_elo.py); do not edit by hand.")
    out.append(f"# Source: the user's match results, software/chess_engine/bot_fight/results: {len(runs)} runs read,")
    out.append(f"#   {total_games} finished games used (errors and cancelled games left out).")
    out.append("#   Skipped games: " + ("; ".join(f"{k} ({v})" for k, v in sorted(skipped.items())) or "none") + ".")
    out.append("# Known strengths: 'Stockfish N' and 'Fairy-SF N' opponents are taken as Elo N (their UCI_Elo")
    out.append("#   strength SETTING: a target, not a measured rating; the runs say so too). So these are")
    out.append("#   performance ratings on Stockfish's UCI_Elo scale, not FIDE or chess.com ratings.")
    out.append("# Cells: a fixed-depth bot at its Depth; an iterative-deepening bot at the mean depth it")
    out.append("#   completed under its move budget ('OUR ID ... mean depth', rounded). Older function names")
    out.append("#   in the earliest runs: " + ", ".join(f"{k} = {v}" for k, v in ALIASES.items()) + ".")
    out.append("# Fit: each cell's rating makes its expected score (logistic, 400) equal its score, opponents at")
    out.append("#   their ratings (Stockfish fixed, our own bots' cells solved together until stable), plus one")
    out.append("#   virtual draw against the cell's average opponent so 100%/0% stay finite.")
    out.append(f"# Per-depth model: Elo = A(bot) + K ln(depth), weighted least squares over the rated cells:")
    out.append(f"#   K = {K:.1f}; A = " + ", ".join(f"{b} {offset[b]:.0f}" for b, _, _ in BOTS) + ".")
    shared = ", ".join(f"{b} as {s}" for b, _, s in BOTS if s and b not in bots_rated)
    out.append("#   A bot without rated cells takes the A of the bot it shares an evaluation with: " +
               (shared or "none needed (every bot has rated cells)") + ".")
    out.append(f"# Entry: the model pulled toward the cell's own rating by n/(n+{PRIOR_GAMES:.0f}) (n: its games), then made")
    out.append("#   non-decreasing with depth (pool adjacent violators), rounded to 25.")
    out.append("# Shown (play_bots.c play_bot_elo): a fixed-depth bot at its depth; an iterative-deepening bot at the depth")
    out.append("#   it is expected to complete in its thinking time on the Pi 5 (never at its 16-ply limit). Past depth 10 the")
    out.append("#   runs are too few (the killer bot's cells at 11 and 12; no fixed-depth bot's past 8): the model is not")
    out.append("#   extended, and the depth-10 entry is shown as a floor, \"EST. 1575+\".")
    out.append("#")
    out.append("# bot\tdepth\test_elo\tgames\tcell_rating")
    for name, _, _ in BOTS:
        for d in range(1, MAX_DEPTH + 1):
            v, n, r = table[(name, d)]
            out.append(f"{name}\t{d}\t{v}\t{n}\t{'' if r is None else round(r)}")
    (ROOT / "visual_lab/play/bot_elo.txt").write_text("\n".join(out) + "\n")
    # bot_elo_data.h
    h = ["/* bot_elo_data.h - generated by tools/bot_elo.py from the bot_fight results; do not edit.",
         " * Ballpark Elo ESTIMATES (source and method: visual_lab/play/bot_elo.txt), play_bots.c's order,",
         " * depth 1 to PLAY_ELO_DEPTHS. */",
         "#ifndef PLAY_BOT_ELO_DATA_H", "#define PLAY_BOT_ELO_DATA_H",
         f"#define PLAY_ELO_DEPTHS {MAX_DEPTH}",
         f"static const short play_elo_table[{len(BOTS)}][PLAY_ELO_DEPTHS] = {{"]
    for name, _, _ in BOTS:
        h.append("    { " + ", ".join(str(table[(name, d)][0]) for d in range(1, MAX_DEPTH + 1)) + " },   /* " + name + " */")
    h.append("};")
    h.append("#endif")
    (ROOT / "visual_lab/play/bot_elo_data.h").write_text("\n".join(h) + "\n")
    print(f"bot_elo: {len(runs)} runs, {total_games} games, K {K:.1f}")
    for name, _, _ in BOTS:
        print(f"  {name:28s} " + " ".join(f"{table[(name, d)][0]:5d}" for d in range(1, MAX_DEPTH + 1)))
    for c in sorted(anchored):
        print(f"    cell {c[0]} d{c[1]}: {rating[c]:.0f} over {count[c]} games")


if __name__ == "__main__":
    main()

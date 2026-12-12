engine_bench_data - the positions the engine benchmark and the engine slides use (engine.md 2.2)

All of these come from the Chess Lab's own records in software/chess_engine (read only) and are written
by tools/engine_corpus.py (make engine_corpus), except plan.txt, which build/engine_bench --make-plan
writes (make engine_plan). They are committed so that every machine measures exactly the same positions.

  games.txt     23 games of the bot's 100-game match against Stockfish 17.1 (UCI_Elo 2000) of 2026-10-19
                (bot_fight/results/run_20261019_095032_69346_1): games 3, 8, 13 ... 98, and 31, 60 and 100,
                which hold en passant captures. One line a game: game <id> <White> <Black> <result>
                <book plies> <moves in UCI>. The slide engine_vectors replays game g038 to ply 14.
  plan.txt      the 1,000,000 positions of the benchmark's walk: whole subtrees below 44 sample positions of
                those games (entry <game> <ply> <depth> <count>). The tool checks every count at every start.
  ladder.txt    the 12 positions the bot's own search is timed on (the first four games after plies 12, 40,
                and 80 or twelve plies before the end): position <name> <moves from the start, in UCI>.
  ladder18.txt  the lab's 18 study positions of October (analysis/id_pv_20261018/data/positions.tsv) in the
                same form: make engine_ladder measures every bot of the registry on them for the bot slides.

The results go to config/engine_<kind>.txt (this machine's, never in git) and, for the Mac and the Pi 5,
to visual_lab/talk/data/engine_<kind>_<host>.txt (committed); visual_lab/talk/engine_results.c reads them.

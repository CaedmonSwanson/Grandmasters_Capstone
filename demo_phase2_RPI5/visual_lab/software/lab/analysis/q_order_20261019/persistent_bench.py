from pathlib import Path
import json,random,sys,time
import chess.pgn
P=Path(__file__).resolve().parent
sys.path.insert(0,str(P))
from games import Local
ROOT=P.parents[1]
jobs=[(v,game,r) for r in range(2) for game in [1,18,24] for v in ['quiet_control','killers','history','both']]
random.Random(19).shuffle(jobs)
with (P/'data/persistent_roots.jsonl').open('w') as f:
 for variant,game_id,repeat in jobs:
  with (ROOT/'bot_fight/results/run_20261019_020845_43861_1'/f'game_{game_id:03}.pgn').open() as source:game=chess.pgn.read_game(source)
  local=Local(variant)
  try:
   for ply,move in enumerate(game.mainline_moves()):
    if 10<=ply<26:
     row=local.command('go ignored 6 0');row.update(variant=variant,game=game_id,ply=ply,round=repeat)
     f.write(json.dumps(row)+'\n');f.flush()
    local.command('play '+move.uci())
    if ply>=25:break
  finally:local.close()
  print(variant,game_id,repeat,flush=True)

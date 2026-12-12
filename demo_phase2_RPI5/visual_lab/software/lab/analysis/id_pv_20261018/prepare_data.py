"""Read recorded games only. No engine analysis is started here."""
from pathlib import Path
import csv, hashlib, json, re
import chess

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
RESULTS=ROOT/'bot_fight/results'
selected={
 'run_20261018_020719_59066_2':'early / soft deadline',
 'run_20261018_043733_73362_2':'current / depth 6 vs TT',
 'run_20261018_044044_73362_3':'current / depth 6 vs q',
 'run_20261018_044508_73362_4':'current / 5 s vs SF',
 'run_20261018_045818_73362_8':'current / 1 s vs q',
 'run_20261018_050048_73362_9':'current / 0.5 s vs SF',
 'run_20261018_050700_73362_10':'current / 2 s vs SF',
}
games=[]; runs=[]; hashes={}; positions=[]
for run,label in selected.items():
 path=RESULTS/run
 summary=(path/'summary.txt').read_text()
 result_rows=list(csv.DictReader((path/'games.tsv').open(),delimiter='\t'))
 results={int(r['game']):r for r in result_rows}
 this=[]
 for file in sorted(path.glob('game_*.moves.tsv')):
  gameid=int(file.name.split('.')[0].split('_')[1])
  pgn=file.with_name(f'game_{gameid:03}.pgn')
  headers=dict(re.findall(r'^\[(\w+) "(.*)"\]$',pgn.read_text(),re.M))
  rows=list(csv.DictReader(file.open(),delimiter='\t'))
  board=chess.Board(); moves=[]; samples=[]; elapsed=0
  for r in rows:
   source=int(r['source']); ply=int(r['ply'])
   material=sum(len(board.pieces(pt,c))*v for c in chess.COLORS
                for pt,v in [(chess.KNIGHT,1),(chess.BISHOP,1),(chess.ROOK,2),(chess.QUEEN,4)])
   phase='endgame' if material<=8 else ('opening' if board.fullmove_number<=12 else 'middlegame')
   sample={k:float(r.get(k,0)) for k in ['seconds','engine_seconds','nodes','pruned','leaves','completed_depth','iteration_depth','overrun_seconds','last_iteration_seconds','budget_ms']}
   sample.update(ply=ply,source=source,uci=r['uci'],phase=phase,material=material,
                 pieces=len(board.piece_map()),legal=board.legal_moves.count(),elapsed=elapsed,
                 eval=int(r['eval_white_cp']) if r['eval_white_cp']!='NA' else None)
   samples.append(sample)
   move=chess.Move.from_uci(r['uci'])
   if move not in board.legal_moves: raise RuntimeError(f'Illegal recorded move {file}:{ply}')
   board.push(move);moves.append(r['uci']);elapsed+=float(r['seconds'])
  result=results.get(gameid,{})
  outcome=result.get('result','CANCELLED')
  game={'run':run,'id':gameid,'label':label,'opponent':headers.get('PlayerB'),
        'opening':headers.get('Opening'),'color':headers.get('PlayerAColor'),
        'outcome':outcome,'complete':outcome in ['WIN','DRAW','LOSS'],
        'headers':headers,'samples':samples,'moves':moves,'summary':result}
  games.append(game);this.append(game)
  hashes[str(file.relative_to(ROOT))]=hashlib.sha256(file.read_bytes()).hexdigest()
 runs.append({'run':run,'label':label,'summary':summary,'games':len(this),
              'complete':sum(g['complete'] for g in this)})

# Six independent games, three phases each, retaining full repetition history.
latest=[g for g in games if g['run']=='run_20261018_050700_73362_10' and g['complete']]
used=set();histories=set()
for g in latest:
 if len(used)==6:break
 candidates={p:[s for s in g['samples'] if s['source']==1 and s['phase']==p and s['legal']>=8
                and (p!='endgame' or s['pieces']>=6)] for p in ['opening','middlegame','endgame']}
 if not all(candidates.values()):continue
 for phase,ss in candidates.items():
  choices=ss[len(ss)//3:]+ss[:len(ss)//3]
  s=next(s for s in choices if ' '.join(g['moves'][:s['ply']-1]) not in histories)
  histories.add(' '.join(g['moves'][:s['ply']-1]))
  positions.append({'id':len(positions),'label':f'{phase}_g{g["id"]}_p{s["ply"]-1}',
    'phase':phase,'game':g['id'],'ply':s['ply']-1,'moves':' '.join(g['moves'][:s['ply']-1]),
    'source':g['run'],'legal':s['legal'],'pieces':s['pieces']})
 used.add(g['id'])
assert len(positions)==18
(HERE/'data/games.json').write_text(json.dumps(games,separators=(',',':')))
(HERE/'data/runs.json').write_text(json.dumps(runs,indent=2))
(HERE/'data/input_hashes.json').write_text(json.dumps(hashes,indent=2))
(HERE/'data/positions.json').write_text(json.dumps(positions,indent=2))
(HERE/'data/positions.tsv').write_text(''.join(f'{p["id"]}\t{p["label"]}\t{p["moves"]}\n' for p in positions))
# One full game history for persistent-context vs fresh-context replay.
for g in latest:
 if g['id']==min(used):
  (HERE/'data/replay.tsv').write_text(''.join(f'{i}\tgame_{g["id"]}_ply_{i}\t{" ".join(g["moves"][:i])}\n'
      for i in range(int(g['headers']['OpeningPlies']),len(g['moves']),2)))
  break
print(f'{len(games)} games ({sum(g["complete"] for g in games)} completed), 18 roots, replay prepared')

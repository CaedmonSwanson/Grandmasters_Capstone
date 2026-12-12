from pathlib import Path
import json,time,collections
import chess,chess.engine
P=Path(__file__).resolve().parent;ROOT=P.parents[1]
engine=chess.engine.SimpleEngine.popen_uci(str(ROOT/'opponents/vendor/stockfish-17.1/stockfish'))
engine.configure({'Threads':1,'Hash':128,'UCI_LimitStrength':False})
rows=[json.loads(x) for x in (P/'data/timed_2s.jsonl').read_text().splitlines()]
positions={int(x.split('\t')[0]):x.rstrip().split('\t')[2] for x in (P/'data/positions.tsv').read_text().splitlines()}
out=[]
with (P/'data/root_grades.jsonl').open('w') as f:
 for i,moves in positions.items():
  board=chess.Board()
  for move in moves.split():board.push_uci(move)
  side=board.turn
  engine.configure({'Clear Hash':None})
  info=engine.analyse(board,chess.engine.Limit(nodes=1000000))
  best_score=info['score'].pov(side).score(mate_score=100000);best=info['pv'][0].uci()
  cache={}
  for r in [r for r in rows if r['id']==i]:
   uci=r['move']
   if uci not in cache:
    engine.configure({'Clear Hash':None})
    info2=engine.analyse(board,chess.engine.Limit(nodes=500000),root_moves=[chess.Move.from_uci(uci)])
    cache[uci]=(info2['score'].pov(side).score(mate_score=100000),info2.get('depth'))
   chosen_score,chosen_depth=cache[uci]
   row={'id':i,'variant':r['variant'],'move':uci,'depth':r['depth'],'reference_move':best,'reference_score':best_score,'chosen_score':chosen_score,'loss_cp':max(0,best_score-chosen_score),'signed_loss_cp':best_score-chosen_score,'chosen_grade_depth':chosen_depth,'reference_depth':info.get('depth'),'reference_nodes':info.get('nodes')}
   f.write(json.dumps(row)+'\n');f.flush()
  print(i,'choices',len(cache),'reference depth',info.get('depth'),flush=True)
engine.quit()

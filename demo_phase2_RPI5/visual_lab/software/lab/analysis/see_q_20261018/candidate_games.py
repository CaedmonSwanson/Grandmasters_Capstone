from pathlib import Path
import concurrent.futures as cf,json,subprocess,time,traceback,sys
import chess,chess.engine,chess.pgn
P=Path(__file__).resolve().parent;ROOT=P.parents[1]
SF=ROOT/'opponents/vendor/stockfish-17.1/stockfish'
opening_rows=[x.split('\t') for x in (ROOT/'bot_fight/openings.tsv').read_text().splitlines() if x and not x.startswith('#')]
class Local:
 def __init__(self,variant='base'):
  self.p=subprocess.Popen([str(P/'bin'/f'{variant}_raw'/'bench'),'serve'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,bufsize=1)
 def command(self,s):
  self.p.stdin.write(s+'\n');self.p.stdin.flush();line=self.p.stdout.readline()
  if not line:raise RuntimeError(self.p.stderr.read())
  return json.loads(line)
 def close(self):
  try:self.p.stdin.write('quit\n');self.p.stdin.flush();self.p.wait(timeout=5)
  except Exception:self.p.kill();self.p.wait()
def one(job):
 ident,kind,oi,reverse=job;start=time.time();old='old';new='see'
 players=[kind,'old']
 if reverse:players.reverse()
 out={'id':ident,'kind':kind,'opening':oi,'white':players[0],'black':players[1],'budget_ms':250,'sf_threads':1,'start':start,'moves':[]}
 locals={who:Local(who if who not in ['old','see'] else 'base') for who in set(players)};sf=None
 try:
  if any(x.startswith('sf') for x in players):
   sf=chess.engine.SimpleEngine.popen_uci(str(SF));sf.configure({'Threads':1,'Hash':32,'UCI_LimitStrength':True,'UCI_Elo':int(next(x for x in players if x.startswith('sf'))[2:])})
  board=chess.Board();pgn=chess.pgn.Game();pgn.headers.update(Event='SEE quiescence pilot',White=players[0],Black=players[1]);node=pgn
  for uci in opening_rows[oi][1].split():
   move=chess.Move.from_uci(uci);assert move in board.legal_moves;board.push(move);[local.command('play '+uci) for local in locals.values()];node=node.add_variation(move);out['moves'].append({'uci':uci,'opening':True})
  for ply in range(240-len(board.move_stack)):
   if board.is_game_over() or board.is_repetition(3) or board.is_fifty_moves():break
   who=players[0 if board.turn else 1];t=time.perf_counter()
   if who.startswith('sf'):
    res=sf.play(board,chess.engine.Limit(time=1.0),info=chess.engine.INFO_ALL);move=res.move;row={'depth':res.info.get('depth'), 'nodes':res.info.get('nodes')}
   else:
    row=locals[who].command('go '+('see' if who=='see' else 'old')+' 20 250');assert row['ok'];move=chess.Move.from_uci(row['move'])
    # Raw counts arrays are empty and need not bloat move recordings.
    row={k:v for k,v in row.items() if not isinstance(v,list)}
   row.update(who=who,uci=move.uci(),elapsed=time.perf_counter()-t,ply=len(board.move_stack)+1)
   assert move in board.legal_moves,(who,move,board.fen())
   board.push(move);[local.command('play '+move.uci()) for local in locals.values()];node=node.add_variation(move);out['moves'].append(row)
  outcome=board.outcome();out['result']=outcome.result() if outcome else '1/2-1/2';out['termination']=str(outcome.termination) if outcome else ('threefold' if board.is_repetition(3) else '50move' if board.is_fifty_moves() else '240ply cap')
  pgn.headers['Result']=out['result'];(P/'games'/f'{ident:03}.pgn').write_text(str(pgn)+'\n')
 except Exception:out['error']=traceback.format_exc()
 finally:
  for local in locals.values():local.close()
  if sf:
   try:sf.quit()
   except Exception:pass
 out['seconds']=time.time()-start;(P/'games'/f'{ident:03}.json').write_text(json.dumps(out))
 return out
if __name__=='__main__':
 jobs=[]
 for kind,n in [('lazy',4),('lazy_prune',4)]:
  for oi in range(n):
   for rev in [0,1]:jobs.append((len(jobs)+101,kind,oi,rev))
 (P/'games/candidate_plan.json').write_text(json.dumps(jobs));print('START',len(jobs),'games',time.ctime(),flush=True)
 # Interleave opponents so a shortened run still covers all groups.
 jobs.sort(key=lambda j:(j[2],j[3],j[1]))
 with cf.ThreadPoolExecutor(max_workers=2) as ex:
  for out in ex.map(one,jobs):print(out['id'],out['kind'],out.get('result','ERROR'),round(out['seconds'],1),flush=True)
 print('DONE',time.ctime(),flush=True)

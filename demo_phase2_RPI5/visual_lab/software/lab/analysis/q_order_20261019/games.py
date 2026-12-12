from pathlib import Path
import concurrent.futures as cf, json, subprocess, time, traceback
import chess, chess.engine, chess.pgn
P=Path(__file__).resolve().parent
ROOT=P.parents[1]
SF=ROOT/'opponents/vendor/stockfish-17.1/stockfish'
OPENINGS=[x.split('\t') for x in (ROOT/'bot_fight/openings.tsv').read_text().splitlines() if x and not x.startswith('#')]
class Local:
    def __init__(self,variant):
        self.p=subprocess.Popen([str(P/'bin'/f'{variant}_raw/bench'),'serve'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,bufsize=1)
    def command(self,line):
        self.p.stdin.write(line+'\n');self.p.stdin.flush()
        result=self.p.stdout.readline()
        if not result:raise RuntimeError(self.p.stderr.read())
        return json.loads(result)
    def close(self):
        try:self.p.stdin.write('quit\n');self.p.stdin.flush();self.p.wait(timeout=5)
        except Exception:self.p.kill();self.p.wait()
def one(job,deadline):
    ident,a,b,oi,reverse=job
    players=[b,a] if reverse else [a,b]
    start=time.time()
    out={'id':ident,'kind':a+'_vs_'+b,'opening':oi,'white':players[0],'black':players[1],'budget_ms':2000,'sf_ms':2000,'sf_threads':1,'start':start,'moves':[]}
    locals={v:Local(v) for v in players if not v.startswith('sf')}
    sf=None
    try:
        if any(v.startswith('sf') for v in players):
            sf=chess.engine.SimpleEngine.popen_uci(str(SF))
            sf.configure({'Threads':1,'Hash':32,'UCI_LimitStrength':True,'UCI_Elo':2600})
        board=chess.Board();pgn=chess.pgn.Game()
        pgn.headers.update(Event='Q and quiet ordering ablation',White=players[0],Black=players[1],Opening=OPENINGS[oi][0])
        node=pgn
        for uci in OPENINGS[oi][1].split():
            move=chess.Move.from_uci(uci);assert move in board.legal_moves
            board.push(move)
            for local in locals.values():local.command('play '+uci)
            node=node.add_variation(move);out['moves'].append({'uci':uci,'opening':True})
        for _ in range(320-len(board.move_stack)):
            if time.time()>deadline:
                out['unfinished']=True;break
            if board.is_game_over() or board.is_repetition(3) or board.is_fifty_moves():break
            who=players[0 if board.turn else 1];t=time.perf_counter()
            if who.startswith('sf'):
                result=sf.play(board,chess.engine.Limit(time=2),info=chess.engine.INFO_ALL)
                move=result.move;row={'depth':result.info.get('depth'),'nodes':result.info.get('nodes')}
            else:
                row=locals[who].command('go ignored 32 2000');assert row['ok']
                move=chess.Move.from_uci(row['move'])
                row={k:v for k,v in row.items() if not isinstance(v,list)}
            row.update(who=who,uci=move.uci(),elapsed=time.perf_counter()-t,ply=len(board.move_stack)+1)
            assert move in board.legal_moves,(who,move,board.fen())
            board.push(move)
            for local in locals.values():local.command('play '+move.uci())
            node=node.add_variation(move);out['moves'].append(row)
            (P/'games'/f'{ident:03}.live.json').write_text(json.dumps(out))
        outcome=board.outcome()
        if out.get('unfinished'):out['result']='*';out['termination']='study deadline'
        elif outcome:out['result']=outcome.result();out['termination']=str(outcome.termination)
        elif board.is_repetition(3):out['result']='1/2-1/2';out['termination']='threefold'
        elif board.is_fifty_moves():out['result']='1/2-1/2';out['termination']='50move'
        else:out['result']='*';out['unfinished']=True;out['termination']='320 ply cap'
        pgn.headers['Result']=out['result']
        (P/'games'/f'{ident:03}.pgn').write_text(str(pgn)+'\n')
    except Exception:out['error']=traceback.format_exc()
    finally:
        for local in locals.values():local.close()
        if sf:
            try:sf.quit()
            except Exception:pass
    out['seconds']=time.time()-start
    (P/'games'/f'{ident:03}.json').write_text(json.dumps(out))
    return out
def phase(groups,workers,limit,start_id):
    jobs=[]
    for a,b,n in groups:
        for oi in range(n):
            for rev in [0,1]:jobs.append((start_id+len(jobs),a,b,oi,rev))
    jobs.sort(key=lambda j:(j[3],j[4],j[1],j[2]))
    (P/'games'/f'plan_{start_id}.json').write_text(json.dumps(jobs))
    deadline=time.time()+limit
    print('PHASE',start_id,'START',time.ctime(),'games',len(jobs),'limit',limit,flush=True)
    with cf.ThreadPoolExecutor(max_workers=workers) as ex:
        fs={ex.submit(one,j,deadline):j for j in jobs}
        for future in cf.as_completed(fs):
            r=future.result();print(r['id'],r['kind'],r.get('result','ERROR'),round(r['seconds'],1),r.get('error','')[-300:],flush=True)
    print('PHASE',start_id,'DONE',time.ctime(),flush=True)
if __name__=='__main__':
    phase([('both','see',4),('both','sf2600',4),('see','sf2600',4)],8,20*60,1)
    phase([('noq','both',3),('noq','sf2600',3)],8,10*60,101)

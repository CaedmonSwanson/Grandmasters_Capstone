from pathlib import Path
from collections import defaultdict,Counter
import json,statistics as st,random,math,csv,re
import chess,chess.pgn
P=Path(__file__).resolve().parent;ROOT=P.parents[1];D=P/'data'
def read(name):
    f=D/name
    return [json.loads(x) for x in f.read_text().splitlines()] if f.exists() else []
def groups(rows,key):
    d=defaultdict(list)
    for r in rows:d[r[key]].append(r)
    return d
def elo(p):
    if p<=0:return -1200
    if p>=1:return 1200
    return 400*math.log10(p/(1-p))
def interval(samples):
    x=sorted(samples)
    return [x[int(.025*len(x))],x[min(len(x)-1,int(.975*len(x)))]]
def speed_interval(a,b,cluster=3):
    ids=sorted(set(a)&set(b));clusters=sorted(set(i//cluster for i in ids));rng=random.Random(45319);values=[]
    for _ in range(5000):
        picked=[rng.choice(clusters) for _ in clusters]
        aa=sum(sum(a[i] for i in ids if i//cluster==c) for c in picked)
        bb=sum(sum(b[i] for i in ids if i//cluster==c) for c in picked)
        values.append(aa/bb)
    return interval(values)
def outcome_stats(rows,pair_key):
    scored=[r for r in rows if r.get('score') is not None]
    if not scored:return {'n':0}
    pair=groups(scored,pair_key);rng=random.Random(419);ps=[]
    blocks=list(pair.values())
    for _ in range(10000):
        sample=[r for _ in blocks for r in rng.choice(blocks)]
        ps.append(st.mean(r['score'] for r in sample))
    ci=interval(ps);s=st.mean(r['score'] for r in scored)
    n=len(blocks);z=1.96;denom=1+z*z/n
    center=(s+z*z/(2*n))/denom
    radius=z*math.sqrt(s*(1-s)/n+z*z/(4*n*n))/denom
    ci=[max(0,min(ci[0],center-radius)),min(1,max(ci[1],center+radius))]
    return {'n':len(scored),'wins':sum(r['score']==1 for r in scored),'draws':sum(r['score']==.5 for r in scored),'losses':sum(r['score']==0 for r in scored),'score':s,'score_ci':ci,'elo':elo(s),'elo_ci':[elo(x) for x in ci],'blocks':len(blocks),'complete_pairs':sum(len(b)==2 for b in blocks)}
raw=read('raw.jsonl')+read('control_raw.jsonl');rawg=groups(raw,'variant')
timings={}
for v,rs in rawg.items():
    by=groups(rs,'id');ts={i:st.median(r['cpu'] for r in a) for i,a in by.items()}
    timings[v]={'positions':len(by),'repeats':len(rs)//len(by),'cpu_seconds':sum(ts.values()),'position_times':ts,'main_nodes':sum(a[0]['nodes'] for a in by.values()),'scores':{i:a[0]['score'] for i,a in by.items()},'moves':{i:a[0]['move'] for i,a in by.items()}}
ref=timings['hist_see']['position_times']
for v,t in timings.items():
    t['speedup']=sum(ref.values())/t['cpu_seconds'];t['speedup_ci']=speed_interval(ref,t['position_times'])
    t['phase_seconds']={phase:sum(t['position_times'][i] for i in ids) for phase,ids in [('opening',range(0,18,3)),('middlegame',range(1,18,3)),('endgame',range(2,18,3))]}
comparisons={}
for a,b in [('hist_see','lazy_fullsee'),('lazy_fullsee','see'),('eager_selective','see'),('see','both'),('quiet_control','killers'),('quiet_control','history'),('quiet_control','both'),('killers','both'),('both','special_q'),('both','see_zero'),('both','two_killers'),('both','noq')]:
    aa=timings[a]['position_times'];bb=timings[b]['position_times'];rat=sum(aa.values())/sum(bb.values())
    comparisons[a+'_to_'+b]={'speedup':rat,'ci':speed_interval(aa,bb),'time_reduction':1-1/rat,'score_changes':[i for i in range(18) if timings[a]['scores'][i]!=timings[b]['scores'][i]]}
holdout={}
for v,rs in groups(read('holdout.jsonl'),'variant').items():
    by=groups(rs,'id');holdout[v]={'seconds':sum(st.median(x['cpu'] for x in a) for a in by.values()),'positions':len(by)}
if holdout:
    for v,t in holdout.items():t['speedup']=holdout['hist_see']['seconds']/t['seconds']
countrows=read('counts.jsonl')+read('control_counts.jsonl');counts={}
arraykeys=['q_calls','q_tree_depth','q_checks','q_tried','q_available','q_skipped','q_firstcut','q_see_reject','q_draw','q_terminal','q_standpat','q_cutoff','q_exhausted','q_timeout','iteration_q']
def quantile(a,p):
    total=sum(a);acc=0
    for i,n in enumerate(a):
        acc+=n
        if acc>=total*p:return i
    return 0
for v,rs in groups(countrows,'variant').items():
    o={k:[sum(r.get(k,[0]*128)[i] for r in rs) for i in range(128)] for k in arraykeys}
    n=sum(o['q_calls']);trees=o['q_calls'][0]
    o.update(total_q=n,trees=trees,mean_depth=sum(i*x for i,x in enumerate(o['q_calls']))/n if n else 0,mean_tree_size=n/trees if trees else 0,mean_tree_max=sum(i*x for i,x in enumerate(o['q_tree_depth']))/trees if trees else 0,p50=quantile(o['q_calls'],.5),p90=quantile(o['q_calls'],.9),max_depth=max((i for i,x in enumerate(o['q_calls']) if x),default=0),main_nodes=sum(r['nodes'] for r in rs),tt_hits=sum(r['tt_hits'] for r in rs),see_candidates=sum(r['see_candidates'] for r in rs),see_negative=sum(r['see_negative'] for r in rs))
    assert sum(o['q_available'])==sum(o['q_tried'])+sum(o['q_skipped'])+sum(o['q_see_reject'])
    assert sum(o['q_tree_depth'])==trees
    counts[v]=o
profiles={}
profrows=read('profiles.jsonl')+read('control_profiles.jsonl')
for v,rs in groups(profrows,'variant').items():
    fs=defaultdict(lambda:{'calls':0,'self_ns':0,'q_self_ns':0})
    for r in rs:
        for name,x in r['functions'].items():
            for k in fs[name]:fs[name][k]+=x[k]
    total=sum(x['self_ns'] for x in fs.values());q=sum(x['q_self_ns'] for x in fs.values())
    for x in fs.values():x.update(mean_self_ns=x['self_ns']/x['calls'] if x['calls'] else 0,percent=100*x['self_ns']/total)
    arr=lambda key:[sum(r.get(key,[0]*128)[i] for r in rs) for i in range(128)]
    o={'functions':dict(fs),'self_ns':total,'q_self_ns':q,'q_depth_ns':arr('q_depth_self_ns'),'q_iteration_ns':arr('q_iteration_self_ns'),'iteration_ns':arr('iteration_ns'),'profile_cpu':sum(r['cpu'] for r in rs),'profile_wall':sum(r['wall'] for r in rs)}
    assert abs(sum(o['q_depth_ns'])-q)<20,(v,sum(o['q_depth_ns']),q)
    if v=='noq':assert q==0
    profiles[v]=o
    with (D/f'exclusive_{v}.csv').open('w') as f:
        w=csv.writer(f);w.writerow(['function','calls','self_ns_per_call','self_total_ns','share_percent','within_q_self_ns'])
        for n,x in sorted(fs.items(),key=lambda kv:-kv[1]['self_ns']):w.writerow([n,x['calls'],x['mean_self_ns'],x['self_ns'],x['percent'],x['q_self_ns']])
timed={}
tr=read('timed_2s.jsonl')
grades=groups(read('root_grades.jsonl'),'variant')
for v,rs in groups(tr,'variant').items():
    byid={r['id']:r for r in rs};refid={r['id']:r for r in tr if r['variant']=='hist_see'}
    o={'n':len(rs),'mean_depth':st.mean(r['depth'] for r in rs),'mean_nodes':st.mean(r['nodes'] for r in rs),'mean_cpu':st.mean(r['cpu'] for r in rs),'mean_wall':st.mean(r['wall'] for r in rs),'depths':{i:r['depth'] for i,r in byid.items()},'deeper':sum(r['depth']>refid[i]['depth'] for i,r in byid.items()),'same':sum(r['depth']==refid[i]['depth'] for i,r in byid.items()),'shallower':sum(r['depth']<refid[i]['depth'] for i,r in byid.items())}
    gr=grades.get(v,[])
    if gr:o.update(grade_n=len(gr),mean_capped_loss_cp=st.mean(min(1000,r['loss_cp']) for r in gr),large_loss_count=sum(r['loss_cp']>100 for r in gr),negative_grade_noise=sum(r['signed_loss_cp']<0 for r in gr),exact_reference_moves=sum(r['move']==r['reference_move'] for r in gr))
    timed[v]=o
ui={}
for bot,rs in groups(read('ui.jsonl'),'variant').items():
    times={m:sum(st.median(r['search_seconds'] for r in a) for a in groups(rows,'id').values()) for m,rows in groups(rs,'mode').items()}
    ui[bot]={'seconds':times,'after_inline_speedup':times['default']/times['after_inline'],'nohooks_speedup':times['default']/times['nohooks']}
recent=[];phase_rows=[]
RUNS=['run_20261019_014944_43262_2','run_20261019_015210_43262_3','run_20261019_020131_43262_5','run_20261019_020845_43861_1']
for run in RUNS:
    d=ROOT/'bot_fight/results'/run
    bot=(d/'run.meta').read_text().splitlines()[0]
    meta=(d/'summary.txt').read_text();budget=int(re.search(r'Our move budget: (\d+)',meta).group(1))
    rows=list(csv.DictReader((d/'games.tsv').open(),delimiter='\t'))
    for opp,rs in groups(rows,'opponent').items():
        valid=[]
        for r in rs:
            if r['result'] not in ['WIN','DRAW','LOSS']:continue
            game_id=int(r['game']);path=d/f'game_{game_id:03}.pgn'
            with path.open() as f:game=chess.pgn.read_game(f)
            if not game or game.headers.get('Result') not in ['1-0','0-1','1/2-1/2']:continue
            r=dict(r,score={'WIN':1,'DRAW':.5,'LOSS':0}[r['result']],pair=game.headers.get('OpeningSlot',r['opening']))
            valid.append(r)
            moves_path=d/f'game_{game_id:03}.moves.tsv'
            if moves_path.exists():
                mrows=list(csv.DictReader(moves_path.open(),delimiter='\t'));board=chess.Board()
                for m in mrows:
                    source=int(m['source'])
                    material=sum(len(board.pieces(pt,c))*w for pt,w in [(2,1),(3,1),(4,2),(5,4)] for c in chess.COLORS)
                    phase='endgame' if material<=8 else 'opening' if board.fullmove_number<=12 else 'middlegame'
                    if source:
                        phase_rows.append({'run':run,'game':game_id,'opponent':opp,'source':source,'phase':phase,'seconds':float(m['seconds']),'nodes':int(m['nodes']),'depth':int(m['completed_depth']),'last_iteration_seconds':float(m['last_iteration_seconds']),'overrun':float(m['overrun_seconds'])})
                    board.push_uci(m['uci'])
        out=outcome_stats(valid,'pair');out.update(run=run,bot=bot,opponent=opp,budget_ms=budget,cancelled_run='CANCELLED' in meta.splitlines()[0])
        recent.append(out)
newgames=[]
for f in sorted((P/'games').glob('[0-9][0-9][0-9].json')):
    r=json.loads(f.read_text());r['file']=f.name;newgames.append(r)
matches={}
for kind,rs in groups(newgames,'kind').items():
    a=kind.split('_vs_')[0];scores=[]
    for r in rs:
        if r.get('error') or r.get('unfinished') or r.get('result') not in ['1-0','0-1','1/2-1/2']:continue
        result=r['result'];score=.5 if result=='1/2-1/2' else int((result=='1-0')==(r['white']==a))
        scores.append(dict(r,score=score))
    out=outcome_stats(scores,'opening');out.update(errors=sum('error' in r for r in rs),unfinished=sum(bool(r.get('unfinished')) for r in rs),scheduled_finished=len(rs))
    matches[kind]=out
validation={}
rawindex={(r['variant'],r['id']):r for r in raw}
for v,rs in groups(countrows+profrows,'variant').items():
    validation[v]=[r['id'] for r in rs if r['score']!=rawindex[v,r['id']]['score'] or r['move']!=rawindex[v,r['id']]['move']]
assert all(not x for x in validation.values()),validation
summary={'raw':timings,'comparisons':comparisons,'holdout':holdout,'counts':counts,'profile':profiles,'timed':timed,'ui':ui,'recent':recent,'recent_move_rows':len(phase_rows),'new_matches':matches,'new_finished_games':sum(v['n'] for v in matches.values()),'new_game_errors':sum('error' in r for r in newgames),'validation':validation}
(D/'summary.json').write_text(json.dumps(summary,indent=2))
(D/'recent_moves.json').write_text(json.dumps(phase_rows))
print('RAW',[(v,round(x['speedup'],2)) for v,x in timings.items()])
print('MATCHES',matches)
print('RECENT',[(r['opponent'],r['budget_ms'],r['n'],r.get('elo'),r.get('elo_ci')) for r in recent])

from pathlib import Path
from collections import defaultdict,Counter
import json,statistics as st,csv,math,random
import chess
P=Path(__file__).resolve().parent
D=P/'data'
def read(n):
 f=D/n
 return [json.loads(x) for x in f.read_text().splitlines()] if f.exists() else []
def group(rs,key):
 d=defaultdict(list)
 for r in rs:d[r[key]].append(r)
 return d
def addarr(rs,k):return [sum(r.get(k,[0]*128)[i] for r in rs) for i in range(128)]
def quantile(a,p):
 total=sum(a);acc=0
 for i,x in enumerate(a):
  acc+=x
  if acc>=total*p:return i
 return 0
def boot_ratio(a,b):
 rng=random.Random(453);s=[]
 for _ in range(4000):
  ids=[rng.randrange(len(a)) for _ in a];s.append(sum(a[i] for i in ids)/sum(b[i] for i in ids))
 s.sort();return [s[100],s[3899]]
raw=read('confirm_d6.jsonl')+read('confirm_combo_d6.jsonl');groups=group(raw,'variant')
old=group(groups['old'],'id');ref={i:st.median(r['cpu'] for r in rs) for i,rs in old.items()}
results={}
for v,rs in groups.items():
 byid=group(rs,'id');times={i:st.median(r['cpu'] for r in a) for i,a in byid.items()};ids=sorted(ref.keys()&times.keys());a=[ref[i] for i in ids];b=[times[i] for i in ids]
 diffs=[{'id':i,'old':old[i][0]['score'],'new':byid[i][0]['score'],'old_move':old[i][0]['move'],'new_move':byid[i][0]['move']} for i in ids if old[i][0]['score']!=byid[i][0]['score']]
 changes=[i for i in ids if old[i][0]['move']!=byid[i][0]['move']]
 results[v]={'n':len(rs),'cpu_seconds':sum(b),'speedup':sum(a)/sum(b),'median_position_speedup':st.median(x/y for x,y in zip(a,b)),'interval':boot_ratio(a,b),'position_times':times,'score_differences':diffs,'move_changes':changes}
counts=read('counts_d6.jsonl')+read('counts_candidates_d6.jsonl');counts=[r for r in counts if r['variant'] not in ['lazy','lazy_prune']]+read('counts_lazy_corrected.jsonl')
cg=group(counts,'variant');stats={}
for v,rs in cg.items():
 o={k:addarr(rs,k) for k in ['q_calls','q_tree_depth','q_checks','q_tried','q_available','q_skipped','q_firstcut','q_see_reject','q_draw','q_terminal','q_standpat','q_cutoff','q_exhausted','q_timeout','iteration_q']}
 n=sum(o['q_calls']);o.update(total_q=n,root_q=o['q_calls'][0],mean_depth=sum(i*x for i,x in enumerate(o['q_calls']))/n,p90_depth=quantile(o['q_calls'],.9),p99_depth=quantile(o['q_calls'],.99),max_depth=max(i for i,x in enumerate(o['q_calls']) if x),root_no_child=o['q_tree_depth'][0]/sum(o['q_tree_depth']),mean_tree_max=sum(i*x for i,x in enumerate(o['q_tree_depth']))/sum(o['q_tree_depth']))
 o['main_nodes']=sum(r['nodes'] for r in rs);o['tt_hits']=sum(r['tt_hits'] for r in rs)
 for k in ['order_nodes','order_changed','see_candidates','see_negative']:o[k]=sum(r.get(k,0) for r in rs)
 stats[v]=o
profiles=read('profiles_attributed_d6.jsonl');profiles=[r for r in profiles if r['variant']!='lazy']+read('profiles_lazy_corrected.jsonl');pg=group(profiles,'variant');timings={}
for v,rs in pg.items():
 fs={}
 for r in rs:
  for n,f in r['functions'].items():
   out=fs.setdefault(n,{'calls':0,'self_ns':0,'q_self_ns':0})
   for k in out:out[k]+=f[k]
 total=sum(f['self_ns'] for f in fs.values());qt=sum(f['q_self_ns'] for f in fs.values())
 for f in fs.values():f['mean_self_ns']=f['self_ns']/f['calls'] if f['calls'] else 0;f['percent']=100*f['self_ns']/total
 timings[v]={'functions':fs,'total_self_ns':total,'q_self_ns':qt,'depth_ns':addarr(rs,'q_depth_self_ns'),'iteration_ns':addarr(rs,'q_iteration_self_ns'),'instrumented_cpu':sum(r['cpu'] for r in rs),'instrumented_wall':sum(r['wall'] for r in rs)}
 assert abs(sum(timings[v]['depth_ns'])-qt)<10
 with (D/f'exclusive_functions_{v}.csv').open('w') as f:
  w=csv.writer(f);w.writerow(['function','calls','self_total_ns','self_average_ns','share_percent','q_region_self_ns'])
  for n,x in sorted(fs.items(),key=lambda kv:-kv[1]['self_ns']):w.writerow([n,x['calls'],x['self_ns'],x['mean_self_ns'],x['percent'],x['q_self_ns']])
patches={}
for f in (P/'patches').glob('*.patch'):
 ls=f.read_text().splitlines();adds=sum(x.startswith('+') and not x.startswith('+++') for x in ls);dels=sum(x.startswith('-') and not x.startswith('---') for x in ls);patches[f.stem]={'added':adds,'removed':dels,'changed_total':adds+dels}
games=[json.loads(f.read_text()) for f in sorted((P/'games').glob('[0-9]*.json'))];gg=group(games,'kind');matches={}
for kind,rs in gg.items():
 who='see' if kind=='h2h' else kind.split('_sf')[0];w=d=l=0;depths=[];phases=defaultdict(list)
 for r in rs:
  if r.get('error'):continue
  result=r['result'];score=.5 if result=='1/2-1/2' else int((result=='1-0')==(r['white']==who));w+=score==1;d+=score==.5;l+=score==0
  board=chess.Board()
  for m in r['moves']:
   material=sum(len(board.pieces(pt,side))*weight for pt,weight in [(chess.KNIGHT,1),(chess.BISHOP,1),(chess.ROOK,2),(chess.QUEEN,4)] for side in chess.COLORS)
   phase='endgame' if material<=8 else ('opening' if board.fullmove_number<=12 else 'middlegame')
   if m.get('who')==who:depths.append(m.get('depth',0));phases[phase].append(m.get('depth',0))
   board.push_uci(m['uci'])
 matches[kind]={'n':len(rs),'wins':w,'draws':d,'losses':l,'errors':sum('error' in r for r in rs),'score_pct':100*(w+.5*d)/(w+d+l) if w+d+l else 0,'median_depth':st.median(depths) if depths else 0,'phase_depth':{k:st.mean(v) for k,v in phases.items()},'move_samples':len(depths),'seconds':sum(r['seconds'] for r in rs)}
# Measure timing consistency: instrumentation cannot change fixed-depth decisions.
validation={}
for v in ['old','see','lazy']:
 baseline={r['id']:r for r in groups[v]}
 validation[v]={'profile_score_mismatches':[r['id'] for r in pg[v] if baseline[r['id']]['score']!=r['score']], 'count_score_mismatches':[r['id'] for r in cg[v] if baseline[r['id']]['score']!=r['score']]}
holdout=group(read('holdout_d6.jsonl'),'variant');holdout_summary={}
if holdout:
 oldh=group(holdout['old'],'id')
 for v,rs in holdout.items():
  vg=group(rs,'id');ids=sorted(vg.keys()&oldh.keys())
  holdout_summary[v]={'speedup':sum(st.median(x['cpu'] for x in oldh[i]) for i in ids)/sum(st.median(x['cpu'] for x in vg[i]) for i in ids),'positions':len(ids),'score_changes':[i for i in ids if oldh[i][0]['score']!=vg[i][0]['score']],'move_changes':[i for i in ids if oldh[i][0]['move']!=vg[i][0]['move']]}
timed=group(read('timed_roots.jsonl'),'variant');timed_summary={}
if timed and 'old' in timed:
 tb={(r['id'],r['round']):r for r in timed['old']}
 for v,rs in timed.items():
  matched=[(tb[(r['id'],r['round'])],r) for r in rs if (r['id'],r['round']) in tb]
  timed_summary[v]={'n':len(rs),'mean_depth':st.mean(r['depth'] for r in rs),'deeper':sum(b['depth']>a['depth'] for a,b in matched),'same':sum(b['depth']==a['depth'] for a,b in matched),'shallower':sum(b['depth']<a['depth'] for a,b in matched),'mean_depth_delta':st.mean(b['depth']-a['depth'] for a,b in matched) if matched else 0,'max_overrun_ms':max(r['wall']*1000-1000 for r in rs),'at_cap':sum(r['depth']==12 for r in rs)}
worker={}
for v in ['old','see']:
 ws=read('ui_'+v+'.jsonl');wg=group(ws,'id')
 worker[v]={'n':len(ws),'search_seconds':sum(st.median(r['search_seconds'] for r in a) for a in wg.values()),'score_mismatches':[r['id'] for r in ws if r['score']!=next(x['score'] for x in groups[v] if x['id']==r['id'])]}
phase_speed={}
for phase,ids in [('opening',range(0,18,3)),('middlegame',range(1,18,3)),('endgame',range(2,18,3))]:
 a=sum(results['old']['position_times'][i] for i in ids);b=sum(results['see']['position_times'][i] for i in ids)
 phase_speed[phase]={'old_seconds':a,'see_seconds':b,'speedup':a/b}
summary={'phase_speed':phase_speed,'worker':worker,'timed':timed_summary,'holdout':holdout_summary,'raw':results,'counts':stats,'profile':timings,'patches':patches,'matches':matches,'validation':validation,'game_count':len(games),'raw_repeats':4,'positions':18}
(D/'summary.json').write_text(json.dumps(summary,indent=2))
for v,r in results.items():print(v,round(r['speedup'],3),'95% positions CI',list(map(lambda x:round(x,3),r['interval'])),'score changes',len(r['score_differences']),'move changes',len(r['move_changes']))
for v in ['old','see','lazy']:
 t=timings[v];q=stats[v];print(v,'self seconds',t['total_self_ns']/1e9,'Q%',100*t['q_self_ns']/t['total_self_ns'],'Q calls',q['total_q'],'mean depth',q['mean_depth'],'SEE%',sum(x['self_ns'] for k,x in t['functions'].items() if k.startswith('SEE_') and k!='SEE_Quiesce' or k.startswith('Static_'))/t['total_self_ns']*100)
print('patches',patches);print('games',matches)

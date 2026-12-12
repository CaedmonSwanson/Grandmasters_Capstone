"""Summarize logs, separate operation counts from optimized elapsed time."""
from pathlib import Path
from collections import Counter,defaultdict
import json,re,csv
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
H=Path(__file__).resolve().parent; D=H/'data'; C=H/'charts'
def load(n):return json.loads((D/n).read_text())
def rows(n):return [json.loads(l) for l in (D/(n+'.jsonl')).read_text().splitlines()]
def save(n,v):(D/n).write_text(json.dumps(v,indent=2))
def total(rs,k):return sum(r[k] for r in rs)
def pct(a,b):return 100*a/b if b else 0
plt.rcParams.update({'figure.facecolor':'#0c171b','axes.facecolor':'#0c171b','savefig.facecolor':'#0c171b','text.color':'#e5eee8','axes.labelcolor':'#c9dad4','xtick.color':'#a6bdb3','ytick.color':'#a6bdb3','axes.edgecolor':'#34474b','grid.color':'#293e43','font.size':11,'axes.titleweight':'bold','axes.spines.top':False,'axes.spines.right':False})
green='#74e3a0';orange='#ffc477';blue='#77b9ee';red='#f38383';purple='#c3a1ef'
def out(name,fig):
 fig.savefig(C/(name+'.svg'),bbox_inches='tight');fig.savefig(C/(name+'.png'),dpi=150,bbox_inches='tight');plt.close(fig)
variants=['raw_q','raw_tt','raw_id','lean_id','qfilter_id','combined_id','no_pv_id','no_hash_id']
bench={v:[rows(f'{v}_d6_r{r}') for r in range(3)] for v in variants}
stats={v:{'seconds':[total(rs,'wall') for rs in rounds], 'median':float(np.median([total(rs,'wall') for rs in rounds])), 'nodes':total(rounds[0],'nodes')} for v,rounds in bench.items()}
base=stats['raw_id']['median']
for v,s in stats.items():
 s['speed_vs_id']=base/s['median']
 s['changed_scores']=[a['id'] for a,b in zip(bench['raw_id'][0],bench[v][0]) if a['score']!=b['score']]
 s['changed_moves']=[a['id'] for a,b in zip(bench['raw_id'][0],bench[v][0]) if a['move']!=b['move']]
counts=rows('counts_id'); oldcounts=rows('counts_q')
func=Counter();oldfunc=Counter()
for r in counts:func.update(r['functions'])
for r in oldcounts:oldfunc.update(r['functions'])
metrics={k:sum(r[k] for r in counts) for k in ['nodes','hits','probes','safe','matches','deep','hash_order','pv_order','q_generated','q_standpat','q_incheck']}
arrays={k:np.array([r[k] for r in counts],dtype=np.int64).sum(axis=0) for k in ['ab','q','remaining','tried','skipped','cuts','firstcuts','qtried']}
# Attribute only sampled work inside a bot call; drop launch/setup/allocator frames.
text=(D/'sample.txt').read_text();graph=text.split('Call graph:\n',1)[1].split('Total number in stack',1)[0]
stack=[];nodes=[]
for line in graph.splitlines():
 m=re.match(r'^([\s+!:|]+)(\d+)\s+(.+?)\s+\(in ([^)]+)\)',line)
 if not m:continue
 node={'indent':len(m[1]),'n':int(m[2]),'name':m[3],'children':[]}
 while stack and stack[-1]['indent']>=node['indent']:stack.pop()
 node['anc']=[a['name'] for a in stack]
 if stack:stack[-1]['children'].append(node)
 nodes.append(node);stack.append(node)
selftime=Counter();inclusive=Counter();qself=0;depthself=Counter();depthfunctions=Counter()
for n in nodes:
 ancestry=n['anc']+[n['name']]
 if not {'bot_make_move_TT_ID_PV','pc_tb_MVV_LVA_q_TT_ID_PV'} & set(ancestry):continue
 own=n['n']-sum(c['n'] for c in n['children']);assert own>=0
 selftime[n['name']]+=own
 for fn in set(ancestry):inclusive[fn]+=own
 # Tail-call optimization can erase generate_legal_moves' frame.
 if 'under_check_vectors' in ancestry and 'generate_legal_moves' not in ancestry:
  inclusive['generate_legal_moves']+=own
 if 'add_path_moves' in ancestry and 'generate_piece_moves' not in ancestry:
  inclusive['generate_piece_moves']+=own
 if 'Quiesce' in ancestry:qself+=own
 ply=ancestry.count('alpha_beta_minimax_TT')+ancestry.count('Quiesce')-(1 if 'Quiesce' in ancestry else 0)
 depthself[ply]+=own;depthfunctions[(ply,n['name'])]+=own
samples=sum(selftime.values());assert samples>1000
# Project counts and sampled shares onto raw suite runtime, not instrumented time.
chess_names=re.findall(r'^\s*(?:static\s+)?(?:void|bool|int|double|uint\d+_t|chess_move_undo_t)\s+(\w+)\s*\([^;]*?\)\s*\{',(H/'snapshot/chess.c').read_text(),re.M)
chess_calls=sum(func[n] for n in chess_names)
function_rows=[]
for name,n in func.most_common():
 if not n:continue
 function_rows.append({'name':name,'calls':n,'chess':name in chess_names,'per_1000_chess':n/chess_calls*1000 if name in chess_names else None,'self_pct':100*selftime[name]/samples,'inclusive_pct':100*inclusive[name]/samples,'self_ns_est':base*1e9*selftime[name]/samples/n,'inclusive_ns_est':base*1e9*inclusive[name]/samples/n})
with (D/'functions.csv').open('w') as f:
 w=csv.DictWriter(f,fieldnames=function_rows[0].keys());w.writeheader();w.writerows(function_rows)
# Per-depth iteration time, completed fixed-depth searches, and timed abort costs.
iterations=[sum(it['wall'] for r in bench['raw_id'][0] for it in r['iterations'] if it['depth']==d) for d in range(1,7)]
timed=rows('timed_250ms');abort=sum(it['wall'] for r in timed for it in r['iterations'] if not it['complete'])
replay={k:rows('replay_'+k) for k in ['fresh','persistent']}
replay_summary={k:{'seconds':total(v,'wall'),'nodes':total(v,'nodes'),'hits':total(v,'hits')} for k,v in replay.items()}
replay_summary['score_changes']=sum(a['score']!=b['score'] for a,b in zip(replay['fresh'],replay['persistent']))
replay_summary['move_changes']=sum(a['move']!=b['move'] for a,b in zip(replay['fresh'],replay['persistent']))
games=load('games.json');runs=load('runs.json');latest=[g for g in games if g['run'].endswith('_050700_73362_10')]
ss=[s for g in latest for s in g['samples'] if s['source']==1]
phases={}
for phase in ['opening','middlegame','endgame']:
 values=[s for s in ss if s['phase']==phase]; ds=[s['completed_depth'] for s in values]
 phases[phase]={'moves':len(values),'depth_mean':float(np.mean(ds)),'depth_median':float(np.median(ds)),'depth_p10':float(np.percentile(ds,10)),'depth_p90':float(np.percentile(ds,90)),'depth10_pct':pct(sum(d>=10 for d in ds),len(ds)),'seconds_mean':float(np.mean([s['seconds'] for s in values]))}
# Paired opening bootstrap: resample openings, preserving both colors.
rng=np.random.default_rng(453);wdl=[]
for opp in sorted(set(g['opponent'] for g in latest)):
 gg=[g for g in latest if g['opponent']==opp and g['complete']];clusters=defaultdict(list)
 for g in gg:clusters[g['opening']].append({'WIN':1,'DRAW':.5,'LOSS':0}[g['outcome']])
 cl=np.array([np.mean(v) for v in clusters.values()]);b=rng.choice(cl,(10000,len(cl))).mean(axis=1)
 wdl.append({'opponent':opp,'n':len(gg),'w':sum(g['outcome']=='WIN' for g in gg),'d':sum(g['outcome']=='DRAW' for g in gg),'l':sum(g['outcome']=='LOSS' for g in gg),'score':float(np.mean(cl)),'ci':[float(v) for v in np.percentile(b,[2.5,97.5])]})
# Charts.
fig,ax=plt.subplots(figsize=(10,4.7));vv=['raw_q','raw_tt','raw_id'];labels=['Old q / depth 6','TT / depth 6','TT + ID + PV / depths 1–6']
for i,v in enumerate(vv):
 med=stats[v]['median'];ax.barh(i,med,color=[blue,orange,green][i],height=.58);ax.scatter(stats[v]['seconds'],[i]*3,s=18,color='#fff',zorder=3);ax.text(med+.3,i,f'{med:.2f} s',va='center')
ax.set_yticks(range(3),labels);ax.invert_yaxis();ax.set_xlim(0,32);ax.set_xlabel('Seconds to search the same 18 positions · dots = 3 repeated trials');ax.set_title('Ordering pays for the repeated shallow searches',loc='left',pad=18);out('speed',fig)
fig,axes=plt.subplots(1,2,figsize=(12,4.2),gridspec_kw={'width_ratios':[1,1.5]});axes[0].bar(range(1,7),iterations,color=green);axes[0].set_xlabel('Completed ID depth');axes[0].set_ylabel('Seconds, summed over 18 positions');axes[0].set_title('Where the iteration time goes',loc='left')
v=['no_hash_id','no_pv_id','raw_id','qfilter_id','lean_id'];lab=['No TT move ordering','No dedicated PV ordering','Current bot','Filter quiet moves before q-sort','Remove display estimate + PV clears']
axes[1].barh(lab,[stats[x]['median']/base for x in v],color=[orange,orange,green,blue,blue]);axes[1].axvline(1,color='#fff',lw=1,ls=':');axes[1].invert_yaxis();axes[1].set_xlabel('Time relative to current bot (lower is better)');axes[1].set_title('Measured changes, one at a time',loc='left');fig.tight_layout(w_pad=3);out('iterations',fig)
fig,axes=plt.subplots(1,2,figsize=(12,4.3));x=sorted(set((s['ply']+1)//2//5*5 for s in ss));xx=[];med=[];lo=[];hi=[]
for b in x:
 ds=[s['completed_depth'] for s in ss if (s['ply']+1)//2//5*5==b]
 if len(ds)<30:continue
 xx.append(b+2);med.append(np.median(ds));lo.append(np.percentile(ds,10));hi.append(np.percentile(ds,90))
axes[0].fill_between(xx,lo,hi,color=green,alpha=.2,label='10–90% move interval');axes[0].plot(xx,med,color=green,lw=2,label='Median');axes[0].set(xlabel='Full move number',ylabel='Last completed iteration depth',title='Depth rises as the board empties');axes[0].legend(frameon=False,fontsize=9)
ph=list(phases);axes[1].boxplot([[s['completed_depth'] for s in ss if s['phase']==p] for p in ph],tick_labels=ph,showfliers=False,patch_artist=True,boxprops={'facecolor':'#214735','edgecolor':green},medianprops={'color':orange},whiskerprops={'color':green},capprops={'color':green});axes[1].set(ylabel='Completed depth',title='Material-based phases · 2 s, 24 games');fig.tight_layout();out('game_depth',fig)
fig,axes=plt.subplots(1,2,figsize=(12,4.4));top=selftime.most_common(8);names=[n for n,v in top]+['Other'];values=[v/samples*100 for n,v in top]+[100-sum(v/samples*100 for n,v in top)]
axes[0].barh(names,values,color=[green]*8+[blue]);axes[0].invert_yaxis();axes[0].set_xlabel('% of sampled search time · self time, no overlap');axes[0].set_title('Function hotspots',loc='left')
axes[1].pie([qself,samples-qself],labels=['Quiescence + its helpers','Normal search + other'],colors=[orange,blue],autopct='%1.1f%%',startangle=90,textprops={'color':'#e5eee8'},wedgeprops={'width':.48,'edgecolor':'#0c171b'});axes[1].set_title('Where that same time originates');fig.tight_layout();out('hotspots',fig)
fig,axes=plt.subplots(1,2,figsize=(12,4.5));depth=np.arange(1,6);axes[0].bar(depth-.17,100*arrays['skipped'][1:6]/(arrays['tried'][1:6]+arrays['skipped'][1:6]),width=.34,color=green,label='Sibling moves skipped');axes[0].bar(depth+.17,100*arrays['firstcuts'][1:6]/np.maximum(1,arrays['cuts'][1:6]),width=.34,color=blue,label='Cutoffs on first tried move');axes[0].set(xlabel='Distance from root (ply), all ID iterations',ylabel='%',ylim=(0,105),title='Normal alpha–beta: local pruning');axes[0].legend(fontsize=8,frameon=False,loc='lower right')
ix=np.arange(1,41);axes[1].bar(ix,arrays['q'][1:41],color=orange,label='Quiescence entries');axes[1].bar(ix,arrays['ab'][1:41],bottom=arrays['q'][1:41],color=blue,label='Normal search entries');axes[1].set_yscale('log');axes[1].set(xlabel='Distance from root (ply)',ylabel='Recursive calls (log scale)',title='Depth 6 still has long tactical tails');axes[1].legend(fontsize=8,frameon=False);fig.tight_layout();out('pruning',fig)
fig,axes=plt.subplots(1,2,figsize=(12,4.1));col=[green,blue,orange,purple]
for row,c in zip(wdl,col):
 elo=int(row['opponent'].split()[-1]);axes[0].errorbar(elo,row['score']*100,yerr=[[100*(row['score']-row['ci'][0])],[100*(row['ci'][1]-row['score'])]],fmt='o',capsize=5,color=c)
axes[0].axhline(50,color='#80948d',ls=':',lw=1);axes[0].set(xlabel='Stockfish 17.1 target setting (not measured Elo)',ylabel='Our score % (win + ½ draw)',ylim=(0,100),title='160 completed games · 40 per target');axes[0].text(.02,.03,'Our bot: 2 s  |  Stockfish: 1 s',transform=axes[0].transAxes,color=orange)
for phase,c in zip(ph,[blue,orange,green]):
 v=sorted(s['seconds'] for s in ss if s['phase']==phase);axes[1].plot(v,np.arange(1,len(v)+1)/len(v)*100,label=phase,color=c)
axes[1].set(xlabel='Recorded move time (s)',ylabel='Cumulative % of moves',xlim=(1.99,2.10),title='Strict timer: narrow wall-time tail');axes[1].legend(frameon=False);fig.tight_layout();out('strength_timing',fig)
fig,ax=plt.subplots(figsize=(10,4));a=replay['fresh'];b=replay['persistent'];xx=[int(x['label'].split('_')[-1])/2+1 for x in a];ax.plot(xx,[x['wall'] for x in a],color=blue,label='Fresh context each recorded position');ax.plot(xx,[x['wall'] for x in b],color=green,label='Retain context between our turns');ax.set(xlabel='Full move number on recorded game 5',ylabel='Seconds at fixed depth 6',title='Between-turn reuse: one full recorded game');ax.legend(frameon=False);out('reuse',fig)
fig,ax=plt.subplots(figsize=(10,4.3));xx=np.arange(1,7);tot=np.array(iterations);rat=tot[1:]/tot[:-1];ax.plot(xx,tot,'o-',color=green);ax.set_yscale('log');ax.set(xlabel='Iteration depth',ylabel='Seconds (log scale), 18 positions',title='One more ply costs a variable multiplier, not 30× every time');
for i,r in enumerate(rat):ax.annotate(f'×{r:.1f}',(i+1.5,np.sqrt(tot[i]*tot[i+1])),xytext=(9,0),textcoords='offset points',color=orange)
out('depth_cost',fig)
# A non-overlapping sampled matrix: each CPU sample belongs to one cell.
groups=[('King safety',{'under_attack','under_check_vectors'}),('Piece generation',{'generate_piece_moves','add_path_moves','generate_legal_moves'}),('Move ordering',{'MVV_LVA_ordering'}),('Evaluation',{'piece_table_eval'}),('Make / undo / hash',{'make_bot_move','undo_bot_move','repetition_ep','zobrist_hash','set_square'}),('Search / other',set())]
bins=[(0,3),(4,5),(6,6),(7,8),(9,10),(11,14),(15,127)];mat=np.zeros((len(groups),len(bins)))
for (ply,name),n in depthfunctions.items():
 row=next((i for i,(_,names) in enumerate(groups[:-1]) if name in names),len(groups)-1)
 col=next(i for i,(lo,hi) in enumerate(bins) if lo<=ply<=hi)
 mat[row,col]+=100*n/samples
fig,ax=plt.subplots(figsize=(11,4.2));im=ax.imshow(mat,cmap='YlGn',aspect='auto',vmin=0,vmax=16)
ax.set_xticks(range(len(bins)),['0–3','4–5','6','7–8','9–10','11–14','15+']);ax.set_yticks(range(len(groups)),[g[0] for g in groups]);ax.set_xlabel('Distance from root in plies, including quiescence');ax.set_title('Where time goes at each depth · cells sum to 100%',loc='left',pad=15)
for i in range(len(groups)):
 for j in range(len(bins)):ax.text(j,i,f'{mat[i,j]:.1f}%',ha='center',va='center',fontsize=10,color='#fff' if mat[i,j]>9 else '#173528')
fig.colorbar(im,ax=ax,label='% of all sampled search time');out('depth_hotspots',fig)
summary={'bench':stats,'functions':function_rows,'metrics':metrics,'arrays':{k:v.tolist() for k,v in arrays.items()},'samples':samples,'self_samples':dict(selftime),'q_share':qself/samples,'sample_depth_self':dict(depthself),'iterations':iterations,'timed_abort_fraction':abort/total(timed,'wall'),'timed_wall':total(timed,'wall'),'timed_max_overrun':max(r['overrun'] for r in timed),'replay':replay_summary,'phases':phases,'wdl':wdl,'latest_moves':len(ss),'latest_our_seconds':sum(s['seconds'] for s in ss),'latest_opponent_seconds':sum(s['seconds'] for g in latest for s in g['samples'] if s['source']==2),'mean_overrun_ms':np.mean([s['overrun_seconds'] for s in ss])*1000,'p99_overrun_ms':np.percentile([s['overrun_seconds'] for s in ss],99)*1000,'ui_worker_wall':total(rows('ui_worker'),'wall'),'ui_search_wall':total(rows('ui_worker'),'cpu'),'chess_calls':chess_calls,'count_old_calls':dict(oldfunc),'all_games':len(games),'all_completed':sum(g['complete'] for g in games)}
save('summary.json',summary)
print(json.dumps({k:v for k,v in summary.items() if k not in ['functions','arrays','self_samples','count_old_calls']},indent=2))

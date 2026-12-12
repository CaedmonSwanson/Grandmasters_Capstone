from pathlib import Path
import json,numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
H=Path(__file__).resolve().parent;D=H/'data'
def rows(n):return [json.loads(x) for x in (D/(n+'.jsonl')).read_text().splitlines()]
def tm(n):return sum(x['wall'] for x in rows(n))
s=json.loads((D/'summary.json').read_text());base=s['bench']['raw_id']['median'];ref=rows('raw_id_d6_r0')
result={}
for mode in ['q_after2','q_after3']:
 totals=[tm(f'{mode}_d6_r{i}') for i in range(3)];r=rows(f'{mode}_d6_r0')
 result[mode]={'times':totals,'median':float(np.median(totals)),'score_differences':sum(x['score']!=y['score'] for x,y in zip(ref,r)),'move_differences':sum(x['move']!=y['move'] for x,y in zip(ref,r))}
reference=rows('raw_timed1s')
for mode in ['raw','q_after2','q_after3','q_quarter']:
 r=rows(mode+'_timed1s');result.setdefault(mode,{})
 result[mode]['mean_depth']=float(np.mean([x['done_depth'] for x in r]))
 result[mode]['higher']=sum(x['done_depth']>y['done_depth'] for x,y in zip(r,reference));result[mode]['lower']=sum(x['done_depth']<y['done_depth'] for x,y in zip(r,reference))
 result[mode]['changed_moves']=sum(x['move']!=y['move'] for x,y in zip(r,reference))
 if mode=='q_quarter':
  incomplete=0
  for x in r:
   elapsed=0;completed_q=False
   for it in x['iterations']:
    if elapsed>=.25 and it['complete']:completed_q=True
    elapsed+=it['wall']
   incomplete+=not completed_q
  result[mode]['no_completed_q_iteration']=incomplete
confirm=np.mean([tm('raw_positions_confirm'),tm('raw_positions_confirm2')])/tm('q_after3_positions_confirm')
hold=np.mean([tm('raw_holdout_confirm'),tm('raw_holdout_confirm2')])/tm('q_after3_holdout_confirm')
result['confirmation_speedup']=float(confirm);result['holdout_speedup']=float(hold)
r=rows('q_after3_holdout_confirm');ref=rows('raw_holdout_confirm');assert all(x['score']==y['score'] for x,y in zip(r,ref))
result['holdout_worst_speedup']=min(x['wall']/y['wall'] for x,y in zip(ref,r))
plt.rcParams.update({'figure.facecolor':'#0c171b','axes.facecolor':'#0c171b','savefig.facecolor':'#0c171b','text.color':'#e5eee8','axes.labelcolor':'#c9dad4','xtick.color':'#a6bdb3','ytick.color':'#a6bdb3','axes.edgecolor':'#34474b','font.size':11,'axes.spines.top':False,'axes.spines.right':False})
fig,axes=plt.subplots(1,2,figsize=(12,4.3));labels=['Q every iteration','Skip Q at depths 1–2','Skip Q at depths 1–3'];v=[base,result['q_after2']['median'],result['q_after3']['median']];axes[0].barh(labels,v,color=['#77b9ee','#ffc477','#74e3a0']);axes[0].invert_yaxis();axes[0].set(xlabel='Seconds to finish depth 6 / 18 roots',title='Fixed depth: a useful lead')
for i,n in enumerate(v):axes[0].text(n+.08,i,f'{n:.2f}',va='center')
axes[0].set_xlim(0,9)
a=[r['done_depth'] for r in reference];b=[r['done_depth'] for r in rows('q_after3_timed1s')];xx=np.arange(1,19);axes[1].plot(xx,a,'o-',color='#77b9ee',label='Q every iteration');axes[1].plot(xx,b,'s--',color='#74e3a0',label='Skip first 3 iterations');axes[1].set(xlabel='Benchmark position',ylabel='Completed depth in 1 second',title='Timed search: smaller improvement');axes[1].legend(frameon=False,fontsize=9);fig.tight_layout()
for ext in ['svg','png']:fig.savefig(H/'charts'/('q_warmup.'+ext),dpi=150,bbox_inches='tight')
table='<div class="scroll"><table><thead><tr><th>Policy</th><th>Depth-6 suite time</th><th>Mean completed depth / 1s</th><th>Higher / lower than baseline</th></tr></thead><tbody>'
for key,label in [('raw','Q every iteration'),('q_after2','Skip Q at depths 1–2'),('q_after3','Skip Q at depths 1–3'),('q_quarter','Skip Q until an iteration starts after 250ms')]:
 z=result[key];secs=f"{base:.2f}s" if key=='raw' else f"{z['median']:.2f}s" if 'median' in z else 'Timed policy only'
 table+=f"<tr><td>{label}</td><td>{secs}</td><td>{z['mean_depth']:.2f}</td><td>{z['higher']} / {z['lower']}</td></tr>"
table+='</tbody></table></div>'
result['html']=f'''<p><strong>Skipping the first few depths is worth a controlled trial; skipping the first quarter of the clock is not a good default as tested.</strong> I tried both in frozen copies. The table below separates fixed-depth speed from what actually finishes before a timer.</p>{table}
<figure><img src="charts/q_warmup.svg" alt="Quiescence warm-up experiments"><figcaption>Three depth-6 timing passes per fixed warm-up policy; one timed pass per policy. Each timed position starts with an empty TT, so this does not yet test the policy with between-move persistence.</figcaption></figure>
<p>With Q disabled for depths 1–3 and enabled from depth 4 onward, all 18 final depth-6 scores matched the normal bot. A fresh baseline–variant–baseline check confirmed <strong>{confirm:.2f}× throughput</strong> on this sample. Six additional positions from six other openings showed <strong>{hold:.2f}× throughput</strong>, again matching all final scores. One holdout position was about {(1/result['holdout_worst_speedup']-1)*100:.0f}% slower, so this is position-dependent.</p>
<p>The important nuance: the first three ordinary iterations cost only {100*sum(s['iterations'][:3])/sum(s['iterations']):.2f}% of the original depth-6 suite. Most of the observed gain therefore came from <strong>different PV/TT move ordering later</strong>, not simply eliminating early quiescence work. It could help some positions and hurt others. At one second, the depth-1–3 policy finished deeper on {result['q_after3']['higher']} roots and shallower on {result['q_after3']['lower']}; the mean rose only from {result['raw']['mean_depth']:.2f} to {result['q_after3']['mean_depth']:.2f}. Move quality has not been independently graded.</p>
<div class="callout"><strong>The quarter-time pitfall:</strong> {result['q_quarter']['no_completed_q_iteration']} of 18 searches did not finish any quiescence-enabled iteration. A cheap iteration can begin before 250ms, grow very large, then consume the remaining budget—or leave too little for the first Q iteration. The displayed depth can look respectable while the committed move is still based on static leaf evaluations.</div>
<p><strong>TT handling matters:</strong> the experiment retained early best-move hints but disabled score storage/reuse for the no-Q iterations using the existing safe-score gate. A static leaf score and a quiescence-backed score do not mean the same thing; reusing the former as an exact or bound entry in the latter search can invalidate the comparison.</p>
<p>My recommendation is to keep the main bot unchanged for the overnight baseline, then test a separate “skip Q at depths 1–3” variant. Require a Q-backed completed iteration before treating it as the normal-strength result, especially with tiny budgets or max depth ≤3. For a persistent TT, use an explicit score-validity policy for the evaluation regime. Do not toggle Q arbitrarily inside an in-progress iteration and assume the existing TT semantics still hold.</p>'''
(D/'q_warmup_summary.json').write_text(json.dumps(result,indent=2));print(json.dumps({k:v for k,v in result.items() if k!='html'},indent=2))

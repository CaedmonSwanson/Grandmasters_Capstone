from pathlib import Path
from collections import defaultdict
import json,html,math,statistics as st
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
from matplotlib.ticker import PercentFormatter
P=Path(__file__).resolve().parent;D=P/'data';S=json.loads((D/'summary.json').read_text())
R=S['raw'];C=S['counts'];T=S['profile'];A=S['comparisons'];U=S['timed']
BG='#0c141b';PANEL='#12202a';INK='#dce8ef';MUTED='#91a6b5';GRID='#28404e'
GREEN='#69dfac';BLUE='#79b5ff';AMBER='#f0bd70';RED='#f48695';PURPLE='#b5a4f4'
COLORS={'hist_see':MUTED,'hist_q':MUTED,'lazy_fullsee':BLUE,'see':AMBER,'both':GREEN,'killers':BLUE,'history':PURPLE,'noq':RED}
LABELS={'hist_see':'Before: full generation + full SEE sort','lazy_fullsee':'Postpone legal generation','see':'Selective SEE + postponed generation','both':'+ Killers and quiet history','quiet_control':'No quiet heuristic','killers':'Killers only','history':'History only','noq':'Quiescence OFF','q':'Current plain Q','special_q':'Tactical Q ordering','two_killers':'Two killers','see_zero':'SEE cutoff at zero'}
plt.rcParams.update({'font.family':'DejaVu Sans','font.size':11,'axes.spines.top':False,'axes.spines.right':False,'axes.labelcolor':INK,'text.color':INK,'xtick.color':MUTED,'ytick.color':INK,'axes.edgecolor':GRID,'axes.facecolor':BG,'figure.facecolor':BG,'grid.color':GRID,'svg.fonttype':'none','savefig.facecolor':BG,'legend.labelcolor':INK})
def save(fig,name):
    fig.tight_layout(pad=1.8)
    fig.savefig(P/'charts'/f'{name}.svg',bbox_inches='tight')
    fig.savefig(P/'charts'/f'{name}.png',dpi=150,bbox_inches='tight')
    plt.close(fig)
def chart(name,caption):return f'<figure><img loading="lazy" src="charts/{name}.svg" alt="{html.escape(caption)}"><figcaption>{caption}</figcaption><a class="download" href="charts/{name}.png">PNG</a> · <a class="download" href="charts/{name}.svg">SVG</a></figure>'
def pct(x):return f'{x*100:.1f}%'
def fmt(x):return f'{x:,.0f}'
def ratio(a,b):return R[a]['cpu_seconds']/R[b]['cpu_seconds']
def summ(v,k):return sum(C[v][k])

fig,ax=plt.subplots(figsize=(11,4.4))
vs=['hist_see','lazy_fullsee','see','both']
bars=ax.barh(range(4),[R[v]['cpu_seconds'] for v in vs],color=[COLORS[v] for v in vs],height=.58)
ax.set_yticks(range(4),[LABELS[v] for v in vs]);ax.invert_yaxis();ax.set_xlim(0,R['hist_see']['cpu_seconds']*1.23)
for b,v in zip(bars,vs):ax.text(b.get_width()+.12,b.get_y()+b.get_height()/2,f"{R[v]['cpu_seconds']:.2f}s  /  {R[v]['speedup']:.2f}×",va='center',fontweight='bold')
ax.set_xlabel('Uninstrumented CPU seconds · sum of per-position median repeats');ax.grid(axis='x',alpha=.6);ax.set_axisbelow(True)
ax.set_title('The full upgrade is about three times faster on this sample',loc='left',fontweight='bold',pad=17);save(fig,'ladder')

fig,ax=plt.subplots(figsize=(10.8,4.2))
vs=['quiet_control','killers','history','both'];x=np.arange(4);width=.34
base=R['quiet_control']['cpu_seconds'];h=S['holdout'];hbase=h['quiet_control']['seconds']
ax.bar(x-width/2,[base/R[v]['cpu_seconds'] for v in vs],width,color=GREEN,label='Primary: 18 fixed positions')
ax.bar(x+width/2,[hbase/h[v]['seconds'] for v in vs],width,color=BLUE,label='Holdout: 6 recent-game positions')
ax.axhline(1,color=MUTED,lw=1);ax.set_xticks(x,[LABELS[v] for v in vs]);ax.set_ylim(0,1.9);ax.set_ylabel('Speedup vs no quiet ordering');ax.legend(frameon=False,fontsize=10);ax.grid(axis='y',alpha=.6);ax.set_axisbelow(True)
ax.set_title('Killers and history help; their benefits overlap',loc='left',fontweight='bold',pad=17);save(fig,'quiet')

fig,axes=plt.subplots(2,1,figsize=(11,7))
limit=20
for v in ['hist_see','see','both']:
    calls=np.array(C[v]['q_calls']);times=np.array(T[v]['q_depth_ns']);xs=np.arange(limit+1)
    c=np.r_[calls[:limit],calls[limit:].sum()];t=np.r_[times[:limit],times[limit:].sum()]
    axes[0].plot(xs,100*c/calls.sum(),marker='o',ms=3,label=LABELS[v],color=COLORS[v])
    axes[1].plot(xs,100*t/times.sum(),marker='o',ms=3,label=LABELS[v],color=COLORS[v])
for ax,title in zip(axes,['Where Q calls occur','Where Q-region time is spent']):
    ax.set_title(title,loc='left',fontweight='bold',pad=12);ax.set_xticks(range(0,21,2),[str(x) if x<20 else '20+' for x in range(0,21,2)]);ax.set_xlim(-.3,20.3);ax.set_ylim(bottom=0);ax.yaxis.set_major_formatter(PercentFormatter());ax.grid(axis='y',alpha=.6)
axes[0].legend(frameon=False,fontsize=9);axes[1].set_xlabel('Extra ply beyond the ordinary search horizon · all axes are linear');save(fig,'q_depth')

fig,axes=plt.subplots(1,2,figsize=(11.5,4.5))
vs=['hist_see','see','both'];labels=['Before','Selective SEE','+ Quiet ordering']
bottom=np.zeros(3)
for key,name,color in [('q_standpat','Stand pat',GREEN),('q_cutoff','Cutoff after a child',BLUE),('q_exhausted','Candidates exhausted',AMBER),('q_terminal','Mate / stalemate',RED),('q_draw','Repetition',PURPLE)]:
    values=np.array([100*summ(v,key)/C[v]['total_q'] for v in vs]);axes[0].bar(range(3),values,bottom=bottom,color=color,label=name,width=.64);bottom+=values
axes[0].set_xticks(range(3),labels,fontsize=9);axes[0].set_ylim(0,100);axes[0].yaxis.set_major_formatter(PercentFormatter());axes[0].set_title('Why a Q call returns',loc='left',fontweight='bold');axes[0].legend(frameon=False,fontsize=8,loc='upper center',bbox_to_anchor=(.5,-.13),ncol=2)
bottom=np.zeros(3)
for key,name,color in [('q_tried','Actually searched',GREEN),('q_skipped','Skipped after a bound cutoff',BLUE),('q_see_reject','Rejected by selective SEE',RED)]:
    values=np.array([100*summ(v,key)/summ(v,'q_available') for v in vs]);axes[1].bar(range(3),values,bottom=bottom,color=color,label=name,width=.64);bottom+=values
axes[1].set_xticks(range(3),labels,fontsize=9);axes[1].set_ylim(0,100);axes[1].yaxis.set_major_formatter(PercentFormatter());axes[1].set_title('What happens to Q candidate moves',loc='left',fontweight='bold');axes[1].legend(frameon=False,fontsize=8,loc='upper center',bbox_to_anchor=(.5,-.13))
save(fig,'pruning')

def category(n):
    if n in ['Quiesce','SEE_Quiesce','Delta_Quiesce']:return 'Q loop itself'
    if n.startswith(('SEE_','Static_')):return 'SEE helpers'
    if n in ['generate_piece_moves','add_path_moves','generate_legal_moves','under_check_vectors','under_attack','get_attack_vectors','has_any_legal_move']:return 'Move generation + king safety'
    if n in ['piece_table_eval','material_eval']:return 'Position evaluation'
    if n in ['make_bot_move','undo_bot_move','set_square','repetition_ep','zobrist_hash']:return 'Make / undo / hash'
    return 'Main search + ordering + other'
categories=['Move generation + king safety','Q loop itself','SEE helpers','Position evaluation','Make / undo / hash','Main search + ordering + other']
cols=[BLUE,GREEN,RED,PURPLE,AMBER,MUTED]
fig,axes=plt.subplots(1,2,figsize=(11,4.9))
for ax,v in zip(axes,['hist_see','both']):
    totals=defaultdict(float)
    for n,x in T[v]['functions'].items():totals[category(n)]+=x['self_ns']
    ax.pie([totals[c] for c in categories],colors=cols,startangle=90,wedgeprops={'width':.31,'edgecolor':BG},autopct=lambda p:f'{p:.0f}%' if p>=5 else '',pctdistance=.84,textprops={'color':INK,'fontsize':10})
    ax.text(0,0,f"{100*T[v]['q_self_ns']/T[v]['self_ns']:.0f}%\ninside Q",ha='center',va='center',fontsize=17,fontweight='bold')
    ax.set_title('Before' if v=='hist_see' else 'Current best',fontweight='bold')
fig.legend(categories,loc='lower center',ncol=2,frameon=False,fontsize=9,bbox_to_anchor=(.5,-.035));save(fig,'costs')

fig,axes=plt.subplots(1,2,figsize=(11.3,4.2))
xs=np.arange(1,7);width=.24
for j,v in enumerate(['hist_see','see','both']):
    values=np.array(T[v]['q_iteration_ns'])[1:7];axes[0].bar(xs+(j-1)*width,100*values/values.sum(),width,color=COLORS[v],label=['Before','Selective SEE','+ Quiet ordering'][j])
    raw=[json.loads(x) for x in (D/'raw.jsonl').read_text().splitlines() if json.loads(x)['variant']==v]
    a=np.array([sum(r['iteration_ns'][i] for r in raw) for i in range(1,7)]);axes[1].bar(xs+(j-1)*width,100*a/a.sum(),width,color=COLORS[v])
for ax,title in zip(axes,['Share of Q time by ID iteration','Share of whole-search time by ID iteration']):
    ax.set_title(title,loc='left',fontweight='bold',fontsize=12);ax.set_xticks(xs);ax.set_xlabel('Completed iterative-deepening depth');ax.yaxis.set_major_formatter(PercentFormatter());ax.set_ylim(0,100);ax.grid(axis='y',alpha=.6);ax.set_axisbelow(True)
axes[0].legend(frameon=False,fontsize=9);save(fig,'iterations')

fig,axes=plt.subplots(1,2,figsize=(11.5,4.5))
phases=['Opening','Middlegame','Endgame'];vs=['hist_see','see','both','noq'];x=np.arange(3);width=.19
for j,v in enumerate(vs):
    depths=U[v]['depths'];a=[st.mean(depths[str(i)] for i in range(k,18,3)) for k in range(3)]
    axes[0].bar(x+(j-1.5)*width,a,width,color=COLORS[v],label=['Before','Selective SEE','+ Quiet ordering','Q off'][j])
axes[0].set_xticks(x,phases);axes[0].set_ylim(0,12);axes[0].set_ylabel('Mean completed ordinary-search depth');axes[0].grid(axis='y',alpha=.6);axes[0].set_axisbelow(True);axes[0].legend(frameon=False,fontsize=8)
axes[0].set_title('Two seconds per matched position',loc='left',fontweight='bold',fontsize=12)
axes[1].bar(range(4),[U[v]['mean_capped_loss_cp'] for v in vs],color=[COLORS[v] for v in vs],width=.65)
axes[1].set_xticks(range(4),['Before','Selective\nSEE','+ Quiet\nordering','Q off']);axes[1].set_ylabel('Mean Stockfish reference loss · centipawns');axes[1].set_ylim(bottom=0);axes[1].grid(axis='y',alpha=.6);axes[1].set_axisbelow(True);axes[1].set_title('Move quality on those same 18 positions',loc='left',fontweight='bold',fontsize=12);save(fig,'two_seconds')

match_rows=[]
for r in S['recent']:
    if r['opponent']=='pc_tb_MVV_LVA_TT_ID_PV_SEE' and r['budget_ms'] in [500,2000]:match_rows.append((f"Your log: quiet ordering vs SEE · {r['budget_ms']/1000:g}s · n={r['n']}",r))
for kind,title in [('both_vs_hist_see','New: best vs before'),('both_vs_see','New: quiet ordering vs SEE'),('both_vs_sf2600','New: best vs Stockfish 2600'),('see_vs_sf2600','New: SEE vs Stockfish 2600'),('noq_vs_both','New: Q off vs Q on'),('noq_vs_sf2600','New: Q off vs Stockfish 2600')]:
    r=S['new_matches'].get(kind)
    if r and r['n']:match_rows.append((title+f" · 2s · n={r['n']}",r))
if match_rows:
    fig,ax=plt.subplots(figsize=(11.2,1.5+.56*len(match_rows)))
    for i,(name,r) in enumerate(match_rows):
        p=100*r['score'];ci=np.array(r['score_ci'])*100;col=RED if 'Q off' in name else GREEN if 'best vs' in name else BLUE
        ax.errorbar(p,i,xerr=[[p-ci[0]],[ci[1]-p]],fmt='o',color=col,ms=7,capsize=4,lw=2)
    ax.axvline(50,color=MUTED,lw=1,ls='--');ax.set_yticks(range(len(match_rows)),[x[0] for x in match_rows],fontsize=10);ax.invert_yaxis();ax.set_xlim(-2,102);ax.xaxis.set_major_formatter(PercentFormatter());ax.set_xlabel('Game score = wins + half of draws · uncertainty bars, not a human Elo scale');ax.grid(axis='x',alpha=.5);ax.set_axisbelow(True);ax.set_title('The game evidence is less certain than the speed evidence',loc='left',fontweight='bold',pad=16);save(fig,'games')

def ci_text(a):return f'{a[0]:.2f}–{a[1]:.2f}×'
def elo_text(x):return '−∞' if x<=-1200 else '+∞' if x>=1200 else f'{x:+.0f}'
def score_table(rows):
    out='<div class="tablewrap"><table><thead><tr><th>Matchup / budget</th><th>W / D / L</th><th>Score</th><th>Elo difference estimate</th><th>Uncertainty interval</th></tr></thead><tbody>'
    for name,r in rows:
        estimate=elo_text(r["elo"]) if abs(r["elo"]) < 1200 else "No finite estimate"
        out+=f'<tr><td>{html.escape(name)}</td><td>{r["wins"]} / {r["draws"]} / {r["losses"]}</td><td>{pct(r["score"])}</td><td>{estimate}</td><td>{elo_text(r["elo_ci"][0])} to {elo_text(r["elo_ci"][1])}</td></tr>'
    return out+'</tbody></table></div>'
functions=set(T['hist_see']['functions'])|set(T['both']['functions'])
def function_table(names):
    out='<div class="tablewrap"><table class="functions"><thead><tr><th>Function</th><th colspan="3">Before</th><th colspan="3">Current best</th></tr><tr><th></th><th>Calls</th><th>Self ns/call</th><th>Self ms total</th><th>Calls</th><th>Self ns/call</th><th>Self ms total</th></tr></thead><tbody>'
    for n in names:
        out+='<tr><td><code>'+html.escape(n)+'</code></td>'
        for v in ['hist_see','both']:
            f=T[v]['functions'].get(n,{'calls':0,'mean_self_ns':0,'self_ns':0})
            out+=f'<td>{fmt(f["calls"])}</td><td>{f["mean_self_ns"]:.1f}</td><td title="{f["self_ns"]:,.0f} self nanoseconds">{f["self_ns"]/1e6:,.2f}</td>'
        out+='</tr>'
    return out+'</tbody></table></div>'
top=sorted(functions,key=lambda n:-T['both']['functions'].get(n,{'self_ns':0})['self_ns'])
visible=top[:12]+[n for n in ['Static_Exchange_Eval','Static_Exchange_Eval_Order','SEE_capture_leaves_check','SEE_under_check','has_any_legal_move'] if n not in top[:12]]
hidden=[n for n in top if n not in visible]
quietbase=R['quiet_control']['cpu_seconds']
recent100=next(r for r in S['recent'] if r['n']==100)
Q=C['both'];QP=T['both'];h=S['holdout']
firstcut=summ('both','q_firstcut')/summ('both','q_cutoff')
lastq=QP['q_iteration_ns'][6]/sum(QP['q_iteration_ns'])
eligible=C['both']['see_candidates'];reject=summ('both','q_see_reject')
extra_rows=''
for v,label in [('hist_see','Before: eager generation, full SEE ordering'),('lazy_fullsee','Only postpone generation'),('see','Current SEE-only bot'),('quiet_control','New capture/special order, no quiet heuristic'),('killers','Killers only'),('history','History only'),('both','Both quiet heuristics'),('noq','Current best with quiescence disabled')]:
    t=R[v];extra_rows+=f'<tr><td>{label}</td><td>{t["cpu_seconds"]:.3f}s</td><td>{t["speedup"]:.2f}×</td><td>{ci_text(t["speedup_ci"])}</td></tr>'
qrows=''
for v,label in [('hist_see','Before'),('see','Selective SEE'),('both','+ Quiet ordering')]:
    c=C[v];qrows+=f'<tr><td>{label}</td><td>{c["total_q"]/1e6:.2f}M</td><td>{c["trees"]/1e6:.2f}M</td><td>{c["mean_tree_size"]:.2f}</td><td>{c["mean_depth"]:.2f}</td><td>{c["p90"]}</td><td>{c["max_depth"]}</td></tr>'
tworows=''
for v in ['hist_see','q','see','killers','history','both','noq']:
    u=U[v];tworows+=f'<tr><td>{LABELS.get(v,v)}</td><td>{u["mean_depth"]:.2f}</td><td>{u["mean_nodes"]/1e6:.2f}M</td><td>{u["mean_capped_loss_cp"]:.1f} cp</td><td>{u["large_loss_count"]} / 18</td></tr>'
u=next(x for n,x in S['ui'].items() if 'killer' in n)
experiments=''
for key,title,scope in [('both_to_special_q','Q tactical / evasion priority keys','~25 lines'),('both_to_two_killers','Use two killer slots instead of four','two enabled-slot checks'),('both_to_see_zero','Tighten SEE rejection from −100 to 0','one threshold')]:
    x=A[key];experiments+=f'<tr><td>{title}</td><td>{scope}</td><td>{x["speedup"]:.2f}×</td><td>{ci_text(x["ci"])}</td></tr>'
gamecount=S['new_finished_games']
style='''*{box-sizing:border-box}html{scroll-behavior:smooth;color-scheme:dark}body{margin:0;background:#0c141b;color:#dce8ef;font:17px/1.65 system-ui,-apple-system,sans-serif}main{max-width:1150px;margin:auto;padding:50px 34px 80px}h1{font-size:clamp(34px,5vw,59px);line-height:1.1;letter-spacing:-.04em;margin:18px 0 25px}h2{font-size:29px;line-height:1.25;letter-spacing:-.02em;margin:0 0 20px}h3{font-size:20px;margin:30px 0 10px}p{max-width:1000px}.lede{font-size:21px;color:#b2c7d3}.eyebrow{font:600 12px ui-monospace,monospace;letter-spacing:.15em;color:#91a6b5}.cards{display:grid;grid-template-columns:repeat(3,1fr);gap:16px;margin:28px 0}.cards article{border:1px solid #28404e;background:#12202a;border-radius:11px;padding:22px}.cards b{display:block;color:#69dfac;font-size:43px;line-height:1.2}.cards span{font-size:14px;color:#afc4cf}nav{position:sticky;top:0;background:#0c141bf5;padding:15px 0;border-bottom:1px solid #28404e;display:flex;gap:22px;flex-wrap:wrap;z-index:10;font-size:14px}a{color:#8adbbc;text-underline-offset:3px}nav a{text-decoration:none;font-weight:650}section{margin:65px 0;scroll-margin-top:90px}figure{margin:28px 0}figure img{display:block;width:100%;height:auto}figcaption,.small{font-size:13px;line-height:1.6;color:#91a6b5}.download{font-size:12px;color:#91a6b5}table{border-collapse:collapse;width:100%;font-size:14px;line-height:1.5;margin:20px 0;font-variant-numeric:tabular-nums}th,td{padding:10px 12px;border-bottom:1px solid #243a47;text-align:right}td:first-child,th:first-child{text-align:left}thead{background:#152530}tbody tr:nth-child(even){background:#101c25}.tablewrap{overflow-x:auto}code{font:13px ui-monospace,monospace;color:#b8d6e5}.functions{font-size:12px;white-space:nowrap}.functions code{font-size:11px}.functions th{white-space:normal}aside{background:#12252a;border-left:3px solid #69dfac;padding:18px 22px;margin:25px 0}aside.warning{border-color:#f0bd70;background:#24231f}details{border:1px solid #28404e;padding:16px;border-radius:8px;margin:24px 0}summary{cursor:pointer;font-weight:650}li{margin:10px 0}.flow{display:flex;flex-wrap:wrap;gap:10px;align-items:center;font-size:14px;margin:25px 0}.flow span{padding:10px 14px;background:#142630;border-radius:6px}.flow i{color:#91a6b5}strong{color:#e9f2f5}.pill{color:#f0bd70;font-size:13px}pre{background:#121f29;border:1px solid #28404e;padding:17px;overflow:auto;font-size:13px}@media(max-width:700px){main{padding:28px 17px}.cards{grid-template-columns:1fr}.cards article{padding:15px}.cards b{font-size:34px}nav{position:static;gap:12px}h2{font-size:25px}body{font-size:16px}}@media print{nav{position:static}section{margin:30px 0}figure,table,aside{break-inside:avoid}}'''
report=f'''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Q, SEE & quiet ordering · night report</title><style>{style}</style><main>
<header><div class="eyebrow">ECE453 / SEARCH LAB · 19 OCT 2026 · NIGHT EDITION</div><h1>Less work at the horizon.<br>Better choices before it.</h1><p class="lede">The upgrade is substantial in measured search speed. Killers and history are working, but their gains overlap. Turning quiescence off buys nodes—not a dependable improvement in play.</p>
<div class="cards"><article><b>{R['both']['speedup']:.2f}×</b><span>faster than the pre-change SEE bot · fixed six-ply search</span></article><article><b>{ratio('see','both'):.2f}×</b><span>additional speedup over the current SEE-only bot</span></article><article><b>{1-C['both']['total_q']/C['hist_see']['total_q']:.0%}</b><span>fewer Q calls than before · same positions and depth</span></article></div>
<p class="small">Raw speed: 18 primary positions × 3 repeats, plus 6 holdout positions. New games: {gamecount} completed at two seconds per side. Existing logs: {sum(r['n'] for r in S['recent'])} completed games. All new computation ran on this M5 Pro laptop; engine source was left untouched.</p></header>
<nav><a href="#speed">Speed</a><a href="#quiet">Killers / history</a><a href="#q">Quiescence</a><a href="#cost">Time costs</a><a href="#strength">Strength</a><a href="#off">Q off</a><a href="#next">Easy gains</a><a href="#methods">Methods</a></nav>
<section id="speed"><h2>What each change actually bought</h2>
<p>The saved pre-change source used full legal generation before entering Q, then computed SEE scores to sort every eligible capture. The current implementation first tries stand pat, generates moves only when necessary, and uses SEE selectively to reject expensive losing captures.</p>
{chart('ladder','Same compiler, four-million-entry TT and six-ply limit. These are uninstrumented CPU totals, not GUI wall time or the sum of nested profiler measurements.')}
<p><strong>Postponing generation alone gives {A['hist_see_to_lazy_fullsee']['speedup']:.2f}×.</strong> Replacing full SEE sorting with selective filtering adds {A['lazy_fullsee_to_see']['speedup']:.2f}× on that result. Quiet ordering adds another {ratio('see','both'):.2f}×. Those sequential ratios multiply to the measured {R['both']['speedup']:.2f}× total; they are not three independent promises.</p>
<div class="tablewrap"><table><thead><tr><th>Variant</th><th>CPU total</th><th>Speedup vs before</th><th>Position-cluster interval</th></tr></thead><tbody>{extra_rows}</tbody></table></div>
<aside><strong>About the earlier 4× expectation:</strong> the saved previous report actually established 2.01× for postponed generation plus selective SEE on its main sample, and 1.53× on its holdout. I cannot substantiate 4× as a universal whole-search result from that study. The current full combination measures {R['both']['speedup']:.2f}× here and {h['both']['speedup']:.2f}× on the new holdout. PV, TT and other ordering already remove overlapping work, so isolated gains should not be multiplied blindly.</aside>
<p>Generation-only comparisons preserve all 18 fixed-depth scores. The quiet-ordering comparisons also preserve the scores on this sample. Selective pruning is still an approximation: a small successful position set does not prove that every sacrifice is safe to discard.</p></section>
<section id="quiet"><h2>Killers versus ordinary move history</h2>
<p>I disabled each heuristic separately, retaining the newer capture/special ordering and the V2 search path. That control matters: comparing the public SEE and killer bots alone includes a small change in capture, castling and promotion priority too.</p>
{chart('quiet','Both bars use the same control within their own position set. These gains are already on top of TT, PV and selective SEE. The two benefits overlap substantially.')}
<p>On the primary sample, killers alone give <strong>{quietbase/R['killers']['cpu_seconds']:.2f}×</strong>, history alone <strong>{quietbase/R['history']['cpu_seconds']:.2f}×</strong>, and both together <strong>{quietbase/R['both']['cpu_seconds']:.2f}×</strong>. Adding history on top of killers is effectively flat here. On the holdout, history alone performs best; that is evidence against treating either ranking as a universal winner.</p>
<p>The reason is simple: both methods promote quiet moves that recently caused cutoffs. Often they point to the same move, and PV/TT may already put it first. Your four killer slots are active at each root distance; they survive the ID iterations within one move and reset at the next move. History is aged once per move and persists in the worker’s bot-and-color context.</p>
<aside><strong>The important indirect saving:</strong> quiet ordering reduces Q-tree entries from {C['see']['trees']/1e6:.2f}M to {Q['trees']/1e6:.2f}M—{pct(1-Q['trees']/C['see']['trees'])} fewer. The average surviving Q tree stays almost unchanged ({C['see']['mean_tree_size']:.2f} versus {Q['mean_tree_size']:.2f} calls). Most of this gain comes from avoiding entire horizon searches, not making each Q exchange shallower.</aside>
<div id="persistent"></div></section>
<section id="q"><h2>What quiescence and SEE are doing now</h2>
<p>Q depth 0 means the ordinary search horizon. Depth 4 means four additional half-moves inside Q. It does not mean iterative-deepening iteration 4. The maximum is a rare tail; the average and time shares describe the usual cost much better.</p>
{chart('q_depth','Top: fraction of Q calls at each extra depth. Bottom: exclusive time charged to that depth, including move generation, SEE and evaluation on that frame. Time spent in recursive children is assigned to their own depth. The final bin combines depth 20 and deeper.')}
<div class="tablewrap"><table><thead><tr><th>Variant</th><th>Q calls</th><th>Q roots</th><th>Calls / Q tree</th><th>Mean call depth</th><th>90th-percentile depth</th><th>Maximum</th></tr></thead><tbody>{qrows}</tbody></table></div>
{chart('pruning','Left denominator: all Q calls. Right denominator: tactical candidates at nodes that survived stand pat. The right-hand components partition the available moves exactly; skipped sibling branches are counted once.')}
<p>In the current best bot, <strong>{pct(summ('both','q_standpat')/Q['total_q'])}</strong> of Q calls return through stand pat. Of generated Q candidates, <strong>{pct(reject/summ('both','q_available'))}</strong> are rejected by SEE, <strong>{pct(summ('both','q_skipped')/summ('both','q_available'))}</strong> are skipped after a child proves a cutoff, and the rest are searched. Among the narrower set actually sent to SEE, {pct(reject/eligible)} are rejected. Those percentages have different denominators.</p>
<p>The first searched child already produces <strong>{pct(firstcut)}</strong> of Q child cutoffs. That leaves little room for an expensive all-capture ordering pass. Your selective version avoids that upfront cost: recursive <code>Static_Exchange_Eval</code> calls fall from {T['hist_see']['functions']['Static_Exchange_Eval']['calls']/1e6:.2f}M to {T['both']['functions']['Static_Exchange_Eval']['calls']/1e6:.2f}M.</p>
{chart('iterations','Left: exclusive profiled Q-region time by ID iteration. Right: uninstrumented whole-iteration wall time, summed over repeats. The measurements are separate; they are not subtracted from each other.')}
<p><strong>{pct(lastq)}</strong> of the current best bot’s Q time in the six-ply test belongs to iteration 6. Early iterations are not consuming equal shares. This supports keeping consistent Q behavior at all ID depths rather than introducing a second early-iteration evaluation regime just to save the smaller fraction.</p></section>
<section id="cost"><h2>Where the remaining time goes</h2>
{chart('costs','Disjoint function self time in a separate diagnostic build. The percentages around each ring partition total profiled time; “inside Q” is a region overlay, not another slice to add. Instrumentation changes inlining and overhead, so use raw runs for production speedups.')}
<p>Q and its callees still account for <strong>{pct(QP['q_self_ns']/QP['self_ns'])}</strong> of profiled time, down from {pct(T['hist_see']['q_self_ns']/T['hist_see']['self_ns'])}. Move generation and king-safety work remain large. The SEE helper family is now a much smaller bill; eliminating every SEE helper call cannot deliver a 50% whole-search improvement.</p>
<p><strong>The following totals do not overlap.</strong> <code>SEE_Quiesce</code> excludes <code>Static_Exchange_Eval</code>, move generation and recursive child calls. <code>Static_Exchange_Eval</code> excludes <code>SEE_reply</code> and recursive exchange calls. Library work inside a function is charged to that caller.</p>
{function_table(visible)}
<details><summary>All functions, exact nanosecond totals and CSV downloads</summary><p>CSV files include exact self ns totals and the portion occurring inside Q. Diagnostic totals are {T['hist_see']['self_ns']/1e9:.2f}s before and {QP['self_ns']/1e9:.2f}s now; raw totals were {R['hist_see']['cpu_seconds']:.2f}s and {R['both']['cpu_seconds']:.2f}s. Tiny helpers such as <code>same_move</code> are especially distorted when instrumentation prevents inlining.</p>{function_table(hidden)}<p><a href="data/exclusive_hist_see.csv">Before · CSV</a> · <a href="data/exclusive_see.csv">Selective SEE · CSV</a> · <a href="data/exclusive_both.csv">Current best · CSV</a></p></details></section>
<section id="strength"><h2>At two seconds: speed helps, Elo takes more evidence</h2>
{chart('two_seconds','The same 18 roots, a fresh TT/context per root, a 20-ply ceiling and a two-second wall budget. Reference grading uses unrestricted Stockfish 17.1: one million nodes for the root and 500,000 for each distinct forced candidate. These are search estimates, not exact game-theoretic values.')}
<div class="tablewrap"><table><thead><tr><th>Variant</th><th>Mean completed depth</th><th>Main nodes / move</th><th>Reference move loss</th><th>&gt;100 cp cases</th></tr></thead><tbody>{tworows}</tbody></table></div>
<p>The full bot completes {U['both']['mean_depth']-U['hist_see']['mean_depth']:.2f} more ordinary plies on average than the pre-change SEE bot. That is a real gain; 3× speed does not mean three extra plies. Alpha-beta’s effective branching factor is position-dependent, and time spent in the next unfinished iteration does not become a completed-depth result.</p>
{chart('games','Scores include draws at half a point. Intervals combine paired-opening bootstrap uncertainty with a Wilson guard based on the number of independent opening blocks, avoiding false certainty from tiny or all-win/all-loss samples. Existing 24-worker GUI games and new eight-worker bare-C games are shown separately.')}
{score_table(match_rows)}
<aside class="warning"><strong>The defensible rating statement:</strong> your largest recent direct comparison is {recent100['wins']} wins, {recent100['draws']} draws and {recent100['losses']} losses at 500 ms. Its point estimate is <strong>{elo_text(recent100['elo'])} Elo</strong> for quiet ordering over SEE-only, with an interval spanning zero. The existing two-second head-to-head is 6 / 6 / 6 over 18 completed games from a cancelled run. The new two-second samples add evidence, but do not establish a precise permanent Elo gain. These are matchup estimates, not FIDE ratings.</aside>
<p>The new historical comparison completed 7 of 8 games; one hit the study deadline and is excluded rather than scored as a draw. Its rating estimate is particularly provisional.</p><p>Your Stockfish-2000 log is 31 / 1 / 8 at 500 ms, and your existing Stockfish-2600 log is 5 / 2 / 9 at two seconds. They describe different clocks and sample sizes; they should not be merged into a single claimed rating. Stockfish’s <code>UCI_Elo</code> is a weakened opponent setting that deliberately chooses suboptimal moves, as the <a href="https://official-stockfish.github.io/docs/stockfish-wiki/Stockfish-FAQ.html#how-do-skill-level-and-uci-elo-work">official documentation explains</a>.</p>
<details><summary>All recent run summaries and phase statistics</summary><div id="recent-details"></div></details></section>
<section id="off"><h2>The “just turn Q off” experiment</h2>
<p>This ablation keeps the evaluation, TT, ID, PV, killers and history. It sets the leaf quiescence callback to <code>NULL</code>; legal generation and checkmate/stalemate detection remain enabled. So it is an actual static-leaf engine, not an accidental removal of terminal rules.</p>
<p>At fixed six-ply depth it is <strong>{ratio('both','noq'):.2f}× faster</strong> than Q-on. But at two seconds it completes <strong>{U['noq']['mean_depth']:.2f}</strong> plies versus <strong>{U['both']['mean_depth']:.2f}</strong> for Q-on on these roots, and its mean reference loss is <strong>{U['noq']['mean_capped_loss_cp']:.1f} cp</strong> versus <strong>{U['both']['mean_capped_loss_cp']:.1f} cp</strong>.</p>
<p>Q-off reached the same completed depth in 15 of the 18 matched roots and a lower depth in three; it was never deeper in this sample. It visits more ordinary nodes, but a less stable evaluation also changes alpha-beta’s bounds and ordering. It can spend that apparent speed advantage searching a larger, less useful tree. Q-on’s ordinary depth also omits its extra forcing exchanges, so the depth figures are not equal tactical reach.</p>
<div id="noq-results"></div><aside><strong>Recommendation:</strong> retain quiescence. The right target is cheap, useful Q work. A faster fixed-depth stopwatch alone is not evidence that removing Q makes the bot stronger.</aside></section>
<section id="next"><h2>Quick audit and genuinely small next steps</h2>
<ul><li><strong>The intended techniques are wired in.</strong> Both SEE bots enter Q before full legal generation at depth zero, recursively pass <code>NULL</code>, and preserve the stalemate guard. The new bot uses V2 at the root and at recursive nodes, records only quiet cutoffs, and gives PV and TT moves priority after normal ordering.</li>
<li><strong>The SEE exemptions are conservative.</strong> Check evasions, promotions, en passant, king captures and back-rank exchanges bypass the cheap rejection path. A candidate rejected by material SEE is still searched if it gives check or creates a repetition draw. This is selective exchange filtering, not a complete tactical proof.</li>
<li><strong>The worker preserves the intended memory.</strong> Bot-and-color contexts keep TT/PV/history between moves; legacy bots retain their existing behavior. Killers reset once per root, not every ID iteration. The fresh-root timing test consequently measures history learned within ID; game tests also exercise its cross-move persistence.</li>
<li><strong>No obvious missing 50% switch appeared.</strong> The larger wins are already active. The cheap existence helper matched full legal generation and restored the board in <strong>22,089</strong> random reachable positions; fixed-depth profile/count builds matched their raw-build moves and scores.</li></ul>
<div class="tablewrap"><table><thead><tr><th>Small isolated experiment</th><th>Size</th><th>Speedup vs current best</th><th>Position-cluster interval</th></tr></thead><tbody>{experiments}</tbody></table></div>
<p><strong>The most practical small code change is Q-specific special-move priority.</strong> Ordinary MVV-LVA does not give a quiet promotion its promotion gain or recognize en passant as a pawn capture. The experimental ~25-line sorter fixes those keys and ranks quiet check evasions by cheaper attacker first; it gives {A['both_to_special_q']['speedup']:.2f}× here, with no fixed-depth score changes on the primary sample. The holdout gain is {h['both']['seconds']/h['special_q']['seconds']:.2f}×. This bundles special-move and quiet-evasion priority, so the test does not identify which part supplied the gain. That is a modest improvement, not a new strength result. <a href="patches/special_q.patch">Inspect the isolated diff</a>.</p>
<p><strong>There is also a one-flag build experiment.</strong> On this Apple Clang, replacing <code>-finstrument-functions</code> with <code>-finstrument-functions-after-inlining</code> in the UI search builds preserves inlining while retaining sampled live statistics. The actual worker benchmark gives <strong>{u['after_inline_speedup']:.2f}×</strong> for the killer bot. The no-hook build is only {u['nohooks_speedup']:.2f}× faster than the default, so instrumentation is not concealing a 4× algorithmic gain. This compiler flag is platform-specific; it was tested in isolated builds and not applied to your Makefile.</p>
<p>I would keep four killers and the current SEE threshold for now. Two killers and a stricter zero cutoff do not establish a compelling general gain here, and the stricter cutoff changes pruning risk. History maluses or a more selective move generator could be future work, but neither is a forgotten free switch in the current implementation.</p></section>
<section id="methods"><h2>Scope and reproducibility</h2>
<ul><li>All sources are snapshotted; the pre-change source comes from the last SEE study. The engine difference outside search is the new <code>has_any_legal_move</code> helper. Evaluation and the four-million-entry TT are held constant.</li>
<li>Primary timing: 18 positions from six recorded games, six positions per phase, three repeats. Jobs are shuffled; totals use the median per position. Speed intervals resample the six source-game clusters. The separate six-position holdout comes from recent games.</li>
<li>Cold-root benchmarks reset TT/PV/history. Matches retain separate persistent contexts per player/color. New searches use bare C without GUI sampling hooks; actual worker comparisons quantify that overhead separately. New matches use one search thread per side and independent games in parallel.</li>
<li>Full profiling is a separate build. Its function self totals are exclusive and its Q-depth totals add exactly to Q-region time. They are diagnostic measurements, not production ns guarantees. The hardware timer tick is about 42 ns; smaller per-call means average millions of measurements rather than timing individual 5 ns calls. No log axes are used.</li>
<li>New games are checked move-by-move against python-chess, use paired opening colors, and have a 320-ply safety cap. Time-stopped or capped games are marked unfinished and excluded from W/D/L, never silently called draws. Stockfish 17.1 uses one thread, 32 MB hash, <code>UCI_Elo=2600</code> and two seconds per move.</li>
<li>The new game phase is bounded to 20 minutes, with up to 10 additional minutes for Q-off. A parallel historical comparison runs within that wall-time envelope. Existing cancelled-run results are explicitly labeled and can have completion-order bias.</li>
<li>Root grading is a small tactical-quality cross-check. Different restricted searches can disagree; negative apparent losses are clipped to zero, and displayed means cap extreme mate losses at 1,000 cp. It cannot be converted into a reliable Elo rating.</li></ul>
<p><a href="data/summary.json">Aggregate data</a> · <a href="data/raw.jsonl">Raw six-ply runs</a> · <a href="data/counts.jsonl">Q counters</a> · <a href="data/profiles.jsonl">Exclusive profiles</a> · <a href="data/timed_2s.jsonl">Two-second positions</a> · <a href="data/root_grades.jsonl">Reference grading</a> · <a href="data/ui.jsonl">UI worker comparison</a> · <a href="data/checks.txt">Legality checks</a> · <a href="manifest.json">Source manifest</a> · <a href="games/">New games</a> · <a href="build.py">Build variants</a></p>
<p class="small">A performance report for deciding the next handwritten changes. Engine/search production files were not modified by this study.</p></section></main></html>'''
recent_html='<div class="tablewrap"><table><thead><tr><th>Run / opponent</th><th>Clock</th><th>W / D / L</th><th>Score</th><th>Run state</th></tr></thead><tbody>'
for r in S['recent']:
    recent_html+=f'<tr><td><code>{r["run"]}</code><br>{html.escape(r["opponent"])}</td><td>{r["budget_ms"]} ms</td><td>{r.get("wins",0)} / {r.get("draws",0)} / {r.get("losses",0)}</td><td>{pct(r.get("score",0))}</td><td>{"Cancelled; complete games only" if r["cancelled_run"] else "Complete"}</td></tr>'
recent_html+='</tbody></table></div>'
phase_rows=json.loads((D/'recent_moves.json').read_text())
rs=[r for r in phase_rows if r['run']=='run_20261019_020845_43861_1']
phase_table='<p>Latest complete 100-game head-to-head, 500 ms per side, 24 concurrent GUI games. Phases use non-pawn material: endgame at phase weight ≤8; otherwise opening through move 12, then middlegame. These are different played positions, not a matched-position causal test.</p><table><tr><th>Phase</th><th>Killer/history depth</th><th>SEE-only depth</th><th>Killer/history main nodes/s</th><th>SEE-only main nodes/s</th></tr>'
for phase in ['opening','middlegame','endgame']:
    data=[[r for r in rs if r['phase']==phase and r['source']==source] for source in [1,2]]
    values=[(st.mean(r['depth'] for r in a),sum(r['nodes'] for r in a)/sum(r['seconds'] for r in a)) if a else (0,0) for a in data]
    phase_table+=f'<tr><td>{phase.title()}</td><td>{values[0][0]:.2f}</td><td>{values[1][0]:.2f}</td><td>{values[0][1]/1e6:.2f}M</td><td>{values[1][1]/1e6:.2f}M</td></tr>'
phase_table+='</table>'
report=report.replace('<div id="recent-details"></div>',recent_html+phase_table)
noq=S['new_matches'].get('noq_vs_both');sfnoq=S['new_matches'].get('noq_vs_sf2600')
offtext=''
if noq and noq['n']:offtext+=f'<p>The Q-off bot scored <strong>{noq["wins"]} / {noq["draws"]} / {noq["losses"]}</strong> against Q-on at the same two-second budget ({pct(noq["score"])} score). This is a small paired sample; its uncertainty is shown above.</p>'
if sfnoq and sfnoq['n']:offtext+=f'<p>Against Stockfish 2600, Q-off scored <strong>{sfnoq["wins"]} / {sfnoq["draws"]} / {sfnoq["losses"]}</strong> ({pct(sfnoq["score"])}). The clock, engine version and opponent settings match the new Q-on samples. It can still beat weakened Stockfish; this small opponent sample is not a reliable ranking. The direct Q-off versus Q-on games are the cleaner comparison for this ablation.</p>'
report=report.replace('<div id="noq-results"></div>',offtext)
persist=D/'persistent_roots.jsonl'
if persist.exists():
    rows=[json.loads(x) for x in persist.read_text().splitlines()];group=defaultdict(lambda:defaultdict(list))
    for r in rows:group[r['variant']][(r['game'],r['ply'])].append(r['cpu'])
    times={v:sum(st.median(a) for a in by.values()) for v,by in group.items()}
    common=set.intersection(*(set(by) for by in group.values())) if len(group)==4 else set()
    if len(common)==48:
        times={v:sum(st.median(by[k]) for k in common) for v,by in group.items()}
        text='<p><strong>With memory retained across moves:</strong> a supporting replay benchmark searches 48 consecutive roots across three games at six plies, with two repeats and a fixed replay path. Relative to the same no-quiet-heuristic control, killers give '+f'{times["quiet_control"]/times["killers"]:.2f}×, history {times["quiet_control"]/times["history"]:.2f}×, and both {times["quiet_control"]/times["both"]:.2f}×. This exercises TT/PV/history persistence; it is still a small position sample.</p>'
        report=report.replace('<div id="persistent"></div>',text)
(P/'index.html').write_text(report)
print('Rendered night report',P/'index.html')

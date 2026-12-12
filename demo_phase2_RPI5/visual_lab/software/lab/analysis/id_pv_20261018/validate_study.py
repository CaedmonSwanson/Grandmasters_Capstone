from pathlib import Path
import csv,json,shutil
H=Path(__file__).resolve().parent; O=H/'overnight'
runs=list((O/'results').glob('run_*'))
assert len(runs)==1
run=runs[0]; games=list(csv.DictReader((run/'games.tsv').open(),delimiter='\t'))
assert len(games)==2 and all(g['result'] in ['WIN','DRAW','LOSS'] for g in games)
counts=[]
for f in run.glob('game_*.moves.tsv'):
 moves=list(csv.DictReader(f.open(),delimiter='\t')); stem=f.name.replace('.moves.tsv','')
 stats=list(csv.DictReader((run/(stem+'.search.tsv')).open(),delimiter='\t'))
 its=list(csv.DictReader((run/(stem+'.iterations.tsv')).open(),delimiter='\t'))
 own=[m for m in moves if m['source']=='1']
 assert len(stats)==len(own)
 for m,s in zip(own,stats):
  assert m['ply']==s['ply'] and m['nodes']==s['nodes']
  ii=[i for i in its if i['ply']==m['ply']]
  assert ii and max(int(i['depth']) for i in ii if i['completed']=='1')==int(m['completed_depth'])
  assert sum(int(i['nodes']) for i in ii)==int(s['nodes'])
 counts.append({'game':stem,'local_moves':len(own),'iterations':len(its),'tt_hits':sum(int(s['tt_hits']) for s in stats)})
(O/'smoke').mkdir(exist_ok=True);target=O/'smoke'/run.name
shutil.move(str(run),target)
(O/'validation.json').write_text(json.dumps({'completed_smoke_games':2,'sidecars_valid':True,'details':counts,'recordings':str(target),'study_started':False},indent=2))
print(json.dumps(counts,indent=2))

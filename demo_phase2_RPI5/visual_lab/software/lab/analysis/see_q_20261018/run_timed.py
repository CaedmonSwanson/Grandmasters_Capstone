from pathlib import Path
import subprocess,json,random,time
P=Path(__file__).resolve().parent
variants={'old':('base','old'),'see':('base','see'),'lazy':('lazy','old'),'lazy_prune':('lazy_prune','old')}
jobs=[(v,p,r) for r in range(2) for p in range(18) for v in variants];random.Random(45319).shuffle(jobs)
with (P/'data/timed_roots.jsonl').open('w') as f:
 for i,(v,p,r) in enumerate(jobs):
  folder,bot=variants[v];proc=subprocess.run([str(P/'bin'/f'{folder}_raw/bench'),str(P/'data/positions.tsv'),str(p),'12','1',bot,'1000'],capture_output=True,text=True,timeout=15)
  if proc.returncode:raise RuntimeError(proc.stderr)
  row=json.loads(proc.stdout);row.update(variant=v,round=r);f.write(json.dumps(row)+'\n');f.flush()
  if i%18==0:print(i+1,len(jobs),flush=True)
print('done',flush=True)

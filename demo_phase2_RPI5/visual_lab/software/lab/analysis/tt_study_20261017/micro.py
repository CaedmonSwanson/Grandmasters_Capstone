from pathlib import Path
import subprocess,json,random
P=Path(__file__).resolve().parent
jobs=[(r,i,v) for r in range(5) for i in range(12) for v in ['q','q_oldhash']]
random.Random(453).shuffle(jobs)
with (P/'data/hash_micro.jsonl').open('w',buffering=1) as out:
 for j,(repeat,i,v) in enumerate(jobs):
  r=subprocess.run([str(P/'bin'/v),str(P/'positions.tsv'),str(i),'1','micro'],capture_output=True,text=True,check=True)
  data=json.loads(r.stdout);data.update(variant=v,repeat=repeat);out.write(json.dumps(data)+'\n')
  if j%24==23:print(f'Microbench {j+1}/{len(jobs)}',flush=True)

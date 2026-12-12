from pathlib import Path
import subprocess,json,random,time,sys
P=Path(__file__).resolve().parent
variants={'lazy_prune':('lazy_prune','old'),'lazy':('lazy','old'),'lazy_see':('lazy_see','see'),'old':('base','old'),'see':('base','see'),'no_order':('no_order','old'),'see_tie':('see_tie','see'),'special_order':('special_order','old'),'see_prune':('see_prune','old'),'see_prune100':('see_prune100','old'),'qgen':('qgen','old'),'qgen_see':('qgen_see','see')}
if __name__=='__main__':
 mode=sys.argv[1];depth=int(sys.argv[2]);rounds=int(sys.argv[3]);names=sys.argv[4].split(',');name=sys.argv[5]
 positions=Path(sys.argv[6]) if len(sys.argv)>6 else P/'data/positions.tsv'
 ids=[int(line.split('\t')[0]) for line in positions.read_text().splitlines()]
 jobs=[(v,p,r) for r in range(rounds) for p in ids for v in names];random.Random(453).shuffle(jobs)
 existing=[json.loads(line) for line in (P/'data'/name).read_text().splitlines()] if (P/'data'/name).exists() else []
 done={(r['variant'],r['id'],r['round']) for r in existing}
 jobs=[job for job in jobs if job not in done]
 with (P/'data'/name).open('a') as f:
  for i,(v,p,r) in enumerate(jobs):
   folder,bot=variants[v];t=time.time()
   proc=subprocess.run([str(P/'bin'/f'{folder}_{mode}'/'bench'),str(positions),str(p),str(depth),'1',bot],capture_output=True,text=True,timeout=150)
   if proc.returncode:raise RuntimeError((v,p,proc.stderr))
   row=json.loads(proc.stdout);row.update(variant=v,mode=mode,round=r,requested_depth=depth);f.write(json.dumps(row)+'\n');f.flush()
   if i%18==0:print(i+1,len(jobs),v,p,round(time.time()-t,3),flush=True)
 print('done',name,flush=True)

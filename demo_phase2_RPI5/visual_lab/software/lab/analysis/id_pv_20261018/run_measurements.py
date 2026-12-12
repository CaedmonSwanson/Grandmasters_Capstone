"""Run bounded profiling experiments, not a tournament or grading batch."""
from pathlib import Path
import json,subprocess,time
HERE=Path(__file__).resolve().parent
data=HERE/'data';roots=data/'positions.tsv'
jobs=[]
for trial in range(3):
    variants=[('raw','q'),('raw','tt'),('raw','id'),('lean','id'),('qfilter','id'),('combined','id'),('no_pv','id'),('no_hash','id')]
    if trial%2:variants.reverse()
    for variant,kind in variants:
        jobs.append((f'{variant}_{kind}_d6_r{trial}',variant,kind,roots,6,1,0))
jobs += [('counts_id','count','id',roots,6,1,0),('counts_q','count','q',roots,6,1,0),
         ('timed_250ms','raw','id',roots,30,1,250),
         ('ui_worker','ui','worker',roots,6,1,0),
         ('replay_fresh','raw','id',data/'replay.tsv',6,1,0),
         ('replay_persistent','raw','persist',data/'replay.tsv',6,1,0)]
started=time.time()
for number,(label,variant,kind,positions,depth,rounds,budget) in enumerate(jobs):
    output=data/(label+'.jsonl')
    if output.exists() and output.stat().st_size:continue
    print(f'{number+1}/{len(jobs)} {label}',flush=True)
    (data/'progress.json').write_text(json.dumps({'step':number+1,'total':len(jobs),'job':label,'elapsed':time.time()-started}))
    with output.with_suffix('.tmp').open('w') as f:
        subprocess.run([str(HERE/'bin'/('bench_'+variant)),str(positions),kind,str(depth),str(rounds),str(budget)],stdout=f,check=True,timeout=240)
    output.with_suffix('.tmp').rename(output)
print('Sampling optimized, uninstrumented search for 18 seconds...',flush=True)
with subprocess.Popen([str(HERE/'bin/bench_raw'),str(roots),'sample','6','22']) as p:
    subprocess.run(['sample',str(p.pid),'18','1','-file',str(data/'sample.txt')],check=True,stdout=subprocess.DEVNULL)
    if p.wait():raise RuntimeError('Sample workload failed')
(data/'progress.json').write_text(json.dumps({'complete':True,'elapsed':time.time()-started}))
print('Measurements complete',round(time.time()-started,1),'seconds',flush=True)

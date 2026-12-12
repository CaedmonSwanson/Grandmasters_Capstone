from pathlib import Path
import subprocess, json, random, time, sys
P=Path(__file__).resolve().parent
POSITIONS=P/'data/positions.tsv'
def run(mode,depth,rounds,names,output,ms=0):
    jobs=[(v,p,r) for r in range(rounds) for p in range(18) for v in names]
    random.Random(45319).shuffle(jobs)
    path=P/'data'/output
    existing=[json.loads(x) for x in path.read_text().splitlines()] if path.exists() else []
    done={(r['variant'],r['id'],r['round']) for r in existing}
    with path.open('a') as f:
        for i,(v,p,r) in enumerate(jobs):
            if (v,p,r) in done:continue
            proc=subprocess.run([str(P/'bin'/f'{v}_{mode}/bench'),str(POSITIONS),str(p),str(depth),'1','ignored',str(ms)],capture_output=True,text=True,timeout=120)
            if proc.returncode:raise RuntimeError((v,p,proc.stderr))
            row=json.loads(proc.stdout);row.update(variant=v,round=r,mode=mode,requested_depth=depth,budget_ms=ms)
            f.write(json.dumps(row)+'\n');f.flush()
            if i%36==0:print(output,i+1,len(jobs),v,p,flush=True)
    print('DONE',output,time.ctime(),flush=True)
if __name__=='__main__':
    mode=sys.argv[1]
    if mode=='raw':run('raw',6,3,['hist_q','hist_see','lazy_fullsee','eager_selective','q','see','killers','history','both','noq','special_q','see_zero'],'raw.jsonl')
    elif mode=='profile':
        names=['hist_q','hist_see','lazy_fullsee','eager_selective','q','see','killers','history','both','noq']
        run('count',6,1,names,'counts.jsonl')
        run('profile',6,1,names,'profiles.jsonl')
    elif mode=='timed':run('raw',20,1,['hist_see','q','see','killers','history','both','noq'],'timed_2s.jsonl',2000)

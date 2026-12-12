from pathlib import Path
import subprocess,json,random,time,sys
P=Path(__file__).resolve().parent
# Run searches sequentially to avoid contaminating timing with our own contention.
output=sys.argv[1];depths=[int(x) for x in sys.argv[2].split(',')]
names=sys.argv[3].split(',');repeats=int(sys.argv[4]) if len(sys.argv)>4 else 1
ids=[int(x) for x in sys.argv[5].split(',')] if len(sys.argv)>5 else list(range(12))
jobs=[(r,d,i,n) for r in range(repeats) for d in depths for i in ids for n in names]
random.Random(453).shuffle(jobs)
start=time.time()
with (P/'data'/output).open('a',buffering=1) as out:
 for j,(r,d,i,n) in enumerate(jobs):
  try:
   result=subprocess.run([str(P/'bin'/n),str(P/'positions.tsv'),str(i),str(d)],capture_output=True,text=True,timeout=45)
   if result.returncode:raise RuntimeError(result.stderr[-600:])
   data=json.loads(result.stdout)
  except Exception as e:
   data={'id':i,'depth':d,'error':str(e)}
  data.update(variant=n,repeat=r)
  out.write(json.dumps(data)+'\n')
  print(f'{j+1}/{len(jobs)} {n} d{d} p{i}: '+(f'{data["cpu"]:.3f}s score {data["score"]}' if 'cpu' in data else data['error'])+f' / elapsed {time.time()-start:.1f}s',flush=True)

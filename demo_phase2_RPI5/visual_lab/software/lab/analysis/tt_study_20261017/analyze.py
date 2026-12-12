from pathlib import Path
import json,statistics,collections,csv,math
P=Path(__file__).resolve().parent

def read(name):
 p=P/'data'/name
 return [json.loads(x) for x in p.read_text().splitlines()] if p.exists() else []

def aggregate(rows):
 groups=collections.defaultdict(list)
 for r in rows:
  if 'error' not in r:groups[(r['variant'],r['depth'],r['id'])].append(r)
 result={}
 for (v,d,i),rs in groups.items():
  result.setdefault(str(d),{}).setdefault(v,[]).append({
   **rs[0], 'cpu':statistics.median(r['cpu'] for r in rs),
   'wall':statistics.median(r['wall'] for r in rs),
   'cpu_min':min(r['cpu'] for r in rs),'cpu_max':max(r['cpu'] for r in rs),'repeats':len(rs)})
 for d,variants in result.items():
  ref={r['id']:r for r in variants.get('q',[])}
  for v,rs in list(variants.items()):
   rs.sort(key=lambda x:x['id'])
   matched=[r for r in rs if r['id'] in ref]
   cpu=sum(r['cpu'] for r in rs)
   ratios=[ref[r['id']]['cpu']/r['cpu'] for r in matched]
   variants[v]={'positions':rs,'cpu':cpu,'wall':sum(r['wall'] for r in rs),
    'speed':sum(ref[r['id']]['cpu'] for r in matched)/sum(r['cpu'] for r in matched) if matched else None,
    'median_speed':statistics.median(ratios) if ratios else None,
    'geo_speed':math.exp(statistics.mean(math.log(x) for x in ratios)) if ratios else None,
    'score_mismatches':[r['id'] for r in matched if r['score']!=ref[r['id']]['score']],
    'move_differences':[r['id'] for r in matched if r['move']!=ref[r['id']]['move']]}
 return result

validation=aggregate(read('validation.jsonl')+read('depth5_validation.jsonl'))
screen=aggregate(read('screen.jsonl')+read('depth6.jsonl')+read('extras.jsonl'))
counts=aggregate(read('counts.jsonl'))
micro=collections.defaultdict(list)
for r in read('hash_micro.jsonl'):micro[(r['variant'],r['id'])].append(r['cpu']*1e9/r['loops'])
micro_rows=[]
for i in range(12):
 if ('q',i) in micro and ('q_oldhash',i) in micro:
  new=statistics.median(micro['q',i]);old=statistics.median(micro['q_oldhash',i])
  micro_rows.append({'id':i,'old_ns':old,'new_ns':new,'speed':old/new})
result={'validation':validation,'screen':screen,'counts':counts,'micro':micro_rows,
 'history_tests':json.loads((P/'data/history_tests.json').read_text()),
 'positions':json.loads((P/'positions.json').read_text()),
 'sanitizer':{'runs':len(read('sanitizer.jsonl')),'errors':[r for r in read('sanitizer.jsonl') if 'error' in r]},
 'errors':[r for f in ['screen.jsonl','depth6.jsonl','extras.jsonl','validation.jsonl','counts.jsonl','depth5_validation.jsonl'] for r in read(f) if 'error' in r]}
(P/'data/summary.json').write_text(json.dumps(result,indent=2))
with (P/'data/comparison.csv').open('w') as f:
 w=csv.writer(f);w.writerow(['dataset','depth','variant','positions','cpu_seconds','speedup_vs_q','median_position_speedup','score_mismatches'])
 for label,data in [('validated',validation),('screening',screen)]:
  for d,vs in data.items():
   for v,x in vs.items():w.writerow([label,d,v,len(x['positions']),x['cpu'],x['speed'],x['median_speed'],len(x['score_mismatches'])])
print('Summary written. Validated depth 6:')
for v,x in validation.get('6',{}).items():print(v,len(x['positions']),round(x['cpu'],3),round(x['speed'],3) if x['speed'] else None,'score differences',x['score_mismatches'])
if micro_rows:
 old=statistics.mean(x['old_ns'] for x in micro_rows);new=statistics.mean(x['new_ns'] for x in micro_rows)
 print('Make+undo mean per-position medians, ns:',old,new,'speed',old/new)

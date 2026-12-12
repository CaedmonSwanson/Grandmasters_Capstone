from pathlib import Path
from collections import defaultdict
import json,statistics as st
p=Path(__file__).resolve().parent
rows=[json.loads(x) for x in (p/'data/screen.jsonl').read_text().splitlines()];g=defaultdict(list)
for r in rows:g[r['variant']].append(r)
old={r['id']:r for r in g['old']}
for v,rs in g.items():
 ratios=[old[r['id']]['cpu']/r['cpu'] for r in rs if r['id'] in old]
 disagree=[(r['id'],r['score'],old[r['id']]['score']) for r in rs if r['id'] in old and r['score']!=old[r['id']]['score']]
 print(v,len(rs),'sum cpu',round(sum(r['cpu'] for r in rs),3),'median speed',round(st.median(ratios),3) if ratios else None,'score diffs',disagree[:10])
rows=[json.loads(x) for x in (p/'data/counts.jsonl').read_text().splitlines()]
for v in ['old','see']:
 rs=[r for r in rows if r['variant']==v];total=sum(sum(r['q_calls']) for r in rs);print(v,'calls',total,'roots',sum(r['q_calls'][0] for r in rs),'avg extra',sum(sum(i*n for i,n in enumerate(r['q_calls'])) for r in rs)/total)
 for k in ['q_standpat','q_cutoff','q_exhausted','q_checks','q_tried','q_available','q_skipped','q_firstcut']:print(k,sum(sum(r[k]) for r in rs)/total)

from pathlib import Path
import subprocess, json, hashlib, csv
ROOT=Path(__file__).resolve().parents[2]
OUT=Path(__file__).resolve().parent
SNAP=OUT/'snapshot'
for name in ['chess.c','chess.h','search.c','search.h','piece_tables.c','piece_tables.h']:
 (SNAP/name).write_bytes((ROOT/name).read_bytes())
for name in ['chess.c','chess.h']:
 (SNAP/('previous_'+name)).write_bytes(subprocess.check_output(['git','show','HEAD:'+name],cwd=ROOT))
manifest={'commit':subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip(),
 'sources':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in SNAP.iterdir()}}
(OUT/'source_manifest.json').write_text(json.dumps(manifest,indent=2))
run=ROOT/'bot_fight/results/run_20261017_223216_36099_2'
positions=[]
for stage,ply in [('opening',12),('middle',40),('late',85)]:
 for game in range(1,5):
  f=run/f'game_{game:03d}.moves.tsv'
  rows=list(csv.DictReader(f.open(),delimiter='\t'))
  assert len(rows)>ply
  positions.append({'id':len(positions),'stage':stage,'game':game,'ply':ply,
    'source':str(f.relative_to(ROOT)),'moves':' '.join(r['uci'] for r in rows[:ply])})
(OUT/'positions.json').write_text(json.dumps(positions,indent=2))
(OUT/'positions.tsv').write_text(''.join(f"{p['id']}\t{p['stage']}_g{p['game']}_p{p['ply']}\t{p['moves']}\n" for p in positions))
print('Snapshotted sources and 12 fixed positions, with full repetition histories.')

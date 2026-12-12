from pathlib import Path
import subprocess,json,hashlib
p=Path(__file__).resolve().parent;d=p/'bin/ui_worker';d.mkdir(exist_ok=True);flags=['-std=c11','-O2','-g','-I'+str(p/'snapshot'),'-I'+str(p)];objs=[]
for n in ['search','chess','piece_tables','bot_worker','bot_registry','profile','ui_worker_bench']:
 src=(p if n in ['profile','ui_worker_bench'] else p/'snapshot')/(n+'.c');obj=d/(n+'.o');extra=['-finstrument-functions'] if n in ['search','piece_tables'] else []
 subprocess.run(['cc',*flags,*extra,'-c',str(src),'-o',str(obj)],check=True);objs.append(str(obj))
subprocess.run(['cc',*objs,'-lm','-o',str(d/'bench')],check=True)
m=json.loads((p/'manifest.json').read_text());m['ui_worker_sha256']={n:hashlib.sha256((p/'snapshot'/n).read_bytes()).hexdigest() for n in ['bot_worker.c','bot_worker.h','bot_registry.c','bot_registry.h']};(p/'manifest.json').write_text(json.dumps(m,indent=2))

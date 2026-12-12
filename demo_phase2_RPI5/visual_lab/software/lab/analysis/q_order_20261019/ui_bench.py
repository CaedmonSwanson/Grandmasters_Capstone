from pathlib import Path
import subprocess,random,json,sys
P=Path(__file__).resolve().parent
def build(mode):
    d=P/'bin'/('ui_'+mode);d.mkdir(exist_ok=True)
    flags=['-std=c11','-O2','-g','-I'+str(P/'snapshot'),'-I'+str(P),'-DCOUNT=0']
    objs=[]
    for n in ['search','chess','piece_tables','bot_worker','bot_registry','profile','ui_worker_bench']:
        src=P/'bin/see_raw/search.c' if n=='search' else (P if n in ['profile','ui_worker_bench'] else P/'snapshot')/(n+'.c')
        obj=d/(n+'.o')
        hook=[]
        if n in ['search','piece_tables']:
            if mode=='default':hook=['-finstrument-functions']
            if mode=='after_inline':hook=['-finstrument-functions-after-inlining']
        r=subprocess.run(['cc',*flags,*hook,'-c',str(src),'-o',str(obj)],capture_output=True,text=True)
        if r.returncode:raise RuntimeError(r.stderr)
        objs.append(str(obj))
    subprocess.run(['cc',*objs,'-lm','-o',str(d/'bench')],check=True)
    print('built ui',mode,flush=True)
def run():
    modes=['default','after_inline','nohooks']
    for m in modes:build(m)
    jobs=[(m,b,r) for r in range(2) for b in ['pc_tb_MVV_LVA_TT_ID_PV_SEE','pc_tb_killer_TT_ID_PV_SEE'] for m in modes]
    random.Random(4219).shuffle(jobs)
    with (P/'data/ui.jsonl').open('w') as f:
        for m,b,r in jobs:
            result=subprocess.run([str(P/'bin'/('ui_'+m)/'bench'),str(P/'data/positions.tsv'),b,'1'],capture_output=True,text=True,timeout=150)
            if result.returncode:raise RuntimeError((m,b,result.stderr))
            for line in result.stdout.splitlines():
                row=json.loads(line);row.update(mode=m,round=r);f.write(json.dumps(row)+'\n')
            f.flush();print('DONE',m,b,r,flush=True)
if __name__=='__main__':run()

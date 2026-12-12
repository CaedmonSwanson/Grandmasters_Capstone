from pathlib import Path
import subprocess,sys,json
P=Path(__file__).resolve().parent
variants={
 'tt_small':{'MODE':1,'TTBITS':16},
 'tt_medium':{'MODE':1,'TTBITS':18},
 'leaf_move_small':{'MODE':1,'LEAFCACHE':1,'HASHMOVE':1,'TTBITS':16},
 'leaf_move_keep':{'MODE':1,'LEAFCACHE':1,'HASHMOVE':1,'DEPTHKEEP':1},
 'qcache':{'MODE':1,'QCACHE':1},
 'qcache_move':{'MODE':1,'QCACHE':1,'HASHMOVE':1},
 'qcache_move4x':{'MODE':1,'QCACHE':1,'HASHMOVE':1,'TTBITS':22},
 'leaf':{'MODE':1,'LEAFCACHE':1},
 'leaf_move':{'MODE':1,'LEAFCACHE':1,'HASHMOVE':1},
 'leaf_move4x':{'MODE':1,'LEAFCACHE':1,'HASHMOVE':1,'TTBITS':22},
 'leaf_history':{'MODE':3,'LEAFCACHE':1},
 'leaf_open_unsafe':{'MODE':2,'LEAFCACHE':1},
 'leaf_killer':{'MODE':1,'LEAFCACHE':1,'HASHMOVE':1,'KILLER':1},
 'moveonly':{'MODE':5,'HASHMOVE':1},
 'q':{'MODE':0},
 'q_oldhash':{'MODE':0,'OLDHASH':1},
 'tt':{'MODE':1},
 'tt4x':{'MODE':1,'TTBITS':22},
 'history':{'MODE':3},
 'open_unsafe':{'MODE':2},
 'repeat_guard_unsafe':{'MODE':4},
 'hashmove':{'MODE':1,'HASHMOVE':1},
 'hashmove4x':{'MODE':1,'HASHMOVE':1,'TTBITS':22},
 'hashmove_keep':{'MODE':1,'HASHMOVE':1,'DEPTHKEEP':1},
 'hashmove_killer':{'MODE':1,'HASHMOVE':1,'KILLER':1},
 'killer':{'MODE':1,'KILLER':1},
 'history_move':{'MODE':3,'HASHMOVE':1},
 'raw':{'MODE':1,'FASTPOW':1,'QFILTER':1},
 'hashmove_raw':{'MODE':1,'HASHMOVE':1,'FASTPOW':1,'QFILTER':1},
 'open_move_unsafe':{'MODE':2,'HASHMOVE':1},
}
(P/'variants.json').write_text(json.dumps(variants,indent=2))
args=sys.argv[1:]
count=int('--count' in args);san='--sanitize' in args
names=[a for a in args if not a.startswith('--')] or list(variants)
flags=['-std=c11','-O2','-g','-Wall','-Wextra','-Wno-unused-function','-I'+str(P/'snapshot'),'-I'+str(P)]
if san:flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
for name in names:
 defs=variants[name]|{'COUNT':count}
 opts=flags+[f'-D{k}={v}' for k,v in defs.items()]
 objects=[]
 for src,stem in [('chess_previous.c' if defs.get('OLDHASH') else 'chess_bench.c','chess'),('search_bench.c','search'),('snapshot/piece_tables.c','tables'),('harness.c','harness')]:
  obj=P/'bin'/f'{name}_{count}_{int(san)}_{stem}.o'
  subprocess.run(['cc',*opts,'-c',str(P/src),'-o',str(obj)],check=True)
  objects.append(str(obj))
 exe=P/'bin'/(name+('_count' if count else '')+('_san' if san else ''))
 subprocess.run(['cc',*opts,*objects,'-lm','-o',str(exe)],check=True)
 print(exe.name,flush=True)

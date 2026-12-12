"""Experiment only: cheaper shallow iterations; never reuse their score bounds."""
from pathlib import Path
import subprocess,json
H=Path(__file__).resolve().parent
base=(H/'bin/raw/search.c').read_text()
for mode,expr in [('q_after2','ply_depth_i <= 2'),('q_after3','ply_depth_i <= 3'),('q_quarter','ctx->time_ms > 0 && search_now() < q_warmup_end')]:
 s=base.replace('#include "measure.h"','#include "measure.h"\nstatic bool bench_without_q;\nstatic double q_warmup_end;')
 # bool requires stdbool before global, because measure.h only includes stdint.
 s='#include <stdbool.h>\n'+s
 start=s.index('int Quiesce(');end=s.index('int alpha_beta_minimax(',start)
 c=s[start:end];c=c.replace('    int best_score;','    if(bench_without_q) return ctx->evaluate(chess_state);\n    int best_score;',1)
 s=s[:start]+c+s[end:]
 s=s.replace('bool tt_safe = chess_state->repetition_start == chess_state->ply_count;',
             'bool tt_safe = !bench_without_q && chess_state->repetition_start == chess_state->ply_count;')
 # Profiling roots always start with an empty table; hints survive iterations.
 marker='        bench_iteration(ply_depth_i,0);'
 assert s.count(marker)==1
 s=s.replace(marker,f'''        if(ply_depth_i==1) q_warmup_end=search_now()+ctx->time_ms/4000.0;
        bench_without_q=({expr});
{marker}''')
 p=H/'bin'/mode;p.mkdir(exist_ok=True);(p/'search.c').write_text(s)
 flags=['cc','-std=c11','-O2','-g','-I'+str(H/'bin/raw')]
 subprocess.run([*flags,'-c',str(p/'search.c'),'-o',str(p/'search.o')],check=True)
 exe=H/'bin'/('bench_'+mode)
 subprocess.run([*flags,str(H/'harness.c'),str(p/'search.o'),str(H/'bin/raw/chess.o'),str(H/'bin/raw/piece_tables.o'),str(H/'snapshot/bot_worker.c'),str(H/'snapshot/bot_registry.c'),'-lm','-o',str(exe)],check=True)
for trial in range(3):
 for mode in ['q_after2','q_after3']:
  print(mode,trial,flush=True)
  with (H/'data'/f'{mode}_d6_r{trial}.jsonl').open('w') as f:
   subprocess.run([str(H/'bin'/('bench_'+mode)),str(H/'data/positions.tsv'),'id','6','1'],stdout=f,check=True)
for mode in ['raw','q_after2','q_after3','q_quarter']:
 print('Timed 1 second:',mode,flush=True)
 with (H/'data'/f'{mode}_timed1s.jsonl').open('w') as f:
  subprocess.run([str(H/'bin'/('bench_'+mode)),str(H/'data/positions.tsv'),'id','30','1','1000'],stdout=f,check=True)

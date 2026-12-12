"""Build measurement copies; handwritten engine and normal UI stay untouched."""
from pathlib import Path
import json,re,subprocess,shutil
HERE=Path(__file__).resolve().parent
SNAP=HERE/'snapshot'

def replace_once(s,a,b):
    assert s.count(a)==1,(a,s.count(a))
    return s.replace(a,b)

def instrument(s):
    s='#include "measure.h"\n'+s
    # Count calls/branches independently from the UI's partial node counters.
    for name,end in [('Quiesce','int alpha_beta_minimax('),
                     ('alpha_beta_minimax','// Reserve enough range'),
                     ('alpha_beta_minimax_TT','// Helper funtion, call it only')]:
        start=s.index('int '+name+'(')
        finish=s.index(end,start+10)
        chunk=s[start:finish]
        brace=chunk.index('{')+1
        if name=='Quiesce':
            chunk=chunk[:brace]+'\n    BC(q[SLOT(ply)]); BA(q_generated,legal_moves->count);'+chunk[brace:]
            chunk=chunk.replace('if(in_check){','if(in_check){\n        BC(q_incheck);',1)
            chunk=chunk.replace('if(best_score >= beta) return best_score;',
                'if(best_score >= beta){BC(q_standpat);return best_score;}',1)
            chunk=chunk.replace('if(best_score <= alpha) return best_score;',
                'if(best_score <= alpha){BC(q_standpat);return best_score;}',1)
            chunk=chunk.replace('// Make move, get score, undo move','BC(qtried[SLOT(ply)]);\n            // Make move, get score, undo move')
        else:
            chunk=chunk[:brace]+'\n    BC(ab[SLOT(ply)]); BC(remaining[SLOT(depth)]);'+chunk[brace:]
            chunk=chunk.replace('// Not at leaf node yet, continue search',
                'BA(candidates[SLOT(ply)],legal_moves.count);\n    // Not at leaf node yet, continue search')
            chunk=chunk.replace('for(int child = 0; child < legal_moves.count; child++){',
                'for(int child = 0; child < legal_moves.count; child++){\n            BC(tried[SLOT(ply)]);')
            chunk=chunk.replace('if(beta <= alpha){',
                'if(beta <= alpha){\n                BC(cuts[SLOT(ply)]); if(child==0) BC(firstcuts[SLOT(ply)]); BA(skipped[SLOT(ply)],legal_moves.count-child-1);')
        if name=='alpha_beta_minimax_TT':
            chunk=chunk.replace('bool tt_safe = chess_state->repetition_start == chess_state->ply_count;',
                '''bool tt_safe = chess_state->repetition_start == chess_state->ply_count;
    BC(probes); if(tt_safe) BC(safe);
    if(tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key){
        BC(matches); if(tt_entry->depth >= depth) BC(deep);
    }''')
            chunk=chunk.replace('best_move_reorder(&legal_moves, tt_entry->best);',
                'BC(hash_order); best_move_reorder(&legal_moves, tt_entry->best);')
            chunk=chunk.replace('best_move_reorder(&legal_moves, ctx->PV_line[ply]);',
                'BC(pv_order); best_move_reorder(&legal_moves, ctx->PV_line[ply]);')
        s=s[:start]+chunk+s[finish:]
    s=replace_once(s,'ctx->current_iteration_depth = ply_depth_i;',
        'bench_iteration(ply_depth_i,0);\n        ctx->current_iteration_depth = ply_depth_i;')
    s=replace_once(s,'ctx->completed_iteration_depth = ply_depth_i;',
        'ctx->completed_iteration_depth = ply_depth_i;\n        bench_iteration(ply_depth_i,1);')
    return s

source=instrument((SNAP/'search.c').read_text())
variants={'raw':source,'count':source,'ui':source}
variants['lean']=re.sub(r'ctx->estimated_leaves_pruned \+= .*?;', '', source).replace('ChessLine child_line = {0};','ChessLine child_line;')
q=source.index('int Quiesce(');end=source.index('int alpha_beta_minimax(',q)
chunk=source[q:end]
chunk=replace_once(chunk,'    // Enforce ordering', '''    // Experiment only: don't insertion-sort quiet moves that qsearch skips.
    if(!in_check){
        int write=0;
        for(int i=0;i<legal_moves->count;i++){
            chess_move_t move=legal_moves->moves[i];
            if(chess_state->board[move.to]!=EMPTY || move.type==32 ||
               (move.type>0 && move.type<=4)) legal_moves->moves[write++]=move;
        }
        legal_moves->count=write;
    }
    // Enforce ordering''')
variants['qfilter']=source[:q]+chunk+source[end:]
variants['combined']=re.sub(r'ctx->estimated_leaves_pruned \+= .*?;', '', variants['qfilter']).replace('ChessLine child_line = {0};','ChessLine child_line;')
variants['no_pv']=source.replace('bool have_pv_move = onPV && ply < ctx->PV_length;',
    'bool have_pv_move = false; (void)onPV;').replace('best_move_reorder(&legal_moves, ctx->PV_line[0]);','(void)0;')
variants['no_hash']=source.replace('BC(hash_order); best_move_reorder(&legal_moves, tt_entry->best);','BC(hash_order);')
flags=['-std=c11','-O2','-g','-Wall','-Wextra','-Wno-unused-function']
for variant,search in variants.items():
    folder=HERE/'bin'/variant;folder.mkdir(exist_ok=True)
    for h in SNAP.glob('*.h'):shutil.copy2(h,folder/h.name)
    shutil.copy2(HERE/'measure.h',folder/'measure.h')
    objects=[]
    for module in ['search','chess','piece_tables']:
        text=search if module=='search' else (SNAP/f'{module}.c').read_text()
        extra=[]
        if variant=='count':
            funcs=re.findall(r'^\s*(?:static\s+)?(?:void|bool|int|double|uint\d+_t|chess_move_undo_t)\s+(\w+)\s*\([^;]*?\)\s*\{',text,re.M)
            assert len(funcs)==len(set(funcs))
            text+='\nvoid *'+module+'_profile_addresses[]={'+','.join('(void *)'+n for n in funcs)+'};\n'
            text+='const char *'+module+'_profile_names[]={'+','.join(json.dumps(n) for n in funcs)+'};\n'
            text+='int '+module+'_profile_count='+str(len(funcs))+';\n'
            extra=['-finstrument-functions','-DCOUNT=1']
        elif variant=='ui' and module in ['search','piece_tables']:
            extra=['-finstrument-functions']
        (folder/f'{module}.c').write_text(text)
        obj=folder/f'{module}.o';objects.append(obj)
        subprocess.run(['cc',*flags,*extra,'-I'+str(folder),'-c',str(folder/f'{module}.c'),'-o',str(obj)],check=True)
    common=[HERE/'harness.c']
    if variant!='count':common += [SNAP/'bot_worker.c',SNAP/'bot_registry.c']
    subprocess.run(['cc',*flags,'-I'+str(folder),*(['-DCOUNT_BUILD'] if variant=='count' else []),
                    *map(str,common),*map(str,objects),'-lm','-o',str(HERE/'bin'/('bench_'+variant))],check=True)
    print('Built',variant,flush=True)

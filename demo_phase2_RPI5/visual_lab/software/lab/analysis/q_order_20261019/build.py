from pathlib import Path
import re, subprocess, sys, json
P = Path(__file__).resolve().parent
ROOT = P.parents[1]
OLD = ROOT / 'analysis/see_q_20261018/snapshot'
NAMES = ['hist_q','hist_see','lazy_fullsee','eager_selective','q','see','killers','history','both','noq','special_q','see_zero','quiet_control','two_killers']

def once(s,a,b):
    assert s.count(a)==1,(a[:80],s.count(a))
    return s.replace(a,b)

def function(s,name):
    m=re.search(r'^(?:static )?(?:int|bool|void|double) '+name+r'\(',s,re.M)
    assert m,name
    a=m.start(); b=s.index('{',a); i=b+1; level=1
    while level:
        if s[i]=='{': level+=1
        if s[i]=='}': level-=1
        i+=1
    return a,i,s[a:i]

def change_func(s,name,fn):
    a,b,c=function(s,name)
    return s[:a]+fn(c)+s[b:]

def sources(name):
    d=OLD if name.startswith('hist_') else P/'snapshot'
    files={n:(d/n).read_text() for n in ['search.c','search.h','chess.c','chess.h','piece_tables.c','piece_tables.h']}
    s=files['search.c']
    if name=='lazy_fullsee':
        _,_,oldq=function((OLD/'search.c').read_text(),'SEE_Quiesce')
        oldq='    Static_Exchange_Eval_Order(legal_moves, chess_state);\n\n'
        def patch(q):
            a=q.index('    // Enforce ordering'); b=q.index('    for(int i = 0; i < legal_moves->count; i++){\n        chess_move_t move',a)
            q=q[:a]+oldq+q[b:]
            a=q.index('        bool reject = false;'); b=q.index('        // Make move, get score, undo move',a); q=q[:a]+q[b:]
            a=q.index('        // Keep checks and repetition draws'); b=q.index('        // Let child decide',a)
            return q[:a]+q[b:]
        s=change_func(s,'SEE_Quiesce',patch)
    if name=='eager_selective':
        def eager(q):
            marker='    chess_move_t unused = {0};'
            block='    chess_move_list_t eager_moves;\n    if(legal_moves == NULL){\n        generate_legal_moves(chess_state, &eager_moves);\n        legal_moves = &eager_moves;\n    }\n\n'
            return once(q,marker,block+marker)
        s=change_func(s,'SEE_Quiesce',eager)
    if name in ['killers','quiet_control']: s=s.replace('keys[i] = ctx->history[state->turn][move.from][move.to];','keys[i] = 0;')
    if name in ['history','quiet_control']:
        for i in range(4):
            a='ply < PV_MAX_PLY && same_move(move, ctx->killers[ply]['+str(i)+'])'
            s=s.replace(a,'false && '+a)
    if name=='two_killers':
        for i in [2,3]:
            a='ply < PV_MAX_PLY && same_move(move, ctx->killers[ply]['+str(i)+'])'
            s=s.replace(a,'false && '+a)
    if name=='noq': s=s.replace('ctx->quiesce = SEE_Quiesce;', 'ctx->quiesce = NULL;')
    if name=='see_zero': s=s.replace('reject = see < -100;', 'reject = see < 0;')
    if name=='special_q':
        helper='''static void q_tactical_order(const chess_state_t *state, chess_move_list_t *moves){
    int keys[256];
    for(int i = 0; i < moves->count; i++){
        chess_move_t m = moves->moves[i];
        int victim = m.type == 32 ? 100 : piece_val[state->board[m.to] & 7];
        int gain = m.type >= 1 && m.type <= 4 ? piece_val[m.type + 1] - 100 : 0;
        keys[i] = 16 * (victim + gain) - piece_val[state->board[m.from] & 7];
    }
    for(int i = 1; i < moves->count; i++){
        int k = keys[i], j = i - 1;
        chess_move_t m = moves->moves[i];
        while(j >= 0 && keys[j] < k){
            keys[j + 1] = keys[j];
            moves->moves[j + 1] = moves->moves[j];
            j--;
        }
        keys[j + 1] = k;
        moves->moves[j + 1] = m;
    }
}
'''
        s=s.replace('int SEE_Quiesce(',helper+'\nint SEE_Quiesce(',1)
        s=change_func(s,'SEE_Quiesce',lambda q:q.replace('ctx->order(chess_state, legal_moves);','q_tactical_order(chess_state, legal_moves);'))
    bot='pc_tb_MVV_LVA_q_TT_ID_PV' if name in ['hist_q','q'] else 'pc_tb_killer_TT_ID_PV_SEE' if name in ['both','killers','history','noq','special_q','see_zero','quiet_control','two_killers'] else 'pc_tb_MVV_LVA_TT_ID_PV_SEE'
    s+='\nbool experiment_choose(SearchContext *ctx, chess_state_t *s, chess_move_t *m, int depth){ return '+bot+'(ctx,s,m,depth); }\n'
    files['search.c']=s
    return files

def instrument(s):
    for name in ['Quiesce','SEE_Quiesce']:
        def patch(q):
            q=q.replace('{','{\n    int qd = QE();',1)
            q=q.replace('if(search_timed_out(ctx)) return 0;','if(search_timed_out(ctx)) return QR(qd,Q_TIMEOUT,0);')
            q=q.replace('if(chess_state->game_result == 3) return 0;','if(chess_state->game_result == 3) return QR(qd,Q_DRAW,0);')
            a='bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);'
            q=q.replace(a,a+'\n    if(in_check) QADD(checks[qd],1);')
            q=q.replace('return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;','return QR(qd,Q_TERMINAL,chess_state->turn == WHITE ? -32000 + ply : 32000 - ply);')
            q=q.replace('return 0;','return QR(qd,Q_TERMINAL,0);')
            marker=q.index('    // Remove quiet moves')
            q=q[:marker].replace('return best_score;','return QR(qd,Q_STANDPAT,best_score);')+q[marker:]
            target='    for(int i = 0; i < legal_moves->count; i++){\n        chess_move_t move'
            q=q.replace(target,'    QADD(available[qd],legal_moves->count);\n'+target)
            q=q.replace('int score = '+name+'(', 'QADD(tried[qd],1);\n        int score = '+name+'(')
            for cond in ['best_score >= beta','best_score <= alpha']:
                q=q.replace('if('+cond+') return best_score;', 'if('+cond+'){QADD(skipped[qd],legal_moves->count-i-1);if(i==0)QADD(firstcut[qd],1);return QR(qd,Q_CUTOFF,best_score);}')
            q=q.replace('    return best_score;','    return QR(qd,Q_EXHAUSTED,best_score);')
            q=q.replace('int see = piece_val[victim & 7] - Static_Exchange_Eval(', 'QADD(see_candidates,1);\n            int see = piece_val[victim & 7] - Static_Exchange_Eval(')
            q=q.replace('            reject = see <','            if(see < 0) QADD(see_negative,1);\n            reject = see <')
            q=q.replace('                continue;','                QADD(see_reject[qd],1);\n                continue;')
            q=q.replace('generate_legal_moves(chess_state, &legal_child_moves);','GENDEPTH(qd+1); generate_legal_moves(chess_state, &legal_child_moves); GENDEPTH(-1);')
            return q
        s=change_func(s,name,patch)
    for name in ['alpha_beta_minimax_TT','alpha_beta_minimax_TT_V2']:
        if name+'(' in s:
            s=change_func(s,name,lambda c:c.replace('generate_legal_moves(chess_state, &legal_moves);','GENDEPTH(depth==0 ? 0 : -1); generate_legal_moves(chess_state, &legal_moves); GENDEPTH(-1);'))
    s=s.replace('ctx->current_iteration_depth = ply_depth_i;','iter_mark(ply_depth_i,0);\n        ctx->current_iteration_depth = ply_depth_i;')
    s=s.replace('ctx->completed_iteration_depth = ply_depth_i;','ctx->completed_iteration_depth = ply_depth_i;\n        iter_mark(ply_depth_i,1);')
    s=s.replace('    int SEE_scores[legal_moves->count];','    int SEE_scores[legal_moves->count];\n    QADD(order_nodes,1);')
    a='Static_Exchange_Eval(!chess_state->turn, scratch, legal_moves->moves[i].to, king_sq);'
    s=s.replace(a,a+'\n            QADD(see_candidates,1); if(SEE_scores[i]<0) QADD(see_negative,1);')
    return '#include "measure.h"\n'+s

def build(name,mode):
    d=P/'bin'/f'{name}_{mode}'
    d.mkdir(parents=True,exist_ok=True)
    files=sources(name)
    files['search.c']=instrument(files['search.c'])
    if name=='noq': files['search.c']=files['search.c'].replace('GENDEPTH(depth==0 ? 0 : -1)','GENDEPTH(-1)')
    for n,s in files.items():
        if mode=='profile' and n.endswith('.c'):
            module=n[:-2]
            funcs=re.findall(r'^\s*(?:static\s+)?(?:void|bool|int|double|uint\d+_t|chess_move_undo_t)\s+(\w+)\s*\([^;]*?\)\s*\{',s,re.M)
            assert len(funcs)==len(set(funcs)),module
            s+='\nvoid *'+module+'_profile_addresses[]={'+','.join('(void *)'+f for f in funcs)+'};\nconst char *'+module+'_profile_names[]={'+','.join(json.dumps(f) for f in funcs)+'};\nint '+module+'_profile_count='+str(len(funcs))+';\n'
        (d/n).write_text(s)
    flags=['-std=c11','-O2','-g','-Wno-unused-variable','-I'+str(d),'-I'+str(P),'-DCOUNT='+str(int(mode!='raw'))]
    if mode=='profile': flags+=['-DPROFILE']
    objs=[]
    for module in ['search','chess','piece_tables','profile','harness']:
        src=d/f'{module}.c' if module in ['search','chess','piece_tables'] else P/f'{module}.c'
        obj=d/f'{module}.o'
        extra=['-finstrument-functions'] if mode=='profile' and module in ['search','chess','piece_tables'] else []
        r=subprocess.run(['cc',*flags,*extra,'-c',str(src),'-o',str(obj)],text=True,capture_output=True)
        if r.returncode: raise RuntimeError(r.stderr)
        objs.append(str(obj))
    subprocess.run(['cc',*objs,'-lm','-o',str(d/'bench')],check=True)
    print('built',name,mode,flush=True)

if __name__=='__main__':
    for name in sys.argv[1].split(','):
        assert name in NAMES,name
        for mode in sys.argv[2].split(','): build(name,mode)

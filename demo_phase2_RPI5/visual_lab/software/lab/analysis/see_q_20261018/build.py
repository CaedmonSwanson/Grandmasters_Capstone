from pathlib import Path
import json,re,subprocess,difflib,sys
P=Path(__file__).resolve().parent
S={n:(P/'snapshot'/n).read_text() for n in ['search.c','chess.c','search.h','chess.h','piece_tables.c','piece_tables.h']}
def once(s,a,b):
 assert s.count(a)==1,(a[:100],s.count(a));return s.replace(a,b)
def func(s,name):
 a=s.index('int '+name+'(');b=s.index('{',a);level=1;e=b+1
 while level:
  if s[e]=='{':level+=1
  if s[e]=='}':level-=1
  e+=1
 return a,e,s[a:e]
def instrument(s):
 for name in ['Quiesce','SEE_Quiesce']:
  a,b,c=func(s,name)
  c=c.replace('{','{\n    int qd=QE();',1)
  c=c.replace('if(search_timed_out(ctx)) return 0;','if(search_timed_out(ctx)) return QR(qd,Q_TIMEOUT,0);')
  c=c.replace('if(chess_state->game_result == 3) return 0;','if(chess_state->game_result == 3) return QR(qd,Q_DRAW,0);')
  c=c.replace('if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;','if(in_check) return QR(qd,Q_TERMINAL,chess_state->turn == WHITE ? -32000 + ply : 32000 - ply);')
  c=c.replace('else return 0;','else return QR(qd,Q_TERMINAL,0);',1)
  c=c.replace('    int best_score;','    if(in_check) QADD(checks[qd],1);\n    int best_score;')
  split=c.index('    // Remove quiet moves')
  front=c[:split].replace('if(best_score >= beta) return best_score;','if(best_score >= beta) return QR(qd,Q_STANDPAT,best_score);').replace('if(best_score <= alpha) return best_score;','if(best_score <= alpha) return QR(qd,Q_STANDPAT,best_score);')
  c=front+c[split:]
  c=c.replace('    for(int i = 0; i < legal_moves->count; i++){\n        chess_move_t move', '    QADD(available[qd],legal_moves->count);\n    for(int i = 0; i < legal_moves->count; i++){\n        chess_move_t move')
  c=c.replace('int score = '+name+'(', 'QADD(tried[qd],1);\n        int score = '+name+'(')
  for gen in ['generate_legal_moves','generate_q_moves']:
   c=c.replace(gen+'(chess_state, &legal_child_moves);', 'GENDEPTH(qd+1); '+gen+'(chess_state, &legal_child_moves); GENDEPTH(-1);')
  for cond in ['best_score >= beta','best_score <= alpha']:
   c=c.replace('if('+cond+') return best_score;', 'if('+cond+'){QADD(skipped[qd],legal_moves->count-i-1);if(i==0)QADD(firstcut[qd],1);return QR(qd,Q_CUTOFF,best_score);}')
  c=c.replace('    return best_score;','    return QR(qd,Q_EXHAUSTED,best_score);')
  s=s[:a]+c+s[b:]
 a,b,c=func(s,'alpha_beta_minimax_TT')
 c=c.replace('generate_legal_moves(chess_state, &legal_moves);','GENDEPTH(depth==0 ? 0 : -1); generate_legal_moves(chess_state, &legal_moves); GENDEPTH(-1);')
 s=s[:a]+c+s[b:]
 s=once(s,'ctx->current_iteration_depth = ply_depth_i;','iter_mark(ply_depth_i,0);\n        ctx->current_iteration_depth = ply_depth_i;')
 s=once(s,'ctx->completed_iteration_depth = ply_depth_i;','ctx->completed_iteration_depth = ply_depth_i;\n        iter_mark(ply_depth_i,1);')
 # Ordering diagnostic: count reordered first moves and negative capture estimates.
 s=once(s,'    int SEE_scores[legal_moves->count];','    int SEE_scores[legal_moves->count];\n    chess_move_t old_first=legal_moves->moves[0];\n    QADD(order_nodes,1);')
 s=once(s,'Static_Exchange_Eval(!chess_state->turn, scratch, legal_moves->moves[i].to, king_sq);','Static_Exchange_Eval(!chess_state->turn, scratch, legal_moves->moves[i].to, king_sq);\n            QADD(see_candidates,1); if(SEE_scores[i]<0) QADD(see_negative,1);')
 s=once(s,'    // Done, now sorted using SEE','    if(old_first.from!=legal_moves->moves[0].from || old_first.to!=legal_moves->moves[0].to) QADD(order_changed,1);\n    // Done, now sorted using SEE')
 return '#include "measure.h"\n'+s

def variant(name):
 if name=='lazy_prune':
  s,c,h=variant('lazy')
  ps,_,_=variant('see_prune100')
  _,_,pq=func(ps,'Quiesce')
  block=pq[pq.index('        bool reject=false;'):pq.index('        // Make move, get score, undo move')]
  rejection=pq[pq.index('        if(reject &&'):pq.index('        // Get list of legal moves at this node:')]
  a,b,q=func(s,'Quiesce');q=once(q,'        // Make move, get score, undo move',block+'        // Make move, get score, undo move')
  q=once(q,'        // Get list of legal moves at this node:',rejection+'        // Get list of legal moves at this node:')
  return s[:a]+q+s[b:],c,h
 s=S['search.c'];c=S['chess.c'];h=S['chess.h']
 if name=='see_tie':
  s=once(s,'else SEE_scores[i] = -32000; // Non captures go to the back of the list','else SEE_scores[i] = -32000; // Non captures go to the back of the list\n        // Resolve equal exchange scores using the existing MVV/LVA priority.\n        if(capture && move_i.type == 0) SEE_scores[i] = SEE_scores[i]*1024 + piece_val[chess_state->board[move_i.to]&7] - piece_val[chess_state->board[move_i.from]&7]/10;')
 if name in ['no_order','special_order']:
  a,b,q=func(s,'Quiesce')
  if name=='no_order':q=q.replace('ctx->order(chess_state, legal_moves);','(void)0;')
  else:
   # Small independent ordering routine, captures and promotions, EP explicit.
   helper='''static void q_order(const chess_state_t *s,chess_move_list_t *ms){
    int keys[256];
    for(int i=0;i<ms->count;i++){
        chess_move_t m=ms->moves[i];
        int victim=m.type==32?100:piece_val[s->board[m.to]&7];
        int promote=m.type>=1 && m.type<=4 ? piece_val[m.type+1]-100 : 0;
        keys[i]=victim*16-piece_val[s->board[m.from]&7]+promote*16;
    }
    for(int i=1;i<ms->count;i++){
        int k=keys[i],j=i-1;chess_move_t m=ms->moves[i];
        while(j>=0&&keys[j]<k){keys[j+1]=keys[j];ms->moves[j+1]=ms->moves[j];j--;}
        keys[j+1]=k;ms->moves[j+1]=m;
    }
}
'''
   q=q.replace('ctx->order(chess_state, legal_moves);','q_order(chess_state, legal_moves);')
   s=s[:a]+helper+q+s[b:];return s,c,h
  s=s[:a]+q+s[b:]
 if name in ['see_prune','see_prune100']:
  # Cheap ordering first; evaluate only reached ordinary losing-material candidates.
  a,b,q=func(s,'Quiesce');threshold=0 if name=='see_prune' else -100
  at='        // Make move, get score, undo move'
  insert='''        bool reject=false;
        uint8_t victim=chess_state->board[move.to];
        uint8_t attacker=chess_state->board[move.from];
        // Keep evasions, special moves, king captures, and promotion-rank exchanges.
        if(!in_check && move.type==0 && victim!=EMPTY && (attacker&7)!=KING &&
           (move.to>>3)!=0 && (move.to>>3)!=7 && piece_val[victim&7]<piece_val[attacker&7]){
            uint8_t scratch[64], kings[2];
            memcpy(scratch,chess_state->board,sizeof scratch);
            memcpy(kings,chess_state->king_sq,sizeof kings);
            scratch[move.to]=scratch[move.from];scratch[move.from]=EMPTY;
            int see=piece_val[victim&7]-Static_Exchange_Eval(!chess_state->turn,scratch,move.to,kings);
            reject=see<THRESHOLD;
        }
'''.replace('THRESHOLD',str(threshold))
  q=once(q,at,insert+at)
  q=once(q,'chess_move_undo_t undo = make_bot_move(chess_state, move);','''chess_move_undo_t undo = make_bot_move(chess_state, move);
        if(reject && chess_state->game_result==0 && !under_attack(chess_state,chess_state->king_sq[chess_state->turn],unused,false)){
            undo_bot_move(chess_state,move,undo);
            QADD(see_reject[qd],1);
            continue;
        }''')
  s=s[:a]+q+s[b:]
 if name in ['qgen','qgen_see']:
  helper='''
// Generate pseudo-legal moves, discard quiets before king-safety filtering.
// When no tactical move survives, fall back to full legal generation so the
// caller can still distinguish stalemate from a quiet playable position.
void generate_q_moves(chess_state_t *s,chess_move_list_t *ms){
    chess_move_t unused={0};
    if(under_attack(s,s->king_sq[s->turn],unused,false)){
        generate_legal_moves(s,ms);
        return;
    }
    ms->count=0;
    uint64_t pieces=s->color_bitmask[s->turn];
    while(pieces){
        unsigned sq=__builtin_ctzll(pieces);pieces&=pieces-1;
        generate_piece_moves(s,ms,(uint8_t)sq);
    }
    int keep=0;
    for(int i=0;i<ms->count;i++){
        chess_move_t m=ms->moves[i];
        if(s->board[m.to]!=EMPTY || m.type==32 || (m.type>=1&&m.type<=4)) ms->moves[keep++]=m;
    }
    ms->count=keep;
    under_check_vectors(s,ms);
    if(!ms->count) generate_legal_moves(s,ms);
}
'''
  c+=helper;h+='\nvoid generate_q_moves(chess_state_t*,chess_move_list_t*);\n'
  a,b,q=func(s,'SEE_Quiesce' if name=='qgen_see' else 'Quiesce')
  q=q.replace('generate_legal_moves(chess_state, &legal_child_moves);','generate_q_moves(chess_state, &legal_child_moves);')
  s=s[:a]+q+s[b:]
 if name in ['lazy','lazy_see']:
  c+="""
// Cheap exact stalemate guard for early stand-pat returns.
bool has_any_legal_move(chess_state_t *s){
    uint64_t bits=s->color_bitmask[s->turn];
    while(bits){
        unsigned sq=__builtin_ctzll(bits);bits&=bits-1;
        chess_move_list_t ms={.count=0};
        generate_piece_moves(s,&ms,(uint8_t)sq);
        under_check_vectors(s,&ms);
        if(ms.count) return true;
    }
    return false;
}
"""
  h+='\nbool has_any_legal_move(chess_state_t*);\n'
  for fn in ['Quiesce','SEE_Quiesce']:
   a,b,q=func(s,fn)
   q=q.replace('if(legal_moves->count == 0){','if(legal_moves && legal_moves->count == 0){',1)
   for condition in ['best_score >= beta','best_score <= alpha']:
    q=q.replace('if('+condition+') return best_score;', 'if('+condition+'){\n                if(!legal_moves && !has_any_legal_move(chess_state)) return QR(qd,Q_TERMINAL,0);\n                return QR(qd,Q_STANDPAT,best_score);\n            }',1)
   marker='    // Remove quiet moves (ones without capture or check evation)'
   block="""    chess_move_list_t local_moves;
    if(!legal_moves){
        generate_legal_moves(chess_state,&local_moves);
        legal_moves=&local_moves;
        if(!legal_moves->count){
            int score=in_check ? (chess_state->turn==WHITE ? -32000+ply : 32000-ply) : 0;
            return QR(qd,Q_TERMINAL,score);
        }
    }
"""
   q=once(q,marker,block+marker)
   q=q.replace('        generate_legal_moves(chess_state, &legal_child_moves);','        // Child generates moves only if stand pat cannot finish it.')
   q=q.replace(fn+'(ctx, chess_state, &legal_child_moves,',fn+'(ctx, chess_state, NULL,')
   s=s[:a]+q+s[b:]
  a,b,q=func(s,'alpha_beta_minimax_TT')
  marker='    // Get list of legal moves at this node:'
  q=once(q,marker,"""    if(depth==0 && ctx->quiesce){
        ctx->nodes_visited++;ctx->leaves_visited++;
        return ctx->quiesce(ctx,chess_state,NULL,alpha,beta,ply,maximizingPlayer);
    }
"""+marker)
  s=s[:a]+q+s[b:]
 return s,c,h

def readable(text):
 # Expand only compact experimental statements; preserve the handwritten source.
 fixes={
  'unsigned sq=__builtin_ctzll(bits);bits&=bits-1;':'unsigned sq=__builtin_ctzll(bits);\n        bits&=bits-1;',
  'unsigned sq=__builtin_ctzll(pieces);pieces&=pieces-1;':'unsigned sq=__builtin_ctzll(pieces);\n        pieces&=pieces-1;',
  'scratch[move.to]=scratch[move.from];scratch[move.from]=EMPTY;':'scratch[move.to]=scratch[move.from];\n            scratch[move.from]=EMPTY;',
  'ctx->nodes_visited++;ctx->leaves_visited++;':'ctx->nodes_visited++;\n        ctx->leaves_visited++;',
  '    int keys[256];':'    int keys[256];',
 }
 for a,b in fixes.items():text=text.replace(a,b)
 return text

def build(name,mode):
 d=P/'bin'/f'{name}_{mode}';d.mkdir(exist_ok=True)
 s,c,h=variant(name)
 clean=lambda text: re.sub(r'QR\(qd,Q_[A-Z_]+,([^()]*)\)',r'\1',text).replace('            QADD(see_reject[qd],1);\n','')
 plain_s=readable(clean(s))
 c=readable(c)
 diff=''.join(difflib.unified_diff(S['search.c'].splitlines(True),plain_s.splitlines(True),fromfile='snapshot/search.c',tofile=name+'/search.c'))+''.join(difflib.unified_diff(S['chess.c'].splitlines(True),c.splitlines(True),fromfile='snapshot/chess.c',tofile=name+'/chess.c'))+''.join(difflib.unified_diff(S['chess.h'].splitlines(True),h.splitlines(True),fromfile='snapshot/chess.h',tofile=name+'/chess.h'))
 (P/'patches'/f'{name}.patch').write_text(diff)
 s=instrument(s)
 sources={'search.c':s,'chess.c':c,'chess.h':h,**{n:S[n] for n in ['search.h','piece_tables.h','piece_tables.c']}}
 for n,text in sources.items():
  if mode=='profile' and n.endswith('.c'):
   module=n[:-2];funcs=re.findall(r'^\s*(?:static\s+)?(?:void|bool|int|double|uint\d+_t|chess_move_undo_t)\s+(\w+)\s*\([^;]*?\)\s*\{',text,re.M)
   assert len(funcs)==len(set(funcs))
   text+='\nvoid *'+module+'_profile_addresses[]={'+','.join('(void *)'+x for x in funcs)+'};\nconst char *'+module+'_profile_names[]={'+','.join(json.dumps(x) for x in funcs)+'};\nint '+module+'_profile_count='+str(len(funcs))+';\n'
  (d/n).write_text(text)
 flags=['-std=c11','-O2','-g','-Wno-unused-variable','-I'+str(d),'-I'+str(P),'-DCOUNT='+str(int(mode!='raw'))]
 if mode=='profile':flags+=['-DPROFILE']
 objs=[]
 for module in ['search','chess','piece_tables','profile','harness']:
  source=d/f'{module}.c' if module in ['search','chess','piece_tables'] else P/f'{module}.c'
  obj=d/f'{module}.o';extra=['-finstrument-functions'] if mode=='profile' and module in ['search','chess','piece_tables'] else []
  r=subprocess.run(['cc',*flags,*extra,'-c',str(source),'-o',str(obj)],capture_output=True,text=True)
  if r.returncode:raise RuntimeError(r.stderr)
  objs.append(str(obj))
 subprocess.run(['cc',*objs,'-lm','-o',str(d/'bench')],check=True)
 print('built',name,mode,flush=True)
if __name__=='__main__':
 for name in sys.argv[1].split(','):
  for mode in sys.argv[2].split(','):build(name,mode)

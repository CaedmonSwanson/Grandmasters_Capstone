from pathlib import Path
P=Path(__file__).resolve().parent
S=P/'snapshot'

def replace(s,a,b,n=1):
 assert a in s,a
 return s.replace(a,b,n)

# Instrumentation only in diagnostic builds; timed builds compile BC away.
c=(S/'chess.c').read_text()
c='#include "bench.h"\n'+c
c=replace(c,'chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move){','chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move){\n    BC(make);')
# Derive the signature rather than depending on whitespace.
i=c.index('void generate_legal_moves('); j=c.index('{',i)
c=c[:j+1]+'\n    BC(gen);'+c[j+1:]
(P/'chess_bench.c').write_text(c)
c=(S/'previous_chess.c').read_text()
c='#include "bench.h"\n'+c
c=replace(c,'chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move){','chess_move_undo_t make_bot_move(chess_state_t *chess_state, chess_move_t move){\n    BC(make);')
i=c.index('void generate_legal_moves('); j=c.index('{',i)
c=c[:j+1]+'\n    BC(gen);'+c[j+1:]
c+='\nvoid zobrist_init(void){} // Old engine has no key initialization.\n'
(P/'chess_previous.c').write_text(c)

s=(S/'search.c').read_text()
s=replace(s,'#include "search.h"','#include "search.h"\n#include "bench.h"\n#include "support.h"')
# Count recursive visits, including TT cutoffs and quiescence (original UI omits q).
for signature,field in [('int Quiesce(', 'q'),('int alpha_beta_minimax(', 'ab'),('int alpha_beta_minimax_TT(', 'ab')]:
 i=s.index(signature);j=s.index('{',i);s=s[:j+1]+f'\n    BC({field});'+s[j+1:]
# Lightweight non-search arithmetic experiment.
s=s.replace('pow(30, (depth-1))','bench_power(depth-1)').replace('pow(30, (depth - 1))','bench_power(depth-1)')
# Optional recursive quiescence cache: store at depth zero, guard history as before.
s=replace(s,'int Quiesce(', 'static int quiesce_body(')
s=replace(s,'    BC(q);','    if(!QCACHE) BC(q);')
s=replace(s,'#include "support.h"','''#include "support.h"
static int score_from_tt(int score, int ply);
int Quiesce(SearchContext *, chess_state_t *, chess_move_list_t *, int, int, int, bool);''')
wrapper='''
int Quiesce(SearchContext *ctx, chess_state_t *s, chess_move_list_t *moves,
            int alpha, int beta, int ply, bool maximizing){
    if(!QCACHE || ctx->table == NULL)
        return quiesce_body(ctx,s,moves,alpha,beta,ply,maximizing);
    BC(q);
    if(s->game_result == 3) return 0;
    if(s->repetition_start != s->ply_count)
        return quiesce_body(ctx,s,moves,alpha,beta,ply,maximizing);
    uint64_t key=s->repetition_keys[s->ply_count];
    TransTableEntry *entry=&ctx->table[key & (ctx->table_count-1)];
    if(entry->flag != TT_EMPTY && entry->key == key && entry->depth >= 0){
        int score=score_from_tt(entry->score,ply);
        if(entry->flag == TT_EXACT ||
           (entry->flag == TT_LOWER && score >= beta) ||
           (entry->flag == TT_UPPER && score <= alpha)){
            ctx->tt_hits++;
            return score;
        }
    }
    int score=quiesce_body(ctx,s,moves,alpha,beta,ply,maximizing);
    if(entry->flag == TT_EMPTY || entry->depth <= 0){
        update_TT(ctx,entry,key,score,0,ply,alpha,beta);
        entry->best=(chess_move_t){0};
    }
    return score;
}
'''
s=replace(s,'int alpha_beta_minimax(', wrapper+'\nint alpha_beta_minimax(')
# Optional filtering AFTER terminal handling, before sorting.
s=replace(s,'    // Enforce ordering','''    if(QFILTER && !in_check){
        int count = 0;
        for(int i = 0; i < legal_moves->count; i++){
            chess_move_t m = legal_moves->moves[i];
            if(chess_state->board[m.to] != EMPTY || m.type == 32 ||
               (m.type > 0 && m.type <= 4)) legal_moves->moves[count++] = m;
        }
        legal_moves->count = count;
        if(count == 0) return best_score;
    }
    // Enforce ordering''')
# Pass history by value down recursion; only MODE 3 uses it.
s=replace(s,'bool maximizingPlayer){\n    BC(ab);','bool maximizingPlayer, uint64_t history){\n    BC(ab);')
# ^ matches TT signature since non-TT has bool quiesce after maximizingPlayer.
s=replace(s,'    bool tt_safe = chess_state->repetition_start == chess_state->ply_count;', '''    bool tt_safe = chess_state->repetition_start == chess_state->ply_count;
    if(MODE == 2 || MODE == 3) tt_safe = true;
    if(MODE == 5) tt_safe = false;
    if(MODE == 4){
        tt_safe = true;
        for(int i = (int)chess_state->ply_count-2; i >= chess_state->repetition_start; i -= 2){
            if(chess_state->repetition_keys[i] == zobrist_key){ tt_safe = false; break; }
        }
    }
    BC(probes);
    if(tt_safe) BC(safe);
    if(MODE == 3){
        zobrist_key ^= (history << 17) | (history >> 47);
        index = zobrist_key & (ctx->table_count-1);
        tt_entry = &ctx->table[index];
    }
    // Snapshot before descendants can overwrite this table slot.
    bool tt_match = tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key;
    chess_move_t hash_move = tt_match ? tt_entry->best : (chess_move_t){0};
    if(tt_match) BC(matches);
    if(tt_match && tt_entry->depth >= depth) BC(deep_matches);''')
# Only add hash ordering inside TT implementation, after its MVV sort.
a=s.index('int alpha_beta_minimax_TT('); b=s.index('// Helper funtion,',a)
tt=s[a:b]
tt=replace(tt,'        return Quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);','''        int score = Quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);
        if(LEAFCACHE && tt_safe){
            update_TT(ctx,tt_entry,zobrist_key,score,0,ply,alpha_OG,beta_OG);
            // Q result is a bound/value, not a suggested normal-search move.
            if(HASHMOVE) tt_entry->best = (chess_move_t){0};
        }
        return score;''')
tt=replace(tt,'    // If white','''    bench_order(chess_state, &legal_moves, ply, hash_move, tt_match);
    chess_move_t best_move = legal_moves.moves[0];
    // If white''')
tt=replace(tt,'            max_eval = max_eval > eval ? max_eval : eval;','''            if(eval > max_eval) best_move = legal_moves.moves[child];
            max_eval = max_eval > eval ? max_eval : eval;''')
tt=replace(tt,'            min_eval = min_eval < eval ? min_eval : eval;','''            if(eval < min_eval) best_move = legal_moves.moves[child];
            min_eval = min_eval < eval ? min_eval : eval;''')
tt=tt.replace('            if(beta <= alpha){','''            if(beta <= alpha){
                bench_killer(chess_state, legal_moves.moves[child], ply);''')
for side in ['false','true']:
 old=f'alpha_beta_minimax_TT(ctx, chess_state, depth - 1, ply + 1, alpha, beta, {side})'
 new=f'alpha_beta_minimax_TT(ctx, chess_state, depth - 1, ply + 1, alpha, beta, {side}, bench_child_history(chess_state, history))'
 tt=replace(tt,old,new)
for v in ['max_eval','min_eval']:
 old=f'        if(tt_safe) update_TT(ctx, tt_entry, zobrist_key, {v}, depth, ply, alpha_OG, beta_OG);'
 new=f'''        bench_store(ctx, tt_entry, zobrist_key, {v}, depth, ply,
                    alpha_OG, beta_OG, best_move, tt_safe);'''
 tt=replace(tt,old,new)
s=s[:a]+tt+s[b:]
# Root history once per search, not per node.
s=replace(s,'    // Init to worst possible case\n    bool bot_is_white', '    // Init to worst possible case\n    bool bot_is_white')
a=s.index('static bool bot_make_move_TT(');b=s.index('// Eval function uses basic',a)
root=s[a:b]
root=replace(root,'    // Check all moves:', '''    uint64_t root_history = 0;
    if(MODE == 3){
        for(int i = chess_state->repetition_start; i <= chess_state->ply_count; i++){
            root_history += bench_mix(chess_state->repetition_keys[i]);
        }
    }
    // Check all moves:''')
root=replace(root,'alpha_beta_minimax_TT(ctx, chess_state, ply_depth - 1, 1, alpha, beta, !bot_is_white)', 'alpha_beta_minimax_TT(ctx, chess_state, ply_depth - 1, 1, alpha, beta, !bot_is_white, bench_child_history(chess_state, root_history))')
s=s[:a]+root+s[b:]
# Appended wrapper uses exactly the same root functions as existing bots.
s+='''
bool bench_search(SearchContext *ctx, chess_state_t *state, chess_move_t *move, int depth){
    memset(killers,0,sizeof killers);
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    init_piece_tables();
    if(MODE == 0) return bot_make_move_base(ctx,state,move,depth,true);
    ctx->table_count = (size_t)1 << TTBITS;
    ctx->table = calloc(ctx->table_count,sizeof *ctx->table);
    if(!ctx->table) abort();
    bool result = bot_make_move_TT(ctx,state,move,depth);
    free(ctx->table);
    ctx->table = NULL;
    return result;
}
'''
(P/'search_bench.c').write_text(s)
# Test-only exports for adversarial history tests and low-overhead function profiling.
for name,hashfn in [('chess_bench.c','zobrist_hash'),('chess_previous.c','repetition_key')]:
 p=P/name
 p.write_text(p.read_text()+f'''
void bench_refresh(chess_state_t *s){{
    memset(s->piece_bitmask,0,sizeof s->piece_bitmask);
    memset(s->color_bitmask,0,sizeof s->color_bitmask);
    build_bitmasks(s);
    for(int i=0;i<64;i++) if((s->board[i]&7)==KING) s->king_sq[s->board[i]>>3]=i;
    s->repetition_keys[0]={hashfn}(s);
}}
''')
p=P/'search_bench.c'
p.write_text(p.read_text()+'''
void bench_probe_init(SearchContext *ctx){
    *ctx=(SearchContext){0};
    ctx->evaluate=piece_table_eval;ctx->order=MVV_LVA_ordering;
    init_piece_tables();memset(killers,0,sizeof killers);
    ctx->table_count=(size_t)1<<TTBITS;
    ctx->table=calloc(ctx->table_count,sizeof *ctx->table);assert(ctx->table);
}
int bench_probe(SearchContext *ctx,chess_state_t *s,int depth){
    if(MODE==0) return alpha_beta_minimax(ctx,s,depth,0,-32500,32500,s->turn==WHITE,true);
    uint64_t history=0;
    if(MODE==3) for(int i=s->repetition_start;i<=s->ply_count;i++) history+=bench_mix(s->repetition_keys[i]);
    return alpha_beta_minimax_TT(ctx,s,depth,0,-32500,32500,s->turn==WHITE,history);
}
''')

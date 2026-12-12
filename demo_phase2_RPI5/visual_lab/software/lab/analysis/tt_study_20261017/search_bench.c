/**
 * @file search.c
 * @author Caedmon Swanson
 * @brief
 *
 * @version 0.1
 * The core engine for bots, search tree algorthims and other optimizations.
 * Version 0.1 includes a basic minimax + alpha-beta pruning search algorithm. With the exponential rise of
 * possible states (~30 moves per ply), an efficient search algorithm is needed, brute force is not viable at all.
 * Minimax is just basic game state logic, assume opponent will always choose the best response. Alpha-beta pruning
 * is when we skip evaluating a node and all children of that node because we have a gaurenteed better response.
 * Note alpha-beta and minimax are the core components, but using them effectively requires 2 major components:
 * 1. Accurate evaluation function
 * 2. Good move ordering
 * 
 * The first is self explanitory, v 0.1 just uses a primative material evaluation function, long term best approach
 * will be some neural net, but it'll need to be compact as it'll be called for hundreds of thousands of positions
 * for one root node search. Ordering is also crucial, we want to fully explore the best canidate moves first, as
 * that will lead to much much faster pruning. Ordering functionality has been created but it's not bieng used yet.
 * Note that alpha_beta_minimax() has a SearchContext param, which is where you can assign ordering and evaluation
 * functions, just add a new eval/ordering functions, and you can test a new bot.
 * 
 * Next major improvement will be a transposition table using Zobrist hashing, should allow us to increase the ply depth
 * substantially, same with better ordering, will allow much deeper searches. Other easy areas for improvement are
 * using an opening table (all the best bots do this), but I want to wait to do that until we've tackled fundamentals.
 * 
 * First impression playing against the bot: actually better than I expected, I didn't treat it serious at first and
 * made a blunder or two, and it totally caught it. It's opening is terrible though, just pushes pawns, because it's
 * only trained to see material differences, so all openings appear equal to it, it just chooses a random move, no
 * understanding of piece development or positioning. In skirmishes and complex battles it's pretty good, as it
 * fully sees all position outcomes for the next 6-8 moves, so there it can outsmart the average casual player, but
 * in endgames, openings, or just general intelligent piece positioning, it's pretty crap, which makes sense. It's
 * just looking for material differences, so it's got no understanding of piece mobility, pawn breaks, development,
 * targeting imbalances, king safety, anything that requires 5-10-15 move insight, it can't consider. How I add these
 * principles into an evaluation function I'm not sure, hardcoding manual values seems like the wrong idea, a neural net 
 * is the right approach for the strongest bots, but I'm just not aware of how I should train it, more research needed.
 * Still, for a v 0.1, I'm very pleased that it feels to be ~800 ELO, I'm sure with another day or two of work it'll double.
 * 
 * @version 0.2
 * Serious progress has been made. Implementing piece_tables alone raised the bot up to ~1600 ELO, hard enough that even a
 * decently good human player can't beat it, only at 6 plies. I then implemented some basic move ordering, sorting by
 * best predicted moves first, that is MVV-LVA, most valuable victim then least valuable attacker, and that basic change alone
 * reduced the search by a factor of 20! Still, speed optimizations are very worth pursing, but with every single ply opening
 * roughly 30 new moves, a gain of 1,000 in raw speed still only can expand the search by 2 plies. The remaining work really
 * needs to be on search algoritm improvements, Zobrist hashing and transposition tables will make another even more significant
 * upgrade here, but a more well rounded iterative deeping algorithm and using Principle Variation lines is definetly needed to
 * cross into the very strong bot category. I did implement a basic quiesce search, that is not finishing evaluations in the middle
 * of a capture exchange or while under check, but I only moderately understand the technique so my algoritm may not be optimal.
 * AI assisted in making a bot enviroment and GUI interface to run my bots (running exclusivly on hand coded scripts such as 
 * this one), and with added MVV-LVA move ordering and quiesce and 7 plies, it won/lost 50% of games against stockfish 2200 and 
 * 2400, won more than 70% of games against 1800 and 2000, and 100% win rate against 1600, across a 50 game sample for each bot-pairing.
 * Very pleased with this result, it's basically already at FIDE Master level, an IM or GM could still easily beat it and find flaws,
 * but I believe 90% of that is because our ply count is not able to be pushed much right now, 7-8 plies is still only 3-4 moves
 * per side, that's just not far enough to beat anything with some good vision, we need to push that to 10+ plies, investigating
 * lines up to 15 should be standard for known best lines and areas, iterative deeping in general is really needed, because in all
 * the highest level battles against stockfish, I notice that end game searches are just really poor, # of possible moves is so limited
 * but we're hard stopping at 7-8 plies, so my bot can't find the path to winning even when it has a very winnable advantage, it just
 * can't see far enough, replying with moves instantly since so few outcomes within 7-8 plies. That's my next focus, but it'll require
 * a decent overhaul of the alpha_beta_minimax() tree I have now.
 * 
 * @date 2025-10-04
 * 
 */

#include "search.h"
#include "bench.h"
#include "support.h"
static int score_from_tt(int score, int ply);
int Quiesce(SearchContext *, chess_state_t *, chess_move_list_t *, int, int, int, bool);
#include "piece_tables.h"

static const int16_t piece_val[7] = {0, 100, 300, 300, 500, 900, 0};

// Just counts the pieces per side and returns the score difference (white - black)
int material_eval(const chess_state_t *chess_state){
    int score = 0;
    uint8_t piece;

    for(int sq = 0; sq < 64; sq++){
        piece = chess_state->board[sq];

        if(piece != EMPTY){
            score += (piece >> 3) == WHITE ? piece_val[piece&7] : -piece_val[piece&7];
        }
    }

    return score;
}

// Orders moves by Most Valuable Victim, then Least Valuable Attacker
// V1 using simple insertion sort, will test with others
void MVV_LVA_ordering(const chess_state_t *state, chess_move_list_t *moves){
    int keys[moves->count];

    for(int i = 0; i < moves->count; i++){
        chess_move_t canidate = moves->moves[i];
        int victim = piece_val[(state->board[canidate.to]&7)];
        int attacker = piece_val[(state->board[canidate.from]&7)];

        if((state->board[canidate.to]&7) != EMPTY){
            // higher victom always first, then attacker
            keys[i] = victim - attacker/10;
        }
        else{
             keys[i] = 0;
        }
    }

    // Sort moves by key
    for (uint16_t i = 1; i < moves->count; i++) {
        int key = keys[i];
        chess_move_t move = moves->moves[i];

        int j = i - 1;

        while (j >= 0 && keys[j] < key) {
            keys[j + 1] = keys[j];
            moves->moves[j + 1] = moves->moves[j];
            j--;
        }

        keys[j + 1] = key;
        moves->moves[j + 1] = move;
    }
}


static int quiesce_body(SearchContext *ctx, chess_state_t *chess_state, chess_move_list_t *legal_moves, 
    int alpha, int beta, int ply, bool maximizingPlayer){
    if(!QCACHE) BC(q);

    if(chess_state->game_result == 3) return 0; // tie

    chess_move_t unused = {0};
    bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

    if(legal_moves->count == 0){
        if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
        else return 0;
    }

    int best_score;

    if(in_check){
        best_score = maximizingPlayer ? -32500 : 32500;
    }
    else{
        // Stand Pat
        best_score = ctx->evaluate(chess_state);
        if(maximizingPlayer){
            if(best_score >= beta) return best_score;
            if(best_score > alpha) alpha = best_score;
        }
        else{
            if(best_score <= alpha) return best_score;
            if(best_score < beta) beta = best_score;
        }
    }
    

    if(QFILTER && !in_check){
        int count = 0;
        for(int i = 0; i < legal_moves->count; i++){
            chess_move_t m = legal_moves->moves[i];
            if(chess_state->board[m.to] != EMPTY || m.type == 32 ||
               (m.type > 0 && m.type <= 4)) legal_moves->moves[count++] = m;
        }
        legal_moves->count = count;
        if(count == 0) return best_score;
    }
    // Enforce ordering
    if(ctx->order != NULL){
        ctx->order(chess_state, legal_moves);
    }

    for(int i = 0; i < legal_moves->count; i++){
        chess_move_t move = legal_moves->moves[i];

        // If we can make a capture or promotion:
        if(in_check || chess_state->board[move.to] != EMPTY || move.type == 32 || 
            (move.type > 0 && move.type <= 4)){
            // Make move, get score, undo move
            chess_move_undo_t undo = make_bot_move(chess_state, move);
            // Get list of legal moves at this node:
            chess_move_list_t legal_child_moves;
            generate_legal_moves(chess_state, &legal_child_moves);
            int score = Quiesce(ctx, chess_state, &legal_child_moves, alpha, beta, ply + 1, !maximizingPlayer);
            undo_bot_move(chess_state, move, undo);
            
            if(maximizingPlayer){
                best_score = score > best_score ?  score : best_score;
                if(best_score > alpha) alpha = best_score;
                if(best_score >= beta) return best_score;
                
            }
            else{
                best_score = score < best_score ?  score : best_score;
                if(best_score < beta) beta = best_score;
                if(best_score <= alpha) return best_score;
            }
        }
    }

    return best_score;
}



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

int alpha_beta_minimax(SearchContext *ctx, chess_state_t *chess_state, int depth, int ply, int alpha, int beta, 
    bool maximizingPlayer, bool quiesce){
    BC(ab);
    // Check for 3-fold repeat position = DRAW
    if(chess_state->game_result == 3){
        ctx->nodes_visited++;
        ctx->leaves_visited++;
        return 0;
    }

    // Get list of legal moves at this node:
    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    ctx->nodes_visited++;
    
    // Base cases:
    if(legal_moves.count == 0){ // Checkmate or stalemate
        ctx->leaves_visited++;

        // Determine whether the current king is attacked
        chess_move_t unused = {0};
        bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

        // Note: ply here is depth from root node, makes bot prefer quicker checkmate,
        // otherwise it sees all branches leading to checkmate as equal
        if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
        else return 0;
    }
    // Max depth, return evaluation of position
    else if(depth == 0){
        ctx->leaves_visited++;
        if(quiesce) return Quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);
        else return ctx->evaluate(chess_state);
    }

    // Not at leaf node yet, continue search

    // If we have an ordering function, use it to sort moves (better sorting = better alpha-beta pruning)
    if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // If white
    if(maximizingPlayer){
        int max_eval = -32000;
        // Check every child
        for(int child = 0; child < legal_moves.count; child++){
            // NOTE: R1
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax(ctx, chess_state, depth - 1, ply + 1, alpha, beta, false, quiesce);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            // As white, we want the move that maximizes score
            max_eval = max_eval > eval ? max_eval : eval;
            alpha = alpha > eval ? alpha : eval;

            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than black can guarentee earlier in the tree. Aka black will never
            // choose the move that led to this state (the move made at R2), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the leaves we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * bench_power(depth-1);
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        return max_eval;
    }
    // If black
    else{
        int min_eval = 32000;

        for(int child = 0; child < legal_moves.count; child++){
            // NOTE: R2
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax(ctx, chess_state, depth - 1, ply + 1, alpha, beta, true, quiesce);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore
            
            // As black, we want the move that minimizes score
            min_eval = min_eval < eval ? min_eval : eval;
            beta = beta < eval ? beta : eval;


            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than white can guarentee earlier in the tree. Aka white will never
            // choose the move that led to this state (the move made at R1), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the nodes we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * bench_power(depth-1);
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        return min_eval;
    }
}

// Reserve enough range for mate distances within history
#define TT_MATE_MIN (32000 - CHESS_HISTORY_CAP)

// Remove distance-from-root before storing
static int score_to_tt(int score, int ply){
    if(score >= TT_MATE_MIN) return score + ply;
    if(score <= -TT_MATE_MIN) return score - ply;
    return score;
}

// Restore distance using the CURRENT search path
static int score_from_tt(int score, int ply){
    if(score >= TT_MATE_MIN) return score - ply;
    if(score <= -TT_MATE_MIN) return score + ply;
    return score;
}

void update_TT(SearchContext *ctx, TransTableEntry *tt_entry, uint64_t zobrist_key, int eval,
     int depth, int ply, int alpha_OG, int beta_OG){
    // Add entry to Transposition Table
        if(tt_entry->flag == TT_EMPTY){
            ctx->tt_nodes++;
        }
        else if(tt_entry->key == zobrist_key){
            ctx->tt_updates++;
        }
        else{
            ctx->tt_evictions++;
        }

        // Failed to beat the OG alpha threshold, aka black had a move it could make that led to
        // a lower score than alpha, we stopped the search because beta <= alpha, so max_eval
        // is an UPPER bound, because black may have had an even better move we didn't explore
        if(eval <= alpha_OG){
            tt_entry->flag = TT_UPPER;
        }

        // We beat the OG beta threshold, aka white had a move it could make that led to
        // a higher score than beta, we stopped the search because beta <= alpha, so max_eval
        // is an LOWER bound, because white may have had an even better move we didn't explore
        else if(eval >= beta_OG){
            tt_entry->flag = TT_LOWER;
        }
        else{
            tt_entry->flag = TT_EXACT;
        }

        tt_entry->score = score_to_tt(eval, ply); // Covers mate-depth exceptions
        tt_entry->key = zobrist_key;
        tt_entry->depth = depth;
}

// Alpha-beta minimax using a transposition table with Zobrist hashing and quiesce by default
int alpha_beta_minimax_TT(SearchContext *ctx, chess_state_t *chess_state, int depth, int ply, int alpha, int beta, 
    bool maximizingPlayer, uint64_t history){
    BC(ab);
    // Check for 3-fold repeat position = DRAW
    if(chess_state->game_result == 3){
        ctx->nodes_visited++;
        ctx->leaves_visited++;
        return 0;
    }

    // Check if we've already visited and evaluated this node in the TT
    uint64_t zobrist_key = chess_state->repetition_keys[chess_state->ply_count];
    size_t index = zobrist_key & (ctx->table_count - 1);
    TransTableEntry *tt_entry = &ctx->table[index];

    bool tt_safe = chess_state->repetition_start == chess_state->ply_count;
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
    if(tt_match && tt_entry->depth >= depth) BC(deep_matches);
    int tt_score = score_from_tt(tt_entry->score, ply);

    // Hey we've already evaluated this position!
    // Only proceed if when we evaluated this position it was at a depth greater than
    // or equal to the depth we need now (entry->depth >= depth)
    if( tt_safe && tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key && tt_entry->depth >= depth){
        // Exact eval we always return
        if (tt_entry->flag == TT_EXACT){
            ctx->tt_hits++;
            return tt_score;
        }
        
        // If the TT result is a lower bound, and it's greater than beta, aka
        // this position is better than the best score black can guarentee so far, return
        if (tt_entry->flag == TT_LOWER && tt_score >= beta){
            ctx->tt_hits++;
            return tt_score;
        }
        
        // If the TT result is an upper bound, and it's less than alpha, aka
        // this position is worse than the best score white can guarentee so far, return
        if (tt_entry->flag == TT_UPPER && tt_score <= alpha){
            ctx->tt_hits++;
            return tt_score;
        }

        // Otherwise, we still need to eval this position
    }

    // Used for TT bounds, need to save before they might be modified:
    int alpha_OG = alpha;
    int beta_OG = beta;


    // Get list of legal moves at this node:
    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    ctx->nodes_visited++;
    
    // Base cases:
    if(legal_moves.count == 0){ // Checkmate or stalemate
        ctx->leaves_visited++;

        // Determine whether the current king is attacked
        chess_move_t unused = {0};
        bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

        // Note: ply here is depth from root node, makes bot prefer quicker checkmate,
        // otherwise it sees all branches leading to checkmate as equal
        if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
        else return 0;
    }
    // Max depth, return evaluation of position
    else if(depth == 0){
        ctx->leaves_visited++;
        int score = Quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);
        if(LEAFCACHE && tt_safe){
            update_TT(ctx,tt_entry,zobrist_key,score,0,ply,alpha_OG,beta_OG);
            // Q result is a bound/value, not a suggested normal-search move.
            if(HASHMOVE) tt_entry->best = (chess_move_t){0};
        }
        return score;
    }

    // Not at leaf node yet, continue search

    // If we have an ordering function, use it to sort moves (better sorting = better alpha-beta pruning)
    if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    bench_order(chess_state, &legal_moves, ply, hash_move, tt_match);
    chess_move_t best_move = legal_moves.moves[0];
    // If white
    if(maximizingPlayer){
        int max_eval = -32000;
        // Check every child
        for(int child = 0; child < legal_moves.count; child++){
            // NOTE: R1
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT(ctx, chess_state, depth - 1, ply + 1, alpha, beta, false, bench_child_history(chess_state, history));
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            // As white, we want the move that maximizes score
            if(eval > max_eval) best_move = legal_moves.moves[child];
            max_eval = max_eval > eval ? max_eval : eval;
            alpha = alpha > eval ? alpha : eval;

            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than black can guarentee earlier in the tree. Aka black will never
            // choose the move that led to this state (the move made at R2), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                bench_killer(chess_state, legal_moves.moves[child], ply);
                // Rough guess of the leaves we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * bench_power(depth-1);
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        bench_store(ctx, tt_entry, zobrist_key, max_eval, depth, ply,
                    alpha_OG, beta_OG, best_move, tt_safe);

        return max_eval;
    }
    // If black
    else{
        int min_eval = 32000;

        for(int child = 0; child < legal_moves.count; child++){
            // NOTE: R2
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT(ctx, chess_state, depth - 1, ply + 1, alpha, beta, true, bench_child_history(chess_state, history));
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore
            
            // As black, we want the move that minimizes score
            if(eval < min_eval) best_move = legal_moves.moves[child];
            min_eval = min_eval < eval ? min_eval : eval;
            beta = beta < eval ? beta : eval;


            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than white can guarentee earlier in the tree. Aka white will never
            // choose the move that led to this state (the move made at R1), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                bench_killer(chess_state, legal_moves.moves[child], ply);
                // Rough guess of the nodes we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * bench_power(depth-1);
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        bench_store(ctx, tt_entry, zobrist_key, min_eval, depth, ply,
                    alpha_OG, beta_OG, best_move, tt_safe);

        return min_eval;
    }
}



// Helper funtion, call it only when you've set ctx->evaluate funtion, ctx->order function optional (NULL = no ordering)
static bool bot_make_move_base(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth, bool quiesce){
    if(chess_state->game_result != 0) return false;

    // Get list of all legal moves
    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    if(legal_moves.count == 0) return false;

    // If we have ordering, apply to root node too
    if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // Set SearchContext (NOTE: trust caller to set ctx->evaluate)
    ctx->nodes_visited = 0;
    ctx->nodes_pruned = 0;
    ctx->leaves_visited = 0;
    ctx->estimated_leaves_pruned = 0;

    // Init to worst possible case
    bool bot_is_white = chess_state->turn == WHITE;
    int best_score = bot_is_white ? -32500 : 32500;
    int alpha = -32500;
    int beta = 32500;

    ctx->best_score = best_score;

    // Check all moves:
    for(int move_i = 0; move_i < legal_moves.count; move_i++){
        // Make move
        chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[move_i]);
        
        // Get the player's best response:
        int score = alpha_beta_minimax(ctx, chess_state, ply_depth - 1, 1, alpha, beta, !bot_is_white, quiesce);

        // Undo move
        undo_bot_move(chess_state, legal_moves.moves[move_i], undo);

        // Check if this move was better than our best so far
        bool better_move = bot_is_white ? score > best_score : score < best_score;

        if(better_move){
            best_score = score;
            ctx->best_score = best_score;
            *best_move = legal_moves.moves[move_i];
        }

        // Retain alpha-beta values for next iteration (very important)
        if(bot_is_white && best_score > alpha) alpha = best_score;
        if(!bot_is_white && best_score < beta) beta = best_score;
    }

    return true;
}

// Helper funtion, call it only when you've set ctx->evaluate funtion, ctx->order function optional (NULL = no ordering)
// This helper uses a Transposition Table with Zobrist Hashing
static bool bot_make_move_TT(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    if(chess_state->game_result != 0) return false;

    // Get list of all legal moves
    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    if(legal_moves.count == 0) return false;

    // If we have ordering, apply to root node too
    if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // Set SearchContext (NOTE: trust caller to set ctx->evaluate)
    ctx->tt_nodes = 0;
    ctx->tt_evictions = 0;
    ctx->tt_hits = 0;
    ctx->tt_updates = 0;


    ctx->nodes_visited = 0;
    ctx->nodes_pruned = 0;
    ctx->leaves_visited = 0;
    ctx->estimated_leaves_pruned = 0;

    // Init to worst possible case
    bool bot_is_white = chess_state->turn == WHITE;
    int best_score = bot_is_white ? -32500 : 32500;
    int alpha = -32500;
    int beta = 32500;

    ctx->best_score = best_score;

    uint64_t root_history = 0;
    if(MODE == 3){
        for(int i = chess_state->repetition_start; i <= chess_state->ply_count; i++){
            root_history += bench_mix(chess_state->repetition_keys[i]);
        }
    }
    // Check all moves:
    for(int move_i = 0; move_i < legal_moves.count; move_i++){
        // Make move
        chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[move_i]);
        
        // Get the player's best response:
        int score = alpha_beta_minimax_TT(ctx, chess_state, ply_depth - 1, 1, alpha, beta, !bot_is_white, bench_child_history(chess_state, root_history));

        // Undo move
        undo_bot_move(chess_state, legal_moves.moves[move_i], undo);

        // Check if this move was better than our best so far
        bool better_move = bot_is_white ? score > best_score : score < best_score;

        if(better_move){
            best_score = score;
            ctx->best_score = best_score;
            *best_move = legal_moves.moves[move_i];
        }

        // Retain alpha-beta values for next iteration (very important)
        if(bot_is_white && best_score > alpha) alpha = best_score;
        if(!bot_is_white && best_score < beta) beta = best_score;
    }

    return true;
}

// Eval function uses basic material difference
bool bot_v1(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    // Set evaluate function to be the most basic, material difference:
    ctx->evaluate = material_eval;

    return bot_make_move_base(ctx, chess_state, best_move, ply_depth, false);
}

// Eval function uses tapered piece tables
bool pc_tb_base(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    // Set evaluate function to be the most basic, material difference:
    ctx->evaluate = piece_table_eval;
    init_piece_tables();

    return bot_make_move_base(ctx, chess_state, best_move, ply_depth, false);
}

// Eval function uses tapered piece tables but also MVV-LVA ordering for faster pruning
// MVV-LVA was ~20 times faster than without any order! 20 times faster for same result
bool pc_tb_MVV_LVA(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    // Set evaluate function to be the most basic, material difference:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    init_piece_tables();

    return bot_make_move_base(ctx, chess_state, best_move, ply_depth, false);
}

// Uses quiesce and MVV-LVA
bool pc_tb_MVV_LVA_q(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    // Set evaluate function to be the most basic, material difference:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    init_piece_tables();

    return bot_make_move_base(ctx, chess_state, best_move, ply_depth, true);
}


// Piece tables, MVV_LVA move ordering, quiesce and transposition tables with Zobrist hashing
bool pc_tb_MVV_LVA_q_TT(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int ply_depth){
    // Set evaluate function to be the most basic, material difference:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    init_piece_tables();

    // Allocate Transposition Table
    ctx->table_count = (size_t)1 << 20; // ~ 1 million entries for V1
    ctx->table = calloc(ctx->table_count, sizeof *ctx->table);
    if (!ctx->table) return false;

    bool move_chosen = bot_make_move_TT(ctx, chess_state, best_move, ply_depth);
    free(ctx->table); // Free TT
    ctx->table = NULL;
    ctx->table_count = 0;
    

    return move_chosen;
}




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

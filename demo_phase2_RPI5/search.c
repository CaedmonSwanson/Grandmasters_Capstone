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

// Timer used in iterative deepening
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

static double search_now(void){
#ifdef _WIN32
    LARGE_INTEGER count, frequency;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&count);
    return (double)count.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
#endif
}

#include "search.h"
#include "piece_tables.h"


// Timer helper function
static bool search_timed_out(SearchContext *ctx){
    if(ctx->stopped) return true;
    if(ctx->deadline == 0) return false;

    // Shared counter includes both normal search and quiescence
    if((++ctx->timer_calls & 1023u) != 0) return false;

    ctx->stopped = search_now() >= ctx->deadline;
    return ctx->stopped;
}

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

// Simple exchange chain
// Focus on capture exhanges on a single square, repeat exchanges on that square until
// either none left or one side decides that capturing it is no longer even worth it
// chess_move_t move must be legal move
int Static_Exchange_Eval(uint8_t side, uint8_t board[64], uint8_t target_square, 
    uint8_t king_sq[2]){
    chess_move_t move;
    // SEE_reply from chess.c returns only a single move:
    // capture on target_square with the least valuable attacker
    // if no possile capture by side, returns null
    bool valid_move = SEE_reply(side, board, target_square, king_sq[side], &move);

    if(!valid_move){
        return 0;
    }

    // Value of this capture:
    uint8_t captured_piece = board[move.to];
    int captured_val = piece_val[board[move.to]&7];
    uint8_t temp_king = king_sq[side];

    // If king moved:
    if(move.from == king_sq[side]){
        king_sq[side] = move.to;
    }

    // Make the move
    board[move.to] = board[move.from];
    board[move.from] = EMPTY;

    // Our gain is the piece val we captured, minus SEE from the other side
    int gain = captured_val - Static_Exchange_Eval(!side, board, target_square, king_sq);

    // Restore king pos
    king_sq[side] = temp_king;
    
    // Restore move:
    board[move.from] = board[move.to];
    board[move.to] = captured_piece;

    // If capturing the piece is not worth it (our attacker is lost), then return 0, otherwise gain
    return 0 > gain ? 0 : gain;
}

// Reorder the moves to put highest SEE moves first
void Static_Exchange_Eval_Order(chess_move_list_t *legal_moves, chess_state_t *chess_state){
    if(legal_moves->count < 2) return;
    int SEE_scores[legal_moves->count];

    // Get the SEE for every capture:
    for(int i = 0; i < legal_moves->count; i++){
        chess_move_t move_i = legal_moves->moves[i];
        bool capture = chess_state->board[move_i.to] != EMPTY;
        if(capture && move_i.type == 0){
            // Temp copy for SEE
            uint8_t scratch[64];
            memcpy(scratch, chess_state->board, sizeof scratch);

            // We need to get the king's squares for Static_Exchange_Eval
            uint8_t king_sq[2];
            king_sq[0] = chess_state->king_sq[0];
            king_sq[1] = chess_state->king_sq[1];

            // If king moved:
            if(move_i.from == chess_state->king_sq[chess_state->turn]){
                king_sq[chess_state->turn] = move_i.to;
            }

            // Make move:
            uint8_t captured_piece = scratch[move_i.to];
            scratch[move_i.to] = scratch[move_i.from];
            scratch[move_i.from] = EMPTY;

            // Get Static Exchange Evaluation:
            SEE_scores[i] = piece_val[captured_piece&7] - 
            Static_Exchange_Eval(!chess_state->turn, scratch, legal_moves->moves[i].to, king_sq);
        } 
        else SEE_scores[i] = -32000; // Non captures go to the back of the list
    }

    // Insertion sort based on SEE scores:
    for (uint16_t i = 1; i < legal_moves->count; i++) {
        int score = SEE_scores[i];
        chess_move_t move = legal_moves->moves[i];

        int j = i - 1;

        while (j >= 0 && SEE_scores[j] < score) {
            SEE_scores[j + 1] = SEE_scores[j];
            legal_moves->moves[j + 1] = legal_moves->moves[j];
            j--;
        }

        SEE_scores[j + 1] = score;
        legal_moves->moves[j + 1] = move;
    }
    
    // Done, now sorted using SEE
}


// Basic Quiesnce, does not finish a search until all capture exchanges, checks/check-evations and special
// moves have been fully played out (with stand-pat pruning)
int Quiesce(SearchContext *ctx, chess_state_t *chess_state, chess_move_list_t *legal_moves, int alpha, int beta, int ply, bool maximizingPlayer){

    if(search_timed_out(ctx)) return 0;

    if(chess_state->game_result == 3) return 0; // tie

    chess_move_t unused = {0};
    bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

    if(legal_moves != NULL && legal_moves->count == 0){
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

        bool cutoff = maximizingPlayer ? best_score >= beta : best_score <= alpha;

        if(cutoff){
            // Static evaluation must not override a stalemate
            // A supplied nonempty list already proves a legal move exists
            if(legal_moves == NULL && !has_any_legal_move(chess_state)){
                return 0;
            }

            return best_score;
        }

        if(maximizingPlayer){
            if(best_score > alpha) alpha = best_score;
        }
        else{
            if(best_score < beta) beta = best_score;
        }
    }

    // Stand pat could not finish this node, generate moves now
    chess_move_list_t local_moves;

    if(legal_moves == NULL){
        generate_legal_moves(chess_state, &local_moves);
        legal_moves = &local_moves;

        if(legal_moves->count == 0){
            if(in_check){
                return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
            }

            return 0; // Stalemate
        }
    }

    // Remove quiet moves (ones without capture or check evation)
    if(!in_check){
        int keep = 0;

        for(int i = 0; i < legal_moves->count; i++){
            chess_move_t move = legal_moves->moves[i];

            bool capture = chess_state->board[move.to] != EMPTY;
            bool promotion = move.type > 0 && move.type <= 4;
            bool en_passant = move.type == 32;

            if(capture || promotion || en_passant){
                legal_moves->moves[keep] = move;
                keep++;
            }
        }

        legal_moves->count = keep;
    }
    

    // Enforce ordering
    if(ctx->order != NULL && legal_moves->count > 1){
        ctx->order(chess_state, legal_moves);
    }

    for(int i = 0; i < legal_moves->count; i++){
        chess_move_t move = legal_moves->moves[i];

        // Make move, get score, undo move
        chess_move_undo_t undo = make_bot_move(chess_state, move);

        // Let child decide if worth generating local_moves:
        int score = Quiesce(ctx, chess_state, NULL, alpha, beta, ply + 1, !maximizingPlayer);
        undo_bot_move(chess_state, move, undo);

        if(search_timed_out(ctx)) return 0;
        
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

    return best_score;
}

#define DELTA_Q 100

// Delta Quiesnce, meant to prune more quickly, V1 not really that effective, barely improved depth/speed
int Delta_Quiesce(SearchContext *ctx, chess_state_t *chess_state, chess_move_list_t *legal_moves, int alpha, int beta, int ply, bool maximizingPlayer){

    if(search_timed_out(ctx)) return 0;

    if(chess_state->game_result == 3) return 0; // tie

    chess_move_t unused = {0};
    bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

    if(legal_moves != NULL && legal_moves->count == 0){
        if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
        else return 0;
    }

    int static_eval = ctx->evaluate(chess_state);
    int best_score = static_eval;

    if(in_check){
        best_score = maximizingPlayer ? -32500 : 32500;
    }
    else{
        // Stand Pat
        bool cutoff = maximizingPlayer ? best_score >= beta : best_score <= alpha;

        if(cutoff){
            // Static evaluation must not override a stalemate
            if(legal_moves == NULL && !has_any_legal_move(chess_state)) return 0;
            return best_score;
        }

        if(maximizingPlayer){
            if(best_score > alpha) alpha = best_score;
        }
        else{
            if(best_score < beta) beta = best_score;
        }
    }

    // Stand pat could not finish this node, generate moves now
    chess_move_list_t local_moves;

    if(legal_moves == NULL){
        generate_legal_moves(chess_state, &local_moves);
        legal_moves = &local_moves;

        if(legal_moves->count == 0){
            if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
            return 0; // Stalemate
        }
    }

    // Remove quiet moves (ones without capture or check evation)
    if(!in_check){
        int keep = 0;

        for(int i = 0; i < legal_moves->count; i++){
            chess_move_t move = legal_moves->moves[i];

            bool capture = chess_state->board[move.to] != EMPTY;
            bool promotion = move.type > 0 && move.type <= 4;
            bool en_passant = move.type == 32;

            if(capture || promotion || en_passant){
                legal_moves->moves[keep] = move;
                keep++;
            }
        }

        legal_moves->count = keep;
    }
    

    // Enforce ordering
    if(ctx->order != NULL && legal_moves->count > 1){
        ctx->order(chess_state, legal_moves);
    }


    for(int i = 0; i < legal_moves->count; i++){
        chess_move_t move = legal_moves->moves[i];

        // Calculate the potential gain before the captured piece disappears
        bool delta_reject = false;
        uint8_t captured = chess_state->board[move.to];

        // If we're not in check, and it's a capture (not promition), consider if it's worth searching
        if(!in_check && captured != EMPTY && move.type == 0){
            int gain = piece_val[captured & 7];

            if(maximizingPlayer){
                delta_reject = static_eval + gain + DELTA_Q < alpha;
            }
            else{
                delta_reject = static_eval - gain - DELTA_Q > beta;
            }
        }

        // Make the move before checking whether it attacks the opponent's king
        chess_move_undo_t undo = make_bot_move(chess_state, move);

        if(delta_reject){
            // make_bot_move switched turn, so this is now the opponent's king.
            bool gives_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

            if(!gives_check){
                // If move does not give check, fully prune it
                undo_bot_move(chess_state, move, undo);
                continue;
            }
        }

        // Let child decide if worth generating local_moves
        int score = Delta_Quiesce(ctx, chess_state, NULL, alpha, beta, ply + 1, !maximizingPlayer);
        undo_bot_move(chess_state, move, undo);



        if(search_timed_out(ctx)) return 0;
        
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

    return best_score;
}


// Static Exchange Evaluation Quiesce search using selective capture filtering
int SEE_Quiesce(SearchContext *ctx, chess_state_t *chess_state, chess_move_list_t *legal_moves, int alpha, int beta, int ply, bool maximizingPlayer){

    if(search_timed_out(ctx)) return 0;

    if(chess_state->game_result == 3) return 0; // tie

    chess_move_t unused = {0};
    bool in_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

    if(legal_moves != NULL && legal_moves->count == 0){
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
        bool cutoff = maximizingPlayer ? best_score >= beta : best_score <= alpha;

        if(cutoff){
            // Static evaluation must not override a stalemate
            if(legal_moves == NULL && !has_any_legal_move(chess_state)) return 0;
            return best_score;
        }

        if(maximizingPlayer){
            if(best_score > alpha) alpha = best_score;
        }
        else{
            if(best_score < beta) beta = best_score;
        }
    }

    // Stand pat could not finish this node, generate moves now
    chess_move_list_t local_moves;

    if(legal_moves == NULL){
        generate_legal_moves(chess_state, &local_moves);
        legal_moves = &local_moves;

        if(legal_moves->count == 0){
            if(in_check) return chess_state->turn == WHITE ? -32000 + ply : 32000 - ply;
            return 0; // Stalemate
        }
    }

    // Remove quiet moves (ones without capture or check evation)
    if(!in_check){
        int keep = 0;

        for(int i = 0; i < legal_moves->count; i++){
            chess_move_t move = legal_moves->moves[i];

            bool capture = chess_state->board[move.to] != EMPTY;
            bool promotion = move.type > 0 && move.type <= 4;
            bool en_passant = move.type == 32;

            if(capture || promotion || en_passant){
                legal_moves->moves[keep] = move;
                keep++;
            }
        }

        legal_moves->count = keep;
    }
    

    // Enforce ordering
    if(ctx->order != NULL && legal_moves->count > 1){
        ctx->order(chess_state, legal_moves);
    }

    for(int i = 0; i < legal_moves->count; i++){
        chess_move_t move = legal_moves->moves[i];

        bool reject = false;
        uint8_t victim = chess_state->board[move.to];
        uint8_t attacker = chess_state->board[move.from];
        int target_rank = move.to >> 3;

        // Filter captures where a more valuable piece takes a cheaper one
        if(!in_check && move.type == 0 && victim != EMPTY && (attacker & 7) != KING && target_rank != 0 && target_rank != 7 && piece_val[victim & 7] < piece_val[attacker & 7]){
            uint8_t scratch[64];
            uint8_t kings[2];
            memcpy(scratch, chess_state->board, sizeof scratch);
            memcpy(kings, chess_state->king_sq, sizeof kings);

            scratch[move.to] = scratch[move.from];
            scratch[move.from] = EMPTY;

            int see = piece_val[victim & 7] - Static_Exchange_Eval(!chess_state->turn, scratch, move.to, kings);
            reject = see < -100;
        }

        // Make move, get score, undo move
        chess_move_undo_t undo = make_bot_move(chess_state, move);

        // Keep checks and repetition draws
        if(reject && chess_state->game_result == 0){
            bool gives_check = under_attack(chess_state, chess_state->king_sq[chess_state->turn], unused, false);

            if(!gives_check){
                undo_bot_move(chess_state, move, undo);
                continue;
            }
        }

        // Let child decide if worth generating local_moves
        int score = SEE_Quiesce(ctx, chess_state, NULL, alpha, beta, ply + 1, !maximizingPlayer);
        undo_bot_move(chess_state, move, undo);

        if(search_timed_out(ctx)) return 0;
        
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

    return best_score;
}

int alpha_beta_minimax(SearchContext *ctx, chess_state_t *chess_state, int depth, int ply, int alpha, int beta, 
    bool maximizingPlayer, bool quiesce){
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
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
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
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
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

void update_TT(SearchContext *ctx, TransTableEntry *tt_entry, chess_move_t best_move, uint64_t zobrist_key,
     int eval, int depth, int ply, int alpha_OG, int beta_OG, bool tt_safe){
    // An unsafe visit can improve the move hint without destroying an existing safe score for this same position
    if(!tt_safe &&
        tt_entry->flag != TT_EMPTY &&
        tt_entry->key == zobrist_key &&
        tt_entry->depth >= 0){

        tt_entry->best = best_move;
        ctx->tt_updates++;
        return;
    }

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

    // Store a move-only entry, depth -1 prevents score reuse
    if(!tt_safe){
        tt_entry->key = zobrist_key;
        tt_entry->best = best_move;
        tt_entry->depth = -1;
        tt_entry->score = 0;       // Never used
        tt_entry->flag = TT_EXACT;
        return;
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
    tt_entry->best = best_move;
}

static bool same_move(chess_move_t a, chess_move_t b){
    return a.from == b.from && a.to == b.to && a.type == b.type;
}

static bool quiet_move(const chess_state_t *state, chess_move_t move){
    return move.type == 0 && state->board[move.to] == EMPTY;
}

// For quiet moves, we want to record them if they pruned branches, as they are
// likely powerful moves that are worth storing and sorting to the front
static void record_quiet_cutoff(SearchContext *ctx, const chess_state_t *state, chess_move_t move, int ply, int depth){
    if(!ctx->use_killer_ordering || !quiet_move(state, move)) return;

    if(ply < PV_MAX_PLY){
        // Keep the four most recent distinct killers at this root distance
        bool already_have_move = false;
        for(int i = 0; i < 4; i++){
            if(same_move(move, ctx->killers[ply][i])){
                already_have_move = true;
                break;
            }
        }
        if(!already_have_move){
            ctx->killers[ply][3] = ctx->killers[ply][2];
            ctx->killers[ply][2] = ctx->killers[ply][1];
            ctx->killers[ply][1] = ctx->killers[ply][0];
            ctx->killers[ply][0] = move;
        }
    }

    // Reward deeper cutoffs more, with a bounded bonus and table value
    int bonus = depth < 32 ? depth * depth : 1024;
    int32_t *value = &ctx->history[state->turn][move.from][move.to];

    // Repeat pruning rewards that move even more
    *value += bonus;
    if(*value > 32767) *value = 32767;
}

// Used to shift a Transposition Table entry's best move to the front of the list
void best_move_reorder(chess_move_list_t *legal_moves, chess_move_t best_move){
    // Scan all moves to find where best_TT_move is sitting
    for(int i = 0; i < legal_moves->count; i++){
        if(same_move(legal_moves->moves[i], best_move)){
            // Shift [0, i-1] -> [1, i] and move [i] to [0] ([i] is best move)
            for(int j = i; j > 0; j--){
                legal_moves->moves[j] = legal_moves->moves[j-1];
            }
            legal_moves->moves[0] = best_move;
            break;
        }
    }
}

// Helper for PV
static void line_prepend(ChessLine *line, chess_move_t move, const ChessLine *child_line){
    line->moves[0] = move;
    line->length = child_line->length + 1;

    if(line->length > PV_MAX_PLY) line->length = PV_MAX_PLY;

    for(int i = 1; i < line->length; i++)
        line->moves[i] = child_line->moves[i - 1];
}


static void order_killer_moves(SearchContext *ctx, const chess_state_t *state, chess_move_list_t *moves, int ply){
    int keys[256];

    for(int i = 0; i < moves->count; i++){
        chess_move_t move = moves->moves[i];
        if(!quiet_move(state, move)){
            int victim = move.type == 32 ? 100 : piece_val[state->board[move.to] & 7];
            int attacker = piece_val[state->board[move.from] & 7];

            // Keep captures and special moves ahead of ordinary quiet moves
            keys[i] = 1000000 + victim * 16 - attacker;

            // Promotion still special
            if(move.type >= 1 && move.type <= 4){
                keys[i] += 16 * (piece_val[move.type + 1] - 100);
            }
        }
        // Killer moves:
        else if(ply < PV_MAX_PLY && same_move(move, ctx->killers[ply][0])){
            keys[i] = 800000;
        }
        else if(ply < PV_MAX_PLY && same_move(move, ctx->killers[ply][1])){
            keys[i] = 700000;
        }
        else if(ply < PV_MAX_PLY && same_move(move, ctx->killers[ply][2])){
            keys[i] = 600000;
        }
        else if(ply < PV_MAX_PLY && same_move(move, ctx->killers[ply][3])){
            keys[i] = 500000;
        }
        // Normal history:
        else{
            keys[i] = ctx->history[state->turn][move.from][move.to];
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

// Alpha-beta minimax using a transposition table with Zobrist hashing and quiesce by default
// Also now includes principle variation functionality
// Strict time adherance included but optional
// Now using move history and killer moves
// Sorts moves by: PV move -> TT move -> captures/specials -> killers -> history-ranked quiets
int alpha_beta_minimax_TT_V2(SearchContext *ctx, chess_state_t *chess_state, ChessLine *line, int depth, int ply, 
    int alpha, int beta, bool maximizingPlayer, bool onPV){

    line->length = 0;
    if(search_timed_out(ctx)) return 0;
    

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
    int tt_score = score_from_tt(tt_entry->score, ply);

    // Hey we've already evaluated this position!
    // Only proceed if when we evaluated this position it was at a depth greater than
    // or equal to the depth we need now (entry->depth >= depth)
    if(tt_safe && tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key && tt_entry->depth >= depth){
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


    // Let quiesce decide if worth generating legal moves
    if(depth == 0 && ctx->quiesce != NULL){
        ctx->nodes_visited++;
        ctx->leaves_visited++;
        return ctx->quiesce(ctx, chess_state, NULL, alpha, beta, ply, maximizingPlayer);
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

        // Use the quiesce algo attached to search context:
        if(ctx->quiesce != NULL){
            return ctx->quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);
        }
        // Return static eval (pretty bad generally)
        else{
            return ctx->evaluate(chess_state);
        }
    }

    // Not at leaf node yet, continue search

    // If we have an ordering function, use it to sort moves (better sorting = better alpha-beta pruning)
    if(ctx->use_killer_ordering){
        order_killer_moves(ctx, chess_state, &legal_moves, ply);
    }
    else if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // If we have a TT entry, but we still need to evaluate the position, it's worth running
    // the best move stored in the TT first:
    if(tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key){
        // Simply swap the tt entry's best move with the first move in legal_moves
        best_move_reorder(&legal_moves, tt_entry->best);
        ctx->tt_hints++;
    }

    // Final ordering: if we're on the PV line, that line's move should come first
    bool have_pv_move = onPV && ply < ctx->PV_length;
    if(have_pv_move){
        best_move_reorder(&legal_moves, ctx->PV_line[ply]);
    }

    chess_move_t best_move_found = legal_moves.moves[0];

    // If white
    if(maximizingPlayer){
        int max_eval = -32000;

        // Check every child
        for(int child = 0; child < legal_moves.count; child++){
            bool next_on_pv = have_pv_move && same_move(legal_moves.moves[child], ctx->PV_line[ply]);

            // NOTE: R1
            ChessLine child_line = {0};
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT_V2(ctx, chess_state, &child_line, depth - 1, ply + 1, alpha, beta, false, next_on_pv);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            if(ctx->stopped) return 0;

            // As white, we want the move that maximizes score
            if(max_eval < eval){
                best_move_found = legal_moves.moves[child];
                max_eval = eval;

                // Store the child's line in our line
                line_prepend(line, best_move_found, &child_line);
            }
            
            alpha = alpha > eval ? alpha : eval;

            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than black can guarentee earlier in the tree. Aka black will never
            // choose the move that led to this state (the move made at R2), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the leaves we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
                ctx->nodes_pruned += (legal_moves.count - child - 1);

                // If a move caused pruning, that's a good move to remember if it was a quiet one:
                record_quiet_cutoff(ctx, chess_state, legal_moves.moves[child], ply, depth);
                break;
            }
        }

        // Update Traspositional Table
        update_TT(ctx, tt_entry, best_move_found, zobrist_key, max_eval, depth, ply, alpha_OG, beta_OG, tt_safe);

        return max_eval;
    }
    // If black
    else{
        int min_eval = 32000;

        for(int child = 0; child < legal_moves.count; child++){
            bool next_on_pv = have_pv_move && same_move(legal_moves.moves[child], ctx->PV_line[ply]);

            // NOTE: R2
            ChessLine child_line = {0};
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT_V2(ctx, chess_state, &child_line, depth - 1, ply + 1, alpha, beta, true, next_on_pv);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            if(ctx->stopped) return 0;
            
            // As black, we want the move that minimizes score
            if(min_eval > eval){
                best_move_found = legal_moves.moves[child];
                min_eval = eval;

                // Store the child's line in our line
                line_prepend(line, best_move_found, &child_line);
            }

            beta = beta < eval ? beta : eval;


            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than white can guarentee earlier in the tree. Aka white will never
            // choose the move that led to this state (the move made at R1), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the nodes we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
                ctx->nodes_pruned += (legal_moves.count - child - 1);

                // If a move caused pruning, that's a good move to remember if it was a quiet one:
                record_quiet_cutoff(ctx, chess_state, legal_moves.moves[child], ply, depth);
                break;
            }
        }

        update_TT(ctx, tt_entry, best_move_found, zobrist_key, min_eval, depth, ply, alpha_OG, beta_OG, tt_safe);

        return min_eval;
    }
}

// Alpha-beta minimax using a transposition table with Zobrist hashing and quiesce by default
// Also now includes principle variation functionality
// Strict time adherance included but optional
// LEGACY: see new V2
int alpha_beta_minimax_TT(SearchContext *ctx, chess_state_t *chess_state, ChessLine *line, int depth, int ply, 
    int alpha, int beta, bool maximizingPlayer, bool onPV){

    line->length = 0;
    if(search_timed_out(ctx)) return 0;
    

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
    int tt_score = score_from_tt(tt_entry->score, ply);

    // Hey we've already evaluated this position!
    // Only proceed if when we evaluated this position it was at a depth greater than
    // or equal to the depth we need now (entry->depth >= depth)
    if(tt_safe && tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key && tt_entry->depth >= depth){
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


    // Let quiesce decide if worth generating legal moves
    if(depth == 0 && ctx->quiesce != NULL){
        ctx->nodes_visited++;
        ctx->leaves_visited++;
        return ctx->quiesce(ctx, chess_state, NULL, alpha, beta, ply, maximizingPlayer);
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

        // Use the quiesce algo attached to search context:
        if(ctx->quiesce != NULL){
            return ctx->quiesce(ctx, chess_state, &legal_moves, alpha, beta, ply, maximizingPlayer);
        }
        // Return static eval (pretty bad generally)
        else{
            return ctx->evaluate(chess_state);
        }
    }

    // Not at leaf node yet, continue search

    // If we have an ordering function, use it to sort moves (better sorting = better alpha-beta pruning)
    if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // If we have a TT entry, but we still need to evaluate the position, it's worth running
    // the best move stored in the TT first:
    if(tt_entry->flag != TT_EMPTY && tt_entry->key == zobrist_key){
        // Simply swap the tt entry's best move with the first move in legal_moves
        best_move_reorder(&legal_moves, tt_entry->best);
        ctx->tt_hints++;
    }

    // Final ordering: if we're on the PV line, that line's move should come first
    bool have_pv_move = onPV && ply < ctx->PV_length;
    if(have_pv_move){
        best_move_reorder(&legal_moves, ctx->PV_line[ply]);
    }

    chess_move_t best_move_found = legal_moves.moves[0];

    // If white
    if(maximizingPlayer){
        int max_eval = -32000;

        // Check every child
        for(int child = 0; child < legal_moves.count; child++){
            bool next_on_pv = have_pv_move && same_move(legal_moves.moves[child], ctx->PV_line[ply]);

            // NOTE: R1
            ChessLine child_line = {0};
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT(ctx, chess_state, &child_line, depth - 1, ply + 1, alpha, beta, false, next_on_pv);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            if(ctx->stopped) return 0;

            // As white, we want the move that maximizes score
            if(max_eval < eval){
                best_move_found = legal_moves.moves[child];
                max_eval = eval;

                // Store the child's line in our line
                line_prepend(line, best_move_found, &child_line);
            }
            
            alpha = alpha > eval ? alpha : eval;

            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than black can guarentee earlier in the tree. Aka black will never
            // choose the move that led to this state (the move made at R2), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the leaves we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        // Update Traspositional Table
        update_TT(ctx, tt_entry, best_move_found, zobrist_key, max_eval, depth, ply, alpha_OG, beta_OG, tt_safe);

        return max_eval;
    }
    // If black
    else{
        int min_eval = 32000;


        for(int child = 0; child < legal_moves.count; child++){
            bool next_on_pv = have_pv_move && same_move(legal_moves.moves[child], ctx->PV_line[ply]);

            // NOTE: R2
            ChessLine child_line = {0};
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[child]);
            int eval = alpha_beta_minimax_TT(ctx, chess_state, &child_line, depth - 1, ply + 1, alpha, beta, true, next_on_pv);
            undo_bot_move(chess_state, legal_moves.moves[child], undo); // Restore

            if(ctx->stopped) return 0;
            
            // As black, we want the move that minimizes score
            if(min_eval > eval){
                best_move_found = legal_moves.moves[child];
                min_eval = eval;

                // Store the child's line in our line
                line_prepend(line, best_move_found, &child_line);
            }

            beta = beta < eval ? beta : eval;


            // If beta < alpha, that means we found a move here we can make which will lead to
            // a better outcome than white can guarentee earlier in the tree. Aka white will never
            // choose the move that led to this state (the move made at R1), so no point in further
            // searching this tree, prune it
            if(beta <= alpha){
                // Rough guess of the nodes we pruned, assuming ~30 legal moves per position
                ctx->estimated_leaves_pruned += (legal_moves.count - child - 1) * pow(30, (depth-1));
                ctx->nodes_pruned += (legal_moves.count - child - 1);
                break;
            }
        }

        update_TT(ctx, tt_entry, best_move_found, zobrist_key, min_eval, depth, ply, alpha_OG, beta_OG, tt_safe);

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
    ctx->tt_hints = 0;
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

    // Check all moves:
    for(int move_i = 0; move_i < legal_moves.count; move_i++){
        // Make move
        chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[move_i]);
        
        ChessLine child_line = {0}; // UNUSED HERE, used in bot_make_move_TT_ID_PV

        // Get the player's best response:
        int score = alpha_beta_minimax_TT(ctx, chess_state, &child_line, ply_depth - 1, 1, alpha, beta, !bot_is_white, false);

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
// Now using iterative deepening with PV!!!
static bool bot_make_move_TT_ID_PV(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, 
    int max_ply_depth){
    if(chess_state->game_result != 0 || max_ply_depth < 1) return false;

    // Killers!!
    if(ctx->use_killer_ordering){
        // Reset killers for the new search root
        memset(ctx->killers, 0, sizeof ctx->killers);

        // Reduce the influence of older history
        for(int side = 0; side < 2; side++){
            for(int from = 0; from < 64; from++){
                for(int to = 0; to < 64; to++){
                    ctx->history[side][from][to] /= 2;
                }
            }
        }
    }

    // Get list of all legal moves
    chess_move_list_t legal_moves;
    generate_legal_moves(chess_state, &legal_moves);

    if(legal_moves.count == 0) return false;

    // If we have ordering, apply to root node too
    if(ctx->use_killer_ordering){
        order_killer_moves(ctx, chess_state, &legal_moves, 0);
    }
    else if(ctx->order != NULL){
        ctx->order(chess_state, &legal_moves);
    }

    // Set SearchContext (NOTE: trust caller to set ctx->evaluate)
    ctx->tt_nodes = 0;
    ctx->tt_evictions = 0;
    ctx->tt_hits = 0;
    ctx->tt_hints = 0;
    ctx->tt_updates = 0;


    ctx->nodes_visited = 0;
    ctx->nodes_pruned = 0;
    ctx->leaves_visited = 0;
    ctx->estimated_leaves_pruned = 0;


    // If the opponent made a move along the PV line we had computed from before,
    // then we want to keep that PV, we just need to shift it up
    uint64_t current_key = chess_state->repetition_keys[chess_state->ply_count];

    int consumed = 0;
    if(ctx->PV_length > 2 && current_key == ctx->PV_key_after_two){
        consumed = 2;
    }
    else if(ctx->PV_length > 1 && current_key == ctx->PV_key_after_one){
        consumed = 1;
    }

    // Shift PV line from last move search
    if(consumed > 0){
        for(int i = consumed; i < ctx->PV_length; i++){
            ctx->PV_line[i - consumed] = ctx->PV_line[i];
        }
        ctx->PV_length -= consumed;
    }
    else{
        ctx->PV_length = 0;
    }

    // Edge case so if the time limit is show short we still pick a move
    if(ctx->PV_length > 0){
        best_move_reorder(&legal_moves, ctx->PV_line[0]);
    }
    *best_move = legal_moves.moves[0];

    // Iterative deepening: run DFS at incremental depths
    for(int ply_depth_i = 1; ply_depth_i <= max_ply_depth; ply_depth_i++){
        ctx->current_iteration_depth = ply_depth_i;
        ctx->iteration_started = search_now();
        ChessLine iteration_line = {0};

        if(ctx->use_killer_ordering) order_killer_moves(ctx, chess_state, &legal_moves, 0);

        // If we have a PV line, we want to put that in front
        if(ctx->PV_length > 0) best_move_reorder(&legal_moves, ctx->PV_line[0]);

        // Init to worst possible case
        bool bot_is_white = chess_state->turn == WHITE;
        int iteration_best_score = bot_is_white ? -32500 : 32500;
        chess_move_t iteration_best_move = legal_moves.moves[0];
        int alpha = -32500;
        int beta = 32500;


        // Check all moves:
        for(int move_i = 0; move_i < legal_moves.count; move_i++){
            if(ctx->deadline != 0 && search_now() >= ctx->deadline){
                ctx->stopped = true;
                break;
            }

            ChessLine child_line = {0};
            bool root_on_PV = ctx->PV_length > 0 && same_move(legal_moves.moves[move_i], ctx->PV_line[0]);

            // Make move
            chess_move_undo_t undo = make_bot_move(chess_state, legal_moves.moves[move_i]);

            int score;
            
            // Get the player's best response:
            if(ctx->use_killer_ordering){
                score = alpha_beta_minimax_TT_V2(ctx, chess_state, &child_line, ply_depth_i - 1, 1, alpha, beta, !bot_is_white, root_on_PV);
            }
            else{
                score = alpha_beta_minimax_TT(ctx, chess_state, &child_line, ply_depth_i - 1, 1, alpha, beta, !bot_is_white, root_on_PV);
            }
            
            // Undo move
            undo_bot_move(chess_state, legal_moves.moves[move_i], undo);

            // Break if time limit
            if(ctx->deadline != 0 && search_now() >= ctx->deadline){
                ctx->stopped = true;
                break;
            }

            // Check if this move was better than our best so far
            bool better_move = bot_is_white ? score > iteration_best_score : score < iteration_best_score;

            // Got a better move for this iteration depth
            if(better_move){
                iteration_best_score = score;
                iteration_best_move = legal_moves.moves[move_i];
                line_prepend(&iteration_line, iteration_best_move, &child_line);
            }

            // Retain alpha-beta values for next move (very important)
            if(bot_is_white && iteration_best_score > alpha) alpha = iteration_best_score;
            if(!bot_is_white && iteration_best_score < beta) beta = iteration_best_score;
            
        }
            
        if(ctx->deadline != 0 && search_now() >= ctx->deadline){
            ctx->stopped = true;
            break;
        }

        // Done with iteration depth ply_depth_i, store the best move and score:
        ctx->best_score = iteration_best_score;
        *best_move = iteration_best_move;
        ctx->last_iteration_seconds = search_now() - ctx->iteration_started;
        ctx->completed_iteration_depth = ply_depth_i;
        

        // Keep the old, deeper hint (PV) only while this iteration agrees with it
        bool matches_old_prefix = iteration_line.length < ctx->PV_length;

        if(matches_old_prefix){
            for(int i = 0; i < iteration_line.length; i++){
                if(!same_move(iteration_line.moves[i], ctx->PV_line[i])){
                    matches_old_prefix = false;
                    break;
                }
            }
        }

        // As soon as we detect a divergence in the current iteration_line from the old PV line from the move before,
        // we update the PV line to the iteration_line
        if(!matches_old_prefix){
            for(int i = 0; i < iteration_line.length; i++){
                ctx->PV_line[i] = iteration_line.moves[i];
            }
            ctx->PV_length = iteration_line.length;
        }

        // Record the positions expected after the first one or two PV moves
        // Make/undo leaves chess_state at the search root
        ctx->PV_key_after_one = 0;
        ctx->PV_key_after_two = 0;

        if(ctx->PV_length > 1){
            chess_move_t first = ctx->PV_line[0];
            chess_move_undo_t undo_first = make_bot_move(chess_state, first);

            ctx->PV_key_after_one = chess_state->repetition_keys[chess_state->ply_count];

            if(ctx->PV_length > 2){
                chess_move_t second = ctx->PV_line[1];
                chess_move_undo_t undo_second = make_bot_move(chess_state, second);

                ctx->PV_key_after_two = chess_state->repetition_keys[chess_state->ply_count];

                undo_bot_move(chess_state, second, undo_second);
            }

            undo_bot_move(chess_state, first, undo_first);
        }

        // Exit if we've run out of search time
        if(ctx->deadline != 0 && search_now() >= ctx->deadline){
            ctx->stopped = true;
            break;
        }
    }

    // Hit max_ply_depth:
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

void init_tt(SearchContext *ctx){
    // Allocate Transposition Table
    ctx->table_count = (size_t)1 << 22; // ~ 4 million entries for V2
    ctx->table = calloc(ctx->table_count, sizeof *ctx->table);
}

void free_tt(SearchContext *ctx){
    free(ctx->table); // Free TT
    ctx->table = NULL;
    ctx->table_count = 0;
}

// Piece tables, MVV_LVA move ordering, quiesce and transposition tables with Zobrist hashing
bool pc_tb_MVV_LVA_q_TT_ID_PV(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int max_ply_depth){
    ctx->deadline = ctx->time_ms > 0 ? search_now() + (double)ctx->time_ms / 1000.0 : 0;
    ctx->timer_calls = 0;
    ctx->stopped = false;
    ctx->current_iteration_depth = ctx->completed_iteration_depth = 0;
    ctx->iteration_started = ctx->last_iteration_seconds = 0;
    ctx->time_overrun = 0;
    ctx->best_score = chess_state->turn == WHITE ? -32500 : 32500;

    // Set evaluate function to be piece tables:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    ctx->quiesce = Quiesce; // Basic quiesce algo
    init_piece_tables();

    if (!ctx->table) return false;

    bool move_chosen = bot_make_move_TT_ID_PV(ctx, chess_state, best_move, max_ply_depth);

    ctx->time_overrun = ctx->deadline != 0 ? fmax(0, search_now() - ctx->deadline) : 0;
    
    return move_chosen;
}

// Piece tables, MVV_LVA move ordering, quiesce and transposition tables with Zobrist hashing
bool pc_tb_MVV_LVA_TT_ID_PV_SEE(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int max_ply_depth){
    ctx->deadline = ctx->time_ms > 0 ? search_now() + (double)ctx->time_ms / 1000.0 : 0;
    ctx->timer_calls = 0;
    ctx->stopped = false;
    ctx->current_iteration_depth = ctx->completed_iteration_depth = 0;
    ctx->iteration_started = ctx->last_iteration_seconds = 0;
    ctx->time_overrun = 0;
    ctx->best_score = chess_state->turn == WHITE ? -32500 : 32500;

    // Set evaluate function to be piece tables:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    ctx->quiesce = SEE_Quiesce; // Static exchange eval quiesce search
    ctx->use_killer_ordering = false;
    init_piece_tables();

    if (!ctx->table) return false;

    bool move_chosen = bot_make_move_TT_ID_PV(ctx, chess_state, best_move, max_ply_depth);

    ctx->time_overrun = ctx->deadline != 0 ? fmax(0, search_now() - ctx->deadline) : 0;
    
    return move_chosen;
}


// Piece tables, killer move ordering, quiesce with SEE, transposition tables with Zobrist hashing, and some other stuff
bool pc_tb_killer_TT_ID_PV_SEE(SearchContext *ctx, chess_state_t *chess_state, chess_move_t *best_move, int max_ply_depth){
    ctx->deadline = ctx->time_ms > 0 ? search_now() + (double)ctx->time_ms / 1000.0 : 0;
    ctx->timer_calls = 0;
    ctx->stopped = false;
    ctx->current_iteration_depth = ctx->completed_iteration_depth = 0;
    ctx->iteration_started = ctx->last_iteration_seconds = 0;
    ctx->time_overrun = 0;
    ctx->best_score = chess_state->turn == WHITE ? -32500 : 32500;

    // Set evaluate function to be piece tables:
    ctx->evaluate = piece_table_eval;
    ctx->order = MVV_LVA_ordering;
    ctx->quiesce = SEE_Quiesce; // Static exchange eval quiesce search
    ctx->use_killer_ordering = true;
    init_piece_tables();

    if (!ctx->table) return false;

    bool move_chosen = bot_make_move_TT_ID_PV(ctx, chess_state, best_move, max_ply_depth);

    ctx->time_overrun = ctx->deadline != 0 ? fmax(0, search_now() - ctx->deadline) : 0;
    
    return move_chosen;
}
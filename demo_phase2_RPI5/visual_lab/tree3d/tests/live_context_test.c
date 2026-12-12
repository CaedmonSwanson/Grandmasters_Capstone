#include "../search_context.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const char opening[65]="RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
/* Legal opening line: e4 e5 Nf3 Nc6 Bc4 Bc5 d3 d6 Nc3 Nf6. */
static const int from[10]={12,52,6,57,5,61,11,51,1,62};
static const int to[10]={28,36,21,42,26,34,19,43,18,45};
static const char *san[10]={"e4","e5","Nf3","Nc6","Bc4","Bc5","d3","d6","Nc3","Nf6"};

static void move(char cells[64],int start,int end){
    assert(cells[start]!=' '&&cells[end]==' ');cells[end]=cells[start];cells[start]=' ';
}
static void same_board(const char actual[64],const char expected[64]){assert(!memcmp(actual,expected,64));}
static LabLiveState fixture(void){
    LabLiveState state={.magic=LAB_LIVE_MAGIC,.version=LAB_LIVE_VERSION,.bytes=sizeof(LabLiveState),
        .phase=LAB_LIVE_READY,.maximum_depth=10,.completed_depth=10,.working_depth=10,.search_ms=40000,
        .opponent_elo=2000,.own_from=12,.own_to=28,.reply_from=52,.reply_to=36};
    memcpy(state.root_board,opening,64);memcpy(state.after_our_board,opening,64);move(state.after_our_board,12,28);
    memcpy(state.final_board,state.after_our_board,64);move(state.final_board,52,36);
    snprintf(state.bot_white,sizeof(state.bot_white),"pc_tb_killer_TT_ID_PV_SEE");
    snprintf(state.bot_black,sizeof(state.bot_black),"Stockfish 2000");
    snprintf(state.own_san,sizeof(state.own_san),"e4");snprintf(state.reply_san,sizeof(state.reply_san),"e5");
    snprintf(state.own_uci,sizeof(state.own_uci),"e2e4");snprintf(state.reply_uci,sizeof(state.reply_uci),"e7e5");
    for(int d=1;d<=10;d++){
        LabLiveIteration *it=&state.iteration[d];
        it->available=1;it->depth=d;it->pv_length=d;it->root_moves=20;it->score_cp=31+d;
        it->candidates=1000*d;it->visited=700*d;it->skipped=300*d;
        it->stats=(LabSearchStats){.available=1,.current_depth=d,.completed_depth=d,
            .nodes_visited=5000*d,.nodes_pruned=3000*d,.leaves_visited=2000*d,
            .estimated_leaves_pruned=UINT64_C(5000000000)*d,.tt_nodes=100*d,.tt_hits=75*d,
            .tt_hints=50*d,.tt_updates=60*d,.tt_evictions=2*d,.table_count=4194304,
            .table_bytes=100663296,.seconds=d*.25,.iteration_seconds=.25,
            .last_iteration_seconds=.25,.time_ms=40000,.budget_seconds=40,.budget_active=1};
        memcpy(it->pv_board[0],opening,64);
        for(int p=0;p<10;p++){
            memcpy(it->pv_board[p+1],it->pv_board[p],64);move(it->pv_board[p+1],from[p],to[p]);
            it->pv_from[p]=from[p];it->pv_to[p]=to[p];snprintf(it->pv_san[p],20,"%s",san[p]);
        }
    }
    /* Depth 1 prefers Nf3; deeper completed iterations switch to e4. */
    LabLiveIteration *first=&state.iteration[1];memcpy(first->pv_board[1],opening,64);move(first->pv_board[1],6,21);
    first->pv_from[0]=6;first->pv_to[0]=21;snprintf(first->pv_san[0],20,"Nf3");
    return state;
}
static LabSnapshot sample(double time,double ply,int pv_iteration,int phase){
    LabSnapshot state={.phase=phase};search_context_fill_live(&state,time,ply,pv_iteration);return state;
}
static void boundaries(void){
    LabLiveState state=fixture(),untouched=state;search_context_update_live(&state);
    for(int depth=1;depth<=10;depth++){
        double start=(depth-1)*4.0;
        LabSnapshot a=sample(start,0,depth,LAB_PHASE_TREE);
        LabSnapshot b=sample(start+3.999,depth,depth,LAB_PHASE_TREE);
        assert(a.iteration==depth&&b.iteration==depth);
        assert(a.score_cp==31+depth&&a.candidates==1000*depth&&a.visited==700*depth&&a.cutoffs==300*depth);
        assert(a.stats.completed_depth==depth&&a.stats.nodes_visited==(uint64_t)(5000*depth));
        assert(a.stats.estimated_leaves_pruned==UINT64_C(5000000000)*depth);
        assert(!memcmp(&a.stats,&b.stats,sizeof(a.stats)));
        assert(a.score_cp==b.score_cp&&a.candidates==b.candidates&&a.visited==b.visited&&a.cutoffs==b.cutoffs);
        if(depth>1)assert(sample(start-.001,0,depth-1,LAB_PHASE_TREE).iteration==depth-1);
    }
    assert(search_context_iteration(-10)==1&&search_context_iteration(40)==10&&search_context_iteration(400)==10);
    /* A seek only selects snapshots. It neither consumes moves nor changes
     * future depth availability, even when the slider reverses repeatedly. */
    LabSnapshot before=sample(4.25,2,2,LAB_PHASE_TREE);
    double seeks[]={39.9,0,18,8,2,40,4.25};
    for(unsigned i=0;i<sizeof(seeks)/sizeof(*seeks);i++)(void)sample(seeks[i],7,0,LAB_PHASE_TREE);
    LabSnapshot after=sample(4.25,2,2,LAB_PHASE_TREE);assert(!memcmp(&before,&after,sizeof(before)));
    assert(!memcmp(&state,&untouched,sizeof(state)));
    /* Background search may be behind the presentation clock. */
    state.completed_depth=3;state.working_depth=4;state.phase=LAB_LIVE_SEARCHING;search_context_update_live(&state);
    LabSnapshot waiting=sample(39,9,10,LAB_PHASE_TREE);
    assert(waiting.iteration==3&&waiting.stats.completed_depth==3&&waiting.pv_length==3&&waiting.current_ply==3);
    assert(search_context_iteration(400)==3);
    /* Publishing new depth metadata cannot advance the presentation clock. */
    state.completed_depth=10;search_context_update_live(&state);
    assert(sample(1,0,0,LAB_PHASE_TREE).stats.completed_depth==1);
    assert(sample(39,0,0,LAB_PHASE_TREE).stats.completed_depth==10);
}
static void changing_pv_and_scan(void){
    LabLiveState state=fixture();search_context_update_live(&state);
    /* During the two-second camera transfer, retain the old PV's legal
     * board while the newly completed depth supplies statistics. */
    LabSnapshot transfer=sample(4.5,1,1,LAB_PHASE_TREE);
    assert(transfer.iteration==2&&transfer.stats.completed_depth==2&&transfer.score_cp==33);
    assert(!strcmp(transfer.pv_san[0],"Nf3")&&transfer.board[21]=='N'&&transfer.board[12]=='P');
    same_board(transfer.board,state.iteration[1].pv_board[1]);
    LabSnapshot arrived=sample(6.1,2,2,LAB_PHASE_TREE);
    assert(!strcmp(arrived.pv_san[0],"e4")&&!strcmp(arrived.pv_san[1],"e5"));
    assert(arrived.board[28]=='P'&&arrived.board[36]=='p'&&arrived.board[6]=='N');
    assert(!memcmp(&transfer.stats,&arrived.stats,sizeof(transfer.stats)));
    same_board(arrived.board,state.iteration[2].pv_board[2]);
    /* Detection represents Stockfish's actual reply, not the own bot's
     * chosen move and not the temporary line still under the camera. */
    for(int phase=LAB_PHASE_SCAN;phase<=LAB_PHASE_SYSTEM;phase++){
        LabSnapshot scan=sample(4.5,1,1,phase);
        assert(!strcmp(scan.own_move_san,"e4")&&!strcmp(scan.detected_san,"e5"));
        assert(scan.move_from==52&&scan.move_to==36&&strcmp(scan.detected_san,scan.pv_san[0]));
        same_board(scan.root_board,opening);same_board(scan.final_board,state.final_board);same_board(scan.board,state.final_board);
    }
    /* update_live owns a copy; a producer can safely reuse its input. */
    memset(&state,0,sizeof(state));LabSnapshot copied=sample(6.1,2,2,LAB_PHASE_TREE);
    assert(copied.board[28]=='P'&&copied.board[36]=='p'&&!strcmp(copied.bot_black,"Stockfish 2000"));
}
static void bounds_and_terminal(void){
    LabLiveState state=fixture();search_context_update_live(&state);
    struct { uint64_t before;LabSnapshot snapshot;uint64_t after; } guard={.before=UINT64_C(0x123456789abcdef0),.snapshot={.phase=LAB_PHASE_TREE},.after=UINT64_C(0xfedcba9876543210)};
    search_context_fill_live(&guard.snapshot,400,100,10);
    assert(guard.before==UINT64_C(0x123456789abcdef0)&&guard.after==UINT64_C(0xfedcba9876543210));
    assert(guard.snapshot.search_max_depth==10&&guard.snapshot.pv_length==10&&guard.snapshot.current_ply==10);
    assert(!strcmp(guard.snapshot.pv_san[9],"Nf6"));same_board(guard.snapshot.board,state.iteration[10].pv_board[10]);
    LabSnapshot invalid=sample(4,100,11,LAB_PHASE_TREE);assert(invalid.pv_length==2&&invalid.current_ply==2);
    LabSnapshot negative=sample(4,-100,-1,LAB_PHASE_TREE);assert(negative.current_ply==0);same_board(negative.board,opening);
    state.maximum_depth=0;state.iteration[10].pv_length=100;search_context_update_live(&state);
    assert(sample(40,100,10,LAB_PHASE_TREE).pv_length==10&&sample(40,0,10,LAB_PHASE_TREE).search_max_depth==10);
    state.iteration[10].pv_length=-1;search_context_update_live(&state);assert(sample(40,100,10,LAB_PHASE_TREE).current_ply==0);

    /* Legal mate in one: white Kf6/Qg6, black Kh8; Qg7#. There is no
     * opponent reply, so detection must fall back to the mating own move. */
    state=(LabLiveState){.phase=LAB_LIVE_TERMINAL,.maximum_depth=10,.completed_depth=1,
        .own_from=46,.own_to=54,.reply_from=-1,.reply_to=-1,.turn=17};
    memset(state.root_board,' ',64);state.root_board[45]='K';state.root_board[46]='Q';state.root_board[63]='k';
    memcpy(state.final_board,state.root_board,64);move(state.final_board,46,54);memcpy(state.after_our_board,state.final_board,64);
    snprintf(state.own_san,20,"Qg7#");snprintf(state.result_text,sizeof(state.result_text),"Checkmate");
    state.iteration[1].available=1;state.iteration[1].pv_length=1;
    memcpy(state.iteration[1].pv_board[0],state.root_board,64);memcpy(state.iteration[1].pv_board[1],state.final_board,64);
    search_context_update_live(&state);LabSnapshot terminal=sample(40,20,1,LAB_PHASE_SCAN);
    assert(terminal.game_turn==18&&terminal.move_from==46&&terminal.move_to==54&&!strcmp(terminal.detected_san,"Qg7#"));
    assert(!strcmp(terminal.live_status,"Checkmate"));same_board(terminal.board,state.final_board);
}
static void initial_and_reset(void){
    search_context_begin_live();LabSnapshot initial=sample(0,0,0,LAB_PHASE_TREE);
    assert(initial.live_game&&initial.game_turn==1&&initial.root_side==0&&initial.search_max_depth==10);
    assert(initial.iteration==0&&initial.pv_length==0&&initial.current_ply==0&&!initial.stats.available);
    assert(initial.move_from==-1&&initial.move_to==-1&&!initial.detected_san[0]);
    same_board(initial.board,opening);same_board(initial.root_board,opening);same_board(initial.final_board,opening);
    assert(strstr(initial.bot_black,"Stockfish")&&strstr(initial.bot_white,"pc_tb_killer"));
    LabLiveState state=fixture();search_context_update_live(&state);LabSnapshot reused=sample(40,10,10,LAB_PHASE_TREE);
    search_context_begin_live();search_context_fill_live(&reused,0,0,0);
    assert(reused.iteration==0&&!reused.stats.available&&!reused.score_cp&&!reused.candidates&&!reused.visited&&!reused.cutoffs&&!reused.root_moves);
    assert(!reused.own_move_san[0]&&!reused.detected_san[0]);same_board(reused.board,opening);
}
int main(void){
    boundaries();changing_pv_and_scan();bounds_and_terminal();initial_and_reset();
    puts("PASS: live 4-second iteration counters, changing legal PV boards, immutable backward/forward seeks, depth-10 bounds, actual Stockfish reply detection, mate fallback and clean new-game reset.");
    return 0;
}

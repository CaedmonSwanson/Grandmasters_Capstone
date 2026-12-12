#include "../search_context.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
    assert(search_context_load("visual_lab/assets/search_trace.tsv"));
    assert(search_context_validate());
    LabSnapshot s={.version=1,.phase=LAB_PHASE_TREE,.paused=1,.time=11.5,.playback_rate=2};
    search_context_fill(&s,14.99,4.5);
    assert(s.version==1&&s.paused==1&&s.time==11.5&&s.playback_rate==2);
    assert(s.iteration==8&&s.current_ply==4&&s.pv_length==8&&s.root_moves==21);
    assert(s.candidates==933053&&s.visited==171292&&s.cutoffs==761761);
    assert(s.visited+s.cutoffs==s.candidates);
    assert(s.move_from==28&&s.move_to==37&&s.root_board[28]=='K'&&s.final_board[37]=='K'&&s.final_board[28]==' ');
    assert(!memcmp(s.final_board,s.pv_board[1],64)&&!memcmp(s.board,s.pv_board[4],64));
    assert(!strcmp(s.pv_san[0],"Kf5")&&!strcmp(s.pv_san[7],"Ra1"));
    assert(s.stats.available==1&&s.stats.current_depth==8&&s.stats.completed_depth==8);
    assert(s.stats.nodes_visited==157873&&s.stats.nodes_pruned==761761&&s.stats.leaves_visited==97607);
    assert(s.stats.estimated_leaves_pruned==UINT64_C(203636905239));
    assert(s.stats.tt_nodes==25348&&s.stats.tt_hits==13411&&s.stats.tt_hints==34816);
    assert(s.stats.tt_updates==34816&&s.stats.tt_evictions==102);
    assert(s.stats.table_count==4194304&&s.stats.table_bytes==100663296);
    assert(s.stats.seconds>0&&s.stats.last_iteration_seconds>0&&s.stats.seconds>=s.stats.last_iteration_seconds);
    assert(!s.stats.budget_active&&s.stats.time_ms==0&&s.stats.budget_seconds==0&&s.stats.overrun_seconds==0);
    // SearchContext visit counts and emitted tree-node counts are different:
    // TT returns and iteration roots appear in the trace but skip evaluation.
    assert(s.stats.nodes_visited!=(uint64_t)s.visited);
    int previous=0;uint64_t previous_nodes=0;double previous_seconds=0;
    for(int i=0;i<=1500;i++){
        double t=i*.01;search_context_fill(&s,t,0);
        assert(s.iteration>=1&&s.iteration<=8&&s.candidates>=previous);previous=s.candidates;
        assert(!memcmp(s.board,s.root_board,64));
        assert(s.stats.completed_depth==s.iteration&&s.stats.current_depth==s.iteration);
        assert(s.stats.nodes_visited>=previous_nodes&&s.stats.seconds>=previous_seconds);
        previous_nodes=s.stats.nodes_visited;previous_seconds=s.stats.seconds;
    }
    s.phase=LAB_PHASE_SCAN;search_context_fill(&s,0,0);assert(!memcmp(s.board,s.final_board,64));
    assert(lab_scan_count(5)==0&&lab_scan_count(12.5)==32&&lab_scan_count(20)==64);
    assert(lab_scan_square(0)==0&&lab_scan_square(3)==48&&lab_scan_square(4)==1&&lab_scan_square(63)==63);
    for(int depth=1;depth<=8;depth++){double t=(depth-1)*.25+.01;search_context_fill(&s,t,0);assert(s.iteration==depth);LabSearchStats before=s.stats;search_context_fill(&s,t+.15,0);assert(!memcmp(&before,&s.stats,sizeof(before)));}
    assert(search_context_iteration(2)==8&&search_context_iteration(15)==8);
    // Full stats and score/candidate totals stay constant between completed
    // iteration boundaries, even as the camera advances through its PV.
    LabSnapshot prior={.phase=LAB_PHASE_TREE};search_context_fill(&prior,0,0);
    int depth_changes=0;
    for(int step=1;step<=15000;step++){
        double t=step*.001;LabSnapshot current={.phase=LAB_PHASE_TREE};
        search_context_fill(&current,t,t/2);
        if(current.iteration==prior.iteration){
            assert(!memcmp(&current.stats,&prior.stats,sizeof(current.stats)));
            assert(current.score_cp==prior.score_cp&&current.candidates==prior.candidates&&current.visited==prior.visited&&current.cutoffs==prior.cutoffs);
        }else{assert(current.iteration==prior.iteration+1);depth_changes++;assert(t<=1.75);}
        prior=current;
    }
    assert(depth_changes==7);
    puts("PASS: authentic PV boards, final detected move, depth totals, snapshot preservation, all SearchContext/TT counters, 64-bit estimates, 1,501 replay samples, scan order.");
    return 0;
}

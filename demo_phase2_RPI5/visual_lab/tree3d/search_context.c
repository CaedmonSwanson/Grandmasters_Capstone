#include "search_context.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int score,candidates,visited,skipped; LabSearchStats stats; } SearchFacts;
static struct {
    LabSnapshot base;
    SearchFacts facts[9];
    int iterations,pv_from[8],pv_to[8],records;
    bool loaded;
} context;
static bool live_mode;
static LabLiveState live;
void search_context_begin_live(void){
    live_mode=true;memset(&live,0,sizeof(live));live.maximum_depth=10;
    live.own_from=live.own_to=live.reply_from=live.reply_to=-1;
    const char cells[]="RNBQKBNRPPPPPPPP                                pppppppprnbqkbnr";
    memcpy(live.root_board,cells,64);memcpy(live.after_our_board,cells,64);memcpy(live.final_board,cells,64);
    snprintf(live.bot_white,64,"pc_tb_killer_TT_ID_PV_SEE");snprintf(live.bot_black,64,"Stockfish / 2000 Elo");
}
void search_context_update_live(const LabLiveState*s){if(s){live=*s;live_mode=true;}}

static uint64_t fingerprint(const char *path){
    FILE *f=fopen(path,"rb");if(!f)return 0;
    uint64_t hash=UINT64_C(14695981039346656037);
    unsigned char data[32768];size_t count;
    while((count=fread(data,1,sizeof(data),f)))for(size_t i=0;i<count;i++){hash^=data[i];hash*=UINT64_C(1099511628211);}
    bool failed=ferror(f)!=0;fclose(f);return failed?0:hash;
}
static bool read_cells(char target[64],const char *source){
    if(strlen(source)!=64)return false;
    for(int i=0;i<64;i++){
        if(source[i]!='.'&&!strchr("PNBRQKpnbrqk",source[i]))return false;
        target[i]=source[i]=='.'?' ':source[i];
    }
    return true;
}
bool search_context_load(const char *trace_path){
    live_mode=false;
    memset(&context,0,sizeof(context));
    char path[2048];if(snprintf(path,sizeof(path),"%s.context.tsv",trace_path)>=(int)sizeof(path))return false;
    FILE *f=fopen(path,"r");
    if(!f){fprintf(stderr,"Search context missing: %s. Run make visual_search to regenerate the trace and matching context.\n",path);return false;}
    char line[1024],cells[65];uint64_t expected=0;bool ok=true,version=false;unsigned boards=0,pvs=0,stats_mask=0;
    while(fgets(line,sizeof(line),f)){
        int a,b,c,d,e;
        if(!strcmp(line,"LAB_SEARCH_CONTEXT 2\n"))version=true;
        else if(sscanf(line,"fingerprint %" SCNx64,&expected)==1)continue;
        else if(sscanf(line,"nodes %d",&a)==1)context.records=a;
        else if(sscanf(line,"root_side %d",&a)==1)context.base.root_side=a;
        else if(!strncmp(line,"white ",6)){line[strcspn(line,"\r\n")]=0;snprintf(context.base.bot_white,64,"%.63s",line+6);}
        else if(!strncmp(line,"black ",6)){line[strcspn(line,"\r\n")]=0;snprintf(context.base.bot_black,64,"%.63s",line+6);}
        else if(sscanf(line,"board %d %64s",&a,cells)==2){
            if(a<0||a>8||!read_cells(context.base.pv_board[a],cells))ok=false;else boards|=1U<<a;
        }
        else if(sscanf(line,"iteration %d %d %d %d %d",&a,&b,&c,&d,&e)==5){
            if(a<1||a>8||c<0||d<0||e<0)ok=false;
            else {context.facts[a].score=b;context.facts[a].candidates=c;context.facts[a].visited=d;context.facts[a].skipped=e;if(a>context.iterations)context.iterations=a;}
        }
        else if(!strncmp(line,"stats ",6)){
            LabSearchStats v={0};
            int parsed=sscanf(line,"stats %d %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
                " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
                " %" SCNu64 " %" SCNu64 " %lf %lf %lf %lf %lf %d %d %d %d %d",
                &a,&v.nodes_visited,&v.nodes_pruned,&v.leaves_visited,&v.estimated_leaves_pruned,
                &v.tt_nodes,&v.tt_hits,&v.tt_hints,&v.tt_updates,&v.tt_evictions,&v.table_count,&v.table_bytes,
                &v.seconds,&v.iteration_seconds,&v.last_iteration_seconds,&v.budget_seconds,&v.overrun_seconds,
                &v.time_ms,&v.current_depth,&v.completed_depth,&v.budget_active,&v.available);
            if(parsed!=22||a<1||a>8||(stats_mask&(1u<<(a-1))))ok=false;
            else{context.facts[a].stats=v;stats_mask|=1u<<(a-1);}
        }
        else if(sscanf(line,"pv %d %d %d %64s",&a,&b,&c,cells)==4){
            if(a<1||a>8||b<0||b>63||c<0||c>63||strlen(cells)>19)ok=false;
            else {context.pv_from[a-1]=b;context.pv_to[a-1]=c;snprintf(context.base.pv_san[a-1],20,"%.19s",cells);pvs|=1U<<(a-1);}
        }
        else if(sscanf(line,"root_moves %d",&a)==1)context.base.root_moves=a;
        else if(sscanf(line,"pv_length %d",&a)==1)context.base.pv_length=a;
        else ok=false;
    }
    ok=ok&&!ferror(f);fclose(f);
    if(!ok||!version||context.base.pv_length!=8||boards!=511||pvs!=255||context.iterations!=8||stats_mask!=255||!expected||fingerprint(trace_path)!=expected){
        fprintf(stderr,"Search context is incomplete or does not match %s. Regenerate the sidecar.\n",trace_path);return false;
    }
    memcpy(context.base.root_board,context.base.pv_board[0],64);
    memcpy(context.base.final_board,context.base.pv_board[1],64);
    context.base.move_from=context.pv_from[0];context.base.move_to=context.pv_to[0];
    context.loaded=true;
    printf("Search context: %d legal PV moves, %d root moves, checked trace fingerprint %016" PRIx64 ".\n",context.base.pv_length,context.base.root_moves,expected);
    if(!search_context_validate()){context.loaded=false;return false;}
    return true;
}
int search_context_iteration(double t){
    if(live_mode){int depth=1+(int)floor(fmax(0,t)/4.0);if(depth>10)depth=10;return depth>(int)live.completed_depth?(int)live.completed_depth:depth;}
    int count=context.iterations?context.iterations:8;
    int depth=1+(int)floor(fmax(0,t)*count/2.0);
    return depth>count?count:depth;
}
void search_context_fill(LabSnapshot *s,double tree_time,double focus_ply){
    if(!s||!context.loaded)return;
    const LabSnapshot *b=&context.base;
    s->search_max_depth=8;s->tree_duration=15;
    memcpy(s->root_board,b->root_board,64);memcpy(s->final_board,b->final_board,64);
    memcpy(s->pv_board,b->pv_board,sizeof(s->pv_board));memcpy(s->pv_san,b->pv_san,sizeof(s->pv_san));
    memcpy(s->bot_white,b->bot_white,64);memcpy(s->bot_black,b->bot_black,64);
    s->root_side=b->root_side;s->move_from=b->move_from;s->move_to=b->move_to;s->root_moves=b->root_moves;s->pv_length=b->pv_length;
    int ply=(int)floor(fmax(0,focus_ply));if(ply>s->pv_length)ply=s->pv_length;
    s->current_ply=ply;s->iteration=search_context_iteration(tree_time);
    SearchFacts facts=context.facts[s->iteration];s->score_cp=facts.score;s->candidates=facts.candidates;s->visited=facts.visited;s->cutoffs=facts.skipped;s->stats=facts.stats;
    if(s->phase==LAB_PHASE_SCAN)memcpy(s->board,s->final_board,64);
    else memcpy(s->board,s->pv_board[ply],64);
}
void search_context_fill_live(LabSnapshot*s,double tree_time,double focus_ply,int pv_iteration){
    if(!s)return;
    s->live_game=1;s->game_turn=(int)live.turn+1;s->search_max_depth=live.maximum_depth?live.maximum_depth:10;s->tree_duration=40;
    s->root_side=0;
    memcpy(s->root_board,live.root_board,64);memcpy(s->final_board,live.final_board,64);
    memcpy(s->bot_white,live.bot_white,64);memcpy(s->bot_black,live.bot_black,64);
    snprintf(s->own_move_san,20,"%.19s",live.own_san);
    bool reply=live.reply_from>=0&&live.reply_to>=0;
    s->move_from=reply?live.reply_from:live.own_from;s->move_to=reply?live.reply_to:live.own_to;
    snprintf(s->detected_san,20,"%.19s",reply?live.reply_san:live.own_san);
    s->iteration=search_context_iteration(tree_time);
    const LabLiveIteration*f=s->iteration>0?&live.iteration[s->iteration]:NULL;
    s->score_cp=s->candidates=s->visited=s->cutoffs=s->root_moves=0;s->stats=(LabSearchStats){0};
    if(f&&f->available){s->score_cp=f->score_cp;s->candidates=f->candidates;s->visited=f->visited;s->cutoffs=f->skipped;s->stats=f->stats;s->root_moves=f->root_moves;}
    if(pv_iteration<1||pv_iteration>(int)live.completed_depth||!live.iteration[pv_iteration].available)pv_iteration=s->iteration;
    const LabLiveIteration*p=pv_iteration>0?&live.iteration[pv_iteration]:NULL;
    if(p&&p->available){
        s->pv_length=p->pv_length<0?0:p->pv_length>10?10:p->pv_length;memcpy(s->pv_board,p->pv_board,sizeof(s->pv_board));memcpy(s->pv_san,p->pv_san,sizeof(s->pv_san));
    }else{memset(s->pv_board,0,sizeof(s->pv_board));memset(s->pv_san,0,sizeof(s->pv_san));memcpy(s->pv_board[0],live.root_board,64);s->pv_length=0;}
    int ply=(int)floor(fmax(0,focus_ply));if(ply>s->pv_length)ply=s->pv_length;s->current_ply=ply;
    memcpy(s->board,s->phase>=LAB_PHASE_SCAN?s->final_board:s->pv_board[ply],64);
    const char*status=live.phase==LAB_LIVE_ERROR?live.error:live.phase==LAB_LIVE_TERMINAL?live.result_text:live.phase==LAB_LIVE_OPPONENT?"Stockfish is thinking":live.phase==LAB_LIVE_READY?"Turn complete":live.search_finished?"Search complete":"Search running";
    snprintf(s->live_status,sizeof(s->live_status),"%.159s",status);
}
bool search_context_validate(void){
    if(!context.loaded)return false;
    bool good=context.base.root_side==0||context.base.root_side==1;
    int previous=0;
    for(int i=1;i<=context.iterations;i++){
        SearchFacts f=context.facts[i];
        if(f.candidates<previous||f.visited+f.skipped!=f.candidates)good=false;
        LabSearchStats v=f.stats;
        if(v.available!=1||v.current_depth!=i||v.completed_depth!=i||v.time_ms<0||
           v.budget_active<0||v.budget_active>1||v.leaves_visited>v.nodes_visited||
           v.tt_nodes>v.table_count||v.table_count==0||v.table_bytes<v.table_count)good=false;
        double times[]={v.seconds,v.iteration_seconds,v.last_iteration_seconds,v.budget_seconds,v.overrun_seconds};
        for(unsigned j=0;j<sizeof(times)/sizeof(*times);j++)if(!isfinite(times[j])||times[j]<0)good=false;
        if(v.seconds+1e-8<v.iteration_seconds||v.iteration_seconds+1e-8<v.last_iteration_seconds)good=false;
        if(!v.budget_active&&(v.budget_seconds!=0||v.overrun_seconds!=0))good=false;
        if(i>1){
            LabSearchStats p=context.facts[i-1].stats;
            uint64_t now[]={v.nodes_visited,v.nodes_pruned,v.leaves_visited,v.estimated_leaves_pruned,v.tt_nodes,v.tt_hits,v.tt_hints,v.tt_updates,v.tt_evictions};
            uint64_t before[]={p.nodes_visited,p.nodes_pruned,p.leaves_visited,p.estimated_leaves_pruned,p.tt_nodes,p.tt_hits,p.tt_hints,p.tt_updates,p.tt_evictions};
            for(unsigned j=0;j<sizeof(now)/sizeof(*now);j++)if(now[j]<before[j])good=false;
            if(v.seconds<p.seconds||v.table_count!=p.table_count||v.table_bytes!=p.table_bytes)good=false;
        }
        previous=f.candidates;
    }
    if(previous!=context.records)good=false;
    for(int i=0;i<=context.base.pv_length;i++){
        int white=0,black=0;
        for(int square=0;square<64;square++){white+=context.base.pv_board[i][square]=='K';black+=context.base.pv_board[i][square]=='k';}
        if(white!=1||black!=1)good=false;
        if(i){int from=context.pv_from[i-1],to=context.pv_to[i-1];
            char moved=context.base.pv_board[i-1][from];
            if(moved==' '||context.base.pv_board[i][from]!=' '||context.base.pv_board[i][to]==' ')good=false;
        }
    }
    if(memcmp(context.base.final_board,context.base.pv_board[1],64))good=false;
    printf("%s search context: %d records, eight legal PV states, final scan is root + %s.\n",good?"Validated":"Invalid",context.records,context.base.pv_san[0]);
    return good;
}

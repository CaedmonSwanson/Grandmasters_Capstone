/* Headless check of the search tree inspector's chess side (inspect_position.c), inspect lane.
 *     build/visual_inspect_check [SESSION [TURN]] [--recorded TRACE]
 * SESSION: a saved live session (the presentation's own loader, live_view.c, reads the turn);
 * TRACE: the recorded fixture (default visual_lab/assets/search_trace.tsv, always checked).
 * For an even sample of the recorded nodes (and every node of every best line):
 *   - the node's path replays with the engine (SAN matched among the legal moves) to its ply;
 *   - the explanation's kind matches the record (status, flags, ply);
 *   - pruned moves: the main search's are explained by a cutoff rebuilt from the recorded
 *     window, quiescence's by the SEE filter or a cutoff; the shares are printed.
 * Exit 1 on a replay failure or an explanation that contradicts the record. No window. */
#include "../live_view.c"
#include "../inspect_position.h"
#include "../../../tree_view/trace.h"
#include <time.h>
#include <sys/stat.h>

float lab_quality(const char *name,float original){(void)name;return original;}

static double now_s(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec*1e-9;}
static void link_children(Trace *t){
    for(int id=t->count;id>=1;id--){
        Node *n=&t->nodes[id];n->size++;
        if(n->parent){Node *p=&t->nodes[n->parent];p->size+=n->size;n->next=p->first;p->first=id;}
    }
}
static bool load_recorded(const char *path,Trace *t){
    FILE *f=fopen(path,"r");if(!f)return false;
    memset(t,0,sizeof(*t));int capacity=1<<20;t->nodes=calloc((size_t)capacity+1,sizeof(Node));
    char line[4096];
    while(t->nodes&&fgets(line,sizeof(line),f)){
        if(line[0]=='#')continue;
        line[strcspn(line,"\r\n")]=0;int v[8];Node n={0};
        if(!parse_row(line,v,n.san))continue;
        if(v[0]!=t->count+1)break;
        if(v[0]>capacity){capacity*=2;Node *g=realloc(t->nodes,((size_t)capacity+1)*sizeof(Node));if(!g)break;t->nodes=g;}
        n.parent=v[1];n.ply=v[2];n.iteration=v[3];n.status=v[4];n.flags=v[5];n.score=v[6];n.best=v[7];
        t->nodes[++t->count]=n;
        if(n.ply>t->max_ply)t->max_ply=n.ply;if(n.iteration>t->iterations)t->iterations=n.iteration;
        if(!n.parent)t->roots[n.iteration]=t->count;
    }
    fclose(f);t->deepest=t->iterations;link_children(t);return t->count>0;
}
typedef struct { long nodes,replayed,fails,kinds[16],pruned_main,main_window,main_unexplained,pruned_q,q_see,q_cut,q_unexplained,eval_views,contradictions; double ms,worst_ms; } Stats;
static void check_node(const Trace *t,int id,Stats *s,bool verbose){
    LabInspect info;double a=now_s();bool ok=lab_inspect_explain(t,id,&info);double ms=(now_s()-a)*1e3;
    s->ms+=ms;if(ms>s->worst_ms)s->worst_ms=ms;s->nodes++;
    if(!ok){s->fails++;printf("  explain failed for node %d\n",id);return;}
    int depth=lab_inspect_replay_depth(t,id);
    if(depth==t->nodes[id].ply)s->replayed++;
    else{s->fails++;if(s->fails<10)printf("  node %d (%s, ply %d): replay stopped at ply %d\n",id,t->nodes[id].san,t->nodes[id].ply,depth);}
    if(info.kind>=0&&info.kind<16)s->kinds[info.kind]++;
    const Node *n=&t->nodes[id];
    bool contradiction=(n->status==TREE_PRUNED)!=(info.kind==LAB_INSPECT_PRUNED)||(info.kind==LAB_INSPECT_TT&&!(n->flags&TREE_TT))||
                       (info.kind==LAB_INSPECT_QUIESCENCE&&!(n->flags&TREE_QS))||(info.kind==LAB_INSPECT_LEAF&&n->ply!=n->iteration);
    if(contradiction){s->contradictions++;if(s->contradictions<10)printf("  node %d: kind %d contradicts status %d flags %d ply %d\n",id,info.kind,n->status,n->flags,n->ply);}
    if(info.eval_view)s->eval_views++;
    if(info.kind==LAB_INSPECT_PRUNED){
        bool all_text=false,approximate=false;
        for(int i=0;i<LAB_INSPECT_LINES;i++){if(strstr(info.lines[i],"comes from"))all_text=true;if(strstr(info.lines[i],"Approximate"))approximate=true;}
        if(approximate){s->contradictions++;if(s->contradictions<10)printf("  node %d: the rebuilt cutoff is not the last searched sibling\n",id);}
        if(n->flags&TREE_QS){
            s->pruned_q++;
            if(strstr(info.headline,"SEE"))s->q_see++;else if(strstr(info.headline,"cutoff after"))s->q_cut++;else s->q_unexplained++;
        }else{
            s->pruned_main++;
            if(all_text)s->main_window++;else s->main_unexplained++;
        }
    }
    if(verbose){
        printf("\n  #%d %s (ply %d, depth %d, status %d, flags %d, score %d) depths 0x%x\n  path: %s\n  %s\n",id,info.san,info.ply,info.depth,info.status,info.flags,info.score,info.depths_mask,info.path,info.headline);
        for(int i=0;i<LAB_INSPECT_LINES&&info.lines[i][0];i++)printf("    %s\n",info.lines[i]);
    }
}
static void report(const char *name,const Stats *s){
    printf("%s: %ld nodes explained (%.3f ms mean, %.3f ms worst), %ld replayed to their ply, %ld failures, %ld contradictions\n",
           name,s->nodes,s->nodes?s->ms/s->nodes:0,s->worst_ms,s->replayed,s->fails,s->contradictions);
    printf("  kinds: root %ld searched %ld pruned %ld tt %ld leaf %ld quiescence %ld unknown %ld terminal %ld aborted %ld; eval views %ld\n",
           s->kinds[LAB_INSPECT_ROOT],s->kinds[LAB_INSPECT_SEARCHED],s->kinds[LAB_INSPECT_PRUNED],s->kinds[LAB_INSPECT_TT],s->kinds[LAB_INSPECT_LEAF],
           s->kinds[LAB_INSPECT_QUIESCENCE],s->kinds[LAB_INSPECT_UNKNOWN],s->kinds[LAB_INSPECT_TERMINAL],s->kinds[LAB_INSPECT_ABORTED],s->eval_views);
    printf("  pruned in the main search: %ld, cutoff rebuilt from the recorded window: %ld (%.2f%%), only the refuting sibling: %ld\n",
           s->pruned_main,s->main_window,s->pruned_main?100.0*s->main_window/s->pruned_main:0,s->main_unexplained);
    printf("  pruned in quiescence: %ld, SEE filter: %ld (%.2f%%), cutoff: %ld (%.2f%%), not explained: %ld\n",
           s->pruned_q,s->q_see,s->pruned_q?100.0*s->q_see/s->pruned_q:0,s->q_cut,s->pruned_q?100.0*s->q_cut/s->pruned_q:0,s->q_unexplained);
}
static void sample(const Trace *t,int stride,Stats *s){
    for(int id=1;id<=t->count;id+=stride)check_node(t,id,s,false);
    for(int d=1;d<=t->deepest;d++)for(int id=t->roots[d];id>0&&id<=t->count;id=t->nodes[id].best)check_node(t,id,s,false);
}
/* A few of each kind, printed in full. */
static void show_examples(const Trace *t,Stats *s){
    int want[]={LAB_INSPECT_PRUNED,LAB_INSPECT_PRUNED,LAB_INSPECT_LEAF,LAB_INSPECT_TT,LAB_INSPECT_SEARCHED,LAB_INSPECT_UNKNOWN};
    bool q_pruned=false,main_pruned=false;
    for(unsigned k=0;k<sizeof(want)/sizeof(*want);k++){
        for(int id=t->count/3+(int)k*7919;id<=t->count;id+=97){
            const Node *n=&t->nodes[id];
            bool match=want[k]==LAB_INSPECT_PRUNED?n->status==TREE_PRUNED&&(k==0?!(n->flags&TREE_QS):(n->flags&TREE_QS)):
                       want[k]==LAB_INSPECT_LEAF?n->status==TREE_DONE&&n->ply==n->iteration&&!(n->flags&TREE_TT):
                       want[k]==LAB_INSPECT_TT?n->status==TREE_DONE&&(n->flags&TREE_TT):
                       want[k]==LAB_INSPECT_SEARCHED?n->status==TREE_DONE&&n->ply<n->iteration&&n->first&&!(n->flags&(TREE_TT|TREE_QS)):
                       n->status==TREE_WAITING;
            if(!match)continue;
            if(want[k]==LAB_INSPECT_PRUNED){if(k==0)main_pruned=true;else q_pruned=true;}
            check_node(t,id,s,true);break;
        }
    }
    (void)q_pruned;(void)main_pruned;
}
/* ---- the live root after several turns: the game's history, not just its board ---------------
 * Scenario A: both kings walk out and back (e1e2 ... e2e1): kings and rooks stand at home but
 * castling is lost; O-O at the root must not replay. Scenario B: Black's last reply is d7d5
 * beside White's e5 pawn: exd6 (en passant) must replay. Turn moves come partly from turn files
 * (the session folder, as for turns this program did not see) and partly from the states the
 * presentation saw (lab_inspect_note_live). Without the history (a new session) the root is
 * rebuilt from the board: castling is then inferred (O-O replays, wrongly) and en passant lost. */
#include "../../../bot_fight/rules.h"
static void cells_of(const chess_state_t *s,char out[64]){
    for(int i=0;i<64;i++){int piece=s->board[i]&7;char c=piece?" PNBRQK"[piece]:' ';if(piece&&(s->board[i]&8))c+=(char)('a'-'A');out[i]=c;}
}
static int replay_child(const char *san,const char root_board[64],unsigned turn){
    static Node nodes[4];memset(nodes,0,sizeof(nodes));
    nodes[1]=(Node){.parent=0,.ply=0,.iteration=1,.status=TREE_DONE,.score=0,.first=2,.size=2};snprintf(nodes[1].san,20,"ROOT");
    nodes[2]=(Node){.parent=1,.ply=1,.iteration=1,.status=TREE_DONE,.score=0,.size=1};snprintf(nodes[2].san,20,"%s",san);
    Trace t={.nodes=nodes,.count=2,.max_ply=1,.iterations=1,.deepest=1};t.roots[1]=1;
    lab_inspect_root_live(turn,root_board);
    LabInspect info;lab_inspect_explain(&t,1,&info);
    int depth=lab_inspect_replay_depth(&t,2);
    return depth*2+info.exact_root; /* bit 0: exact root; bit 1: the child replayed */
}
static bool history_case(const char *name,const char *const moves[][2],int turns,int from_files,const char *san,bool legal){
    char session[64];snprintf(session,sizeof(session),"/tmp/ece453-live-inspecttestXXXXXX");if(!mkdtemp(session))return false;
    FightBoard board;fight_board_init(&board);bool ok=true;
    for(int t=0;t<turns;t++){
        LabLiveState s={.magic=LAB_LIVE_MAGIC,.version=LAB_LIVE_VERSION,.bytes=sizeof(LabLiveState),.turn=(uint32_t)t,.phase=LAB_LIVE_SEARCHING,.maximum_depth=10,
                        .own_from=-1,.own_to=-1,.reply_from=-1,.reply_to=-1};
        cells_of(&board.state,s.root_board);
        chess_move_t m;ok&=fight_parse_move(&board.state,moves[t][0],&m)&&fight_board_play(&board,m);cells_of(&board.state,s.after_our_board);
        ok&=fight_parse_move(&board.state,moves[t][1],&m)&&fight_board_play(&board,m);cells_of(&board.state,s.final_board);
        snprintf(s.own_uci,6,"%s",moves[t][0]);snprintf(s.reply_uci,6,"%s",moves[t][1]);
        if(t<from_files){char dir[128];snprintf(dir,sizeof(dir),"%s/turn-%06d",session,t);mkdir(dir,0700);ok&=lab_live_write_turn(session,&s);}
        else{s.phase=LAB_LIVE_READY;lab_inspect_note_live(session,&s);}
    }
    char root_board[64];cells_of(&board.state,root_board);
    if(!from_files||from_files==turns){LabLiveState s={.magic=LAB_LIVE_MAGIC,.turn=(uint32_t)turns};lab_inspect_note_live(session,&s);} /* this session */
    int exact=replay_child(san,root_board,(unsigned)turns);
    LabLiveState other={.magic=LAB_LIVE_MAGIC,.turn=(uint32_t)turns};lab_inspect_note_live("/tmp/ece453-live-inspecttest-none",&other); /* history forgotten */
    int approximate=replay_child(san,root_board,(unsigned)turns);
    bool pass=ok&&(exact&1)&&((exact>>1)==(legal?1:0))&&!(approximate&1);
    printf("history %s: root %s, %s %s; without the history: root %s, %s %s -> %s\n",name,(exact&1)?"exact":"INFERRED",san,(exact>>1)?"replays":"does not replay",
           (approximate&1)?"exact?":"inferred",san,(approximate>>1)?"replays":"does not replay",pass?"ok":"WRONG");
    char cmd[200];snprintf(cmd,sizeof(cmd),"%s/turn-000000",session);
    for(int t=0;t<from_files;t++){char path[200];snprintf(path,sizeof(path),"%s/turn-%06d/state.bin",session,t);unlink(path);snprintf(path,sizeof(path),"%s/turn-%06d",session,t);rmdir(path);}
    rmdir(session);(void)cmd;
    return pass;
}
static bool test_history(void){
    lab_inspect_engine_init(); /* the games below are played with chess.c too: the same Zobrist keys */
    static const char *const castle[][2]={{"e2e4","e7e5"},{"e1e2","e8e7"},{"e2e1","e7e8"},{"g1f3","b8c6"},{"f1c4","g8f6"}};
    static const char *const passant[][2]={{"e2e4","a7a6"},{"e4e5","d7d5"}};
    bool ok=history_case("castling lost (3 turns from files, 2 seen)",castle,5,3,"O-O",false);
    ok&=history_case("en passant (2 turns seen)",passant,2,0,"exd6",true);
    return ok;
}
int main(int argc,char **argv){
    const char *session=NULL,*recorded="visual_lab/assets/search_trace.tsv";unsigned turn=0;bool examples=false;
    for(int i=1;i<argc;i++){
        if(!strcmp(argv[i],"--recorded")&&i+1<argc)recorded=argv[++i];
        else if(!strcmp(argv[i],"--examples"))examples=true;
        else if(!session)session=argv[i];
        else turn=(unsigned)atoi(argv[i]);
    }
    bool bad=!test_history();
    /* The recorded fixture: its root from the trace's opening moves. */
    Trace rec;
    if(load_recorded(recorded,&rec)&&lab_inspect_root_recorded(recorded)){
        Stats s={0};double a=now_s();sample(&rec,37,&s);
        if(examples)show_examples(&rec,&s);
        printf("(%.1f s)\n",now_s()-a);report("recorded fixture",&s);
        bad|=s.fails>0||s.contradictions>0;
        free(rec.nodes);
    }else{printf("recorded fixture %s not checked (missing)\n",recorded);}
    if(session){
        LabLiveState state;
        if(!lab_live_read_turn(session,turn,&state)){fprintf(stderr,"cannot read turn %u of %s\n",turn,session);return 1;}
        Trace t={0};char error[256];
        if(!load_trace(session,&state,&t,error,sizeof(error),0,false)){fprintf(stderr,"%s\n",error);return 1;}
        lab_inspect_note_live(session,&state);lab_inspect_root_live(turn,state.root_board);
        Stats s={0};double a=now_s();int stride=t.count>400000?t.count/400000:1;
        sample(&t,stride,&s);
        if(examples)show_examples(&t,&s);
        printf("(%.1f s)\n",now_s()-a);report("live session",&s);
        bad|=s.fails>0||s.contradictions>0;
        free(t.nodes);
    }
    printf("%s\n",bad?"FAIL":"PASS");
    return bad?1:0;
}

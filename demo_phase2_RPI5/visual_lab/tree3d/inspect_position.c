/* The search tree inspector's chess side (inspect lane; see inspect_position.h).
 * Links chess.c, bot_fight/rules.c, search.c and piece_tables.c, read only. */
#define _POSIX_C_SOURCE 200809L
#include "../../chess.h"
#define LAB_INSPECT_ENGINE   /* the engine helpers at the end of this file (bot_cuts.c uses them) */
#include "inspect_position.h"
#include "../../search.h"
#include "../../piece_tables.h"
#include "../../bot_fight/rules.h"
#include "../../tree_view/trace.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* search.c (linked, never edited) exports it without a header declaration. */
int Static_Exchange_Eval(uint8_t side,uint8_t board[64],uint8_t target_square,uint8_t king_sq[2]);
/* search.c's piece values (static there): SEE_Quiesce's capture filter compares these. */
static const int see_value[7]={0,100,300,300,500,900,0};
static const char *const piece_name[7]={"","pawn","knight","bishop","rook","queen","king"};

/* ---- engine set-up --------------------------------------------------------------------- */
static void engine_ready(void){
    static bool ready;
    if(ready)return;
    zobrist_init();      /* once: it draws its keys from a running generator */
    init_piece_tables(); /* piece_table_eval's tables, as the bots initialise them */
    ready=true;
}
void lab_inspect_engine_init(void){engine_ready();}
static void board_cells(const chess_state_t *s,char out[64]){
    for(int i=0;i<64;i++){int piece=s->board[i]&7;char c=piece?" PNBRQK"[piece]:' ';if(piece&&(s->board[i]&8))c+=(char)('a'-'A');out[i]=c;}
}
static bool in_check(chess_state_t *s){chess_move_t unused={0};return under_attack(s,s->king_sq[s->turn],unused,false);}
/* A position from board cells alone (the fallback root): castling rights from kings and rooks
 * on their home squares, no en passant, no repetition history. */
static bool state_from_cells(const char cells[64],int side,chess_state_t *s){
    memset(s,0,sizeof(*s));int kings[2]={0,0};
    for(int sq=0;sq<64;sq++){
        char c=cells[sq];if(c==' '||!c)continue;
        const char *types=" PNBRQK",*found=strchr(types,toupper((unsigned char)c));
        if(!found||found==types)return false;
        int type=(int)(found-types),color=islower((unsigned char)c)?BLACK:WHITE;
        s->board[sq]=(uint8_t)(type|(color<<3));
        s->piece_bitmask[type-1]|=UINT64_C(1)<<sq;s->color_bitmask[color]|=UINT64_C(1)<<sq;
        if(type==KING){s->king_sq[color]=(uint8_t)sq;kings[color]++;}
    }
    if(kings[0]!=1||kings[1]!=1)return false;
    s->turn=(uint8_t)(side?BLACK:WHITE);
    const uint8_t wk=KING,wr=ROOK,bk=KING|8,br=ROOK|8;
    if(s->board[4]==wk&&s->board[7]==wr)s->castling_rights|=1;
    if(s->board[4]==wk&&s->board[0]==wr)s->castling_rights|=2;
    if(s->board[60]==bk&&s->board[63]==br)s->castling_rights|=4;
    if(s->board[60]==bk&&s->board[56]==br)s->castling_rights|=8;
    return true;
}

/* ---- the game's moves (live) ---------------------------------------------------------------- */
#define GAME_TURNS 512
static struct {
    char session[256];
    char own[GAME_TURNS][6],reply[GAME_TURNS][6];
    unsigned char have[GAME_TURNS];
    unsigned version,epoch; /* moves learnt; sessions seen (a new one forgets the moves) */
} game;
static void game_store(unsigned turn,const LabLiveState *s){
    if(turn>=GAME_TURNS||game.have[turn])return;
    memcpy(game.own[turn],s->own_uci,5);game.own[turn][5]=0;
    memcpy(game.reply[turn],s->reply_uci,5);game.reply[turn][5]=0;
    game.have[turn]=1;game.version++;
}
void lab_inspect_note_live(const char *session,const LabLiveState *state){
    if(!session||!*session||!state||state->magic!=LAB_LIVE_MAGIC)return;
    if(strncmp(game.session,session,sizeof(game.session)-1)){
        unsigned epoch=game.epoch+1;memset(&game,0,sizeof(game));game.epoch=epoch;snprintf(game.session,sizeof(game.session),"%s",session);
    }
    /* A turn's moves are final once Stockfish replied (or White's move ended the game). */
    if(state->own_uci[0]&&(state->reply_uci[0]||state->phase==LAB_LIVE_TERMINAL))game_store(state->turn,state);
}

/* ---- the root ------------------------------------------------------------------------------- */
static struct {
    bool valid,exact,recorded;
    unsigned turn,version,epoch;char cells[64];
    chess_state_t state;
} root;
static bool live_history(unsigned turn,const char cells[64],chess_state_t *out){
    static FightBoard board;fight_board_init(&board);
    for(unsigned t=0;t<turn;t++){
        if(t>=GAME_TURNS)return false;
        if(!game.have[t]){ /* not seen by this program: the session's turn file, while it exists */
            LabLiveState s;
            if(!game.session[0]||!lab_live_read_turn(game.session,t,&s)||s.turn!=t||!s.own_uci[0])return false;
            game_store(t,&s);if(!game.have[t])return false;
        }
        chess_move_t move;
        if(!fight_parse_move(&board.state,game.own[t],&move)||!fight_board_play(&board,move))return false;
        if(!game.reply[t][0])return false; /* the game ended at that turn: there is no later root */
        if(!fight_parse_move(&board.state,game.reply[t],&move)||!fight_board_play(&board,move))return false;
    }
    char replayed[64];board_cells(&board.state,replayed);
    if(memcmp(replayed,cells,64))return false;
    *out=board.state;return true;
}
void lab_inspect_root_live(unsigned turn,const char root_board[64]){
    engine_ready();
    if(root.valid&&!root.recorded&&root.epoch==game.epoch&&root.turn==turn&&!memcmp(root.cells,root_board,64)&&(root.exact||root.version==game.version))return;
    root.recorded=false;root.turn=turn;root.version=game.version;root.epoch=game.epoch;memcpy(root.cells,root_board,64);
    root.exact=live_history(turn,root_board,&root.state);
    root.valid=root.exact||state_from_cells(root_board,0,&root.state); /* the live root: White to move */
}
bool lab_inspect_root_recorded(const char *trace_path){
    engine_ready();
    memset(&root,0,sizeof(root));root.recorded=true;
    char cells[65]={0},line[8192];int side=0;bool have_cells=false;
    char path[2048];snprintf(path,sizeof(path),"%s.context.tsv",trace_path);
    FILE *f=fopen(path,"r");
    if(f){
        while(fgets(line,sizeof(line),f)){
            int a;char text[80];
            if(sscanf(line,"root_side %d",&a)==1)side=a;
            else if(sscanf(line,"board 0 %64s",text)==1&&strlen(text)==64){for(int i=0;i<64;i++)cells[i]=text[i]=='.'?' ':text[i];have_cells=true;}
        }
        fclose(f);
    }
    if(!have_cells)return false;
    memcpy(root.cells,cells,64);
    static FightBoard board;bool replayed=false;
    f=fopen(trace_path,"r");
    if(f){
        while(fgets(line,sizeof(line),f)&&line[0]=='#'){
            if(strncmp(line,"# opening ",10))continue;
            line[strcspn(line,"\r\n")]=0;
            if(fight_opening_play(&board,line+10)){char got[64];board_cells(&board.state,got);replayed=!memcmp(got,cells,64)&&board.state.turn==side;}
            break;
        }
        fclose(f);
    }
    root.exact=replayed;
    if(replayed)root.state=board.state;
    root.valid=replayed||state_from_cells(cells,side,&root.state);
    printf("Inspect: recorded root %s\n",replayed?"replayed from the trace's opening moves":"built from the board (castling inferred, no en passant)");
    return root.valid;
}

/* ---- moves by their recorded SAN -------------------------------------------------------------- */
/* tree_view/trace.c's notation (no check marks), disambiguated among `moves`. */
static void san_text(const chess_state_t *s,chess_move_t m,const chess_move_list_t *moves,char text[16]){
    if(m.type==16||m.type==17){snprintf(text,16,"%s",m.type==16?"O-O":"O-O-O");return;}
    int piece=s->board[m.from]&7,at=0;bool capture=s->board[m.to]!=EMPTY||m.type==32;
    if(piece!=PAWN)text[at++]=" PNBRQK"[piece];
    bool ambiguous=false,file_same=false,rank_same=false;
    if(piece!=PAWN)for(int i=0;i<moves->count;i++){
        chess_move_t o=moves->moves[i];
        if(o.to!=m.to||o.from==m.from||(s->board[o.from]&7)!=piece||o.type==16||o.type==17)continue;
        ambiguous=true;if(o.from%8==m.from%8)file_same=true;if(o.from/8==m.from/8)rank_same=true;
    }
    if((piece==PAWN&&capture)||(ambiguous&&(!file_same||rank_same)))text[at++]=(char)('a'+m.from%8);
    if(ambiguous&&file_same)text[at++]=(char)('1'+m.from/8);
    if(capture)text[at++]='x';
    text[at++]=(char)('a'+m.to%8);text[at++]=(char)('1'+m.to/8);
    if(m.type>=1&&m.type<=4){text[at++]='=';text[at++]=" NBRQ"[m.type];}
    text[at]=0;
}
/* The legal move whose text is san. Exact text first; else by its parts (piece, square,
 * promotion, hints), for a quiescence list disambiguated among its captures only. */
static bool find_move(chess_state_t *s,const char *san,chess_move_t *out){
    chess_move_list_t legal;generate_legal_moves(s,&legal);char text[16];
    for(int i=0;i<legal.count;i++){san_text(s,legal.moves[i],&legal,text);if(!strcmp(text,san)){*out=legal.moves[i];return true;}}
    if(!strcmp(san,"O-O")||!strcmp(san,"O-O-O"))return false;
    static const char pieces[]=" PNBRQK",promos[]=" NBRQ";
    int piece=PAWN,hint_file=-1,hint_rank=-1,promo=0;const char *p=san;
    if(*p&&strchr("NBRQK",*p)){piece=(int)(strchr(pieces,*p)-pieces);p++;}
    char squares[8];int n=0;
    for(;*p&&*p!='=';p++)if((*p>='a'&&*p<='h')||(*p>='1'&&*p<='8'))if(n<8)squares[n++]=*p;
    if(*p=='='&&p[1]){const char *k=strchr(promos,p[1]);promo=k&&k!=promos?(int)(k-promos):0;}
    if(n<2)return false;
    int to=(squares[n-2]-'a')+8*(squares[n-1]-'1');
    for(int i=0;i<n-2;i++){if(squares[i]>='a')hint_file=squares[i]-'a';else hint_rank=squares[i]-'1';}
    int found=0;
    for(int i=0;i<legal.count;i++){
        chess_move_t m=legal.moves[i];
        if(m.to!=to||(s->board[m.from]&7)!=piece||(m.type>=1&&m.type<=4?m.type:0)!=promo||m.type==16||m.type==17)continue;
        if(hint_file>=0&&m.from%8!=hint_file)continue;
        if(hint_rank>=0&&m.from/8!=hint_rank)continue;
        if(!found)*out=m;
        found++;
    }
    return found>0;
}

/* ---- text ----------------------------------------------------------------------------------- */
static void score_text(int cp,char out[24]){
    if(cp==TREE_NO_SCORE){snprintf(out,24,"no score");return;}
    if(cp>=32500||cp<=-32500){snprintf(out,24,"%s",cp>0?"+inf":"-inf");return;}
    if(cp>=31000||cp<=-31000){snprintf(out,24,"%s mates at ply %d",cp>0?"White":"Black",32000-abs(cp));return;}
    snprintf(out,24,"%+.2f",cp/100.0);
}
static const char *side_name(int side){return side?"Black":"White";}
typedef struct { LabInspect *out;int count; } Lines;
static void say(Lines *l,const char *format,...){
    if(l->count>=LAB_INSPECT_LINES)return;
    va_list args;va_start(args,format);vsnprintf(l->out->lines[l->count++],LAB_INSPECT_LINE_CHARS,format,args);va_end(args);
}
static int ordinal_suffix_index(int n){return (n%100>=11&&n%100<=13)?0:n%10==1?1:n%10==2?2:n%10==3?3:0;}
static const char *ordinal(int n,char out[16]){static const char *const suf[4]={"th","st","nd","rd"};snprintf(out,16,"%d%s",n,suf[ordinal_suffix_index(n)]);return out;}

/* ---- the explanation ------------------------------------------------------------------------- */
#define PATH_MAX_PLY 66
typedef struct {
    int path[PATH_MAX_PLY],length;           /* root .. node */
    int reached;                              /* nodes of the path whose position was replayed */
    int turn[PATH_MAX_PLY];bool check[PATH_MAX_PLY];int standpat[PATH_MAX_PLY];
    chess_move_t move[PATH_MAX_PLY];          /* move[k]: from path[k-1] to path[k] */
    /* the window each node of the path was searched with, and who set its bounds
     * (a sibling node id; -id: that node's stand pat; 0: the root's initial window) */
    int alpha[PATH_MAX_PLY],beta[PATH_MAX_PLY],alpha_from[PATH_MAX_PLY],beta_from[PATH_MAX_PLY];
    bool window_known[PATH_MAX_PLY];
} Walk;
static chess_state_t walk_state,parent_state; /* the node's position; its parent's (the last move undone) */
static bool child_is_quiescence(const Node *nodes,int child){return (nodes[child].flags&TREE_QS)!=0;}
/* Replays the path; the positions' facts per ply; walk_state ends at the deepest one reached. */
static void walk_replay(const Trace *t,Walk *w){
    walk_state=root.state;w->reached=0;
    for(int k=0;k<w->length;k++){
        w->turn[k]=walk_state.turn;w->check[k]=in_check(&walk_state);w->standpat[k]=piece_table_eval(&walk_state);
        w->reached=k+1;
        if(k+1==w->length)break;
        if(k+2==w->length)parent_state=walk_state;
        chess_move_t m;
        if(!find_move(&walk_state,t->nodes[w->path[k+1]].san,&m))break;
        w->move[k+1]=m;make_bot_move(&walk_state,m);
    }
}
/* The alpha-beta window of every node of the path, from the recorded scores of the siblings
 * searched before each move (search.c: the root loop and alpha_beta_minimax_TT_V2 raise alpha
 * (White) or lower beta (Black) with each child's value; SEE_Quiesce starts from its stand pat). */
static void walk_windows(const Trace *t,Walk *w){
    const Node *nodes=t->nodes;
    w->alpha[0]=-32500;w->beta[0]=32500;w->alpha_from[0]=w->beta_from[0]=0;w->window_known[0]=true;
    for(int k=0;k+1<w->length;k++){
        int a=w->alpha[k],b=w->beta[k],af=w->alpha_from[k],bf=w->beta_from[k];bool known=w->window_known[k]&&k<w->reached;
        int parent=w->path[k],child=w->path[k+1],side=k<w->reached?w->turn[k]:(w->turn[0]+k)%2;
        bool quiet=child_is_quiescence(nodes,child);int best=side==WHITE?-32500:32500;
        if(quiet&&k<w->reached&&!w->check[k]){
            best=w->standpat[k];
            if(side==WHITE){if(best>a){a=best;af=-parent;}}else if(best<b){b=best;bf=-parent;}
        }
        for(int s=nodes[parent].first;s&&s!=child;s=nodes[s].next){
            const Node *n=&nodes[s];
            if(n->status==TREE_PRUNED){if(!quiet)known=false;continue;} /* quiescence: an SEE rejection, never entered */
            if(n->status!=TREE_DONE||n->score==TREE_NO_SCORE){known=false;continue;}
            int v=n->score;
            if(side==WHITE){if(quiet){if(v>best)best=v;v=best;}if(v>a){a=v;af=s;}}
            else{if(quiet){if(v<best)best=v;v=best;}if(v<b){b=v;bf=s;}}
        }
        w->alpha[k+1]=a;w->beta[k+1]=b;w->alpha_from[k+1]=af;w->beta_from[k+1]=bf;w->window_known[k+1]=known;
    }
}
static int count_children(const Node *nodes,int id,int *searched,int *skipped){
    int n=0;*searched=*skipped=0;
    for(int c=nodes[id].first;c;c=nodes[c].next){n++;if(nodes[c].status==TREE_DONE)(*searched)++;else if(nodes[c].status==TREE_PRUNED)(*skipped)++;}
    return n;
}
/* Who set a bound, in words. */
static void bound_source(const Trace *t,const Walk *w,int from,char *out,size_t size){
    const Node *nodes=t->nodes;char sc[24];
    if(!from){snprintf(out,size,"the root's open window");return;}
    if(from<0){
        int id=-from,k=0;for(;k<w->length&&w->path[k]!=id;k++){}
        score_text(k<w->length?w->standpat[k]:0,sc);
        snprintf(out,size,"the stand pat (static evaluation, %s) at ply %d, %s to move",sc,nodes[id].ply,k<w->length?side_name(w->turn[k]):"?");
        return;
    }
    int k=0;for(;k<w->length&&w->path[k]!=nodes[from].parent;k++){}
    score_text(nodes[from].score,sc);
    snprintf(out,size,"%s's alternative %s at ply %d (searched earlier, %s)",k<w->length?side_name(w->turn[k]):"the other side",nodes[from].san,nodes[from].ply,sc);
}
typedef struct { bool applicable,rejected,gives_check;int victim,attacker,see,result_after; } SeeInfo;
/* SEE_Quiesce's filter for move m in position s (search.c, read only): a capture where a more
 * valuable piece takes a cheaper one, not by the king, not to the first or last rank, is
 * rejected when its static exchange loses more than a pawn, unless it gives check (or ends
 * the game by repetition). */
static SeeInfo see_info(chess_state_t *s,chess_move_t m){
    SeeInfo i={0};
    uint8_t victim=s->board[m.to],attacker=s->board[m.from];int rank=m.to>>3;bool check=in_check(s);
    i.victim=see_value[victim&7];i.attacker=see_value[attacker&7];
    i.applicable=!check&&m.type==0&&victim!=EMPTY&&(attacker&7)!=KING&&rank!=0&&rank!=7&&see_value[victim&7]<see_value[attacker&7];
    if(i.applicable){
        uint8_t scratch[64],kings[2];memcpy(scratch,s->board,64);memcpy(kings,s->king_sq,2);
        scratch[m.to]=scratch[m.from];scratch[m.from]=EMPTY;
        i.see=see_value[victim&7]-Static_Exchange_Eval((uint8_t)!s->turn,scratch,m.to,kings);
    }
    chess_move_undo_t undo=make_bot_move(s,m);i.result_after=s->game_result;i.gives_check=in_check(s);undo_bot_move(s,m,undo);
    i.rejected=i.applicable&&i.see< -100&&i.result_after==0&&!i.gives_check;
    return i;
}
static const char *square_name(int sq,char out[3]){out[0]=(char)('a'+sq%8);out[1]=(char)('1'+sq/8);out[2]=0;return out;}
/* depths whose own tree holds this move path */
static int depths_of(const Trace *t,const Walk *w){
    int mask=0;
    for(int d=1;d<=t->deepest&&d<31;d++){
        int id=t->roots[d];if(id<1||id>t->count)continue;
        for(int k=1;k<w->length&&id;k++){
            int c=t->nodes[id].first;
            while(c&&strcmp(t->nodes[c].san,t->nodes[w->path[k]].san))c=t->nodes[c].next;
            id=c;
        }
        if(id)mask|=1<<d;
    }
    return mask;
}
static void explain_pruned_main(const Trace *t,const Walk *w,Lines *l,LabInspect *out){
    const Node *nodes=t->nodes;int k=w->length-2,parent=w->path[k],id=w->path[k+1];
    int side=k<w->reached?w->turn[k]:(w->turn[0]+k)%2,a=w->alpha[k],b=w->beta[k];
    /* The parent's loop again: the first sibling whose value closes the window cut it off. */
    int cut=0,cut_index=0,index=0,last_done=0,last_done_index=0,total=0,skipped=0;
    for(int s=nodes[parent].first;s;s=nodes[s].next){
        total++;
        if(nodes[s].status==TREE_PRUNED){skipped++;continue;}
        if(s>id||nodes[s].status!=TREE_DONE)continue;
        index=total;last_done=s;last_done_index=index;
        if(!cut&&nodes[s].score!=TREE_NO_SCORE){
            int v=nodes[s].score;
            if(side==WHITE){if(v>a)a=v;}else if(v<b)b=v;
            if(b<=a){cut=s;cut_index=index;}
        }
    }
    char sc[24],bound[24],from[200],nth[16];
    int refuter=cut?cut:last_done,refuter_index=cut?cut_index:last_done_index;
    snprintf(out->headline,sizeof(out->headline),"%s: pruned, never searched (%s cutoff at its parent)",nodes[id].san,side==WHITE?"beta":"alpha");
    if(!refuter){say(l,"Never searched, and no earlier sibling was recorded as searched: the reason is not in the record.");return;}
    score_text(nodes[refuter].score,sc);
    say(l,"Never searched: the search of the position before this move stopped early, %s cutoff.",side==WHITE?"a beta":"an alpha");
    if(cut&&w->window_known[k]){
        score_text(side==WHITE?w->beta[k]:w->alpha[k],bound);
        say(l,"%s's earlier move %s (searched %s of %d) scored %s, %s %s = %s.",side_name(side),nodes[refuter].san,ordinal(refuter_index,nth),total,sc,
            side==WHITE?"at least":"at most",side==WHITE?"beta":"alpha",bound);
        bound_source(t,w,side==WHITE?w->beta_from[k]:w->alpha_from[k],from,sizeof(from));
        say(l,"%s = %s comes from %s.",side==WHITE?"beta":"alpha",bound,from);
        say(l,"%s already had that, so it never lets the game reach this position.",side_name(!side));
    }else{
        say(l,"%s's earlier move %s (searched %s of %d) scored %s and ended the search there%s.",side_name(side),nodes[refuter].san,
            ordinal(refuter_index,nth),total,sc,(nodes[refuter].flags&(side==WHITE?TREE_LOWER:TREE_UPPER))?(side==WHITE?" (a fail high: a lower bound)":" (a fail low: an upper bound)"):"");
        say(l,"The window it closed is not fully in the record (a sibling on the path was not recorded with a score).");
    }
    say(l,"%d of the %d moves there were skipped after it, this one (%s) included.",skipped,total,nodes[id].san);
    if(cut&&cut!=last_done)say(l,"(Approximate: the record shows %s searched after the rebuilt cutoff at %s.)",nodes[last_done].san,nodes[cut].san);
}
static void explain_pruned_quiescence(const Trace *t,Walk *w,Lines *l,LabInspect *out){
    const Node *nodes=t->nodes;int k=w->length-2,parent=w->path[k],id=w->path[k+1];
    int side=k<w->reached?w->turn[k]:(w->turn[0]+k)%2,a=w->alpha[k],b=w->beta[k];
    bool check=k<w->reached&&w->check[k];int best=side==WHITE?-32500:32500;
    if(!check&&k<w->reached)best=w->standpat[k];
    if(side==WHITE){if(best>a)a=best;}else if(best<b)b=best;
    int cut=0,index=0,cut_index=0,total=0,later_searched=0;
    for(int s=nodes[parent].first;s;s=nodes[s].next){
        total++;
        if(nodes[s].status!=TREE_DONE)continue;
        if(s>id){later_searched++;continue;}
        index=total;
        if(!cut&&nodes[s].score!=TREE_NO_SCORE){
            int v=nodes[s].score;
            if(side==WHITE){if(v>best)best=v;if(best>a)a=best;if(best>=b){cut=s;cut_index=index;}}
            else{if(v<best)best=v;if(best<b)b=best;if(best<=a){cut=s;cut_index=index;}}
        }
    }
    SeeInfo see={0};bool have_see=w->reached==w->length; /* the parent's position and this move were replayed */
    if(have_see){chess_state_t *s=&parent_state;see=see_info(s,w->move[k+1]);}
    char sc[24],bound[24],nth[16],sq[3];
    if(cut&&w->window_known[k]&&!later_searched){
        snprintf(out->headline,sizeof(out->headline),"%s: pruned in quiescence (cutoff after %s)",nodes[id].san,nodes[cut].san);
        score_text(nodes[cut].score,sc);score_text(side==WHITE?w->beta[k]:w->alpha[k],bound);
        say(l,"Quiescence (captures after the depth-%d leaf) stopped before this capture.",nodes[id].iteration);
        say(l,"%s's earlier capture %s (tried %s of %d) scored %s, %s %s = %s: that settles the position.",side_name(side),nodes[cut].san,ordinal(cut_index,nth),total,sc,
            side==WHITE?"at least":"at most",side==WHITE?"beta":"alpha",bound);
        if(have_see&&see.rejected)say(l,"(Its static exchange, %d, would have had it skipped anyway.)",see.see);
        return;
    }
    if(have_see&&see.rejected){
        snprintf(out->headline,sizeof(out->headline),"%s: pruned in quiescence (SEE: a losing capture)",nodes[id].san);
        say(l,"Quiescence searches captures only, and skips captures that lose material.");
        say(l,"Here a %s (%d) takes a %s (%d) on %s: the static exchange there nets %d, below the -100 limit (SEE_Quiesce).",
            piece_name[(parent_state.board[w->move[k+1].from])&7],see.attacker,piece_name[(parent_state.board[w->move[k+1].to])&7],see.victim,square_name(w->move[k+1].to,sq),see.see);
        say(l,"It gives no check, so it was never searched%s.",later_searched?" (later captures were)":"");
        return;
    }
    snprintf(out->headline,sizeof(out->headline),"%s: pruned in quiescence",nodes[id].san);
    say(l,"Quiescence never searched this capture.");
    if(cut){score_text(nodes[cut].score,sc);say(l,"The earlier capture %s scored %s and appears to have cut the search off (the window is not fully in the record).",nodes[cut].san,sc);}
    else if(have_see&&see.applicable)say(l,"Its static exchange is %d (the filter rejects below -100%s).",see.see,see.gives_check?"; it gives check, which keeps it":"");
    else say(l,"Neither a cutoff nor the SEE filter explains it from the recorded data.");
}
/* A quiescence position (a main leaf or a quiescence node) with no recorded children: why. */
static void quiet_end_words(const Walk *w,int k,int score,int flags,Lines *l){
    char ev[24],bound[24];score_text(w->standpat[k],ev);
    int side=w->turn[k];bool known=w->window_known[k];
    if(w->check[k]){say(l,"Its evasions are not in the record.");return;}
    if(flags&TREE_FULL){say(l,"Captures were searched here, but the even sample did not keep them.");return;}
    if(score!=TREE_NO_SCORE&&score!=w->standpat[k]){say(l,"Captures were searched here (the value differs from the stand pat %s), but they are not in the record.",ev);return;}
    if(known&&(side==WHITE?w->standpat[k]>=w->beta[k]:w->standpat[k]<=w->alpha[k])){
        score_text(side==WHITE?w->beta[k]:w->alpha[k],bound);
        say(l,"Standing pat (%s) was already %s %s = %s: no capture needed, the value is the static evaluation.",ev,side==WHITE?"at least":"at most",side==WHITE?"beta":"alpha",bound);
        return;
    }
    say(l,"No capture (or promotion) was worth trying: the value is the static evaluation.");
}
static void bound_words(const Walk *w,int k,int score,int flags,Lines *l){
    char sc[24],lo[24],hi[24];score_text(score,sc);
    bool known=w->window_known[k];score_text(w->alpha[k],lo);score_text(w->beta[k],hi);
    if(flags&TREE_LOWER){
        if(known)say(l,"Value %s is a lower bound, at least beta = %s (a fail high):",sc,hi);
        else say(l,"Value %s is a lower bound (a fail high):",sc);
        say(l,"too good for White, so Black steers away from this line earlier.");
    }else if(flags&TREE_UPPER){
        if(known)say(l,"Value %s is an upper bound, at most alpha = %s (a fail low):",sc,lo);
        else say(l,"Value %s is an upper bound (a fail low):",sc);
        say(l,"too good for Black, so White steers away from this line earlier.");
    }else if(score!=TREE_NO_SCORE){
        if(known)say(l,"Value %s is exact: inside the window (alpha %s, beta %s).",sc,lo,hi);
        else say(l,"Value %s is exact (inside its window).",sc);
    }
}
static int best_child(const Node *nodes,int id){
    int best=nodes[id].best;
    if(best)return best;
    for(int c=nodes[id].first;c;c=nodes[c].next)if(nodes[c].status==TREE_DONE&&nodes[c].score==nodes[id].score&&!(nodes[c].flags&TREE_QS))return c;
    return 0;
}
static void path_text(const Trace *t,const Walk *w,char *out,size_t size){
    /* the tail when it does not fit */
    size_t total=0;int from=1;
    for(int k=w->length-1;k>=1;k--){size_t n=strlen(t->nodes[w->path[k]].san)+1;if(total+n+4>size){from=k+1;break;}total+=n;}
    size_t at=0;out[0]=0;
    if(from>1)at+=(size_t)snprintf(out+at,size-at,"... ");
    for(int k=from;k<w->length&&at<size;k++)at+=(size_t)snprintf(out+at,size-at,"%s%s",k>from?" ":"",t->nodes[w->path[k]].san);
}
int lab_inspect_replay_depth(const Trace *t,int id){
    engine_ready();
    if(!root.valid||!t||!t->nodes||id<1||id>t->count)return -1;
    static Walk w;memset(&w,0,sizeof(w));int tmp[PATH_MAX_PLY],n=0;
    for(int p=id;p;p=t->nodes[p].parent){if(n>=PATH_MAX_PLY)return -1;tmp[n++]=p;}
    for(int k=0;k<n;k++)w.path[k]=tmp[n-1-k];w.length=n;
    walk_replay(t,&w);return w.reached-1;
}
bool lab_inspect_explain(const Trace *t,int id,LabInspect *out){
    engine_ready();memset(out,0,sizeof(*out));
    if(!t||!t->nodes||id<1||id>t->count||!root.valid)return false;
    const Node *nodes=t->nodes,*x=&nodes[id];
    static Walk w;memset(&w,0,sizeof(w));
    int tmp[PATH_MAX_PLY],n=0;
    for(int p=id;p;p=nodes[p].parent){if(n>=PATH_MAX_PLY||p<1||p>t->count)return false;tmp[n++]=p;}
    for(int k=0;k<n;k++)w.path[k]=tmp[n-1-k];
    w.length=n;
    walk_replay(t,&w);walk_windows(t,&w);
    bool replayed=w.reached==w.length;
    out->active=1;out->ply=x->ply;out->depth=x->iteration;out->status=x->status;out->flags=x->flags;out->score=x->score;
    out->exact_root=root.exact;out->move_from=out->move_to=-1;
    out->children=count_children(nodes,id,&out->searched,&out->skipped);
    snprintf(out->san,sizeof(out->san),"%s",n>1?x->san:"");
    path_text(t,&w,out->path,sizeof(out->path));
    out->depths_mask=depths_of(t,&w);
    if(replayed){
        board_cells(&walk_state,out->board);out->side_to_move=walk_state.turn;out->eval_cp=piece_table_eval(&walk_state);
        if(n>1){out->move_from=w.move[n-1].from;out->move_to=w.move[n-1].to;}
    }else{
        /* the position cannot be rebuilt past the ply reached: show the root's */
        board_cells(&root.state,out->board);out->side_to_move=root.state.turn;out->eval_cp=piece_table_eval(&root.state);
    }
    Lines l={out,0};char sc[24],ev[24];score_text(x->score,sc);score_text(out->eval_cp,ev);
    bool terminal=false;int legal_count=-1;
    if(replayed){chess_move_list_t legal;generate_legal_moves(&walk_state,&legal);legal_count=legal.count;terminal=walk_state.game_result==3||legal.count==0;}
    bool quiet=(x->flags&TREE_QS)!=0;
    /* the kind */
    if(n==1)out->kind=LAB_INSPECT_ROOT;
    else if(x->status==TREE_PRUNED)out->kind=LAB_INSPECT_PRUNED;
    else if(x->status==TREE_ABORTED)out->kind=LAB_INSPECT_ABORTED;
    else if(x->status!=TREE_DONE)out->kind=LAB_INSPECT_UNKNOWN;
    else if(terminal)out->kind=LAB_INSPECT_TERMINAL;
    else if(x->flags&TREE_TT)out->kind=LAB_INSPECT_TT;
    else if(quiet)out->kind=LAB_INSPECT_QUIESCENCE;
    else if(x->ply>=x->iteration)out->kind=LAB_INSPECT_LEAF;
    else out->kind=LAB_INSPECT_SEARCHED;
    out->eval_view=replayed&&(out->kind==LAB_INSPECT_LEAF||(out->kind==LAB_INSPECT_QUIESCENCE&&!out->children));
    if(!replayed){
        say(&l,"The position could not be rebuilt past ply %d: the recorded move %s matched no legal move.",w.reached-1,w.reached<n?nodes[w.path[w.reached]].san:"?");
        say(&l,"The board shows the root position instead.");
    }
    if(!root.exact)say(&l,"Root castling rights and en passant were inferred from its board (the game's earlier moves were not available).");
    char nth[16];
    switch(out->kind){
    case LAB_INSPECT_ROOT:{
        int best=best_child(nodes,id);char bs[24];score_text(best?nodes[best].score:x->score,bs);
        snprintf(out->headline,sizeof(out->headline),"Root of the depth-%d search, %s",x->iteration,sc);
        say(&l,"The position the engine searched, %s to move: %d legal moves, all searched (the root never cuts off).",side_name(out->side_to_move),out->children);
        if(best)say(&l,"Best move %s, value %s (White's view).",nodes[best].san,bs);
        break;}
    case LAB_INSPECT_PRUNED:
        if(quiet)explain_pruned_quiescence(t,&w,&l,out);else explain_pruned_main(t,&w,&l,out);
        if(replayed&&terminal)say(&l,"(The position after it is %s.)",walk_state.game_result==3?"a threefold repetition":legal_count==0&&in_check(&walk_state)?"checkmate":"stalemate");
        break;
    case LAB_INSPECT_ABORTED:
        snprintf(out->headline,sizeof(out->headline),"%s: stopped by the time limit",x->san);
        say(&l,"The search's time ran out while this move was being searched; its value is not used.");
        break;
    case LAB_INSPECT_UNKNOWN:
        snprintf(out->headline,sizeof(out->headline),"%s: verdict not recorded",x->san);
        if(x->flags&TREE_FULL){
            say(&l,"A legal move beside the best line. The even sample did not keep the search of its parent position,");
            say(&l,"so whether it was searched, pruned or found in the table is unknown.");
        }
        else say(&l,"The recorder never saw this move searched or skipped.");
        break;
    case LAB_INSPECT_TERMINAL:
        if(walk_state.game_result==3){
            snprintf(out->headline,sizeof(out->headline),"%s: threefold repetition, a draw",x->san);
            say(&l,"This position occurred twice before: the engine scores it 0 (a draw) at once, without searching.");
        }else if(in_check(&walk_state)){
            snprintf(out->headline,sizeof(out->headline),"%s: checkmate",x->san);
            say(&l,"%s is checkmated: the engine scores it %s (mate scores count the plies, so a quicker mate is preferred).",side_name(walk_state.turn),sc);
        }else{
            snprintf(out->headline,sizeof(out->headline),"%s: stalemate, a draw",x->san);
            say(&l,"%s has no legal move and is not in check: a draw, scored 0.",side_name(walk_state.turn));
        }
        break;
    case LAB_INSPECT_TT:
        snprintf(out->headline,sizeof(out->headline),"%s: transposition table hit, %s",x->san,sc);
        say(&l,"This position was searched before, at least as deep (by another move order or an earlier depth).");
        say(&l,"Its value was taken from the transposition table without searching it again.");
        bound_words(&w,n-1,x->score,x->flags,&l);
        break;
    case LAB_INSPECT_LEAF:{
        snprintf(out->headline,sizeof(out->headline),"Leaf of the depth-%d search: %s, value %s",x->iteration,x->san,sc);
        bool check=w.check[n-1];
        say(&l,"The search's depth ends here: quiescence decides the value, captures only, until the position is quiet.");
        if(check)say(&l,"%s is in check: no stand pat, every evasion is searched.",side_name(out->side_to_move));
        else say(&l,"Static evaluation (stand pat, piece-square tables): %s.",ev);
        if(out->children)say(&l,"%d captures were considered: %d searched, %d skipped.",out->children,out->searched,out->skipped);
        else quiet_end_words(&w,n-1,x->score,x->flags,&l);
        bound_words(&w,n-1,x->score,x->flags,&l);
        break;}
    case LAB_INSPECT_QUIESCENCE:{
        snprintf(out->headline,sizeof(out->headline),"%s: quiescence, %s",x->san,sc);
        say(&l,"A capture searched by quiescence, %d plies below the depth-%d leaf.",x->ply-x->iteration,x->iteration);
        if(w.check[n-1])say(&l,"%s is in check: no stand pat, every evasion is searched.",side_name(out->side_to_move));
        else say(&l,"Static evaluation (stand pat): %s.",ev);
        if(out->children)say(&l,"%d further captures considered: %d searched, %d skipped.",out->children,out->searched,out->skipped);
        else quiet_end_words(&w,n-1,x->score,x->flags,&l);
        bound_words(&w,n-1,x->score,x->flags,&l);
        break;}
    default:{ /* searched */
        snprintf(out->headline,sizeof(out->headline),"%s: searched at ply %d of depth %d, %s",x->san,x->ply,x->iteration,sc);
        int best=best_child(nodes,id);
        if(x->flags&TREE_FULL&&!out->children)say(&l,"Searched, but the even sample did not keep its moves (its subtree is not recorded).");
        else{
            say(&l,"%d moves recorded: %d searched, %d never searched (cut off).",out->children,out->searched,out->skipped);
            if(out->skipped){
                int last=0,index=0,i=0;for(int c=x->first;c;c=nodes[c].next){i++;if(nodes[c].status==TREE_DONE){last=c;index=i;}}
                char ls[24];if(last){score_text(nodes[last].score,ls);say(&l,"The cutoff came at the %s move, %s (%s).",ordinal(index,nth),nodes[last].san,ls);}
            }
            if(best){char bs[24];score_text(nodes[best].score,bs);say(&l,"Best reply: %s (%s).",nodes[best].san,bs);}
        }
        bound_words(&w,n-1,x->score,x->flags,&l);
        break;}
    }
    if(x->flags&TREE_PV)say(&l,"On the best line (PV) of depth %d.",x->iteration);
    return true;
}

/* ---- the talk's stored search (bot.md 2.4; lanes bot-cuts-a, -b) ------------------------------
 * The exact root from the game's own moves (session.txt), replayed with bot_fight/rules.c as the
 * worker played them; refused when they do not give root_board. Then thin wrappers of the statics
 * above, for bot_cuts.c (declared under LAB_INSPECT_ENGINE). */
bool lab_inspect_root_moves(const char *uci_moves,const char root_board[64]){
    engine_ready();
    if(!uci_moves||!root_board)return false;
    static FightBoard board;fight_board_init(&board);
    if(*uci_moves&&!fight_opening_play(&board,uci_moves))return false;
    char cells[64];board_cells(&board.state,cells);
    if(memcmp(cells,root_board,64))return false;
    memset(&root,0,sizeof(root));
    root.state=board.state;root.valid=root.exact=true;memcpy(root.cells,cells,64);
    return true;
}
bool lab_engine_root(chess_state_t *out,bool *exact){
    if(!root.valid)return false;
    if(out)*out=root.state;
    if(exact)*exact=root.exact;
    return true;
}
void lab_engine_san(const chess_state_t *s,chess_move_t m,const chess_move_list_t *moves,char text[16]){san_text(s,m,moves,text);}
bool lab_engine_find_move(chess_state_t *s,const char *san,chess_move_t *out){return find_move(s,san,out);}
bool lab_engine_in_check(chess_state_t *s){return in_check(s);}
void lab_engine_cells(const chess_state_t *s,char out[64]){board_cells(s,out);}
LabSeeInfo lab_engine_see(chess_state_t *s,chess_move_t m){
    SeeInfo i=see_info(s,m);
    return (LabSeeInfo){i.applicable,i.rejected,i.gives_check,i.victim,i.attacker,i.see,i.result_after};
}

"""Build a frozen, headless study app with extra sidecars. Does not run matches."""
from pathlib import Path
import hashlib,json,shutil,subprocess
HERE=Path(__file__).resolve().parent;ROOT=HERE.parents[1]
OUT=HERE/'overnight';P=OUT/'project';B=P/'build'
for p in [B,P/'bot_fight',OUT/'results',OUT/'logs',P/'opponents']:p.mkdir(parents=True,exist_ok=True)
manifest=json.loads((HERE/'source_manifest.json').read_text())
for name,digest in manifest['hashes'].items():
    if hashlib.sha256((ROOT/name).read_bytes()).hexdigest()!=digest:
        raise RuntimeError('Live source changed after profiling snapshot: '+name)
for name in ['ui.c','ui.h','pieces.c','pieces.h','bot_worker.c','bot_worker.h','chess.c','chess.h',
             'search.c','search.h','piece_tables.c','piece_tables.h','bot_registry.h']:
    shutil.copy2(ROOT/name,P/name)
for file in (ROOT/'bot_fight').iterdir():
    if file.suffix in ['.c','.h'] or file.name in ['openings.tsv','opponents.tsv']:
        shutil.copy2(file,P/'bot_fight'/file.name)
shutil.copy2(ROOT/'build/bot_registry.c',B/'bot_registry.c')
for link,target in [(P/'bot_fight/results',OUT/'results'),(P/'opponents/vendor',ROOT/'opponents/vendor')]:
    if not link.exists():link.symlink_to(target,target_is_directory=True)

def edit(name,old,new):
    file=P/name;text=file.read_text();assert text.count(old)==1,(name,old,text.count(old))
    file.write_text(text.replace(old,new))

# A few callbacks per completed/aborted iteration, no extra per-node clocks.
f=P/'bot_worker.h';s=f.read_text();s=s.replace('typedef struct {','''#define BOT_ITERATIONS 64
typedef struct {
    double seconds;
    uint64_t nodes, hits;
    bool complete;
} BotIteration;

typedef struct {''',1);f.write_text(s)
edit('bot_worker.h','    double iteration_seconds, last_iteration_seconds;',
 '''    double iteration_seconds, last_iteration_seconds;
    int iteration_count, pv_length;
    BotIteration iterations[BOT_ITERATIONS];''')
edit('bot_worker.c','    atomic_int status;',
 '''    int iteration_count, pv_length;
    BotIteration iterations[BOT_ITERATIONS];
    atomic_int status;''')
edit('bot_worker.c','static void publish_stats(void){','''static int study_depth;
static uint64_t study_started, study_nodes, study_hits;
static void study_finish(SearchContext *ctx, bool complete){
    if(study_depth<1 || study_depth>BOT_ITERATIONS) return;
    active_shared->iterations[study_depth-1]=(BotIteration){
        .seconds=(now_ns()-study_started)/1e9,
        .nodes=ctx->nodes_visited-study_nodes,
        .hits=ctx->tt_hits-study_hits, .complete=complete};
    active_shared->iteration_count=study_depth;
    study_depth=0;
}
void study_iteration(SearchContext *ctx,int depth,bool complete){
    if(complete){study_finish(ctx,true);return;}
    study_depth=depth;study_started=now_ns();
    study_nodes=ctx->nodes_visited;study_hits=ctx->tt_hits;
}

static void publish_stats(void){''')
edit('bot_worker.c','        *found = shared->found;',
 '''        *found = shared->found;
        worker->stats.iteration_count=shared->iteration_count;
        worker->stats.pv_length=shared->pv_length;
        memcpy(worker->stats.iterations,shared->iterations,sizeof shared->iterations);''')
edit('bot_worker.c','        hook_calls = 0;',
 '''        hook_calls = 0;
        study_depth=0;shared->iteration_count=0;
        memset(shared->iterations,0,sizeof shared->iterations);''')
edit('bot_worker.c','        publish_stats();\n        active_context = NULL;',
 '''        if(study_depth) study_finish(ctx,false);
        shared->pv_length=ctx->PV_length;
        publish_stats();
        active_context = NULL;''')
edit('search.c','#include "piece_tables.h"',
 '#include "piece_tables.h"\nextern void study_iteration(SearchContext *,int,bool);')
edit('search.c','        ctx->current_iteration_depth = ply_depth_i;',
 '        study_iteration(ctx,ply_depth_i,false);\n        ctx->current_iteration_depth = ply_depth_i;')
edit('search.c','        ctx->completed_iteration_depth = ply_depth_i;',
 '        ctx->completed_iteration_depth = ply_depth_i;\n        study_iteration(ctx,ply_depth_i,true);')
edit('bot_fight/session.c','static void accept_move(FightSession *session, FightGame *game, chess_move_t move){',
 '''// Study-only append logs: avoid growing every in-memory game record.
static void study_record(FightSession *session,FightGame *game,int ply,int source){
    BotStats *s=&game->worker.stats;
    char path[768];
    snprintf(path,sizeof path,"%s/game_%03d.search.tsv",session->result_path,game->record->id+1);
    FILE *f=fopen(path,"a");if(!f)abort();
    if(ftell(f)==0)fputs("ply\\tsource\\tnodes\\ttt_hits\\ttt_new\\ttt_updates\\ttt_evictions\\tpv_length\\tsearch_seconds\\n",f);
    fprintf(f,"%d\\t%d\\t%llu\\t%llu\\t%llu\\t%llu\\t%llu\\t%d\\t%.9f\\n",ply,source,
        (unsigned long long)s->nodes_visited,(unsigned long long)s->tt_hits,
        (unsigned long long)s->tt_nodes,(unsigned long long)s->tt_updates,
        (unsigned long long)s->tt_evictions,s->pv_length,s->seconds);
    if(fclose(f))abort();
    snprintf(path,sizeof path,"%s/game_%03d.iterations.tsv",session->result_path,game->record->id+1);
    f=fopen(path,"a");if(!f)abort();
    if(ftell(f)==0)fputs("ply\\tsource\\tdepth\\tcompleted\\tseconds\\tnodes\\ttt_hits\\n",f);
    for(int i=0;i<s->iteration_count;i++){
        BotIteration *it=&s->iterations[i];
        fprintf(f,"%d\\t%d\\t%d\\t%d\\t%.9f\\t%llu\\t%llu\\n",ply,source,i+1,it->complete,it->seconds,
            (unsigned long long)it->nodes,(unsigned long long)it->hits);
    }
    if(fclose(f))abort();
}

static void accept_move(FightSession *session, FightGame *game, chess_move_t move){''')
edit('bot_fight/session.c','    record->samples[ply] = sample;',
 '''    if(sample.source==1 || session->catalog->opponents[record->opponent_index].local)
        study_record(session,game,ply+1,sample.source);
    record->samples[ply] = sample;''')

flags=['-std=c11','-O2','-g','-Wall','-Wextra','-I'+str(P),'-I'+str(ROOT/'vendor/raylib/src')]
objects=[]
sources=[P/n for n in ['ui.c','pieces.c','bot_worker.c','chess.c','search.c','piece_tables.c']]
sources += [B/'bot_registry.c']+sorted((P/'bot_fight').glob('*.c'))
for source in sources:
    obj=B/(source.stem+('_fight' if source.parent.name=='bot_fight' else '')+'.o')
    extras=['-finstrument-functions'] if source.name in ['search.c','piece_tables.c'] else []
    subprocess.run(['cc',*flags,*extras,'-c',str(source),'-o',str(obj)],check=True);objects.append(str(obj))
exe=B/'chess_bot_fight'
subprocess.run(['cc',*objects,str(ROOT/'vendor/raylib/src/libraylib.a'),'-framework','Cocoa',
                '-framework','IOKit','-framework','OpenGL','-framework','CoreVideo','-o',str(exe)],check=True)
inputs=[p for p in P.rglob('*') if p.is_file() and p.suffix in ['.c','.h','.tsv'] and 'results' not in p.parts]
inputs += [exe,ROOT/'opponents/vendor/stockfish-17.1/stockfish']
frozen={str(p.resolve()):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
(OUT/'manifest.json').write_text(json.dumps({'source_snapshot':manifest,'files':frozen,
    'note':'Study-only per-iteration callbacks and TT sidecars. Engine decisions unchanged.'},indent=2))
print('Prepared frozen study binary:',exe)

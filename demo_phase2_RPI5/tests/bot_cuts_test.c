/*
 * bot_cuts_test.c - make check_bot_cuts: the cuts of the stored search (visual_lab/talk/bot_cuts.c),
 * checked against the engine and the record (bot.md test T1). No window.
 *
 *     build/bot_cuts_test [SESSION]... [--fixture TRACE]
 *
 * Every SESSION folder (a stored search: turn 0's state and depth files, as make talk_session or
 * CONTRACT.md 10.7 records it) and the recorded fixture are cut as the talk cuts them at start-up, then:
 * the walk made every recorded move (0 SAN failures); the root replays exactly to the recorded root
 * board; alpha-beta's first move has every reply searched and its next two exactly one; the table's two
 * routes, played apart, reach the same 64 squares and the same key, in a slot below the table's size;
 * deepening's count of first tries is at most the positions checked; the quiescence chain, played from
 * its leaf, ends where the static evaluation is the value the search used; generated = searched +
 * table hits + never searched. The deck's source links of the bot slides still point at a line holding
 * the words they are about. bot_cuts_print's output is printed: the pages show only its numbers.
 * Each case builds its own process state (bot_cuts_build runs once a process), so every case runs in a
 * child process. Exit 1 on any failure.
 */
#include "../chess.h"
#include "../piece_tables.h"
#include "../tree_view/trace.h"
#define LAB_INSPECT_ENGINE
#include "../visual_lab/tree3d/inspect_position.h"
#include "../visual_lab/talk/bot_cuts.h"
#include "../visual_lab/talk/talk_deck.h"
#include "../visual_lab/tree3d/live_view.c"

#include <sys/wait.h>
#include <unistd.h>

float lab_quality(const char *name, float original) { (void)name; return original; }
long bot_cuts_san_failures(void);

static int failures;

static void check(bool ok, const char *what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

/* ---- the deck's links (bot.md 2.16): a few words that must be on each linked line ---- */

static const struct { const char *slide, *needle; } bot_links[] = {
    { "bot_two_parts", "Version 0.1 includes" }, { "bot_alphabeta", "If beta < alpha" },
    { "bot_ordering", "order_killer_moves" },     { "bot_tt", "already visited and evaluated" },
    { "bot_deepening", "Iterative deepening" },   { "bot_quiescence", "SEE_Quiesce" },
    { "bot_ladder", "tapered piece tables" },     { "eval_tables", "mg_value" },
    { "tree_real", "killer move ordering" },
};

static bool line_holds(const char *file, int number, const char *needle)
{
    FILE *f = fopen(file, "r");
    if (!f) return false;
    char line[4096];
    bool found = false;
    for (int n = 1; fgets(line, sizeof line, f); n++)
        if (n == number) { found = strstr(line, needle) != NULL; break; }
    fclose(f);
    return found;
}

static void check_links(void)
{
    const TalkDeck *deck = talk_deck_all();
    printf("The bot slides' source links:\n");
    for (size_t i = 0; i < sizeof bot_links / sizeof bot_links[0]; i++) {
        const TalkSlide *s = NULL;
        for (int k = 0; k < deck->count && !s; k++)
            if (!strcmp(deck->slide[k].id, bot_links[i].slide)) s = &deck->slide[k];
        char what[256];
        snprintf(what, sizeof what, "%s: %s:%d holds \"%s\"", bot_links[i].slide, s && s->source_file ? s->source_file : "?",
                 s ? s->source_line : 0, bot_links[i].needle);
        check(s && s->source_file && line_holds(s->source_file, s->source_line, bot_links[i].needle), what);
    }
}

/* ---- the fixture's loader (as tests/inspect_test.c reads it) ---- */

static void link_children(Trace *t)
{
    for (int id = t->count; id >= 1; id--) {
        Node *n = &t->nodes[id];
        n->size++;
        if (n->parent) { Node *p = &t->nodes[n->parent]; p->size += n->size; n->next = p->first; p->first = id; }
    }
}

static bool load_recorded(const char *path, Trace *t)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    memset(t, 0, sizeof *t);
    int capacity = 1 << 20;
    t->nodes = calloc((size_t)capacity + 1, sizeof(Node));
    char line[4096];
    while (t->nodes && fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        line[strcspn(line, "\r\n")] = 0;
        int v[8];
        Node n = { 0 };
        if (!parse_row(line, v, n.san) || v[0] != t->count + 1) continue;
        if (v[0] > capacity) {
            capacity *= 2;
            Node *g = realloc(t->nodes, ((size_t)capacity + 1) * sizeof(Node));
            if (!g) break;
            t->nodes = g;
        }
        n.parent = v[1]; n.ply = v[2]; n.iteration = v[3]; n.status = v[4]; n.flags = v[5]; n.score = v[6]; n.best = v[7];
        t->nodes[++t->count] = n;
        if (n.ply > t->max_ply) t->max_ply = n.ply;
        if (n.iteration > t->iterations) t->iterations = n.iteration;
        if (!n.parent) t->roots[n.iteration] = t->count;
    }
    fclose(f);
    t->deepest = t->iterations;
    link_children(t);
    return t->count > 0;
}

/* ---- the invariants ---- */

static bool play(chess_state_t *s, const BotMove *moves, int n)
{
    for (int i = 0; i < n; i++) {
        chess_move_t m;
        if (!lab_engine_find_move(s, moves[i].san, &m)) return false;
        make_bot_move(s, m);
    }
    return true;
}

static void check_cuts(const BotCuts *c, const LabLiveState *state)
{
    char what[256];
    snprintf(what, sizeof what, "the walk made every recorded move: %ld SAN failures", bot_cuts_san_failures());
    check(bot_cuts_san_failures() == 0, what);
    chess_state_t root;
    bool exact = false;
    check(lab_engine_root(&root, &exact), "the root is set");
    if (state) {
        char cells[64];
        lab_engine_cells(&root, cells);
        check(exact && !memcmp(cells, state->root_board, 64), "the root is exact and replays to the recorded root board");
    }
    const BotCutCounts *n = &c->counts;
    if (n->have) check(n->generated == n->nodes + n->tt_hits + n->skipped, "counts: generated = searched + table hits + never searched");
    check(c->root.have, "root: the last pass's moves and best line");

    const BotCutAlphaBeta *a = &c->alphabeta;
    if (a->have) {
        check(a->move[0].searched == a->move[0].replies && a->move[0].skipped == 0, "alphabeta: move 1 fully searched");
        check(a->move[1].searched == 1 && a->move[2].searched == 1, "alphabeta: moves 2 and 3 one reply each");
        check(a->move[1].skipped >= 2 && a->move[2].skipped >= 2, "alphabeta: moves 2 and 3 with two or more never searched");
    } else check(!state, "alphabeta: an example (a stored search has one)");

    const BotCutTable *t = &c->table;
    if (t->have) {
        chess_state_t a1 = root, b1 = root;
        bool played = play(&a1, t->first, t->first_length) && play(&b1, t->second, t->second_length);
        char ca[64], cb[64];
        lab_engine_cells(&a1, ca);
        lab_engine_cells(&b1, cb);
        check(played && !memcmp(ca, cb, 64), "table: the two routes reach the same 64 squares");
        check(played && a1.repetition_keys[a1.ply_count] == b1.repetition_keys[b1.ply_count] &&
              b1.repetition_keys[b1.ply_count] == t->key, "table: ... and the same key, the one shown");
        check(t->slot < c->counts.table_count, "table: the slot is inside the table");
    } else check(!state, "table: an example (a stored search has one)");

    const BotCutDeepening *d = &c->deepening;
    if (d->have) check(d->first <= d->checked, "deepening: first tries <= positions checked");

    const BotCutQuiescence *q = &c->quiescence;
    if (q->have && q->chain_recorded) {
        chess_state_t s = root;
        bool played = play(&s, q->path, q->path_length);
        BotMove chain[6];
        int k = q->captures < 6 ? q->captures : 6;
        for (int i = 0; i < k; i++) chain[i] = q->capture[i].move;
        played = played && play(&s, chain, k);
        check(played && q->captures <= 6 && piece_table_eval(&s) == q->value, "quiescence: the captures end where the static evaluation is the value");
    } else if (q->have) check(true, "quiescence: the leaf (the capture chain is not in this recording)");
    else check(!state, "quiescence: an example (a stored search has one)");
}

static int run_session(const char *dir)
{
    static LabLiveState state;
    Trace t = { 0 };
    char error[256];
    if (!lab_live_read_turn(dir, 0, &state)) { printf("  FAIL cannot read turn 0 of %s\n", dir); return 1; }
    if (!load_trace(dir, &state, &t, error, sizeof error, 0, false)) { printf("  FAIL %s\n", error); return 1; }
    bool built = bot_cuts_build(&t, &state, dir, NULL);
    check(built, "the cuts are made");
    check(bot_cuts_build(&t, &state, dir, NULL) == built && bot_cuts() != NULL, "a second build changes nothing (idempotent)");
    if (built) {
        bot_cuts_print(bot_cuts(), stdout);
        check_cuts(bot_cuts(), &state);
    }
    free(t.nodes);
    return failures ? 1 : 0;
}

static int run_fixture(const char *path)
{
    Trace t;
    if (!load_recorded(path, &t)) { printf("  FAIL cannot read %s\n", path); return 1; }
    bool built = bot_cuts_build(&t, NULL, NULL, path);
    check(built, "the cuts are made");
    if (built) {
        bot_cuts_print(bot_cuts(), stdout);
        check_cuts(bot_cuts(), NULL);
    }
    free(t.nodes);
    return failures ? 1 : 0;
}

/* One case in a child process: bot_cuts_build builds once a process. */
static int in_child(int (*run)(const char *), const char *arg)
{
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) { int status = run(arg); fflush(stdout); _exit(status); }
    int status = 1;
    if (pid < 0 || waitpid(pid, &status, 0) < 0) return 1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

int main(int argc, char **argv)
{
    const char *fixture = "visual_lab/assets/search_trace.tsv";
    int bad = 0;
    check_links();
    bad |= failures > 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fixture") && i + 1 < argc) { fixture = argv[++i]; continue; }
        printf("\nThe stored search %s:\n", argv[i]);
        bad |= in_child(run_session, argv[i]);
    }
    printf("\nThe recorded fixture %s:\n", fixture);
    bad |= in_child(run_fixture, fixture);
    printf("\n%s\n", bad ? "BOT CUTS: FAIL" : "BOT CUTS: PASS");
    return bad ? 1 : 0;
}

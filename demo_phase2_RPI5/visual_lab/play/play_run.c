/*
 * play_run.c - the visitor's game for a frame loop that has other things to draw.
 * See play_run.h.
 *
 * Each frame, in this order (game.md 2.2): pass the talk's holds on to the game, give
 * the game what the bot's search has reached (and its move, or why it failed), run the
 * game, then start or drop the search as the game now asks. The search runs in the
 * worker through bot_search.c, whose calls only pass a request or copy a result, so a
 * frame here costs well under a millisecond. Script lines ("game go") arrive through
 * play_run_command, so a test can play without hands.
 *
 * The game is kept on disk (play_store.h): read back at start, so a restart takes the
 * visitor's game up again; written when it changes (at most every 0.25 s), every 2 s
 * while a game is on (so the clock comes back close to where it was), and at the end.
 */
#include "play_run.h"
#include "play_game.h"
#include "play_bots.h"
#include "bot_search.h"
#include "play_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    unsigned search;        /* the search running for the game (0: none) */
    char moves[4096];       /* its position, as play_search_wanted gave it */
    char file[1024];        /* where the game is kept ("" : nowhere) */
    bool taken;             /* the take-over hold passed on so far */
    unsigned saved;         /* play_changes() at the last write... */
    double saved_at;        /* ...and when */
    bool write_failed;      /* said once in the log */
} R;

#define SAVE_AFTER 0.25     /* a change is written at most this often */
#define SAVE_EVERY 2.0      /* a game on is written this often (its clock) */

static void save(double now)
{
    static PlayRecord record;
    R.saved = play_changes();
    R.saved_at = now;
    if (!R.file[0]) return;
    play_export(&record);
    if (!play_store_write(R.file, &record) && !R.write_failed) {
        printf("Play: the game could not be written to %s\n", R.file);
        fflush(stdout);
        R.write_failed = true;
    }
}

void play_run_init(const char *file, double now)
{
    memset(&R, 0, sizeof R);
    snprintf(R.file, sizeof R.file, "%s", file ? file : "");
    play_init();
    play_set_visitor(true);
    bot_search_init();
    play_setup_quiet();
    play_update(now);
    static PlayRecord record;
    if (R.file[0] && play_store_read(R.file, &record)) {
        if (play_import(&record, now)) printf("Play: the saved game is back (%s)\n", R.file);
        else printf("Play: the saved settings are back (%s)\n", R.file);
    }
    play_update(now);
    printf("Play: the visitor's game is ready (%s); the bot is %s\n", play_in_progress() ? "a game" : "set-up", play_bot_function());
    fflush(stdout);
    R.saved = play_changes();
    R.saved_at = now;
}

void play_run_frame(double now, PlayRunHold hold)
{
    /* 1: the holds (each acts on a change only) */
    if (hold.second_taken != R.taken) {
        if (hold.second_taken) play_pause(now);
        else play_resume(now);
        R.taken = hold.second_taken;
    }
    play_borrow_input_board(hold.board_borrowed, now);
    play_lend_dial(hold.dial_lent);

    /* 2: what the search has reached; its move when it is out */
    if (R.search) {
        BotSearchResult r;
        bot_search_poll(&r);
        if (r.id == R.search && r.status != BOT_SEARCH_IDLE) {
            PlayBotReport report = { .depth = r.depth, .working_depth = r.working_depth, .max_depth = r.max_depth,
                                     .score_cp = r.score_cp, .pv_length = r.pv_length, .nodes = r.nodes,
                                     .seconds = r.seconds, .tt_hits = r.stats.tt_hits };
            for (int i = 0; i < 10 && i < LAB_LIVE_PV; i++) snprintf(report.pv_san[i], sizeof report.pv_san[i], "%s", r.pv_san[i]);
            report.tree = r.tree;
            play_search_progress(R.search, &report);
            if (r.status == BOT_SEARCH_FAILED) play_search_failed(R.search, r.error);
            else if (r.status == BOT_SEARCH_DONE) play_search_done(R.search, r.move);
        }
    }

    /* 3: the game */
    play_update(now);

    /* 4: the search: begun when the game asks for a new one, dropped when it no longer asks */
    unsigned id = 0;
    int think_ms = 0;
    bool wanted = play_search_wanted(&id, R.moves, sizeof R.moves, &think_ms);
    if (wanted && id != R.search) {
        bot_search_start(id, R.moves, play_bot_function(), play_bot_depth(), think_ms);   /* the visitor's depth limit */
        R.search = id;
    } else if (!wanted && R.search) {
        bot_search_stop();          /* dropped (UNDO, NEW GAME) or over: the result goes back to IDLE */
        R.search = 0;
    }

    /* 5: the game on disk */
    if ((play_changes() != R.saved && now - R.saved_at >= SAVE_AFTER) || (play_in_progress() && now - R.saved_at >= SAVE_EVERY))
        save(now);
}

void play_run_close(double now)
{
    save(now);
    bot_search_close();
    R.search = 0;
    play_stop(now);
}

/* ---- script lines ----------------------------------------------------------------- */

static const char *const phase_words[] = { "idle", "setup", "your_turn", "bot_thinking", "bot_move", "put_back", "over" };
static const char *const go_words[] = { "nothing", "move", "start", "setup", "retry" };
static const char *const eval_words[] = { "none", "static", "search" };

/* One line of the game's state, for a test's log. */
static void log_state(void)
{
    const PlayView *v = play_view();
    const PlayLocal *l = play_local();
    int phase = v->phase >= PLAY_IDLE && v->phase <= PLAY_OVER ? v->phase : PLAY_IDLE;
    char last[8] = "-";
    if (v->last_from >= 0 && v->last_to >= 0)
        snprintf(last, sizeof last, "%c%c%c%c", 'a' + v->last_from % 8, '1' + v->last_from / 8, 'a' + v->last_to % 8, '1' + v->last_to / 8);
    static const char *const row_words[] = { "none", "bot", "colour", "clock", "think", "depth" };
    char think[40];                   /* the bot's time: none for a fixed-depth bot (no time limit; its setting kept) */
    if (v->bot_flags & PLAY_BOT_UNTIMED) snprintf(think, sizeof think, "no time limit (%d s kept)", v->options.bot_seconds);
    else snprintf(think, sizeof think, "%d s", v->options.bot_seconds);
    printf("Play: game %s, moves %d, last %s, held %d, clock %.1f s, GO %s, set-up row %s, options %s %d min %s depth %d est %d%s, "
           "eval %s %+d cp d%d, bot %s depth %d of %d, %llu positions, line \"%s\", title \"%s\", words \"%s\"\n",
           phase_words[phase], v->move_count, last, v->held, v->clock, go_words[l->go_does], row_words[v->setup_row % 6],
           v->options.color == PLAY_BLACK ? "black" : "white", v->options.clock_minutes, think,
           v->options.depth, v->bot_elo, v->bot_flags & PLAY_BOT_ELO_FLOOR ? "+" : "",
           eval_words[v->eval_source % 3],
           v->eval_cp, v->eval_depth, v->bot_function, v->bot_depth, v->bot_depth_cap,
           (unsigned long long)v->bot_nodes, v->bot_line, v->title, v->detail);
    fflush(stdout);
}

bool play_run_command(const char *text, double now)
{
    char word[32] = "", value[96] = "";
    if (!text || sscanf(text, " %31s %95s", word, value) < 1) return false;
    PlayOptions o = play_view()->options;
    if (!strcmp(word, "new")) play_new_game();
    else if (!strcmp(word, "start")) play_start(now);
    else if (!strcmp(word, "go")) play_press_go();
    else if (!strcmp(word, "undo")) play_undo(now);
    else if (!strcmp(word, "read") || !strcmp(word, "teach")) play_read_tags();
    else if (!strcmp(word, "back")) play_back_to_game(now);
    else if (!strcmp(word, "white") || !strcmp(word, "black")) { o.color = word[0] == 'w' ? PLAY_WHITE : PLAY_BLACK; play_set_options(o); }
    else if (!strcmp(word, "clock") && value[0]) { o.clock_minutes = atoi(value); play_set_options(o); }
    else if (!strcmp(word, "think") && value[0]) {
        if (play_bot(o.bot)->fixed) {     /* no time limit: greyed out, nothing changes it (lane bots-depth) */
            printf("Play: think %s: %s has no time limit; its time is left as it was\n", value, play_bot(o.bot)->function);
            fflush(stdout);
        } else { o.bot_seconds = atoi(value); play_set_options(o); }
    }
    else if (!strcmp(word, "depth") && value[0]) { o.depth = atoi(value); play_set_options(o); }
    else if (!strcmp(word, "bot") && value[0]) {
        int index = play_bot_index(value);
        if (index < 0) return false;
        o.bot = index;
        o.depth = 0;                  /* its own default depth */
        play_set_options(o);
    } else if (!strcmp(word, "left")) play_setup_left();
    else if (!strcmp(word, "push")) play_setup_push();
    else if (!strcmp(word, "turn") && value[0]) play_setup_turn(atoi(value));
    else if (!strcmp(word, "log")) log_state();
    else return false;
    return true;
}

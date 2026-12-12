/*
 * play_loop.inc - main.c's frame loop for "--play": a person plays the bot on the
 * real chessboard (visual_lab/play). Included by main.c, which owns everything
 * used here (the targets, the tree, the live search loader, the fonts).
 *
 * Each frame: the input board's serial link, the game (play_game.c), the bot's
 * search when the game asks for one, then the picture. While the bot thinks and
 * its first tree is ready, the screen shows the live search tree (the show's tree
 * view, fed by the same live worker, one session per bot move) under a bar with
 * the bot's countdown. Otherwise it shows the play screen (play_screen.c). The
 * show's timeline, interludes, other scenes and tools are not used here.
 */
#include "../play/play_game.h"
#include "../play/play_screen.h"
#include "../tree3d/inspect_position.h"

/* A fresh live session for one bot move, reset as the show resets for a new game. */
static void play_tree_begin(const char *moves, int think_ms)
{
    live_stage_drop();
    live_next_drop();
    if (!live_view_start_search(moves, LAB_LIVE_SHOW_DEPTH, think_ms)) printf("Play: %s\n", live_view_error());
    live_turn = 0;
    search_context_begin_live();
    tree_free();
    free(trace.nodes);
    memset(&trace, 0, sizeof trace);
    have_trace = portal_ready = false;
    live_loaded_depth = 0;
    live_finish_requested = false;
    live_admitted_depth = live_seed_depth;
    tree_set_replay_limit(live_admitted_depth);
    tree_seconds = tree_show_total();
    tree_configure(true, TREE_SECONDS);
    live_waiting = true;
    live_failed = false;
}

static void play_quit_question(void)
{
    const char *ask = "PRESS ESC AGAIN TO QUIT";
    Vector2 m = measure(mono, ask, 24);
    float w = m.x + 72, h = m.y + 40, x = (CW - w) / 2, y = CH * .42f;
    DrawRectangle((int)x, (int)y, (int)w, (int)h, (Color){ 3, 14, 9, 245 });
    DrawRectangleLinesEx((Rectangle){ x, y, w, h }, 2, gold);
    text(mono, ask, (CW - m.x) / 2, y + 20, 24, gold);
}

/* Testing without hands (LAB_PLAY_SCRIPT): "SECONDS COMMAND; ..." from the start, the
 * commands new, white, black, clock N, bot N, read (READ TAGS), start, go, undo,
 * shot NAME (a PNG in LAB_PLAY_CAPTURE, default the current folder) and quit. */
static void play_script(double elapsed, double now)
{
    static char script[2048];
    static char *next;
    if (!next) {
        const char *s = getenv("LAB_PLAY_SCRIPT");
        snprintf(script, sizeof script, "%s", s ? s : "");
        next = script;
    }
    while (*next) {
        char *end = strchr(next, ';');
        if (end) *end = 0;                       /* one entry: "SECONDS COMMAND [VALUE]" */
        double at = 0;
        char command[64] = "", value[64] = "";
        int fields = sscanf(next, " %lf %63s %63[^\n]", &at, command, value);
        if (fields >= 2 && elapsed < at) { if (end) *end = ';'; return; }
        next = end ? end + 1 : next + strlen(next);
        if (fields < 2) continue;
        PlayOptions o = play_view()->options;
        if (!strcmp(command, "new")) play_new_game();
        else if (!strcmp(command, "white") || !strcmp(command, "black")) { o.color = command[0] == 'w' ? PLAY_WHITE : PLAY_BLACK; play_set_options(o); }
        else if (!strcmp(command, "clock")) { o.clock_minutes = atoi(value); play_set_options(o); }
        else if (!strcmp(command, "bot")) { o.bot_seconds = atoi(value); play_set_options(o); }
        else if (!strcmp(command, "read")) play_read_tags();
        else if (!strcmp(command, "start")) play_start(now);
        else if (!strcmp(command, "go")) play_press_go();
        else if (!strcmp(command, "undo")) play_undo(now);
        else if (!strcmp(command, "quit")) quit_requested = true;
        else if (!strcmp(command, "shot")) {
            const char *dir = getenv("LAB_PLAY_CAPTURE");
            char path[1024];
            snprintf(path, sizeof path, "%s/%s.png", dir && *dir ? dir : ".", value);
            save_canvas(canvas, path);
        }
        printf("Play script %.1f s: %s %s\n", elapsed, command, value);
        fflush(stdout);
    }
}

static void play_loop(bool single)
{
    lab_inspect_engine_init();          /* the engine's Zobrist keys, once for the program */
    play_init();
    play_screen_init(font, mono);
    setenv("LAB_LIVE_CLEANUP", "1", 0); /* one session per bot move: each is removed when it closes */
    printf("Play: a person plays the bot. GO = the input board's right button (Enter too); Esc twice quits.\n");
    fflush(stdout);
    double timeline = 0, previous = GetTime(), started = previous;
    unsigned search = 0;                /* the search running for the game, 0: none */

    while (!WindowShouldClose() && !quit_requested) {
        double now = GetTime(), dt = fmin(now - previous, 0.1);
        previous = now;
        lab_display_update();
        lab_input_begin_frame();
        lab_quality_poll(now);
        lab_output_frame(now);
        tune_refresh();
        board_link_poll(now);

        Vector2 mouse = lab_display_mouse();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            PlayOptions options;
            switch (play_screen_click(play_view(), mouse, &options)) {
            case PLAY_CLICK_NEW_GAME:  play_new_game(); break;
            case PLAY_CLICK_UNDO:      play_undo(now); break;
            case PLAY_CLICK_START:     play_start(now); break;
            case PLAY_CLICK_READ_TAGS: play_read_tags(); break;
            case PLAY_CLICK_OPTIONS:   play_set_options(options); break;
            default:                   break;
            }
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) play_press_go();
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (now < quit_asked_until) quit_requested = true;
            else quit_asked_until = now + 4;
        }
        play_script(now - started, now);
        play_update(now);

        /* The bot's search: begun when the game asks, dropped when it no longer does. */
        unsigned id;
        char moves[4096];
        int think_ms;
        bool wanted = play_search_wanted(&id, moves, sizeof moves, &think_ms);
        if (wanted && id != search) { play_tree_begin(moves, think_ms); search = id; timeline = 0; }
        if (!wanted && search) { live_view_close(); search = 0; }
        if (search) {
            live_refresh(&timeline);
            live_waiting = live_needs_data(timeline);
            if (!live_waiting) timeline = fmin(timeline + dt, tree_total_duration() - .001);
            const LabLiveState *s = live_view_state();
            if (live_failed) play_search_failed(search, live_wait_reason);
            else if (s->search_finished && s->own_uci[0]) play_search_done(search, s->own_uci);
        }

        /* The picture: the tree while the bot thinks, else the play screen. */
        const PlayView *v = play_view();
        LabSnapshot state = snapshot_at(timeline, false, 1);
        state.live_board = *board_link_state();
        state.play_mode = 1;                /* the second display shows the play screen too */
        state.play = *v;
        if (search && have_trace && !live_waiting) {
            draw_scene(timeline, (ViewOffset){ .zoom = 1 }, &state);
            BeginTextureMode(canvas);
            ClearBackground(bg);
            DrawTexturePro(scene.texture, (Rectangle){ 0, 0, CW, -SH }, (Rectangle){ 0, SCENE_Y, CW, SH }, (Vector2){ 0, 0 }, 0, WHITE);
            play_screen_draw_bar(v, CW, SCENE_Y, mouse, now);
        } else {
            BeginTextureMode(canvas);
            play_screen_draw(v, CW, CH, mouse, now);
        }
        if (now < quit_asked_until && !quit_requested) play_quit_question();
        EndTextureMode();
        if (!single) link_master_publish(&state, 0, -1);
        lab_display_present(canvas, NULL);
    }
    live_view_close();
    play_stop(GetTime());               /* the LEDs, the lamp and the digits off */
}

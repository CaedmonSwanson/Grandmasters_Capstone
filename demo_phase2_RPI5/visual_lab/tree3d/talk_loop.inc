/*
 * talk_loop.inc - main.c's frame loop for "--talk": the final software. The main CRT shows
 * the talk inside its GUI while a visitor plays the bot on the second CRT. Included by
 * main.c after play_loop.inc, so it uses main.c's own targets, fonts, scenes and helpers
 * (canvas, snapshot_at, step_limit, tune_refresh, save_canvas, profile_note ...).
 *
 * Every step of the frame is here in spine.md 2.5's order (CONTRACT.md 8.2), and every call
 * into another lane's module is made against that module's stub until its lane makes it
 * real (ruling 60): the slide engine, the GUI and its keys, the script, the game, the
 * SOURCE CODE and PCB windows with the slide's source link, the scene seams, the state
 * line, the second display's fields. At start one tree is loaded: the stored search (one
 * real search of the bot, recorded by make talk_session) when main() found it, else the
 * recorded fixture main() loaded; then every window is resolved against the scenes' real
 * lengths. A window slide draws its old scene at main.c's own timeline (the phase's start
 * plus the engine's position), with its overlay page and the talk's GUI: the tree, RFID
 * and SCAN scenes under the header band (tree_real's hold on the whole search with every
 * ply fitted to the picture); the SYSTEM tour on the whole canvas with the
 * slide's scene options, the floating buttons, the scope's raster (sampled once each time
 * the slide is entered) and the input board live. A page slide draws its page. The video
 * slide plays its part of the video file 1:1 on the whole CRT under the floating buttons (or
 * framed under the header band, LAB_TALK_VIDEO_FRAMED=1): its decoder starts paused beside it,
 * a "starting" card covers any moment without a picture, and taken over it plays on both CRTs.
 *
 * Between slides, at a cut inside one (a chained window, a loop's wrap), and when a slide's data
 * comes up under its warming card, the last frame is kept and dissolves into the new one over
 * dissolve_seconds; the frame kept at a slide's entry is what talk_frozen_texture gives that
 * slide's page. The SYSTEM tour shows on its model CRT a picture of the tree the talk makes once
 * at start under its own GUI, so the show's header never ghosts (on the finale the glass shows the
 * frame that was on the CRT just before it, and the slide pulls back from it); the show's fade out of the
 * board scan is left empty, since the talk shows no scan before the overview. A colour test from the
 * COLOR window holds both CRTs, the slide's clock standing still under it. The COLOR window, which
 * the CRT's final pass lays over everything, gets the GUI's cards drawn above it, waits off the CRT
 * under the help card and the quit question (they take Esc first), and is in every picture the talk
 * saves. On TALK_CLEAN slides the GUI fades after 3 s without input; over the video shown on the
 * whole CRT it is gone from the first frame. The timing rules of these (the dissolve's curve, the
 * fade, the video's clock) are pure C in visual_lab/talk/talk_loop_rules.c, tested without a window.
 * A tree window standing still, a slide under SOURCE CODE or PCB, and a SYSTEM window held at its end
 * with nothing in view that moves by itself (talk.held_system in config/quality.conf) are drawn once into
 * a texture and shown from it while nothing in them changes, with the GUI and the windows still drawn on
 * top every frame (held_texture in config/talk.conf; the same bytes reach the CRT, only the drawing is saved).
 *
 * The second display follows the slide's time, or the fixed moment a window's second_time
 * gives it (input_live's SYSTEM 29, the waiting scope of vga_adapter's first window). The
 * presenter's hand works on every 3D slide as in the show: a drag orbits, Shift+drag pans,
 * the wheel zooms, a click shows a copper layer or selects a tree node; each holds the slide,
 * resuming glides the camera home, and the next slide starts clean.
 *
 * Start-up (spine.md 2.10): from the moment the window is up, a loading card lists each step with
 * its measured seconds, through the CRT's own encoding; then everything is drawn once off screen
 * (main.c's SYSTEM moments, every slide at its start and end, the PCB window, the video's first
 * frame), so no first draw happens on the CRT. The place in the talk (slide, talk timer, AUTO, the
 * board it began on) is kept in LAB_TALK_STATE_DIR's talk.state at every change: after a crash or a
 * kill the launcher's restart comes back on the same slide with the timer counted on, the card saying
 * so in gold; --talk-fresh starts at the title, the presenter's quit removes the file, and --talk-fast
 * makes a restart skip the warm-up. The GUI's note says so while the link drops STATEs too large to send.
 */
#include "../talk/talk_deck.h"
#include "../talk/talk_engine.h"
#include "../talk/talk_controls.h"
#include "../talk/talk_page.h"
#include "../talk/talk_kit.h"
#include "../talk/talk_text.h"
#include "../talk/talk_gui.h"
#include "../talk/talk_script.h"
#include "../talk/talk_game.h"
#include "../talk/bot_cuts.h"
#include "../talk/talk_loop_rules.h"
#include "pcb_view.h"
#include <pthread.h>
#include <time.h>

/* recorded: --recorded or --trace was given (the stored search is not loaded); trace: the fixture's file;
 * link_config: the link file, whose show_* keys name this display's copy of the video (show.h). */
typedef struct { bool single, fresh, automatic, fast, recorded; int frames, target_fps; double seconds, at;
                 const char *capture, *session, *slide, *trace, *link_config; } TalkArgs;

static TalkEngine talk;                /* the slide engine: which slide, its clocks, the take-over */
static LabSnapshot talk_snapshot;      /* this frame's published state */
static TalkData talk_data;             /* what the pages read */
static const TalkTool *talk_tools[TALK_TOOL_COUNT]; /* by TALK_TOOL_*; NULL where the tool is the loop's own */
static bool talk_link_pretend;         /* --single: the script's "link up|down" */
static bool talk_help_card, talk_quit_card;
static bool talk_code_seen_open, talk_pcb_seen_open; /* last frame's state: the opening edge of each window */
static bool talk_preview;              /* --capture: pages draw for a picture, no live data */
static int talk_start_board;           /* lab_output_board() at start: the gold BOARDS SWAPPED tag after a swap */
static double talk_started;            /* GetTime() when the talk began: the warming card's motion */
/* the stored search (spine.md 2.6.2): read once at start, kept for the whole run */
static LabLiveState talk_session_state; /* its turn: boards, best lines, per-depth counters */
static char talk_session_dir[1024];    /* its folder; "" while the recorded fixture is shown */
static bool talk_session_loaded;
/* the scene behind a window slide */
static double talk_timeline;           /* main.c's timeline this frame: the window's phase start plus its position */
static bool talk_fit_whole = true;     /* tree_real.fit_whole (config/talk.conf): the hold on the whole search fits it to the picture */
static uint32_t talk_navigation, talk_resume;   /* the old loops' generations: the second display resyncs (2.6.8) */
static unsigned talk_seen_cuts;        /* talk.cuts last frame: a jump inside the slide's windows */
static unsigned talk_entry_cuts;       /* talk.cuts when the slide was entered: its own cuts are counted from there */
static int talk_seen_part = -1;        /* the window that played last frame (-1 at an entry): a cut's kind, the log */
static RfidSlice talk_rfid_slice;      /* the RFID companion's field section, computed here for the Pi 3B+ */
static RenderTexture2D talk_displayed; /* this frame's picture for the CRT: the canvas, or the scope's colour pass */
static unsigned talk_hide;             /* SYSTEM_HIDE_* the loop gave the SYSTEM scene for this slide (talk_enter) */
static unsigned talk_entry_samples;    /* the scope's raster samples when the slide was entered (one an entry, ruling 62) */
/* the presenter's hand on a 3D window (spine.md 2.9.6): the camera offset and copper layer it chose, a drag
 * in progress, and the glide home once the slide is resumed (as main.c's return over 3 s) */
static ViewOffset talk_control = { .zoom = 1 };
static int talk_manual_layer = -1;     /* -1: the scene's own layer for its time */
static bool talk_drag_candidate, talk_dragging;
static Vector2 talk_drag_start;
static ViewOffset talk_return_from = { .zoom = 1 };
static double talk_return_elapsed = -1;/* seconds of the glide home; -1: none */
static bool talk_hand_was_paused;      /* talk.user_paused last frame: a resume starts the glide */
static int talk_tree_segment = -1;     /* the tree's segment last frame: the offset belongs to one segment's view */
static double talk_now;                /* this frame's time (step 5): the dissolve and the video read it */
/* the dissolve (spine.md 2.6.6, V6): the frame the CRT showed last, kept at a slide's entry (talk_frozen,
 * which the new slide's page may ask for) or at a cut inside a slide (talk_cut_frozen), drawn over the
 * new frame fading out over dissolve_seconds (config/talk.conf; 0: hard cuts) */
static RenderTexture2D talk_frozen, talk_cut_frozen;
static bool talk_frozen_valid;         /* talk_frozen holds the frame kept at this slide's entry */
static bool talk_entered_once;         /* the run's first slide has come: it has no frame before it */
static const RenderTexture2D *talk_fading;  /* the kept frame now dissolving, or NULL */
static double talk_fade_at, talk_fade_seconds;
static Shader talk_fade_shader;        /* draws the kept frame as the CRT showed it: colour times alpha */
static bool talk_cards_shown;          /* the frame on the CRT holds the help card or the quit question */
/* the COLOR window over the frame (talk_color_overlay): where the final pass lays it this frame (width 0:
 * nowhere), the GUI frame whose cards are drawn above it, and a picture of the frame as the CRT shows it */
static Rectangle talk_color_shown;
static const TalkGuiFrame *talk_cards_frame;
static RenderTexture2D talk_shown;
/* TALK_CLEAN (spine.md 2.9.5): the GUI's alpha this frame (and so the last frame's, at the next) */
static TalkCleanFade talk_clean;
static float talk_gui_alpha = 1;
/* the video slide (spine.md 2.8): this display's decoder and the clock it follows */
#define TALK_VIDEO_PREROLL 2.0         /* seconds a neighbour of the video slide is up before the decoder starts */
#define TALK_VIDEO_PATIENCE 4.0        /* seconds without a picture before the slide says the video is not there */
static LabShowView *talk_video_view;   /* NULL: the deck has no video slide */
static TalkVideoClock talk_video;
static TalkVideoShare talk_video_second;  /* what the second display is sent of it while taken over */
static int talk_video_slide = -1;      /* its index in the deck */
static int talk_video_stage;           /* what the view drew last (show.h's LAB_SHOW_*) */
static bool talk_video_up;             /* the view shows the clock's current frame */
static bool talk_video_framed;         /* LAB_TALK_VIDEO_FRAMED=1: inside the frame, under the header band */
static bool talk_video_told;           /* the log has the first frame's delay, or its absence, of this start */
static bool talk_video_shown;          /* this start of the decoder has put a frame up */
static double talk_video_asked = -1;   /* when the decoder was last sent to a new place */
static char talk_video_file[1024];     /* this display's copy of the video (show_video, link.conf) */
static bool talk_test_shown;           /* a colour test was drawn last frame */

/* The frame the loop kept at the last slide change (talk_page.h): valid from the slide's enter() until
 * the slide is left. id 0 on the run's first slide, which has none before it. */
Texture2D talk_frozen_texture(void)
{
    return talk_frozen_valid ? talk_frozen.texture : (Texture2D){ 0 };
}

/* ---- the deck without a window: --talk-list, --talk-validate ---- */

static const char *talk_kind_name(TalkKind kind)
{
    return kind == TALK_WINDOW ? "window" : kind == TALK_PAGE ? "page" : "video";
}

static bool talk_tree_scene(TalkScene scene)
{
    return scene == TALK_TREE_FLIGHT || scene == TALK_TREE_FINAL || scene == TALK_TREE_REPLAY;
}

static int talk_phase_of(TalkScene scene)
{
    return talk_tree_scene(scene) ? LAB_PHASE_TREE : scene == TALK_RFID ? LAB_PHASE_RFID : scene == TALK_SCAN ? LAB_PHASE_SCAN : LAB_PHASE_SYSTEM;
}

/* Seconds of animation before the hold: a page's declared length, a window's summed length, the
 * video's seconds; -1 when it depends on the stored search (a tree window) or on load(). */
static double talk_slide_length(const TalkSlide *s)
{
    if (s->kind == TALK_VIDEO) return talk_setting("video_end", 30) - talk_setting("video_start", 0);
    if (s->kind == TALK_PAGE) {
        const TalkPage *page = talk_page_find(s->id);
        return page && page->length > 0 ? page->length : -1;
    }
    double sum = 0;
    for (int w = 0; w < 2 && s->window[w].scene != TALK_NO_SCENE; w++) {
        if (talk_tree_scene(s->window[w].scene)) return -1;
        sum += fabs(s->window[w].end - s->window[w].begin);
    }
    return sum;
}

/* One line a slide of the talk, tab separated: index (from 0) id kind section planned_s length_s companion. */
static int talk_print_list(void)
{
    talk_text_load(NULL, NULL);
    const TalkDeck *d = talk_deck();
    for (int i = 0; i < d->count; i++) {
        const TalkSlide *s = &d->slide[i];
        const char *companion = talk_companion_name(s->companion);
        printf("%d\t%s\t%s\t%d\t%g\t%g\t%s\n", i, s->id, talk_kind_name(s->kind), s->section, s->planned,
               talk_slide_length(s), companion ? companion : "?");
    }
    return 0;
}

/* Both decks pass talk_deck_check; every page slide and every overlay has its page; every
 * companion has a name. Status 0, or 1 with one line a problem. */
static int talk_validate_deck(void)
{
    talk_text_load(NULL, NULL);
    int problems = 0;
    char why[200];
    const TalkDeck *decks[2] = { talk_deck(), talk_deck_all() };
    for (int k = 0; k < 2; k++)
        if (!talk_deck_check(decks[k], why, sizeof why)) { printf("Talk deck (%s): %s\n", k ? "every row" : "the talk", why); problems++; }
    const TalkDeck *all = talk_deck_all();
    for (int i = 0; i < all->count; i++) {
        const TalkSlide *s = &all->slide[i];
        if (s->kind == TALK_PAGE && !talk_page_find(s->id)) { printf("Talk deck: page slide %s has no page\n", s->id); problems++; }
        if (s->kind == TALK_WINDOW && s->overlay && !talk_page_find(s->overlay)) { printf("Talk deck: %s's overlay %s has no page\n", s->id, s->overlay); problems++; }
        if (!talk_companion_name(s->companion)) { printf("Talk deck: %s's companion %d has no name\n", s->id, s->companion); problems++; }
    }
    printf("Talk deck: %s: %d slides in the talk, %d rows, %d pages\n", problems ? "NOT VALID" : "valid",
           decks[0]->count, all->count, talk_page_count);
    return problems ? 1 : 0;
}

/* ---- the stored search and the windows' timing (spine.md 2.6.1, 2.6.2) ---- */

/* The tree's layout on a thread of its own, joined at once: tree_build pins a thread that lays out
 * a live tree to LAB_LOADER_CPUS (tree_geometry.inc), which must never be the render thread. */
typedef struct { const Trace *trace; TreeBuild *built; } TalkBuildJob;
static void *talk_build_job(void *arg)
{
    TalkBuildJob *job = arg;
    job->built = tree_build(job->trace, true);
    return NULL;
}

/* Whether a stored search can replace the recorded fixture (DECISIONS 1.4): one real search of the
 * bot, recorded by make talk_session into the folder config/talk.conf names (or --talk-session DIR).
 * main() asks before it loads any trace, so only one of the two is ever loaded: true here, and main
 * loads no fixture (the talk reads the search once its window is up, talk_tree_load); false, and the
 * fixture loads as it always did. Only the turn's state file is read now. A folder that is missing or
 * holds no finished move (a --bench recording has none) is refused, and the log says why. */
static bool talk_session_found(const char *session, bool recorded)
{
    talk_text_load(NULL, NULL);
    if (recorded) {
        printf("Talk: a recorded trace was asked for (--recorded or --trace): the recorded fixture is shown\n");
        return false;
    }
    const char *dir = session && *session ? session : talk_setting_text("session", "talk_session");
    LabLiveState *s = &talk_session_state;
    if (!lab_live_read_turn(dir, 0, s)) {
        memset(s, 0, sizeof *s);
        printf("Talk: no stored search in %s (make talk_session records it): the recorded fixture is shown\n", dir);
        return false;
    }
    if (!s->search_finished || s->own_from < 0 || s->completed_depth < 1) {
        printf("Talk: the stored search in %s has no finished move (depth %u%s): refused, the recorded fixture is shown\n",
               dir, s->completed_depth, s->search_finished ? "" : "; a --bench recording has none");
        memset(s, 0, sizeof *s);
        return false;
    }
    snprintf(talk_session_dir, sizeof talk_session_dir, "%s", dir);
    return true;
}

/* The stored search main() found, read, laid out and uploaded once (spine.md 2.6.2); no worker runs.
 * Its trace then feeds every scene as a live game's last depth would (live_refresh's install). The
 * log gets the three times: parse, layout, upload. False when its depth files cannot be read after
 * all (or the layout or the upload fails): then talk_fixture_fallback. */
static bool talk_tree_load(void)
{
    const char *dir = talk_session_dir;
    LabLiveState *s = &talk_session_state;
    double started = GetTime();
    Trace t = { 0 };
    char error[256];
    if (!live_view_load_trace(dir, s, &t, error, sizeof error)) {
        printf("Talk: the stored search in %s cannot be read (%s)\n", dir, error);
        return false;
    }
    double parsed = GetTime();
    tree_configure(true, 40);
    TalkBuildJob job = { &t, NULL };
    pthread_t thread;
    if (!pthread_create(&thread, NULL, talk_build_job, &job)) pthread_join(thread, NULL);
    double laid_out = GetTime();
    TreeUpload upload = { .build = job.built };
    if (!job.built || !tree_upload_step(&upload, SIZE_MAX)) {
        if (job.built) tree_upload_discard(&upload);
        free(t.nodes);
        printf("Talk: the stored search in %s could not be laid out or uploaded\n", dir);
        return false;
    }
    double uploaded = GetTime();
    free(trace.nodes);
    trace = t;                        /* tree_upload_install wants the build's trace in place */
    tree_upload_install(&upload);
    live_waiting = live_failed = false;
    live_turn = s->turn;
    live_loaded_depth = live_admitted_depth = (int)s->completed_depth;
    tree_set_replay_limit((int)s->completed_depth);
    search_context_update_live(s);
    have_trace = tree_uploaded;
    tree_seconds = tree_show_total();
    tree_configure(true, TREE_SECONDS);
    inspect_set_source(talk_session_dir, s);
    talk_session_loaded = true;
    printf("Talk: the stored search %s: %s (White) v %s, depth %u, move %s, %d records; parse %.0f ms, layout %.0f ms, upload %.0f ms\n",
           dir, s->bot_white, s->bot_black, s->completed_depth, s->own_san, trace.count,
           1000 * (parsed - started), 1000 * (laid_out - parsed), 1000 * (uploaded - laid_out));
    printf("Talk: the tree phase: flight %.4f s, FINAL from %.4f s, REPLAY from %.4f s to %.4f s (%d depths)\n",
           tree_total_duration(), tree_show_start(TREE_SHOW_FINAL), tree_show_start(TREE_SHOW_REPLAY), tree_show_total(), tree_show_depth_list(NULL));
    fflush(stdout);
    return true;
}

/* The stored search could not be read after all: the recorded fixture, as main() loads it without
 * one (its own trace, layout and context, then the upload), and the inspector back on its file. */
static void talk_fixture_fallback(const TalkArgs *args)
{
    live_enabled = false;
    memset(&talk_session_state, 0, sizeof talk_session_state);
    talk_session_dir[0] = 0;
    tree_configure(false, 15);
    if (!fixture_load(args->trace) || !tree_upload()) have_trace = false;
    tree_seconds = tree_show_total();
    inspect_set_recorded(args->trace);
    printf("Talk: the recorded fixture is shown instead%s\n", have_trace ? "" : ", but it could not be loaded either: the tree slides are empty");
    fflush(stdout);
}

/* The bot pages' examples, cut once from the trace now drawn (bot.md 2.4): the stored search, or the
 * fixture with its file. A cut that is not found leaves its page saying so (lanes bot-cuts-a, -b). */
static void talk_cuts_build(const TalkArgs *args)
{
    double started = GetTime();
    bool built = talk_session_loaded ? bot_cuts_build(&trace, &talk_session_state, talk_session_dir, NULL)
                                     : bot_cuts_build(&trace, NULL, NULL, args->trace);
    printf("Talk: the bot pages' cuts of the %s: %s (%.0f ms)\n", talk_session_loaded ? "stored search" : "recorded fixture",
           built ? "made" : "none", 1000 * (GetTime() - started));
    fflush(stdout);
}

/* The part of its phase a window plays in, in phase-local seconds: RFID, SCAN and SYSTEM are their
 * whole phases (64, 23 and 122 s); a tree window lives in its segment of the tree phase: the flight,
 * FINAL (11.5 s) or REPLAY (to the end of the phase). */
static void talk_segment(TalkScene scene, double *base, double *end)
{
    *base = 0;
    if (scene == TALK_TREE_FLIGHT) *end = tree_total_duration();
    else if (scene == TALK_TREE_FINAL) { *base = tree_show_start(TREE_SHOW_FINAL); *end = *base + TREE_SHOW_FINAL_SECONDS; }
    else if (scene == TALK_TREE_REPLAY) { *base = tree_show_start(TREE_SHOW_REPLAY); *end = tree_show_total(); }
    else *end = phase_duration(talk_phase_of(scene));
}

/* One time of a window as the deck writes it, in phase-local seconds: TALK_TO_END is its segment's
 * end, a negative time of a tree window counts back from that end (bot.md 2.14), any other counts
 * from the segment's start; then 1e-4 s inside the segment, so the next stage never shows. */
static double talk_window_time(TalkScene scene, double value, double base, double end)
{
    double t = value >= TALK_TO_END ? end : value < 0 && talk_tree_scene(scene) ? end + value : base + value;
    return fmin(fmax(t, base), fmax(base, end - 1e-4));
}

/* A FINAL or REPLAY window needs the stored search's segments; the fixture's tree is a flight alone. */
static bool talk_needs_segments(const TalkSlide *s)
{
    for (int w = 0; w < 2; w++)
        if (s->window[w].scene == TALK_TREE_FINAL || s->window[w].scene == TALK_TREE_REPLAY) return true;
    return false;
}

/* The hold on the whole search (bot.md 2.14: tree_real's second window, the replay's last half second
 * and its end): a slide's second window on REPLAY that ends where the replay ends. Its camera fits every
 * ply to the picture, the root near the bottom (talk_tree_camera), unless config/talk.conf has
 * tree_real.fit_whole = 0. REPLAY's own camera, which the first window keeps, follows the newest ply as
 * the user's tree.replay_window asks, so by the last depths the root and every branch point are below
 * the screen. The cut's dissolve covers the change of camera. */
static bool talk_whole_search_hold(const TalkSlide *s, const TalkTiming *t)
{
    return s->kind == TALK_WINDOW && t->parts == 2 && s->window[1].scene == TALK_TREE_REPLAY && s->window[1].end >= TALK_TO_END;
}

/* Every slide's timing, once the tree is loaded (spine.md 2.6.1): a page plays its declared length,
 * the video its seconds of the file, a window its one or two windows resolved against the scenes'
 * real lengths. Without the stored search's segments (the recorded fixture, or tree.show_segments 0)
 * a slide that asks for FINAL or REPLAY plays the flight from 2 s to 15 s instead, one window. Each
 * window slide's resolved times go to the log. Usable and its reason stay as the pages' load set them. */
static void talk_resolve(const TalkDeck *deck)
{
    for (int i = 0; i < deck->count; i++) {
        const TalkSlide *s = &deck->slide[i];
        TalkTiming t = talk.timing[i];
        t.parts = t.steps = 1;
        t.phase = 0;
        t.begin[0] = t.begin[1] = t.end[0] = t.end[1] = 0;
        if (s->kind == TALK_PAGE) {
            const TalkPage *page = talk_page_find(s->id);
            t.end[0] = page && page->length > 0 ? page->length : 0;
            int waits = 0;              /* where the page waits for Space; the engine ends the last step on its length */
            while (page && waits < TALK_MAX_STEPS - 1 && page->steps[waits] > 0) {
                t.step_end[waits] = page->steps[waits];
                waits++;
            }
            t.steps = waits + 1;
        } else if (s->kind == TALK_VIDEO) {
            t.end[0] = talk_setting("video_end", 30) - talk_setting("video_start", 0);
        } else if (talk_needs_segments(s) && !tree_show_on()) {
            double end = fmin(15, tree_total_duration());
            t.phase = LAB_PHASE_TREE;
            t.begin[0] = talk_window_time(TALK_TREE_FLIGHT, 2, 0, end);
            t.end[0] = talk_window_time(TALK_TREE_FLIGHT, TALK_TO_END, 0, end);
        } else {
            t.parts = s->window[1].scene != TALK_NO_SCENE ? 2 : 1;
            t.phase = talk_phase_of(s->window[0].scene);
            for (int w = 0; w < t.parts; w++) {
                double base, end;
                talk_segment(s->window[w].scene, &base, &end);
                t.begin[w] = talk_window_time(s->window[w].scene, s->window[w].begin, base, end);
                t.end[w] = talk_window_time(s->window[w].scene, s->window[w].end, base, end);
            }
            /* tree_real plays every depth out (the user, 2026-12-07: "play it all the way out each depth"):
             * the first window runs on to the hold on the whole search, whatever its row's end, and stops a
             * millisecond short of it, so the change of camera there stays a cut that the dissolve covers */
            if (talk_whole_search_hold(s, &t)) t.end[0] = fmax(t.end[0], t.begin[1] - 1e-3);
        }
        talk_engine_set_timing(&talk, i, &t);
        if (s->kind != TALK_WINDOW) continue;
        char second[96] = "";
        if (t.parts == 2) snprintf(second, sizeof second, ", then %.4f > %.4f s", t.begin[1], t.end[1]);
        const char *hold = !talk_whole_search_hold(s, &t) ? "" : talk_fit_whole ? "; the hold fits the whole search to the picture"
                                                                                 : "; the hold keeps REPLAY's own camera (tree_real.fit_whole 0)";
        static const char *const scene_names[4] = { "TREE", "RFID", "SCAN", "SYSTEM" };
        printf("Talk: window %s: %s %.4f > %.4f s%s of the phase%s\n", s->id, scene_names[t.phase & 3], t.begin[0], t.end[0], second, hold);
    }
    fflush(stdout);
}

/* ---- the tools: COLOR, GAME, SOURCE CODE, PCB, DETAIL ---- */

static Rectangle talk_rect(const char *name)
{
    float r[4];
    if (!talk_controls_rect(talk.deck, name, r)) return (Rectangle){ 0, 0, 0, 0 };
    return (Rectangle){ r[0], r[1], r[2], r[3] };
}

static bool talk_tool_is_open(int tool)
{
    switch (tool) {
    case TALK_TOOL_COLOR:  return curves_ui_open();
    case TALK_TOOL_GAME:   return talk_tools[TALK_TOOL_GAME]->is_open();
    case TALK_TOOL_CODE:   return code_view_is_open();
    case TALK_TOOL_PCB:    return talk_tools[TALK_TOOL_PCB]->is_open();
    case TALK_TOOL_DETAIL: return tree_ui_open();
    default:               return false;
    }
}

/* Opens or closes a tool as its own button does. SOURCE CODE and PCB share one slot: opening
 * one closes the other. */
static void talk_tool_set(int tool, bool open)
{
    switch (tool) {
    case TALK_TOOL_COLOR:  curves_ui_set_open(open); break;
    case TALK_TOOL_GAME:   talk_tools[TALK_TOOL_GAME]->set_open(open); break;
    case TALK_TOOL_CODE:   if (open) talk_tools[TALK_TOOL_PCB]->set_open(false); code_view_set_open(open); break;
    case TALK_TOOL_PCB:    if (open) code_view_set_open(false); talk_tools[TALK_TOOL_PCB]->set_open(open); break;
    case TALK_TOOL_DETAIL: tree_ui_set_open(open); break;
    default: break;
    }
}

/* After anything that may open SOURCE CODE or PCB (a button, a key, a script): the one opened last
 * stays; and on SOURCE CODE's opening edge, on a slide with a link, it opens on the slide's line. */
static void talk_code_and_pcb(const TalkSlide *s)
{
    const TalkTool *pcb = talk_tools[TALK_TOOL_PCB];
    bool code = code_view_is_open(), board = pcb->is_open();
    if (code && board) {
        if (!talk_code_seen_open) { pcb->set_open(false); board = false; }
        else { code_view_set_open(false); code = false; }
    }
    if (code && !talk_code_seen_open && s->source_file) {
        if (s->source_text) code_view_open_text(s->source_file, s->source_text);
        else code_view_open_at(s->source_file, s->source_line);
    }
    talk_code_seen_open = code;
    talk_pcb_seen_open = board;
}

static unsigned talk_tools_open(void)
{
    unsigned bits = 0;
    for (int t = 0; t < TALK_TOOL_COUNT; t++)
        if (talk_tool_is_open(t)) bits |= 1u << t;
    return bits;
}

/* Esc closes the quit question, else the help card: they are on top of every window (step 4 asks them
 * first), so the window behind a card never closes in its place. */
static bool talk_close_card(void)
{
    if (talk_quit_card) { talk_quit_card = false; return true; }
    if (talk_help_card) { talk_help_card = false; return true; }
    return false;
}

/* ---- the COLOR window over the frame ---- */

/* The help card and the quit question dim the whole picture and are on top. The COLOR window, which the
 * CRT's final pass lays over everything the frame holds, would cover the right half of either card, its
 * ESC: NO included, so while one is up the window waits off the CRT and takes no input; it stays open and
 * comes back as it was when the card closes. (Drawing the card into the window's picture instead would
 * show it in two halves on the CRT, one through the output curves and one without.) */
static bool talk_color_held(void)
{
    return talk_help_card || talk_quit_card;
}

/* The GUI's cards drawn again into the open COLOR window's picture, above the window (curves_overlay_prepare
 * moves them to its corner): a hover card above the footer or the link's note that falls on the window
 * lies above it on the CRT, as the cards lie above the other tool windows in the frame. */
static void talk_cards_over_color(void)
{
    if (talk_cards_frame) talk_gui_cards(talk_cards_frame);
}

/* The COLOR window for the final pass (step 11, before the frame's pictures are taken): the window with
 * the GUI's cards above it, or its button while the GUI shows and a curve is set, or nothing while a card
 * holds it. talk_color_shown says where it lies, for the pictures. */
static void talk_color_overlay(const TalkGuiFrame *gui)
{
    talk_color_shown = (Rectangle){ 0 };
    if (talk_color_held()) {
        lab_display_set_overlay((Texture2D){ 0 }, (Rectangle){ 0 });
        return;
    }
    bool button = gui->alpha > 0.5f;              /* the button only while the GUI shows; the window always */
    talk_cards_frame = gui;
    curves_overlay_prepare(button, talk_displayed, talk_cards_over_color);
    talk_cards_frame = NULL;
    Rectangle r = curves_ui_overlay_rect(button);
    if (r.width > 0 && curves_overlay.id) talk_color_shown = r;
}

/* A target saved as PNG, through this Mac's window table while one is on (a swap's stand-in), as shown. */
static bool talk_save_picture(RenderTexture2D target, const char *path)
{
    Image im = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&im);
    lab_display_window_picture(&im);
    bool ok = ExportImage(im, path);
    UnloadImage(im);
    return ok;
}

/* A picture of the frame as the CRT shows it (the script's shot, --capture): the frame, and inside the
 * COLOR window's rectangle the window's own picture, as the final pass takes it (curves_overlay_prepare),
 * so the window and the cards above it can be looked at on every slide. */
static bool talk_save_shown(RenderTexture2D frame, const char *path)
{
    Rectangle r = talk_color_shown;
    if (r.width <= 0) return talk_save_picture(frame, path);
    if (!talk_shown.id) talk_shown = make_target(CW, CH, false);
    BeginTextureMode(talk_shown);
    rlDisableColorBlend();                        /* copies, colour and alpha: the window's texels replace the frame's */
    canvas_image(frame.texture, 1);
    DrawTexturePro(curves_overlay.texture, (Rectangle){ 0, (float)curves_overlay.texture.height - r.height, r.width, -r.height }, r,
                   (Vector2){ 0, 0 }, 0, WHITE);  /* the top-left part of a bottom-up target, as curves_overlay_prepare */
    rlDrawRenderBatchActive();
    rlEnableColorBlend();
    EndTextureMode();
    return talk_save_picture(talk_shown, path);
}

/* ---- the slide ---- */

static bool talk_floating(const TalkSlide *s)
{
    return (s->kind == TALK_WINDOW && s->window[0].scene == TALK_SYSTEM) || (s->flags & TALK_FULL);
}

static bool talk_tree_slide(const TalkSlide *s)
{
    return s->kind == TALK_WINDOW && (s->window[0].scene == TALK_TREE_FLIGHT || s->window[0].scene == TALK_TREE_REPLAY);
}

/* A window on the tree, RFID or SCAN scene: drawn here through main.c's regular_begin. */
static bool talk_regular_window(const TalkSlide *s)
{
    return s->kind == TALK_WINDOW && s->window[0].scene != TALK_SYSTEM && s->window[0].scene != TALK_NO_SCENE;
}

/* A window on the SYSTEM tour: drawn on the whole canvas through main.c's system_begin. */
static bool talk_system_window(const TalkSlide *s)
{
    return s->kind == TALK_WINDOW && s->window[0].scene == TALK_SYSTEM;
}

/* The talk's options for the SYSTEM scene, by slide (deck_hw.md 2.4, CONTRACT.md 5.16): the scene's own
 * panel, strip and labels are left out where the slide's overlay page draws its own; the overview shows
 * the adapter seated and every link lit; the boards keep their live tags and pin labels, at least 22 px.
 * A SYSTEM slide not named here shows the show's picture. talk_enter gives them before the page's own
 * enter, which may set others. Until lane hw-scene the scene keeps them without acting on them. */
typedef struct { const char *id; SystemTalk options; } TalkSceneOptions;
static const TalkSceneOptions talk_scene_options[] = {
    { "title",        { .hide = SYSTEM_HIDE_ALL, .adapter_seated = true, .all_links = true } },
    { "sys_overview", { .hide = SYSTEM_HIDE_ALL, .adapter_seated = true, .all_links = true } },
    { "finale",       { .hide = SYSTEM_HIDE_ALL, .adapter_seated = true, .all_links = true } },
    { "ctrl_board",   { .hide = SYSTEM_HIDE_HUD | SYSTEM_HIDE_CABLE_LABELS } },
    { "power_board",  { .hide = SYSTEM_HIDE_HUD | SYSTEM_HIDE_CABLE_LABELS } },
    { "input_live",   { .hide = SYSTEM_HIDE_HUD | SYSTEM_HIDE_CABLE_LABELS, .min_text_px = 22 } },
    { "vga_adapter",  { .hide = SYSTEM_HIDE_HUD | SYSTEM_HIDE_CABLE_LABELS, .min_text_px = 22 } },
};

static const SystemTalk *talk_scene_options_of(const TalkSlide *s)
{
    if (!talk_system_window(s)) return NULL;
    for (size_t i = 0; i < sizeof talk_scene_options / sizeof talk_scene_options[0]; i++)
        if (!strcmp(talk_scene_options[i].id, s->id)) return &talk_scene_options[i].options;
    return NULL;
}

/* main.c's timeline for the slide on screen: a window's phase start plus the engine's position (both
 * phase-local, so snapshot_at, the scenes and the second display read it as the show's own time). A
 * page or the video keeps the last window's time, held (CONTRACT.md 5.14); before any window, 0. */
static double talk_scene_time(const TalkSlide *s)
{
    if (s->kind != TALK_WINDOW) return talk_timeline;
    return phase_start(talk.timing[talk.slide].phase) + talk.position;
}

/* The tree's camera for the window on screen now (tree_show_fit_whole): every ply fitted to the picture on
 * the hold on the whole search while tree_real.fit_whole is 1, else REPLAY's own. Set before the hand's
 * input and again before the frame is drawn, so both use the camera on screen. */
static void talk_tree_camera(const TalkSlide *s)
{
    tree_show_fit_whole = talk_fit_whole && talk.part == 1 && talk_whole_search_hold(s, &talk.timing[talk.slide]);
}

/* The page a slide draws with: a page slide's own, a window slide's overlay page. */
static const TalkPage *talk_page_of(const TalkSlide *s)
{
    if (s->kind == TALK_PAGE) return talk_page_find(s->id);
    if (s->kind == TALK_WINDOW && s->overlay) return talk_page_find(s->overlay);
    return NULL;
}

/* What a page is given this frame. A SYSTEM overlay or a TALK_FULL page has the whole canvas;
 * otherwise the page's 0,0 is the canvas's 0,96 under the header. */
static TalkPageContext talk_context(const TalkSlide *s, const LabSnapshot *state, double dt, Vector2 mouse, bool mouse_free)
{
    bool full = talk_floating(s);
    float oy = full ? 0 : SCENE_Y;
    TalkPageContext c = { 0 };
    c.t = talk.clock;
    c.idle = talk.idle;                 /* idle motion at the slide's pace (talk_engine.c) */
    c.dt = dt;
    c.rate = talk_slide_rate(&talk, s->kind == TALK_WINDOW ? show_rate(talk_scene_time(s)) : 1);
    c.held = talk.play == TALK_HELD;
    c.paused = talk.play == TALK_PAUSED;
    c.w = CW;
    c.h = full ? CH : SH;
    c.safe = full ? (Rectangle){ 0, SCENE_Y, CW, SH } : (Rectangle){ 0, 0, CW, SH };
    c.mouse = mouse_free ? (Vector2){ mouse.x, mouse.y - oy } : (Vector2){ -10000, -10000 };
    c.pressed = mouse_free && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    c.down = mouse_free && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    c.wheel = mouse_free ? GetMouseWheelMove() : 0;
    c.variant = s->page_arg;
    c.slide = s;
    c.snapshot = s->kind == TALK_WINDOW ? state : NULL;
    c.data = &talk_data;
    c.preview = talk_preview;
    return c;
}

/* The hand lets go: camera offset, copper layer, drag and glide back to none. */
static void talk_hand_reset(void)
{
    talk_control = (ViewOffset){ .zoom = 1 };
    talk_manual_layer = -1;
    talk_drag_candidate = talk_dragging = false;
    talk_return_elapsed = -1;
    talk_hand_was_paused = false;
    talk_tree_segment = -1;
}

/* ---- the talk's own frozen pictures (spine.md 2.6.5) ---- */

/* The two pictures the show's SYSTEM tour fades through, made once at start in place of the show's
 * (build_portal_frames), whose own header and buttons would ghost on the talk's slides:
 *   opening   the grown tree at 0 s under the talk's header and footer as the tree_real slide has them:
 *             the model CRT's glass on every SYSTEM slide, and the show's fade at SYSTEM 120.5-122
 *   scan_end  empty. The show fades from the board scan's last frame over SYSTEM 0-2; the talk shows no
 *             scan before sys_overview, so that frame would bring the scan's own words (MOVE FOUND, its
 *             strip of counts) from nowhere, and its board, standing still, would lie over the scene's
 *             own board, which starts on the scan's last camera and viewport and pulls back from under
 *             it (system_scene.c): two boards for two seconds. Empty, the fade draws nothing, and
 *             sys_overview opens on the scene's one board, which pulls back to the overview.
 * The tree is drawn exactly as the show draws it there. The GUI is drawn from a copy of the slide
 * engine set on tree_real (talk timer at 0:00, the second display on the player's game, link up), and
 * its memory of the slide it drew is cleared afterwards, so the first real frame starts with no motion
 * from tree_real. LAB_TALK_FROZEN_DUMP=PREFIX (for review) saves the tree's picture as
 * PREFIX_opening.png, and at each slide's entry the frame kept for it as PREFIX_kept_for_<slide>.png. */
static void talk_frozen_build(void)
{
    double started = GetTime();
    ViewOffset still = { .zoom = 1 };
    curves_ui_set_button(talk_rect("color"), true);              /* the GUI's COLOR button is the COLOR window's own */
    LabSnapshot first = snapshot_at(0, false, 1);
    mature_portal_capture = true;
    bool drawn = regular_begin(0, still, &first);
    mature_portal_capture = false;
    if (drawn) {
        TalkEngine shown = talk;
        int tree = talk_deck_find(talk.deck, "tree_real");
        if (tree >= 0) shown.slide = tree;
        shown.play = TALK_RUN;
        shown.clock = shown.elapsed = 0;
        shown.user_paused = shown.second_slide = shown.timer_running = shown.automatic = false;
        shown.link_up = true;
        shown.taken_by = TALK_BY_NOBODY;
        TalkGuiFrame frame = { .engine = &shown, .tree_slide = true, .link_up = true, .link_note = "",
                               .fixture = !talk_session_loaded, .alpha = 1, .mouse = { -10000, -10000 }, .now = GetTime() };
        talk_gui_draw(&frame);
        regular_end();
    }
    BeginTextureMode(opening);
    ClearBackground(BLACK);
    canvas_image(canvas.texture, 1);
    EndTextureMode();
    system_scene_glass_picture(opening.texture);
    BeginTextureMode(scan_end);                                 /* clear: SYSTEM 0-2's fade draws nothing */
    ClearBackground(BLANK);
    EndTextureMode();
    portal_ready = true;
    talk_gui_init(font, mono);
    const char *dump = getenv("LAB_TALK_FROZEN_DUMP");
    if (dump && *dump) {                                        /* (talk_enter adds the frame kept at each entry) */
        char path[1024];
        snprintf(path, sizeof path, "%s_opening.png", dump);
        save_canvas(opening, path);
    }
    printf("Talk: the frozen picture made with the talk's own GUI: the %s's grown tree under tree_real's header and footer "
           "(the model CRT's glass), %.0f ms; the fade out of the board scan at SYSTEM 0-2 is left empty\n",
           talk_session_loaded ? "stored search" : "recorded fixture", 1000 * (GetTime() - started));
    fflush(stdout);
}

/* ---- the dissolve (spine.md 2.6.3, 2.6.6, V6) ---- */

/* raylib's own vertex shader feeds it: the kept frame's texel, its colour times its alpha (what the CRT
 * showed: the last pass multiplies them), with the dissolve's share as the alpha that blends it. */
static const char *talk_fade_source(void)
{
    static char source[640];
    int version = rlGetVersion();
    bool old = version == RL_OPENGL_21 || version == RL_OPENGL_ES_20, es2 = version == RL_OPENGL_ES_20;
    snprintf(source, sizeof source,
             "%s\n%s%s vec2 fragTexCoord;\n%s vec4 fragColor;\n%s\nuniform sampler2D texture0;\n"
             "void main(){ vec4 c = %s(texture0, fragTexCoord); %s = vec4(c.rgb * c.a, fragColor.a); }\n",
             es2 ? "#version 100" : old ? "#version 120" : "#version 330", es2 ? "precision mediump float;\n" : "",
             old ? "varying" : "in", old ? "varying" : "in", old ? "" : "out vec4 finalColor;",
             old ? "texture2D" : "texture", old ? "gl_FragColor" : "finalColor");
    return source;
}

/* At start: the setting, the shader, and the two targets a kept frame goes into (as the canvas: with a
 * depth buffer when the canvas has one, since the two swap places). */
static void talk_fade_init(void)
{
    talk_fade_seconds = fmin(fmax(talk_setting("dissolve_seconds", 0.25), 0), 2);     /* not a number: 0 */
    talk_fade_shader = LoadShaderFromMemory(NULL, talk_fade_source());
    if (!IsShaderValid(talk_fade_shader) || talk_fade_shader.id == rlGetShaderIdDefault()) {
        printf("Talk: the dissolve's shader was refused: the kept frame is drawn as it is stored\n");
        talk_fade_shader = (Shader){ 0 };
    }
    talk_frozen = make_target(CW, CH, canvas.depth.id != 0);
    talk_cut_frozen = make_target(CW, CH, canvas.depth.id != 0);
    printf("Talk: the dissolve: %.2f s between slides and at cuts%s\n", talk_fade_seconds, talk_fade_seconds > 0 ? "" : " (0: hard cuts)");
}

/* Keeps the frame the CRT showed last in *into. When it is the canvas the two targets trade places and
 * nothing is copied (every path draws the canvas whole each frame, so the target that becomes the canvas
 * needs no clearing); a frame in another target (the scope's one-colour pass) is copied. The target is
 * made again first if a setting gave the canvas a depth buffer it lacks, or took it away. */
static void talk_freeze(RenderTexture2D *into)
{
    bool depth = canvas.depth.id != 0;
    if (!into->id || (into->depth.id != 0) != depth) {
        if (into->id) UnloadRenderTexture(*into);
        *into = make_target(CW, CH, depth);
    }
    if (talk_displayed.id && talk_displayed.id != canvas.id) {
        BeginTextureMode(*into);
        rlDisableColorBlend();
        canvas_image(talk_displayed.texture, 1);
        rlDrawRenderBatchActive();
        rlEnableColorBlend();
        EndTextureMode();
        return;
    }
    RenderTexture2D kept = canvas;
    canvas = *into;
    *into = kept;
}

/* A dissolve starts from the frame just kept, unless dissolve_seconds is 0, or the kept frame holds the
 * help card or the quit question: their dimming of the whole picture would be dimmed again under the
 * card drawn anew (a dip in brightness), and the card covers the change anyway. */
static void talk_fade_from(const RenderTexture2D *kept, double now)
{
    talk_fading = talk_fade_seconds > 0 && !talk_cards_shown ? kept : NULL;
    talk_fade_at = now;
}

/* How much of the kept frame shows in this frame's picture: 0 when no dissolve is running. */
static float talk_dissolve_now(void)
{
    return talk_fading ? talk_dissolve_share(talk_now - talk_fade_at, talk_fade_seconds) : 0;
}

/* A jump inside the slide: a cut the engine counted (a chained window, a loop's wrap), or the slide's
 * data coming up under its warming card. The frame on the CRT is kept and dissolves out over the new
 * picture; the frame kept at the slide's entry stays as it is (talk_frozen_texture). */
static void talk_dissolve_inside(double now)
{
    if (talk_fade_seconds <= 0) return;
    talk_freeze(&talk_cut_frozen);
    talk_fade_from(&talk_cut_frozen, now);
}

/* The kept frame over this frame's picture in r, fading out, drawn before the GUI: r is the scene's
 * rectangle under a header band, or the whole canvas on a floating slide. A window slide's rectangle is
 * made opaque first with the colour it shows (kit_flatten): there the canvas alpha is under 255 where
 * the scene is translucent, and the CRT multiplies colour by it, which would darken the kept frame. A
 * page or the video draws opaque already. The canvas alpha is left as it is (kit_begin's blend). In the
 * scope's one-colour pass (mono_canvas) its own shader stays on. */
static void talk_dissolve(Rectangle r, bool flatten)
{
    if (!talk_fading) return;
    float share = talk_dissolve_now();
    if (share <= 0) {
        talk_fading = NULL;
        return;
    }
    bool shaded = talk_fade_shader.id && !mono_canvas;
    kit_begin(0, 0);
    if (flatten) kit_flatten(r);
    if (shaded) BeginShaderMode(talk_fade_shader);
    DrawTexturePro(talk_fading->texture, (Rectangle){ r.x, CH - r.y - r.height, r.width, -r.height }, r, (Vector2){ 0, 0 }, 0,
                   Fade(WHITE, share));
    if (shaded) EndShaderMode();
    kit_end();
}

/* ---- the held picture (held_texture, CONTRACT.md 9.1; bot.md 2.14, pcb.md K2) ----
 * Two kinds of frame show the same picture again and again, and drawing it is what costs the most:
 *   TREE   a tree window standing still (held at its end, or paused). tree_real's hold is the whole
 *          search, 1.88 million records on the Pi 5 (42 fps there against 70).
 *   COVER  any slide but the video while SOURCE CODE or PCB covers it: the window hides 96 % of it, and
 *          the slide's clock holds under it (CONTRACT.md 5.3), so SYSTEM's scene is drawn for nothing.
 *   SYSTEM a SYSTEM window held at its end (knob talk.held_system, original 0) while the scene's last
 *          draw showed nothing that moves by itself (system_scene_still: no part of the live input board,
 *          no adapter LED lit by the VGA samples). ctrl_board's hold is the control board's four copper
 *          layers spread apart, four pours over each other (63-65 fps on the Pi 5 against 70).
 * With held_texture = 1 that part of the frame is drawn once, copied into a texture of its own (made at
 * the first hold, kept for the run: CW x CH, colour only) and shown from it while nothing it holds
 * changes; what lies above it is drawn every frame as before. For TREE the part is the tree scene over the
 * background (what regular_begin leaves in the canvas); the overlay page, the dissolve, the header and
 * footer, the DETAIL panel and the inspector's tooltip go on top. For COVER and SYSTEM it is the slide's
 * own picture (scene and overlay page, or the page); the dissolve into it, the header and footer, the
 * window and the cards go on top. The copy keeps colour and alpha (no blending), so the CRT gets the same
 * bytes. TalkHeldKey names what the part shows: the slide and its entry, a cut, the window and its time,
 * the slide's clock, the hand's camera and copper layer, the fitted camera, the settings, the tree's
 * geometry and DETAIL sliders, the scope's sample, the board fitted, the inspector's pointer, hover and
 * selection, and for SYSTEM the snapshot's position and move (the array, its ribbons' lit lanes, the
 * pieces). Any change draws it again, and the log says why. While a hand keeps changing it (a drag, a
 * moving pointer over the tree) nothing is copied: after a copy that was never shown, the next copy waits
 * for one frame with nothing changed. Each still stretch logs one line: its frames, the part drawn and
 * shown from the texture (with held_texture = 0, drawn every frame). Under the window the scenes'
 * wall-clock motions (SYSTEM's live signals) stand still in the strips beside it until it closes. */
typedef enum { TALK_HELD_NONE, TALK_HELD_TREE, TALK_HELD_COVER, TALK_HELD_SYSTEM } TalkHeldKind;
typedef struct {
    int kind, slide, part, layer, board;
    unsigned entry, cuts, quality, geometry, samples;
    double timeline, clock;
    ViewOffset control;
    bool fit_whole;
    float detail[TREE_DETAIL_SLIDERS];
    InspectSeen inspect;
    char squares[64];           /* SYSTEM: the snapshot's position and move, as the scene shows them */
    int move_from, move_to;
} TalkHeldKey;
static struct {
    bool on;                    /* held_texture = 1 */
    Texture2D picture;          /* the part drawn once (id 0 until the first hold) */
    bool valid;                 /* picture holds the part for key */
    TalkHeldKey key, last;      /* what picture holds; what the last frame drew */
    bool wasted;                /* the last copy was never shown: the next waits for a still frame */
    TalkHeldKind kind;          /* this frame's still part (TALK_HELD_NONE: the slide moves) */
    bool use;                   /* this frame shows picture in place of drawing that part */
    unsigned shown_since;       /* frames shown from picture since it was copied */
    /* the still stretch now running: its slide and entry, frames, frames that drew the part, frames shown */
    TalkHeldKind stretch;
    int stretch_slide;
    unsigned stretch_entry, frames, draws, shown;
    unsigned long run_draws, run_shown; /* the run's, for the closing line */
} talk_held;

static const char *talk_held_name(TalkHeldKind kind)
{
    return kind == TALK_HELD_TREE ? "the tree window held" : kind == TALK_HELD_SYSTEM ? "the SYSTEM window held still"
                                                                                         : "under SOURCE CODE or PCB";
}

/* This frame's still part: COVER while SOURCE CODE or PCB covers any slide but the video, TREE while a
 * tree window does not run, SYSTEM while a SYSTEM window is held at its end and the scene's last draw
 * showed nothing that moves by itself (knob talk.held_system); never while the slide warms up, nor in the
 * pipeline's measurement modes. */
static TalkHeldKind talk_held_kind_of(const TalkSlide *s)
{
    if (tune.test_no_canvas || tune.test_no_scene || talk.play == TALK_WARMING) return TALK_HELD_NONE;
    if (talk.covered && s->kind != TALK_VIDEO) return TALK_HELD_COVER;
    if (talk_tree_slide(s) && talk.play != TALK_RUN) return TALK_HELD_TREE;
    if (talk_system_window(s) && talk.play == TALK_HELD && lab_quality("talk.held_system", 0) >= .5f && system_scene_still())
        return TALK_HELD_SYSTEM;
    return TALK_HELD_NONE;
}

/* What the part shows this frame (see above); false: the inspector has not settled it (a pick to come). */
static bool talk_held_key(TalkHeldKey *k, TalkHeldKind kind, const TalkSlide *s)
{
    memset(k, 0, sizeof *k);                /* the padding too: keys are compared whole */
    k->kind = kind;
    k->slide = talk.slide;
    k->part = talk.part;
    k->layer = talk_manual_layer;
    k->board = lab_output_board();
    k->entry = talk.entry;
    k->cuts = talk.cuts;
    k->quality = lab_quality_generation();
    k->geometry = tree_geometry_generation;
    k->samples = raster_view.samples;
    k->timeline = talk_timeline;
    k->clock = talk.clock;
    k->control = talk_control;
    k->fit_whole = tree_show_fit_whole;
    if (talk_tree_slide(s))
        for (int i = 0; i < tree_detail_slider_count() && i < TREE_DETAIL_SLIDERS; i++) k->detail[i] = tree_detail_slider(i).value;
    if (kind == TALK_HELD_SYSTEM) {         /* the array, its ribbons' lit lanes and the pieces show this position; no tree here */
        memcpy(k->squares, talk_snapshot.final_board, sizeof k->squares);
        k->move_from = talk_snapshot.move_from;
        k->move_to = talk_snapshot.move_to;
        return true;
    }
    return inspect_held_seen(&k->inspect);
}

/* Why the held part must be drawn again: the first thing it shows that changed. */
static const char *talk_held_why(const TalkHeldKey *was, const TalkHeldKey *now)
{
    if (was->slide != now->slide || was->entry != now->entry) return "a new slide (or the slide started again)";
    if (was->kind != now->kind) return now->kind == TALK_HELD_COVER ? "SOURCE CODE or PCB opened over it" : "SOURCE CODE or PCB closed";
    if (was->cuts != now->cuts || was->part != now->part) return "a cut inside the slide";
    if (memcmp(&was->control, &now->control, sizeof was->control) || was->layer != now->layer) return "the hand moved the camera or chose a layer";
    if (was->timeline != now->timeline || was->clock != now->clock) return "the slide's time moved";
    if (memcmp(&was->inspect, &now->inspect, sizeof was->inspect)) return "the pointer, the hover or the selection on the tree";
    if (memcmp(was->detail, now->detail, sizeof was->detail)) return "a DETAIL slider";
    if (was->quality != now->quality || was->fit_whole != now->fit_whole) return "the settings";
    if (was->geometry != now->geometry) return "new tree geometry";
    if (was->samples != now->samples) return "the scope's new sample";
    if (was->board != now->board) return "the board fitted";
    if (memcmp(was->squares, now->squares, sizeof was->squares) || was->move_from != now->move_from || was->move_to != now->move_to)
        return "the position on the board";
    return "the inspector settling";
}

/* The still stretch ends (the slide moves again, another slide, the window closed, the run's end): one line
 * with its count. */
static void talk_held_stretch_end(void)
{
    if (talk_held.stretch != TALK_HELD_NONE && talk_held.frames) {
        printf("Talk: held picture: %s, %s: %u frames, the part drawn %u time%s and shown from the texture %u time%s (held_texture = %d)\n",
               talk.deck->slide[talk_held.stretch_slide].id, talk_held_name(talk_held.stretch), talk_held.frames, talk_held.draws,
               talk_held.draws == 1 ? "" : "s", talk_held.shown, talk_held.shown == 1 ? "" : "s", talk_held.on ? 1 : 0);
        fflush(stdout);
    }
    talk_held.stretch = TALK_HELD_NONE;
    talk_held.frames = talk_held.draws = talk_held.shown = 0;
}

/* Once a frame before the slide is drawn (step 10), after everything that moves it: whether its still part
 * is shown from the picture or drawn (and maybe copied, talk_held_keep). */
static void talk_held_plan(const TalkSlide *s)
{
    TalkHeldKind kind = talk_held_kind_of(s);
    if (kind != talk_held.stretch || talk.slide != talk_held.stretch_slide || talk.entry != talk_held.stretch_entry) {
        talk_held_stretch_end();
        talk_held.stretch = kind;
        talk_held.stretch_slide = talk.slide;
        talk_held.stretch_entry = talk.entry;
        talk_held.wasted = false;               /* a new stretch copies at its first frame */
    }
    talk_held.kind = talk_held.on ? kind : TALK_HELD_NONE;
    talk_held.use = false;
    if (talk_held.kind != TALK_HELD_NONE) {
        TalkHeldKey key;
        talk_held_key(&key, kind, s);
        talk_held.use = talk_held.valid && !memcmp(&key, &talk_held.key, sizeof key);
        if (!talk_held.use && talk_held.valid && talk_held.shown_since) {
            printf("Talk: held picture: %s: drawn again after %u frame%s from the texture: %s\n", s->id, talk_held.shown_since,
                   talk_held.shown_since == 1 ? "" : "s", talk_held_why(&talk_held.key, &key));
            fflush(stdout);
        }
    }
    if (!talk_held.use && talk_held.valid) {
        talk_held.wasted = talk_held.shown_since == 0;
        talk_held.valid = false;
    }
    if (kind == TALK_HELD_NONE) return;
    talk_held.frames++;
    if (talk_held.use) {
        talk_held.shown++;
        talk_held.shown_since++;
        talk_held.run_shown++;
    } else {
        talk_held.draws++;
        talk_held.run_draws++;
    }
}

/* At the point of the frame where the still part is complete in the canvas (the canvas pass open): when
 * this frame drew that part and nothing in it is settling, the canvas is copied into the picture as it
 * is, with no draw and no blending (glCopyTexSubImage2D: the same bytes). TREE: just after the scene;
 * COVER: just after the slide's own picture, before the dissolve and the GUI. */
static void talk_held_keep(TalkHeldKind kind)
{
    if (talk_held.kind != kind || talk_held.use) return;
    if (kind == TALK_HELD_SYSTEM && !system_scene_still()) return;   /* this frame's scene showed something that moves */
    TalkHeldKey key;
    bool settled = talk_held_key(&key, kind, &talk.deck->slide[talk.slide]);
    bool still = !memcmp(&key, &talk_held.last, sizeof key);
    talk_held.last = key;
    if (!settled || (talk_held.wasted && !still)) return;
    if (!talk_held.picture.id) {
        talk_held.picture = (Texture2D){ rlLoadTexture(NULL, CW, CH, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1), CW, CH, 1,
                                         PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
        if (!talk_held.picture.id) { talk_held.on = false; printf("Talk: held picture: no texture could be made: drawn every frame\n"); return; }
        SetTextureFilter(talk_held.picture, TEXTURE_FILTER_POINT);
        printf("Talk: held picture: a %d x %d texture made for it (%.1f MB)\n", CW, CH, CW * CH * 4 / 1048576.0);
    }
    rlDrawRenderBatchActive();                  /* everything drawn so far is in the canvas */
    glBindTexture(GL_TEXTURE_2D, talk_held.picture.id);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, CW, CH);   /* from the canvas, the bound framebuffer */
    glBindTexture(GL_TEXTURE_2D, 0);
    talk_held.key = key;
    talk_held.valid = true;
    talk_held.wasted = false;
    talk_held.shown_since = 0;
}

/* In place of drawing the still part, when this frame shows the picture: opens the canvas pass with it, as
 * regular_begin leaves the pass (TREE) or as the slide's own picture leaves it before the dissolve (COVER),
 * and keeps up what drawing the scene also does each frame: the RFID scene's rate and its colour scale in
 * the state the link sends, the inspector's marks (they stand for this frame). True: the pass is open. */
static bool talk_held_shows(TalkHeldKind kind, LabSnapshot *state)
{
    if (!talk_held.use || talk_held.kind != kind) return false;
    if (state) {
        rfid_set_playback(state->playback_rate);
        if (state->phase == LAB_PHASE_RFID) state->rfid_delta_reference = rfid_delta_reference();
    }
    direct_frame = scene_in_canvas = false;     /* regular_end: a plain canvas pass */
    BeginTextureMode(canvas);
    ClearBackground(BLANK);                     /* nothing of the canvas is loaded; its depth is cleared */
    rlDisableColorBlend();                      /* copies, colour and alpha */
    canvas_image(talk_held.picture, 1);
    rlDrawRenderBatchActive();
    rlEnableColorBlend();
    if (tune.discard_depth && canvas.depth.id) lab_display_discard_depth();   /* the pass never reads or keeps it */
    if (talk_tree_slide(&talk.deck->slide[talk.slide])) inspect_held_frame();
    pass_done(PASS_SCENE);
    return true;
}

/* At the end of the run: the stretch's line, the run's count, the texture freed. */
static void talk_held_close(void)
{
    talk_held_stretch_end();
    if (talk_held.run_draws || talk_held.run_shown)
        printf("Talk: held pictures: %lu frames shown from the texture, %lu draws of a still part (held_texture = %d)\n",
               talk_held.run_shown, talk_held.run_draws, talk_held.on ? 1 : 0);
    if (talk_held.picture.id) rlUnloadTexture(talk_held.picture.id);
    talk_held.picture = (Texture2D){ 0 };
    talk_held.valid = talk_held.use = false;
}

/* ---- warming (spine.md 2.6.7) and the video slide (spine.md 2.8) ---- */

/* What a slide shows while its data warms up: a panel in the middle of area holding `what` (mono 30,
 * mint) over kit_warming's moving bar, and under them `source`, what it waits for (mono 22, muted), all
 * centred. Inside a kit block. */
static void talk_warming_card(Rectangle area, const char *what, const char *source)
{
    const TalkKit *k = kit();
    Rectangle card = { roundf(area.x + (area.width - 760) / 2), roundf(area.y + (area.height - 200) / 2), 760, 200 };
    kit_panel(card);
    float middle = card.y + 92;              /* kit_warming puts its words above this line and its bar under it; */
    kit_warming((Rectangle){ card.x, middle - 200, card.width, 400 }, what, talk_now - talk_started);   /* 400 tall: 30 px words */
    if (source && *source)
        kit_text_centered(k->mono, source, card.x + card.width / 2, card.y + 140, KIT_NOTE, k->muted);
}

/* At start, when the deck has a video slide: this display's copy of the video (show_video in the link
 * file, else show.h's default path), the decoder's view of it (show.c; it probes the file at once, in
 * the background), and the clock with config/talk.conf's video_start and video_end. */
static void talk_video_init(const TalkArgs *args)
{
    for (int i = 0; i < talk.deck->count; i++)
        if (talk.deck->slide[i].kind == TALK_VIDEO) talk_video_slide = i;
    if (talk_video_slide < 0) return;
    LabShowConfig config;
    lab_show_config_defaults(&config, true);
    if (args->link_config) lab_show_config_load(&config, args->link_config);
    snprintf(talk_video_file, sizeof talk_video_file, "%s", config.video);
    talk_video_view = lab_show_view_create(&config, CW, CH, "primary");
    uint32_t seed = ((uint32_t)time(NULL) << 8) ^ ((uint32_t)getpid() << 20);   /* as show.c's master: never a restarted run's epoch */
    talk_video_clock_init(&talk_video, talk_setting("video_start", 0), talk_setting("video_end", 30), seed);
    talk_video_share_init(&talk_video_second, seed ^ 0x80000000u);              /* another range than the slide's own epochs */
    const char *framed = getenv("LAB_TALK_VIDEO_FRAMED");
    talk_video_framed = framed && !strcmp(framed, "1");
    printf("Talk: the video slide %s: %s, %.2f to %.2f s of the file, %s\n", talk.deck->slide[talk_video_slide].id, talk_video_file,
           talk_video.show.video_start, talk_video.show.video_end,
           talk_video_framed ? "framed under the header band (LAB_TALK_VIDEO_FRAMED=1)" : "1:1 on the whole CRT under the floating buttons");
    fflush(stdout);
}

/* "0:00 TO 0:30" for the card: the part of the file the slide plays. */
static const char *talk_video_part(void)
{
    static char part[96];
    const char *name = strrchr(talk_video_file, '/');
    snprintf(part, sizeof part, "%s   %s TO %s", name ? name + 1 : talk_video_file, kit_clock(talk_video.show.video_start),
             kit_clock(talk_video.show.video_end));
    return part;
}

/* Why no picture came, in one sentence for the log and the not-available frame. */
static const char *talk_video_trouble(void)
{
    static char why[1400];
    double file = talk_video_view ? lab_show_view_video_seconds(talk_video_view) : 0;
    if (!(file > 0))
        snprintf(why, sizeof why, "%s is missing or cannot be read. tools/deploy.sh media copies the video files to the Pis.",
                 talk_video_file[0] ? talk_video_file : "The video file");
    else if (talk_video.show.video_start >= file)
        snprintf(why, sizeof why, "%s is %.1f s long; config/talk.conf asks for %.1f to %.1f s of it.", talk_video_file, file,
                 talk_video.show.video_start, talk_video.show.video_end);
    else
        snprintf(why, sizeof why, "%s: no picture %.0f s after its decoder started.", talk_video_file, TALK_VIDEO_PATIENCE);
    return why;
}

/* The decoder of this start has put a frame on screen: its frame number in show.c's note is 0 or more.
 * (show.c's own "ready" is also true when no decoder could be started at all.) */
static bool talk_video_frame_shown(void)
{
    char note[400];
    lab_show_view_note(talk_video_view, note, sizeof note);
    const char *frame = strstr(note, "video_frame=");
    return frame && atol(frame + strlen("video_frame=")) >= 0;
}

/* The decoder follows the clock once (show.c), and says whether the clock's frame is on screen. */
static void talk_video_follow(void)
{
    talk_video_stage = lab_show_view_update(talk_video_view, &talk_video.show, link_now_us());
    double file = lab_show_view_video_seconds(talk_video_view);
    talk_video_up = talk_video.show.active && file > talk_video.show.video_start && lab_show_view_ready(talk_video_view, &talk_video.show) &&
                    (talk_video_shown || (talk_video_shown = talk_video_frame_shown()));
}

/* For pictures only (a script or --capture): after a seek the decoder needs a moment at the new place
 * (0.1 to 0.2 s on this Mac), so the frame waits for it, at most 3 s, and a picture taken after the seek
 * shows the time it asked for. A presenter's talk never waits here. */
static void talk_video_wait_frame(void)
{
    double started = GetTime();
    while (!talk_video_up && GetTime() - started < 3) {
        WaitTime(0.002);
        talk_video_follow();
    }
    printf("Talk: the video's frame at %.2f s %s %.0f ms after its decoder started (a run that takes pictures waits for it)\n",
           talk_video.show.base_seconds, talk_video_up ? "up" : "still not up", 1000 * (GetTime() - started));
    fflush(stdout);
    talk_video_told = talk_video_up;
}

/* The video slide's forced swap: the video shows what the first adapter board did (its resistors in the
 * reverse order). From the slide's entry both CRTs show their boards swapped (nothing changes when the
 * presenter swapped them already, SWAP BOARDS in COLOR on the slide before), 5 s into the video as
 * fitted, at 10 s swapped again, from 15 s as fitted to the end (talk.clock: the video's seconds; it
 * waits at 0 while the video warms up). Leaving the slide ends it at once, so the next slide is always
 * right; the end also puts back a vga.conf the presenter's swap rewrote (lab_output_force_end). */
#define TALK_SWAP_STRETCH 5.0          /* seconds of each of the three stretches: swapped, as fitted, swapped */
static int talk_swap_shown = -1;       /* the video slide's force now: 1 swapped, 0 as fitted, -1 none */
static bool talk_swap_over;            /* this entry's sequence has ended: the boards stay as fitted */
static void talk_video_swap(const TalkSlide *s, bool entered)
{
    bool on = s->kind == TALK_VIDEO;
    if (entered) talk_swap_over = false;
    if (on && !talk_swap_over && talk.clock < 3 * TALK_SWAP_STRETCH) {
        int swapped = talk.clock < TALK_SWAP_STRETCH || talk.clock >= 2 * TALK_SWAP_STRETCH;
        if (swapped != talk_swap_shown) {
            lab_output_force_swap(swapped);
            printf("Talk: video: the boards %s at %.2f s of the video\n", swapped ? "SWAPPED" : "as fitted", talk.clock);
            fflush(stdout);
            talk_swap_shown = swapped;
        }
        return;
    }
    bool ends = (on && !talk_swap_over) || talk_swap_shown >= 0;   /* (also a seek past 15 s: the board file) */
    if (on) talk_swap_over = true;
    if (!ends) return;
    lab_output_force_end();
    if (talk_swap_shown >= 0)
        printf("Talk: video: the swap is over (%s): both CRTs as fitted\n", on ? "after 15 s of the video" : "the slide was left");
    fflush(stdout);
    talk_swap_shown = -1;
}

/* Once a frame, after the slide's entry: the clock follows the slide engine (talk_loop_rules.c), the
 * decoder follows the clock (show.c, which also stops it a second after the slide is left), and the log
 * says how long each new start took to show its first frame, or that none came. A neighbour of the video
 * slide that has been up for 2 s starts the decoder paused on the first frame, so the slide opens on a
 * picture. A seek on the slide, once its video is up, waits for its frame when the run takes pictures. */
static void talk_video_frame(const TalkSlide *s, bool entered, double dt)
{
    talk_video_swap(s, entered);
    if (!talk_video_view) return;
    bool on = s->kind == TALK_VIDEO;
    int away = talk.slide - talk_video_slide;
    unsigned restarts = talk_video.restarts;
    TalkVideoFrame frame = { on, !on && (away == 1 || away == -1) && talk.wall >= TALK_VIDEO_PREROLL, on && entered, talk.entry,
                             talk.clock, dt, talk.play == TALK_RUN && !talk.covered, talk.play == TALK_HELD, link_now_us() };
    talk_video_clock_step(&talk_video, &frame);
    bool restarted = talk_video.restarts != restarts;
    if (restarted) {
        talk_video_asked = talk_now;
        talk_video_told = talk_video_shown = false;
        printf("Talk: the video's decoder starts at %.2f s of its part%s\n", talk_video.show.base_seconds,
               on ? "" : ", paused on that frame (its neighbour has been up 2 s)");
    }
    talk_video_follow();
    if (restarted && on && !entered && talk_video.warm && (talk_script_running() || talk_preview)) talk_video_wait_frame();
    if (talk_video_told || !talk_video.show.active) return;
    double file = lab_show_view_video_seconds(talk_video_view);
    if (talk_video_up) {
        printf("Talk: the video's first frame up %.0f ms after its decoder started (the file: %.1f s%s)\n", 1000 * (talk_now - talk_video_asked),
               file, file + 1e-3 < talk_video.show.video_end ? ", shorter than video_end: it ends on its last frame" : "");
        talk_video_told = true;
    } else if (on && talk_now - talk_video_asked > TALK_VIDEO_PATIENCE) {
        printf("Talk: no picture of the video %.0f s after its decoder started: %s\n", TALK_VIDEO_PATIENCE, talk_video_trouble());
        talk_video_told = true;
    }
    fflush(stdout);
}

/* The video slide shown 1:1 on the whole CRT under the floating GUI (TALK_FULL, ruling 54), not framed
 * under the header band (LAB_TALK_VIDEO_FRAMED=1). On a TALK_CLEAN row its GUI is gone from the slide's
 * first frame (talk_clean_step): the floating header would cut the video's own caption at its top left. */
static bool talk_video_whole(const TalkSlide *s)
{
    return s->kind == TALK_VIDEO && (s->flags & TALK_FULL) && !talk_video_framed;
}

/* The slide's data is warm (spine.md 2.6.7): the video slide has its first frame up; an RFID window's
 * baked field is not still loading (rfid_field_state, lane hw-scene). Until then the engine holds the
 * slide at its start (TALK_WARMING), and the slide shows its warming card. */
static bool talk_ready(const TalkSlide *s)
{
    if (s->kind == TALK_VIDEO) return talk_video_view && talk_video_clock_ready(&talk_video, talk.entry, talk_video_up);
    if (s->kind == TALK_WINDOW && s->window[0].scene == TALK_RFID) return rfid_field_state() != 1;
    return true;
}

/* The video slide (spine.md 2.8, ruling 54): the picture 1:1 on the whole canvas under the floating
 * buttons, as the old show drew it (in black bars should a file not fill it); framed, inside the scene's
 * rectangle under the header band (1373 x 1030 at x 113 for this 4:3 file), its side strips in the
 * background colour. While no picture is up: the warming card, then after 4 s the not-available frame
 * naming the file. Then the dissolve and the GUI. */
static RenderTexture2D talk_draw_video(const TalkSlide *s, const TalkGuiFrame *gui)
{
    bool whole = talk_video_whole(s);
    Rectangle area = whole ? (Rectangle){ 0, 0, CW, CH } : (Rectangle){ 0, SCENE_Y, CW, SH };
    BeginTextureMode(canvas);
    ClearBackground(whole && talk_video_up ? BLACK : bg);
    if (talk_video_up && whole) {
        lab_show_view_draw(talk_video_view, &talk_video.show, talk_video_stage, CW, CH);
    } else if (talk_video_up) {
        lab_display_begin_region(canvas, 0, SCENE_Y, CW, SH);
        lab_show_view_draw(talk_video_view, &talk_video.show, talk_video_stage, CW, SH);
        lab_display_end_region(canvas);
    } else {
        Rectangle safe = { 0, SCENE_Y, CW, SH };
        kit_begin(0, 0);
        if (!talk_video_view || (talk_video_asked >= 0 && talk_now - talk_video_asked > TALK_VIDEO_PATIENCE)) {
            kit_missing((Rectangle){ 64, SCENE_Y + 64, CW - 128, SH - 128 }, "The video", talk_video_trouble());
        } else {
            talk_warming_card(safe, "STARTING THE VIDEO", talk_video_part());
        }
        kit_end();
    }
    talk_dissolve(area, false);
    talk_gui_draw(gui);
    EndTextureMode();
    return canvas;
}

/* Once a frame on the link: the video's schedule goes to the second display only while the presenter has
 * taken it over on the video slide (its companion, TALK_COMPANION_VIDEO): it then plays its own copy of
 * the video at the same clock, as in the old show's interlude, joining a playing video on a frame held
 * a moment ahead (talk_video_share_step) instead of after show.c's 2 s lead. Otherwise it is sent as
 * off, and the second CRT keeps the visitor's game. */
static void talk_video_share(const TalkSlide *s)
{
    static bool shared;
    bool share = talk_video_view && s->kind == TALK_VIDEO && s->companion == TALK_COMPANION_VIDEO && talk.second_slide;
    LinkShow sent = talk_video_share_step(&talk_video_second, &talk_video, share, link_now_us());
    link_master_show(&sent);
    if (share != shared) {
        if (share && talk_video_second.holding)
            printf("Talk: the video plays on the second display too: it starts on %.2f s of its part, held until this CRT is there "
                   "(%.1f s), then runs in step\n", talk_video_second.hold_at, TALK_VIDEO_JOIN_LEAD);
        else
            printf("Talk: %s\n", share ? "the video plays on the second display too" : "the video is no longer sent to the second display");
        fflush(stdout);
        shared = share;
    }
}

/* The scenes as the slide wants them: the SYSTEM scene's options for it (or the show's picture), the RFID
 * scene without its own toggles. Returns the options. Every entry, and the warm-up's draw of each slide. */
static const SystemTalk *talk_scene_setup(const TalkSlide *s)
{
    const SystemTalk *options = talk_scene_options_of(s);
    system_scene_talk(NULL);
    if (options) system_scene_talk(options);
    talk_hide = options ? options->hide : 0;
    rfid_set_toggles(false);
    return options;
}

/* The slide's page (or overlay page) starts again: its enter(), given the snapshot of the last frame. */
static void talk_page_enter(const TalkSlide *s)
{
    const TalkPage *page = talk_page_of(s);
    if (page && page->enter) {
        TalkPageContext ctx = talk_context(s, &talk_snapshot, 0, (Vector2){ -10000, -10000 }, false);
        page->enter(&ctx);
    }
}

/* The SYSTEM scene's CRT glass for the slide just entered (deck_hw.md 2.11): the finale shows on it the frame
 * that was on the CRT just before (talk_frozen_texture: the frame kept at this entry), so the slide opens on
 * the real picture inside the model's glass and pulls back from it; every other slide, and a finale with no
 * frame before it, shows the opening (main.c's talk_glass id 0). The glass's small mipmapped copy, which the
 * scene draws only once the glass is under system.glass_mips_px wide (about 5 s into the finale's pull-back),
 * is made from the same picture: for the finale a second after the entry (talk_glass_follow), so its copy
 * stays out of the entry's frame and its dissolve; the opening's at once. */
#define TALK_GLASS_COPY_AFTER 1.0      /* seconds after the finale's entry its glass's small copy is made */
static double talk_glass_copy_at = -1;
static void talk_glass_for(const TalkSlide *s)
{
    Texture2D glass = !strcmp(s->id, "finale") ? talk_frozen_texture() : (Texture2D){ 0 };
    talk_glass_copy_at = -1;
    if (!glass.id && !talk_glass.id) return;                      /* the opening stays */
    talk_glass = glass;
    if (glass.id) talk_glass_copy_at = talk_now + TALK_GLASS_COPY_AFTER;
    else system_scene_glass_picture(opening.texture);
    printf("Talk: %s: the CRT glass shows %s\n", s->id, glass.id ? "the frame on the CRT just before the slide" : "the opening again");
    fflush(stdout);
}

/* Once a frame: the finale's glass gets its small copy when it is due. */
static void talk_glass_follow(void)
{
    if (talk_glass_copy_at < 0 || talk_now < talk_glass_copy_at) return;
    talk_glass_copy_at = -1;
    if (talk_glass.id) system_scene_glass_picture(talk_glass);
}

/* A slide is entered or restarted (spine.md 2.6.8): the scenes' options back to the show's, then a
 * SYSTEM slide's own (deck_hw.md section 3 need 1: none leaks into the next slide), the hand's camera
 * and layer, the SYSTEM focus, the tree's selection, glide and wheel point cleared, the second display
 * told to resync (and to close its explorer), the scope's raster due for a new sample, the PCB window
 * told which slide is up, the page's own enter. First of all the frame on the CRT is kept (but on the
 * run's first slide): the new slide dissolves in over it, and its page may ask for it in enter
 * (talk_frozen_texture). The state file follows the slide in talk_state_follow. */
static void talk_enter(void)
{
    const TalkSlide *s = &talk.deck->slide[talk.slide];
    if (talk_entered_once) {
        talk_freeze(&talk_frozen);
        talk_frozen_valid = true;
        talk_fade_from(&talk_frozen, talk_now);
        const char *dump = getenv("LAB_TALK_FROZEN_DUMP");   /* for review: what talk_frozen_texture gives this slide */
        if (dump && *dump) {
            char path[1024];
            snprintf(path, sizeof path, "%s_kept_for_%s.png", dump, s->id);
            save_canvas(talk_frozen, path);
        }
    }
    talk_entered_once = true;
    talk_glass_for(s);
    const SystemTalk *options = talk_scene_setup(s);
    talk_hand_reset();
    system_scene_set_focus(-1, 0);
    inspect_clear();
    tree_explore_tween.active = false;
    tree_explore_pick_cache.valid = false;
    talk_navigation++;
    talk_resume++;
    talk_entry_cuts = talk.cuts;
    talk_seen_part = -1;
    talk_entry_samples = raster_view.samples;
    pcb_view_slide(s->id);
    talk_page_enter(s);
    char scene[160] = "";
    if (options) {
        static const char *const parts[5] = { "panel+strip", "names", "pin-labels", "live-tags", "cable-labels" };   /* SYSTEM_HIDE_* bits */
        int n = snprintf(scene, sizeof scene, "; SYSTEM options:%s", options->hide ? " hide" : "");
        for (int i = 0; i < 5 && n > 0 && (size_t)n < sizeof scene; i++)
            if (options->hide & (1u << i)) n += snprintf(scene + n, sizeof scene - (size_t)n, " %s", parts[i]);
        if (n > 0 && (size_t)n < sizeof scene && options->min_text_px > 0) n += snprintf(scene + n, sizeof scene - (size_t)n, ", labels >= %.0f px", options->min_text_px);
        if (n > 0 && (size_t)n < sizeof scene && options->adapter_seated) n += snprintf(scene + n, sizeof scene - (size_t)n, ", adapter seated");
        if (n > 0 && (size_t)n < sizeof scene && options->all_links) snprintf(scene + n, sizeof scene - (size_t)n, ", every link lit");
    }
    printf("Talk: slide %d/%d %s (%s%s)\n", talk.slide + 1, talk.deck->count, s->id, talk_kind_name(s->kind), scene);
    fflush(stdout);
}

/* What the second display is told: the player's game, or while the presenter's override is on the slide's
 * own view (the presentation card where it has none: talk_second_view), and the slide's clock as a base and
 * a rate. */
static LabSecond talk_second(const TalkSlide *s)
{
    LabSecond second = { 0 };
    TalkSecondView shown = talk_second_view(s->companion, talk.second_slide);
    second.view = shown.view;
    second.companion = shown.companion;
    second.epoch = talk.second_epoch;
    second.base_us = link_now_us();
    second.base_seconds = talk.clock;
    second.rate = talk.play == TALK_RUN && !talk.covered ? talk_speed(&talk) : 0;   /* the slide clock's pace */
    second.slide = talk.slide;
    second.slides = talk.deck->count;
    snprintf(second.slide_id, sizeof second.slide_id, "%s", s->id);
    return second;
}

/* A tree, RFID or SCAN window (spine.md 2.6.3): the old scene at this frame's timeline through
 * main.c's own first part (regular_begin: the scene, then the canvas pass opened with it), the
 * slide's overlay page over it (or the not-available card, when its data is missing; the warming
 * card while an RFID window waits for its baked field), the dissolve over the scene's rectangle, the
 * talk's header and footer, then what the show also lays over these scenes: the DETAIL panel and the
 * tree inspector's marks, or SCAN's copper layer buttons. */
static RenderTexture2D talk_draw_regular(const TalkPage *page, const TalkPageContext *ctx, const TalkGuiFrame *gui, LabSnapshot *state)
{
    if (!talk_held_shows(TALK_HELD_COVER, state)) {          /* (the slide's held picture under SOURCE CODE or PCB) */
        if (!talk_held_shows(TALK_HELD_TREE, state)) {        /* (the held tree's picture) */
            if (!regular_begin(talk_timeline, talk_control, state)) return scene;  /* pipeline.test_no_canvas (measurement only) */
            talk_held_keep(TALK_HELD_TREE);
        }
        const TalkTiming *timing = &talk.timing[talk.slide];
        kit_begin(0, SCENE_Y);
        if (!timing->usable) kit_missing((Rectangle){ 64, 64, CW - 128, SH - 128 }, ctx->slide->title, timing->why);
        else if (page && page->overlay) page->overlay(ctx);
        if (talk.play == TALK_WARMING && state->phase == LAB_PHASE_RFID)
            talk_warming_card((Rectangle){ 0, 0, 1080, 944 }, "LOADING THE FIELD RECORDING", "baked field: visual_lab/assets/rfid_bake/");
        kit_end();
        talk_held_keep(TALK_HELD_COVER);
    }
    talk_dissolve((Rectangle){ 0, SCENE_Y, CW, SH }, true);
    talk_gui_draw(gui);
    if (state->phase == LAB_PHASE_TREE) {
        tree_ui_draw_panel(curves_mouse);
        inspect_draw_overlay();
    } else if (state->phase == LAB_PHASE_SCAN) {
        scan_layer_buttons(state);
    }
    regular_end();
    return canvas;
}

/* ---- the SYSTEM tour (spine.md 2.6.3, 2.6.4) ---- */

/* fade: the dissolve is drawn; marks: the scope's marks for that channel (-1 RGB, 0-2 one colour). Neither
 * is in the scope's sample, which reads the picture itself. */
typedef struct { const TalkPage *page; const TalkPageContext *ctx; const TalkGuiFrame *gui; bool fade, marks; int channel; } TalkSystemFrame;

/* The scope's marks (the show's are drawn last, main.c): the adapter's lit LEDs and the raster cursor with
 * its read-out; on a slide that hides the scene's strip the read-out's backing fits its words. */
static void talk_scope_marks(LabSnapshot *state, int channel)
{
    system_scene_led_overlay(state, CW, CH, talk_control.orbit_x, talk_control.orbit_y, talk_control.zoom);
    if (talk_hide & SYSTEM_HIDE_HUD) vga_signal_draw_cursor_fitted(&raster_view.telemetry, channel, mono);
    else vga_signal_draw_cursor(&raster_view.telemetry, channel, mono);
}

/* The SYSTEM picture with the talk's parts in place of the show's (system_chrome): the scene, its glow
 * and the cross-fades (system_begin), the scope's marks while its raster shows (part of the slide, so
 * under its captions and the GUI: the cursor's walk crosses the floating buttons and the footer), the
 * slide's overlay page on the whole canvas (or the not-available card), the dissolve over the whole
 * canvas, the talk's floating buttons and footer, the pass closed.
 * The two rectangles the GUI draws translucent over the scene are made opaque first (kit_flatten), so
 * the scene's own alpha does not darken them on the CRT (spine.md 2.6.3, V4). Also the scope's draw for
 * its sample (raster_update), without the dissolve: the scope samples the slide's own picture. */
static void talk_system_picture(LabSnapshot *state, void *with)
{
    const TalkSystemFrame *f = with;
    TalkHeldKind held = talk_held.kind == TALK_HELD_SYSTEM ? TALK_HELD_SYSTEM : TALK_HELD_COVER;   /* the slide's own picture */
    if (f->fade && talk_held_shows(held, NULL)) {    /* the frame's own draw, held still or under SOURCE CODE or PCB */
        if (mono_canvas) lab_mono_ui_begin(mono_colour);        /* the GUI in the scope's colour, as system_begin leaves it */
    } else {
        if (!system_begin(talk_control, state)) return;        /* pipeline.test_no_canvas (measurement only) */
        if (f->marks) talk_scope_marks(state, f->channel);
        kit_flatten((Rectangle){ 464, 17, 1108, 62 });           /* the floating buttons' backing (CONTRACT.md 5.4) */
        kit_flatten((Rectangle){ 0, 1126, CW, CH - 1126 });      /* the footer */
        const TalkTiming *timing = &talk.timing[talk.slide];
        kit_begin(0, 0);
        if (!timing->usable) kit_missing((Rectangle){ 64, SCENE_Y + 64, CW - 128, SH - 128 }, f->ctx->slide->title, timing->why);
        else if (f->page && f->page->overlay) f->page->overlay(f->ctx);
        kit_end();
        if (f->fade) talk_held_keep(held);
    }
    if (f->fade) talk_dissolve((Rectangle){ 0, 0, CW, CH }, true);
    talk_gui_draw(f->gui);
    system_end();
}

/* A SYSTEM window: first the scope's sample when its raster shows (SYSTEM 68 to 110: raster_update draws
 * the frame once without the scope's marks and reads it back; keyed on the slide's entry, so it is taken
 * once each time the slide is entered and a loop's wrap keeps it, ruling 62), then the picture with the
 * scope's LED overlay and cursor inside it, and the scope's one-colour pass when it shows a single
 * channel. *scope and *segment: what the link sends of the sample. Returns the target that holds the
 * frame for the CRT. */
static RenderTexture2D talk_draw_system(const TalkPage *page, const TalkPageContext *ctx, const TalkGuiFrame *gui,
                                        LabSnapshot *state, bool single, bool *scope, int *segment)
{
    TalkSystemFrame frame = { page, ctx, gui, false, false, -1 };
    unsigned samples = raster_view.samples;
    int channel;
    *scope = raster_update(state, talk.entry, single, talk_system_picture, &frame, &channel, segment);
    frame.fade = true;
    frame.marks = *scope;
    frame.channel = channel;
    if (raster_view.samples != samples) {
        static const char *const passes[4] = { "red", "green", "blue", "RGB" };
        printf("Talk: %s: the scope's raster sampled at SYSTEM %.3f s (%s pass), sample %u of this entry\n", ctx->slide->id,
               state->phase_time, *segment >= 0 && *segment < 4 ? passes[*segment] : "?", raster_view.samples - talk_entry_samples);
        fflush(stdout);
    }
    mono_canvas = channel >= 0 && !tune.test_no_canvas && lab_quality("pipeline.mono_in_canvas", 0) > .5f && lab_glow_can_mono();
    if (mono_canvas) mono_colour = vga_signal_color(state->phase_time);
    talk_system_picture(state, &frame);
    RenderTexture2D displayed = canvas;
    if (channel >= 0 && !mono_canvas) {
        lab_color_present(canvas, color_frame, vga_signal_color(state->phase_time));
        displayed = color_frame;
    }
    mono_canvas = false;
    if (tune.test_no_canvas && *scope) {   /* no canvas pass (measurement only): the marks over the scene, as before */
        BeginTextureMode(system_frame);
        talk_scope_marks(state, channel);
        EndTextureMode();
    }
    if (tune.test_no_canvas) displayed = system_frame;
    return displayed;
}

/* Step 10 of the frame: the slide's picture with its dissolve and the GUI. A tree, RFID or SCAN window, a
 * SYSTEM window, the video, or a page (its own whole canvas on a TALK_FULL row, else under the header band).
 * Returns the target that holds the frame for the CRT; *scope and *segment: the scope's sample, for the link.
 * The loop draws every frame with it, and the warm-up each slide once at its start and at its end. */
static RenderTexture2D talk_draw_slide(const TalkSlide *slide, const TalkPage *page, const TalkPageContext *ctx, const TalkGuiFrame *gui,
                                       LabSnapshot *state, bool single, bool *scope, int *segment)
{
    *scope = false;
    *segment = -1;
    if (talk_regular_window(slide)) return talk_draw_regular(page, ctx, gui, state);
    if (talk_system_window(slide)) return talk_draw_system(page, ctx, gui, state, single, scope, segment);
    if (slide->kind == TALK_VIDEO) return talk_draw_video(slide, gui);
    bool whole = (slide->flags & TALK_FULL) != 0;
    if (!talk_held_shows(TALK_HELD_COVER, NULL)) {           /* (the page's held picture under SOURCE CODE or PCB) */
        BeginTextureMode(canvas);
        ClearBackground(bg);
        kit_begin(0, whole ? 0 : SCENE_Y);
        const TalkTiming *timing = &talk.timing[talk.slide];
        if (slide->kind != TALK_PAGE) talk_page_stub(ctx);       /* a window with no scene: a deck mistake */
        else if (page && page->draw && timing->usable) page->draw(ctx);
        else kit_missing((Rectangle){ 64, 64, CW - 128, SH - 128 }, slide->title,
                         !page ? "no page with this slide's id" : timing->why[0] ? timing->why : page->needs ? page->needs : "");
        kit_end();
        talk_held_keep(TALK_HELD_COVER);
    }
    talk_dissolve(whole ? (Rectangle){ 0, 0, CW, CH } : (Rectangle){ 0, SCENE_Y, CW, SH }, false);
    talk_gui_draw(gui);
    EndTextureMode();
    return canvas;
}

/* ---- the second display's time (CONTRACT.md 5.14, ruling 15) ---- */

/* The fixed moment of its phase the playing window gives the second display (its second_time), or 0. */
static double talk_second_fixed(const TalkSlide *s)
{
    if (s->kind != TALK_WINDOW || talk.part < 0 || talk.part > 1 || !(s->second_time[talk.part] > 0)) return 0;
    const TalkTiming *t = &talk.timing[talk.slide];
    return fmin(s->second_time[talk.part], phase_duration(t->phase) - 1e-4);
}

/* What the link publishes. While the playing window has a second_time, the second display is given that
 * moment, still (rate 0): input_live's live view never sees its time run backwards, vga_adapter's first
 * window shows the scope waiting (no sample is sent with it). The picture on this CRT stays at the true
 * time. Otherwise the frame's own state. */
static const LabSnapshot *talk_published(const TalkSlide *s, const LabSnapshot *state)
{
    static LabSnapshot fixed;
    double at = talk_second_fixed(s);
    if (!(at > 0)) return state;
    fixed = *state;
    fixed.time = phase_start(fixed.phase) + at;
    fixed.phase_time = at;
    fixed.playback_rate = 0;
    return &fixed;
}

/* One log line a cut the engine counted (a jump inside the slide's windows, which the second display
 * resyncs to and lane loop-c dissolves): into the second window, the last window starting again, or a
 * cycle (TALK_END_CYCLE) back into its first window. */
static void talk_log_cut(const TalkSlide *s)
{
    static const char *const scene_names[4] = { "TREE", "RFID", "SCAN", "SYSTEM" };
    const char *scene = s->kind == TALK_WINDOW ? scene_names[talk.timing[talk.slide].phase & 3] : "slide";
    bool changed = s->kind == TALK_WINDOW && talk.part != talk_seen_part;
    printf("Talk: %s: cut %u of this entry, %s, at %s %.4f s\n", s->id, talk.cuts - talk_entry_cuts,
           changed ? (talk.part ? "into window 2" : "back into window 1") : "the last window starts again", scene, talk.position);
    fflush(stdout);
}

/* One log line each time the playing window changes (an entry, a chained window): what the second
 * display is given while it plays. */
static void talk_log_second(const TalkSlide *s)
{
    if (s->kind != TALK_WINDOW || talk.part == talk_seen_part) return;
    static const char *const scene_names[4] = { "TREE", "RFID", "SCAN", "SYSTEM" };
    const TalkTiming *t = &talk.timing[talk.slide];
    const char *scene = scene_names[t->phase & 3], *way = s->end == TALK_END_PINGPONG && talk.part == t->parts - 1 ? "<>" : ">";
    double fixed = talk_second_fixed(s);
    if (fixed > 0)
        printf("Talk: %s window %d (%s %.2f %s %.2f s): the second display is given %s %.4f s at rate 0 (second_time)\n",
               s->id, talk.part + 1, scene, t->begin[talk.part], way, t->end[talk.part], scene, fixed);
    else
        printf("Talk: %s window %d (%s %.2f %s %.2f s): the second display follows this window's own time\n",
               s->id, talk.part + 1, scene, t->begin[talk.part], way, t->end[talk.part]);
    fflush(stdout);
}

/* ---- the presenter's hand on a 3D window (spine.md 2.9.6; the show's gestures, main.c) ---- */

static bool talk_keys_blocked;          /* this frame's key block of the tools (step 4), given back after the tree's wheel */

/* A gesture holds the slide where it is: as a pause, until P (talk_hold_for_hand). One log line a hold. */
static void talk_hand_hold(const char *what)
{
    if (!(talk.manual && talk.user_paused)) {
        printf("Talk: %s: %s; the slide holds until it is resumed\n", talk.deck->slide[talk.slide].id, what);
        fflush(stdout);
    }
    talk_hold_for_hand(&talk);
}

/* The scene's copper layer buttons are on screen: SCAN's row the talk draws (scan_layer_buttons), RFID's
 * own row, the SYSTEM panel's only where the slide keeps that panel (talk_scene_options). */
static bool talk_layer_buttons(int phase)
{
    return phase == LAB_PHASE_SCAN || phase == LAB_PHASE_RFID || (phase == LAB_PHASE_SYSTEM && !(talk_hide & SYSTEM_HIDE_HUD));
}

/* The slide that shows a board a click picked (system_scene_pick's SYS_* or SYS_COUNT + an RFID board): a
 * board of the SYSTEM tour, the window holding the moment the show seeks to for it (lab_select_board_at,
 * navigation.h); an RFID board, the first slide on the RFID scene. -1: no slide shows it. */
static int talk_board_slide(int selection)
{
    double time = 0;
    bool paused = false;
    uint32_t generation = 0;
    if (!lab_select_board_at(selection, TREE_SECONDS, &time, &paused, &generation)) return -1;
    if (phase_at(time) == LAB_PHASE_SYSTEM) return talk_deck_slide_at_system(talk.deck, time - phase_start(LAB_PHASE_SYSTEM));
    for (int i = 0; i < talk.deck->count; i++)
        if (talk.deck->slide[i].kind == TALK_WINDOW && talk.deck->slide[i].window[0].scene == TALK_RFID) return i;
    return -1;
}

/* A click without a drag. On the tree it selects the node under the pointer (the inspector; the state
 * carries the selection, inspect_frame_end). On a board of the SYSTEM tour or the scan it does nothing unless board_click_jumps
 * is 1 (ruling 17: a stray click must not move a live talk); then the deck goes to the slide that shows
 * that board. */
static void talk_scene_click(int phase, Vector2 mouse, Vector2 at)
{
    if (phase == LAB_PHASE_TREE) {
        if (inspect_click()) talk_hand_hold("a node of the tree is selected");
        return;
    }
    if ((phase != LAB_PHASE_SYSTEM && phase != LAB_PHASE_SCAN) || talk_setting("board_click_jumps", 0) < .5) return;
    LabSnapshot pick = snapshot_at(talk_timeline, true, 1);
    pick.manual_layer = talk_manual_layer;
    int selected = -1;
    if (phase == LAB_PHASE_SYSTEM) {
        selected = system_scene_pick(&pick, CW, CH, talk_control.orbit_x, talk_control.orbit_y, talk_control.zoom, mouse);
    } else {
        int module = full_board_pick(&pick, CW, SH, talk_control.orbit_x, talk_control.orbit_y, talk_control.zoom, at);
        if (module >= 0) selected = SYS_COUNT + module;
    }
    int slide = talk_board_slide(selected);
    if (slide < 0 || slide == talk.slide) return;
    printf("Talk: %s: a click on %s goes to the slide that shows it, %s (board_click_jumps = 1)\n", talk.deck->slide[talk.slide].id,
           system_scene_selection_name(selected), talk.deck->slide[slide].id);
    fflush(stdout);
    talk_goto(&talk, slide);
}

/* Once a frame, after the commands (spine.md 2.5 step 7). On a 3D window: a drag orbits, Shift+drag pans,
 * the wheel zooms (on the tree toward the pointer, through tree_explore_input with every key blocked: the
 * tree's own keys are the talk's), a click on a copper layer button shows that layer, a click without a
 * drag is talk_scene_click's. Each gesture holds the slide. A new press or a turn of the wheel reaches the
 * scene only while no tool window has the mouse; a drag goes on while its button is down (the input shim
 * hides the button when a tool really takes it). Nothing reaches the scene while SOURCE CODE or PCB covers
 * the slide, or while the help or quit card is up. The tree inspector gets the pointer every frame. */
static void talk_scene_input(const TalkSlide *s, bool mouse_free, double dt)
{
    const TalkTiming *timing = &talk.timing[talk.slide];
    bool window = s->kind == TALK_WINDOW && timing->usable;
    bool usable = window && !talk.covered && !talk_help_card && !talk_quit_card, free = usable && mouse_free;
    int phase = window ? timing->phase : -1;
    Vector2 mouse = lab_display_mouse();
    Vector2 at = { mouse.x, mouse.y - (phase == LAB_PHASE_SYSTEM ? 0 : SCENE_Y) };     /* the scene's own pixels */
    bool click = free && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    bool down = usable && IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    bool released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    bool layer_hit = false;
    if (click && phase != LAB_PHASE_TREE && talk_layer_buttons(phase))
        for (int i = 0; i <= 4; i++)
            if (CheckCollisionPointRec(mouse, layer_rect(phase, i))) {
                talk_manual_layer = i;
                layer_hit = true;
                talk_hand_hold(i ? TextFormat("copper layer L%d is shown", i) : "all copper layers are shown");
            }
    bool in_scene = free && at.x >= 0 && at.x < CW && mouse.y < 1126 && at.y >= 0;
    bool area = in_scene && !layer_hit && at.y > (phase == LAB_PHASE_SYSTEM ? 185 : phase == LAB_PHASE_SCAN ? 55 : 0) &&
                (phase != LAB_PHASE_RFID || (at.x < 1080 && at.y > 100 && at.y < 944));
    if (area && click) {
        talk_drag_candidate = true;
        talk_drag_start = mouse;
    }
    if (talk_drag_candidate && down && !talk_dragging && Vector2Distance(mouse, talk_drag_start) > 5) {
        talk_dragging = true;
        talk_hand_hold(shift ? "the hand pans the camera" : "the hand turns the camera");
    }
    if (talk_dragging && down) {
        Vector2 d = lab_display_delta();
        if (shift) {
            float span = phase == LAB_PHASE_SYSTEM ? CH : phase == LAB_PHASE_RFID ? 860 : phase == LAB_PHASE_SCAN ? SH - 210 : SH;
            lab_camera_pan(&talk_control, -d.x / span, d.y / span);
        } else {
            talk_control.orbit_x += d.x * .0025f;
            talk_control.orbit_y = Clamp(talk_control.orbit_y + d.y * .0025f, -1.2f, 1.2f);
        }
    }
    if (phase == LAB_PHASE_TREE && have_trace) {
        lab_input_block_keys(true);
        bool moved = tree_explore_input(talk_scene_time(s), dt, &talk_control, at, area, talk.play != TALK_RUN);
        lab_input_block_keys(talk_keys_blocked);
        if (moved) talk_hand_hold("the wheel zooms the tree");
    } else if (area) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            talk_control.zoom = Clamp(talk_control.zoom * powf(.90f, wheel), .15f, 4);
            talk_hand_hold("the wheel zooms the camera");
        }
    }
    if (released) {
        if (talk_drag_candidate && !talk_dragging && area && !shift) talk_scene_click(phase, mouse, at);
        talk_drag_candidate = talk_dragging = false;
    } else if (!down) {
        talk_drag_candidate = talk_dragging = false;          /* the button went up unseen (a tool took the mouse) */
    }

    /* the inspector: hover follows the pointer on a held tree; its measurement script may select or resume */
    bool held = talk.user_paused || talk.play == TALK_HELD, paused = held;
    inspect_update(phase, mouse, in_scene && !talk_dragging, &paused);
    if (paused && !held) talk_hand_hold("a node of the tree is selected");
    else if (!paused && held) talk_pause(&talk, false);
}

/* After the slide's clock moved (step 8): a resume (P, the PAUSE button, AUTO) glides a moved camera home
 * over 3 s and lets the copper layer and the tree's selection go, as the show resumes (main.c); the tree's
 * offset belongs to one segment's view and lets go when the replay crosses into another. */
static void talk_hand_glide(const TalkSlide *s, double dt)
{
    bool tree = s->kind == TALK_WINDOW && talk.timing[talk.slide].phase == LAB_PHASE_TREE;
    bool paused = talk.user_paused;
    if (talk_hand_was_paused && !paused) {
        talk_return_from = talk_control;
        talk_return_elapsed = 0;
        talk_manual_layer = -1;
        talk_resume++;
        inspect_clear();
    } else if (!paused && talk_return_elapsed >= 0 && talk.play != TALK_WARMING && !talk.covered) {
        talk_return_elapsed += dt;
        talk_control = tree ? tree_explore_return(talk_return_from, talk_return_elapsed, 3) : lab_camera_return(talk_return_from, talk_return_elapsed);
        if (talk_return_elapsed >= 3) talk_return_elapsed = -1;
    }
    if (paused) talk_return_elapsed = -1;
    talk_hand_was_paused = paused;
    if (tree && have_trace) {
        int segment = tree_show_at(talk_timeline).segment;
        if (segment != talk_tree_segment) {
            if (talk_tree_segment >= 0) {
                talk_control = (ViewOffset){ .zoom = 1 };
                talk_return_elapsed = -1;
            }
            talk_tree_segment = segment;
        }
    }
}

/* A presenter's quit: Ctrl+Q, then Enter. A wanted quit starts fresh next time. */
static void talk_quit(void)
{
    char path[1024];
    if (talk_state_path(path, sizeof path, "talk.state")) remove(path);
    quit_requested = true;
    printf("Talk: quit by the presenter\n");
    fflush(stdout);
}

static void talk_apply(TalkCommand c)
{
    switch (c.kind) {
    case TALK_CMD_NEXT:          talk_next(&talk); break;
    case TALK_CMD_PREV:          talk_prev(&talk); break;
    case TALK_CMD_GOTO:          talk_goto(&talk, c.arg); break;
    case TALK_CMD_SECTION:       talk_section(&talk, c.arg); break;
    case TALK_CMD_SECTION_STEP:  talk_section_step(&talk, c.arg); break;
    case TALK_CMD_RESTART:       talk_restart(&talk); break;
    case TALK_CMD_PAUSE:         talk_pause(&talk, !talk.user_paused); break;
    case TALK_CMD_TAKEOVER:      talk_takeover_toggle(&talk); break;
    case TALK_CMD_TAKEOVER_SET:  talk_takeover_set(&talk, c.arg != 0); break;
    case TALK_CMD_NEW_GAME:      talk_game_new(); break;
    case TALK_CMD_TOOL:          talk_tool_set(c.arg, !talk_tool_is_open(c.arg)); break;
    case TALK_CMD_AUTO:          talk_set_auto(&talk, c.arg != 0); break;
    case TALK_CMD_TIMER:         talk_timer_run(&talk, c.arg != 0); break;
    case TALK_CMD_TIMER_RESET:   talk_timer_reset(&talk); break;
    case TALK_CMD_HELP:          talk_help_card = !talk_help_card; break;
    case TALK_CMD_QUIT_ASK:      talk_quit_card = true; break;
    case TALK_CMD_QUIT_YES:      talk_quit(); break;
    case TALK_CMD_NONE:          break;
    }
}

/* ---- a colour test (spine.md 2.5 step 3), and input for TALK_CLEAN ---- */

/* The profile note's words for a talk frame (CONTRACT.md 5.15); second: "player", "slide" or "test". */
static void talk_note_words(char *out, size_t size, const TalkSlide *s, const char *second)
{
    int tool = talk_tool_is_open(TALK_TOOL_CODE) ? TALK_TOOL_CODE : talk_tool_is_open(TALK_TOOL_COLOR) ? TALK_TOOL_COLOR :
               talk_tool_is_open(TALK_TOOL_GAME) ? TALK_TOOL_GAME : talk_tool_is_open(TALK_TOOL_PCB) ? TALK_TOOL_PCB : -1;
    static const char *const tool_names[TALK_TOOL_COUNT] = { "color", "game", "code", "pcb", "detail" };
    int n = snprintf(out, size, " mode=talk slide=%s slide_n=%d slides=%d kind=%s held=%d second=%s tool=%s talk_s=%d held_picture=%d",
                     s->id, talk.slide + 1, talk.deck->count, talk_kind_name(s->kind), talk.play == TALK_HELD ? 1 : 0,
                     second, tool >= 0 ? tool_names[tool] : "none", (int)talk.elapsed,
                     talk_held.use && strcmp(second, "test") ? 1 : 0);   /* held_picture: the slide's still part shown from its texture */
    if (s->kind == TALK_VIDEO && talk_video_view && n > 0 && (size_t)n < size)
        lab_show_view_note(talk_video_view, out + n, size - (size_t)n);     /* the decoder's figures for tools/crt.py */
}

/* A colour test from the COLOR window's COLOR TESTS page holds both CRTs, as in the show (main.c): only
 * the test is drawn, through the board's encoding with no curves, without the COLOR window or the
 * pointer, until Esc or a right-click here (or Esc on the Pi 3B+); no other key acts. The slide's clock
 * stands still under it, as under SOURCE CODE (talk_cover: AUTO waits too), and the talk timer runs on;
 * the visitor's game is told its screen is taken; the link carries the slide's held state. True: this
 * frame was the test's, drawn, shown, scripted and counted here. */
static bool talk_colour_test(const TalkArgs *args, double frame_start, double *previous)
{
    double elapsed = 0;
    const LabTest *test = lab_output_test(&elapsed);
    const TalkSlide *s = &talk.deck->slide[talk.slide];
    if (!test && talk_test_shown) {
        lab_display_hide_pointer(false);
        talk_test_shown = false;
        printf("Talk: the colour test is over; %s goes on from %.3f s, where it stood\n", s->id, talk.clock);
        fflush(stdout);
    }
    if (!test) return false;
    lab_input_block_keys(false);
    lab_input_block_mouse(false);
    if (!talk_test_shown) {
        char what[96];
        lab_test_describe(test, 0, what, sizeof what);
        printf("Talk: colour test: %s on %s; Esc or a right-click ends it; %s holds under it at %.3f s\n", what,
               args->single ? "this CRT" : "both CRTs", s->id, talk.clock);
        fflush(stdout);
        lab_display_hide_pointer(true);
        talk_test_shown = true;
    }
    double now = GetTime(), wall_dt = now - *previous;
    *previous = now;
    talk_now = now;
    lab_output_frame(now);                                           /* the Pi 3B+ may end it */
    bool by_escape = IsKeyPressed(KEY_ESCAPE), end = by_escape || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);   /* (read now: the frame's
                                                                        presentation reads the next input) */
    test = lab_output_test(&elapsed);
    talk_cover(&talk, true);
    double dt = fmin(wall_dt, step_limit(wall_dt));
    talk_update(&talk, dt, wall_dt, 1, true);
    talk_video_frame(s, false, dt);                                  /* the video stands still under the test too */
    TalkGameFrame game = { now, (s->flags & TALK_BORROW_INPUT) && !talk.automatic, true, talk.second_returned };
    talk_game_update(&game);
    LabSnapshot *state = &talk_snapshot;
    *state = snapshot_at(talk_timeline, true, 1);
    state->playback_rate = 0;
    state->manual_layer = s->kind == TALK_WINDOW ? talk_manual_layer : -1;
    state->navigation_generation = talk_navigation;
    state->resume_generation = talk_resume;
    state->live_board = *board_link_state();
    state->second = talk_second(s);
    talk_game_publish(state);
    if (!args->single) {
        talk_video_share(s);
        link_master_publish(talk_published(s, state), 0, -1);
    }
    talk_displayed = canvas;
    talk_color_shown = (Rectangle){ 0 };                             /* the test alone: no COLOR window over it */
    double submitted = colour_test_present(test, elapsed);
    talk_script_after();
    if (end && test) {
        lab_output_set_test(NULL);
        printf("Talk: the colour test ended by %s\n", by_escape ? "Esc" : "a right-click");
        fflush(stdout);
    }
    if (lab_profile_note_due()) {
        char extra[640];
        talk_note_words(extra, sizeof extra, s, "test");
        profile_note(args->target_fps, args->single, talk_timeline, true, 0, extra);
    }
    lab_profile_frame(LAB_PROFILE_TITLE, submitted - frame_start, GetTime() - frame_start);
    return true;
}

/* Any input this frame, for TALK_CLEAN's fade: a key the talk reads, a click of either button, the
 * wheel, or the pointer moving (pointer: this frame's real pointer, read before any tool takes the mouse,
 * so a move over a button counts too). */
static bool talk_any_input(const TalkInput *in, Vector2 pointer)
{
    static Vector2 last;
    bool moved = pointer.x != last.x || pointer.y != last.y;
    last = pointer;
    for (int key = 0; key < 512; key++)
        if (in->pressed[key]) return true;
    return moved || in->click || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) || GetMouseWheelMove() != 0;
}

/* ---- the script's host (talk_script.h) ---- */

static void talk_host_tool_open(int tool, bool open)
{
    talk_tool_set(tool, open);
}

static const char *talk_play_name(TalkPlay play)
{
    return play == TALK_RUN ? "run" : play == TALK_HELD ? "held" : play == TALK_PAUSED ? "paused" : "warming";
}

/* "key=value key=value ...", each of a tool's own state words prefixed with its name. */
static int talk_state_words(char *out, size_t size, const char *prefix, const char *words)
{
    int used = 0;
    for (const char *p = words; *p && (size_t)used < size;) {
        while (*p == ' ') p++;
        const char *end = strchr(p, ' ');
        int n = end ? (int)(end - p) : (int)strlen(p);
        if (n > 0) used += snprintf(out + used, size - (size_t)used, " %s.%.*s", prefix, n, p);
        p += n;
    }
    return used;
}

/* The state line every script's expect and log reads (CONTRACT.md 5.11), and keys of this loop's own:
 * gui, the GUI's alpha this frame (TALK_CLEAN's fade, 0.00 to 1.00); board, the adapter board this display
 * drives (SWAP BOARDS changes it); vga.model, the board whose bit order the 3D adapter lights (it follows
 * board behind vga.model_follows_board, else it stays the reversed board the model was drawn from);
 * vga.shown, the board whose encoding the display sends now (the video slide's forced swap shows the
 * other one for a while), and vga.swapped, 1 while that is not the board it had at start;
 * picture.drawn and picture.shown, the held picture's still stretch now running (0 0: none): the frames
 * that drew its still part, and those that showed it from its texture. */
static void talk_host_state(char *out, size_t size)
{
    const TalkSlide *s = &talk.deck->slide[talk.slide];
    char code[256] = "", board[256] = "";
    code_view_state(code, sizeof code);
    pcb_view_state(board, sizeof board);
    int n = snprintf(out, size, "slide=%s slide_n=%d play=%s covered=%d second=%s available=%d timer=%d auto=%d "
                     "tool.color=%d tool.game=%d tool.code=%d tool.pcb=%d tool.detail=%d gui=%.2f board=%s vga.model=%s "
                     "vga.shown=%s vga.swapped=%d",
                     s->id, talk.slide + 1, talk_play_name(talk.play), talk.covered ? 1 : 0, talk.second_slide ? "slide" : "player",
                     talk_takeover_available(&talk) ? 1 : 0, (int)talk.elapsed, talk.automatic ? 1 : 0,
                     talk_tool_is_open(TALK_TOOL_COLOR), talk_tool_is_open(TALK_TOOL_GAME), talk_tool_is_open(TALK_TOOL_CODE),
                     talk_tool_is_open(TALK_TOOL_PCB), talk_tool_is_open(TALK_TOOL_DETAIL), talk_gui_alpha,
                     lab_board_name(lab_output_board()), vga_reverse6(1) == 1 ? "corrected" : "reversed",
                     lab_board_name(lab_output_shown_board()), lab_output_shown_board() != lab_output_fitted_board());
    if (n > 0 && (size_t)n < size) n += talk_state_words(out + n, size - (size_t)n, "code", code);
    if (n > 0 && (size_t)n < size) n += talk_state_words(out + n, size - (size_t)n, "pcb", board);
    if (n > 0 && (size_t)n < size)                /* the still stretch now running (held_texture): its part drawn, shown */
        n += snprintf(out + n, size - (size_t)n, " picture.drawn=%u picture.shown=%u", talk_held.draws, talk_held.shown);
    if (n > 0 && (size_t)n < size)                /* a page's step (from 1) and its steps; 1 1 on a slide without */
        snprintf(out + n, size - (size_t)n, " step=%d steps=%d", talk.step + 1, talk_step_count(&talk));
}

/* The frame just drawn, as the CRT shows it (the canvas, or the scope's one-colour pass, with the COLOR
 * window over it). Taken during a dissolve, the log says how much of the kept frame the picture holds. */
static bool talk_host_shot(const char *path)
{
    float share = talk_dissolve_now();
    if (share > 0) {
        printf("Talk: the shot %s holds %.0f %% of the kept frame (%.3f s into the %.2f s dissolve)\n", path, 100 * share,
               talk_now - talk_fade_at, talk_fade_seconds);
        fflush(stdout);
    }
    return talk_save_shown(talk_displayed.id ? talk_displayed : canvas, path);
}

static void talk_host_link(bool up)
{
    talk_link_pretend = up;
}

static bool talk_host_words(const char *who, const char *rest)
{
    if (!strcmp(who, "game")) return talk_game_script(rest);
    if (!strcmp(who, "pcb")) return pcb_view_script(rest);
    return false;
}

/* ---- start-up (spine.md 2.10): the state file, the loading card, the warm-up ---- */

/* The state file, <LAB_TALK_STATE_DIR>/talk.state: where a restarted talk comes back. talk_save's text, then
 * two lines of the loop's: "board", the board the talk first began on, and "quick", the quick returns to its
 * slide. Read once at start, before the scenes load, unless --talk-fresh; written at every slide change, timer
 * start, stop and reset, and AUTO change, as a new file renamed over the old one; removed by the presenter's
 * quit. Without LAB_TALK_STATE_DIR nothing is read or written (ruling 8). */
#define TALK_STATE_MAX_AGE 1800         /* seconds: an older file belongs to an earlier talk */
/* A slide that brings the talk down again within seconds of coming back to it would hold the CRT in a loop of
 * restarts, with no moment for the presenter to move on. The file counts the quick returns to its slide (a
 * restart less than TALK_QUICK_SECONDS after the file was last written, and no slide change since); at the
 * TALK_QUICK_LIMIT-th the talk comes back on the next slide instead, and the log says why. */
#define TALK_QUICK_SECONDS 30
#define TALK_QUICK_LIMIT 3
static struct {
    char text[1024];                    /* the file as read at start: the restore reads it once the talk is set up */
    bool resuming;                      /* it names a slide of this deck and is young enough */
    int slide; bool running;            /* what it brings back, for the card's gold line ... */
    double elapsed, read_at;            /* ... with the talk timer then, and the wall clock when it was read */
    int board;                          /* the board the talk first began on (-1: none): BOARDS SWAPPED survives a restart */
    int quick;                          /* quick returns to the slide in a row, this one too (0 after a slide change) */
    bool moved_on;                      /* the file's slide failed TALK_QUICK_LIMIT times: the next slide instead */
    bool written; int written_slide; bool written_running, written_auto;   /* what the file holds now */
    double elapsed_seen;                /* last frame's talk timer: a reset makes it fall */
} talk_state = { .board = -1 };

static double talk_unix_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (double)now.tv_sec + now.tv_nsec * 1e-9;
}

/* At start: the file of a talk that was killed or crashed. Whether it is good is decided by the engine's own
 * reader on a copy of the engine, so the loading card's gold line and the restore after the warm-up agree. */
static void talk_state_peek(bool fresh)
{
    char path[1024];
    if (!talk_state_path(path, sizeof path, "talk.state")) return;
    if (fresh) {
        printf("Talk: --talk-fresh: %s is not read; the talk starts at its title\n", path);
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t n = fread(talk_state.text, 1, sizeof talk_state.text - 1, f);
    fclose(f);
    talk_state.text[n] = 0;
    static TalkEngine peek;
    talk_engine_init(&peek, talk_deck(), 0);
    double now = talk_unix_now();
    if (!talk_restore(&peek, talk_state.text, now, TALK_STATE_MAX_AGE)) {
        printf("Talk: %s is not used (not whole, older than %d s, or its slide is not in the deck): the talk starts at its title\n",
               path, TALK_STATE_MAX_AGE);
        talk_state.text[0] = 0;
        return;
    }
    talk_state.resuming = true;
    talk_state.slide = peek.slide;
    talk_state.running = peek.timer_running;
    talk_state.elapsed = peek.elapsed;
    talk_state.read_at = now;
    const char *board = strstr(talk_state.text, "\nboard "), *saved = strstr(talk_state.text, "\nsaved "),
               *quick = strstr(talk_state.text, "\nquick ");
    char word[32];
    if (board && sscanf(board + 7, "%31s", word) == 1) talk_state.board = lab_board_parse(word);
    talk_state.quick = saved && now - atof(saved + 7) < TALK_QUICK_SECONDS ? (quick ? atoi(quick + 7) : 0) + 1 : 0;
    if (talk_state.quick >= TALK_QUICK_LIMIT) {
        printf("Talk: slide %d/%d %s brought the talk down %d times in a row, each within %d s of coming back: the talk comes "
               "back on the next slide\n", peek.slide + 1, peek.deck->count, peek.deck->slide[peek.slide].id, talk_state.quick,
               TALK_QUICK_SECONDS);
        talk_state.slide = (peek.slide + 1) % peek.deck->count;
        talk_state.quick = 0;
        talk_state.moved_on = true;
    }
    printf("Talk: a restart: %s brings back slide %d/%d %s, the talk timer at %s%s\n", path, peek.slide + 1, peek.deck->count,
           peek.deck->slide[peek.slide].id, kit_clock(peek.elapsed), peek.timer_running ? ", running" : "");
    fflush(stdout);
}

static void talk_state_write(void)
{
    char path[1024], temporary[1100], text[1024];
    if (!talk_state_path(path, sizeof path, "talk.state")) return;
    int n = talk_save(&talk, talk_unix_now(), text, sizeof text);
    if (n <= 0 || snprintf(text + n, sizeof text - (size_t)n, "board %s\nquick %d\n", lab_board_name(talk_start_board), talk_state.quick) >=
                  (int)(sizeof text - (size_t)n)) return;
    snprintf(temporary, sizeof temporary, "%s.new", path);
    FILE *f = fopen(temporary, "w");
    bool written = f && fputs(text, f) >= 0;
    if (f && fclose(f) != 0) written = false;
    if (written && rename(temporary, path) == 0) return;
    remove(temporary);
    static bool told;
    if (!told) printf("Talk: %s could not be written: a restart would begin at the title\n", path);
    told = true;
}

/* <LAB_TALK_STATE_DIR>/talk.warming is there only while the warm-up runs. A start that finds it knows the last
 * start stopped inside the warm-up (a page that cannot draw its first or its last frame, say), leaves the
 * warm-up out this once and removes the file, so such a crash costs one restart and never becomes a loop of
 * them. TALK_WARMING_WAS asks; _ON and _OFF make and remove it. */
enum { TALK_WARMING_WAS, TALK_WARMING_ON, TALK_WARMING_OFF };
static bool talk_warming(int what)
{
    char path[1024];
    if (!talk_state_path(path, sizeof path, "talk.warming")) return false;
    if (what == TALK_WARMING_WAS) return access(path, F_OK) == 0;
    if (what == TALK_WARMING_OFF) return remove(path) == 0;
    FILE *f = fopen(path, "w");
    if (f) fclose(f);
    return f != NULL;
}

/* Once a frame, after the slide's update: the file follows a slide change, the timer's start, stop and reset,
 * and AUTO. The running timer is not written as it runs: the file keeps the moment it was saved, and a restore
 * adds the time since (talk_restore). Nothing after the presenter's quit, which removed the file. */
static void talk_state_follow(void)
{
    bool reset = talk.elapsed + 1e-9 < talk_state.elapsed_seen;
    talk_state.elapsed_seen = talk.elapsed;
    if (quit_requested) return;
    if (talk_state.written && !reset && talk.slide == talk_state.written_slide && talk.timer_running == talk_state.written_running &&
        talk.automatic == talk_state.written_auto) return;
    if (talk_state.written && talk.slide != talk_state.written_slide) talk_state.quick = 0;   /* the talk moved on by itself */
    talk_state.written = true;
    talk_state.written_slide = talk.slide;
    talk_state.written_running = talk.timer_running;
    talk_state.written_auto = talk.automatic;
    talk_state_write();
}

/* The loading card (spine.md 2.10, talk_gui_loading): from the moment the window is up (main.c, before the
 * scenes load) to the talk's first frame, one line a start-up step with its measured seconds once done,
 * drawn into a target of its own and shown through lab_display_present, so its colours pass through the
 * CRT's output encoding as every frame's do. On a restart, a gold line says where the talk comes back.
 * The stored search has its line only when there is one to load (main() loaded the recorded fixture, if
 * that is what is shown, before the window opened, and the scenes' line holds its upload). The three
 * warm-up lines go when --talk-fast skips them on a restart. LAB_TALK_LOADING_SHOT=PATH saves the card at
 * its last step. */
enum { TALK_LOAD_SCENES, TALK_LOAD_SEARCH, TALK_LOAD_CUTS, TALK_LOAD_PAGES, TALK_LOAD_PICTURES, TALK_LOAD_TOOLS,
       TALK_LOAD_WARM_SYSTEM, TALK_LOAD_WARM_SLIDES, TALK_LOAD_PCB, TALK_LOAD_WARM_VIDEO, TALK_LOAD_STEPS };
static const char *const talk_load_words[TALK_LOAD_STEPS] = {
    "SCENES AND THEIR GEOMETRY", "THE STORED SEARCH", "THE BOT PAGES' EXAMPLES", "THE PAGES' DATA", "FROZEN PICTURES, VIDEO FILE",
    "GAME, CODE AND PCB WINDOWS", "WARM-UP: THE SYSTEM SCENE", "WARM-UP: EVERY SLIDE", "THE PCB WINDOW",
    "WARM-UP: THE VIDEO'S FIRST FRAME" };
static struct {
    RenderTexture2D target;             /* the card's picture (the canvas is made after the first step) */
    int line[TALK_LOAD_STEPS];          /* each step's line on the card; -1: not on it */
    char name[TALK_LOAD_STEPS][64];     /* by line */
    double seconds[TALK_LOAD_STEPS];    /* by line: the measured seconds once done, else -1 */
    int count;                          /* lines on the card */
    double began, mark;                 /* GetTime() when the card first showed; when the step now running began */
    bool warm;                          /* the warm-up runs: not a --talk-fast restart */
} talk_load;

static bool talk_load_shown(int step)
{
    if (step == TALK_LOAD_SEARCH) return talk_session_dir[0] != 0;
    if (step == TALK_LOAD_WARM_SYSTEM || step == TALK_LOAD_WARM_SLIDES || step == TALK_LOAD_WARM_VIDEO) return talk_load.warm;
    return true;
}

static void talk_loading_show(void)
{
    const char *names[TALK_LOAD_STEPS];
    for (int i = 0; i < talk_load.count; i++) names[i] = talk_load.name[i];
    char note[120] = "";
    if (talk_state.resuming)        /* the talk timer is not on the CRT (the team, 2026-12-06) */
        snprintf(note, sizeof note, "RESUMING AT SLIDE %d / %d", talk_state.slide + 1, talk_deck()->count);
    BeginTextureMode(talk_load.target);
    talk_gui_loading(NULL, names, talk_load.seconds, talk_load.count, note);
    EndTextureMode();
    lab_display_present(talk_load.target, NULL);
}

/* main.c, once the window and the fonts are up: the words and settings, the kit, the state file, the card's
 * lines, its first picture. fresh: --talk-fresh; fast: --talk-fast. */
static void talk_loading_begin(bool fresh, bool fast)
{
    talk_text_load(NULL, NULL);
    talk_kit_init(font, mono);
    talk_state_peek(fresh);
    bool stopped = talk_warming(TALK_WARMING_WAS);
    talk_load.warm = !(fast && talk_state.resuming) && !stopped;
    if (stopped) printf("Talk: the last start stopped during its warm-up (talk.warming is still there): no warm-up this time\n");
    else if (!talk_load.warm) printf("Talk: --talk-fast on a restart: no warm-up; a slide's first frames may be slow\n");
    for (int step = 0; step < TALK_LOAD_STEPS; step++) {
        talk_load.line[step] = -1;
        if (!talk_load_shown(step)) continue;
        int line = talk_load.count++;
        talk_load.line[step] = line;
        snprintf(talk_load.name[line], sizeof talk_load.name[line], "%s", talk_load_words[step]);
        talk_load.seconds[line] = -1;
    }
    talk_load.target = make_target(CW, CH, false);
    talk_load.began = talk_load.mark = GetTime();
    talk_loading_show();
}

/* A step is done: its seconds since the last step on its line (and in the log), a new word for its line if
 * given, and the card again. The card's own drawing is not counted in the next step. */
static void talk_loading_done(int step, const char *words)
{
    double seconds = GetTime() - talk_load.mark;
    int line = talk_load.line[step];
    if (line >= 0) {
        if (words) snprintf(talk_load.name[line], sizeof talk_load.name[line], "%s", words);
        talk_load.seconds[line] = seconds;
    }
    printf("Talk: start-up: %s, %.3f s\n", line >= 0 ? talk_load.name[line] : talk_load_words[step], seconds);
    fflush(stdout);
    if (talk_load.target.id) talk_loading_show();
    talk_load.mark = GetTime();
}

/* The card's last picture is up: LAB_TALK_LOADING_SHOT saves it, its target is freed, the loop begins. */
static void talk_loading_end(void)
{
    if (!talk_load.target.id) return;
    const char *shot = getenv("LAB_TALK_LOADING_SHOT");
    if (shot && *shot) {
        if (save_canvas(talk_load.target, shot)) printf("Talk: the loading card saved as %s\n", shot);
        else fprintf(stderr, "Talk: the loading card could not be saved as %s\n", shot);
    }
    UnloadRenderTexture(talk_load.target);
    talk_load.target = (RenderTexture2D){ 0 };
    printf("Talk: start-up took %.2f s from the window to the first frame\n", GetTime() - talk_load.began);
    fflush(stdout);
}

/* One frame of the slide the engine is on, drawn off screen as step 10 of the loop draws it (the scene with
 * its options, the overlay or the page, the GUI), for the warm-up: nothing is shown, published or saved. */
static void talk_warm_frame(const TalkSlide *s, bool single)
{
    talk_timeline = talk_scene_time(s);
    talk_tree_camera(s);
    LabSnapshot *state = &talk_snapshot;
    *state = snapshot_at(talk_timeline, true, 1);
    state->manual_layer = -1;
    state->live_board = *board_link_state();
    state->second = talk_second(s);
    talk_data = (TalkData){ have_trace ? &trace : NULL, talk_session_loaded ? &talk_session_state : NULL, &state->play, board_link_state(), false };
    TalkPageContext ctx = talk_context(s, state, 0, (Vector2){ -10000, -10000 }, false);
    const TalkPage *page = talk_page_of(s);
    if (page && page->publish) page->publish(&ctx, state);
    TalkGuiFrame gui = { .engine = &talk, .floating = talk_floating(s), .tree_slide = talk_tree_slide(s), .link_note = "",
                         .fixture = !talk_session_loaded && s->kind == TALK_WINDOW && talk_tree_scene(s->window[0].scene),
                         .alpha = 1, .mouse = { -10000, -10000 }, .now = GetTime() };
    bool scope;
    int segment;
    talk_draw_slide(s, page, &ctx, &gui, state, single, &scope, &segment);
}

/* Warm-up, the slides (spine.md 2.10 step 8): every usable slide but the video drawn off screen at its first
 * frame, at the first frame of its second window, and at its end; and the tree's FINAL and REPLAY at their
 * first frames. So the first draw of every scene, overlay and page (shader variants, the first use of
 * targets, meshes and textures, the scope's first read-back) happens under the loading card and not on the
 * CRT. The engine is put back as it was, except its entry and epoch counters, which only ever count up (the
 * scope's sample, the video's pre-roll and the second display key on them and must never see a number
 * twice); the scenes' options are the show's again and the GUI forgets what it drew. */
static int talk_warm_slides(bool single)
{
    const TalkDeck *deck = talk.deck;
    TalkEngine kept = talk;
    double timeline = talk_timeline;
    int frames = 0;
    for (int i = 0; i < deck->count; i++) {
        const TalkSlide *s = &deck->slide[i];
        const TalkTiming *t = &talk.timing[i];
        if (s->kind == TALK_VIDEO || !t->usable) continue;
        talk_goto(&talk, i);
        talk_scene_setup(s);
        talk_page_enter(s);
        double moments[3] = { 0 }, length = 0;
        int count = 1;
        for (int p = 0; p < t->parts && p < 2; p++) {
            if (p > 0) moments[count++] = length;
            length += fabs(t->end[p] - t->begin[p]);
        }
        moments[count++] = length;
        for (int m = 0; m < count; m++) {
            talk_seek(&talk, moments[m]);
            talk_warm_frame(s, single);
            frames++;
        }
    }
    if (have_trace) {                    /* FINAL's and REPLAY's first frames, as their scene draws them */
        const int segments[2] = { TREE_SHOW_FINAL, TREE_SHOW_REPLAY };
        ViewOffset still = { .zoom = 1 };
        for (int k = 0; k < 2; k++) {
            double at = phase_start(LAB_PHASE_TREE) + tree_show_start(segments[k]);
            LabSnapshot first = snapshot_at(at, true, 1);
            if (regular_begin(at, still, &first)) regular_end();
            frames++;
        }
    }
    unsigned entry = talk.entry, epoch = talk.second_epoch;
    talk = kept;
    talk.entry = entry;
    talk.second_epoch = epoch;
    talk_timeline = timeline;
    system_scene_talk(NULL);
    talk_hide = 0;
    talk_gui_init(font, mono);
    return frames;
}

/* Warm-up, the video (LANES.md loop-d): its decoder started paused on the slide's first frame, as a
 * neighbour's pre-roll starts it, until that frame is on its textures (at most 5 s), then drawn once off
 * screen. So video.c's ensure_display compiles the colour shader and makes the nine plane textures here,
 * not during vga_adapter's scan. The talk's first frame ends the pre-roll; show.c stops the decoder a
 * second later and keeps the shader and the textures (lab_video_stop). */
static bool talk_warm_video(void)
{
    if (!talk_video_view) return false;
    double started = GetTime();
    while (GetTime() - started < 5) {
        TalkVideoFrame frame = { .beside = true, .entry = talk.entry, .now_us = link_now_us() };
        talk_video_clock_step(&talk_video, &frame);
        talk_video_follow();
        if (talk_video_up) break;
        if (GetTime() - started > 1 && !(lab_show_view_video_seconds(talk_video_view) > 0)) break;   /* no file to decode */
        WaitTime(0.002);
    }
    if (talk_video_up) {
        BeginTextureMode(canvas);
        ClearBackground(BLACK);
        lab_show_view_draw(talk_video_view, &talk_video.show, talk_video_stage, CW, CH);
        EndTextureMode();
    }
    printf("Talk: the video warmed: %s %.0f ms after its decoder started\n", talk_video_up ? "its first frame up" : "no frame",
           1000 * (GetTime() - started));
    fflush(stdout);
    return talk_video_up;
}

/* ---- the loop ---- */

static int talk_loop(const TalkArgs *args)
{
    /* start (CONTRACT.md 8.2, spine.md 2.10): the words, the settings and the kit came up with the loading
     * card (talk_loading_begin, main.c), and its first line, the scenes, is done; then the GUI, the deck */
    if (!talk_load.began) {
        talk_text_load(NULL, NULL);
        talk_kit_init(font, mono);
    }
    talk_gui_init(font, mono);
    const TalkDeck *deck = talk_deck();
    char why[200];
    if (!talk_deck_check(deck, why, sizeof why)) { fprintf(stderr, "Talk: the deck is not valid: %s\n", why); return 1; }
    talk_engine_init(&talk, deck, talk_setting("takeover_seconds", 0));
    talk_started = GetTime();
    talk_preview = args->capture != NULL;
    talk_start_board = lab_output_board();

    /* the tree: the stored search main() found (else the fixture main() loaded) and the bot pages' cuts
     * of it. The replay's small caption is the show's: tree_real's overlay draws its own. */
    tree_show_captions = false;
    talk_fit_whole = talk_setting("tree_real.fit_whole", 1) >= 0.5;
    if (talk_session_dir[0]) {
        bool loaded = talk_tree_load();
        if (!loaded) talk_fixture_fallback(args);
        char words[64];
        snprintf(words, sizeof words, loaded ? "THE STORED SEARCH, DEPTH %u" : "THE RECORDED FIXTURE (FALL-BACK)",
                 talk_session_state.completed_depth);
        talk_loading_done(TALK_LOAD_SEARCH, words);
    }
    talk_cuts_build(args);
    talk_loading_done(TALK_LOAD_CUTS, NULL);

    /* every page loads once; one that cannot marks its slide not usable. Its length is read after. */
    for (int i = 0; talk_page_list[i]; i++) {
        const TalkPage *page = talk_page_list[i];
        if (!page->load || page->load()) continue;
        int slide = talk_deck_find(deck, page->id);
        printf("Talk: page %s has no data: %s\n", page->id, page->needs ? page->needs : "");
        if (slide < 0) continue;
        TalkTiming t = talk.timing[slide];
        t.usable = false;
        snprintf(t.why, sizeof t.why, "%s", page->needs ? page->needs : "its data is missing");
        talk_engine_set_timing(&talk, slide, &t);
    }
    talk_resolve(deck);
    talk_loading_done(TALK_LOAD_PAGES, NULL);

    /* the talk's own frozen pictures from that tree, the dissolve, the video slide's decoder */
    talk_frozen_build();
    talk_fade_init();
    talk_held.on = talk_setting("held_texture", 1) >= 0.5;
    printf("Talk: held_texture = %d: %s%s\n", talk_held.on ? 1 : 0, talk_held.on ? "a held tree window and a slide under SOURCE CODE or PCB "
           "are drawn once and shown from a texture while nothing in them moves" : "every frame is drawn whole",
           talk_held.on && lab_quality("talk.held_system", 0) >= .5f ? "; a SYSTEM window held still at its end too (talk.held_system = 1)" : "");
    talk_video_init(args);
    talk_loading_done(TALK_LOAD_PICTURES, NULL);

    /* the game, the PCB window, the source viewer, the script */
    char path[1024];
    if (args->fresh && talk_state_path(path, sizeof path, "game.state")) remove(path);
    talk_game_init(font, mono);
    pcb_view_init(font, pcb_view_scene_boards);
    code_view_set_scene("talk");
    talk_tools[TALK_TOOL_GAME] = talk_game_tool();
    talk_tools[TALK_TOOL_PCB] = pcb_view_tool();
    TalkScriptHost host = { &talk, talk_tools, talk_host_tool_open, talk_host_state, talk_host_shot, talk_host_link, talk_host_words };
    talk_script_init(getenv("LAB_TALK_SCRIPT"), &host);
    inspect_set_talk();                   /* the inspector in the talk: its hover follows the talk's own pointer, its words and sizes */
    talk_loading_done(TALK_LOAD_TOOLS, NULL);

    /* the warm-up, off screen (spine.md 2.10 step 8): main.c's SYSTEM moments, every slide, the PCB window, the
     * video's first frame. A --talk-fast restart keeps only the PCB window's (its textures are made there) */
    if (talk_load.warm) {
        talk_warming(TALK_WARMING_ON);
        if (lab_quality("system.prewarm", 0) > .5f) system_prewarm();
        talk_loading_done(TALK_LOAD_WARM_SYSTEM, NULL);
        int frames = talk_warm_slides(args->single);
        char words[64];
        snprintf(words, sizeof words, "WARM-UP: EVERY SLIDE, %d FRAMES", frames);
        talk_loading_done(TALK_LOAD_WARM_SLIDES, words);
    }
    pcb_view_warm();
    talk_loading_done(TALK_LOAD_PCB, NULL);
    if (talk_load.warm) {
        bool video = talk_warm_video();
        talk_loading_done(TALK_LOAD_WARM_VIDEO, video ? NULL : "WARM-UP: THE VIDEO, NO FRAME");
    }
    talk_warming(TALK_WARMING_OFF);       /* a warm-up that ran to its end, or one left out after a stop in it */

    /* where the talk begins: a restart's slide with its talk timer and AUTO, unless --talk-fresh (the timer has
     * counted on through the restart, the slide starts from 0, the take-over is off), with the board the talk
     * first began on for the BOARDS SWAPPED tag; then --talk-auto, --talk-slide, --talk-at */
    if (talk_state.resuming) {
        if (talk_restore(&talk, talk_state.text, talk_unix_now(), TALK_STATE_MAX_AGE)) {
            if (talk_state.moved_on) talk_goto(&talk, talk_state.slide);
            if (talk_state.board >= 0) talk_start_board = talk_state.board;
            printf("Talk: restored to slide %d/%d %s, the talk timer at %s%s\n", talk.slide + 1, deck->count, deck->slide[talk.slide].id,
                   kit_clock(talk.elapsed), talk.timer_running ? ", running" : "");
        } else {
            printf("Talk: the state file is too old by now: the talk starts at its title\n");
        }
    }
    if (args->automatic) talk_set_auto(&talk, true);
    if (args->slide) {
        int slide = talk_deck_find(deck, args->slide);
        if (slide < 0) { fprintf(stderr, "Talk: no slide %s in the deck (--talk-list lists them)\n", args->slide); return 2; }
        talk_goto(&talk, slide);
    }
    double pending_at = -1;               /* --talk-at's clock, set again if the slide's warming takes it back to 0 */
    if (args->at >= 0) {
        talk_seek(&talk, args->at);
        pending_at = talk.clock;
    }
    printf("Talk: %d slides, %.0f s planned%s\n", deck->count, deck->talk_seconds, args->single ? ", no second display (--single)" : "");
    fflush(stdout);
    talk_loading_end();
    lab_profile_start("primary");

    double started = GetTime(), previous = started, frame_previous = started;
    unsigned seen_entry = 0, warming_entry = 0;   /* warming_entry: the entry whose slide warmed last frame (0: none) */
    int frame = 0, ready_frames = 0;
    bool captured = false, capture_done = false;
    while (!WindowShouldClose() && !quit_requested) {
        /* 1: the script's step for this frame, the display, the input */
        double frame_start = GetTime();
        talk_script_begin(frame_start);
        lab_display_update();
        lab_input_begin_frame();
        /* 2: the input board; its dial turns through the PCB window's layers (never the talk). The dial's
         *    push is the PCB window's while it is open, else the visitor's set-up's: the next setting */
        board_link_poll(frame_start);
        bool push = board_link_take_dial_press(), pcb_has_dial = pcb_view_is_open();
        pcb_view_dial(board_link_state(), push && pcb_has_dial);
        if (push && !pcb_has_dial) play_setup_push();
        /* 3: a colour test from the COLOR window holds both CRTs: only the test is drawn, the slide's clock
         *    stands still (spine.md 2.5); the frame is the test's alone */
        if (talk_colour_test(args, frame_start, &previous)) {
            frame++;
            frame_previous = frame_start;
            if ((args->frames && frame >= args->frames) || (args->seconds > 0 && GetTime() - started >= args->seconds)) break;
            if (talk_script_wants_quit()) break;
            continue;
        }
        const TalkSlide *slide = &deck->slide[talk.slide];
        bool tree_slide = talk_tree_slide(slide);
        /* 4: the tools take the mouse and Esc first: COLOR, GAME, SOURCE CODE, PCB, DETAIL. Esc goes first to the
         *    help card or the quit question, which are above every window; while either is up the COLOR window
         *    waits under it and takes no input (talk_color_held). On a TALK_CLEAN slide whose GUI has faded
         *    under half, the header's buttons take no click: it only wakes them */
        const TalkTool *game = talk_tools[TALK_TOOL_GAME], *pcb = talk_tools[TALK_TOOL_PCB];
        bool buttons = talk_gui_alpha > 0.5f;
        lab_input_block_keys(false);
        escape_taken = IsKeyPressed(KEY_ESCAPE) && (talk_close_card() || curves_ui_escape() || game->escape() || code_view_escape() ||
                                                     pcb->escape() || tree_ui_escape() || inspect_escape());
        lab_input_block_mouse(false);
        curves_mouse = lab_display_mouse();
        curves_ui_set_button(talk_rect("color"), buttons);
        bool owned = !talk_color_held() && curves_ui_update(curves_mouse);
        game->set_button(talk_rect("game"), buttons);
        owned = game->update(curves_mouse, owned) || owned;
        code_view_set_button(talk_rect("code"), buttons);
        owned = code_view_update(curves_mouse, owned) || owned;
        pcb->set_button(talk_rect("pcb"), buttons);
        owned = pcb->update(curves_mouse, owned) || owned;
        tree_ui_set_button(talk_rect("detail"), tree_slide && (buttons || tree_ui_open()));   /* hidden, it would close the panel */
        owned = tree_ui_update(curves_mouse, owned) || owned;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) curves_press_in_ui = owned;
        bool held = IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
        bool released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT) || IsMouseButtonReleased(MOUSE_BUTTON_RIGHT);
        lab_input_block_mouse(owned && (curves_press_in_ui || (!held && !released)));
        talk_keys_blocked = curves_ui_wants_keys() || game->wants_keys() || pcb->wants_keys() || code_view_typing();
        lab_input_block_keys(talk_keys_blocked);
        code_view_set_link(slide->source_file, slide->source_line);
        talk_code_and_pcb(slide);
        /* 5: time, settings, the output curves and board (the 3D adapter follows a swap), the link (the second
         *    display's commands are dropped) */
        double now = GetTime(), wall_dt = now - previous, dt = fmin(wall_dt, step_limit(wall_dt));
        previous = now;
        talk_now = now;
        lab_quality_poll(now);
        lab_output_frame(now);
        follow_own_board();
        tune_refresh();
        bool link_up = talk_link_pretend;
        char link_note[sizeof ((LinkInfo *)0)->text] = "";   /* the GUI's note while STATEs are too large to send (second.md 2.2) */
        if (!args->single) {
            LinkInfo info;
            link_master_info(&info);
            link_up = info.phase == LINK_UP;
            if (info.oversize) snprintf(link_note, sizeof link_note, "%s", info.text);
            LabSnapshot view = { .paused = talk.play != TALK_RUN, .phase = talk.timing[talk.slide].phase };
            (void)link_master_commands(&view);
        }
        talk_set_link(&talk, link_up);
        /* 6: the visitor's game (the input board is borrowed on its slide, but never in AUTO) */
        TalkGameFrame game_frame = { now, (slide->flags & TALK_BORROW_INPUT) && !talk.automatic, talk.second_slide, talk.second_returned };
        talk_game_update(&game_frame);
        /* 7: this frame's keys and click, as a command; then the presenter's hand on a 3D slide */
        TalkInput input;
        talk_gui_read(&input);
        bool input_seen = talk_any_input(&input, curves_mouse);
        TalkControlState control = { &talk, code_view_is_open(), pcb->is_open(), code_view_typing(), talk_quit_card, talk_help_card, tree_slide,
                                     talk_gui_alpha };
        talk_apply(talk_controls_command(&input, &control));
        talk_code_and_pcb(&deck->slide[talk.slide]);
        talk_tree_camera(&deck->slide[talk.slide]);
        talk_scene_input(&deck->slide[talk.slide], !owned, dt);
        /* 8: the clock holds while SOURCE CODE or PCB covers the slide, and waits at the start while the
         *    slide's data warms up (the video's first frame); then the slide's clocks, a window's at its
         *    scene's own rate (show_rate: the input board's stage plays slower). An entry keeps the frame on
         *    the CRT for the dissolve (talk_enter); so does a jump inside the slide's windows (a chained cut,
         *    a loop's wrap), which also tells the second display to resync, and the slide's data coming up
         *    (its warming card dissolves into the picture). --talk-at is set again once a warming slide is
         *    warm. The video's decoder follows the slide; the GUI fades on a TALK_CLEAN slide; a resume
         *    glides the hand's camera home */
        talk_cover(&talk, code_view_is_open() || pcb->is_open());
        const TalkSlide *playing = &deck->slide[talk.slide];
        talk_update(&talk, dt, wall_dt, playing->kind == TALK_WINDOW ? show_rate(talk_scene_time(playing)) : 1, talk_ready(playing));
        bool entered = talk.entry != seen_entry;
        if (entered) { seen_entry = talk.entry; talk_enter(); }
        talk_state_follow();
        talk_glass_follow();
        slide = &deck->slide[talk.slide];
        bool cut = talk.cuts != talk_seen_cuts;
        if (cut) {
            talk_log_cut(slide);
            talk_seen_cuts = talk.cuts;
            talk_navigation++;
        }
        bool warmed = warming_entry == talk.entry && talk.play != TALK_WARMING;   /* its data just came up (not at an entry) */
        if ((cut && !entered) || warmed) talk_dissolve_inside(now);
        warming_entry = talk.play == TALK_WARMING ? talk.entry : 0;
        if (pending_at >= 0 && talk.play != TALK_WARMING) {      /* --talk-at, once the slide is warm (its warming went back to 0) */
            if (talk.clock != pending_at) talk_seek(&talk, pending_at);
            pending_at = -1;
        }
        talk_video_frame(slide, entered, dt);
        talk_gui_alpha = talk_clean_step(&talk_clean, (slide->flags & TALK_CLEAN) != 0, talk_video_whole(slide),
                                         talk_tools_open() != 0 || talk_help_card || talk_quit_card, input_seen, entered, now, wall_dt);
        tree_slide = talk_tree_slide(slide);
        const TalkPage *page = talk_page_of(slide);
        talk_timeline = talk_scene_time(slide);
        talk_tree_camera(slide);
        talk_log_second(slide);
        talk_seen_part = slide->kind == TALK_WINDOW ? talk.part : -1;
        talk_hand_glide(slide, dt);
        /* 9: the state the second display follows: the scene's own snapshot at the timeline, running only
         *    while a window plays forwards (talk_playback_rate) */
        LabSnapshot *state = &talk_snapshot;
        bool window = slide->kind == TALK_WINDOW;
        *state = snapshot_at(talk_timeline, !window || talk.play != TALK_RUN, 1);
        state->playback_rate = window ? talk_playback_rate(&talk, show_rate(talk_timeline)) : 0;
        state->manual_layer = window ? talk_manual_layer : -1;
        state->navigation_generation = talk_navigation;
        state->resume_generation = talk_resume;
        state->live_board = *board_link_state();
        state->second = talk_second(slide);
        talk_data = (TalkData){ have_trace ? &trace : NULL, talk_session_loaded ? &talk_session_state : NULL, &state->play,
                                board_link_state(), link_up };
        TalkPageContext ctx = talk_context(slide, state, dt, lab_display_mouse(), !owned);
        if (page && page->publish) page->publish(&ctx, state);
        talk_game_publish(state);
        /* 10: the canvas: a window's scene with its overlay (a SYSTEM window with the scope when its raster
         *     shows), or the video, or the page; the dissolve; then the GUI */
        TalkGuiFrame gui = { .engine = &talk, .floating = talk_floating(slide) && !(slide->kind == TALK_VIDEO && talk_video_framed),
                             .tree_slide = tree_slide, .link_up = link_up, .link_note = link_note,
                             .fixture = !talk_data.session && slide->kind == TALK_WINDOW && talk_tree_scene(slide->window[0].scene),
                             .boards_swapped = lab_output_board() != talk_start_board, .game_in_progress = talk_game_in_progress(),
                             .tools_open = talk_tools_open(), .alpha = talk_gui_alpha, .mouse = curves_mouse, .mouse_free = !owned,
                             .help = talk_help_card, .quit = talk_quit_card, .now = now };
        bool scope = false;
        int segment = -1;
        talk_held_plan(slide);            /* a still part (a held tree, a slide under SOURCE CODE or PCB) drawn or shown */
        talk_displayed = talk_draw_slide(slide, page, &ctx, &gui, state, args->single, &scope, &segment);
        /* 11: the tool windows and the cards, over the slide; then the COLOR window, the top one, which the
         *     CRT's final pass lays over the frame (its button only while the GUI shows): the cards are drawn
         *     into it too, above it, and the help card or the quit question holds it off the CRT. Made here,
         *     before the pictures below, so that they show it */
        BeginTextureMode(talk_displayed);
        code_view_draw(curves_mouse);
        if (pcb->is_open()) pcb->draw(curves_mouse);
        if (game->is_open()) game->draw(curves_mouse);
        talk_gui_cards(&gui);
        EndTextureMode();
        talk_cards_shown = gui.help || gui.quit;
        talk_color_overlay(&gui);
        /* 12: the script's shot, expect and log; --capture after four frames that are ready and settled (no
         *     dissolve running), or of a slide still warming after 5 s (the picture then says why: the
         *     video's not-available frame). Each picture is the frame as the CRT shows it, COLOR included */
        talk_script_after();
        if (talk.play != TALK_WARMING && talk_dissolve_now() <= 0) ready_frames++;
        bool stuck = talk.play == TALK_WARMING && talk.wall > TALK_VIDEO_PATIENCE + 1;
        if (args->capture && !capture_done && (ready_frames >= 4 || stuck)) {
            captured = talk_save_shown(talk_displayed, args->capture);
            if (captured) printf("Talk: captured %s%s\n", args->capture, ready_frames >= 4 ? "" : " (the slide is still warming up)");
            else fprintf(stderr, "Capture failed: %s\n", args->capture);
            capture_done = true;
        }
        /* 13: the tree's selection into the state; the second display (a window's fixed second_time, and the
         *     scope's sample while its raster shows); on an RFID window also the field section its RFID view
         *     draws (the Pi 3B+ only draws it), taken over or not (DECISIONS 3.8) */
        inspect_frame_end(state, talk_displayed);
        if (!args->single) {
            talk_video_share(slide);
            const LabSnapshot *published = talk_published(slide, state);
            bool sample = scope && published == state;
            link_master_publish(published, sample ? raster_view.capture_id : 0, sample ? segment : -1);
            if (link_up && window && state->phase == LAB_PHASE_RFID && rfid_slice_ready()) {
                rfid_slice_compute((float)state->phase_time, state->playback_rate, &talk_rfid_slice);
                link_master_rfid_slice(&talk_rfid_slice);
            }
        }
        /* 14: the picture on the CRT, the COLOR window of step 11 over it */
        double submitted = GetTime();
        lab_display_present(talk_displayed, NULL);
        /* 15: statistics for tools/crt.py; the end of a bounded run */
        frame++;
        int phase = slide->kind == TALK_PAGE ? LAB_PROFILE_PAGE : slide->kind == TALK_VIDEO ? LAB_PROFILE_VIDEO : talk.timing[talk.slide].phase;
        if (lab_profile_note_due()) {
            char extra[640];
            talk_note_words(extra, sizeof extra, slide, talk.second_slide ? "slide" : "player");
            profile_note(args->target_fps, args->single, talk_timeline, talk.play != TALK_RUN, 0, extra);
        }
        lab_profile_frame(phase, submitted - frame_start, GetTime() - frame_start);
        slowlog_frame(frame_start - frame_previous, submitted - frame_start, phase, talk_timeline);
        frame_previous = frame_start;
        if ((args->frames && frame >= args->frames) || (args->seconds > 0 && GetTime() - started >= args->seconds)) break;
        if (talk_script_wants_quit() || capture_done) break;
    }

    /* stop: the game, the PCB window, the pages, the video's decoder, the dissolve's targets; the status for
     * main() to return */
    talk_game_stop(GetTime());
    pcb_view_close();
    for (int i = 0; talk_page_list[i]; i++)
        if (talk_page_list[i]->unload) talk_page_list[i]->unload();
    if (talk_video_view) lab_show_view_destroy(talk_video_view);
    talk_video_view = NULL;
    if (talk_frozen.id) UnloadRenderTexture(talk_frozen);
    if (talk_cut_frozen.id) UnloadRenderTexture(talk_cut_frozen);
    if (talk_shown.id) UnloadRenderTexture(talk_shown);
    talk_frozen = talk_cut_frozen = talk_shown = (RenderTexture2D){ 0 };
    talk_glass = (Texture2D){ 0 };          /* (it may have been talk_frozen's picture) */
    talk_held_close();
    talk_frozen_valid = false;
    talk_fading = NULL;
    if (talk_fade_shader.id) UnloadShader(talk_fade_shader);
    printf("Talk closed: %d frames, %.1f s; slide %s\n", frame, GetTime() - started, deck->slide[talk.slide].id);
    lab_profile_finish();
    if (talk_script_status()) return talk_script_status();
    if (args->capture && !captured) return 1;
    return 0;
}

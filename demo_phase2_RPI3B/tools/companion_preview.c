/*
 * companion_preview.c - draws the second display's talk companions (visual_lab/talk/companions)
 * at chosen times into PNG files, without the Pi 5 program and without a link, and checks them.
 *
 * It is linked with every object of the second display program but its main(), so a companion
 * finds here exactly what it finds there: the same fonts in the same order (LAB_FONT_BODY first,
 * as the programs do), companions_init (the talk's words and the drawing kit first), a 1024 x 768
 * canvas, and a CompanionContext whose t and idle are the chosen time, epoch 1, over a zeroed
 * snapshot (--held: a game whose clock the talk holds, for the header's paused line). Pictures are
 * saved as the CRT shows them: colour times alpha, opaque. The window is hidden (it never appears
 * and takes no focus). Both projects build it; the Pi 3B+ project's build runs on OpenGL 2.1, the
 * Pi 3B+'s own path, and the Pi 5 project's on 3.3, with the deck linked in for --check-deck.
 *
 *   build/companion_preview OUT_DIR NAME|all [--times 0,2.5,5,3600 | FIRST:LAST:STEP] [--rate R]
 *                           [--slide ID] [--held]
 *       OUT_DIR/NAME_t0002.50.png for every time. --slide ID: the snapshot of a take-over on that
 *       slide (view PAGE, the companion, the slide's id and, in the Pi 5 build, its place in the
 *       deck), named NAME_ID_t0002.50.png. --held: a game whose clock the talk holds, _paused.
 *       --bench N: no pictures (OUT_DIR stays empty); each companion drawn N times at the first
 *       time, and its draw's cost on this machine printed: render-thread CPU, and the wall time
 *       until the GPU has finished.
 *   build/companion_preview --list         the companions this build has
 *   build/companion_preview --check        every companion drawn and checked (make check_companions)
 *   build/companion_preview --check-deck   every companion the deck asks for is in this build
 */
#include "raylib.h"
#include "rlgl.h"
#include "visual_lab/talk/companion.h"
#include "visual_lab/talk/talk_kit.h"
#include "visual_lab/talk/talk_text.h"
#include "visual_lab/link/lab_paths.h"
#include "visual_lab/display.h"
#ifdef COMPANION_PREVIEW_DECK
#include "visual_lab/talk/talk_deck.h"
#endif

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

enum { WIDTH = 1024, HEIGHT = 768, MAX_TIMES = 256 };

static int checks, failures;
#define CHECK(condition, ...) do { checks++; if (!(condition)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- set-up ---- */

/* The second display's fonts, in its order (secondary_main.c load_font); LAB_FONT_BODY names
 * another body font, as the programs take it. */
static Font load_font(bool mono)
{
    const char *mono_paths[] = { "visual_lab/assets/fonts/JetBrainsMono-Regular.ttf", "/System/Library/Fonts/Monaco.ttf",
                                 "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", NULL };
    const char *body_paths[] = { getenv("LAB_FONT_BODY"), "/System/Library/Fonts/Supplemental/Arial.ttf",
                                 "visual_lab/assets/fonts/LiberationSans-Regular.ttf",
                                 "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
                                 "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", NULL };
    const char **paths = mono ? mono_paths : body_paths;
    int first = !mono && !(body_paths[0] && *body_paths[0]) ? 1 : 0;   /* past an unset LAB_FONT_BODY */
    for (int i = first; paths[i]; i++) {
        if (!FileExists(paths[i])) continue;
        Font f = LoadFontEx(paths[i], 48, NULL, 0);
        if (f.glyphCount > 0) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            printf("Font (%s): %s\n", mono ? "code" : "body", paths[i]);
            return f;
        }
    }
    printf("Font (%s): built-in fallback\n", mono ? "code" : "body");
    return GetFontDefault();
}

/* mkdir -p */
static bool make_folder(const char *path)
{
    char part[PATH_MAX];
    snprintf(part, sizeof part, "%s", path);
    for (char *p = part + 1; *p; p++)
        if (*p == '/') { *p = 0; if (mkdir(part, 0755) && errno != EEXIST) return false; *p = '/'; }
    return !mkdir(part, 0755) || errno == EEXIST;
}

/* "0,2.5,3600" or "FIRST:LAST:STEP"; 0 when the list is not one of these. */
static int parse_times(const char *s, double *out)
{
    double a, b, step;
    char rest;
    int n = 0;
    if (sscanf(s, "%lf:%lf:%lf%c", &a, &b, &step, &rest) == 3) {
        if (!(step > 0) || !(a >= 0) || !(b >= a)) return 0;
        for (int i = 0; n < MAX_TIMES && a + i * step <= b + 1e-9; i++) out[n++] = a + i * step;
        return n;
    }
    for (const char *p = s; *p && n < MAX_TIMES;) {
        char *end;
        double t = strtod(p, &end);
        if (end == p || !(t >= 0) || !isfinite(t) || (*end && *end != ',')) return 0;
        out[n++] = t;
        p = *end ? end + 1 : end;
    }
    return n;
}

/* ---- drawing ---- */

/* The SECOND section of a take-over on slide_id: the page view, the companion drawn, the slide's id
 * and, where this build has the deck, its place in it. */
static void take_over(LabSnapshot *state, const char *slide_id, int companion, double rate)
{
    state->second.view = LAB_SECOND_PAGE;
    state->second.companion = companion;
    state->second.epoch = 1;
    state->second.rate = rate;
    snprintf(state->second.slide_id, sizeof state->second.slide_id, "%s", slide_id);
#ifdef COMPANION_PREVIEW_DECK
    const TalkDeck *d = talk_deck();
    int i = talk_deck_find(d, slide_id);
    state->second.slide = i >= 0 ? i : 0;
    state->second.slides = i >= 0 ? d->count : 0;
#endif
}

static CompanionContext context(double t, double rate, Font body, Font mono, const LabSnapshot *state)
{
    return (CompanionContext){ .t = t, .rate = rate, .idle = t, .epoch = 1, .width = WIDTH, .height = HEIGHT,
                               .body = body, .mono = mono, .state = state, .warm = false };
}

/* The companion's picture as it is in the canvas: colours and alpha, top row first. */
static Image picture(const Companion *companion, RenderTexture2D target, const CompanionContext *c)
{
    BeginTextureMode(target);
    ClearBackground(BLACK);
    companion->draw(c);
    EndTextureMode();
    Image image = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&image);
    return image;
}

/* What the CRT shows: the display's last pass multiplies colour by alpha (display.c). */
static void flatten(Image *image)
{
    Color *p = image->data;
    for (int i = 0; i < image->width * image->height; i++) {
        p[i].r = (unsigned char)(p[i].r * p[i].a / 255);
        p[i].g = (unsigned char)(p[i].g * p[i].a / 255);
        p[i].b = (unsigned char)(p[i].b * p[i].a / 255);
        p[i].a = 255;
    }
}

static bool save(const Companion *companion, RenderTexture2D target, const CompanionContext *c, const char *path)
{
    Image image = picture(companion, target, c);
    flatten(&image);
    bool saved = ExportImage(image, path);
    UnloadImage(image);
    return saved;
}

/* The CPU time this thread has used (as the second display's LAB_FRAME_TIMING counts it). */
static double thread_cpu_seconds(void)
{
    struct timespec t;
    return clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) ? 0 : (double)t.tv_sec + t.tv_nsec * 1e-9;
}

/* --bench: n draws after one that is not counted (first use: shaders, uploads). The render thread's
 * CPU time a draw (the GPU not waited for), and the wall time until the GPU has finished it. */
static void bench(const Companion *companion, RenderTexture2D target, const CompanionContext *c, int n)
{
    double cpu = 0, worst = 0, drained = 0;
    for (int i = -1; i < n; i++) {
        lab_display_finish();
        double began = GetTime(), cpu_began = thread_cpu_seconds();
        BeginTextureMode(target);
        ClearBackground(BLACK);
        companion->draw(c);
        EndTextureMode();
        double used = thread_cpu_seconds() - cpu_began;
        lab_display_finish();
        double done = GetTime();
        if (i < 0) continue;
        cpu += used;
        drained += done - began;
        if (used > worst) worst = used;
    }
    printf("%-14s %d draws at t %.2f: %.3f ms of render-thread CPU a draw (worst %.3f), %.3f ms until the GPU is done\n",
           companion->name, n, c->t, cpu / n * 1000, worst * 1000, drained / n * 1000);
}

/* ---- checks ---- */

static bool same_rows(Image a, Image b, int skip_from, int skip_to)
{
    const Color *p = a.data, *q = b.data;
    for (int y = 0; y < a.height; y++) {
        if (y >= skip_from && y < skip_to) continue;
        if (memcmp(p + y * a.width, q + y * a.width, (size_t)a.width * sizeof(Color))) return false;
    }
    return true;
}

static bool is_gold(Color c) { return c.r > 120 && c.r > c.g + 15 && c.g > c.b + 40; }

/* Pixels of r for which test() holds. */
static int count(Image image, Rectangle r, bool (*test)(Color))
{
    const Color *p = image.data;
    int n = 0;
    for (int y = (int)r.y; y < (int)(r.y + r.height) && y < image.height; y++)
        for (int x = (int)r.x; x < (int)(r.x + r.width) && x < image.width; x++)
            if (test(p[y * image.width + x])) n++;
    return n;
}

static Color background;
static bool not_background(Color c) { return c.r != background.r || c.g != background.g || c.b != background.b; }
static bool is_mint(Color c) { const Color m = kit()->mint; return c.r == m.r && c.g == m.g && c.b == m.b; }
static bool is_lit(Color c) { return c.r + c.g + c.b > 150; }   /* the show's backgrounds are dark: anything drawn on them */

/* Every page companion the build lists has its own number, the name its number has, a draw. */
static void check_registry(void)
{
    int listed = 0;
    for (int i = 0; talk_companion_list[i]; i++, listed++) {
        const Companion *c = talk_companion_list[i];
        const char *name = talk_companion_name(c->id);
        CHECK(name && c->name && !strcmp(name, c->name), "companion %d is called %s, its number says %s", c->id,
              c->name ? c->name : "(none)", name ? name : "(no name)");
        CHECK(c->id >= 16, "companion %s has the number %d: 0 to 15 are the second display's own views", c->name, c->id);
        CHECK(c->draw != NULL, "companion %s has no draw", c->name);
        for (int j = 0; j < i; j++) CHECK(talk_companion_list[j]->id != c->id, "two companions have the number %d", c->id);
        CHECK(companion_find(c->id) == c, "companion_find(%d) does not find %s", c->id, c->name);
    }
    CHECK(listed == talk_companion_count, "the list holds %d companions, its count says %d", listed, talk_companion_count);
    CHECK(companion_find(TALK_COMPANION_NONE) == NULL && companion_find(TALK_COMPANION_TIMELINE) == NULL &&
          companion_find(-1) == NULL, "companion_find finds a number that is not a page companion");
}

/* Every companion at three times: a picture (not blank), and the same picture again. */
static void check_pictures(RenderTexture2D target, Font body, Font mono, const LabSnapshot *zero)
{
    const double times[] = { 0, 5, 3600 };
    for (int i = 0; talk_companion_list[i]; i++) {
        const Companion *companion = talk_companion_list[i];
        for (int k = 0; k < 3; k++) {
            CompanionContext c = context(times[k], 1, body, mono, zero);
            Image a = picture(companion, target, &c), b = picture(companion, target, &c);
            CHECK(same_rows(a, b, 0, 0), "%s at t %.0f: two draws give two pictures", companion->name, times[k]);
            CHECK(count(a, (Rectangle){ 0, 0, WIDTH, HEIGHT }, is_lit) > 500, "%s at t %.0f: the picture is blank",
                  companion->name, times[k]);
            UnloadImage(a);
            UnloadImage(b);
        }
    }
}

/* The test card: opaque everywhere (the kit's blend), its bar empty at t = 0, filling with t, and still
 * while held; RUNNING and HELD differ. */
static void check_testcard(RenderTexture2D target, Font body, Font mono, const LabSnapshot *zero)
{
    const Companion *card = companion_find(TALK_COMPANION_TESTCARD);
    CHECK(card != NULL, "the test card is not in this build");
    if (!card) return;
    const Rectangle bar = { 0, 244, WIDTH, 70 };           /* the bar's band: the only mint there is the bar */
    int filled[4];
    const double at[4] = { 0, 0.25, 0.55, 0.95 };
    for (int k = 0; k < 4; k++) {
        CompanionContext c = context(at[k], 1, body, mono, zero);
        Image image = picture(card, target, &c);
        int translucent = 0;
        const Color *p = image.data;
        for (int i = 0; i < WIDTH * HEIGHT; i++) translucent += p[i].a != 255;
        CHECK(translucent == 0, "test card at t %.2f: %d pixels are not opaque (the kit's blend)", at[k], translucent);
        filled[k] = count(image, bar, is_mint);
        UnloadImage(image);
    }
    CHECK(filled[0] == 0, "test card: the bar is not empty at t = 0 (%d mint pixels)", filled[0]);
    CHECK(filled[1] > 0 && filled[1] < filled[2] && filled[2] < filled[3], "test card: the bar does not fill with t (%d %d %d)",
          filled[1], filled[2], filled[3]);
    CHECK(fabs(filled[2] / (double)filled[3] - 0.55 / 0.95) < 0.05, "test card: the bar is not in proportion to t (%d of %d)",
          filled[2], filled[3]);
    CompanionContext running = context(2.5, 1, body, mono, zero), held = context(2.5, 0, body, mono, zero);
    Image a = picture(card, target, &running), b = picture(card, target, &held);
    CHECK(!same_rows(a, b, 0, 0), "test card: RUNNING and HELD look the same");
    CHECK(count(b, bar, is_mint) == 0, "test card: a held clock's bar is still mint");
    UnloadImage(a);
    UnloadImage(b);
}

/* companion_header: the paused line only while a game's clock is held, in the house header's
 * right-hand column, with the subtitle kept 32 px clear of it; nothing else moves. */
static void check_header(RenderTexture2D target, Font body, Font mono, const LabSnapshot *zero)
{
    static LabSnapshot game_held, game_running, no_game_held;
    game_held.play_mode = 1;
    game_held.play.held = PLAY_HELD_TAKEOVER;
    game_running.play_mode = 1;
    no_game_held.play.held = PLAY_HELD_TAKEOVER;
    const Companion *card = companion_find(TALK_COMPANION_TESTCARD);
    if (!card) return;
    const Rectangle band = { 0, 44, WIDTH, 40 };          /* the subtitle's line */
    CompanionContext plain = context(2.5, 1, body, mono, zero), paused = context(2.5, 1, body, mono, &game_held);
    CompanionContext running = context(2.5, 1, body, mono, &game_running), stray = context(2.5, 1, body, mono, &no_game_held);
    Image a = picture(card, target, &plain), b = picture(card, target, &paused);
    Image c = picture(card, target, &running), d = picture(card, target, &stray);
    CHECK(count(a, band, is_gold) == 0, "header: a paused line without a game");
    CHECK(count(b, band, is_gold) > 100, "header: no paused line while the game's clock is held (%d gold pixels)", count(b, band, is_gold));
    CHECK(same_rows(a, b, 44, 84), "header: the paused line moves something outside its line");
    CHECK(same_rows(a, c, 0, 0), "header: a paused line while the game's clock runs");
    CHECK(same_rows(a, d, 0, 0), "header: a paused line with no game");
    UnloadImage(a);
    UnloadImage(c);
    UnloadImage(d);

    /* Where the line is: right-aligned to x 1004; then a subtitle far too long for the room. */
    int left = WIDTH, right = 0;
    const Color *p = b.data;
    for (int y = 44; y < 84; y++)
        for (int x = 0; x < WIDTH; x++)
            if (is_gold(p[y * WIDTH + x])) { if (x < left) left = x; if (x > right) right = x; }
    CHECK(right >= 992 && right <= 1004, "header: the paused line ends at x %d, not at 1004", right);
    UnloadImage(b);
    BeginTextureMode(target);
    ClearBackground(kit()->bg);
    kit_begin(0, 0);
    companion_header(&paused, "ECE453 / A TITLE", "A subtitle far longer than the room the paused line leaves it, so that "
                     "it must be made smaller and then shortened to keep clear of the line on its right");
    kit_end();
    EndTextureMode();
    Image long_line = LoadImageFromTexture(target.texture);
    ImageFlipVertical(&long_line);
    background = kit()->bg;
    int intruding = count(long_line, (Rectangle){ (float)left - 31, 44, 31, 40 }, not_background);
    CHECK(intruding == 0, "header: a long subtitle reaches into the 32 px before the paused line (%d pixels)", intruding);
    CHECK(count(long_line, (Rectangle){ 20, 44, (float)left - 60, 40 }, not_background) > 500, "header: the long subtitle is not drawn");
    UnloadImage(long_line);
}

static int run_checks(RenderTexture2D target, Font body, Font mono)
{
    static LabSnapshot zero;
    check_registry();
    check_pictures(target, body, mono, &zero);
    check_testcard(target, body, mono, &zero);
    check_header(target, body, mono, &zero);
    companions_warm(target, body, mono);            /* prints each companion's time */
    printf("companion check (OpenGL %s): %d companions; %s: %d checks, %d failures\n",
           rlGetVersion() == RL_OPENGL_21 ? "2.1" : "3.3", talk_companion_count, failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
}

/* Every companion number of the deck from 16 up (the page companions) is in this build. */
static int check_deck(void)
{
#ifdef COMPANION_PREVIEW_DECK
    talk_text_load(NULL, NULL);
    check_registry();
    const TalkDeck *d = talk_deck_all();
    int asked = 0;
    for (int i = 0; i < d->count; i++) {
        const TalkSlide *s = &d->slide[i];
        if (s->companion < 16) continue;
        const Companion *c = companion_find(s->companion);
        const char *name = talk_companion_name(s->companion);
        printf("  %-16s companion %3d %-14s %s\n", s->id, s->companion, name ? name : "?", c ? "registered" : "MISSING");
        CHECK(c != NULL, "slide %s asks for companion %d (%s), which this build does not have", s->id, s->companion, name ? name : "?");
        asked++;
    }
    printf("deck check: %d slides of %d ask for a page companion; %s: %d checks, %d failures\n", asked, d->count,
           failures ? "FAILED" : "PASSED", checks, failures);
    return failures ? 1 : 0;
#else
    fprintf(stderr, "This build has no deck (the Pi 3B+ project): run the Pi 5 project's build/companion_preview --check-deck.\n");
    return 2;
#endif
}

static int usage(const char *program)
{
    fprintf(stderr, "usage: %s OUT_DIR NAME|all [--times 0,2.5,3600 | FIRST:LAST:STEP] [--rate R] [--slide ID] [--held]\n"
                    "                [--bench N]\n"
                    "       %s --list | --check | --check-deck\n", program, program);
    return 2;
}

int main(int argc, char **argv)
{
    static char out_dir[PATH_MAX];
    const char *mode = argc >= 2 && argv[1][0] == '-' ? argv[1] : NULL;
    if (mode && strcmp(mode, "--list") && strcmp(mode, "--check") && strcmp(mode, "--check-deck")) return usage(argv[0]);
    if (!mode) {
        if (argc < 3) return usage(argv[0]);
        if (!make_folder(argv[1]) || !realpath(argv[1], out_dir)) { perror(argv[1]); return 2; }   /* before the project folder */
    }
    double times[MAX_TIMES] = { 0, 5, 3600 }, rate = 1;
    int count_times = 3;
    bool held = false;
    const char *slide = NULL;
    int bench_draws = 0;
    for (int i = mode ? 2 : 3; i < argc; i++) {
        if (!strcmp(argv[i], "--times") && i + 1 < argc) {
            if (!(count_times = parse_times(argv[++i], times))) { fprintf(stderr, "bad --times: %s\n", argv[i]); return 2; }
        } else if (!strcmp(argv[i], "--rate") && i + 1 < argc) rate = atof(argv[++i]);
        else if (!strcmp(argv[i], "--slide") && i + 1 < argc) slide = argv[++i];
        else if (!strcmp(argv[i], "--held")) held = true;
        else if (!strcmp(argv[i], "--bench") && i + 1 < argc && atoi(argv[i + 1]) > 0) bench_draws = atoi(argv[++i]);
        else { fprintf(stderr, "unknown argument: %s\n", argv[i]); return usage(argv[0]); }
    }
    if (!lab_paths_enter_project(argv[0])) return 1;
    if (mode && !strcmp(mode, "--list")) {
        for (int i = 0; talk_companion_list[i]; i++) printf("%d %s\n", talk_companion_list[i]->id, talk_companion_list[i]->name);
        return 0;
    }
    if (mode && !strcmp(mode, "--check-deck")) return check_deck();

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED);
    InitWindow(64, 64, "companion preview (hidden)");
    if (!IsWindowReady()) { fputs("no OpenGL context\n", stderr); return 1; }
    Font body = load_font(false), mono = load_font(true);
    companions_init(body, mono);
    RenderTexture2D target = LoadRenderTexture(WIDTH, HEIGHT);
    int status = 0;
    if (mode) status = run_checks(target, body, mono);
    else {
        static LabSnapshot state;
        if (held) { state.play_mode = 1; state.play.held = PLAY_HELD_TAKEOVER; }
        int written = 0, failed = 0;
        for (int i = 0; talk_companion_list[i]; i++) {
            const Companion *companion = talk_companion_list[i];
            if (strcmp(argv[2], "all") && strcmp(argv[2], companion->name)) continue;
            if (slide) take_over(&state, slide, companion->id, rate);
            if (bench_draws) {
                CompanionContext c = context(times[0], rate, body, mono, &state);
                bench(companion, target, &c, bench_draws);
                written++;
                continue;
            }
            for (int k = 0; k < count_times; k++) {
                CompanionContext c = context(times[k], rate, body, mono, &state);
                char path[PATH_MAX + 96];
                snprintf(path, sizeof path, "%s/%s%s%s%s_t%07.2f.png", out_dir, companion->name, slide ? "_" : "", slide ? slide : "",
                         held ? "_paused" : "", times[k]);
                if (save(companion, target, &c, path)) written++;
                else { failed++; fprintf(stderr, "could not write %s\n", path); }
            }
        }
        const char *gl = rlGetVersion() == RL_OPENGL_21 ? "2.1" : "3.3";
        if (bench_draws) printf("companion_preview: %d companions timed (OpenGL %s)\n", written, gl);
        else printf("companion_preview: %d pictures in %s (OpenGL %s)\n", written, out_dir, gl);
        if (!written && !failed) { fprintf(stderr, "no companion named %s (try --list)\n", argv[2]); status = 2; }
        else status = failed ? 1 : 0;
    }
    companions_close();
    UnloadRenderTexture(target);
    if (body.texture.id != GetFontDefault().texture.id) UnloadFont(body);
    if (mono.texture.id != GetFontDefault().texture.id) UnloadFont(mono);
    CloseWindow();
    return status;
}

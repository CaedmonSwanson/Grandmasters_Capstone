/*
 * page_finale.c - the overlay of the window slide finale, "The whole project" (SYSTEM 4 to 8 looped,
 * every link lit, the adapter seated, with this page's own camera).
 *
 * The camera starts where the 3D CRT's glass fills the canvas, so the slide opens on a picture of the
 * talk inside the model's glass; it pulls straight back to the CRT's front (4.5 s), then up and away to
 * the overview of every board (9.5 s), where it sways three degrees either way while the slide stays.
 * Then the thank-you card comes in: THANK YOU, the team line, the four names (only when
 * thanks.members is set in config/talk_text.conf) and Questions? (the lines naming both CRTs and the
 * 3D models' credits at the foot were cut in the user's round 2, 2026-12-07; the credits stay in
 * visual_lab/assets, ATTRIBUTION.txt and LICENSE.txt). The camera for a time is
 * page_finale_camera (pure); the overlay sets the camera for the next frame, enter sets it for t = 0.
 * deck_hw.md 2.11 is the design; with ctx->preview a log line gives the camera at each time drawn.
 */
#include "../hw_captions.h"
#include "../talk_kit.h"
#include "../talk_text.h"
#include "../../tree3d/system_scene.h"

#include <math.h>
#include <stdio.h>

#define PULL_BACK 4.5         /* seconds: out of the glass to the CRT's front */
#define RISE_UP 5.0           /* seconds: from there up to the overview */
#define SWAY 0.05f            /* radians either way once there (about 3 degrees) */
#define SWAY_PERIOD 40.0      /* seconds a sway takes */

/* The camera at slide time t: glass filling the canvas, then the CRT's front, then the overview,
 * swaying about the vertical through its target. Continuous at 4.5 s and at 9.5 s. */
Camera3D page_finale_camera(double t)
{
    Camera3D fill = system_scene_pose(SYSTEM_POSE_CRT_FILL);
    Camera3D front = system_scene_pose(SYSTEM_POSE_CRT_FRONT);
    Camera3D overview = system_scene_pose(SYSTEM_POSE_OVERVIEW);
    if (t < PULL_BACK) return system_scene_pose_blend(fill, front, kit_ease((float)(t / PULL_BACK)));
    if (t < PULL_BACK + RISE_UP) return system_scene_pose_blend(front, overview, kit_ease((float)((t - PULL_BACK) / RISE_UP)));
    float a = SWAY * sinf((float)(2 * PI * (t - PULL_BACK - RISE_UP) / SWAY_PERIOD));
    float dx = overview.position.x - overview.target.x, dy = overview.position.y - overview.target.y;
    overview.position.x = overview.target.x + dx * cosf(a) - dy * sinf(a);   /* world Z is up */
    overview.position.y = overview.target.y + dx * sinf(a) + dy * cosf(a);
    return overview;
}

/* The scene's finale options (as the loop sets them) with the page's camera for time t. */
static void set_camera(double t)
{
    SystemTalk options = { .hide = SYSTEM_HIDE_ALL, .adapter_seated = true, .all_links = true, .camera_on = true };
    options.camera = page_finale_camera(t);
    system_scene_talk(&options);
}

static void enter(const TalkPageContext *ctx)
{
    (void)ctx;
    set_camera(0);
}

/* A line of the card that comes in at `at`, rising 12 px over 0.35 s. */
static void card_line(Font f, const char *s, float x, float y, float px, Color c, float at)
{
    float a = hw_in(at);
    if (a > 0 && s && *s) kit_text_fit(f, s, x, roundf(y + (1 - a) * HW_RISE), px, KIT_NOTE, 1468, kit_alpha(c, a));
}

static void overlay(const TalkPageContext *ctx)
{
    const TalkKit *k = kit();
    hw_begin(ctx);
    double t = ctx->t;
    const char *members = talk_text("thanks.members");
    float question_y = members[0] ? 410 : 372;
    if (ctx->preview) {             /* for the checks: the camera, the three poses and the card's layout, once a time drawn */
        static double logged = -1;
        if (t != logged) {
            static const char *const names[3] = { "glass filling the canvas", "CRT front", "overview" };
            static const int poses[3] = { SYSTEM_POSE_CRT_FILL, SYSTEM_POSE_CRT_FRONT, SYSTEM_POSE_OVERVIEW };
            Camera3D c = page_finale_camera(t);
            printf("Finale camera: t %.2f position %.1f %.1f %.1f target %.1f %.1f %.1f\n", t, c.position.x, c.position.y,
                   c.position.z, c.target.x, c.target.y, c.target.z);
            for (int i = 0; i < 3; i++) {
                Camera3D p = system_scene_pose(poses[i]);
                printf("Finale pose %s: position %.1f %.1f %.1f target %.1f %.1f %.1f\n", names[i], p.position.x, p.position.y,
                       p.position.z, p.target.x, p.target.y, p.target.z);
            }
            printf("Finale card: %s, Questions? at y %.0f\n", members[0] ? "the names on one line" : "no names", question_y);
            fflush(stdout);
            logged = t;
        }
    }

    /* THANK YOU rises over 0.6 s; then the team, the names, the question. */
    float a = kit_ease_out(kit_seg(t, 9.6, 0.6));
    if (a > 0) kit_text(k->body, talk_text_or("thanks.head", "THANK YOU"), 58, roundf(150 + (1 - a) * 24), 150, kit_alpha(k->ink, a));
    card_line(k->mono, talk_text_or("team_line", "THE GRANDMASTERS  /  ECE 453  /  TEAM 05"), 66, 316, 34, k->mint, 10.3f);
    if (members[0]) card_line(k->body, members, 66, 362, 30, k->ink, 10.7f);
    card_line(k->body, talk_text_or("thanks.line", "Questions?"), 66, question_y, 44, k->gold, 11.2f);
    hw_end();

    set_camera(ctx->paused || ctx->held ? t : t + ctx->dt);   /* the scene draws the next frame with it */
}

const TalkPage page_finale = { .id = "finale", .enter = enter, .overlay = overlay,
                               .needs = "the SYSTEM scene and config/talk_text.conf (thanks.*, team_line)" };

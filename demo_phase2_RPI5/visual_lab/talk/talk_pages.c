/*
 * talk_pages.c - finding a page by its slide's id, and the card a slide shows while its
 * drawing is not built yet. See talk_page.h.
 *
 * The list of pages is written by the build (build/gen/talk_page_list.c, from every
 * file in visual_lab/talk/pages), so this file never names a page. The stub card is
 * what every slide draws in the foundation: the slide's title large, its id, kind and
 * planned seconds, which lane makes it real, its clock, and for a window slide the
 * scene and the seconds it plays. It is drawn in the page's local coordinates, inside
 * kit_begin(0, 96), at the positions of CONTRACT.md section 7.
 */
#include "talk_page.h"
#include "talk_kit.h"
#include "talk_text.h"

#include <stdio.h>
#include <string.h>

const TalkPage *talk_page_find(const char *id)
{
    if (!id) return NULL;
    for (int i = 0; talk_page_list[i]; i++)
        if (talk_page_list[i]->id && !strcmp(talk_page_list[i]->id, id)) return talk_page_list[i];
    return NULL;
}

static const char *scene_name(TalkScene scene)
{
    switch (scene) {
    case TALK_TREE_FLIGHT: return "TREE FLIGHT";
    case TALK_TREE_FINAL:  return "TREE FINAL";
    case TALK_TREE_REPLAY: return "TREE REPLAY";
    case TALK_RFID:        return "RFID";
    case TALK_SCAN:        return "SCAN";
    case TALK_SYSTEM:      return "SYSTEM";
    default:               return "-";
    }
}

/* The lane whose loop work draws a scene's window (LANES.md wave 2). */
static const char *scene_lane(TalkScene scene)
{
    return scene == TALK_SYSTEM ? "loop-b2" : "loop-b";
}

/* A number as written in the deck, without trailing zeros: 4, 49.9, 22.99. */
static const char *number(double v, char *out, size_t size)
{
    int n = snprintf(out, size, "%.2f", v);
    if (n < 0 || (size_t)n >= size) { snprintf(out, size, "-"); return out; }
    char *dot = strchr(out, '.');
    if (dot) {
        char *end = out + strlen(out) - 1;
        while (end > dot && *end == '0') *end-- = 0;
        if (end == dot) *end = 0;
    }
    return out;
}

/* A window's time: "4 s"; the end of a tree segment: "END"; a negative tree time counts back from
 * that end: "END - 0.5 s" (talk_deck.h). */
static const char *seconds(double s, char *out, size_t size)
{
    char n[24];
    if (s >= TALK_TO_END) snprintf(out, size, "END");
    else if (s < 0) snprintf(out, size, "END - %s s", number(-s, n, sizeof n));
    else snprintf(out, size, "%s s", number(s, n, sizeof n));
    return out;
}

static const char *kind_name(TalkKind kind)
{
    return kind == TALK_WINDOW ? "window" : kind == TALK_PAGE ? "page" : "video";
}

static const char *end_name(TalkEnd end)
{
    return end == TALK_END_LOOP ? "LOOP" : end == TALK_END_PINGPONG ? "BACK AND FORTH" : end == TALK_END_CYCLE ? "BOTH IN TURN" : "HOLD";
}

void talk_page_stub(const TalkPageContext *ctx)
{
    if (!ctx || !ctx->slide) return;
    const TalkSlide *s = ctx->slide;
    const TalkKit *k = kit();
    char line[256], a[48], b[48];

    kit_text_fit(k->body, s->title, 64, 300, KIT_TITLE, 40, ctx->w - 128, k->ink);

    snprintf(line, sizeof line, "%s  /  %s  /  planned %g s", s->id, kind_name(s->kind), s->planned);
    kit_text(k->mono, line, 66, 392, 30, k->mint);

    if (s->kind == TALK_PAGE) {
        const TalkPage *page = talk_page_find(s->id);
        snprintf(line, sizeof line, "NOT BUILT YET: %s", page && page->needs ? page->needs : "no page with this id");
    } else if (s->kind == TALK_WINDOW) {
        const TalkPage *overlay = s->overlay ? talk_page_find(s->overlay) : NULL;
        if (overlay && overlay->needs)
            snprintf(line, sizeof line, "NOT BUILT YET: the scene, lane %s; its overlay, %s", scene_lane(s->window[0].scene), overlay->needs);
        else
            snprintf(line, sizeof line, "NOT BUILT YET: the scene, lane %s", scene_lane(s->window[0].scene));
    } else {
        snprintf(line, sizeof line, "NOT BUILT YET: the video, lane loop-c");
    }
    kit_text(k->mono, line, 66, 440, KIT_NOTE, k->gold);

    if (snprintf(line, sizeof line, "t = %.2f s", ctx->t) > 0) kit_text(k->mono, line, 66, 480, KIT_NOTE, k->muted);

    if (s->kind == TALK_WINDOW) {
        int n = snprintf(line, sizeof line, "WINDOW %s %s > %s", scene_name(s->window[0].scene),
                         seconds(s->window[0].begin, a, sizeof a), seconds(s->window[0].end, b, sizeof b));
        if (s->window[1].scene != TALK_NO_SCENE && n > 0 && (size_t)n < sizeof line)
            n += snprintf(line + n, sizeof line - (size_t)n, ", THEN %s > %s",
                          seconds(s->window[1].begin, a, sizeof a), seconds(s->window[1].end, b, sizeof b));
        if (n > 0 && (size_t)n < sizeof line) snprintf(line + n, sizeof line - (size_t)n, "  /  %s", end_name(s->end));
        kit_text(k->mono, line, 66, 520, KIT_NOTE, k->muted);
    } else if (s->kind == TALK_VIDEO) {
        snprintf(line, sizeof line, "VIDEO %s > %s OF THE FILE", seconds(talk_setting("video_start", 0), a, sizeof a),
                 seconds(talk_setting("video_end", 30), b, sizeof b));
        kit_text(k->mono, line, 66, 520, KIT_NOTE, k->muted);
    }
}

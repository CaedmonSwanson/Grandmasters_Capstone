/*
 * talk_kit_stats.h - what the drawing kit (talk_kit.h) has drawn since the last reset.
 *
 * Every piece of the kit counts what it hands the GPU: rectangles, lines, triangles,
 * glyphs and texture copies are one quad each, a circle is raylib's 18 quads, and a
 * flatten is one quad plus two batch flushes. The kit_sheet page prints these numbers
 * when it is drawn for a capture (ctx->preview), the kit's test checks the sheet against
 * the spine's budget (under 4,000 primitives a page, spine.md 2.7.3), and the first deploy
 * reads them beside the Pi 5's frame times. talk_kit.h is frozen, so the counters live
 * here; only the kit's own files and its test include this header.
 */
#ifndef TALK_KIT_STATS_H
#define TALK_KIT_STATS_H

typedef struct {
    unsigned quads;     /* every primitive, as quads (a glyph, a rectangle, a line, a texture copy: 1; a circle: 18) */
    unsigned glyphs;    /* of the quads, glyphs */
    unsigned texts;     /* text calls */
    unsigned flattens;  /* kit_flatten calls, kit_panel's included */
} KitStats;

void kit_stats_reset(void);
KitStats kit_stats(void);

#endif

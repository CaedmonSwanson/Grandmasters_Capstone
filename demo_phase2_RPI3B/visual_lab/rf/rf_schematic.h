/*
 * rf_schematic.h - one antenna channel's matching network drawn as a schematic, for the second
 * display's two RF companions (rf.md 2.11): the reader chip, the EMC inductors and capacitors, the
 * antenna switch, the U.FL where the team's network analyser was connected, the series and parallel
 * capacitors, the damping resistors and the real spiral of the coil, both halves of the balanced
 * network on two rails.
 *
 * Parts light gold as the Smith page's path reaches them (the node numbers of rf_match.h: 0 the
 * antenna to 6 the EMC inductors), so the second CRT follows the main one. The U.FL is drawn between
 * the switch and the series capacitors, lilac when the data file holds the measurement taken there.
 * Everything goes through the drawing kit inside the caller's kit_begin(0, 0) block (the Pi 3B+'s
 * OpenGL 2.1 path), ASCII only, nothing under 18 px.
 */
#ifndef LAB_RF_SCHEMATIC_H
#define LAB_RF_SCHEMATIC_H

#include "raylib.h"
#include "rf_data.h"

/* The colour of what was measured, as on the main CRT's pages (rf_draw.h RF_MEASURED). */
#define RF_SCHEMATIC_MEASURED ((Color){ 200, 160, 255, 255 })

/* Draws the network into panel. lit_through: nodes 0 to that index are lit (-1 none); only: one
 * node lit alone at brightness pulse 0..1 (-1 none). d may be NULL (a plain coil, no U.FL colour). */
void rf_schematic_draw(Rectangle panel, int lit_through, int only, float pulse, const RfData *d, Font body, Font mono);

/* "47.5 +j1.7 ohm" (ASCII), into one of four rotating buffers. */
const char *rf_schematic_ohms(double r_ohm, double x_ohm);

#endif

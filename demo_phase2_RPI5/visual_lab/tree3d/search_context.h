#ifndef LAB_SEARCH_CONTEXT_H
#define LAB_SEARCH_CONTEXT_H
#include "presentation.h"
#include "../live/live_data.h"
#include <stdbool.h>
/* Loads the checked .context.tsv sidecar generated from this exact trace.
 * Stats are actual cumulative SearchContext samples at completed depths.
 * Their measured recording times do not follow the 15-second replay clock. */
bool search_context_load(const char *trace_path);
void search_context_fill(LabSnapshot *state,double tree_time,double focus_ply);
int search_context_iteration(double tree_time);
bool search_context_validate(void);
void search_context_begin_live(void);
void search_context_update_live(const LabLiveState *state);
void search_context_fill_live(LabSnapshot *state,double tree_time,double focus_ply,int pv_iteration);
#endif

#ifndef LAB_LIVE_VIEW_H
#define LAB_LIVE_VIEW_H

#include "trace_data.h"
#include "../live/live_data.h"
#include <stddef.h>

/* The presentation thread owns these calls. Disk parsing runs in a separate
 * thread and never touches the displayed Trace or any graphics object. */
bool live_view_start(const char *stockfish,int depth,int time_ms);
/* Play mode (visual_lab/play): one search of the position after moves (UCI from the
 * initial position, "" for the start) for up to time_ms (at most 99 s), shown like a
 * game's turn 0. The bot's move arrives as the state's own_uci, with search_finished
 * set; the worker then waits until live_view_close() or the next start. */
bool live_view_start_search(const char *moves,int depth,int time_ms);
void live_view_poll(void);
bool live_view_request_turn(unsigned turn);
/* Request an early commit without waiting for parsing or engine completion.
 * depth=0 selects the worker's latest completed iteration. Repeated requests
 * for the selected turn are idempotent; a stale/future turn is rejected. */
bool live_view_finish_turn(unsigned turn,unsigned depth);
const LabLiveState *live_view_state(void);
bool live_view_take_trace(Trace *out,unsigned *turn,int *depth);
/* With a builder set, every imported trace is also laid out on the loader
 * thread (main.c passes tree_build): take_built hands over the trace and that
 * geometry together (built is NULL when the builder failed or none is set). */
void live_view_set_builder(void *(*build)(const Trace *trace),void (*release)(void *built));
bool live_view_take_built(Trace *out,void **built,unsigned *turn,int *depth);
/* The next turn, before the presentation reaches it: ask the worker to start
 * turn (= current + 1) now and import and lay out its startup depth in the
 * background. Nothing shown changes. take_prefetch hands the result over once
 * (false until it is ready); the next live_view_request_turn(turn) then adopts
 * its state at once and does not import that depth again. Idempotent. */
bool live_view_prefetch(unsigned turn);
bool live_view_take_prefetch(Trace *out,void **built,LabLiveState *state,unsigned *turn,int *depth);
bool live_view_loading(void);
const char *live_view_error(void);
const char *live_view_session(void);
void live_view_close(void);

/* Synchronous offline validation; the viewer invokes the same parser on its
 * background thread. On failure, out remains unchanged. Free out->nodes after
 * a successful import when it is no longer owned by the displayed geometry. */
bool live_view_load_trace(const char *session,const LabLiveState *state,
                          Trace *out,char *error,size_t error_size);
#endif

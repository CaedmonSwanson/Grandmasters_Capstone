/*
 * live_data.h - what the search worker (worker.c, build/live_game_worker) and its
 * readers share through a session folder: the state of a search (LabLiveState, one
 * binary snapshot rewritten whole at each published step), each completed depth's
 * recorded tree (depth-NN.tsv), and the small request files a viewer writes back.
 *
 * The readers are the 3D tree's loader (tree3d/live_view.c), the stored search of
 * the talk, and the visitor's game (play/bot_search.c), which needs only numbers:
 * for it the worker also writes progress.txt, the engine's running node count
 * between two published depths (LabLiveProgress). PROTOCOL.txt describes the files.
 * This is local process data in the machine's own layout, never a network format.
 */
#ifndef LAB_LIVE_DATA_H
#define LAB_LIVE_DATA_H
#include "../tree3d/presentation.h"
#include <stdbool.h>
#include <stdint.h>

#define LAB_LIVE_MAGIC UINT32_C(0x45314c47)
/* Version 4 (2026-12-09, lane bots-depth): LAB_LIVE_DEPTH 10 -> 16, so the visitor's game can give an
 * iterative-deepening bot 16 plies (the user: "set the max and default to 16 plies"). A version 3
 * state (10 depths: a stored search recorded before, talk_session/) is still read: live_io.c widens
 * it. The old show and the old play mode keep their own limit, LAB_LIVE_SHOW_DEPTH. */
#define LAB_LIVE_VERSION 4u
#define LAB_LIVE_DEPTH 16
#define LAB_LIVE_DEPTH_V3 10
#define LAB_LIVE_SHOW_DEPTH 10   /* the old play mode's search depth, as before version 4 */
#define LAB_LIVE_PV 10
/* Records one completed iteration's file may hold (readers reject more), and
 * the recording buffer the worker uses by default (--capacity). The worker
 * spreads an even sample of the whole search over that buffer (tree_view/trace.c).
 * Default (2026-11-16 merge): 500,000 on the Pi 5, 1,000,000 on a Mac. The renderer
 * still lays out and uploads every completed depth again at each depth install; on
 * the Pi 5 that work evicts the render thread from the shared cache, and 1,000,000
 * missed 13-15 refreshes in each of the two install windows of a turn's opening
 * (500,000: 6-8; steady state 70.0 fps either way). config/quality.conf
 * live.capacity overrides it on either machine. */
#define LAB_LIVE_GEOMETRY_LIMIT 8000000u
#if defined(__APPLE__)
#define LAB_LIVE_GEOMETRY_DEFAULT 1000000u
#else
#define LAB_LIVE_GEOMETRY_DEFAULT 500000u
#endif
enum { LAB_LIVE_STARTING, LAB_LIVE_SEARCHING, LAB_LIVE_OPPONENT,
       LAB_LIVE_READY, LAB_LIVE_TERMINAL, LAB_LIVE_ERROR };
typedef struct {
    /* candidates/visited/skipped describe the bounded display recording.
     * stats contains unscaled counters from the complete real engine search. */
    uint32_t available, depth, candidates, visited, skipped, truncated;
    int32_t score_cp, pv_length, root_moves;
    int32_t pv_from[LAB_LIVE_PV], pv_to[LAB_LIVE_PV], pv_type[LAB_LIVE_PV];
    char pv_san[LAB_LIVE_PV][20], pv_uci[LAB_LIVE_PV][6];
    char pv_board[LAB_LIVE_PV+1][64];
    LabSearchStats stats;
    uint64_t trace_fingerprint;
} LabLiveIteration;
/* Immutable iteration files and atomic state snapshots; native local ABI,
 * deliberately not a future Ethernet wire protocol. A fresh worker owns a
 * fresh game. turn is the number of completed White+Black pairs before search. */
typedef struct {
    uint32_t magic, version, bytes, revision, turn, phase;
    uint32_t working_depth, completed_depth, committed_depth, search_finished, maximum_depth, search_ms, opponent_elo;
    int32_t own_from, own_to, reply_from, reply_to, result, reason;
    char own_uci[6], reply_uci[6], own_san[20], reply_san[20];
    char bot_white[64], bot_black[64], root_board[64], after_our_board[64], final_board[64];
    char error[256], result_text[64];
    double started_at, updated_at;
    LabLiveIteration iteration[LAB_LIVE_DEPTH+1];
} LabLiveState;

bool lab_live_read_state(const char *session,LabLiveState *out);
bool lab_live_write_state(const char *session,const LabLiveState *state);
bool lab_live_request(const char *session,unsigned turn);
bool lab_live_read_request(const char *session,unsigned *turn);
/* End this turn's search without advancing the game twice. depth=0 selects the
 * latest complete iteration after stopping the child. A positive depth selects
 * that exact retained iteration (or latest if the requested one is unavailable).
 * Requests before min(6, maximum_depth) queue unless search finishes sooner. */
bool lab_live_finish(const char *session,unsigned turn,unsigned depth);
bool lab_live_read_finish(const char *session,unsigned *turn,unsigned *depth);
bool lab_live_trace_path(char *out,unsigned capacity,const char *session,unsigned turn,unsigned depth);
bool lab_live_turn_state_path(char *out,unsigned capacity,const char *session,unsigned turn);
bool lab_live_read_turn(const char *session,unsigned turn,LabLiveState *out);
bool lab_live_write_turn(const char *session,const LabLiveState *state);
uint64_t lab_live_fingerprint(const char *path);
/* A search in progress (--search, the visitor's game): the engine's own counters,
 * sampled by the worker at most ten times a second between the depth publications,
 * in progress.txt ("nodes seconds working_depth completed_depth"). nodes counts the
 * main search (SearchContext.nodes_visited, quiescence not included); seconds since
 * the search started, by the worker's clock. Not part of LabLiveState, so a stored
 * session stays readable and a reader that does not know the file loses nothing. */
typedef struct { uint64_t nodes; double seconds; uint32_t working_depth, completed_depth; } LabLiveProgress;
bool lab_live_write_progress(const char *session,const LabLiveProgress *progress);
bool lab_live_read_progress(const char *session,LabLiveProgress *out);
#endif

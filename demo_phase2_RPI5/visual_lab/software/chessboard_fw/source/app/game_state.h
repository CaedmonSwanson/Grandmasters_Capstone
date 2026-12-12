/**
 * @file game_state.h
 * @brief
 * Physical board model and move detection. Pure C (no RTOS, no HAL) so it can
 * be unit tested on a PC.
 *
 * Three layers:
 *   1. Debounce:  raw per-square readings (empty / tag UID / error) become a
 *                 debounced "physical" state after GAME_DEBOUNCE_READS
 *                 identical reads. Read errors never change the state.
 *   2. Identity:  a UID -> piece table, filled by gs_calibrate(), turns tags
 *                 into chess-engine piece codes.
 *   3. Moves:     the physical state is compared with a "baseline" (the state
 *                 after the last reported move). Once the board has been quiet
 *                 for stable_ms the difference is classified as a move; the
 *                 baseline then advances and state_seq increments.
 */
#ifndef GAME_STATE_H
#define GAME_STATE_H

#include <stdbool.h>
#include <stdint.h>

#include "app_config.h"
#include "packet_protocol.h"

#define GS_UID_MAX      10u

typedef struct
{
    uint8_t len;                /* 0 = no tag */
    uint8_t b[GS_UID_MAX];
} gs_uid_t;

typedef struct
{
    uint8_t  status;            /* PKT_SQ_EMPTY / PKT_SQ_TAG / PKT_SQ_NO_READER (debounced) */
    gs_uid_t uid;
    uint8_t  cand_status;       /* Debounce candidate */
    gs_uid_t cand_uid;
    uint8_t  cand_count;
    uint8_t  last_raw_status;   /* Last raw read, for diagnostics */
    uint8_t  last_err;
} gs_square_t;

typedef struct
{
    gs_uid_t uid;
    uint8_t  piece;
} gs_binding_t;

typedef struct
{
    gs_square_t  sq[NUM_SQUARES];

    /* Baseline: physical state after the last committed change */
    uint8_t      base_status[NUM_SQUARES];
    gs_uid_t     base_uid[NUM_SQUARES];
    uint8_t      base_piece[NUM_SQUARES];

    gs_binding_t bind[GAME_MAX_TAGS];
    uint8_t      nbind;

    uint16_t     state_seq;
    uint32_t     change_count;          /* Debounced changes since boot */
    uint32_t     last_change_ms;
    uint32_t     unresolved_reported;   /* change_count when last UNRESOLVED was sent */
} game_state_t;

typedef enum
{
    GS_EVAL_NONE = 0,       /* Nothing to report (no diff, not quiet yet, or partial) */
    GS_EVAL_MOVE,           /* *move filled in; baseline advanced                     */
    GS_EVAL_UNRESOLVED,     /* Diff could not be classified; report the board once    */
} gs_eval_t;

typedef struct
{
    uint8_t square;
    uint8_t kind;           /* PKT_SQEVT_* */
    uint8_t piece;
} gs_square_change_t;

void gs_init(game_state_t *gs);

/*
 * Feed one raw reading. status: PKT_SQ_EMPTY, PKT_SQ_TAG, PKT_SQ_ERROR or
 * PKT_SQ_NO_READER. Returns true (and fills *change) when the debounced
 * state of the square changed.
 */
bool gs_observe(game_state_t *gs, uint8_t square, uint8_t status, const uint8_t *uid,
                uint8_t uid_len, uint8_t err, uint32_t now_ms, gs_square_change_t *change);

uint8_t  gs_piece_at(const game_state_t *gs, uint8_t square);
void     gs_pieces(const game_state_t *gs, uint8_t pieces[NUM_SQUARES]);
uint64_t gs_occupancy(const game_state_t *gs);
bool     gs_differs(const game_state_t *gs);
bool     gs_is_stable(const game_state_t *gs, uint32_t now_ms, uint32_t stable_ms);

gs_eval_t gs_evaluate(game_state_t *gs, uint32_t now_ms, uint32_t stable_ms,
                      uint32_t removal_ms, pkt_move_t *move);

/* Accept the current physical state as the baseline (no rebinding). */
void gs_resync(game_state_t *gs);

/* Bind the tags currently on the board to expected[] (or the standard start
 * position), then resync. */
void gs_calibrate(game_state_t *gs, const uint8_t expected[NUM_SQUARES], uint8_t flags,
                  pkt_calibrate_result_t *res);

/* The standard chess start position in engine encoding. */
extern const uint8_t gs_standard_position[NUM_SQUARES];

#endif /* GAME_STATE_H */

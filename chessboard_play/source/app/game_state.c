/**
 * @file game_state.c
 * @brief Debounce, UID -> piece binding and move classification.
 */
#include "game_state.h"

#include <string.h>

#define W(p)    (uint8_t)(p)
#define B(p)    (uint8_t)((p) | PKT_PIECE_BLACK)

const uint8_t gs_standard_position[NUM_SQUARES] =
{
    /* rank 1 */ W(4), W(2), W(3), W(5), W(6), W(3), W(2), W(4),
    /* rank 2 */ W(1), W(1), W(1), W(1), W(1), W(1), W(1), W(1),
    /* rank 3 */ 0, 0, 0, 0, 0, 0, 0, 0,
    /* rank 4 */ 0, 0, 0, 0, 0, 0, 0, 0,
    /* rank 5 */ 0, 0, 0, 0, 0, 0, 0, 0,
    /* rank 6 */ 0, 0, 0, 0, 0, 0, 0, 0,
    /* rank 7 */ B(1), B(1), B(1), B(1), B(1), B(1), B(1), B(1),
    /* rank 8 */ B(4), B(2), B(3), B(5), B(6), B(3), B(2), B(4),
};

#define FILE_OF(sq)     ((uint8_t)((sq) & 7u))
#define RANK_OF(sq)     ((uint8_t)((sq) >> 3))
#define TYPE_OF(p)      ((uint8_t)((p) & PKT_PIECE_TYPE_MASK))
#define MAX_DIFF        4u

/******************************************************************************/
/* Helpers                                                                    */
/******************************************************************************/

static bool uid_eq(const gs_uid_t *a, const gs_uid_t *b)
{
    return (a->len == b->len) && (memcmp(a->b, b->b, a->len) == 0);
}

static void uid_set(gs_uid_t *dst, const uint8_t *src, uint8_t len)
{
    memset(dst, 0, sizeof(*dst));
    if (len > GS_UID_MAX)
    {
        len = GS_UID_MAX;
    }
    dst->len = len;
    if ((src != NULL) && (len > 0))
    {
        memcpy(dst->b, src, len);
    }
}

static uint8_t lookup_piece(const game_state_t *gs, const gs_uid_t *uid)
{
    for (uint8_t i = 0; i < gs->nbind; i++)
    {
        if (uid_eq(&gs->bind[i].uid, uid))
        {
            return gs->bind[i].piece;
        }
    }
    return PKT_PIECE_UNKNOWN;
}

static uint8_t piece_of(const game_state_t *gs, uint8_t status, const gs_uid_t *uid)
{
    return (status == PKT_SQ_TAG) ? lookup_piece(gs, uid) : PKT_PIECE_EMPTY;
}

static void commit_square(game_state_t *gs, uint8_t sq)
{
    if (gs->sq[sq].status == PKT_SQ_NO_READER)
    {
        return;     /* Keep the last known baseline for squares we cannot see */
    }
    gs->base_status[sq] = gs->sq[sq].status;
    gs->base_uid[sq] = gs->sq[sq].uid;
    gs->base_piece[sq] = piece_of(gs, gs->sq[sq].status, &gs->sq[sq].uid);
}

static void commit_all(game_state_t *gs)
{
    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        commit_square(gs, sq);
    }
    gs->state_seq++;
}

static bool base_occupied(const game_state_t *gs, uint8_t sq)
{
    return gs->base_status[sq] == PKT_SQ_TAG;
}

static bool now_occupied(const game_state_t *gs, uint8_t sq)
{
    return gs->sq[sq].status == PKT_SQ_TAG;
}

/* Pawn reaching the last rank: promotion type from the piece now on 'to' */
static uint8_t promo_type(const game_state_t *gs, uint8_t mover, uint8_t to)
{
    uint8_t now = piece_of(gs, gs->sq[to].status, &gs->sq[to].uid);

    if ((TYPE_OF(mover) != PKT_PIECE_PAWN) || ((RANK_OF(to) != 0) && (RANK_OF(to) != 7)))
    {
        return PKT_MOVE_NORMAL;
    }
    switch (TYPE_OF(now))
    {
        case PKT_PIECE_KNIGHT: return PKT_MOVE_PROMO_KNIGHT;
        case PKT_PIECE_BISHOP: return PKT_MOVE_PROMO_BISHOP;
        case PKT_PIECE_ROOK:   return PKT_MOVE_PROMO_ROOK;
        default:               return PKT_MOVE_PROMO_QUEEN;  /* Queen, pawn left on, or unknown tag */
    }
}

/******************************************************************************/
/* Public                                                                     */
/******************************************************************************/

void gs_init(game_state_t *gs)
{
    memset(gs, 0, sizeof(*gs));
    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        gs->sq[sq].status = PKT_SQ_NO_READER;
        gs->sq[sq].cand_status = PKT_SQ_NO_READER;
        gs->base_status[sq] = PKT_SQ_EMPTY;
    }
}

bool gs_observe(game_state_t *gs, uint8_t square, uint8_t status, const uint8_t *uid,
                uint8_t uid_len, uint8_t err, uint32_t now_ms, gs_square_change_t *change)
{
    gs_square_t *s;
    gs_uid_t     u;
    bool         first_sight;

    if (square >= NUM_SQUARES)
    {
        return false;
    }
    s = &gs->sq[square];
    s->last_raw_status = status;
    s->last_err = err;

    /* Read errors (collisions, framing, timeouts) never move the state */
    if (status == PKT_SQ_ERROR)
    {
        return false;
    }

    uid_set(&u, (status == PKT_SQ_TAG) ? uid : NULL, (status == PKT_SQ_TAG) ? uid_len : 0);

    if ((s->cand_status == status) && uid_eq(&s->cand_uid, &u))
    {
        if (s->cand_count < 255u)
        {
            s->cand_count++;
        }
    }
    else
    {
        s->cand_status = status;
        s->cand_uid = u;
        s->cand_count = 1;
    }

    /* A lost reader takes effect immediately, and so does a tag read (its UID is
     * positive evidence). An empty square needs GAME_DEBOUNCE_READS reads in a row,
     * so one missed read never looks like a lifted piece. */
    if ((status == PKT_SQ_EMPTY) && (s->cand_count < GAME_DEBOUNCE_READS))
    {
        return false;
    }
    if ((s->status == status) && uid_eq(&s->uid, &u))
    {
        return false;
    }

    first_sight = (s->status == PKT_SQ_NO_READER);
    s->status = status;
    s->uid = u;
    gs->change_count++;
    gs->last_change_ms = now_ms;

    /* A square seen for the first time (boot, reader recovered) starts as baseline */
    if (first_sight && (status != PKT_SQ_NO_READER) && (gs->state_seq == 0))
    {
        commit_square(gs, square);
    }

    if (change != NULL)
    {
        change->square = square;
        change->piece = piece_of(gs, status, &u);
        if (status == PKT_SQ_EMPTY)
        {
            change->kind = PKT_SQEVT_REMOVED;
        }
        else if (base_occupied(gs, square) || first_sight)
        {
            change->kind = PKT_SQEVT_REPLACED;
        }
        else
        {
            change->kind = PKT_SQEVT_PLACED;
        }
    }
    return status != PKT_SQ_NO_READER;
}

uint8_t gs_piece_at(const game_state_t *gs, uint8_t square)
{
    const gs_square_t *s = &gs->sq[square & 63u];

    return piece_of(gs, s->status, &s->uid);
}

void gs_pieces(const game_state_t *gs, uint8_t pieces[NUM_SQUARES])
{
    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        pieces[sq] = gs_piece_at(gs, sq);
    }
}

uint64_t gs_occupancy(const game_state_t *gs)
{
    uint64_t occ = 0;

    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        if (now_occupied(gs, sq))
        {
            occ |= 1ull << sq;
        }
    }
    return occ;
}

bool gs_differs(const game_state_t *gs)
{
    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        if (gs->sq[sq].status == PKT_SQ_NO_READER)
        {
            continue;
        }
        if ((gs->sq[sq].status != gs->base_status[sq]) ||
            (now_occupied(gs, sq) && !uid_eq(&gs->sq[sq].uid, &gs->base_uid[sq])))
        {
            return true;
        }
    }
    return false;
}

bool gs_is_stable(const game_state_t *gs, uint32_t now_ms, uint32_t stable_ms)
{
    return (uint32_t)(now_ms - gs->last_change_ms) >= stable_ms;
}

gs_eval_t gs_evaluate(game_state_t *gs, uint32_t now_ms, uint32_t stable_ms,
                      uint32_t removal_ms, pkt_move_t *move)
{
    uint8_t v[MAX_DIFF], f[MAX_DIFF], c[MAX_DIFF];
    uint8_t nv = 0, nf = 0, nc = 0;
    uint32_t quiet = (uint32_t)(now_ms - gs->last_change_ms);

    if (quiet < stable_ms)
    {
        return GS_EVAL_NONE;
    }

    /* Vacated, filled and changed squares relative to the baseline */
    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        bool was, is;

        if (gs->sq[sq].status == PKT_SQ_NO_READER)
        {
            continue;
        }
        was = base_occupied(gs, sq);
        is = now_occupied(gs, sq);

        if (was && !is)
        {
            if (nv < MAX_DIFF) v[nv] = sq;
            nv++;
        }
        else if (!was && is)
        {
            if (nf < MAX_DIFF) f[nf] = sq;
            nf++;
        }
        else if (was && is && !uid_eq(&gs->sq[sq].uid, &gs->base_uid[sq]))
        {
            if (nc < MAX_DIFF) c[nc] = sq;
            nc++;
        }
    }

    if ((nv | nf | nc) == 0)
    {
        return GS_EVAL_NONE;
    }

    memset(move, 0, sizeof(*move));
    move->captured = PKT_PIECE_EMPTY;
    move->captured_sq = PKT_SQUARE_NONE;
    move->type = PKT_MOVE_NORMAL;

    /* a) Quiet move: one square vacated, one filled */
    if ((nv == 1) && (nf == 1) && (nc == 0))
    {
        uint8_t from = v[0], to = f[0];
        uint8_t mover = gs->base_piece[from];

        move->from = from;
        move->to = to;
        move->piece = mover;

        if ((TYPE_OF(mover) == PKT_PIECE_KING) && (RANK_OF(from) == RANK_OF(to)) &&
            ((FILE_OF(to) == FILE_OF(from) + 2u) || (FILE_OF(to) + 2u == FILE_OF(from))))
        {
            /* King's half of castling; the rook move follows as its own move */
            move->type = (FILE_OF(to) > FILE_OF(from)) ? PKT_MOVE_CASTLE_KING : PKT_MOVE_CASTLE_QUEEN;
        }
        else if ((TYPE_OF(mover) == PKT_PIECE_PAWN) && (FILE_OF(from) != FILE_OF(to)))
        {
            /* Pawn moved diagonally onto an empty square: en passant. The
             * captured pawn's removal follows as a separate removal. */
            uint8_t victim = (uint8_t)(RANK_OF(from) * 8u + FILE_OF(to));
            move->type = PKT_MOVE_EN_PASSANT;
            move->captured_sq = victim;
            move->captured = gs->base_piece[victim];
        }
        else
        {
            move->type = promo_type(gs, mover, to);
        }
        commit_all(gs);
        move->state_seq = gs->state_seq;
        return GS_EVAL_MOVE;
    }

    /* b) Capture: one vacated, one square's tag replaced */
    if ((nv == 1) && (nf == 0) && (nc == 1))
    {
        uint8_t from = v[0], to = c[0];

        move->from = from;
        move->to = to;
        move->piece = gs->base_piece[from];
        move->captured = gs->base_piece[to];
        move->captured_sq = to;
        move->type = promo_type(gs, move->piece, to);
        commit_all(gs);
        move->state_seq = gs->state_seq;
        return GS_EVAL_MOVE;
    }

    /* c) Both halves of castling at once: two vacated, two filled, one is the king */
    if ((nv == 2) && (nf == 2) && (nc == 0))
    {
        for (uint8_t i = 0; i < 2; i++)
        {
            uint8_t ks = v[i];

            if (TYPE_OF(gs->base_piece[ks]) != PKT_PIECE_KING)
            {
                continue;
            }
            for (uint8_t j = 0; j < 2; j++)
            {
                uint8_t to = f[j];
                bool    same_tag = uid_eq(&gs->sq[to].uid, &gs->base_uid[ks]);
                bool    two_files = (RANK_OF(to) == RANK_OF(ks)) &&
                                    ((FILE_OF(to) == FILE_OF(ks) + 2u) || (FILE_OF(to) + 2u == FILE_OF(ks)));
                if (same_tag || two_files)
                {
                    move->from = ks;
                    move->to = to;
                    move->piece = gs->base_piece[ks];
                    move->type = (FILE_OF(to) > FILE_OF(ks)) ? PKT_MOVE_CASTLE_KING : PKT_MOVE_CASTLE_QUEEN;
                    commit_all(gs);
                    move->state_seq = gs->state_seq;
                    return GS_EVAL_MOVE;
                }
            }
        }
    }

    /* d) En passant at once: two vacated, one filled */
    if ((nv == 2) && (nf == 1) && (nc == 0))
    {
        uint8_t to = f[0];

        for (uint8_t i = 0; i < 2; i++)
        {
            uint8_t from = v[i], victim = v[1 - i];

            if ((TYPE_OF(gs->base_piece[from]) == PKT_PIECE_PAWN) &&
                (FILE_OF(from) != FILE_OF(to)) && (FILE_OF(victim) == FILE_OF(to)) &&
                (RANK_OF(victim) == RANK_OF(from)))
            {
                move->from = from;
                move->to = to;
                move->piece = gs->base_piece[from];
                move->type = PKT_MOVE_EN_PASSANT;
                move->captured = gs->base_piece[victim];
                move->captured_sq = victim;
                commit_all(gs);
                move->state_seq = gs->state_seq;
                return GS_EVAL_MOVE;
            }
        }
    }

    /* e) Only removals: a piece lifted and held is normal, so wait longer.
     *    Report one square per call and advance only that square. */
    if ((nf == 0) && (nc == 0))
    {
        if (quiet < removal_ms)
        {
            return GS_EVAL_NONE;
        }
        move->from = v[0];
        move->to = PKT_SQUARE_NONE;
        move->piece = gs->base_piece[v[0]];
        commit_square(gs, v[0]);
        gs->state_seq++;
        move->state_seq = gs->state_seq;
        return GS_EVAL_MOVE;
    }

    /* f) Only placements: report one square per call */
    if ((nv == 0) && (nc == 0))
    {
        move->from = PKT_SQUARE_NONE;
        move->to = f[0];
        move->piece = gs_piece_at(gs, f[0]);
        commit_square(gs, f[0]);
        gs->state_seq++;
        move->state_seq = gs->state_seq;
        return GS_EVAL_MOVE;
    }

    /* Anything else: tell the host once per distinct physical state */
    if (gs->unresolved_reported != gs->change_count)
    {
        gs->unresolved_reported = gs->change_count;
        return GS_EVAL_UNRESOLVED;
    }
    return GS_EVAL_NONE;
}

void gs_resync(game_state_t *gs)
{
    commit_all(gs);
}

void gs_calibrate(game_state_t *gs, const uint8_t expected[NUM_SQUARES], uint8_t flags,
                  pkt_calibrate_result_t *res)
{
    const uint8_t *pos = (flags & PKT_CAL_FLAG_STANDARD) ? gs_standard_position : expected;

    memset(res, 0, sizeof(*res));
    if (flags & PKT_CAL_FLAG_CLEAR)
    {
        gs->nbind = 0;
    }

    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        uint8_t want = pos[sq];

        if ((want == PKT_PIECE_EMPTY) || (TYPE_OF(want) == PKT_PIECE_UNKNOWN))
        {
            if (now_occupied(gs, sq) && (want == PKT_PIECE_EMPTY))
            {
                res->unexpected |= 1ull << sq;
            }
            continue;
        }
        if (!now_occupied(gs, sq))
        {
            res->missing |= 1ull << sq;
            continue;
        }

        /* Rebind an existing UID, or add a new binding */
        bool found = false;
        for (uint8_t i = 0; i < gs->nbind; i++)
        {
            if (uid_eq(&gs->bind[i].uid, &gs->sq[sq].uid))
            {
                if (gs->bind[i].piece != want)
                {
                    res->duplicates++;
                }
                gs->bind[i].piece = want;
                found = true;
                break;
            }
        }
        if (!found)
        {
            if (gs->nbind >= GAME_MAX_TAGS)
            {
                res->missing |= 1ull << sq;     /* Table full: treat as not bound */
                continue;
            }
            gs->bind[gs->nbind].uid = gs->sq[sq].uid;
            gs->bind[gs->nbind].piece = want;
            gs->nbind++;
        }
        res->bound++;
    }

    gs_resync(gs);
    res->state_seq = gs->state_seq;
}

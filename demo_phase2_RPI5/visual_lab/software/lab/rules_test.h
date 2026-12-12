#ifndef RULES_TEST_H
#define RULES_TEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* These are TEST concepts, not a proposed replacement for chess.h.
   Map your own enum/bit flags to these in rules_adapter.c. */
typedef enum {
    RULES_ACTIVE,
    RULES_WHITE_MATES,
    RULES_BLACK_MATES,
    RULES_STALEMATE,
    RULES_DEAD_POSITION,
    RULES_FIVEFOLD,
    RULES_SEVENTY_FIVE,
    RULES_CLAIMED_THREEFOLD,
    RULES_CLAIMED_FIFTY
} RulesOutcome;

typedef enum {
    RULES_OK,
    RULES_ILLEGAL,
    RULES_CLAIM_DENIED,
    RULES_GAME_FINISHED,
    RULES_ADAPTER_ERROR
} RulesReply;

enum { CLAIM_THREE = 1, CLAIM_FIFTY = 2, UNCHECKED = -1 };
enum { CASTLE_WK = 1, CASTLE_WQ = 2, CASTLE_BK = 4, CASTLE_BQ = 8 };

typedef struct {
    /* ASCII board: a1=0, uppercase White, lowercase Black, '.' empty. */
    char board[64];
    char turn;                 /* 'w' or 'b'. */
    uint8_t castling_rights;
    int ep_square;             /* -1 absent; raw FEN target otherwise. */
    unsigned halfmove_clock;   /* Plies since last pawn move or capture. */
    RulesOutcome outcome;
    unsigned claims;           /* CURRENT position only, not intended moves. */
} RulesSnapshot;

typedef struct {
    const char *name;
    const char *fen;
    const char *setup;         /* Legal moves to seed real repetition history. */
    const char *actions;       /* Space-separated actions; see rules_cases.c. */
    RulesOutcome outcome;
    unsigned claims;
    int halfmove_clock;
    int castling_rights;
    const char *ep;            /* NULL skip, "-" none, or square e.g. "e3". */
    const char *squares;       /* Final checks, e.g. "g1=K f1=R e1=.". */
} RulesCase;

extern const RulesCase rules_cases[];
extern const size_t rules_case_count;

/* Four adapter calls are all the runner needs. They own/reset their state.
   No particular chess.c function names or status layout are assumed. */
bool rules_adapter_ready(void);
bool rules_adapter_load(const char *fen, char *detail, size_t size);
RulesReply rules_adapter_action(const char *action, char *detail, size_t size);
bool rules_adapter_snapshot(RulesSnapshot *snapshot);

#endif

#include "rules_test.h"
#include <stdio.h>

/* Deliberately unwired. Implement only this file when your API is ready.
   Suggested engine abilities: load a test position, submit a move with a
   promotion choice, inspect status/metadata, and claim a draw. */
bool rules_adapter_ready(void)
{
    return false; // Change only after ALL three methods below are wired.
}

bool rules_adapter_load(const char *fen, char *detail, size_t size)
{
    (void)fen;
    snprintf(detail, size, "Position loader is not wired yet.");
    /* Reset both position AND history. The loaded position counts once.
       FEN carries counters/rights/EP, but never earlier repetition history. */
    return false;
}

RulesReply rules_adapter_action(const char *action, char *detail, size_t size)
{
    (void)action;
    snprintf(detail, size, "Move/status API is not wired yet.");
    /* Move tokens: e2e4, a7a8q (q/r/b/n promotion choice).
       Claims: @3, @50, @3:b8c6, @50:a1a2.
       An intended-move claim must check that move WITHOUT committing it.
       Keep rejected moves/claims from changing state or repetition history.
       Put your exact engine status/rejection reason in detail for logging. */
    return RULES_ADAPTER_ERROR;
}

bool rules_adapter_snapshot(RulesSnapshot *snapshot)
{
    (void)snapshot;
    /* Translate your position/outcome into the small test snapshot.
       Claims report availability NOW, only while the game is active.
       The runner displays this board when an assertion fails. */
    return false;
}

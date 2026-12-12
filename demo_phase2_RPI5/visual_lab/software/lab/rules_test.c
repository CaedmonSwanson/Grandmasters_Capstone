/* Headless rule runner. No engine logic lives here. See rules_adapter.c. */
#define _POSIX_C_SOURCE 200809L
#include "rules_test.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *outcomes[] = {
    "ACTIVE", "WHITE_MATES", "BLACK_MATES", "STALEMATE", "DEAD_POSITION",
    "FIVEFOLD", "SEVENTY_FIVE", "CLAIMED_THREEFOLD", "CLAIMED_FIFTY"
};
static const char *replies[] = {
    "OK", "ILLEGAL", "CLAIM_DENIED", "GAME_FINISHED", "ADAPTER_ERROR"
};

static const char *outcome_name(RulesOutcome outcome)
{
    if (outcome < RULES_ACTIVE || outcome > RULES_CLAIMED_FIFTY) {
        return "INVALID_OUTCOME";
    }
    return outcomes[outcome];
}

static int square_index(const char *text)
{
    if (text[0] < 'a' || text[0] > 'h' || text[1] < '1' || text[1] > '8') {
        return -1;
    }
    return (text[1] - '1') * 8 + text[0] - 'a';
}

static bool next_token(const char **cursor, char token[32])
{
    while (**cursor == ' ') (*cursor)++;
    if (!**cursor) return false;
    size_t length = 0;
    while (**cursor && **cursor != ' ') {
        if (length >= 31) {
            fputs("Fixture token too long\n", stderr);
            exit(1);
        }
        token[length++] = *(*cursor)++;
    }
    token[length] = '\0';
    return true;
}

static void print_board(FILE *out, const RulesSnapshot *s)
{
    fputs("    A B C D E F G H\n", out);
    for (int rank = 7; rank >= 0; rank--) {
        fprintf(out, "%d | ", rank + 1);
        for (int file = 0; file < 8; file++) {
            fprintf(out, "%c ", s->board[rank * 8 + file]);
        }
        fputc('\n', out);
    }
    fprintf(out, "Turn %c; outcome %s; claims %u; halfmove %u; rights %u; EP %d\n",
            s->turn, outcome_name(s->outcome), s->claims, s->halfmove_clock,
            s->castling_rights, s->ep_square);
}

static bool play_actions(const char *text, char attempt[32],
                         char reason[256])
{
    char token[32], detail[160];
    while (next_token(&text, token)) {
        const char *action = token;
        RulesReply expected = RULES_OK;
        if (token[0] == '!') {
            action++;
            expected = *action == '@' ? RULES_CLAIM_DENIED : RULES_ILLEGAL;
        }
        if (token[0] == '~') {
            action++;
            expected = RULES_GAME_FINISHED;
        }
        snprintf(attempt, 32, "%s", action);
        RulesSnapshot before, after;
        if (!rules_adapter_snapshot(&before)) {
            snprintf(reason, 256, "Adapter could not read the pre-action state.");
            return false;
        }
        detail[0] = '\0';
        RulesReply actual = rules_adapter_action(action, detail, sizeof(detail));
        if (actual < RULES_OK || actual > RULES_ADAPTER_ERROR) {
            snprintf(reason, 256, "Invalid adapter reply %d: %s", actual, detail);
            return false;
        }
        if (actual != expected) {
            snprintf(reason, 256, "Expected %s; got %s. %s",
                     replies[expected], replies[actual], detail);
            return false;
        }
        /* A rejection may not silently corrupt board/rule metadata. Your
           adapter should also assert its internal history is unchanged. */
        if (expected != RULES_OK) {
            if (!rules_adapter_snapshot(&after) ||
                memcmp(before.board, after.board, sizeof(before.board)) ||
                before.turn != after.turn || before.outcome != after.outcome ||
                before.claims != after.claims ||
                before.halfmove_clock != after.halfmove_clock ||
                before.castling_rights != after.castling_rights ||
                before.ep_square != after.ep_square) {
                snprintf(reason, 256, "Rejected action changed observable state.");
                return false;
            }
        }
    }
    return true;
}

static bool check_final(const RulesCase *test, const RulesSnapshot *s,
                        char reason[256])
{
    /* Accepted ordinary moves toggle the turn. Claims never execute an
       announced move; rejected actions do not toggle anything. */
    char turn = strchr(test->fen, ' ')[1];
    const char *sequences[2] = {test->setup, test->actions};
    for (int sequence = 0; sequence < 2; sequence++) {
        const char *cursor = sequences[sequence];
        char action[32];
        while (next_token(&cursor, action)) {
            if (action[0] != '!' && action[0] != '~' && action[0] != '@') {
                turn = turn == 'w' ? 'b' : 'w';
            }
        }
    }
    if (s->turn != turn) {
        snprintf(reason, 256, "Expected turn %c; got %c.", turn, s->turn);
        return false;
    }
    if (s->outcome != test->outcome || s->claims != test->claims) {
        snprintf(reason, 256, "Expected %s / claims %u; got %s / claims %u.",
                 outcomes[test->outcome], test->claims,
                 outcome_name(s->outcome), s->claims);
        return false;
    }
    if ((test->halfmove_clock != UNCHECKED &&
         s->halfmove_clock != (unsigned)test->halfmove_clock) ||
        (test->castling_rights != UNCHECKED &&
         s->castling_rights != test->castling_rights)) {
        snprintf(reason, 256, "Expected halfmove %d / rights %d (-1 skips); got %u / %u.",
                 test->halfmove_clock, test->castling_rights,
                 s->halfmove_clock, s->castling_rights);
        return false;
    }
    if (test->ep) {
        int ep = strcmp(test->ep, "-") == 0 ? -1 : square_index(test->ep);
        if (s->ep_square != ep) {
            snprintf(reason, 256, "Expected EP %s; got square index %d.",
                     test->ep, s->ep_square);
            return false;
        }
    }
    const char *checks = test->squares;
    char token[32];
    while (next_token(&checks, token)) {
        int sq = square_index(token);
        if (sq < 0 || strlen(token) != 4 || token[2] != '=') {
            snprintf(reason, 256, "Invalid square assertion: %s", token);
            return false;
        }
        if (s->board[sq] != token[3]) {
            snprintf(reason, 256, "Expected %s; got %c on %.2s.",
                     token, s->board[sq], token);
            return false;
        }
    }
    return true;
}

/* TSV export is just for independently validating the hand-written data.
   The actual test executable has no Python/library dependency. */
static void export_cases(void)
{
    for (size_t i = 0; i < rules_case_count; i++) {
        const RulesCase *t = &rules_cases[i];
        printf("%zu\t%s\t%s\t%s\t%s\t%d\t%u\t%d\t%d\t%s\t%s\n",
               i + 1, t->name, t->fen, t->setup, t->actions, t->outcome,
               t->claims, t->halfmove_clock, t->castling_rights,
               t->ep ? t->ep : "SKIP", t->squares);
    }
}

int main(int argc, char **argv)
{
    if (rules_case_count != 100) {
        fputs("Expected exactly 100 fixtures\n", stderr);
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "--export") == 0) {
        export_cases();
        return 0;
    }
    struct timeval now;
    gettimeofday(&now, NULL);
    struct tm local;
    localtime_r(&now.tv_sec, &local);
    char stamp[32], path[96];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &local);
    snprintf(path, sizeof(path), "rules_test_%s_%06ld.txt", stamp, (long)now.tv_usec);
    FILE *out = fopen(path, "wx");
    if (!out) { perror(path); return 1; }
    bool ready = rules_adapter_ready();
    unsigned passed = 0, failed = 0, pending = 0;
    fputs("CHESS RULES: 100 focused fixtures, FIDE claim semantics.\n", out);
    for (size_t i = 0; i < rules_case_count; i++) {
        const RulesCase *t = &rules_cases[i];
        fputs("***********************\n", out);
        if (!ready) {
            fprintf(out, "Case %03zu | NOT RUN | %s (adapter pending)\n", i + 1, t->name);
            pending++;
            continue;
        }
        char reason[256] = "", detail[160] = "", attempt[32] = "<load/status>";
        RulesSnapshot snapshot;
        bool ok = rules_adapter_load(t->fen, detail, sizeof(detail));
        if (!ok) snprintf(reason, sizeof(reason), "Load failed: %s", detail);
        if (ok) ok = play_actions(t->setup, attempt, reason);
        if (ok) ok = play_actions(t->actions, attempt, reason);
        if (ok && !rules_adapter_snapshot(&snapshot)) {
            snprintf(reason, sizeof(reason), "Adapter could not read final state.");
            ok = false;
        }
        if (ok) ok = check_final(t, &snapshot, reason);
        fprintf(out, "Case %03zu | %s | %s\n", i + 1, ok ? "PASSED" : "FAILED", t->name);
        if (ok) { passed++; continue; }
        failed++;
        fprintf(out, "Attempt: %s\n%s\nStart FEN: %s\nSetup: %s\nActions: %s\n",
                attempt, reason, t->fen, t->setup, t->actions);
        if (rules_adapter_snapshot(&snapshot)) print_board(out, &snapshot);
        else fputs("Board unavailable: adapter could not snapshot state.\n", out);
    }
    fprintf(out, "***********************\nTotal: %u passed, %u failed, %u not run.\n",
            passed, failed, pending);
    if (fclose(out) != 0) { perror("report write"); return 1; }
    printf("%s: %u passed, %u failed, %u not run.\n", path, passed, failed, pending);
    return failed ? 1 : pending ? 2 : 0;
}

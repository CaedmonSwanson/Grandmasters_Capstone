#ifndef FIGHT_UCI_H
#define FIGHT_UCI_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef enum {UCI_OFF, UCI_STARTING, UCI_SETTING, UCI_READY,
              UCI_THINKING, UCI_MOVED, UCI_ERROR} UciStatus;
typedef struct {
    pid_t pid;
    int input, output, elo;
    UciStatus status;
    bool has_elo, has_limit;
    bool has_nnue, has_score, search_black;
    int elo_min, elo_max, depth, score;
    uint64_t nodes;
    double search_seconds;
    double deadline, started;
    size_t used;
    char buffer[32768];
    char bestmove[8], error[160], name[128];
} UciEngine;

double fight_now(void);
void uci_init(UciEngine *engine);
bool uci_start(UciEngine *engine, const char *path, int elo,
               const char *error_log);
UciStatus uci_poll(UciEngine *engine);
bool uci_search(UciEngine *engine, const char *moves, int milliseconds);
void uci_close(UciEngine *engine);
#endif

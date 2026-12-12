#ifndef BOT_REGISTRY_H
#define BOT_REGISTRY_H
#include "search.h"

// Generated registry: add public BotInterface definitions in your C files.
// A bot returns its chosen move and leaves the supplied board unchanged.
typedef struct {
    const char *name;
    BotInterface choose;
} BotEntry;

extern const BotEntry bot_entries[];
extern const int bot_count;
const BotEntry *bot_find(const char *name);
#endif

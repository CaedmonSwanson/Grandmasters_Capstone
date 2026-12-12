#ifndef DEMO_H
#define DEMO_H
#include "../bot_fight/session.h"

enum { DEMO_WIDTH = 1024, DEMO_HEIGHT = 768 };

// A pair plays one opening as White then Black before moving to the next opening
// Only two records stay in RAM, while the normal fight recorder saves every game
typedef struct {
    FightCatalog catalog, round_catalog;
    FightSession session;
    FightOptions options;
    int opponent, opening, counted;
    int logged_plies[2];
    uint64_t wins, draws, losses, errors, next_id, pair_id;
    bool paused;
    double hold_until, paused_at;
    int hold_record, hold_ms;
    char state_dir[512], message[256];
} Demo;

typedef struct {
    FightOptions options;
    int opponent, menu, bot_scroll, opponent_scroll;
} DemoView;

bool demo_init(Demo *, const char *executable, const char *state_dir, bool fresh);
bool demo_start(Demo *, bool reset_scores);
void demo_tick(Demo *);
void demo_pause(Demo *);
void demo_save(Demo *);
void demo_shutdown(Demo *);
const FightRecord *demo_record(const Demo *);
void demo_view_init(DemoView *, const Demo *);
void demo_draw(DemoView *, Demo *);
#endif

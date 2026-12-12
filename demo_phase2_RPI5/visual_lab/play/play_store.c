/*
 * play_store.c - the visitor's game on disk. See play_store.h.
 *
 * The file a person can read and delete (game.md 2.9):
 *
 *   # ECE453: the player's game, written by the program after every move.
 *   # Delete this file to forget the game.
 *   version = 1
 *   phase = bot_move
 *   color = white
 *   clock_minutes = 30
 *   bot_seconds = 10
 *   bot = pc_tb_killer_TT_ID_PV_SEE
 *   depth = 16
 *   depth_max = 16
 *   start = startpos
 *   moves = e2e4 c7c5 g1f3 d7d6
 *   on_board = 3
 *   clock_left = 1787.6
 *   bot_total = 13.3
 *   out_of_time = 0
 *
 * In set-up the lines from `start` on are left out. Reading checks every number's range;
 * whether the moves make a legal game is play_import's question (play_game.c).
 * depth_max (lane bots-depth) is the deepest limit the program offered when it wrote the file:
 * a file without it is from before 16 plies, when 10 was the deepest and an iterative-deepening
 * bot's default, so its depth of 10 is read as the bot's default (now 16).
 */
#include "play_store.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool play_store_write(const char *path, const PlayRecord *r)
{
    if (!path || !path[0] || !r) return false;
    char temporary[1100];
    if (snprintf(temporary, sizeof temporary, "%s.new", path) >= (int)sizeof temporary) return false;
    FILE *f = fopen(temporary, "w");
    if (!f) return false;
    fprintf(f, "# ECE453: the player's game, written by the program after every move.\n"
               "# Delete this file to forget the game.\n"
               "version = %d\nphase = %s\ncolor = %s\nclock_minutes = %d\nbot_seconds = %d\nbot = %s\ndepth = %d\ndepth_max = %d\n",
            PLAY_STORE_VERSION, r->has_game ? r->phase : "setup", r->options.color == PLAY_BLACK ? "black" : "white",
            r->options.clock_minutes, r->options.bot_seconds, r->bot, r->options.depth, PLAY_STORE_DEPTH_MAX);
    if (r->has_game)
        fprintf(f, "start = %s\nmoves = %s\non_board = %d\nclock_left = %.1f\nbot_total = %.1f\nout_of_time = %d\n",
                r->start, r->moves, r->on_board, r->clock_left, r->bot_total, r->out_of_time ? 1 : 0);
    bool ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (!ok || rename(temporary, path) != 0) { remove(temporary); return false; }
    return true;
}

/* "key = value": the key and the value with the spaces around them gone. False: no '='. */
static bool split(char *line, char **key, char **value)
{
    line[strcspn(line, "\r\n")] = 0;
    char *equals = strchr(line, '=');
    if (line[0] == '#' || !equals) return false;
    *equals = 0;
    char *k = line, *v = equals + 1;
    while (*k == ' ') k++;
    for (char *e = k + strlen(k); e > k && e[-1] == ' '; ) *--e = 0;
    while (*v == ' ') v++;
    for (char *e = v + strlen(v); e > v && e[-1] == ' '; ) *--e = 0;
    *key = k;
    *value = v;
    return true;
}

static bool copy(char *out, size_t size, const char *value) { return snprintf(out, size, "%s", value) < (int)size; }

bool play_store_read(const char *path, PlayRecord *out)
{
    if (!path || !path[0] || !out) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    PlayRecord r;
    memset(&r, 0, sizeof r);
    r.options = (PlayOptions){ PLAY_WHITE, 30, 10, 0, 0 };
    static char line[4400];               /* the longest line is `moves` (4096) */
    int version = 0, depth_max = 0;
    bool ok = true;
    while (ok && fgets(line, sizeof line, f)) {
        char *key, *value;
        if (!split(line, &key, &value)) continue;
        if (!strcmp(key, "version")) version = atoi(value);
        else if (!strcmp(key, "phase")) ok = copy(r.phase, sizeof r.phase, value);
        else if (!strcmp(key, "color")) r.options.color = !strcmp(value, "black") ? PLAY_BLACK : PLAY_WHITE;
        else if (!strcmp(key, "clock_minutes")) r.options.clock_minutes = atoi(value);
        else if (!strcmp(key, "bot_seconds")) r.options.bot_seconds = atoi(value);
        else if (!strcmp(key, "bot")) ok = copy(r.bot, sizeof r.bot, value);
        else if (!strcmp(key, "depth")) r.options.depth = atoi(value);   /* (an older file has none: the bot's default) */
        else if (!strcmp(key, "depth_max")) depth_max = atoi(value);
        else if (!strcmp(key, "start")) ok = copy(r.start, sizeof r.start, value);
        else if (!strcmp(key, "moves")) ok = copy(r.moves, sizeof r.moves, value);
        else if (!strcmp(key, "on_board")) r.on_board = atoi(value);
        else if (!strcmp(key, "clock_left")) r.clock_left = atof(value);
        else if (!strcmp(key, "bot_total")) r.bot_total = atof(value);
        else if (!strcmp(key, "out_of_time")) r.out_of_time = atoi(value) != 0;
    }
    fclose(f);
    if (!depth_max && r.options.depth >= 10) r.options.depth = 0;   /* written when 10 was the deepest: the default now */
    r.has_game = r.start[0] != 0;
    if (!ok || version != PLAY_STORE_VERSION || !r.phase[0]) return false;
    if (r.options.clock_minutes < 0 || r.options.clock_minutes > 99 || r.options.bot_seconds < 1 || r.options.bot_seconds > 99) return false;
    if (r.has_game && (r.on_board < 0 || !isfinite(r.clock_left) || r.clock_left < 0 || r.clock_left > 99 * 60 ||
                       !isfinite(r.bot_total) || r.bot_total < 0 || r.bot_total > 1e6)) return false;
    *out = r;
    return true;
}

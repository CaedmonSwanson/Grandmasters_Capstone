/*
 * talk_text.c - the talk's two text files and its state folder. See talk_text.h.
 *
 * Each file is read once, whole, into a small table of keys and values; a lookup is a
 * walk of that table (a few dozen keys), so pages may ask every frame. A value runs to
 * the end of its line: a "#" after the "=" is part of the value in talk_text.conf (words
 * may hold it), while talk.conf, whose values are numbers and plain words, takes "#" as
 * the start of a comment there too. Leading and trailing blanks are dropped, and a value
 * in double quotes loses them. A missing file is not an error: every page has its own
 * default, which is the text the file ships with.
 */
#include "talk_text.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TEXT_PATH "config/talk_text.conf"
#define SETTINGS_PATH "config/talk.conf"
#define MAX_KEYS 160
#define KEY_CHARS 48
#define VALUE_CHARS 400

typedef struct { char key[KEY_CHARS]; char value[VALUE_CHARS]; } Entry;
typedef struct { Entry entry[MAX_KEYS]; int count; } Table;

static Table words, settings;

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    return s;
}

/* One file into a table. comments_after_value: "#" also starts a comment after the "=". */
static void read_table(Table *t, const char *path, bool comments_after_value)
{
    memset(t, 0, sizeof *t);
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = trim(s), *value = eq + 1;
        if (comments_after_value) {
            char *hash = strchr(value, '#');
            if (hash) *hash = 0;
        }
        value = trim(value);
        size_t n = strlen(value);
        if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
            value[n - 1] = 0;
            value++;
        }
        if (!*key || strlen(key) >= KEY_CHARS) continue;     /* no key, or not one of ours */
        size_t length = strlen(value);
        if (length >= VALUE_CHARS) length = VALUE_CHARS - 1;  /* a longer value is cut */
        Entry *e = NULL;
        for (int i = 0; i < t->count && !e; i++)
            if (!strcmp(t->entry[i].key, key)) e = &t->entry[i];   /* a later line wins */
        if (!e && t->count < MAX_KEYS) e = &t->entry[t->count++];
        if (!e) continue;
        memcpy(e->key, key, strlen(key) + 1);
        memcpy(e->value, value, length);
        e->value[length] = 0;
    }
    fclose(f);
}

static const char *chosen_path(const char *given, const char *variable, const char *fallback)
{
    if (given) return given;
    const char *v = getenv(variable);
    return v && *v ? v : fallback;
}

void talk_text_load(const char *text_path, const char *settings_path)
{
    read_table(&words, chosen_path(text_path, "LAB_TALK_TEXT", TEXT_PATH), false);
    read_table(&settings, chosen_path(settings_path, "LAB_TALK_CONF", SETTINGS_PATH), true);
}

static const char *lookup(const Table *t, const char *key)
{
    if (!key) return NULL;
    for (int i = 0; i < t->count; i++)
        if (!strcmp(t->entry[i].key, key)) return t->entry[i].value;
    return NULL;
}

const char *talk_text(const char *key)
{
    const char *v = lookup(&words, key);
    return v ? v : "";
}

const char *talk_text_or(const char *key, const char *fallback)
{
    const char *v = talk_text(key);
    return *v ? v : fallback;
}

double talk_setting(const char *key, double fallback)
{
    const char *v = lookup(&settings, key);
    if (!v || !*v) return fallback;
    char *end;
    double d = strtod(v, &end);
    if (end == v) return fallback;
    while (*end == ' ' || *end == '\t') end++;
    return *end ? fallback : d;       /* "12 s" or "fast" is not a number: the default stands */
}

const char *talk_setting_text(const char *key, const char *fallback)
{
    const char *v = lookup(&settings, key);
    return v && *v ? v : fallback;
}

bool talk_state_path(char *out, size_t size, const char *name)
{
    const char *dir = getenv("LAB_TALK_STATE_DIR");
    if (!out || !size) return false;
    out[0] = 0;
    if (!dir || !*dir || !name) return false;
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) return false;
    int n = snprintf(out, size, "%s/%s", dir, name);
    return n > 0 && (size_t)n < size;
}

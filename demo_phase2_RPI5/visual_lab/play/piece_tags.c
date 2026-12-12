/*
 * piece_tags.c - the fixed piece table: which RFID tag is which chess piece. See
 * piece_tags.h.
 *
 * The whole file is checked before any of it is used. One bad line (a UID that is
 * not hex, a piece code that names no piece, a UID listed twice) and the table
 * stays empty, so a typo can never name a piece wrongly: the game then says that
 * the table could not be read.
 */
#include "piece_tags.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TABLE_PATH "visual_lab/play/piece_tags.tsv"
#define MAX_TAGS 64             /* the 32 pieces, with room for spares */

typedef struct { uint8_t uid[PIECE_TAG_UID_MAX]; int length; uint8_t piece; } Tag;

static struct {
    bool loaded;
    int count;
    Tag tag[MAX_TAGS];
    char problem[300];          /* "" when the table was read */
} T;

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static const Tag *find(const uint8_t *uid, int length)
{
    for (int i = 0; i < T.count; i++)
        if (T.tag[i].length == length && !memcmp(T.tag[i].uid, uid, (size_t)length)) return &T.tag[i];
    return NULL;
}

/* One line, "UID<TAB>code<TAB>name<TAB>square", into *tag. NULL, or what is wrong with it. */
static const char *parse(char *line, Tag *tag)
{
    char *field[4];
    int fields = 0;
    for (char *p = line; p && fields < 4; fields++) {
        field[fields] = p;
        p = strchr(p, '\t');
        if (p) *p++ = 0;
    }
    if (fields < 4) return "it needs four fields separated by tabs (UID, piece code, name, square)";
    size_t digits = strlen(field[0]);
    if (digits == 0 || digits % 2 || digits / 2 > PIECE_TAG_UID_MAX) return "the UID is not 1 to 10 bytes of hex";
    tag->length = (int)(digits / 2);
    for (int i = 0; i < tag->length; i++) {
        int high = hex_digit(field[0][2 * i]), low = hex_digit(field[0][2 * i + 1]);
        if (high < 0 || low < 0) return "the UID is not hex";
        tag->uid[i] = (uint8_t)(high * 16 + low);
    }
    char *end;
    long code = strtol(field[1], &end, 10);
    if (end == field[1] || *end || code < 1 || code > 14 || (code & 7) == 0 || (code & 7) == 7)
        return "the piece code is not 1-6 (white) or 9-14 (black)";
    tag->piece = (uint8_t)code;
    if (find(tag->uid, tag->length)) return "its UID is already in the table";
    return NULL;
}

int piece_tags_load(void)
{
    const char *path = getenv("LAB_PIECE_TAGS");
    if (!path || !*path) path = TABLE_PATH;
    memset(&T, 0, sizeof T);
    T.loaded = true;
    FILE *f = fopen(path, "r");
    if (!f) snprintf(T.problem, sizeof T.problem, "%s cannot be opened", path);
    char line[256];
    for (int number = 1; f && !T.problem[0] && fgets(line, sizeof line, f); number++) {
        const char *why = NULL;
        if (!strchr(line, '\n') && !feof(f)) why = "the line is too long";
        line[strcspn(line, "\r\n")] = 0;
        if (!why && (line[0] == '#' || !line[0])) continue;              /* a comment, or nothing */
        if (!why && T.count == MAX_TAGS) why = "the table holds at most 64 tags";
        if (!why) why = parse(line, &T.tag[T.count]);
        if (why) snprintf(T.problem, sizeof T.problem, "%s, line %d: %s", path, number, why);
        else T.count++;
    }
    if (f) fclose(f);
    if (!T.problem[0] && !T.count) snprintf(T.problem, sizeof T.problem, "%s lists no tags", path);
    if (T.problem[0]) {
        T.count = 0;                                                     /* all or nothing */
        printf("Piece table: ERROR: %s. No tag can be named: every piece reads as not in the table.\n", T.problem);
    } else printf("Piece table: %d tags from %s\n", T.count, path);
    fflush(stdout);
    return T.count;
}

uint8_t piece_tags_find(const uint8_t *uid, int length)
{
    if (!T.loaded) piece_tags_load();
    const Tag *tag = find(uid, length);
    return tag ? tag->piece : 0;
}

int piece_tags_count(void)
{
    if (!T.loaded) piece_tags_load();
    return T.count;
}

const char *piece_tags_problem(void)
{
    if (!T.loaded) piece_tags_load();
    return T.problem[0] ? T.problem : NULL;
}

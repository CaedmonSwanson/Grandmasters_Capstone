/*
 * bom.c - reads one board's bill of materials (bom.h) from the tab-separated file that
 * tools/build_bom.py writes, sorts its lines and shortens a line's designators to a width.
 *
 * The whole file is read into one buffer; the records are cut in place at their tabs and
 * every string of the Bom points into that buffer, so a load is two passes and four
 * allocations, and nothing is allocated afterwards (sorting moves indices only). The loader
 * is strict: a record with the wrong number of fields, a PART outside its LINE, or counts
 * that differ from the file's COUNT record make the whole file malformed, so the viewer never
 * shows half a table.
 */
#include "bom.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOM_MAX_BYTES (4 << 20)      /* the largest file is 20 KB; anything past this is not ours */

static const char *field_names[BOM_FIELDS] = {
    "value", "comment", "footprint", "description", "maker", "part", "supplier", "supplier_part"
};

/* Cuts a line at its tabs, in place. Returns the number of fields (at most max). */
static int split(char *line, char **field, int max)
{
    int n = 0;
    char *s = line;
    while (n < max) {
        field[n++] = s;
        char *tab = strchr(s, '\t');
        if (!tab) break;
        *tab = 0;
        s = tab + 1;
    }
    return n;
}

static bool ends_with(const char *text, const char *end)
{
    size_t a = strlen(text), b = strlen(end);
    return a >= b && !strcmp(text + a - b, end);
}

void bom_unload(Bom *bom)
{
    free(bom->lines);
    free(bom->parts);
    free(bom->order);
    free(bom->text);
    memset(bom, 0, sizeof(*bom));
}

static bool fail(Bom *bom, const char *why, const char *path)
{
    char message[sizeof(bom->error)];
    snprintf(message, sizeof(message), "%s: %s", why, path);
    bom_unload(bom);
    snprintf(bom->error, sizeof(bom->error), "%s", message);
    return false;
}

/* One record of the file; false when it is malformed. */
static bool read_record(Bom *bom, char **v, int n, float cx, float cy, int *declared_parts, int *declared_lines)
{
    if (!strcmp(v[0], "BOARD") && n == 2) {
        snprintf(bom->board, sizeof(bom->board), "%s", v[1]);
    } else if (!strcmp(v[0], "SOURCE") && n == 4) {
        if (!strcmp(v[1], "pcb")) {
            snprintf(bom->pcb_source, sizeof(bom->pcb_source), "%s", v[2]);
            /* "altium_files/<project>/Rules.PcbDoc": the project is the folder before the file */
            char folder[200];
            snprintf(folder, sizeof(folder), "%s", v[2]);
            char *slash = strrchr(folder, '/');
            if (slash) *slash = 0;
            slash = strrchr(folder, '/');
            snprintf(bom->project, sizeof(bom->project), "%s", slash ? slash + 1 : folder);
        } else if (!strcmp(v[1], "sch")) {
            bom->sheets++;
        }
    } else if (!strcmp(v[0], "COUNT") && n == 3) {
        *declared_parts = atoi(v[1]);
        *declared_lines = atoi(v[2]);
    } else if (!strcmp(v[0], "HAS") && n == 3) {
        for (int k = 0; k < BOM_FIELDS; k++)
            if (!strcmp(v[1], field_names[k])) bom->has[k] = atoi(v[2]);
    } else if (!strcmp(v[0], "LINE")) {
        if (n != 3 + BOM_FIELDS) return false;
        BomLine *line = &bom->lines[bom->line_count];
        line->number = atoi(v[1]);
        line->quantity = 0;                      /* counted from its PART records below */
        line->first = bom->part_count;
        for (int k = 0; k < BOM_FIELDS; k++) line->field[k] = v[3 + k];
        line->purchased = ends_with(line->field[BOM_PART], " *");
        if (line->purchased) bom->purchased++;
        bom->order[bom->line_count] = bom->line_count;
        bom->line_count++;
    } else if (!strcmp(v[0], "PART")) {
        if (n != 12 || !bom->line_count || atoi(v[1]) != bom->lines[bom->line_count - 1].number) return false;
        BomPart *part = &bom->parts[bom->part_count++];
        part->line = bom->line_count - 1;
        part->component = atoi(v[2]);
        snprintf(part->designator, sizeof(part->designator), "%s", v[3]);
        part->bottom = v[4][0] == 'B';
        part->x = (float)atof(v[5]) - cx;
        part->y = (float)atof(v[6]) - cy;
        part->x0 = (float)atof(v[7]) - cx;
        part->y0 = (float)atof(v[8]) - cy;
        part->x1 = (float)atof(v[9]) - cx;
        part->y1 = (float)atof(v[10]) - cy;
        snprintf(part->sheet, sizeof(part->sheet), "%s", v[11]);
        bom->lines[bom->line_count - 1].quantity++;
    }
    return true;                                 /* other records are for the tools */
}

bool bom_load(Bom *bom, const char *path, float centre_x, float centre_y)
{
    memset(bom, 0, sizeof(*bom));
    FILE *f = fopen(path, "rb");
    if (!f) return fail(bom, "No bill of materials (run tools/build_bom.py)", path);
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && size < BOM_MAX_BYTES) bom->text = malloc((size_t)size + 1);
    bool read = bom->text && fread(bom->text, 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    if (!read) return fail(bom, "Could not read the bill of materials", path);
    bom->text[size] = 0;

    /* First pass: how many lines and parts, so each array is allocated once. */
    int lines = 0, parts = 0;
    for (const char *p = bom->text; *p; p++) {
        if (*p != '\n') continue;
        if (!strncmp(p + 1, "LINE\t", 5)) lines++;
        if (!strncmp(p + 1, "PART\t", 5)) parts++;
    }
    bom->lines = calloc((size_t)lines + 1, sizeof(*bom->lines));
    bom->parts = calloc((size_t)parts + 1, sizeof(*bom->parts));
    bom->order = calloc((size_t)lines + 1, sizeof(*bom->order));
    if (!bom->lines || !bom->parts || !bom->order) return fail(bom, "Out of memory reading", path);

    /* Second pass: the records, cut in place. */
    int declared_parts = -1, declared_lines = -1;
    bool first = true, ok = true;
    for (char *s = bom->text; ok && *s;) {
        char *end = strchr(s, '\n');
        if (end) *end = 0;
        char *v[16];
        int n = split(s, v, 16);
        if (first) ok = n == 2 && !strcmp(v[0], "BOMVIZ") && atoi(v[1]) == 1;
        else ok = read_record(bom, v, n, centre_x, centre_y, &declared_parts, &declared_lines);
        first = false;
        if (!end) break;
        s = end + 1;
    }
    if (!ok || declared_parts != bom->part_count || declared_lines != bom->line_count || !bom->line_count)
        return fail(bom, "Malformed bill of materials", path);
    bom->sort = BOM_SORT_PARTS;
    return true;
}

/* Natural order: C1 < C2 < C10 < R1. Letters case-blind, runs of digits by their number. */
static int natural(const char *a, const char *b)
{
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            char *after_a, *after_b;
            long x = strtol(a, &after_a, 10), y = strtol(b, &after_b, 10);
            if (x != y) return x < y ? -1 : 1;
            a = after_a;
            b = after_b;
        } else {
            int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
            if (x != y) return x < y ? -1 : 1;
            a++;
            b++;
        }
    }
    return *a ? 1 : *b ? -1 : 0;
}

static const Bom *sorting;   /* qsort has no context argument; bom_sort sets this first */

static int compare(const void *pa, const void *pb)
{
    const BomLine *a = &sorting->lines[*(const int *)pa], *b = &sorting->lines[*(const int *)pb];
    int r = 0;
    switch (sorting->sort) {
    case BOM_SORT_QTY:       r = a->quantity - b->quantity; break;
    case BOM_SORT_VALUE:     r = natural(a->field[BOM_VALUE], b->field[BOM_VALUE]); break;
    case BOM_SORT_COMMENT:   r = natural(a->field[BOM_COMMENT], b->field[BOM_COMMENT]); break;
    case BOM_SORT_FOOTPRINT: r = natural(a->field[BOM_FOOTPRINT], b->field[BOM_FOOTPRINT]); break;
    default: break;
    }
    if (!r) r = natural(sorting->parts[a->first].designator, sorting->parts[b->first].designator);
    if (!r) r = a->number - b->number;           /* a total order: the same picture every time */
    return sorting->descending ? -r : r;
}

void bom_sort(Bom *bom, int column, bool descending)
{
    bom->sort = column;
    bom->descending = descending;
    for (int i = 0; i < bom->line_count; i++) bom->order[i] = i;
    sorting = bom;
    qsort(bom->order, (size_t)bom->line_count, sizeof(int), compare);
    sorting = NULL;
}

void bom_designators(const Bom *bom, const BomLine *line, char *out, int max)
{
    int used = 0;
    out[0] = 0;
    for (int i = 0; i < line->quantity;) {
        const char *name = bom->parts[line->first + i].designator;
        int same = 1;
        while (i + same < line->quantity && !strcmp(bom->parts[line->first + i + same].designator, name)) same++;
        char item[48];
        if (same > 1) snprintf(item, sizeof(item), "%s x%d", name, same);
        else snprintf(item, sizeof(item), "%s", name);
        int rest = line->quantity - i - same;
        char more[16];
        snprintf(more, sizeof(more), " +%d", rest);
        int need = (int)strlen(item) + (used ? 1 : 0);
        /* this one fits only if what is left after it can still be told ("+N") */
        if (used + need + (rest ? (int)strlen(more) : 0) > max) {
            snprintf(more, sizeof(more), "%s+%d", used ? " " : "", line->quantity - i);
            if (used + (int)strlen(more) <= max) strcat(out, more);
            return;
        }
        if (used) {
            strcat(out, " ");
            used++;
        }
        strcat(out, item);
        used += (int)strlen(item);
        i += same;
    }
}

/* code_view_model.c - the SOURCE CODE window's model: the manifest, the path resolver, the folder
 * tree and the text of one file (code_view_model.h; design code.md 2.4, 2.9, 3.2).
 *
 * Nothing here draws or reads input, and nothing allocates once a file is open, so the window can
 * call it every frame and tests/code_view_test.c can prove it without a window. The manifest is
 * read once (code_view.c reads it again only when the file's time changes); a file's text is made
 * once when it is opened. */
#include "code_view_model.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FIELDS 9
#define MAX_COLUMNS 4000          /* a longer line is cut here when it is opened */

static void copy_field(char *dst, size_t cap, const char *s, size_t n)
{
    if (n >= cap) n = cap - 1;
    memcpy(dst, s, n);
    dst[n] = 0;
}

static bool is_word(const char *s, size_t n, const char *word) { return strlen(word) == n && !strncmp(s, word, n); }

static bool is_number(const char *s, size_t n)
{
    if (!n) return false;
    for (size_t i = 0; i < n; i++) if (!isdigit((unsigned char)s[i])) return false;
    return true;
}

static int mark_of(const char *s, size_t n)
{
    static const char *const names[CODE_VIEW_MARKS] = { "ours", "hand", "team", "lib" };
    for (int i = 0; i < CODE_VIEW_MARKS; i++) if (is_word(s, n, names[i])) return i;
    return -1;
}

/* Room for one more element in a growing array; false when memory ran out. */
static bool grow(void **items, int *cap, int count, size_t size, int first)
{
    if (count < *cap) return true;
    int bigger = *cap ? *cap * 2 : first;
    void *grown = realloc(*items, (size_t)bigger * size);
    if (!grown) return false;
    *items = grown;
    *cap = bigger;
    return true;
}

/* ---- the characters beyond ASCII the shown files use (code.md 2.7) ----
 * Each is kept as one byte, 0x80 + its place in this list, so a character is always one column; the
 * window turns them back into UTF-8 to draw them (its fonts hold these glyphs). Any other character is
 * one '?'; the emoji selector after a warning sign is dropped. */
static const int extra_chars[] = {
    0xA7, 0xB0, 0xB1, 0xB5, 0xB7, 0xD7, 0x3A9, 0x3BC, 0x2013, 0x2014, 0x2192, 0x2194, 0x2212, 0x2248, 0x2260,
    0x2264, 0x2265, 0x26A0, 0x2500, 0x2514, 0x2524, 0x2581, 0x2582, 0x2583, 0x2584, 0x2585, 0x2586, 0x2587, 0x2588,
};
#define EXTRA_COUNT ((int)(sizeof extra_chars / sizeof extra_chars[0]))

int code_view_extra_chars(const int **list)
{
    *list = extra_chars;
    return EXTRA_COUNT;
}

/* One UTF-8 character: its length in bytes (at least 1), its code point in *code (-1: malformed). */
static int utf8_next(const unsigned char *s, long n, int *code)
{
    int len = s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC0 ? 2 : 1;
    *code = -1;
    if (len == 1 || len > n) return 1;
    int c = s[0] & (0x3F >> (len - 1));
    for (int k = 1; k < len; k++) {
        if ((s[k] & 0xC0) != 0x80) return 1;
        c = c << 6 | (s[k] & 0x3F);
    }
    *code = c;
    return len;
}

/* The byte a character is kept as: 0x80 + its place, '?' when it is not in the list, 0 to drop it. */
static char kept_byte(int code)
{
    if (code == 0xFE0F) return 0;
    for (int i = 0; i < EXTRA_COUNT; i++) if (extra_chars[i] == code) return (char)(0x80 + i);
    return '?';
}

void code_view_squeeze(char *s)
{
    char *o = s;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        if (*p < 0x80) { *o++ = (char)*p++; continue; }
        int code, len = utf8_next(p, (long)strlen((const char *)p), &code);
        char b = kept_byte(code);
        if (b) *o++ = b;
        p += len;
    }
    *o = 0;
}

int code_view_text_utf8(const char *s, int n, char *out, size_t size)
{
    size_t o = 0;
    for (int i = 0; i < n && s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        int code = c >= 0x80 && c < 0x80 + EXTRA_COUNT ? extra_chars[c - 0x80] : c < 0x80 ? c : '?';
        char buf[4];
        int len = code < 0x80 ? 1 : code < 0x800 ? 2 : 3;
        if (len == 1) buf[0] = (char)code;
        else if (len == 2) { buf[0] = (char)(0xC0 | code >> 6); buf[1] = (char)(0x80 | (code & 0x3F)); }
        else { buf[0] = (char)(0xE0 | code >> 12); buf[1] = (char)(0x80 | (code >> 6 & 0x3F)); buf[2] = (char)(0x80 | (code & 0x3F)); }
        if (o + (size_t)len + 1 > size) break;
        memcpy(out + o, buf, (size_t)len);
        o += (size_t)len;
    }
    if (size) out[o] = 0;
    return (int)o;
}

/* One line of the manifest, split at TABs; false when it is malformed. */
static bool parse_line(CodeViewManifest *m, const char *f[], const size_t n[], int count)
{
    if (is_word(f[0], n[0], "V") && count == 5) {
        m->version = atoi(f[1]);
        copy_field(m->date, sizeof m->date, f[2], n[2]);
        m->total_files = atoi(f[3]);
        m->total_lines = atoi(f[4]);
        return true;
    }
    if (is_word(f[0], n[0], "T") && count == 7 && m->source_count < 8) {
        CodeViewSource *s = &m->sources[m->source_count++];
        copy_field(s->key, sizeof s->key, f[1], n[1]);
        copy_field(s->label, sizeof s->label, f[2], n[2]);
        copy_field(s->branch, sizeof s->branch, f[3], n[3]);
        copy_field(s->commit, sizeof s->commit, f[4], n[4]);
        copy_field(s->date, sizeof s->date, f[5], n[5]);
        s->dirty = f[6][0] == '1';
        return true;
    }
    if (is_word(f[0], n[0], "S") && count == 4 && m->scene_count < 32) {
        CodeViewScene *s = &m->scenes[m->scene_count++];
        copy_field(s->key, sizeof s->key, f[1], n[1]);
        copy_field(s->title, sizeof s->title, f[2], n[2]);
        copy_field(s->file, sizeof s->file, f[3], n[3]);
        return true;
    }
    if (is_word(f[0], n[0], "D") && count == 4) {
        if (!grow((void **)&m->folders, &m->folder_cap, m->folder_count, sizeof *m->folders, 64)) return false;
        CodeViewFolder *d = &m->folders[m->folder_count++];
        copy_field(d->id, sizeof d->id, f[1], n[1]);
        copy_field(d->label, sizeof d->label, f[2], n[2]);
        copy_field(d->text, sizeof d->text, f[3], n[3]);
        return true;
    }
    if (is_word(f[0], n[0], "F") && count == 8) {
        int mark = mark_of(f[2], n[2]);
        bool kind = n[6] == 1 && strchr("whs", f[6][0]);
        if (mark < 0 || !kind || !is_number(f[5], n[5])) return false;
        if (!grow((void **)&m->files, &m->file_cap, m->file_count, sizeof *m->files, 256)) return false;
        CodeViewFile *r = &m->files[m->file_count++];
        memset(r, 0, sizeof *r);
        copy_field(r->id, sizeof r->id, f[1], n[1]);
        r->mark = mark;
        copy_field(r->source, sizeof r->source, f[3], n[3]);
        copy_field(r->origin, sizeof r->origin, f[4], n[4]);
        r->lines = atoi(f[5]);
        r->kind = f[6][0];
        copy_field(r->text, sizeof r->text, f[7], n[7]);
        if (!strcmp(r->text, "-")) r->text[0] = 0;
        return true;
    }
    return false;
}

int code_view_parse(const char *text, CodeViewManifest *m)
{
    for (const char *p = text; p && *p;) {
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len && p[len - 1] == '\r') len--;
        bool blank = true;
        for (size_t i = 0; i < len; i++) if (!isspace((unsigned char)p[i])) blank = false;
        if (!blank && p[0] != '#') {
            const char *f[MAX_FIELDS];
            size_t n[MAX_FIELDS];
            int count = 0;
            const char *s = p, *stop = p + len;
            while (count < MAX_FIELDS) {
                const char *tab = memchr(s, '\t', (size_t)(stop - s));
                f[count] = s;
                n[count] = (size_t)((tab ? tab : stop) - s);
                count++;
                if (!tab) break;
                s = tab + 1;
            }
            if (!parse_line(m, f, n, count)) m->skipped++;
        }
        p = end ? end + 1 : NULL;
    }
    for (int i = 0; i < m->file_count; i++) code_view_squeeze(m->files[i].text);   /* one byte a column */
    for (int i = 0; i < m->folder_count; i++) { code_view_squeeze(m->folders[i].label); code_view_squeeze(m->folders[i].text); }
    for (int i = 0; i < m->scene_count; i++) code_view_squeeze(m->scenes[i].title);
    for (int i = 0; i < m->source_count; i++) code_view_squeeze(m->sources[i].label);
    if (m->version != 2) {          /* an older manifest: nothing the window can show */
        m->file_count = m->folder_count = m->scene_count = m->source_count = 0;
        m->version = 0;
    }
    return m->file_count;
}

void code_view_manifest_free(CodeViewManifest *m)
{
    free(m->files);
    free(m->folders);
    memset(m, 0, sizeof *m);
}

/* ---- the path resolver ---- */
static const char *const tree_folders[][2] = {
    { "demo_phase2_RPI5/", "pi5:" }, { "demo_phase2_RPI3B/", "pi3b:" }, { "control_board_fw/", "input:" },
    { "chessboard_play/", "chessboard:" }, { "chessboard/", "chessboard:" },
};

/* whole ends with tail, and tail starts a folder (or the path inside a tree) */
static bool ends_with_path(const char *whole, const char *tail)
{
    size_t w = strlen(whole), t = strlen(tail);
    if (t > w || strcmp(whole + w - t, tail)) return false;
    return t == w || whole[w - t - 1] == '/' || whole[w - t - 1] == ':';
}

int code_view_find(const CodeViewManifest *m, const char *path)
{
    if (!path || !*path) return -1;
    for (int i = 0; i < m->file_count; i++) {
        const CodeViewFile *f = &m->files[i];
        if (!strcmp(f->id, path) || !strcmp(f->origin, path) || !strcmp(f->source, path)) return i;
    }
    for (size_t k = 0; k < sizeof tree_folders / sizeof tree_folders[0]; k++) {
        size_t n = strlen(tree_folders[k][0]);
        if (strncmp(path, tree_folders[k][0], n)) continue;
        char origin[260];
        snprintf(origin, sizeof origin, "%s%s", tree_folders[k][1], path + n);
        for (int i = 0; i < m->file_count; i++) if (!strcmp(m->files[i].origin, origin)) return i;
    }
    int found = -1;
    for (int i = 0; i < m->file_count; i++) {
        if (!ends_with_path(m->files[i].origin, path) && !ends_with_path(m->files[i].id, path)) continue;
        if (found >= 0) return -2;
        found = i;
    }
    return found;
}

const CodeViewScene *code_view_scene(const CodeViewManifest *m, const char *key)
{
    for (int i = 0; key && i < m->scene_count; i++) if (!strcmp(m->scenes[i].key, key)) return &m->scenes[i];
    return NULL;
}

const CodeViewSource *code_view_source(const CodeViewManifest *m, const CodeViewFile *f)
{
    const char *colon = strchr(f->origin, ':');
    size_t n = colon ? (size_t)(colon - f->origin) : 0;
    for (int i = 0; i < m->source_count; i++)
        if (strlen(m->sources[i].key) == n && !strncmp(m->sources[i].key, f->origin, n)) return &m->sources[i];
    return NULL;
}

/* ---- the folder tree ---- */
static int add_node(CodeViewTree *t, int parent, const char *name, size_t n, bool dir)
{
    if (!grow((void **)&t->node, &t->cap, t->count, sizeof *t->node, 512)) return -1;
    int id = t->count++;
    CodeViewNode *d = &t->node[id];
    memset(d, 0, sizeof *d);
    copy_field(d->name, sizeof d->name, name, n);
    d->parent = parent;
    d->first = d->last = d->next = d->file = d->folder = -1;
    d->dir = dir;
    d->show = true;
    d->depth = parent >= 0 ? t->node[parent].depth + 1 : -1;
    if (parent >= 0) {
        CodeViewNode *p = &t->node[parent];
        if (p->last >= 0) t->node[p->last].next = id; else p->first = id;
        p->last = id;
    }
    return id;
}

/* The node of folder path "a/b" (made on the way); 0 for "." or "". */
static int folder_node(CodeViewTree *t, const char *path, size_t len)
{
    if (len == 0 || (len == 1 && path[0] == '.')) return 0;
    int at = 0;
    for (const char *s = path, *stop = path + len; s < stop;) {
        const char *slash = memchr(s, '/', (size_t)(stop - s));
        size_t n = (size_t)((slash ? slash : stop) - s);
        int found = -1;
        for (int c = t->node[at].first; c >= 0; c = t->node[c].next)
            if (t->node[c].dir && strlen(t->node[c].name) == n && !strncmp(t->node[c].name, s, n)) { found = c; break; }
        if (found < 0) found = add_node(t, at, s, n, true);
        if (found < 0) return at;
        at = found;
        if (!slash) break;
        s = slash + 1;
    }
    return at;
}

bool code_view_tree_build(CodeViewTree *t, const CodeViewManifest *m)
{
    t->count = 0;
    if (add_node(t, -1, "", 0, true) < 0) return false;
    t->node[0].open = true;
    for (int i = 0; i < m->folder_count; i++) {
        int n = folder_node(t, m->folders[i].id, strlen(m->folders[i].id));
        t->node[n].folder = i;
    }
    for (int i = 0; i < m->file_count; i++) {
        const CodeViewFile *f = &m->files[i];
        const char *slash = strrchr(f->id, '/');
        int parent = slash ? folder_node(t, f->id, (size_t)(slash - f->id)) : 0;
        const char *name = slash ? slash + 1 : f->id;
        int n = add_node(t, parent, name, strlen(name), false);
        if (n < 0) return false;
        t->node[n].file = i;
        t->node[n].files = 1;
        t->node[n].lines = f->lines;
    }
    for (int i = t->count - 1; i > 0; i--) {          /* a child always comes after its parent */
        CodeViewNode *p = &t->node[t->node[i].parent];
        p->files += t->node[i].files;
        p->lines += t->node[i].lines;
    }
    int *row = realloc(t->row, (size_t)t->count * sizeof *row);
    if (!row) return false;
    t->row = row;
    code_view_tree_rows(t, "");
    return true;
}

static bool contains_nocase(const char *text, const char *needle)
{
    return code_view_match_at(text, (int)strlen(text), 0, needle) >= 0 || !*needle;
}

static void flatten(CodeViewTree *t, int node, bool filtering)
{
    for (int pass = 0; pass < 2; pass++)              /* sub-folders first, then files */
        for (int c = t->node[node].first; c >= 0; c = t->node[c].next) {
            const CodeViewNode *d = &t->node[c];
            if (d->dir != (pass == 0) || !d->show) continue;
            t->row[t->rows++] = c;
            if (d->dir && (d->open || filtering)) flatten(t, c, filtering);
        }
}

void code_view_tree_rows(CodeViewTree *t, const char *filter)
{
    bool filtering = filter && *filter;
    for (int i = t->count - 1; i >= 0; i--) {
        CodeViewNode *d = &t->node[i];
        if (!d->dir) { d->show = !filtering || contains_nocase(d->name, filter); continue; }
        d->show = d->first < 0 ? !filtering : false;
        for (int c = d->first; c >= 0; c = t->node[c].next) if (t->node[c].show) { d->show = true; break; }
    }
    t->rows = 0;
    if (t->count) flatten(t, 0, filtering);
}

int code_view_tree_file(const CodeViewTree *t, int file)
{
    for (int i = 0; i < t->count; i++) if (!t->node[i].dir && t->node[i].file == file) return i;
    return -1;
}

int code_view_tree_folder(const CodeViewTree *t, const CodeViewManifest *m, const char *id)
{
    if (!id || !strcmp(id, ".")) return 0;
    for (int i = 0; i < t->count; i++)
        if (t->node[i].dir && t->node[i].folder >= 0 && !strcmp(m->folders[t->node[i].folder].id, id)) return i;
    return -1;
}

int code_view_tree_row_of(const CodeViewTree *t, int node)
{
    for (int i = 0; i < t->rows; i++) if (t->row[i] == node) return i;
    return -1;
}

void code_view_tree_reveal(CodeViewTree *t, int node)
{
    if (node < 0 || node >= t->count) return;
    for (int p = t->node[node].parent; p >= 0; p = t->node[p].parent) t->node[p].open = true;
}

void code_view_tree_free(CodeViewTree *t)
{
    free(t->node);
    free(t->row);
    memset(t, 0, sizeof *t);
}

/* ---- the text of one file ---- */
bool code_view_text_set(CodeViewText *t, const char *raw, long size)
{
    code_view_text_free(t);
    int lines = 1;
    for (long i = 0; i < size; i++) if (raw[i] == '\n') lines++;
    t->text = malloc((size_t)size * 4 + 2);           /* a tab becomes at most four spaces */
    t->start = malloc(sizeof(int) * (size_t)lines);
    t->length = malloc(sizeof(int) * (size_t)lines);
    if (!t->text || !t->start || !t->length) { code_view_text_free(t); return false; }
    size_t o = 0;
    int column = 0, line = 0;
    t->start[0] = 0;
    for (long i = 0; i < size; i++) {
        unsigned char c = (unsigned char)raw[i];
        if (c == '\r') continue;
        if (c == '\n') {
            t->length[line] = (int)(o - (size_t)t->start[line]);
            t->text[o++] = 0;
            t->start[++line] = (int)o;
            column = 0;
            continue;
        }
        if (c >= 0x80) {                              /* one UTF-8 character: one byte, one column */
            int code;
            i += utf8_next((const unsigned char *)raw + i, size - i, &code) - 1;
            c = (unsigned char)kept_byte(code);
            if (!c) continue;
        }
        int width = c == '\t' ? 4 - column % 4 : 1;
        if (column + width > MAX_COLUMNS) continue;
        if (c == '\t') { for (int k = 0; k < width; k++) t->text[o++] = ' '; }
        else t->text[o++] = (char)(c < 0x20 ? '?' : c);
        column += width;
    }
    t->length[line] = (int)(o - (size_t)t->start[line]);
    t->text[o++] = 0;
    t->lines = line + 1;
    if (t->lines > 1 && t->length[t->lines - 1] == 0) t->lines--;   /* the file ends with a newline */
    t->longest = 0;
    for (int l = 0; l < t->lines; l++) if (t->length[l] > t->longest) t->longest = t->length[l];
    return true;
}

void code_view_text_free(CodeViewText *t)
{
    free(t->text);
    free(t->start);
    free(t->length);
    memset(t, 0, sizeof *t);
}

int code_view_match_at(const char *line, int length, int from, const char *needle)
{
    int n = (int)strlen(needle);
    if (!n) return -1;
    for (int i = from < 0 ? 0 : from; i + n <= length; i++) {
        int k = 0;
        while (k < n && tolower((unsigned char)line[i + k]) == tolower((unsigned char)needle[k])) k++;
        if (k == n) return i;
    }
    return -1;
}

int code_view_text_find(const CodeViewText *t, const char *needle, int line, int column, int direction, int *found_column)
{
    if (!t->lines || !needle || !*needle) return -1;
    if (line < 0 || line >= t->lines) { line = direction > 0 ? 0 : t->lines - 1; column = direction > 0 ? -1 : t->length[line] + 1; }
    for (int tries = 0; tries <= t->lines; tries++) {
        const char *s = t->text + t->start[line];
        if (direction > 0) {
            int at = code_view_match_at(s, t->length[line], column + 1, needle);
            if (at >= 0) { *found_column = at; return line; }
            line = (line + 1) % t->lines;
            column = -1;
        } else {
            int last = -1;
            for (int at = code_view_match_at(s, t->length[line], 0, needle); at >= 0 && at < column;
                 at = code_view_match_at(s, t->length[line], at + 1, needle)) last = at;
            if (last >= 0) { *found_column = last; return line; }
            line = (line + t->lines - 1) % t->lines;
            column = t->length[line] + 1;
        }
    }
    return -1;
}

int code_view_text_count(const CodeViewText *t, const char *needle)
{
    int count = 0;
    for (int l = 0; needle && *needle && l < t->lines; l++)
        for (int at = code_view_match_at(t->text + t->start[l], t->length[l], 0, needle); at >= 0;
             at = code_view_match_at(t->text + t->start[l], t->length[l], at + 1, needle)) count++;
    return count;
}

int code_view_text_line_of(const CodeViewText *t, const char *text)
{
    for (int l = 0; text && *text && l < t->lines; l++) if (strstr(t->text + t->start[l], text)) return l;
    return -1;
}

int code_view_columns(float width, int line_count, float advance)
{
    int digits = line_count >= 10000 ? 5 : line_count >= 1000 ? 4 : 3;
    if (advance <= 0) return 0;
    int columns = (int)((width - 21 - (digits + 3) * advance - 12) / advance);
    return columns > 0 ? columns : 0;
}

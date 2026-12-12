#ifndef LAB_CODE_VIEW_MODEL_H
#define LAB_CODE_VIEW_MODEL_H
/* code_view_model.h - what the SOURCE CODE window knows, with no drawing (design code.md 3.2).
 *
 * Pure C, no raylib, so tests/code_view_test.c reaches all of it without a window. Four parts:
 * the manifest (visual_lab/software/manifest.tsv, version 2, written by tools/software_view.py),
 * the path resolver that turns a slide's link into one listed file (code.md 2.9), the folder
 * tree the explorer shows (folders open and close; a filter shows the matches and the folders
 * above them), and the text of one open file (tabs to 4-column stops, CR dropped, every character
 * one byte and one column: the 29 beyond ASCII that the files use are kept, any other is '?') with
 * a case-blind search in it. code_view.c draws all of this. */
#include <stdbool.h>
#include <stddef.h>

/* ---- the manifest ---- */
enum { CODE_VIEW_OURS, CODE_VIEW_HAND, CODE_VIEW_TEAM, CODE_VIEW_LIB, CODE_VIEW_MARKS };
typedef struct { char id[160], source[240], origin[200], text[640]; int mark, lines; char kind; } CodeViewFile;
typedef struct { char id[160], label[64], text[640]; } CodeViewFolder;
typedef struct { char key[16], label[100], branch[40], commit[16], date[16]; bool dirty; } CodeViewSource;
typedef struct { char key[24], title[100], file[160]; } CodeViewScene;
typedef struct {
    CodeViewFile *files; int file_count, file_cap;
    CodeViewFolder *folders; int folder_count, folder_cap;
    CodeViewSource sources[8]; int source_count;
    CodeViewScene scenes[32]; int scene_count;
    int version, total_files, total_lines; char date[16];
    int skipped;                     /* malformed lines (not comments or blank lines) */
} CodeViewManifest;

/* Reads a whole manifest into m (zeroed first by the caller). Only version 2 is read: an older
 * manifest gives version 0 and no files. Returns the F lines read. */
int  code_view_parse(const char *text, CodeViewManifest *m);
void code_view_manifest_free(CodeViewManifest *m);
/* A path in any form a slide may give (code.md 2.9) -> a file index. First hit wins: a file id,
 * an origin ("chessboard:source/main.c") or a source path; a tree's folder name and the path in it
 * ("control_board_fw/source/cb_link.c"); the tail of an origin or an id on a folder boundary if
 * exactly one file has it ("search.c"). -1: no file, -2: more than one ("main.c"). */
int  code_view_find(const CodeViewManifest *m, const char *path);
const CodeViewScene *code_view_scene(const CodeViewManifest *m, const char *key);   /* NULL: none */
const CodeViewSource *code_view_source(const CodeViewManifest *m, const CodeViewFile *f);  /* its tree, or NULL */

/* ---- the folder tree: node 0 is the root (the home page) ---- */
typedef struct {
    char name[96];
    int parent, first, last, next;   /* the tree's links; -1 none */
    int file, folder;                /* manifest indexes; -1 none */
    int files, lines, depth;         /* sums over everything below; depth 0 is a top folder */
    bool dir, open, show;
} CodeViewNode;
typedef struct { CodeViewNode *node; int count, cap; int *row; int rows; } CodeViewTree;

bool code_view_tree_build(CodeViewTree *t, const CodeViewManifest *m);  /* folders in D order, files in F order */
void code_view_tree_rows(CodeViewTree *t, const char *filter);         /* row[]: sub-folders first, closed folders skipped */
int  code_view_tree_file(const CodeViewTree *t, int file);             /* a file's node, or -1 */
int  code_view_tree_folder(const CodeViewTree *t, const CodeViewManifest *m, const char *id);   /* a folder's node, or -1 */
int  code_view_tree_row_of(const CodeViewTree *t, int node);           /* its row, or -1 when not shown */
void code_view_tree_reveal(CodeViewTree *t, int node);                 /* opens every folder above it */
void code_view_tree_free(CodeViewTree *t);

/* ---- the text of one file ---- */
typedef struct { char *text; int *start, *length; int lines, longest; } CodeViewText;
bool code_view_text_set(CodeViewText *t, const char *raw, long size);
void code_view_text_free(CodeViewText *t);
/* The next (direction 1) or previous (-1) match of needle without regard to case, from just after
 * (line, column), wrapping round the file. Returns its line and sets *found_column; -1: none. */
int  code_view_text_find(const CodeViewText *t, const char *needle, int line, int column, int direction, int *found_column);
int  code_view_text_count(const CodeViewText *t, const char *needle);
int  code_view_text_line_of(const CodeViewText *t, const char *text);  /* the first line holding it exactly, or -1 */
int  code_view_match_at(const char *line, int length, int from, const char *needle);   /* in one line, or -1 */
/* The characters beyond ASCII that are kept, one byte each (0x80 + their place; code.md 2.7): the
 * window loads them into its fonts. squeeze turns UTF-8 into that form in place; text_utf8 turns n
 * bytes of it back into UTF-8 for drawing and returns the bytes written. */
int  code_view_extra_chars(const int **list);
void code_view_squeeze(char *s);
int  code_view_text_utf8(const char *s, int n, char *out, size_t size);

/* The code columns a pane of this width shows (code.md 2.7): the line numbers take
 * (digits + 3) advances, the right bar 21 px and a margin 12 px. */
int  code_view_columns(float width, int line_count, float advance);
#endif

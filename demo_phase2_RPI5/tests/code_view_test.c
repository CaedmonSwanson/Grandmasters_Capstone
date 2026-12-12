/* make check_code_view: the SOURCE CODE window's model (visual_lab/tree3d/code_view_model.c), with
 * no raylib and no window (design code.md test T1).
 *
 * The parser (the five line kinds of manifest version 2, malformed lines, CRLF, no last newline, an
 * older manifest), the path resolver (every link form of code.md 2.9), the folder tree (order, sums,
 * open and close, reveal, the filter), a file's text (tabs, CR, UTF-8, the longest line), the column
 * formula, find in a file, and the real visual_lab/software/manifest.tsv. Built with
 * CODE_VIEW_TEST_DECK it also links the talk's deck and proves every slide's SOURCE CODE link: it
 * names exactly one listed file, its line is inside that file, or its text is found in it. */
#include "visual_lab/tree3d/code_view_model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef CODE_VIEW_TEST_DECK
#include "visual_lab/talk/talk_deck.h"
#endif

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char *read_file(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (buf) { n = (long)fread(buf, 1, (size_t)n, f); buf[n] = 0; }
    fclose(f);
    if (size) *size = n;
    return buf;
}

static const char *sample =
    "# a comment\n"
    "\n"
    "V\t2\t2026-12-06\t5\t5000\n"
    "T\tpi5\tRaspberry Pi 5 project\t-\t-\t-\t0\n"
    "T\tchessboard\tChessboard firmware\tplay-v1\t1b0a5fa\t2026-12-05\t0\r\n"
    "T\tinput\tInput board firmware\t-\t-\t-\t0\n"
    "S\ttree\tSearch tree\tbot/engine/search.c\n"
    "D\t.\tALL SOFTWARE\tAll the software.\n"
    "D\tbot\tCHESS BOT\tThe bot.\n"
    "D\tbot/engine\tengine\tThe engine.\n"
    "D\trfid\tRFID BOARDS\tThe boards.\n"
    "D\trfid/drivers\tdrivers\tThe drivers.\n"
    "D\tpi5\tRASPBERRY PI 5\tThe program.\n"
    "F\tbot/engine/search.c\thand\tsearch.c\tpi5:search.c\t1866\tw\tThe search.\n"
    "F\tbot/engine/chess.c\thand\tchess.c\tpi5:chess.c\t1670\th\tThe rules.\n"
    "F\trfid/drivers/nfc_a.c\tteam\tvisual_lab/software/chessboard_fw/source/drivers/nfc_a.c\tchessboard:source/drivers/nfc_a.c\t300\th\tTag activation.\r\n"
    "F\tpi5/main.c\tours\tvisual_lab/tree3d/main.c\tpi5:visual_lab/tree3d/main.c\t1500\th\tThe main program.\n"
    "F\tinput/main.c\tours\tvisual_lab/software/control_board_fw/source/main.c\tinput:source/main.c\t200\th\t-\n"
    "F\tbad/mark.c\tmine\tx.c\tpi5:x.c\t1\th\tbad mark.\n"                   /* malformed: mark */
    "F\tbad/kind.c\tours\tx.c\tpi5:x.c\t1\tq\tbad kind.\n"                   /* malformed: kind */
    "F\tbad/lines.c\tours\tx.c\tpi5:x.c\tmany\th\tbad count.\n"              /* malformed: lines */
    "F\ttoo/few.c\tours\tx.c\n"                                              /* malformed: fields */
    "X\tunknown\n"                                                           /* malformed: kind of line */
    "D\tlast\tLAST\tno newline";

static void test_parser(void)
{
    CodeViewManifest m = { 0 };
    CHECK(code_view_parse(sample, &m) == 5);
    CHECK(m.version == 2 && m.total_files == 5 && m.total_lines == 5000 && !strcmp(m.date, "2026-12-06"));
    CHECK(m.skipped == 5);
    CHECK(m.source_count == 3 && !strcmp(m.sources[1].commit, "1b0a5fa") && !strcmp(m.sources[1].date, "2026-12-05"));
    CHECK(m.scene_count == 1 && code_view_scene(&m, "tree") && !strcmp(code_view_scene(&m, "tree")->file, "bot/engine/search.c"));
    CHECK(code_view_scene(&m, "rfid") == NULL);
    CHECK(m.folder_count == 7 && !strcmp(m.folders[6].text, "no newline"));
    CHECK(m.files[0].mark == CODE_VIEW_HAND && m.files[0].kind == 'w' && m.files[0].lines == 1866);
    CHECK(m.files[2].mark == CODE_VIEW_TEAM && !strcmp(m.files[2].text, "Tag activation."));   /* CR dropped */
    CHECK(m.files[4].text[0] == 0);                                                          /* "-": no words */
    CHECK(code_view_source(&m, &m.files[2]) == &m.sources[1]);
    code_view_manifest_free(&m);
    /* an older manifest (version 1): nothing to show */
    CodeViewManifest old = { 0 };
    CHECK(code_view_parse("S\ttree\tThe search tree\nF\t*\tcrt\tours\tdemo/main.c\tmain.c\tOne. Two. Three.\n", &old) == 0);
    CHECK(old.version == 0 && old.file_count == 0);
    code_view_manifest_free(&old);
}

static void test_find(void)
{
    CodeViewManifest m = { 0 };
    code_view_parse(sample, &m);
    CHECK(code_view_find(&m, "bot/engine/search.c") == 0);                       /* an id */
    CHECK(code_view_find(&m, "chessboard:source/drivers/nfc_a.c") == 2);         /* an origin */
    CHECK(code_view_find(&m, "visual_lab/tree3d/main.c") == 3);                  /* a source path */
    CHECK(code_view_find(&m, "demo_phase2_RPI5/search.c") == 0);                 /* a tree's folder */
    CHECK(code_view_find(&m, "chessboard_play/source/drivers/nfc_a.c") == 2);
    CHECK(code_view_find(&m, "chessboard/source/drivers/nfc_a.c") == 2);
    CHECK(code_view_find(&m, "control_board_fw/source/main.c") == 4);
    CHECK(code_view_find(&m, "search.c") == 0);                                  /* a unique tail */
    CHECK(code_view_find(&m, "tree3d/main.c") == 3);
    CHECK(code_view_find(&m, "ess.c") == -1);                                    /* not on a folder boundary */
    CHECK(code_view_find(&m, "main.c") == -2);                                   /* two fit */
    CHECK(code_view_find(&m, "nothing.c") == -1 && code_view_find(&m, "") == -1 && code_view_find(&m, NULL) == -1);
    code_view_manifest_free(&m);
}

static void test_tree(void)
{
    CodeViewManifest m = { 0 };
    code_view_parse(sample, &m);
    CodeViewTree t = { 0 };
    CHECK(code_view_tree_build(&t, &m));
    CHECK(t.rows == 5);                                     /* all closed: the five top folders (one has no files) */
    CHECK(!strcmp(t.node[t.row[0]].name, "bot") && !strcmp(t.node[t.row[1]].name, "rfid"));
    int bot = code_view_tree_folder(&t, &m, "bot"), engine = code_view_tree_folder(&t, &m, "bot/engine");
    CHECK(bot > 0 && engine > 0 && t.node[bot].files == 2 && t.node[bot].lines == 1866 + 1670);
    CHECK(t.node[0].files == 5);
    int search = code_view_tree_file(&t, 0);
    CHECK(search > 0 && t.node[search].parent == engine && code_view_tree_row_of(&t, search) == -1);
    code_view_tree_reveal(&t, search);
    code_view_tree_rows(&t, "");
    CHECK(code_view_tree_row_of(&t, search) == 2);          /* bot, engine, then its files in F order */
    CHECK(t.rows == 8 && t.node[t.row[3]].file == 1);
    t.node[bot].open = false;
    code_view_tree_rows(&t, "");
    CHECK(t.rows == 5);
    code_view_tree_rows(&t, "NFC");                         /* a filter: the match and the folders above it, open */
    CHECK(t.rows == 3 && !strcmp(t.node[t.row[2]].name, "nfc_a.c"));
    code_view_tree_free(&t);
    code_view_manifest_free(&m);
}

static void test_text(void)
{
    const char *raw = "int\tx;\r\n  \xe2\x86\x92 arrow\nlast line, no newline";
    CodeViewText t = { 0 };
    CHECK(code_view_text_set(&t, raw, (long)strlen(raw)));
    CHECK(t.lines == 3);
    CHECK(!strcmp(t.text + t.start[0], "int x;") && t.length[0] == 6);        /* the tab to column 4, CR dropped */
    CHECK(t.length[1] == 9 && (unsigned char)t.text[t.start[1] + 2] >= 0x80);   /* the arrow: one kept byte */
    char back[64];
    code_view_text_utf8(t.text + t.start[1], t.length[1], back, sizeof back);
    CHECK(!strcmp(back, "  \xe2\x86\x92 arrow"));                         /* and back to UTF-8 to draw */
    CHECK(t.longest == 21);
    CHECK(code_view_text_line_of(&t, "arrow") == 1 && code_view_text_line_of(&t, "absent") == -1);
    const char *odd = "\xe2\x9a\xa0\xef\xb8\x8f ok \xe5\x8d\xa4!";       /* a warning sign and its emoji selector, then an unknown character */
    CHECK(code_view_text_set(&t, odd, (long)strlen(odd)));
    CHECK(t.length[0] == 7 && (unsigned char)t.text[0] >= 0x80 && !strcmp(t.text + 1, " ok ?!"));
    char words[] = "A \xe2\x80\x94 B";                                   /* the manifest's words: the same form */
    code_view_squeeze(words);
    CHECK(strlen(words) == 5 && (unsigned char)words[2] >= 0x80);
    code_view_text_set(&t, "a\nb\n", 4);
    CHECK(t.lines == 2);                                                      /* a last newline adds no line */
    const char *code = "Find me.\nnothing\nfind ME and find me\n";
    CHECK(code_view_text_set(&t, code, (long)strlen(code)));
    int col = -1;
    CHECK(code_view_text_count(&t, "find me") == 3);
    CHECK(code_view_text_find(&t, "find me", -1, 0, 1, &col) == 0 && col == 0);
    CHECK(code_view_text_find(&t, "find me", 0, 0, 1, &col) == 2 && col == 0);
    CHECK(code_view_text_find(&t, "find me", 2, 0, 1, &col) == 2 && col == 12);
    CHECK(code_view_text_find(&t, "find me", 2, 12, 1, &col) == 0 && col == 0);   /* wraps */
    CHECK(code_view_text_find(&t, "find me", 0, 0, -1, &col) == 2 && col == 12);  /* backwards, wrapping */
    CHECK(code_view_text_find(&t, "absent", 0, 0, 1, &col) == -1);
    code_view_text_free(&t);
}

static void test_columns(void)
{
    CHECK(code_view_columns(991, 1866, 10) == 88);
    CHECK(code_view_columns(991, 574, 10) == 89);
    CHECK(code_view_columns(1552, 1670, 10) == 144);
    CHECK(code_view_columns(1552, 1866, 16) == 87);
    CHECK(code_view_columns(991, 1866, 13) == 66);
}

/* The real manifest: version 2, nothing skipped, the eight top folders in order, V's totals. */
static void test_real(CodeViewManifest *m)
{
    char *text = read_file("visual_lab/software/manifest.tsv", NULL);
    CHECK(text != NULL);
    if (!text) return;
    code_view_parse(text, m);
    free(text);
    CHECK(m->version == 2 && m->skipped == 0 && m->file_count == m->total_files);
    long lines = 0;
    for (int i = 0; i < m->file_count; i++) lines += m->files[i].lines;
    CHECK(lines == m->total_lines);
    static const char *const top[] = { "bot", "rfid", "chessboard", "input", "pi5", "pi3b", "vga", "tools" };
    int at = 0;
    for (int i = 0; i < m->folder_count && at < 8; i++) if (!strcmp(m->folders[i].id, top[at])) at++;
    CHECK(at == 8);
    for (int i = 0; i < m->scene_count; i++) CHECK(code_view_find(m, m->scenes[i].file) >= 0);
}

#ifdef CODE_VIEW_TEST_DECK
/* Where a link that the manifest does not list yet would be on disk (a file another lane added since
 * the last make software_view), or NULL. */
static const char *on_disk(const char *path, char *buf, size_t size)
{
    static const char *const prefixes[][2] = { { "demo_phase2_RPI5/", "" }, { "control_board_fw/", "../control_board_fw/" },
        { "chessboard_play/", "../../../chessboard_play/" }, { "", "" } };
    for (size_t k = 0; k < sizeof prefixes / sizeof prefixes[0]; k++) {
        size_t n = strlen(prefixes[k][0]);
        if (strncmp(path, prefixes[k][0], n)) continue;
        snprintf(buf, size, "%s%s", prefixes[k][1], path + n);
        FILE *f = fopen(buf, "rb");
        if (f) { fclose(f); return buf; }
    }
    return NULL;
}

/* Every slide's link names one file, and its line is inside that file as it is now, or its text is in
 * it. A file the manifest does not list yet but that exists is reported as pending (the coordinator's
 * make software_view lists it), not as a failure. */
static void test_links(const CodeViewManifest *m)
{
    const TalkDeck *deck = talk_deck_all();
    int links = 0, pending = 0;
    for (int i = 0; i < deck->count; i++) {
        const TalkSlide *s = &deck->slide[i];
        if (!s->source_file) continue;
        links++;
        int file = code_view_find(m, s->source_file);
        char where[300];
        const char *path = file >= 0 ? m->files[file].source : file == -1 ? on_disk(s->source_file, where, sizeof where) : NULL;
        if (!path) { printf("FAIL slide %s: source link %s %s\n", s->id, s->source_file, file == -2 ? "fits more than one file" : "not found"); failures++; continue; }
        if (file < 0) { printf("pending: slide %s links %s, which manifest.tsv does not list yet (make software_view)\n", s->id, s->source_file); pending++; }
        long size = 0;
        char *raw = read_file(path, &size);
        CodeViewText t = { 0 };
        bool read = raw && code_view_text_set(&t, raw, size);
        if (!read) { printf("FAIL slide %s: cannot read %s\n", s->id, path); failures++; }
        else if (s->source_text && code_view_text_line_of(&t, s->source_text) < 0) { printf("FAIL slide %s: \"%s\" is not in %s\n", s->id, s->source_text, path); failures++; }
        else if (!s->source_text && (s->source_line < 1 || s->source_line > t.lines)) {
            printf("FAIL slide %s: line %d is outside %s (%d lines)\n", s->id, s->source_line, path, t.lines);
            failures++;
        }
        code_view_text_free(&t);
        free(raw);
    }
    printf("code_view_test: %d slide links checked, %d pending\n", links, pending);
}
#endif

int main(void)
{
    test_parser();
    test_find();
    test_tree();
    test_text();
    test_columns();
    CodeViewManifest real = { 0 };
    test_real(&real);
#ifdef CODE_VIEW_TEST_DECK
    test_links(&real);
#endif
    code_view_manifest_free(&real);
    if (failures) { printf("code_view_test: %d failures\n", failures); return 1; }
    printf("code_view_test: the model and the real manifest OK\n");
    return 0;
}

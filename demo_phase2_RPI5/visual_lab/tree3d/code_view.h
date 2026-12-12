#ifndef LAB_CODE_VIEW_H
#define LAB_CODE_VIEW_H
/* The SOURCE CODE window on the main CRT (design code.md 2.6-2.10): all the software of the project
 * in eight top folders, a folder page for each folder, and a file's code coloured, with long lines
 * scrolled sideways in whole columns, three text sizes and the explorer on or off. A slide opens it
 * at its own file and line (code_view_open_at / code_view_open_text), the line marked in gold.
 *
 * Its content is visual_lab/software/manifest.tsv (version 2, written by tools/software_view.py),
 * read through the pure model code_view_model.h; it is read once at start (again when the window
 * opens and the file's time changed), and an opened file's text and colours are made once, so
 * nothing touches the disk per frame. Like tree_ui.c this file reads raylib's own mouse and keys;
 * the caller hides them from the presentation on the frames the window owns them. Coordinates: the
 * 1600x1200 canvas.
 *
 * Start-up variables (tests, captures): LAB_CODE_VIEW=1 opens it; LAB_CODE_VIEW_FILE=<any path form
 * of code.md 2.9>, LAB_CODE_VIEW_LINE=<n>, LAB_CODE_VIEW_COL=<columns scrolled>,
 * LAB_CODE_VIEW_SELECT=<folder id>, LAB_CODE_VIEW_EXPAND=<folder ids, commas>, LAB_CODE_VIEW_ZOOM=0|1|2,
 * LAB_CODE_VIEW_WIDE=1, LAB_CODE_VIEW_ABOUT=0, LAB_CODE_VIEW_FIND=<text>, LAB_CODE_VIEW_FILTER=<text>,
 * LAB_CODE_VIEW_STILL=1 (no flash), LAB_CODE_VIEW_STATS=1 (its cost once a second),
 * LAB_CODE_VIEW_MANIFEST=<file>. When they are applied it prints "Code view state: ..." once. */
#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>

/* ui_font: the header buttons' font (main.c's mono), for the CODE button's label. Loads
 * JetBrains Mono for the window and reads the manifest. */
void code_view_init(Font ui_font);
/* Where the CODE button is and whether it can be clicked this frame. */
void code_view_set_button(Rectangle where, bool visible);
/* The scene key on screen: the old show's (title, video, tree, rfid, scan, sys.*) picks the title and
 * the file opened first; the talk passes "talk". Cheap when unchanged. */
void code_view_set_scene(const char *scene);
/* Once a frame before the presentation reads input. blocked: another tool (CURVES) has
 * the mouse. True: the window owns the mouse this frame. */
bool code_view_update(Vector2 mouse, bool blocked);
bool code_view_is_open(void);
/* Esc: true if it took it (it leaves a box and empties it, else it closes the window). */
bool code_view_escape(void);
/* While open the keyboard is the window's in the old loops (main.c blocks the show's keys)... */
bool code_view_wants_keys(void);
/* ...except Space, which still pauses: true when Space was pressed and no box is typed in. */
bool code_view_space(void);
void code_view_draw_button(Vector2 mouse, float opacity, bool backing);
/* The window (when open), in canvas coordinates, into the current target. */
void code_view_draw(Vector2 mouse);
/* ---- the talk (code.md 2.9, 2.10, 3.2) ---- */
void code_view_set_open(bool open);
bool code_view_open_at(const char *path, int line);           /* line from 1; 0: the top. false: no such file, or more than one */
bool code_view_open_text(const char *path, const char *text); /* at the first line that holds text */
void code_view_set_link(const char *path, int line);          /* every frame: the slide's link, for THIS SLIDE; NULL: none */
bool code_view_typing(void);                                  /* FIND or FILTER has the keyboard: give the talk no keys */
void code_view_state(char *out, size_t size);                 /* one line: open= file= sel= top= col= ... */
#endif

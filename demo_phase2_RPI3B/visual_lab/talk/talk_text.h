/*
 * talk_text.h - the talk's words and settings, read from two small text files, and
 * the folder where the talk keeps its place (pure C; both programs).
 *
 * config/talk_text.conf holds every word on a slide that states a reason the code
 * cannot prove, and every headline: the user edits them there. config/talk.conf holds
 * the talk's settings (video seconds, the timer's budget, the take-over rule ...).
 * Both are "key = value" lines; a page passes its default to talk_text_or, which is
 * the same text the file ships with. The state folder exists only when
 * LAB_TALK_STATE_DIR is set (the launcher sets it on the Pis; a test run sets its own),
 * so two hidden runs on one machine never restore each other's slide (ruling 8).
 */
#ifndef TALK_TEXT_H
#define TALK_TEXT_H

#include <stdbool.h>
#include <stddef.h>

/* Reads config/talk_text.conf and config/talk.conf ("key = value", # comments, the value runs to the end
 * of the line; a value in double quotes loses them). Missing files are fine. Called once at start. */
void talk_text_load(const char *text_path, const char *settings_path);   /* NULL: $LAB_TALK_TEXT / $LAB_TALK_CONF
                                                                            when set and not empty, else the default path */
const char *talk_text(const char *key);                          /* "" when the key is missing or empty */
const char *talk_text_or(const char *key, const char *fallback); /* fallback when "" */
double talk_setting(const char *key, double fallback);
const char *talk_setting_text(const char *key, const char *fallback);
/* <LAB_TALK_STATE_DIR>/<name>. False when the variable is not set: nothing is read or written (ruling 8).
 * The folder is made (mode 0700) on the first call. */
bool talk_state_path(char *out, size_t size, const char *name);

#endif

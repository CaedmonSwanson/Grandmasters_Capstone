#ifndef LAB_PATHS_H
#define LAB_PATHS_H
/* Platform glue shared by both device programs. */
#include <stdbool.h>
#include <stddef.h>

/* Every asset and helper path in the presentation is relative to the project
 * root ("visual_lab/assets/...", "build/live_game_worker"). Change into that
 * root, found from the executable's own location (or LAB_PROJECT_ROOT), so the
 * program behaves the same from a desktop launcher, systemd, ssh or any cwd. */
bool lab_paths_enter_project(const char *argv0);
/* Linux: restrict this process (and everything it starts later) to the CPU
 * list in the named environment variable, e.g. "1-2" or "0,3". No-op when the
 * variable is unset or on other systems. */
void lab_platform_apply_cpus(const char *environment_variable);
/* Resident memory of this process in KiB, 0 if unknown. */
unsigned lab_platform_rss_kb(void);
/* Read a whole file (at most limit bytes). Caller frees. NULL on failure. */
void *lab_read_file(const char *path,size_t limit,size_t *size);
#endif

/*
 * engine_results.h - the one place every measured engine number on a slide is read from.
 *
 * The benchmark (tools/engine_bench.c), the python-chess walk (tools/engine_python.py) and the
 * ladder write plain text files of "key = value" lines (engine.md 2.2.8). A page asks for a kind
 * and gets the first file that parses, in this order: config/engine_<kind>.txt (made on this
 * machine, never in git, never deployed), visual_lab/talk/data/engine_<kind>_<host>.txt (a
 * machine's own file, in git), visual_lab/talk/data/engine_<kind>_mac.txt (the Mac's, in git).
 * LAB_ENGINE_RESULTS=DIR replaces the three with DIR/engine_<kind>.txt (tests). A file that was
 * measured on another machine says so on the slide, in gold, with its origin line, so a number is
 * never shown as this computer's when it is not. Pure C, no raylib.
 */
#ifndef ENGINE_RESULTS_H
#define ENGINE_RESULTS_H

#include <stdbool.h>
#include <stddef.h>

typedef struct EngineResults EngineResults;
typedef enum { ENGINE_BENCH, ENGINE_PYTHON, ENGINE_LADDER } EngineKind;

const EngineResults *engine_results(EngineKind kind);              /* loaded once; NULL: no file */
bool        engine_results_number(const EngineResults *r, const char *key, double *out);
const char *engine_results_text(const EngineResults *r, const char *key);      /* "" when missing */
int         engine_results_list(const EngineResults *r, const char *key, double *out, int max);
bool        engine_results_this_machine(const EngineResults *r);   /* its host.machine is this machine's */
bool        engine_results_same_host(const EngineResults *a, const EngineResults *b);
void        engine_results_origin(const EngineResults *r, char *out, size_t size);
            /* "MEASURED ON RASPBERRY PI 5 MODEL B REV 1.0 / 2026-12-06 / GCC 12.2.0 -O2 / CPU 3" */
void        engine_host(char *key, size_t key_size, char *machine, size_t machine_size);
            /* "pi5", "pi3b", "mac" or "linux"; "Raspberry Pi 5 Model B Rev 1.0", "Apple M5 Pro (Mac17,9)" */

/* For tests and tools: one file read by itself (NULL: missing or not a results file of that kind),
 * where a loaded file came from, and forgetting what engine_results() loaded. */
EngineResults *engine_results_read(const char *path, EngineKind kind);
void        engine_results_free(EngineResults *r);
const char *engine_results_path(const EngineResults *r);
void        engine_results_reset(void);

#endif

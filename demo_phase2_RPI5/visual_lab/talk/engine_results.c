/*
 * engine_results.c - reading the engine's results files and knowing which machine this is
 * (engine_results.h).
 *
 * A results file is ASCII "key = value" lines: the key is letters, digits, '_' and '.', one space
 * on each side of '=', the value runs to the end of the line, a line starting with '#' is a
 * comment, unknown keys are kept and ignored. The file is read whole into one buffer at the first
 * request and split in place; nothing is read again while the program runs. The machine's name
 * comes from /proc/device-tree/model on a Raspberry Pi and from sysctl on a Mac, the same rule the
 * benchmark uses when it writes host.machine, so "this machine" is a plain string comparison.
 */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include "engine_results.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#define MAX_KEYS 1024

struct EngineResults {
    char path[512];
    char *text;                         /* the file, split in place */
    int count;
    const char *key[MAX_KEYS], *value[MAX_KEYS];
};

static const char *const kind_name[3] = { "bench", "python", "ladder" };
static struct { bool tried; EngineResults *r; } cache[3];

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long size = ftell(f);
    rewind(f);
    char *text = size >= 0 && size < (1 << 22) ? malloc((size_t)size + 1) : NULL;
    if (text && fread(text, 1, (size_t)size, f) != (size_t)size) { free(text); text = NULL; }
    fclose(f);
    if (text) text[size] = 0;
    return text;
}

static bool key_char(char c)
{
    return isalnum((unsigned char)c) || c == '_' || c == '.';
}

EngineResults *engine_results_read(const char *path, EngineKind kind)
{
    if (!path || kind < ENGINE_BENCH || kind > ENGINE_LADDER) return NULL;
    char *text = read_file(path);
    if (!text) return NULL;
    EngineResults *r = calloc(1, sizeof *r);
    if (!r) { free(text); return NULL; }
    snprintf(r->path, sizeof r->path, "%s", path);
    r->text = text;
    for (char *line = text; line && *line;) {
        char *next = strchr(line, '\n');
        if (next) *next++ = 0;
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[--len] = 0;
        char *eq = strstr(line, " = ");
        if (line[0] != '#' && eq && eq > line && r->count < MAX_KEYS) {
            bool ok = true;
            for (char *p = line; p < eq; p++) ok = ok && key_char(*p);
            if (ok) {
                *eq = 0;
                r->key[r->count] = line;
                r->value[r->count++] = eq + 3;
            }
        }
        line = next;
    }
    /* a results file of this kind names its format first: "engine-bench 1" */
    char want[32];
    snprintf(want, sizeof want, "engine-%s ", kind_name[kind]);
    if (strncmp(engine_results_text(r, "format"), want, strlen(want))) { engine_results_free(r); return NULL; }
    return r;
}

void engine_results_free(EngineResults *r)
{
    if (!r) return;
    free(r->text);
    free(r);
}

const char *engine_results_path(const EngineResults *r)
{
    return r ? r->path : "";
}

void engine_results_reset(void)
{
    for (int i = 0; i < 3; i++) {
        engine_results_free(cache[i].r);
        cache[i].r = NULL;
        cache[i].tried = false;
    }
}

const EngineResults *engine_results(EngineKind kind)
{
    if (kind < ENGINE_BENCH || kind > ENGINE_LADDER) return NULL;
    if (cache[kind].tried) return cache[kind].r;
    cache[kind].tried = true;
    char path[600], host[16], machine[128];
    const char *dir = getenv("LAB_ENGINE_RESULTS");
    if (dir && *dir) {
        snprintf(path, sizeof path, "%s/engine_%s.txt", dir, kind_name[kind]);
        return cache[kind].r = engine_results_read(path, kind);
    }
    engine_host(host, sizeof host, machine, sizeof machine);
    snprintf(path, sizeof path, "config/engine_%s.txt", kind_name[kind]);
    if ((cache[kind].r = engine_results_read(path, kind))) return cache[kind].r;
    snprintf(path, sizeof path, "visual_lab/talk/data/engine_%s_%s.txt", kind_name[kind], host);
    if ((cache[kind].r = engine_results_read(path, kind))) return cache[kind].r;
    snprintf(path, sizeof path, "visual_lab/talk/data/engine_%s_mac.txt", kind_name[kind]);
    return cache[kind].r = engine_results_read(path, kind);
}

const char *engine_results_text(const EngineResults *r, const char *key)
{
    if (!r || !key) return "";
    for (int i = 0; i < r->count; i++)
        if (!strcmp(r->key[i], key)) return r->value[i];
    return "";
}

bool engine_results_number(const EngineResults *r, const char *key, double *out)
{
    const char *v = engine_results_text(r, key);
    if (!*v) return false;
    char *end;
    double d = strtod(v, &end);
    while (*end == ' ') end++;
    if (end == v || *end) return false;
    if (out) *out = d;
    return true;
}

int engine_results_list(const EngineResults *r, const char *key, double *out, int max)
{
    const char *v = engine_results_text(r, key);
    int n = 0;
    while (*v && n < max) {
        char *end;
        double d = strtod(v, &end);
        if (end == v) break;
        out[n++] = d;
        v = end;
        while (*v == ' ') v++;
    }
    return n;
}

void engine_host(char *key, size_t key_size, char *machine, size_t machine_size)
{
    char name[128] = "";
#ifdef __APPLE__
    char brand[96] = "", model[48] = "";
    size_t size = sizeof brand;
    if (sysctlbyname("machdep.cpu.brand_string", brand, &size, NULL, 0) != 0) brand[0] = 0;
    size = sizeof model;
    if (sysctlbyname("hw.model", model, &size, NULL, 0) != 0) model[0] = 0;
    snprintf(name, sizeof name, "%s%s%s%s", brand[0] ? brand : "Mac", model[0] ? " (" : "", model, model[0] ? ")" : "");
    if (key) snprintf(key, key_size, "mac");
#else
    FILE *f = fopen("/proc/device-tree/model", "rb");
    if (f) {
        size_t n = fread(name, 1, sizeof name - 1, f);
        name[n] = 0;                                    /* the file ends with a NUL byte of its own */
        fclose(f);
    }
    if (!name[0]) snprintf(name, sizeof name, "Linux");
    if (key) snprintf(key, key_size, "%s", strstr(name, "Raspberry Pi 5") ? "pi5" : strstr(name, "Raspberry Pi 3") ? "pi3b" : "linux");
#endif
    if (machine) snprintf(machine, machine_size, "%s", name);
}

bool engine_results_this_machine(const EngineResults *r)
{
    char machine[128];
    engine_host(NULL, 0, machine, sizeof machine);
    return r && !strcmp(engine_results_text(r, "host.machine"), machine);
}

bool engine_results_same_host(const EngineResults *a, const EngineResults *b)
{
    return a && b && *engine_results_text(a, "host.machine") &&
           !strcmp(engine_results_text(a, "host.machine"), engine_results_text(b, "host.machine"));
}

static void upper_into(char *out, size_t size, const char *s)
{
    size_t n = 0;
    for (; s && *s && n + 1 < size; s++) out[n++] = (char)toupper((unsigned char)*s);
    out[n] = 0;
}

/* "MEASURED ON APPLE M5 PRO (MAC17,9) / 2026-12-06 / APPLE CLANG 21.0.0 -O2" (and " / CPU 3" when pinned);
 * a python file names its interpreter and library instead of a compiler. */
void engine_results_origin(const EngineResults *r, char *out, size_t size)
{
    if (!out || !size) return;
    out[0] = 0;
    if (!r) return;
    char machine[128], date[16], tool[96] = "";
    upper_into(machine, sizeof machine, engine_results_text(r, "host.machine"));
    snprintf(date, sizeof date, "%.10s", engine_results_text(r, "when.local"));
    const char *python = engine_results_text(r, "python.version");
    if (*python) {
        snprintf(tool, sizeof tool, "PYTHON %s / PYTHON-CHESS %s", python, engine_results_text(r, "chess.version"));
    } else {
        /* the compiler's own name and version: "Apple LLVM 21.0.0 (clang-...)" -> APPLE CLANG 21.0.0; "12.2.0" -> GCC 12.2.0 */
        const char *c = engine_results_text(r, "build.compiler");
        char version[32] = "";
        const char *digit = c;
        while (*digit && !isdigit((unsigned char)*digit)) digit++;
        size_t n = strspn(digit, "0123456789.");
        snprintf(version, sizeof version, "%.*s", (int)(n < 31 ? n : 31), digit);
        const char *family = strstr(c, "clang") || strstr(c, "LLVM") ? (strstr(c, "Apple") ? "APPLE CLANG" : "CLANG") : "GCC";
        const char *opt = strstr(engine_results_text(r, "build.flags"), "-O3") ? "-O3" : "-O2";
        snprintf(tool, sizeof tool, "%s %s %s", family, version, opt);
    }
    int len = snprintf(out, size, "MEASURED ON %s / %s / %s", machine, date, tool);
    const char *cpu = engine_results_text(r, "host.pinned_cpu");
    if (len > 0 && (size_t)len < size && *cpu && strcmp(cpu, "none")) snprintf(out + len, size - (size_t)len, " / CPU %s", cpu);
}

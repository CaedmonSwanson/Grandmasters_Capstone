/*
 * engine_results_test.c - make check_engine_results: the reader every measured engine number on a
 * slide goes through (visual_lab/talk/engine_results.c).
 *
 * A sample file (numbers, texts, lists, a comment, a key that is not a key, a missing key); the
 * origin line; a file of another kind; another machine's file, which must never read as this
 * machine's; LAB_ENGINE_RESULTS in place of the three places; and the three places in order
 * (config/, the host's own file in visual_lab/talk/data, the Mac's), with a file that does not
 * parse skipped. The places are made in a scratch tree under build/ and removed. No window.
 */
#define _POSIX_C_SOURCE 200809L
#include "../visual_lab/talk/engine_results.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static void test_results(void)
{
    char key[16], machine[128];
    engine_host(key, sizeof key, machine, sizeof machine);
    CHECK(*key && *machine, "no host name");
    printf("results: this machine is %s (%s)\n", machine, key);

    const char *dir = "build/engine_results_scratch";
    char path[512], here[1024];
    mkdir("build", 0755);
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/engine_bench.txt", dir);
    char sample[1024];
    snprintf(sample, sizeof sample, "# a comment\nformat = engine-bench 1\nhost.key = %s\nhost.machine = %s\nwhen.local = 2026-12-06T13:00:00-06:00\n"
             "build.compiler = Apple LLVM 21.0.0 (clang-2100.1.1.101)\nbuild.flags = -std=c11 -O2 -g -Wall -Wextra\n"
             "walk.seconds = 0.364\nwalk.list = 1 2.5 3\nbad key = 4\nwalk.text = 12 apples\n", key, machine);
    write_text(path, sample);
    EngineResults *r = engine_results_read(path, ENGINE_BENCH);
    CHECK(r != NULL, "the sample file did not parse");
    double v = 0, list[4];
    CHECK(engine_results_number(r, "walk.seconds", &v) && v == 0.364, "walk.seconds %g", v);
    CHECK(!engine_results_number(r, "walk.missing", &v) && !*engine_results_text(r, "walk.missing"), "a missing key gave a value");
    CHECK(!engine_results_number(r, "walk.text", &v), "a text read as a number");
    CHECK(!*engine_results_text(r, "bad key"), "a key with a space was kept");
    CHECK(engine_results_list(r, "walk.list", list, 4) == 3 && list[1] == 2.5, "the list");
    CHECK(engine_results_this_machine(r), "this machine's file is not this machine's");
    char origin[200];
    engine_results_origin(r, origin, sizeof origin);
    CHECK(strstr(origin, "MEASURED ON ") == origin && strstr(origin, "2026-12-06") && strstr(origin, "-O2"), "origin %s", origin);
    printf("results: %s\n", origin);
    CHECK(engine_results_read(path, ENGINE_PYTHON) == NULL, "a bench file read as a python file");
    engine_results_free(r);

    /* another machine's file */
    write_text(path, "format = engine-bench 1\nhost.key = pi5\nhost.machine = Raspberry Pi 5 Model B Rev 1.0\n");
    r = engine_results_read(path, ENGINE_BENCH);
    CHECK(r && !engine_results_this_machine(r), "another machine's file reads as this machine's");
    engine_results_free(r);

    /* LAB_ENGINE_RESULTS replaces the three places */
    setenv("LAB_ENGINE_RESULTS", dir, 1);
    engine_results_reset();
    CHECK(engine_results(ENGINE_BENCH) != NULL && engine_results(ENGINE_PYTHON) == NULL, "LAB_ENGINE_RESULTS");
    unsetenv("LAB_ENGINE_RESULTS");

    /* the three places in order, in a scratch tree of the project's shape */
    CHECK(getcwd(here, sizeof here) != NULL, "getcwd");
    char d[600];
    snprintf(d, sizeof d, "%s/config", dir); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/visual_lab", dir); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/visual_lab/talk", dir); mkdir(d, 0755);
    snprintf(d, sizeof d, "%s/visual_lab/talk/data", dir); mkdir(d, 0755);
    CHECK(chdir(dir) == 0, "chdir");
    engine_results_reset();
    CHECK(engine_results(ENGINE_BENCH) == NULL, "a file found where there is none");
    write_text("visual_lab/talk/data/engine_bench_mac.txt", "format = engine-bench 1\nwhere = mac\n");
    char own[100];
    snprintf(own, sizeof own, "visual_lab/talk/data/engine_bench_%s.txt", key);
    if (strcmp(key, "mac")) write_text(own, "format = engine-bench 1\nwhere = host\n");
    write_text("config/engine_bench.txt", "format = engine-bench 1\nwhere = config\n");
    engine_results_reset();
    CHECK(!strcmp(engine_results_text(engine_results(ENGINE_BENCH), "where"), "config"), "config/ is not first");
    remove("config/engine_bench.txt");
    engine_results_reset();
    CHECK(!strcmp(engine_results_text(engine_results(ENGINE_BENCH), "where"), strcmp(key, "mac") ? "host" : "mac"), "the host's file is not second");
    if (strcmp(key, "mac")) remove(own);
    write_text("config/engine_bench.txt", "not a results file\n");
    engine_results_reset();
    CHECK(!strcmp(engine_results_text(engine_results(ENGINE_BENCH), "where"), "mac"), "a file that does not parse was used");
    remove("config/engine_bench.txt");
    remove("visual_lab/talk/data/engine_bench_mac.txt");
    remove("engine_bench.txt");
    rmdir("visual_lab/talk/data"); rmdir("visual_lab/talk"); rmdir("visual_lab"); rmdir("config");
    CHECK(chdir(here) == 0, "chdir back");
    rmdir(dir);
    engine_results_reset();
}

int main(void)
{
    test_results();
    if (failures) { printf("engine_results_test: %d FAILED\n", failures); return 1; }
    printf("engine_results_test: all passed\n");
    return 0;
}

/*
 * worker_tree.h - the search worker's tree.bin (live_tree.h): the top of the running
 * search, taken from the recorder while the search runs.
 *
 * Only the worker links this (worker.c, --search: the visitor's game). It reads the
 * recorder's buffer (tree_view/trace.h) in the worker's own process, on the search's own
 * thread, between two of the engine's calls, so nothing it reads is half written; it
 * changes nothing in the search or the recording.
 */
#ifndef LAB_WORKER_TREE_H
#define LAB_WORKER_TREE_H
#include "../../tree_view/trace.h"
#include <stdbool.h>

/* A new search: the depth before is forgotten and tree.bin goes to `session`. */
void worker_tree_begin(const char *session);
/* Writes tree.bin for the search in `trace`: `depth` is the depth being searched, or the
 * one just completed (complete). seconds: the search's time so far. A completed depth is
 * also kept, so the next depth's rows it has not reached yet keep its results. */
void worker_tree_publish(const TreeTrace *trace, int depth, bool complete, double seconds);

#endif

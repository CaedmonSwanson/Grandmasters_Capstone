#ifndef LAB_TRACE_DATA_H
#define LAB_TRACE_DATA_H
typedef struct {
    int parent, ply, iteration, status, flags, score, best;
    int first, next;
    unsigned int size;
    char san[20];
} Node;
typedef struct { Node *nodes; int count, max_ply, iterations, roots[65], deepest; } Trace;
#define LAB_TRACE_MAX_NODES 9600000
#endif

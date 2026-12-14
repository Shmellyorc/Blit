#ifndef BLIT_CLOSURE_H
#define BLIT_CLOSURE_H

#include "heap.h"

typedef struct ReferenceNode ReferenceNode;
struct ReferenceNode {
    ReferenceNode *next;
    size_t references;
    bool closure;
};

typedef struct Cell {
    ReferenceNode ref;
    Value value;
    Type type;
    RootLocation location;
    bool open;
} Cell;

struct Closure {
    ReferenceNode ref;
    uint32_t function;
    uint32_t count;
    uint64_t scene;
    Cell *cells[];
};

Closure *closure_create(uint32_t function, size_t captures);
void closure_retain(Closure *closure);
void closure_release(Closure *closure);
Cell *cell_create(Value value, Type type, RootLocation location);
void cell_retain(Cell *cell);
void cell_release(Cell *cell);
void cell_close(Cell *cell);
const char *cell_check_assignment(const Cell *cell, Value value);

#endif

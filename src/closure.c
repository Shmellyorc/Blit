#include "closure.h"

#include <stdlib.h>

Closure *closure_create(uint32_t function, size_t captures)
{
    if (captures > UINT32_MAX || captures > (SIZE_MAX - sizeof(Closure)) / sizeof(Cell *)) {
        return NULL;
    }
    Closure *closure = calloc(1, sizeof *closure + captures * sizeof *closure->cells);
    if (closure) {
        closure->ref = (ReferenceNode){.references = 1, .closure = true};
        closure->function = function;
        closure->count = (uint32_t)captures;
    }
    return closure;
}

Cell *cell_create(Value value, Type type, RootLocation location)
{
    Cell *cell = malloc(sizeof *cell);
    if (cell) {
        value_retain(value);
        *cell = (Cell){.ref = {.references = 1}, .value = value, .type = type,
                       .location = location, .open = true};
    }
    return cell;
}

static void release_node(ReferenceNode *node, ReferenceNode **pending)
{
    if (--node->references == 0) {
        node->next = *pending;
        *pending = node;
    }
}

static void release_graph(ReferenceNode *root)
{
    ReferenceNode *pending = NULL;
    release_node(root, &pending);
    while (pending) {
        ReferenceNode *node = pending;
        pending = node->next;
        if (node->closure) {
            Closure *closure = (Closure *)node;
            for (uint32_t i = 0; i < closure->count; ++i) {
                if (closure->cells[i]) {
                    release_node(&closure->cells[i]->ref, &pending);
                }
            }
        } else {
            Cell *cell = (Cell *)node;
            if (cell->value.kind == VALUE_CLOSURE) {
                release_node(&cell->value.as.closure->ref, &pending);
            } else {
                value_release(cell->value);
            }
        }
        free(node);
    }
}

void closure_retain(Closure *closure)
{
    ++closure->ref.references;
}

void closure_release(Closure *closure)
{
    release_graph(&closure->ref);
}

void cell_retain(Cell *cell)
{
    ++cell->ref.references;
}

void cell_release(Cell *cell)
{
    release_graph(&cell->ref);
}

void cell_close(Cell *cell)
{
    cell->value = heap_borrow(cell->value);
    cell->open = false;
}

typedef struct {
    const Cell **data;
    size_t count;
    size_t capacity;
} CellList;

static bool enqueue_captures(CellList *list, const Closure *closure)
{
    for (uint32_t i = 0; i < closure->count; ++i) {
        const Cell *cell = closure->cells[i];
        size_t existing = 0;
        while (existing < list->count && list->data[existing] != cell) {
            ++existing;
        }
        if (existing == list->count && !VECTOR_PUSH(list, cell)) {
            return false;
        }
    }
    return true;
}

const char *cell_check_assignment(const Cell *cell, Value value)
{
    if (value.kind != VALUE_CLOSURE) {
        return NULL;
    }
    CellList list = {0};
    const char *failure = NULL;
    if (!enqueue_captures(&list, value.as.closure)) {
        failure = "cannot check closure ownership";
    }
    for (size_t i = 0; !failure && i < list.count; ++i) {
        const Cell *target = list.data[i];
        if (target == cell) {
            failure = "assignment would create a cyclic closure reference";
        } else if (target->value.kind == VALUE_CLOSURE &&
                   !enqueue_captures(&list, target->value.as.closure)) {
            failure = "cannot check closure ownership";
        }
    }
    free(list.data);
    return failure;
}

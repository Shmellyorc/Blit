#ifndef BLIT_VM_DEBUG_H
#define BLIT_VM_DEBUG_H

#include "heap.h"
#include "program.h"

typedef struct Vm Vm;

typedef struct {
    void *context;
    bool (*checkpoint)(void *context, Vm *vm, bool idle);
    bool (*output)(void *context, Text text);
    void (*failure)(void *context, Vm *vm, const Diagnostic *diag);
} VmDebugger;

typedef struct {
    uint64_t id;
    size_t frames;
    const char *state;
} DebugThread;

typedef struct {
    const Function *function;
    Span span;
    uint64_t id;
    uint64_t thread;
    size_t depth;
    uint32_t instruction;
    bool executable;
} DebugFrame;

typedef enum {
    DEBUG_LOCALS, DEBUG_CAPTURED, DEBUG_GLOBALS,
} DebugScope;

typedef struct {
    Text name;
    Value value;
    Type type;
} DebugVariable;

bool vm_debug_current(Vm *vm, bool idle, DebugFrame *view);
bool vm_debug_thread(Vm *vm, size_t *index, DebugThread *thread);
bool vm_debug_stack(Vm *vm, uint64_t thread, size_t level, DebugFrame *view);
bool vm_debug_variable(Vm *vm, uint64_t frame, DebugScope scope, size_t *index, DebugVariable *variable);
bool vm_debug_find(Vm *vm, uint64_t frame, Text name, DebugVariable *variable);
Heap *vm_debug_heap(Vm *vm);

#endif

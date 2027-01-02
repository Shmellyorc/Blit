#ifndef BLIT_DEBUG_EXPRESSION_H
#define BLIT_DEBUG_EXPRESSION_H

#include "vm_debug.h"

typedef struct {
    Arena arena;
    char *text;
    const Node *expression;
} DebugExpression;

bool debug_expression_parse(Text text, DebugExpression *result, char message[512]);
void debug_expression_destroy(DebugExpression *expression);
// Release the returned value after a successful evaluation.
const char *debug_expression_eval(const DebugExpression *expression, Vm *vm, uint64_t frame, Value *result);

#endif

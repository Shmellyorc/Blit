#ifndef BLIT_NATIVE_FUNCTION_H
#define BLIT_NATIVE_FUNCTION_H

#include "program.h"

enum {
    NATIVE_REGISTER_LIMIT = 128, NATIVE_INSTRUCTION_LIMIT = 2048,
    NATIVE_ZERO = NATIVE_REGISTER_LIMIT, NATIVE_ONE, NATIVE_MINUS_ONE,
    NATIVE_TEMPORARY, NATIVE_REGISTER_COUNT,
    NATIVE_FALLBACK = NATIVE_INSTRUCTION_LIMIT,
};

typedef enum {
    LOWER_LABEL, LOWER_CONSTANT, LOWER_MOVE, LOWER_JUMP, LOWER_RETURN,
    LOWER_ADD, LOWER_SUB, LOWER_ADD_CHECKED, LOWER_SUB_CHECKED, LOWER_MUL_CHECKED,
    LOWER_MODULO, LOWER_AND, LOWER_OR, LOWER_XOR,
    LOWER_EQ, LOWER_NE, LOWER_LT, LOWER_LE, LOWER_GT, LOWER_GE,
    LOWER_BRANCH_EQ, LOWER_BRANCH_NE, LOWER_BRANCH_LT, LOWER_BRANCH_LE, LOWER_BRANCH_GE,
    LOWER_BRANCH_UGT, LOWER_BRANCH_UGE, LOWER_ARRAY_LENGTH, LOWER_ARRAY_ELEMENT,
} LoweredOp;

typedef struct {
    LoweredOp op;
    uint32_t a, b, c;
    int64_t literal;
} LoweredInstruction;

typedef struct {
    LoweredInstruction *data;
    size_t count;
    size_t capacity;
} NativeFunction;

typedef struct {
    int64_t value;
    const int64_t *elements;
    size_t count;
} NativeArgument;

bool native_function(const Program *program, const Function *function, NativeFunction *result);
bool native_integer(Value value, int64_t *integer);

#endif

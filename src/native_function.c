#include "native_function.h"

#include <stdlib.h>
#include <string.h>

typedef enum { UNKNOWN, INTEGER, BOOLEAN, BOUND_INTEGER, BOUND_BOOLEAN, ARRAY_ARGUMENT } RegisterKind;

_Static_assert(ARRAY_ARGUMENT + NATIVE_REGISTER_LIMIT <= UINT8_MAX, "array parameter register kinds");

typedef struct {
    uint8_t registers[NATIVE_REGISTER_LIMIT];
    size_t depth;
    bool reachable;
    bool dirty;
} State;

typedef struct {
    size_t first;
    size_t second;
} Edges;

typedef struct {
    bool reachable[NATIVE_INSTRUCTION_LIMIT];
    uint8_t index_parameter[NATIVE_INSTRUCTION_LIMIT];
} Analysis;

bool native_integer(Value value, int64_t *integer)
{
    return value.kind >= VALUE_BYTE && value.kind <= VALUE_INT && value_as_integer(value, integer);
}

static RegisterKind kind(uint8_t reg)
{
    return reg == BOUND_INTEGER ? INTEGER : reg == BOUND_BOOLEAN ? BOOLEAN : (RegisterKind)reg;
}

static RegisterKind binary_kind(Instruction ins, RegisterKind left, RegisterKind right)
{
    if (left != right || (left != INTEGER && left != BOOLEAN) || (ins.op == OP_BINARY_INT && left != INTEGER)) {
        return UNKNOWN;
    }
    switch ((TokenKind)ins.operation) {
    case TOK_EQ: case TOK_NE:
        return ins.op == OP_BINARY ? BOOLEAN : UNKNOWN;
    case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE:
        return ins.op == OP_BINARY && left == INTEGER ? BOOLEAN : UNKNOWN;
    case TOK_PLUS: case TOK_MINUS: case TOK_STAR:
        return left == INTEGER ? INTEGER : UNKNOWN;
    case TOK_PERCENT: case TOK_BIT_AND: case TOK_BIT_OR: case TOK_BIT_XOR:
        return ins.op == OP_BINARY && left == INTEGER ? INTEGER : UNKNOWN;
    default: return UNKNOWN;
    }
}

static bool range_state(const Function *fn, Instruction ins, uint8_t *registers)
{
    if (ins.a >= fn->ranges.count) {
        return false;
    }
    RangeSite range = fn->ranges.data[ins.a];
    size_t count = fn->register_count;
    if (range.index >= count || range.first >= count || range.stop >= count || range.step >= count ||
        range.index == range.first || range.index == range.stop || range.index == range.step ||
        range.first == range.stop || range.first == range.step || range.stop == range.step ||
        kind(registers[range.first]) != INTEGER || kind(registers[range.stop]) != INTEGER ||
        kind(registers[range.step]) != INTEGER) {
        return false;
    }
    if (ins.op == OP_RANGE_ADVANCE) {
        // A range advance may leave its index untouched. Avoid merging away a binding here.
        return registers[range.index] == INTEGER;
    }
    registers[range.index] = INTEGER;
    registers[range.first] = INTEGER;
    registers[range.stop] = INTEGER;
    registers[range.step] = INTEGER;
    return true;
}

static bool step(const Program *program, const Function *fn, size_t ip, State *state, Edges *edges)
{
    Instruction ins = fn->instructions.data[ip];
    uint8_t *regs = state->registers;
    size_t count = fn->register_count;
    *edges = (Edges){ip + 1, SIZE_MAX};
    switch ((Opcode)ins.op) {
    case OP_CONST: {
        if (ins.a >= count || ins.b >= program->constants.count) {
            return false;
        }
        Value value = program->constants.data[ins.b];
        int64_t integer;
        if (value.kind == VALUE_BOOL) {
            regs[ins.a] = BOOLEAN;
        } else if (native_integer(value, &integer)) {
            regs[ins.a] = INTEGER;
        } else {
            return false;
        }
        return true;
    }
    case OP_MOVE: case OP_BIND: case OP_SET_LOCAL: {
        if (ins.a >= count || ins.b >= count || !regs[ins.b]) {
            return false;
        }
        RegisterKind value = kind(regs[ins.b]);
        if (ins.op == OP_BIND) {
            bool compatible = value == INTEGER ? ins.c == TYPE_INT || ins.c == TYPE_NUMBER || ins.c == TYPE_INFER :
                                                 value == BOOLEAN && (ins.c == TYPE_BOOL || ins.c == TYPE_INFER);
            if (!compatible) {
                return false;
            }
            regs[ins.a] = value == INTEGER ? BOUND_INTEGER : BOUND_BOOLEAN;
        } else if (ins.op == OP_MOVE) {
            regs[ins.a] = value;
        } else if ((regs[ins.a] != BOUND_INTEGER && regs[ins.a] != BOUND_BOOLEAN) || kind(regs[ins.a]) != value) {
            return false;
        }
        return true;
    }
    case OP_BINARY: case OP_BINARY_INT:
        if (ins.a >= count || ins.b >= count || ins.c >= count) {
            return false;
        }
        regs[ins.a] = binary_kind(ins, kind(regs[ins.b]), kind(regs[ins.c]));
        return regs[ins.a] != UNKNOWN;
    case OP_INDEX:
        if (ins.a >= count || ins.b >= count || ins.c >= count || regs[ins.b] < ARRAY_ARGUMENT ||
            kind(regs[ins.c]) != INTEGER) {
            return false;
        }
        regs[ins.a] = INTEGER;
        return true;
    case OP_UNARY:
        if (ins.a >= count || ins.b >= count) {
            return false;
        }
        if (ins.operation == TOK_NOT && kind(regs[ins.b]) == BOOLEAN) {
            regs[ins.a] = BOOLEAN;
            return true;
        }
        if ((ins.operation == TOK_MINUS || ins.operation == TOK_PLUS || ins.operation == TOK_BIT_NOT) &&
            kind(regs[ins.b]) == INTEGER) {
            regs[ins.a] = INTEGER;
            return true;
        }
        return false;
    case OP_BOOL: case OP_JUMP_FALSE: case OP_JUMP_TRUE:
        if (ins.op != OP_BOOL) {
            edges->second = ins.b;
        }
        return ins.a < count && kind(regs[ins.a]) == BOOLEAN;
    case OP_RANGE_START: case OP_RANGE_ADVANCE:
        edges->second = ins.b;
        return range_state(fn, ins, regs);
    case OP_SCOPE_ENTER:
        return ++state->depth <= fn->scope_depth;
    case OP_SCOPE_EXIT:
        if (!state->depth) {
            return false;
        }
        --state->depth;
        return true;
    case OP_JUMP_UNWIND:
        if (ins.b > state->depth) {
            return false;
        }
        state->depth = ins.b;
        /* fall through */
    case OP_JUMP:
        edges->first = ins.a;
        return true;
    case OP_RETURN:
        edges->first = SIZE_MAX;
        return ins.a < count && kind(regs[ins.a]) == INTEGER;
    default:
        return false;
    }
}

static bool merge(State *target, const State *incoming, size_t registers)
{
    if (!target->reachable) {
        *target = *incoming;
        target->reachable = target->dirty = true;
        return true;
    }
    if (target->depth != incoming->depth) {
        return false;
    }
    for (size_t i = 0; i < registers; ++i) {
        uint8_t current = target->registers[i];
        uint8_t other = incoming->registers[i];
        if (current != other) {
            uint8_t joined = (uint8_t)(kind(current) == kind(other) ? kind(current) : UNKNOWN);
            if (joined != current) {
                target->registers[i] = joined;
                target->dirty = true;
            }
        }
    }
    return true;
}

static bool analyze(const Program *program, const Function *fn, Analysis *result)
{
    size_t count = fn->instructions.count;
    if (fn->may_await || fn->implicit_result || fn->captures.count || fn->result != TYPE_INT ||
        !count || count > NATIVE_INSTRUCTION_LIMIT || fn->register_count > NATIVE_REGISTER_LIMIT ||
        fn->parameter_count > fn->register_count || fn->scope_depth > count) {
        return false;
    }
    for (uint32_t index = 0; index < fn->parameter_count; ++index) {
        Type type = fn->parameters[index].type;
        if (type != TYPE_INT && (type_base(type) != TYPE_ARRAY || types_element(&program->types, type) != TYPE_INT)) {
            return false;
        }
    }
    State *states = calloc(count, sizeof *states);
    if (!states) {
        return false;
    }
    states[0].reachable = states[0].dirty = true;
    for (uint32_t index = 0; index < fn->parameter_count; ++index) {
        states[0].registers[index] = fn->parameters[index].type == TYPE_INT ? BOUND_INTEGER :
                                    (uint8_t)(ARRAY_ARGUMENT + index);
    }
    bool ok = true, changed = true, returns = false;
    while (ok && changed) {
        changed = false;
        for (size_t ip = 0; ok && ip < count; ++ip) {
            if (!states[ip].dirty) {
                continue;
            }
            changed = true;
            states[ip].dirty = false;
            State outgoing = states[ip];
            Edges edges;
            ok = step(program, fn, ip, &outgoing, &edges);
            if (!ok) {
                break;
            }
            returns |= edges.first == SIZE_MAX;
            if (edges.first != SIZE_MAX) {
                ok = edges.first < count && merge(&states[edges.first], &outgoing, fn->register_count);
            }
            if (ok && edges.second != SIZE_MAX) {
                ok = edges.second < count && merge(&states[edges.second], &outgoing, fn->register_count);
            }
        }
    }
    if (ok && returns) {
        for (size_t ip = 0; ip < count; ++ip) {
            result->reachable[ip] = states[ip].reachable;
            Instruction ins = fn->instructions.data[ip];
            if (states[ip].reachable && ins.op == OP_INDEX) {
                result->index_parameter[ip] = (uint8_t)(states[ip].registers[ins.b] - ARRAY_ARGUMENT);
            }
        }
    }
    free(states);
    return ok && returns;
}

static bool emit(NativeFunction *function, LoweredOp op, uint32_t a, uint32_t b, uint32_t c)
{
    return VECTOR_PUSH(function, ((LoweredInstruction){.op = op, .a = a, .b = b, .c = c}));
}

static bool constant(NativeFunction *function, uint32_t reg, int64_t literal)
{
    return VECTOR_PUSH(function, ((LoweredInstruction){.op = LOWER_CONSTANT, .a = reg, .literal = literal}));
}

static bool lower_range(NativeFunction *lowered, const Function *fn, Instruction ins, uint32_t next)
{
    RangeSite range = fn->ranges.data[ins.a];
    if (!emit(lowered, LOWER_BRANCH_LE, NATIVE_FALLBACK, range.step, NATIVE_ZERO)) {
        return false;
    }
    if (ins.op == OP_RANGE_START) {
        return emit(lowered, LOWER_MOVE, range.index, range.first, 0) &&
               emit(lowered, LOWER_BRANCH_GE, ins.b, range.first, range.stop) &&
               (!range.reverse || emit(lowered, LOWER_SUB, range.index, range.stop, NATIVE_ONE));
    }
    return emit(lowered, LOWER_BRANCH_LT, NATIVE_FALLBACK, range.index, range.first) &&
           emit(lowered, LOWER_BRANCH_GE, NATIVE_FALLBACK, range.index, range.stop) &&
           emit(lowered, LOWER_SUB, NATIVE_TEMPORARY, range.reverse ? range.index : range.stop,
                                                        range.reverse ? range.first : range.index) &&
           emit(lowered, range.reverse ? LOWER_BRANCH_UGT : LOWER_BRANCH_UGE, next, range.step, NATIVE_TEMPORARY) &&
           emit(lowered, range.reverse ? LOWER_SUB : LOWER_ADD, range.index, range.index, range.step) &&
           emit(lowered, LOWER_JUMP, ins.b, 0, 0);
}

static bool lower_instruction(NativeFunction *lowered, const Program *program, const Function *fn,
                              const Analysis *analysis, uint32_t ip)
{
    static const LoweredOp binary[] = {
        [TOK_PLUS] = LOWER_ADD_CHECKED, [TOK_MINUS] = LOWER_SUB_CHECKED, [TOK_STAR] = LOWER_MUL_CHECKED,
        [TOK_EQ] = LOWER_EQ, [TOK_NE] = LOWER_NE, [TOK_LT] = LOWER_LT, [TOK_LE] = LOWER_LE,
        [TOK_GT] = LOWER_GT, [TOK_GE] = LOWER_GE, [TOK_PERCENT] = LOWER_MODULO,
        [TOK_BIT_AND] = LOWER_AND, [TOK_BIT_OR] = LOWER_OR, [TOK_BIT_XOR] = LOWER_XOR,
    };
    Instruction ins = fn->instructions.data[ip];
    switch ((Opcode)ins.op) {
    case OP_CONST: {
        Value value = program->constants.data[ins.b];
        int64_t integer = 0;
        if (value.kind == VALUE_BOOL) {
            integer = value.as.boolean;
        } else {
            native_integer(value, &integer);
        }
        return constant(lowered, ins.a, integer);
    }
    case OP_MOVE: case OP_BIND: case OP_SET_LOCAL:
        return ins.a == ins.b || emit(lowered, LOWER_MOVE, ins.a, ins.b, 0);
    case OP_BINARY: case OP_BINARY_INT:
        if (ins.operation == TOK_PERCENT &&
            (!emit(lowered, LOWER_BRANCH_EQ, NATIVE_FALLBACK, ins.c, NATIVE_ZERO) ||
             !emit(lowered, LOWER_BRANCH_EQ, NATIVE_FALLBACK, ins.c, NATIVE_MINUS_ONE))) {
            return false;
        }
        return emit(lowered, binary[ins.operation], ins.a, ins.b, ins.c);
    case OP_UNARY:
        switch ((TokenKind)ins.operation) {
        case TOK_NOT: return emit(lowered, LOWER_EQ, ins.a, ins.b, NATIVE_ZERO);
        case TOK_BIT_NOT: return emit(lowered, LOWER_XOR, ins.a, ins.b, NATIVE_MINUS_ONE);
        case TOK_MINUS: return emit(lowered, LOWER_SUB_CHECKED, ins.a, NATIVE_ZERO, ins.b);
        case TOK_PLUS: return emit(lowered, LOWER_MOVE, ins.a, ins.b, 0);
        default: return false;
        }
    case OP_INDEX: {
        uint32_t parameter = analysis->index_parameter[ip];
        return emit(lowered, LOWER_ARRAY_LENGTH, NATIVE_TEMPORARY, parameter, 0) &&
               emit(lowered, LOWER_BRANCH_UGE, NATIVE_FALLBACK, ins.c, NATIVE_TEMPORARY) &&
               emit(lowered, LOWER_ARRAY_ELEMENT, ins.a, parameter, ins.c);
    }
    case OP_JUMP: case OP_JUMP_UNWIND:
        return emit(lowered, LOWER_JUMP, ins.a, 0, 0);
    case OP_JUMP_TRUE: case OP_JUMP_FALSE:
        return emit(lowered, ins.op == OP_JUMP_TRUE ? LOWER_BRANCH_NE : LOWER_BRANCH_EQ,
                    ins.b, ins.a, NATIVE_ZERO);
    case OP_RANGE_START: case OP_RANGE_ADVANCE:
        return lower_range(lowered, fn, ins, ip + 1);
    case OP_RETURN:
        return emit(lowered, LOWER_RETURN, ins.a, 0, 0);
    case OP_BOOL: case OP_SCOPE_ENTER: case OP_SCOPE_EXIT:
        return true;
    default: return false;
    }
}

bool native_function(const Program *program, const Function *fn, NativeFunction *result)
{
    Analysis analysis;
    *result = (NativeFunction){0};
    if (!analyze(program, fn, &analysis)) {
        return false;
    }
    bool ok = constant(result, NATIVE_ZERO, 0) && constant(result, NATIVE_ONE, 1) &&
              constant(result, NATIVE_MINUS_ONE, -1);
    for (uint32_t ip = 0; ok && ip < fn->instructions.count; ++ip) {
        if (analysis.reachable[ip]) {
            ok = emit(result, LOWER_LABEL, ip, 0, 0) && lower_instruction(result, program, fn, &analysis, ip);
        }
    }
    if (!ok) {
        free(result->data);
        *result = (NativeFunction){0};
    }
    return ok;
}

#include "native_function.h"

#include <stdlib.h>
#include <string.h>

typedef enum {
    UNKNOWN, INTEGER, BOOLEAN, FLOATING, VECTOR, BOUND_INTEGER, BOUND_BOOLEAN, BOUND_FLOATING,
    BOUND_VECTOR, ARRAY_ARGUMENT, FUNCTION_REFERENCE = ARRAY_ARGUMENT + NATIVE_REGISTER_LIMIT,
} RegisterKind;

typedef struct {
    uint32_t registers[NATIVE_REGISTER_LIMIT];
    size_t depth;
    bool reachable;
    bool dirty;
    bool wrote_record;
} State;

typedef struct {
    size_t first;
    size_t second;
} Edges;

typedef struct {
    bool reachable[NATIVE_INSTRUCTION_LIMIT];
    uint8_t index_parameter[NATIVE_INSTRUCTION_LIMIT];
    uint8_t kind_b[NATIVE_INSTRUCTION_LIMIT];
    uint8_t kind_c[NATIVE_INSTRUCTION_LIMIT];
    const RecordField *fields[NATIVE_INSTRUCTION_LIMIT];
    uint32_t callee[NATIVE_INSTRUCTION_LIMIT];
} Analysis;

bool native_integer(Value value, int64_t *integer)
{
    return value.kind >= VALUE_BYTE && value.kind <= VALUE_INT && value_as_integer(value, integer);
}

static RegisterKind kind(uint32_t reg)
{
    return reg >= BOUND_INTEGER && reg <= BOUND_VECTOR ? (RegisterKind)(reg - BOUND_INTEGER + INTEGER) :
                                                       (RegisterKind)reg;
}

static RegisterKind type_kind(Type type)
{
    switch (type) {
    case TYPE_INT: return INTEGER;
    case TYPE_BOOL: return BOOLEAN;
    case TYPE_FLOAT: return FLOATING;
    case TYPE_VEC2: return VECTOR;
    default: return UNKNOWN;
    }
}

static RegisterKind binary_kind(Instruction ins, RegisterKind left, RegisterKind right)
{
    if (ins.op == OP_BINARY && (left == VECTOR || right == VECTOR)) {
        if (left == VECTOR && right == VECTOR && (ins.operation == TOK_PLUS || ins.operation == TOK_MINUS)) {
            return VECTOR;
        }
        bool scale = left == VECTOR && right == FLOATING;
        bool reverse = left == FLOATING && right == VECTOR;
        return ((scale || reverse) && ins.operation == TOK_STAR) || (scale && ins.operation == TOK_SLASH) ?
               VECTOR : UNKNOWN;
    }
    if (ins.op == OP_BINARY && left == FLOATING && right == FLOATING) {
        switch ((TokenKind)ins.operation) {
        case TOK_PLUS: case TOK_MINUS: case TOK_STAR: case TOK_SLASH: return FLOATING;
        case TOK_EQ: case TOK_NE: case TOK_LT: case TOK_LE: case TOK_GT: case TOK_GE: return BOOLEAN;
        default: return UNKNOWN;
        }
    }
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

static bool range_state(const Function *fn, Instruction ins, uint32_t *registers)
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

static const RecordField *record_field(const Program *program, const Function *fn, uint32_t operand, uint32_t index)
{
    if (operand < ARRAY_ARGUMENT || operand >= FUNCTION_REFERENCE) {
        return NULL;
    }
    const RecordShape *shape = types_shape(&program->types, fn->parameters[operand - ARRAY_ARGUMENT].type);
    if (!shape || !shape->stride || index >= shape->count) {
        return NULL;
    }
    const RecordField *field = &shape->fields[index];
    return field->type == TYPE_INT || field->type == TYPE_FLOAT || field->type == TYPE_VEC2 ? field : NULL;
}

static bool inline_leaf(const Program *program, const Function *fn, NativeFunction *lowered)
{
    if (fn->register_count > NATIVE_INLINE_LIMIT) {
        return false;
    }
    // call_state only inlines fully supplied calls.
    for (size_t i = fn->body_ip; i < fn->instructions.count; ++i) {
        switch ((Opcode)fn->instructions.data[i].op) {
        case OP_CONST: case OP_MOVE: case OP_BIND: case OP_SET_LOCAL:
        case OP_BINARY: case OP_BINARY_INT: case OP_UNARY: case OP_BOOL:
        case OP_SCOPE_ENTER: case OP_SCOPE_EXIT: case OP_RETURN:
            break;
        default:
            return false;
        }
    }
    return native_function(program, fn, lowered);
}

static bool call_state(const Program *program, const Function *fn, Instruction ins, State *state)
{
    uint32_t *regs = state->registers;
    if (state->wrote_record || ins.a >= fn->register_count || ins.b >= fn->register_count ||
        ins.c >= fn->calls.count || regs[ins.b] < FUNCTION_REFERENCE) {
        return false;
    }
    const Function *target = program->functions.data[regs[ins.b] - FUNCTION_REFERENCE];
    CallSite call = fn->calls.data[ins.c];
    if (call.count != target->parameter_count) {
        return false;
    }
    for (uint32_t i = 0; i < call.count; ++i) {
        CallArgument arg = call.arguments[i];
        RegisterKind expected = type_kind(target->parameters[i].type);
        if (!expected || arg.name.length || arg.reg >= fn->register_count || kind(regs[arg.reg]) != expected) {
            return false;
        }
    }
    NativeFunction lowered;
    if (!inline_leaf(program, target, &lowered)) {
        return false;
    }
    free(lowered.data);
    regs[ins.a] = type_kind(target->result);
    return true;
}

static bool step(const Program *program, const Function *fn, size_t ip, State *state, Edges *edges)
{
    Instruction ins = fn->instructions.data[ip];
    uint32_t *regs = state->registers;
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
        } else if (value.kind == VALUE_FLOAT) {
            regs[ins.a] = FLOATING;
        } else if (value.kind == VALUE_VEC2) {
            regs[ins.a] = VECTOR;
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
            Type declared = (Type)ins.c;
            bool compatible = value < BOUND_INTEGER && (type_kind(declared) == value || declared == TYPE_INFER ||
                              (declared == TYPE_NUMBER && (value == INTEGER || value == FLOATING)));
            if (!compatible) {
                return false;
            }
            regs[ins.a] = value - INTEGER + BOUND_INTEGER;
        } else if (ins.op == OP_MOVE) {
            regs[ins.a] = value;
        } else if (regs[ins.a] < BOUND_INTEGER || regs[ins.a] > BOUND_VECTOR || kind(regs[ins.a]) != value) {
            return false;
        }
        return true;
    }
    case OP_GET_GLOBAL: case OP_FUNCTION: {
        uint32_t callable = ins.b;
        if (ins.op == OP_GET_GLOBAL) {
            const Symbol *symbol = ins.b < program->globals.count ? program->globals.data[ins.b] : NULL;
            if (!symbol || !symbol->constant || symbol->module != fn->module) {
                return false;
            }
            callable = symbol->function;
        }
        if (ins.a >= count || callable >= program->functions.count || callable > UINT32_MAX - FUNCTION_REFERENCE) {
            return false;
        }
        regs[ins.a] = FUNCTION_REFERENCE + callable;
        return true;
    }
    case OP_CALL: return call_state(program, fn, ins, state);
    case OP_BINARY: case OP_BINARY_INT:
        if (ins.a >= count || ins.b >= count || ins.c >= count) {
            return false;
        }
        if (state->wrote_record) {
            // After a visible write only operations without a native fallback are safe.
            return false;
        }
        regs[ins.a] = binary_kind(ins, kind(regs[ins.b]), kind(regs[ins.c]));
        return regs[ins.a] != UNKNOWN;
    case OP_INDEX:
        if (state->wrote_record || ins.a >= count || ins.b >= count || ins.c >= count || regs[ins.b] < ARRAY_ARGUMENT ||
            regs[ins.b] >= FUNCTION_REFERENCE ||
            kind(regs[ins.c]) != INTEGER || type_base(fn->parameters[regs[ins.b] - ARRAY_ARGUMENT].type) != TYPE_ARRAY) {
            return false;
        }
        regs[ins.a] = INTEGER;
        return true;
    case OP_RECORD_GET: case OP_RECORD_SET: {
        bool writing = ins.op == OP_RECORD_SET;
        uint32_t receiver = writing ? ins.a : ins.b;
        if (ins.a >= count || receiver >= count || (writing && ins.c >= count)) {
            return false;
        }
        const RecordField *field = record_field(program, fn, regs[receiver], writing ? ins.b : ins.c);
        if (!field) {
            return false;
        }
        RegisterKind type = type_kind(field->type);
        if (!writing) {
            if (state->wrote_record && type != INTEGER) {
                return false;
            }
            regs[ins.a] = type;
        } else if (kind(regs[ins.c]) != type) {
            return false;
        } else {
            state->wrote_record = true;
        }
        return true;
    }
    case OP_UNARY:
        if (ins.a >= count || ins.b >= count) {
            return false;
        }
        if (ins.operation == TOK_NOT && kind(regs[ins.b]) == BOOLEAN) {
            regs[ins.a] = BOOLEAN;
            return true;
        }
        if ((ins.operation == TOK_MINUS || ins.operation == TOK_PLUS) &&
            (kind(regs[ins.b]) == FLOATING || kind(regs[ins.b]) == VECTOR)) {
            regs[ins.a] = kind(regs[ins.b]);
            return true;
        }
        if ((ins.operation == TOK_MINUS || ins.operation == TOK_PLUS || ins.operation == TOK_BIT_NOT) &&
            kind(regs[ins.b]) == INTEGER) {
            if (state->wrote_record && ins.operation == TOK_MINUS) {
                return false;
            }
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
        return !state->wrote_record && range_state(fn, ins, regs);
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
        return ins.a < count && kind(regs[ins.a]) == type_kind(fn->result);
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
    if (incoming->wrote_record && !target->wrote_record) {
        target->wrote_record = target->dirty = true;
    }
    for (size_t i = 0; i < registers; ++i) {
        uint32_t current = target->registers[i];
        uint32_t other = incoming->registers[i];
        if (current != other) {
            uint32_t joined = kind(current) == kind(other) ? kind(current) : UNKNOWN;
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
    if (fn->may_await || fn->implicit_result || fn->captures.count || !type_kind(fn->result) ||
        fn->body_ip >= count || count > NATIVE_INSTRUCTION_LIMIT || fn->register_count > NATIVE_REGISTER_LIMIT ||
        fn->parameter_count > fn->register_count || fn->scope_depth > count) {
        return false;
    }
    for (uint32_t index = 0; index < fn->parameter_count; ++index) {
        Type type = fn->parameters[index].type;
        const RecordShape *shape = types_shape(&program->types, type);
        bool packed_array = type_base(type) == TYPE_ARRAY && types_element(&program->types, type) == TYPE_INT;
        if (!type_kind(type) && !packed_array && !(shape && shape->stride)) {
            return false;
        }
    }
    // The VM evaluates omitted defaults before entering native code. A
    // captured parameter may need writes through a cell even in a scalar body.
    for (size_t ip = 0; ip < fn->body_ip; ++ip) {
        if (fn->instructions.data[ip].op == OP_CLOSURE) {
            return false;
        }
    }
    State *states = calloc(count, sizeof *states);
    if (!states) {
        return false;
    }
    State *entry = &states[fn->body_ip];
    entry->reachable = entry->dirty = true;
    for (uint32_t index = 0; index < fn->parameter_count; ++index) {
        RegisterKind parameter = type_kind(fn->parameters[index].type);
        entry->registers[index] = parameter ? parameter - INTEGER + BOUND_INTEGER : ARRAY_ARGUMENT + index;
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
            uint32_t b = ins.b < fn->register_count ? states[ip].registers[ins.b] : UNKNOWN;
            uint32_t c = ins.c < fn->register_count ? states[ip].registers[ins.c] : UNKNOWN;
            result->kind_b[ip] = b >= FUNCTION_REFERENCE ? FUNCTION_REFERENCE : (uint8_t)kind(b);
            result->kind_c[ip] = c >= FUNCTION_REFERENCE ? FUNCTION_REFERENCE : (uint8_t)kind(c);
            if (states[ip].reachable && ins.op == OP_INDEX) {
                result->index_parameter[ip] = (uint8_t)(states[ip].registers[ins.b] - ARRAY_ARGUMENT);
            } else if (states[ip].reachable && (ins.op == OP_RECORD_GET || ins.op == OP_RECORD_SET)) {
                bool writing = ins.op == OP_RECORD_SET;
                uint32_t receiver = states[ip].registers[writing ? ins.a : ins.b];
                result->index_parameter[ip] = (uint8_t)(receiver - ARRAY_ARGUMENT);
                result->fields[ip] = record_field(program, fn, receiver, writing ? ins.b : ins.c);
            } else if (states[ip].reachable && ins.op == OP_CALL) {
                result->callee[ip] = b - FUNCTION_REFERENCE;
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

static bool decimal_constant(NativeFunction *lowered, uint32_t reg, double value)
{
    int64_t bits;
    memcpy(&bits, &value, sizeof bits);
    return VECTOR_PUSH(lowered, ((LoweredInstruction){.op = LOWER_DCONSTANT, .a = reg, .literal = bits}));
}

static bool lower_move(NativeFunction *lowered, RegisterKind type, uint32_t to, uint32_t from)
{
    if (to == from || type == FUNCTION_REFERENCE) {
        return true;
    }
    if (type == VECTOR && !emit(lowered, LOWER_DMOVE, to + NATIVE_COMPONENT_OFFSET,
                                                    from + NATIVE_COMPONENT_OFFSET, 0)) {
        return false;
    }
    return emit(lowered, type == VECTOR || type == FLOATING ? LOWER_DMOVE : LOWER_MOVE, to, from, 0);
}

static uint32_t inline_register(uint32_t reg)
{
    uint32_t bank = reg >= NATIVE_COMPONENT_OFFSET ? NATIVE_COMPONENT_OFFSET : 0;
    return reg - bank < NATIVE_INLINE_LIMIT ? reg + NATIVE_INLINE_BASE : reg;
}

static bool lower_call(NativeFunction *result, const Program *program, const Function *fn, Instruction ins,
                       uint32_t target_index)
{
    const Function *target = program->functions.data[target_index];
    NativeFunction leaf;
    if (!inline_leaf(program, target, &leaf)) {
        return false;
    }
    CallSite call = fn->calls.data[ins.c];
    bool ok = true;
    for (uint32_t i = 0; ok && i < call.count; ++i) {
        ok = lower_move(result, type_kind(target->parameters[i].type), NATIVE_INLINE_BASE + i, call.arguments[i].reg);
    }
    for (size_t i = 0; ok && i < leaf.count; ++i) {
        LoweredInstruction operation = leaf.data[i];
        switch (operation.op) {
        case LOWER_LABEL:
            continue;
        case LOWER_RETURN: case LOWER_DRETURN: case LOWER_VRETURN:
            ok = lower_move(result, type_kind(target->result), ins.a, inline_register(operation.a));
            continue;
        case LOWER_BRANCH_EQ:
            break;
        default:
            operation.a = inline_register(operation.a);
            break;
        }
        operation.b = inline_register(operation.b);
        operation.c = inline_register(operation.c);
        ok = VECTOR_PUSH(result, operation);
    }
    free(leaf.data);
    return ok;
}

static bool lower_decimal(NativeFunction *lowered, Instruction ins, RegisterKind left, RegisterKind right)
{
    static const LoweredOp arithmetic[] = {
        [TOK_PLUS] = LOWER_DADD, [TOK_MINUS] = LOWER_DSUB, [TOK_STAR] = LOWER_DMUL, [TOK_SLASH] = LOWER_DDIV,
        [TOK_EQ] = LOWER_DEQ, [TOK_NE] = LOWER_DNE, [TOK_LT] = LOWER_DLT, [TOK_LE] = LOWER_DLE,
        [TOK_GT] = LOWER_DGT, [TOK_GE] = LOWER_DGE,
    };
    LoweredOp op = arithmetic[ins.operation];
    if (op >= LOWER_DEQ && op <= LOWER_DGE) {
        return emit(lowered, op, ins.a, ins.b, ins.c);
    }
    if (op == LOWER_DDIV && !emit(lowered, LOWER_DNOT_ZERO, ins.c, 0, 0)) {
        return false;
    }
    if (left != VECTOR && right != VECTOR) {
        return emit(lowered, op, ins.a, ins.b, ins.c) && emit(lowered, LOWER_DFINITE, ins.a, 0, 0);
    }
    uint32_t x = left == VECTOR ? ins.b : ins.c;
    uint32_t y = left == VECTOR ? ins.c : ins.b;
    uint32_t second = left == VECTOR && right == VECTOR ? y + NATIVE_COMPONENT_OFFSET : y;
    uint32_t temporary_y = NATIVE_TEMPORARY + NATIVE_COMPONENT_OFFSET;
    return emit(lowered, op, NATIVE_TEMPORARY, x, y) &&
           emit(lowered, op, temporary_y, x + NATIVE_COMPONENT_OFFSET, second) &&
           emit(lowered, LOWER_DFINITE, NATIVE_TEMPORARY, 0, 0) &&
           emit(lowered, LOWER_DFINITE, temporary_y, 0, 0) &&
           lower_move(lowered, VECTOR, ins.a, NATIVE_TEMPORARY);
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
    RegisterKind left = (RegisterKind)analysis->kind_b[ip];
    RegisterKind right = (RegisterKind)analysis->kind_c[ip];
    switch ((Opcode)ins.op) {
    case OP_CONST: {
        Value value = program->constants.data[ins.b];
        if (value.kind == VALUE_FLOAT) {
            return decimal_constant(lowered, ins.a, value.as.decimal);
        }
        if (value.kind == VALUE_VEC2) {
            return decimal_constant(lowered, ins.a, value.as.vec2.x) &&
                   decimal_constant(lowered, ins.a + NATIVE_COMPONENT_OFFSET, value.as.vec2.y);
        }
        int64_t integer = 0;
        if (value.kind == VALUE_BOOL) {
            integer = value.as.boolean;
        } else {
            native_integer(value, &integer);
        }
        return constant(lowered, ins.a, integer);
    }
    case OP_MOVE: case OP_BIND: case OP_SET_LOCAL:
        return lower_move(lowered, left, ins.a, ins.b);
    case OP_GET_GLOBAL: case OP_FUNCTION:
        return true;
    case OP_CALL:
        return lower_call(lowered, program, fn, ins, analysis->callee[ip]);
    case OP_BINARY: case OP_BINARY_INT:
        if (left == FLOATING || left == VECTOR || right == VECTOR) {
            return lower_decimal(lowered, ins, left, right);
        }
        if (ins.operation == TOK_PERCENT &&
            (!emit(lowered, LOWER_BRANCH_EQ, NATIVE_FALLBACK, ins.c, NATIVE_ZERO) ||
             !emit(lowered, LOWER_BRANCH_EQ, NATIVE_FALLBACK, ins.c, NATIVE_MINUS_ONE))) {
            return false;
        }
        return emit(lowered, binary[ins.operation], ins.a, ins.b, ins.c);
    case OP_UNARY:
        if (left == FLOATING || left == VECTOR) {
            if (ins.operation == TOK_PLUS) {
                return lower_move(lowered, left, ins.a, ins.b);
            }
            return emit(lowered, LOWER_DNEG, ins.a, ins.b, 0) && (left != VECTOR ||
                   emit(lowered, LOWER_DNEG, ins.a + NATIVE_COMPONENT_OFFSET, ins.b + NATIVE_COMPONENT_OFFSET, 0));
        }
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
    case OP_RECORD_GET: case OP_RECORD_SET: {
        const RecordField *field = analysis->fields[ip];
        bool writing = ins.op == OP_RECORD_SET;
        uint32_t value = writing ? ins.c : ins.a;
        uint32_t parameter = analysis->index_parameter[ip];
        LoweredOp op = field->type == TYPE_INT ? (writing ? LOWER_RECORD_WRITE : LOWER_RECORD_READ) :
                                                (writing ? LOWER_RECORD_DWRITE : LOWER_RECORD_DREAD);
        LoweredInstruction access = {.op = op, .a = value, .b = parameter, .literal = (int64_t)field->offset};
        if (!VECTOR_PUSH(lowered, access)) {
            return false;
        }
        if (field->type != TYPE_VEC2) {
            return writing || field->type == TYPE_INT || emit(lowered, LOWER_DFINITE, value, 0, 0);
        }
        access.a += NATIVE_COMPONENT_OFFSET;
        access.literal += (int64_t)sizeof(double);
        return VECTOR_PUSH(lowered, access) && (writing || (emit(lowered, LOWER_DFINITE, value, 0, 0) &&
               emit(lowered, LOWER_DFINITE, access.a, 0, 0)));
    }
    case OP_JUMP: case OP_JUMP_UNWIND:
        return emit(lowered, LOWER_JUMP, ins.a, 0, 0);
    case OP_JUMP_TRUE: case OP_JUMP_FALSE:
        return emit(lowered, ins.op == OP_JUMP_TRUE ? LOWER_BRANCH_NE : LOWER_BRANCH_EQ,
                    ins.b, ins.a, NATIVE_ZERO);
    case OP_RANGE_START: case OP_RANGE_ADVANCE:
        return lower_range(lowered, fn, ins, ip + 1);
    case OP_RETURN:
        return emit(lowered, fn->result == TYPE_FLOAT ? LOWER_DRETURN :
                             fn->result == TYPE_VEC2 ? LOWER_VRETURN : LOWER_RETURN, ins.a, 0, 0);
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

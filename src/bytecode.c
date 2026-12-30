#include "program.h"

#include <stdlib.h>
#include <string.h>

bool operator_unary(TokenKind op)
{
    return op == TOK_PLUS || op == TOK_MINUS || op == TOK_NOT || op == TOK_BIT_NOT;
}

bool operator_binary(TokenKind op)
{
    return op == TOK_EQ || op == TOK_NE || op == TOK_LT || op == TOK_LE ||
           op == TOK_GT || op == TOK_GE || op == TOK_PLUS || op == TOK_MINUS ||
           op == TOK_STAR || op == TOK_SLASH || op == TOK_PERCENT ||
           op == TOK_BIT_AND || op == TOK_BIT_OR || op == TOK_BIT_XOR ||
           op == TOK_SHL || op == TOK_SHR;
}

static bool valid_span(const Source *source, Span span)
{
    return span.start <= span.end && span.end <= source->length;
}

static bool reject(const Function *fn, size_t ip, Diagnostic *diag, const char *message)
{
    const Source *source = &fn->module->source;
    Span span = fn->span;
    if (fn->spans.data && ip < fn->spans.count && valid_span(source, fn->spans.data[ip])) {
        span = fn->spans.data[ip];
    }
    diagnostic_set(diag, source, span, "BL4001", "invalid bytecode at instruction %zu: %s",
                   ip, message);
    return false;
}

static bool valid_value_type(BytecodeLimits limits, uint32_t type)
{
    return type != TYPE_VOID && types_valid(limits.types, type);
}

static bool valid_instruction(const Function *fn, BytecodeLimits limits, size_t ip)
{
    Instruction ins = fn->instructions.data[ip];
    uint32_t n = fn->register_count;
    size_t end = fn->instructions.count;
    switch ((Opcode)ins.op) {
    case OP_CONST: return ins.a < n && ins.b < limits.constants;
    case OP_MOVE: case OP_SET_LOCAL: return ins.a < n && ins.b < n;
    case OP_GUARD_INPUT: case OP_GUARD_SCENE_INPUT:
        return ins.a < n && ins.b < n && ins.c < fn->calls.count &&
               ins.operation < fn->calls.data[ins.c].count;
    case OP_RELEASE_INPUT: return ins.a < n && ins.b < n && ins.c < n;
    case OP_GUARD_CHILDREN: return ins.a < n && ins.b < n && ins.c <= 1;
    case OP_FUNCTION: return ins.a < n && ins.b < limits.functions;
    case OP_NATIVE: return ins.a < n && ins.b < NATIVE_COUNT && natives[ins.b].name.length != 0;
    case OP_GET_GLOBAL: return ins.a < n && ins.b < limits.globals && ins.c <= LOAD_FOR_INSPECTION;
    case OP_INIT_GLOBAL:
        return limits.initializer && ins.a < limits.globals && ins.b < n;
    case OP_SET_GLOBAL: return ins.a < limits.globals && ins.b < n;
    case OP_BIND: return ins.a < n && ins.b < n && valid_value_type(limits, ins.c);
    case OP_UNARY: return ins.a < n && ins.b < n && operator_unary((TokenKind)ins.operation);
    case OP_BINARY:
        return ins.a < n && ins.b < n && ins.c < n && operator_binary((TokenKind)ins.operation);
    case OP_BINARY_INT:
        return ins.a < n && ins.b < n && ins.c < n &&
            (ins.operation == TOK_PLUS || ins.operation == TOK_MINUS || ins.operation == TOK_STAR);
    case OP_INDEX: return ins.a < n && ins.b < n && ins.c < n && ins.operation <= INDEX_CALL_RESULT;
    case OP_SET_INDEX: case OP_METHOD: return ins.a < n && ins.b < n && ins.c < n;
    case OP_ENUM_METHOD:
        return ins.a < n && (ins.c == NATIVE_CONVERT || (ins.c >= NATIVE_ENUM_NAMES && ins.c <= NATIVE_ENUM_CONTAINS)) &&
               ((type_base(ins.b) == TYPE_ENUM && ins.b != TYPE_ENUM && types_valid(limits.types, ins.b)) ||
                native_enum(ins.b));
    case OP_RECORD_GET: return ins.a < n && ins.b < n;
    case OP_RECORD_SET: return ins.a < n && ins.c < n;
    case OP_INTERPOLATE: return ins.a < n && ins.b <= n && ins.c && ins.c <= n - ins.b;
    case OP_ARRAY:
        return ins.a < n && ins.b <= n && ins.c < fn->arrays.count &&
            fn->arrays.data[ins.c].count <= n - ins.b;
    case OP_DICT: {
        if (ins.a >= n || ins.b > n || ins.c >= fn->dictionaries.count) {
            return false;
        }
        DictSite site = fn->dictionaries.data[ins.c];
        if (site.count > n - ins.b) {
            return false;
        }
        for (uint32_t i = 0; i < site.count; ++i) {
            if (!site.fields[i].name.length) {
                return false;
            }
        }
        return true;
    }
    case OP_DICT_KEYS:
        return ins.a < n && ins.b <= n && ins.c < fn->dictionaries.count &&
            !types_shape(limits.types, fn->dictionaries.data[ins.c].type) &&
            fn->dictionaries.data[ins.c].count <= (n - ins.b) / 2;
    case OP_NEW_ARRAY:
        return ins.a < n && ins.b < n && ins.c >= TYPE_BYTE && ins.c <= TYPE_FLOAT;
    case OP_BOOL: return ins.a < n;
    case OP_JUMP: return ins.a < end;
    case OP_JUMP_FALSE: case OP_JUMP_TRUE: return ins.a < n && ins.b < end;
    case OP_JUMP_BOUND:
        return ins.a >= fn->parameter_count - fn->default_count && ins.a < fn->parameter_count &&
               ins.b > ip && ins.b < end;
    case OP_BIND_DEFAULT:
        return ins.a >= fn->parameter_count - fn->default_count && ins.a < fn->parameter_count && ins.b < n;
    case OP_END_DEFAULTS: return fn->default_count != 0;
    case OP_SWITCH:
        if (ins.a >= n || ins.c > SWITCH_TABLE_LIMIT) {
            return false;
        }
        if (!ins.c) {
            return ins.b == NO_INDEX;
        }
        if (ins.b >= limits.constants || ins.c >= end - ip - 1) {
            return false;
        }
        for (size_t i = ip + 1; i <= ip + 1 + ins.c; ++i) {
            if (fn->instructions.data[i].op != OP_JUMP) {
                return false;
            }
        }
        return true;
    case OP_CALL: case OP_AWAIT_CALL:
        return ins.a < n && ins.b < n && ins.c < fn->calls.count && ins.operation <= CALL_DISCARD_RESULT;
    case OP_AWAIT: return ins.a < n && ins.b < end;
    case OP_SIGNAL: return ins.a < n && ins.b < fn->signals.count;
    case OP_WRITE_PATH: return ins.a < fn->writes.count && ins.b < n;
    case OP_RETURN: return ins.a == NO_INDEX || ins.a < n;
    case OP_RANGE_START: case OP_RANGE_ADVANCE: return ins.a < fn->ranges.count && ins.b < end;
    case OP_ITER_BEGIN: case OP_ITER_BEGIN_REVERSE:
        if (ins.a >= fn->iterations.count || ins.b > UINT16_MAX) return false;
        if (ins.b) {
            IterationSite site = fn->iterations.data[ins.a];
            if (ins.b > site.value || site.collection >= site.value - ins.b ||
                (site.index >= site.value - ins.b && site.index < site.value)) return false;
        }
        return true;
    case OP_ITER_END:
        return ins.a < fn->iterations.count;
    case OP_ITER_NEXT: return ins.a < fn->iterations.count && ins.b < end;
    case OP_SCOPE_ENTER: case OP_SCOPE_EXIT: return true;
    case OP_JUMP_UNWIND: return ins.a < end && ins.b <= fn->scope_depth;
    case OP_TRY: return ins.a < n && ins.b < end;
    case OP_THROW: return ins.a < n;
    case OP_DEFER_CALL: return ins.a < n && ins.b < fn->calls.count;
    case OP_DEFER_BLOCK: return ins.a < end;
    case OP_DEFER_END: return true;
    case OP_SELF: return ins.a < n && fn->local_name;
    case OP_GET_CAPTURE: return ins.a < n && ins.b < fn->captures.count && ins.c <= LOAD_FOR_INSPECTION;
    case OP_SET_CAPTURE: return ins.a < fn->captures.count && ins.b < n;
    case OP_CLOSURE:
        if (ins.a >= n || ins.b >= limits.functions || !limits.function_data) {
            return false;
        }
        if (limits.function_data[ins.b]->lexical_parent != fn) {
            return false;
        }
        for (size_t i = 0; i < limits.function_data[ins.b]->captures.count; ++i) {
            CaptureInfo capture = limits.function_data[ins.b]->captures.data[i];
            if (capture.index >= (capture.enclosing_capture ? fn->captures.count : n)) {
                return false;
            }
        }
        return true;
    case OP_COUNT: return false;
    }
    return false;
}

static bool bit(const uint64_t *bits, uint32_t reg)
{
    return (bits[reg / 64] & (UINT64_C(1) << (reg % 64))) != 0;
}

static void set_bit(uint64_t *bits, uint32_t reg)
{
    bits[reg / 64] |= UINT64_C(1) << (reg % 64);
}

static bool initialized_reads(const Function *fn, BytecodeLimits limits, Instruction ins, const uint64_t *bits)
{
    switch ((Opcode)ins.op) {
    case OP_INIT_GLOBAL: case OP_SET_GLOBAL: case OP_MOVE: case OP_BIND: case OP_BIND_DEFAULT: case OP_UNARY:
    case OP_NEW_ARRAY: case OP_RECORD_GET: case OP_SET_CAPTURE:
        return bit(bits, ins.b);
    case OP_RELEASE_INPUT: return bit(bits, ins.a) && bit(bits, ins.b) && bit(bits, ins.c);
    case OP_SET_LOCAL: case OP_GUARD_CHILDREN: case OP_GUARD_INPUT:
    case OP_GUARD_SCENE_INPUT: return bit(bits, ins.a) && bit(bits, ins.b);
    case OP_BINARY: case OP_BINARY_INT: case OP_INDEX: case OP_METHOD:
        return bit(bits, ins.b) && bit(bits, ins.c);
    case OP_SET_INDEX: return bit(bits, ins.a) && bit(bits, ins.b) && bit(bits, ins.c);
    case OP_RECORD_SET: return bit(bits, ins.a) && bit(bits, ins.c);
    case OP_INTERPOLATE: case OP_ARRAY: case OP_DICT: case OP_DICT_KEYS: {
        uint32_t count = ins.op == OP_ARRAY ? fn->arrays.data[ins.c].count :
            ins.op == OP_INTERPOLATE ? ins.c : fn->dictionaries.data[ins.c].count;
        if (ins.op == OP_DICT_KEYS) {
            count *= 2;
        }
        for (uint32_t i = 0; i < count; ++i) {
            if (!bit(bits, ins.b + i)) {
                return false;
            }
        }
        return true;
    }
    case OP_BOOL: case OP_JUMP_FALSE: case OP_JUMP_TRUE: case OP_THROW: case OP_AWAIT: case OP_SWITCH:
        return bit(bits, ins.a);
    case OP_RETURN: return ins.a == NO_INDEX || bit(bits, ins.a);
    case OP_CALL: case OP_AWAIT_CALL: case OP_DEFER_CALL: {
        bool deferred = ins.op == OP_DEFER_CALL;
        CallSite site = fn->calls.data[deferred ? ins.b : ins.c];
        if (!bit(bits, deferred ? ins.a : ins.b)) {
            return false;
        }
        for (uint32_t i = 0; i < site.count; ++i) {
            if (!bit(bits, site.arguments[i].reg)) {
                return false;
            }
        }
        return true;
    }
    case OP_RANGE_START: case OP_RANGE_ADVANCE: {
        RangeSite range = fn->ranges.data[ins.a];
        return bit(bits, range.first) && bit(bits, range.stop) && bit(bits, range.step) &&
            (ins.op == OP_RANGE_START || bit(bits, range.index));
    }
    case OP_ITER_BEGIN: case OP_ITER_BEGIN_REVERSE: {
        IterationSite site = fn->iterations.data[ins.a];
        for (uint32_t i = site.value - ins.b; i < site.value; ++i) {
            if (!bit(bits, i)) return false;
        }
        return bit(bits, site.collection);
    }
    case OP_ITER_END:
        return bit(bits, fn->iterations.data[ins.a].collection);
    case OP_WRITE_PATH: {
        WritePath path = fn->writes.data[ins.a];
        if (!bit(bits, ins.b)) {
            return false;
        }
        for (uint32_t i = 0; i < path.count; ++i) {
            WriteStep step = path.steps[i];
            if (!bit(bits, step.receiver) || (!step.offset && !bit(bits, step.key))) {
                return false;
            }
        }
        return true;
    }
    case OP_CLOSURE: {
        const Function *body = limits.function_data[ins.b];
        for (size_t i = 0; i < body->captures.count; ++i) {
            CaptureInfo capture = body->captures.data[i];
            if (!capture.enclosing_capture && !bit(bits, capture.index)) {
                return false;
            }
        }
        return true;
    }
    default: return true;
    }
}

static void mark_write(const Function *fn, Instruction ins, uint64_t *bits)
{
    switch ((Opcode)ins.op) {
    case OP_CONST: case OP_MOVE: case OP_FUNCTION: case OP_NATIVE: case OP_GET_GLOBAL:
    case OP_BIND: case OP_BIND_DEFAULT: case OP_UNARY: case OP_BINARY: case OP_BINARY_INT:
    case OP_INTERPOLATE: case OP_INDEX: case OP_METHOD: case OP_ENUM_METHOD: case OP_ARRAY: case OP_NEW_ARRAY:
    case OP_DICT: case OP_DICT_KEYS:
    case OP_RECORD_GET: case OP_CLOSURE: case OP_GET_CAPTURE: case OP_SELF: case OP_SIGNAL:
        set_bit(bits, ins.a);
        break;
    case OP_CALL: case OP_AWAIT_CALL:
        // A discarded native result never reaches the scratch register.
        if (ins.operation != CALL_DISCARD_RESULT) set_bit(bits, ins.a);
        break;
    case OP_RANGE_START:
        set_bit(bits, fn->ranges.data[ins.a].index);
        break;
    case OP_ITER_NEXT: {
        IterationSite site = fn->iterations.data[ins.a];
        if (site.index != NO_INDEX) {
            set_bit(bits, site.index);
        }
        set_bit(bits, site.value);
        break;
    }
    default: break;
    }
}

typedef struct {
    uint64_t *input;
    uint32_t *work;
    unsigned char *flags;
    size_t words;
    size_t queued;
} Dataflow;

static void merge(Dataflow *flow, uint32_t destination, const uint64_t *bits)
{
    enum { REACHED = 1, QUEUED = 2 };
    uint64_t *previous = flow->input + (size_t)destination * flow->words;
    bool changed = !(flow->flags[destination] & REACHED);
    if (changed) {
        memcpy(previous, bits, flow->words * sizeof *bits);
    } else {
        for (size_t i = 0; i < flow->words; ++i) {
            uint64_t mask = previous[i] & bits[i];
            changed |= mask != previous[i];
            previous[i] = mask;
        }
    }
    if (changed && !(flow->flags[destination] & QUEUED)) {
        flow->flags[destination] = REACHED | QUEUED;
        flow->work[flow->queued++] = destination;
    }
}

static bool validate_dataflow(const Function *fn, BytecodeLimits limits, Diagnostic *diag)
{
    size_t count = fn->instructions.count;
    size_t words = ((size_t)fn->register_count + 63) / 64;
    if (!words) {
        words = 1;
    }
    if (count > SIZE_MAX / words / sizeof(uint64_t) || count > SIZE_MAX / sizeof(uint32_t)) {
        return reject(fn, 0, diag, "register analysis size is too large");
    }
    Dataflow flow = {.words = words, .input = calloc(count * words, sizeof *flow.input),
                     .work = malloc(count * sizeof *flow.work), .flags = calloc(count, 1)};
    uint64_t *output = calloc(words, sizeof *output);
    bool ok = flow.input && flow.work && flow.flags && output;
    if (!ok) {
        diagnostic_set(diag, &fn->module->source, fn->span, "BL0001",
                       "out of memory while validating bytecode");
        goto done;
    }
    for (uint32_t i = 0; i < fn->parameter_count - fn->default_count; ++i) {
        set_bit(output, i);
    }
    merge(&flow, 0, output);
    while (flow.queued) {
        uint32_t ip = flow.work[--flow.queued];
        flow.flags[ip] = 1;
        memcpy(output, flow.input + (size_t)ip * words, words * sizeof *output);
        Instruction ins = fn->instructions.data[ip];
        mark_write(fn, ins, output);
        switch ((Opcode)ins.op) {
        case OP_RETURN: case OP_THROW: case OP_DEFER_END:
            continue;
        case OP_JUMP: case OP_JUMP_UNWIND:
            merge(&flow, ins.a, output);
            continue;
        case OP_SWITCH:
            if (!ins.c) {
                break;
            }
            for (uint32_t offset = 0; offset <= ins.c; ++offset) {
                merge(&flow, ip + 1 + offset, output);
            }
            continue;
        case OP_JUMP_FALSE: case OP_JUMP_TRUE: case OP_RANGE_START: case OP_RANGE_ADVANCE:
        case OP_ITER_NEXT: case OP_AWAIT:
            merge(&flow, ins.b, output);
            break;
        case OP_JUMP_BOUND: {
            uint64_t word = output[ins.a / 64];
            set_bit(output, ins.a);
            merge(&flow, ins.b, output);
            output[ins.a / 64] = word;
            break;
        }
        case OP_TRY: {
            uint64_t word = output[ins.a / 64];
            set_bit(output, ins.a);
            merge(&flow, ins.b, output);
            output[ins.a / 64] = word;
            break;
        }
        case OP_DEFER_BLOCK:
            merge(&flow, ins.a, output);
            break;
        default:
            break;
        }
        if ((size_t)ip + 1 >= count) {
            ok = reject(fn, ip, diag, "control can fall off the end");
            goto done;
        }
        merge(&flow, ip + 1, output);
    }
    for (size_t ip = 0; ip < count; ++ip) {
        if (!flow.flags[ip]) {
            continue;
        }
        Instruction ins = fn->instructions.data[ip];
        if (ins.op == OP_RETURN && ins.a == NO_INDEX && fn->result != TYPE_VOID &&
            !fn->implicit_result) {
            diagnostic_set(diag, &fn->module->source, fn->spans.data[ip], "BL2001",
                           "control can reach the end without returning %s", type_name(fn->result));
            ok = false;
            break;
        }
        if (!initialized_reads(fn, limits, ins, flow.input + ip * words)) {
            ok = reject(fn, ip, diag, "read of an uninitialized register");
            break;
        }
    }

done:
    free(output);
    free(flow.input);
    free(flow.work);
    free(flow.flags);
    return ok;
}

// A fully supplied call follows the chain of bound-argument jumps directly
// to the body. Check the same layout for compiled and loaded functions.
static bool validate_defaults(Function *fn, Diagnostic *diag)
{
    const Instruction *code = fn->instructions.data;
    size_t count = fn->instructions.count;
    size_t ip = fn->local_name ? 2 : 0; // OP_SELF and its local binding
    for (uint32_t i = fn->parameter_count - fn->default_count; i < fn->parameter_count; ++i) {
        if (ip >= count || code[ip].op != OP_JUMP_BOUND || code[ip].a != i) {
            return reject(fn, ip, diag, "missing default parameter check");
        }
        size_t next = code[ip].b;
        if (next <= ip + 1 || code[next - 1].op != OP_BIND_DEFAULT || code[next - 1].a != i) {
            return reject(fn, ip, diag, "invalid default parameter binding");
        }
        ip = next;
    }
    if (ip + 1 >= count || code[ip].op != OP_END_DEFAULTS) {
        return reject(fn, ip, diag, "missing end of default parameters");
    }
    fn->body_ip = (uint32_t)ip + 1;
    return true;
}

bool bytecode_validate(Function *fn, BytecodeLimits limits, Diagnostic *diag)
{
    if (!fn->instructions.count || fn->instructions.count >= NO_INDEX ||
        fn->parameter_count > fn->register_count || fn->default_count > fn->parameter_count ||
        fn->spans.count != fn->instructions.count ||
        !fn->spans.data || !fn->instructions.data ||
        (fn->calls.count && !fn->calls.data) || (fn->ranges.count && !fn->ranges.data) ||
        (fn->arrays.count && !fn->arrays.data) || (fn->iterations.count && !fn->iterations.data) ||
        (fn->dictionaries.count && !fn->dictionaries.data) ||
        (fn->signals.count && !fn->signals.data) || (fn->writes.count && !fn->writes.data)) {
        return reject(fn, 0, diag, "inconsistent function metadata");
    }
    for (size_t i = 0; i < fn->calls.count; ++i) {
        CallSite site = fn->calls.data[i];
        if (site.count && !site.arguments) {
            return reject(fn, 0, diag, "missing call operands");
        }
        for (uint32_t j = 0; j < site.count; ++j) {
            if (site.arguments[j].reg >= fn->register_count) {
                return reject(fn, 0, diag, "invalid call argument register");
            }
        }
    }
    for (size_t i = 0; i < fn->ranges.count; ++i) {
        RangeSite range = fn->ranges.data[i];
        if (range.index >= fn->register_count || range.first >= fn->register_count ||
            range.stop >= fn->register_count || range.step >= fn->register_count ||
            range.index == range.first || range.index == range.stop || range.index == range.step ||
            range.first == range.stop || range.first == range.step || range.stop == range.step) {
            return reject(fn, 0, diag, "invalid range register");
        }
    }
    for (size_t i = 0; i < fn->arrays.count; ++i) {
        if (!valid_value_type(limits, fn->arrays.data[i].element)) {
            return reject(fn, 0, diag, "invalid array element type");
        }
    }
    for (size_t i = 0; i < fn->dictionaries.count; ++i) {
        DictSite site = fn->dictionaries.data[i];
        if (type_base(site.type) != TYPE_DICT || !valid_value_type(limits, site.type) ||
            (site.count && !site.fields)) {
            return reject(fn, 0, diag, "invalid dictionary type or field metadata");
        }
        for (uint32_t field = 0; field < site.count; ++field) {
            if ((site.fields[field].name.length && !site.fields[field].name.data) ||
                !valid_value_type(limits, site.fields[field].type)) {
                return reject(fn, 0, diag, "invalid dictionary field metadata");
            }
        }
    }
    for (size_t i = 0; i < fn->signals.count; ++i) {
        SignalInfo definition = fn->signals.data[i];
        if (definition.count && !definition.parameters) {
            return reject(fn, 0, diag, "missing signal signature");
        }
        for (uint32_t j = 0; j < definition.count; ++j) {
            if (!valid_value_type(limits, definition.parameters[j].type)) {
                return reject(fn, 0, diag, "invalid signal parameter type");
            }
        }
    }
    for (size_t i = 0; i < fn->writes.count; ++i) {
        WritePath path = fn->writes.data[i];
        if (!path.count || !path.steps || path.target > WRITE_GLOBAL ||
            (path.target == WRITE_GLOBAL && path.slot >= limits.globals) ||
            (path.target == WRITE_LOCAL && path.slot >= fn->register_count) ||
            (path.target == WRITE_CAPTURE && path.slot >= fn->captures.count)) {
            return reject(fn, 0, diag, "invalid assignment path");
        }
        for (uint32_t j = 0; j < path.count; ++j) {
            WriteStep step = path.steps[j];
            if (step.receiver >= fn->register_count ||
                (!step.offset && step.key >= fn->register_count)) {
                return reject(fn, 0, diag, "invalid assignment path operand");
            }
        }
    }
    for (size_t i = 0; i < fn->iterations.count; ++i) {
        IterationSite site = fn->iterations.data[i];
        uint32_t registers = fn->register_count;
        if (site.collection >= registers || site.value >= registers ||
            (site.index != NO_INDEX && site.index >= registers) ||
            site.collection == site.value || site.index == site.value || site.index == site.collection) {
            return reject(fn, 0, diag, "invalid collection iterator register");
        }
    }
    for (size_t ip = 0; ip < fn->instructions.count; ++ip) {
        if (!valid_span(&fn->module->source, fn->spans.data[ip]) ||
            !valid_instruction(fn, limits, ip)) {
            return reject(fn, ip, diag, "invalid opcode, operand or source span");
        }
    }
    fn->body_ip = 0;
    return (!fn->default_count || validate_defaults(fn, diag)) && validate_dataflow(fn, limits, diag);
}

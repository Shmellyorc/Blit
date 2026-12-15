#ifdef BLIT_ENABLE_MIR
#define _DEFAULT_SOURCE 1
#endif
#include "jit.h"

#ifdef BLIT_ENABLE_MIR
#include "profiler.h"
#include "runtime_clock.h"

#include <float.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#undef MAP_FAILED
#include <mir-gen.h>

static void *map_code(size_t size, void *context)
{
    (void)context;
    void *memory = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return memory == (void *)-1 ? NULL : memory;
}

static int unmap_code(void *memory, size_t size, void *context)
{
    (void)context;
    return munmap(memory, size);
}

static int protect_code(void *memory, size_t size, MIR_mem_protect_t mode, void *context)
{
    (void)context;
    int rights = PROT_READ | (mode == PROT_WRITE_EXEC ? PROT_WRITE : PROT_EXEC);
    return mprotect(memory, size, rights);
}

static struct MIR_code_alloc code_allocator = {map_code, unmap_code, protect_code, NULL};

struct JitEntry {
    bool examined;
    NativeCode code;
};

typedef struct {
    MIR_context_t ctx;
    MIR_item_t item;
    MIR_op_t registers[NATIVE_REGISTER_COUNT];
    MIR_op_t decimals[2 * NATIVE_REGISTER_COUNT];
    MIR_insn_t labels[NATIVE_FALLBACK + 1];
    MIR_op_t array;
    MIR_reg_t input;
    MIR_op_t output;
    MIR_op_t output_x, output_y;
} Generator;

static MIR_op_t immediate(Generator *gen, int64_t value)
{
    return MIR_new_int_op(gen->ctx, value);
}

static MIR_op_t label(Generator *gen, MIR_insn_t target)
{
    return MIR_new_label_op(gen->ctx, target);
}

static void append(Generator *gen, MIR_insn_t instruction)
{
    MIR_append_insn(gen->ctx, gen->item, instruction);
}

static void instruction(Generator *gen, MIR_insn_code_t code, size_t count, MIR_op_t *operands)
{
    append(gen, MIR_new_insn_arr(gen->ctx, code, count, operands));
}

static void one(Generator *gen, MIR_insn_code_t code, MIR_op_t first)
{
    instruction(gen, code, 1, (MIR_op_t[]){first});
}

static void two(Generator *gen, MIR_insn_code_t code, MIR_op_t first, MIR_op_t second)
{
    instruction(gen, code, 2, (MIR_op_t[]){first, second});
}

static void three(Generator *gen, MIR_insn_code_t code, MIR_op_t first, MIR_op_t second, MIR_op_t third)
{
    instruction(gen, code, 3, (MIR_op_t[]){first, second, third});
}

static void generate_instruction(Generator *gen, LoweredInstruction ins)
{
    static const MIR_insn_code_t codes[] = {
        [LOWER_ADD] = MIR_ADD, [LOWER_SUB] = MIR_SUB, [LOWER_ADD_CHECKED] = MIR_ADDO,
        [LOWER_SUB_CHECKED] = MIR_SUBO, [LOWER_MUL_CHECKED] = MIR_MULO,
        [LOWER_MODULO] = MIR_MOD, [LOWER_AND] = MIR_AND, [LOWER_OR] = MIR_OR, [LOWER_XOR] = MIR_XOR,
        [LOWER_EQ] = MIR_EQ, [LOWER_NE] = MIR_NE, [LOWER_LT] = MIR_LT, [LOWER_LE] = MIR_LE,
        [LOWER_GT] = MIR_GT, [LOWER_GE] = MIR_GE, [LOWER_BRANCH_EQ] = MIR_BEQ, [LOWER_BRANCH_NE] = MIR_BNE,
        [LOWER_BRANCH_LT] = MIR_BLT, [LOWER_BRANCH_LE] = MIR_BLE, [LOWER_BRANCH_GE] = MIR_BGE,
        [LOWER_BRANCH_UGT] = MIR_UBGT, [LOWER_BRANCH_UGE] = MIR_UBGE,
        [LOWER_DADD] = MIR_DADD, [LOWER_DSUB] = MIR_DSUB, [LOWER_DMUL] = MIR_DMUL, [LOWER_DDIV] = MIR_DDIV,
        [LOWER_DEQ] = MIR_DEQ, [LOWER_DNE] = MIR_DNE, [LOWER_DLT] = MIR_DLT, [LOWER_DLE] = MIR_DLE,
        [LOWER_DGT] = MIR_DGT, [LOWER_DGE] = MIR_DGE,
    };
    MIR_op_t *regs = gen->registers;
    MIR_op_t *decimals = gen->decimals;
    switch (ins.op) {
    case LOWER_LABEL: append(gen, gen->labels[ins.a]); break;
    case LOWER_CONSTANT: two(gen, MIR_MOV, regs[ins.a], immediate(gen, ins.literal)); break;
    case LOWER_MOVE: two(gen, MIR_MOV, regs[ins.a], regs[ins.b]); break;
    case LOWER_JUMP: one(gen, MIR_JMP, label(gen, gen->labels[ins.a])); break;
    case LOWER_RETURN:
        two(gen, MIR_MOV, gen->output, regs[ins.a]);
        one(gen, MIR_RET, immediate(gen, 1));
        break;
    case LOWER_DRETURN: case LOWER_VRETURN:
        two(gen, MIR_DMOV, gen->output_x, decimals[ins.a]);
        if (ins.op == LOWER_VRETURN) {
            two(gen, MIR_DMOV, gen->output_y, decimals[ins.a + NATIVE_COMPONENT_OFFSET]);
        }
        one(gen, MIR_RET, immediate(gen, 1));
        break;
    case LOWER_DCONSTANT: {
        double literal;
        memcpy(&literal, &ins.literal, sizeof literal);
        two(gen, MIR_DMOV, decimals[ins.a], MIR_new_double_op(gen->ctx, literal));
        break;
    }
    case LOWER_DMOVE: two(gen, MIR_DMOV, decimals[ins.a], decimals[ins.b]); break;
    case LOWER_DNEG: two(gen, MIR_DNEG, decimals[ins.a], decimals[ins.b]); break;
    case LOWER_DADD: case LOWER_DSUB: case LOWER_DMUL: case LOWER_DDIV:
        three(gen, codes[ins.op], decimals[ins.a], decimals[ins.b], decimals[ins.c]);
        break;
    case LOWER_DEQ: case LOWER_DNE: case LOWER_DLT: case LOWER_DLE: case LOWER_DGT: case LOWER_DGE:
        three(gen, codes[ins.op], regs[ins.a], decimals[ins.b], decimals[ins.c]);
        break;
    case LOWER_DFINITE: {
        MIR_op_t bailout = label(gen, gen->labels[NATIVE_FALLBACK]);
        three(gen, MIR_DBNE, bailout, decimals[ins.a], decimals[ins.a]);
        three(gen, MIR_DBGT, bailout, decimals[ins.a], MIR_new_double_op(gen->ctx, DBL_MAX));
        three(gen, MIR_DBLT, bailout, decimals[ins.a], MIR_new_double_op(gen->ctx, -DBL_MAX));
        break;
    }
    case LOWER_DNOT_ZERO:
        three(gen, MIR_DBEQ, label(gen, gen->labels[NATIVE_FALLBACK]), decimals[ins.a], MIR_new_double_op(gen->ctx, 0));
        break;
    case LOWER_ARRAY_LENGTH: {
        size_t offset = ins.b * sizeof(NativeArgument) + offsetof(NativeArgument, count);
        MIR_op_t count = MIR_new_mem_op(gen->ctx, MIR_T_U64, (MIR_disp_t)offset, gen->input, 0, 1);
        two(gen, MIR_MOV, regs[ins.a], count);
        break;
    }
    case LOWER_ARRAY_ELEMENT: {
        size_t offset = ins.b * sizeof(NativeArgument) + offsetof(NativeArgument, elements);
        MIR_op_t elements = MIR_new_mem_op(gen->ctx, MIR_T_I64, (MIR_disp_t)offset, gen->input, 0, 1);
        two(gen, MIR_MOV, gen->array, elements);
        MIR_op_t value = MIR_new_mem_op(gen->ctx, MIR_T_I64, 0, gen->array.u.reg, regs[ins.c].u.reg, sizeof(int64_t));
        two(gen, MIR_MOV, regs[ins.a], value);
        break;
    }
    case LOWER_RECORD_READ: case LOWER_RECORD_WRITE: case LOWER_RECORD_DREAD: case LOWER_RECORD_DWRITE: {
        size_t offset = ins.b * sizeof(NativeArgument) + offsetof(NativeArgument, record);
        MIR_op_t record = MIR_new_mem_op(gen->ctx, MIR_T_I64, (MIR_disp_t)offset, gen->input, 0, 1);
        two(gen, MIR_MOV, gen->array, record);
        bool decimal = ins.op == LOWER_RECORD_DREAD || ins.op == LOWER_RECORD_DWRITE;
        bool writing = ins.op == LOWER_RECORD_WRITE || ins.op == LOWER_RECORD_DWRITE;
        MIR_op_t member = MIR_new_mem_op(gen->ctx, decimal ? MIR_T_D : MIR_T_I64, ins.literal, gen->array.u.reg, 0, 1);
        MIR_op_t value = decimal ? decimals[ins.a] : regs[ins.a];
        two(gen, decimal ? MIR_DMOV : MIR_MOV, writing ? member : value, writing ? value : member);
        break;
    }
    case LOWER_BRANCH_EQ: case LOWER_BRANCH_NE: case LOWER_BRANCH_LT: case LOWER_BRANCH_LE:
    case LOWER_BRANCH_GE: case LOWER_BRANCH_UGT: case LOWER_BRANCH_UGE:
        three(gen, codes[ins.op], label(gen, gen->labels[ins.a]), regs[ins.b], regs[ins.c]);
        break;
    default: {
        MIR_insn_code_t code = codes[ins.op];
        three(gen, code, regs[ins.a], regs[ins.b], regs[ins.c]);
        if (MIR_overflow_insn_code_p(code)) {
            one(gen, MIR_BO, label(gen, gen->labels[NATIVE_FALLBACK]));
        }
        break;
    }
    }
}

static NativeCode generate(MIR_context_t ctx, const Function *fn, const NativeFunction *lowered)
{
    char name[32];
    snprintf(name, sizeof name, "blit_f%u", fn->index);
    MIR_module_t module = MIR_new_module(ctx, name);
    MIR_type_t result = MIR_T_I64;
    MIR_item_t item = MIR_new_func(ctx, name, 1, &result, 2, MIR_T_P, "args", MIR_T_P, "out");
    MIR_func_t function = item->u.func;
    MIR_reg_t input = MIR_reg(ctx, "args", function);
    MIR_reg_t output = MIR_reg(ctx, "out", function);
    Generator gen = {.ctx = ctx, .item = item, .input = input,
        .output = MIR_new_mem_op(ctx, MIR_T_I64, offsetof(NativeResult, integer), output, 0, 1),
        .output_x = MIR_new_mem_op(ctx, MIR_T_D, offsetof(NativeResult, x), output, 0, 1),
        .output_y = MIR_new_mem_op(ctx, MIR_T_D, offsetof(NativeResult, y), output, 0, 1)};
    _Static_assert(sizeof(void *) == 8 && sizeof(size_t) == 8, "Blit MIR ABI requires a 64-bit platform");
    gen.array = MIR_new_reg_op(ctx, MIR_new_func_reg(ctx, function, MIR_T_I64, "elements"));
    for (uint32_t i = 0; i < NATIVE_REGISTER_COUNT; ++i) {
        if (i >= fn->register_count && i < NATIVE_REGISTER_LIMIT) {
            continue;
        }
        char reg_name[16];
        snprintf(reg_name, sizeof reg_name, "slot%u", i);
        gen.registers[i] = MIR_new_reg_op(ctx, MIR_new_func_reg(ctx, function, MIR_T_I64, reg_name));
        snprintf(reg_name, sizeof reg_name, "x%u", i);
        gen.decimals[i] = MIR_new_reg_op(ctx, MIR_new_func_reg(ctx, function, MIR_T_D, reg_name));
        snprintf(reg_name, sizeof reg_name, "y%u", i);
        gen.decimals[i + NATIVE_COMPONENT_OFFSET] = MIR_new_reg_op(ctx, MIR_new_func_reg(ctx, function, MIR_T_D, reg_name));
        if (i < fn->parameter_count) {
            size_t offset = i * sizeof(NativeArgument);
            Type type = fn->parameters[i].type;
            if (type == TYPE_FLOAT || type == TYPE_VEC2) {
                MIR_op_t x = MIR_new_mem_op(ctx, MIR_T_D, (MIR_disp_t)(offset + offsetof(NativeArgument, x)), input, 0, 1);
                two(&gen, MIR_DMOV, gen.decimals[i], x);
                if (type == TYPE_VEC2) {
                    MIR_op_t y = MIR_new_mem_op(ctx, MIR_T_D, (MIR_disp_t)(offset + offsetof(NativeArgument, y)), input, 0, 1);
                    two(&gen, MIR_DMOV, gen.decimals[i + NATIVE_COMPONENT_OFFSET], y);
                }
            } else {
                MIR_op_t value = MIR_new_mem_op(ctx, MIR_T_I64, (MIR_disp_t)(offset + offsetof(NativeArgument, value)), input, 0, 1);
                two(&gen, MIR_MOV, gen.registers[i], value);
            }
        }
    }
    gen.labels[NATIVE_FALLBACK] = MIR_new_label(ctx);
    for (size_t i = 0; i < lowered->count; ++i) {
        LoweredInstruction instruction = lowered->data[i];
        if (instruction.op == LOWER_LABEL) {
            gen.labels[instruction.a] = MIR_new_label(ctx);
        }
    }
    for (size_t i = 0; i < lowered->count; ++i) {
        generate_instruction(&gen, lowered->data[i]);
    }
    append(&gen, gen.labels[NATIVE_FALLBACK]);
    one(&gen, MIR_RET, immediate(&gen, 0));
    MIR_finish_func(ctx);
    MIR_finish_module(ctx);
    MIR_load_module(ctx, module);
    MIR_link(ctx, MIR_set_gen_interface, NULL);
    void *address = MIR_gen(ctx, item);
    NativeCode code;
    _Static_assert(sizeof code == sizeof address, "MIR code address must fit a function pointer");
    memcpy(&code, &address, sizeof code);
    return code;
}

bool jit_available(void)
{
    long size = sysconf(_SC_PAGESIZE);
    void *memory = size > 0 ? map_code((size_t)size, NULL) : NULL;
    if (!memory) {
        return false;
    }
    bool available = !protect_code(memory, (size_t)size, PROT_WRITE_EXEC, NULL) &&
                     !protect_code(memory, (size_t)size, PROT_READ_EXEC, NULL);
    unmap_code(memory, (size_t)size, NULL);
    return available;
}

NativeCode jit_function(Jit *jit, const Program *program, const Function *fn, Profiler *profile)
{
    if ((fn->result != TYPE_INT && fn->result != TYPE_BOOL && fn->result != TYPE_VEC2 && fn->result != TYPE_FLOAT) ||
        fn->may_await || fn->implicit_result) {
        return NULL;
    }
    size_t old_capacity = jit->capacity;
    if (!reserve(&jit->entries, &jit->capacity, (size_t)fn->index + 1, sizeof *jit->entries)) {
        return NULL;
    }
    if (old_capacity != jit->capacity) {
        memset(jit->entries + old_capacity, 0, (jit->capacity - old_capacity) * sizeof *jit->entries);
    }
    JitEntry *entry = &jit->entries[fn->index];
    if (!entry->examined) {
        entry->examined = true;
        NativeFunction lowered;
        if (native_function(program, fn, &lowered)) {
            uint64_t start, end;
            bool timed = profile && runtime_clock_now(&start);
            if (!jit->context) {
                MIR_context_t ctx = MIR_init2(NULL, &code_allocator);
                MIR_gen_init(ctx);
                MIR_gen_set_optimize_level(ctx, 2);
                jit->context = ctx;
            }
            entry->code = generate(jit->context, fn, &lowered);
            free(lowered.data);
            if (profile && entry->code) {
                ++profile->jit_compiled;
                if (timed && runtime_clock_now(&end) && end >= start) {
                    profile->jit_compile_ns += end - start;
                }
            }
        } else if (profile) {
            ++profile->jit_unsupported;
        }
    }
    return entry->code;
}

void jit_destroy(Jit *jit)
{
    if (jit->context) {
        MIR_gen_finish(jit->context);
        MIR_finish(jit->context);
    }
    free(jit->entries);
}

#else

bool jit_available(void)
{
    return false;
}

NativeCode jit_function(Jit *jit, const Program *program, const Function *fn, Profiler *profile)
{
    (void)jit;
    (void)program;
    (void)fn;
    (void)profile;
    return NULL;
}

void jit_destroy(Jit *jit)
{
    (void)jit;
}

#endif

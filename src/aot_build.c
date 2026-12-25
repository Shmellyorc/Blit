#include "aot.h"
#include "native_function.h"
#include "blit_native_headers.h"

#include <SDL3/SDL_process.h>
#include <monocypher.h>

#include <inttypes.h>
#include <stdlib.h>

static void emit_instruction(FILE *out, LoweredInstruction ins)
{
    static const char *const comparisons[] = {
        [LOWER_BRANCH_EQ] = "==", [LOWER_BRANCH_NE] = "!=", [LOWER_BRANCH_LE] = "<=",
        [LOWER_BRANCH_LT] = "<", [LOWER_BRANCH_GE] = ">=", [LOWER_BRANCH_UGT] = ">",
        [LOWER_BRANCH_UGE] = ">=",
    };
    static const char *const binary[] = {
        [LOWER_MODULO] = "%", [LOWER_AND] = "&", [LOWER_OR] = "|", [LOWER_XOR] = "^",
        [LOWER_EQ] = "==", [LOWER_NE] = "!=", [LOWER_LT] = "<", [LOWER_LE] = "<=",
        [LOWER_GT] = ">", [LOWER_GE] = ">=",
        [LOWER_DADD] = "+", [LOWER_DSUB] = "-", [LOWER_DMUL] = "*", [LOWER_DDIV] = "/",
        [LOWER_DEQ] = "==", [LOWER_DNE] = "!=", [LOWER_DLT] = "<", [LOWER_DLE] = "<=",
        [LOWER_DGT] = ">", [LOWER_DGE] = ">=",
    };
    static const char *const checked[] = {
        [LOWER_ADD_CHECKED] = "integer_add", [LOWER_SUB_CHECKED] = "integer_subtract",
        [LOWER_MUL_CHECKED] = "integer_multiply",
    };
    switch (ins.op) {
    case LOWER_LABEL: fprintf(out, "L%u:;\n", ins.a); break;
    case LOWER_CONSTANT:
        fprintf(out, "    r[%u] = signed_word(UINT64_C(%" PRIu64 "));\n", ins.a, (uint64_t)ins.literal);
        break;
    case LOWER_MOVE: fprintf(out, "    r[%u] = r[%u];\n", ins.a, ins.b); break;
    case LOWER_JUMP: fprintf(out, "    goto L%u;\n", ins.a); break;
    case LOWER_RETURN: fprintf(out, "    result->integer = r[%u];\n    return 1;\n", ins.a); break;
    case LOWER_DRETURN: fprintf(out, "    result->x = d[%u];\n    return 1;\n", ins.a); break;
    case LOWER_VRETURN:
        fprintf(out, "    result->x = d[%u];\n    result->y = d[%u];\n    return 1;\n",
                ins.a, ins.a + NATIVE_COMPONENT_OFFSET);
        break;
    case LOWER_DCONSTANT:
        fprintf(out, "    memcpy(&d[%u], &(const uint64_t){UINT64_C(%" PRIu64 ")}, sizeof(double));\n",
                ins.a, (uint64_t)ins.literal);
        break;
    case LOWER_DMOVE: fprintf(out, "    d[%u] = d[%u];\n", ins.a, ins.b); break;
    case LOWER_DNEG: fprintf(out, "    d[%u] = -d[%u];\n", ins.a, ins.b); break;
    case LOWER_DADD: case LOWER_DSUB: case LOWER_DMUL: case LOWER_DDIV:
        fprintf(out, "    d[%u] = d[%u] %s d[%u];\n", ins.a, ins.b, binary[ins.op], ins.c);
        break;
    case LOWER_DEQ: case LOWER_DNE: case LOWER_DLT: case LOWER_DLE: case LOWER_DGT: case LOWER_DGE:
        fprintf(out, "    r[%u] = d[%u] %s d[%u];\n", ins.a, ins.b, binary[ins.op], ins.c);
        break;
    case LOWER_DFINITE:
        fprintf(out, "    if (!isfinite(d[%u])) goto L%u;\n", ins.a, (unsigned)NATIVE_FALLBACK);
        break;
    case LOWER_DNOT_ZERO:
        fprintf(out, "    if (d[%u] == 0.0) goto L%u;\n", ins.a, (unsigned)NATIVE_FALLBACK);
        break;
    case LOWER_ARRAY_LENGTH: fprintf(out, "    r[%u] = (int64_t)args[%u].count;\n", ins.a, ins.b); break;
    case LOWER_ARRAY_ELEMENT:
        fprintf(out, "    r[%u] = args[%u].elements[(size_t)r[%u]];\n", ins.a, ins.b, ins.c);
        break;
    case LOWER_RECORD_READ: case LOWER_RECORD_DREAD:
        fprintf(out, "    memcpy(&%c[%u], args[%u].record + %" PRId64 ", sizeof(%c[%u]));\n",
                ins.op == LOWER_RECORD_READ ? 'r' : 'd', ins.a, ins.b, ins.literal,
                ins.op == LOWER_RECORD_READ ? 'r' : 'd', ins.a);
        break;
    case LOWER_RECORD_WRITE: case LOWER_RECORD_DWRITE:
        fprintf(out, "    memcpy(args[%u].record + %" PRId64 ", &%c[%u], sizeof(%c[%u]));\n",
                ins.b, ins.literal, ins.op == LOWER_RECORD_WRITE ? 'r' : 'd', ins.a,
                ins.op == LOWER_RECORD_WRITE ? 'r' : 'd', ins.a);
        break;
    case LOWER_BRANCH_EQ: case LOWER_BRANCH_NE: case LOWER_BRANCH_LT: case LOWER_BRANCH_LE:
    case LOWER_BRANCH_GE: case LOWER_BRANCH_UGT: case LOWER_BRANCH_UGE: {
        const char *cast = ins.op == LOWER_BRANCH_UGT || ins.op == LOWER_BRANCH_UGE ? "(uint64_t)" : "";
        fprintf(out, "    if (%sr[%u] %s %sr[%u]) goto L%u;\n", cast, ins.b, comparisons[ins.op],
                cast, ins.c, ins.a);
        break;
    }
    case LOWER_ADD_CHECKED: case LOWER_SUB_CHECKED: case LOWER_MUL_CHECKED:
        fprintf(out, "    if (!%s(r[%u], r[%u], &r[%u])) goto L%u;\n", checked[ins.op], ins.b, ins.c,
                ins.a, (unsigned)NATIVE_FALLBACK);
        break;
    case LOWER_ADD: case LOWER_SUB:
        fprintf(out, "    r[%u] = signed_word((uint64_t)r[%u] %c (uint64_t)r[%u]);\n",
                ins.a, ins.b, ins.op == LOWER_ADD ? '+' : '-', ins.c);
        break;
    case LOWER_AND: case LOWER_OR: case LOWER_XOR:
        fprintf(out, "    r[%u] = signed_word((uint64_t)r[%u] %s (uint64_t)r[%u]);\n",
                ins.a, ins.b, binary[ins.op], ins.c);
        break;
    default: fprintf(out, "    r[%u] = r[%u] %s r[%u];\n", ins.a, ins.b, binary[ins.op], ins.c); break;
    }
}

static const char *emit_c(FILE *out, const Program *program, const FileBytes *image,
                         bool explicit_backend, bool *emitted)
{
    bool *enabled = calloc(program->functions.count, sizeof *enabled);
    if (!enabled) {
        return "out of memory compiling native functions";
    }
    size_t count = 0;
    bool defaults = false;
    fputs(native_headers, out);
    fputs("\n#include <math.h>\n#include <string.h>\n", out);
    for (size_t i = 0; i < program->functions.count; ++i) {
        const Function *fn = program->functions.data[i];
        defaults |= fn->default_count != 0;
        NativeFunction lowered;
        if (!native_function(program, fn, &lowered)) {
            continue;
        }
        enabled[i] = true;
        ++count;
        fprintf(out, "\nstatic int64_t blit_f%zu(const NativeArgument *args, NativeResult *result)\n{\n"
                     "    int64_t r[%u];\n    double d[%u];\n", i, (unsigned)NATIVE_REGISTER_COUNT,
                2u * NATIVE_REGISTER_COUNT);
        for (uint32_t j = 0; j < fn->parameter_count; ++j) {
            Type type = fn->parameters[j].type;
            if (type == TYPE_VEC2 || type == TYPE_FLOAT) {
                fprintf(out, "    d[%u] = args[%u].x;\n", j, j);
                if (type == TYPE_VEC2) {
                    fprintf(out, "    d[%u] = args[%u].y;\n", j + NATIVE_COMPONENT_OFFSET, j);
                }
            } else {
                fprintf(out, "    r[%u] = args[%u].value;\n", j, j);
            }
        }
        for (size_t j = 0; j < lowered.count; ++j) {
            emit_instruction(out, lowered.data[j]);
        }
        fprintf(out, "L%u:\n    return 0;\n}\n", (unsigned)NATIVE_FALLBACK);
        free(lowered.data);
    }
    // Explicit AOT packages can use the same bytecode fallback even when
    // every callable needs a VM default-argument prologue.
    *emitted = count != 0 || (explicit_backend && defaults);
    if (*emitted) {
        fprintf(out, "\nstatic const NativeCode functions[%zu] = {\n", program->functions.count);
        if (!count) fputs("    0,\n", out);
        for (size_t i = 0; i < program->functions.count; ++i) {
            if (enabled[i]) {
                fprintf(out, "    [%zu] = blit_f%zu,\n", i, i);
            }
        }
        uint8_t digest[BLIT_NATIVE_DIGEST_SIZE];
        crypto_blake2b(digest, sizeof digest, image->data, image->count);
        fprintf(out, "};\n\nstatic const NativeModule module = {BLIT_NATIVE_ABI, %zu, {", program->functions.count);
        for (size_t i = 0; i < sizeof digest; ++i) {
            fprintf(out, "0x%02x,", digest[i]);
        }
        fputs("}, functions};\n\nconst NativeModule *blit_native_module(void)\n{\n    return &module;\n}\n", out);
    }
    free(enabled);
    return ferror(out) ? "cannot write generated C" : NULL;
}

static SDL_Process *start_compiler(const char *const args[], bool automatic)
{
    if (!automatic) {
        return SDL_CreateProcess(args, false);
    }
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_Process *process = NULL;
    if (SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args) &&
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL) &&
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_NULL) &&
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL)) {
        process = SDL_CreateProcessWithProperties(properties);
    }
    SDL_DestroyProperties(properties);
    return process;
}

const char *aot_build(const Program *program, const FileBytes *image, const char *compiler, const char *path,
                      bool automatic, bool *built)
{
    StagedFile source = {0}, module = {0};
    bool emitted = false;
    *built = false;
    const char *error = file_stage(path, &source) || file_stage(path, &module) ? "cannot stage native C output" :
                        emit_c(source.file.stream, program, image, !automatic, &emitted);
    if (!error && emitted && (file_close(&source.file) || file_close(&module.file))) {
        error = "cannot finish writing native C input";
    }
    if (!error && !emitted && !automatic) {
        error = "the program has no functions eligible for generated C";
    }
    if (!error && emitted) {
        const char *args[] = {compiler, "-std=c17", "-O2", "-ffp-contract=off", "-fPIC", "-shared", "-x", "c",
                              source.name, "-o", module.name, NULL};
        SDL_Process *process = start_compiler(args, automatic);
        int status = 0;
        if (!process) {
            error = "cannot start the C compiler";
        } else {
            if (!SDL_WaitProcess(process, true, &status) || status != 0) {
                error = "C compiler failed to produce the native module";
            }
            SDL_DestroyProcess(process);
        }
        if (!error) {
            AotModule check = {0};
            error = aot_open(&check, module.name, program, image);
            aot_close(&check);
        }
        if (error && automatic) {
            error = NULL;
        } else if (!error) {
            if (file_commit_new(&module, path)) {
                error = "cannot deliver the native module";
            } else {
                *built = true;
            }
        }
    }
    file_discard(&module);
    file_discard(&source);
    return error;
}

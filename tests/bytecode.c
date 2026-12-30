#include "program.h"

#include <stdlib.h>
#include <string.h>

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "check failed at %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        diagnostic_print(stderr, &diag); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static void validate_sites(Instruction *instructions, size_t count, uint32_t registers,
                           Span *spans, IterationSite *site, const char *expected_fragment)
{
    Module module = {.source = {.path = "validation.bl", .data = "abc\n", .length = 4}};
    Function fn = {.module = &module, .register_count = registers, .result = TYPE_VOID,
                   .instructions = {instructions, count, count}, .spans = {spans, count, count}};
    if (site) fn.iterations = (IterationSites){site, 1, 1};
    Diagnostic diag = {0};
    BytecodeLimits limits = {.constants = 1, .initializer = true};
    bool ok = bytecode_validate(&fn, limits, &diag);
    if (expected_fragment) {
        REQUIRE(!ok && diag.code && strcmp(diag.code, "BL4001") == 0);
        REQUIRE(strstr(diag.message, expected_fragment));
        REQUIRE(diag.source == &module.source);
    } else {
        REQUIRE(ok && !diag.code);
    }
}

static void validate(Instruction *instructions, size_t count, uint32_t registers,
                     Span *spans, const char *expected_fragment)
{
    validate_sites(instructions, count, registers, spans, NULL, expected_fragment);
}

static void validate_native_methods(void)
{
    Diagnostic diag = {0};
    size_t count;
    const NativeEnum *enums = native_enums(&count);
    const NativeEnum *first[TYPE_BUILTIN_COUNT] = {0};
    for (size_t i = 0; i < count; ++i) {
        Type type = enums[i].type;
        REQUIRE(type < TYPE_BUILTIN_COUNT);
        // Aliases share a type. The first declared group remains canonical.
        if (!first[type]) first[type] = &enums[i];
        REQUIRE(native_method(type, text_from_cstr("name")) == NATIVE_ENUM_NAME);
    }
    for (Type type = 0; type < TYPE_BUILTIN_COUNT; ++type) {
        REQUIRE(native_enum(type) == first[type]);
    }
    REQUIRE(!native_enum(TYPE_REFERENCE));
    REQUIRE(!native_enum(UINT32_MAX));
    REQUIRE(native_method(TYPE_ENUM, text_from_cstr("name")) == NATIVE_ENUM_NAME);
    REQUIRE(native_method(TYPE_STRING, text_from_cstr("equals")) == NATIVE_STRING_EQUALS);
    REQUIRE(native_method(TYPE_VEC2, text_from_cstr("reflect")) == NATIVE_VEC2_REFLECT);
    REQUIRE(native_method(TYPE_VEC2, text_from_cstr("reflec")) == NATIVE_COUNT);
    REQUIRE(native_method(TYPE_VEC2, text_from_cstr("reflects")) == NATIVE_COUNT);
    REQUIRE(native_method(TYPE_VEC2, text_from_cstr("REFLECT")) == NATIVE_COUNT);
}

int main(void)
{
    validate_native_methods();
    Span spans[5] = {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 4}};
    IterationSite site = {.collection = 0, .index = NO_INDEX, .value = 2};
    Instruction loop[] = {
        {.op = OP_CONST, .a = 0},
        {.op = OP_CONST, .a = 1},
        {.op = OP_ITER_BEGIN, .a = 0, .b = 1},
        {.op = OP_ITER_END, .a = 0},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    validate_sites(loop, 5, 3, spans, &site, NULL);
    loop[2].op = OP_ITER_BEGIN_REVERSE;
    loop[1].a = 0;
    validate_sites(loop, 5, 3, spans, &site, "read of an uninitialized register");
    loop[2].b = 2;
    validate_sites(loop, 5, 3, spans, &site, "invalid opcode, operand or source span");
    loop[2].b = 3;
    validate_sites(loop, 5, 3, spans, &site, "invalid opcode, operand or source span");
    loop[2].b = 0;
    validate_sites(loop, 5, 3, spans, &site, NULL);

    Instruction group[] = {
        {.op = OP_NATIVE, .a = 0, .b = NATIVE_TWEEN_SEQUENCE},
        {.op = OP_CONST, .a = 1},
        {.op = OP_GUARD_CHILDREN, .a = 1, .b = 0},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    validate(group, 4, 3, spans, NULL);
    group[2].b = 2;
    validate(group, 4, 3, spans, "read of an uninitialized register");
    group[2].b = 3;
    validate(group, 4, 3, spans, "invalid opcode, operand or source span");

    group[2] = (Instruction){.op = OP_GUARD_INPUT, .a = 1, .b = 0, .c = 0};
    validate(group, 4, 3, spans, "invalid opcode, operand or source span");
    group[2].op = OP_GUARD_SCENE_INPUT;
    validate(group, 4, 3, spans, "invalid opcode, operand or source span");
    group[2] = (Instruction){.op = OP_RELEASE_INPUT, .a = 1, .b = 0, .c = 2};
    validate(group, 4, 3, spans, "read of an uninitialized register");
    group[2].a = 3;
    validate(group, 4, 3, spans, "invalid opcode, operand or source span");

    Instruction join[] = {
        {.op = OP_CONST, .a = 0, .b = 0},
        {.op = OP_JUMP_TRUE, .a = 0, .b = 3},
        {.op = OP_CONST, .a = 1, .b = 0},
        {.op = OP_MOVE, .a = 2, .b = 1},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    validate(join, 5, 3, spans, "instruction 3: read of an uninitialized register");
    join[0].a = join[1].a = 1;
    validate(join, 5, 3, spans, NULL);
    join[1].b = 5;
    validate(join, 5, 3, spans, "instruction 1: invalid opcode, operand or source span");
    join[1].b = 3;
    spans[2] = (Span){4, 9};
    validate(join, 5, 3, spans, "instruction 2: invalid opcode, operand or source span");
    spans[2] = (Span){2, 3};
    join[4].op = UINT8_MAX;
    validate(join, 5, 3, spans, "instruction 4: invalid opcode, operand or source span");
    join[4] = (Instruction){.op = OP_CONST, .a = 1, .b = 0};
    validate(join, 5, 3, spans, "instruction 4: control can fall off the end");
    join[4].b = 1;
    validate(join, 5, 3, spans, "instruction 4: invalid opcode, operand or source span");

    Instruction table[] = {
        {.op = OP_CONST, .a = 0, .b = 0},
        {.op = OP_SWITCH, .a = 0, .b = 0, .c = 1},
        {.op = OP_JUMP, .a = 4},
        {.op = OP_JUMP, .a = 4},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    validate(table, 5, 2, spans, NULL);
    table[1].c = SWITCH_TABLE_LIMIT + 1;
    validate(table, 5, 2, spans, "instruction 1: invalid opcode, operand or source span");
    table[1].c = 1;
    table[1].a = 1;
    validate(table, 5, 2, spans, "instruction 1: read of an uninitialized register");
    table[1].a = 0;
    table[2].op = OP_RETURN;
    validate(table, 5, 2, spans, "instruction 1: invalid opcode, operand or source span");

    Instruction native[] = {
        {.op = OP_NATIVE, .a = 0, .b = NATIVE_COUNT - 1},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    validate(native, 2, 1, spans, NULL);
    native[0].b = NATIVE_COUNT;
    validate(native, 2, 1, spans, "instruction 0: invalid opcode, operand or source span");
    native[0].b = UINT32_MAX;
    validate(native, 2, 1, spans, "instruction 0: invalid opcode, operand or source span");

    Instruction defaults[] = {
        {.op = OP_JUMP_BOUND, .a = 0, .b = 3},
        {.op = OP_CONST, .a = 1, .b = 0},
        {.op = OP_BIND_DEFAULT, .a = 0, .b = 1},
        {.op = OP_END_DEFAULTS},
        {.op = OP_RETURN, .a = 0},
    };
    Module module = {.source = {.path = "defaults.bl", .data = "abc\n", .length = 4}};
    Function fn = {.module = &module, .parameter_count = 1, .default_count = 1,
                   .register_count = 2, .result = TYPE_INT,
                   .instructions = {defaults, 5, 5}, .spans = {spans, 5, 5}};
    Diagnostic diag = {0};
    BytecodeLimits limits = {.constants = 1};
    REQUIRE(bytecode_validate(&fn, limits, &diag) && fn.body_ip == 4);
    defaults[0].b = 4;
    REQUIRE(!bytecode_validate(&fn, limits, &diag) && strstr(diag.message, "invalid default parameter binding"));
    defaults[0].b = 3;
    defaults[3] = (Instruction){.op = OP_MOVE, .a = 0, .b = 0};
    diag = (Diagnostic){0};
    REQUIRE(!bytecode_validate(&fn, limits, &diag) && strstr(diag.message, "missing end of default parameters"));
    CallSite call = {0};
    Instruction discard[] = {
        {.op = OP_NATIVE, .a = 0, .b = NATIVE_BINARY_ENCODE},
        {.op = OP_CALL, .a = 1, .b = 0, .operation = CALL_DISCARD_RESULT},
        {.op = OP_RETURN, .a = NO_INDEX},
    };
    fn = (Function){.module = &module, .register_count = 2, .result = TYPE_VOID,
                    .instructions = {discard, 3, 3}, .spans = {spans, 3, 3}, .calls = {&call, 1, 1}};
    for (int i = 0; i < 2; ++i) {
        discard[1].op = i ? OP_AWAIT_CALL : OP_CALL;
        discard[1].operation = CALL_DISCARD_RESULT;
        discard[2].a = NO_INDEX;
        diag = (Diagnostic){0};
        REQUIRE(bytecode_validate(&fn, limits, &diag));
        discard[2].a = 1;
        REQUIRE(!bytecode_validate(&fn, limits, &diag) && strstr(diag.message, "uninitialized register"));
        diag = (Diagnostic){0};
        discard[1].operation = 2;
        REQUIRE(!bytecode_validate(&fn, limits, &diag) && strstr(diag.message, "invalid opcode"));
    }
    size_t library_count;
    const NativeLibrary *libraries = native_libraries(&library_count);
    for (size_t i = 0; i < library_count; ++i) {
        for (size_t j = 0;; ++j) {
            NativeLibraryFunction item = native_library_function_at(&libraries[i], j);
            if (item.id == NATIVE_COUNT) break;
            REQUIRE(native_function_library(item.id) == &libraries[i]);
            REQUIRE(native_library_function(&libraries[i], item.name) == item.id);
        }
    }
    REQUIRE(!native_function_library(NATIVE_COUNT));
    return 0;
}

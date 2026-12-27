#include "program.h"
#include "paths.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

enum { FUNCTION_LIMIT = 65536, MODULE_LIMIT = 16384, TABLE_LIMIT = 1048576 };

typedef struct {
    uint32_t functions, globals, constants, types;
} IndexOffset;

static void offset_parameters(ParameterInfo *parameters, size_t count, uint32_t offset)
{
    for (size_t i = 0; i < count; ++i) {
        parameters[i].type = types_offset(parameters[i].type, offset);
    }
}

static void offset_instruction(Instruction *ins, IndexOffset offset)
{
    switch ((Opcode)ins->op) {
    case OP_CONST: ins->b += offset.constants; break;
    case OP_SWITCH:
        if (ins->c) {
            ins->b += offset.constants;
        }
        break;
    case OP_FUNCTION: case OP_CLOSURE: ins->b += offset.functions; break;
    case OP_GET_GLOBAL: ins->b += offset.globals; break;
    case OP_INIT_GLOBAL: case OP_SET_GLOBAL: ins->a += offset.globals; break;
    case OP_BIND: ins->c = types_offset(ins->c, offset.types); break;
    case OP_ENUM_METHOD: ins->b = types_offset(ins->b, offset.types); break;
    default: break;
    }
}

static void offset_function(Function *fn, IndexOffset offset)
{
    fn->index += offset.functions;
    fn->result = types_offset(fn->result, offset.types);
    offset_parameters(fn->parameters, fn->parameter_count, offset.types);
    for (size_t i = 0; i < fn->instructions.count; ++i) {
        offset_instruction(&fn->instructions.data[i], offset);
    }
    for (size_t i = 0; i < fn->captures.count; ++i) {
        CaptureInfo *capture = &fn->captures.data[i];
        capture->type = types_offset(capture->type, offset.types);
    }
    for (size_t i = 0; i < fn->debug_locals.count; ++i) {
        DebugLocal *local = &fn->debug_locals.data[i];
        local->type = types_offset(local->type, offset.types);
    }
    for (size_t i = 0; i < fn->signals.count; ++i) {
        SignalInfo *signal = &fn->signals.data[i];
        offset_parameters((ParameterInfo *)signal->parameters, signal->count, offset.types);
    }
    for (size_t i = 0; i < fn->writes.count; ++i) {
        WritePath *write = &fn->writes.data[i];
        if (write->target == WRITE_GLOBAL) {
            write->slot += offset.globals;
        }
    }
    for (size_t i = 0; i < fn->arrays.count; ++i) {
        ArraySite *array = &fn->arrays.data[i];
        array->element = types_offset(array->element, offset.types);
    }
    for (size_t i = 0; i < fn->dictionaries.count; ++i) {
        DictSite *dict = &fn->dictionaries.data[i];
        dict->type = types_offset(dict->type, offset.types);
        for (uint32_t j = 0; j < dict->count; ++j) {
            dict->fields[j].type = types_offset(dict->fields[j].type, offset.types);
        }
    }
}

static void offset_pack(Program *stage, const Program *source, IndexOffset offset, int64_t id)
{
    for (size_t i = 0; i < source->order.count; ++i) {
        Module *module = source->order.data[i];
        module->pack = id;
        module->initializer += offset.functions;
        if (module->shared_enter) module->shared_enter += offset.functions;
        if (module->shared_exit) module->shared_exit += offset.functions;
        module->global_first += offset.globals;
        module->order_index += stage->borrowed_order;
    }
    for (size_t i = offset.types; i < stage->types.count; ++i) {
        CompoundType *type = &stage->types.data[i];
        type->key = types_offset(type->key, offset.types);
        type->element = types_offset(type->element, offset.types);
        for (size_t j = 0; type->shape && j < type->shape->count; ++j) {
            RecordField *field = &type->shape->fields[j];
            field->type = types_offset(field->type, offset.types);
        }
        for (size_t j = 0; type->shape && j < type->shape->method_count; ++j) {
            type->shape->methods[j].function += offset.functions;
        }
        if (type->shape) {
            if (type->shape->enter_callback) type->shape->enter_callback += offset.functions;
            if (type->shape->exit_callback) type->shape->exit_callback += offset.functions;
        }
    }
    for (size_t i = offset.constants; i < stage->constants.count; ++i) {
        Value *value = &stage->constants.data[i];
        if (value->kind == VALUE_ENUM) {
            value->as.enumeration.type = types_offset(value->as.enumeration.type, offset.types);
        }
    }
    for (size_t i = 0; i < source->globals.count; ++i) {
        Symbol *symbol = source->globals.data[i];
        symbol->global += offset.globals;
        symbol->type = types_offset(symbol->type, offset.types);
        if (symbol->function != NO_INDEX) {
            symbol->function += offset.functions;
        }
    }
    for (size_t i = 0; i < source->functions.count; ++i) {
        offset_function(source->functions.data[i], offset);
    }
}

static bool join_table(void *table, size_t *count, size_t *capacity, const void *base, size_t prefix,
                       const void *pack, size_t suffix, size_t width)
{
    if (!prefix && !suffix) {
        return true;
    }
    if (!reserve(table, capacity, prefix + suffix, width)) {
        return false;
    }
    void *data;
    memcpy(&data, table, sizeof data);
    if (prefix) {
        memcpy(data, base, prefix * width);
    }
    if (suffix) {
        memcpy((char *)data + prefix * width, pack, suffix * width);
    }
    *count = prefix + suffix;
    return true;
}

#define JOIN(stage, base, pack, field) \
    join_table(&(stage)->field.data, &(stage)->field.count, &(stage)->field.capacity, \
               (base)->field.data, (base)->field.count, (pack)->field.data, (pack)->field.count, \
               sizeof *(stage)->field.data)

static bool namespace_sources(Program *pack, const char *root, int64_t id)
{
    char directory[56];
    snprintf(directory, sizeof directory, ".blit/xpacks/%" PRId64, id);
    char *prefix = path_combine(root, text_from_cstr(directory));
    if (!prefix) {
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < pack->order.count; ++i) {
        Module *module = pack->order.data[i];
        char *path = path_combine(prefix, module->image_path);
        if (!path) {
            ok = false;
            break;
        }
        free((char *)module->source.path);
        module->source.path = path;
    }
    free(prefix);
    return ok;
}

bool program_link_pack(Program *stage, const Program *base, const Types *live, Program *pack,
                       int64_t id, Diagnostic *diag)
{
    if (base->order.count + pack->order.count > MODULE_LIMIT ||
        base->functions.count + pack->functions.count > FUNCTION_LIMIT ||
        base->globals.count + pack->globals.count > TABLE_LIMIT ||
        base->constants.count + pack->constants.count > TABLE_LIMIT ||
        live->count + pack->types.count > TABLE_LIMIT) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "XPack would exceed the loaded program limits");
        return false;
    }
    *stage = (Program){
        .root = base->root, .borrowed_root = true, .entry = base->entry, .from_image = base->from_image,
        .startup_count = base->startup_count, .debug_info = base->debug_info, .modules = base->modules,
        .borrowed_modules = base->modules, .borrowed_order = base->order.count,
        .borrowed_functions = base->functions.count, .borrowed_types = live->count,
    };
    for (size_t i = 0; i < LIFECYCLE_COUNT; ++i) {
        stage->lifecycle[i] = base->lifecycle[i];
    }
    if (!JOIN(stage, base, pack, order) || !JOIN(stage, base, pack, functions) ||
        !JOIN(stage, base, pack, globals) || !JOIN(stage, base, pack, constants) ||
        !join_table(&stage->types.data, &stage->types.count, &stage->types.capacity,
                    live->data, live->count, pack->types.data, pack->types.count, sizeof *live->data) ||
        !namespace_sources(pack, base->root, id)) {
        // The added functions still belong to pack until both programs can be merged.
        stage->functions.count = stage->borrowed_functions;
        diagnostic_set(diag, NULL, (Span){0}, "BL0001", "cannot allocate relocated XPack program");
        return false;
    }
    IndexOffset offset = {(uint32_t)base->functions.count, (uint32_t)base->globals.count,
                          (uint32_t)base->constants.count, (uint32_t)live->count};
    offset_pack(stage, pack, offset, id);
    pack->order.data[0]->next = base->modules;
    stage->modules = pack->modules;
    arena_absorb(&stage->arena, &pack->arena);
    arena_absorb(&stage->types.arena, &pack->types.arena);
    pack->modules = base->modules;
    pack->borrowed_modules = base->modules;
    pack->borrowed_functions = pack->functions.count;
    program_destroy(pack);
    return true;
}

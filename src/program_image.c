#include "program_image.h"
#include "archive.h"
#include "binary.h"
#include "paths.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

int program_image_read_file(const char *path, FileBytes *image)
{
    FileStream input;
    int error = file_open(path, FILE_MODE_READ, &input);
    if (!error) {
        error = file_read(&input, BLIT_IMAGE_LIMIT, true, image);
        int closed = file_close(&input);
        if (!error) {
            error = closed;
        }
    }
    return error;
}

enum {
    IMAGE_VERSION = 4,
    RECEIVER_IMAGE_VERSION = 5,
    DEFAULT_IMAGE_VERSION = 6,
    SCENE_DATA_IMAGE_VERSION = 7,
    VERSION_3_IMAGE_VERSION = 3,
    VERSION_3_NATIVE_COUNT = 739,
    VERSION_3_OPCODE_COUNT = 48,
    VERSION_3_BUILTIN_TYPE_COUNT = 100,
    VERSION_4_INITIAL_OPCODE_COUNT = 50,
    TABLE_LIMIT = 1048576,
    MODULE_LIMIT = 16384,
    TEXT_LIMIT = 16 * 1024 * 1024,
    IMAGE_DEBUG = 1,
    IMAGE_STRING_ADDITION = 2,
};

static const uint8_t image_magic[] = {'B', 'L', 'I', 'T', 'B', 'C', '\r', '\n'};

typedef struct {
    Program *program;
    const FileBytes *input;
    FileBytes output;
    size_t cursor;
    const char *error;
    uint32_t native_count;
    uint32_t opcode_count;
    uint32_t type_count;
    bool version_3;
    bool receiver_methods;
    bool parameter_defaults;
} ImageCodec;

typedef struct {
    size_t *data;
    size_t count;
    size_t capacity;
} Offsets;

static bool fail(ImageCodec *codec, const char *message)
{
    if (!codec->error) {
        codec->error = message;
    }
    return false;
}

static bool put(ImageCodec *codec, const void *data, size_t size)
{
    if (codec->error) {
        return false;
    }
    if (size > BLIT_IMAGE_LIMIT - codec->output.count ||
        !reserve(&codec->output.data, &codec->output.capacity, codec->output.count + size, 1)) {
        return fail(codec, "compiled image exceeds its output limit or available memory");
    }
    if (size) {
        memcpy(codec->output.data + codec->output.count, data, size);
    }
    codec->output.count += size;
    return true;
}

static bool get(ImageCodec *codec, void *data, size_t size)
{
    if (codec->error || size > codec->input->count - codec->cursor) {
        return fail(codec, "compiled image is truncated");
    }
    if (size) {
        memcpy(data, codec->input->data + codec->cursor, size);
    }
    codec->cursor += size;
    return true;
}

static uint64_t word(ImageCodec *codec, unsigned width, uint64_t value)
{
    uint8_t bytes[8];
    if (codec->input) {
        return get(codec, bytes, width) ? binary_load_word(bytes, width, true) : 0;
    }
    binary_store_word(bytes, width, true, value);
    put(codec, bytes, width);
    return value;
}

static uint32_t u32(ImageCodec *codec, uint32_t value)
{
    return (uint32_t)word(codec, 4, value);
}

static Type type_id(ImageCodec *codec, Type value)
{
    Type stored = u32(codec, value);
    if (codec->type_count != TYPE_BUILTIN_COUNT) {
        Type base = type_base(stored);
        if (base == codec->type_count && stored != base) {
            return types_rebase(stored, TYPE_REFERENCE);
        }
        if (base >= codec->type_count) {
            fail(codec, "type identifier is unavailable in this compiled image version");
            return TYPE_INFER;
        }
    }
    return stored;
}

static bool flag(ImageCodec *codec, bool value)
{
    uint64_t stored = word(codec, 1, value);
    if (stored > 1) {
        fail(codec, "invalid boolean in compiled image");
    }
    return stored != 0;
}

static size_t count(ImageCodec *codec, size_t value, size_t limit)
{
    uint32_t saved = codec->input ? u32(codec, 0) : value <= limit ? u32(codec, (uint32_t)value) : UINT32_MAX;
    if (saved > limit) {
        fail(codec, "compiled image table exceeds its size limit");
        return 0;
    }
    return saved;
}

static void *allocate(ImageCodec *codec, Arena *arena, size_t entries, size_t width, size_t min_wire)
{
    if (!entries || codec->error) {
        return NULL;
    }
    if (entries > SIZE_MAX / width || entries > (codec->input->count - codec->cursor) / min_wire) {
        fail(codec, "compiled image table cannot fit in its payload");
        return NULL;
    }
    void *data = arena ? arena_alloc(arena, entries * width) : calloc(entries, width);
    if (!data) {
        fail(codec, "cannot allocate compiled image table");
    }
    return data;
}

static Text text(ImageCodec *codec, Text value, size_t limit, Arena *arena)
{
    size_t length = count(codec, value.length, limit);
    if (!codec->input) {
        put(codec, value.data, length);
        return value;
    }
    if (codec->error) {
        return (Text){0};
    }
    if (length > codec->input->count - codec->cursor) {
        fail(codec, "compiled image string is truncated");
        return (Text){0};
    }
    char *buffer = arena_alloc(arena, length + 1);
    if (!buffer) {
        fail(codec, "cannot allocate compiled image string");
        return (Text){0};
    }
    get(codec, buffer, length);
    buffer[length] = '\0';
    return (Text){buffer, length};
}

static Text name_text(ImageCodec *codec, Text value, Arena *arena)
{
    Text name = text(codec, value, ARCHIVE_NAME_LIMIT, arena);
    if ((name.length && (!name.data || memchr(name.data, 0, name.length))) || codec->error) {
        fail(codec, "compiled image contains an invalid name");
        return (Text){0};
    }
    return name;
}

static Span span(ImageCodec *codec, Span value, size_t source_length)
{
    uint64_t start = word(codec, 8, value.start);
    uint64_t end = word(codec, 8, value.end);
    if (start > end || end > source_length) {
        fail(codec, "invalid compiled source span");
        return (Span){0};
    }
    return (Span){(size_t)start, (size_t)end};
}

static double real(ImageCodec *codec, double value)
{
    _Static_assert(sizeof(double) == 8, "program image requires binary64 storage");
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    bits = word(codec, 8, bits);
    memcpy(&value, &bits, sizeof value);
    if (!isfinite(value)) {
        fail(codec, "compiled image contains a non-finite value");
    }
    return value;
}

static int64_t integer(ImageCodec *codec, int64_t value)
{
    uint64_t bits = word(codec, 8, (uint64_t)value);
    return bits <= (uint64_t)INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits);
}

static bool add_span(Offsets *offsets, Span location)
{
    return VECTOR_PUSH(offsets, location.start) && VECTOR_PUSH(offsets, location.end);
}

static int compare_offset(const void *left, const void *right)
{
    size_t a = *(const size_t *)left, b = *(const size_t *)right;
    return (a > b) - (a < b);
}

static bool function_offsets(const Function *fn, Offsets *offsets, bool debug)
{
    bool ok = add_span(offsets, fn->span);
    for (size_t i = 0; i < fn->spans.count && ok; ++i) {
        ok = add_span(offsets, fn->spans.data[i]);
    }
    for (uint32_t i = 0; i < fn->parameter_count && ok; ++i) {
        ok = add_span(offsets, fn->parameters[i].span);
    }
    for (size_t i = 0; i < fn->calls.count && ok; ++i) {
        const CallSite *site = &fn->calls.data[i];
        for (uint32_t j = 0; j < site->count && ok; ++j) {
            ok = add_span(offsets, site->arguments[j].span);
        }
    }
    for (size_t i = 0; i < fn->signals.count && ok; ++i) {
        const SignalInfo *signal = &fn->signals.data[i];
        for (uint32_t j = 0; j < signal->count && ok; ++j) {
            ok = add_span(offsets, signal->parameters[j].span);
        }
    }
    for (size_t i = 0; i < fn->captures.count && ok; ++i) {
        ok = add_span(offsets, fn->captures.data[i].declaration);
    }
    if (debug) {
        for (size_t i = 0; i < fn->debug_locals.count && ok; ++i) {
            ok = add_span(offsets, fn->debug_locals.data[i].declaration);
        }
    }
    return ok;
}

static bool write_positions(ImageCodec *codec, const Module *module)
{
    const Program *program = codec->program;
    const Source *source = &module->source;
    Offsets offsets = {0};
    bool ok = add_span(&offsets, (Span){0, source->length});
    for (size_t i = 0; ok && i < program->functions.count; ++i) {
        const Function *fn = program->functions.data[i];
        if (fn->module == module) {
            ok = function_offsets(fn, &offsets, program->debug_info);
        }
    }
    for (size_t i = 0; ok && i < module->global_count; ++i) {
        ok = add_span(&offsets, program->globals.data[module->global_first + i]->span);
    }
    if (!ok) {
        free(offsets.data);
        return fail(codec, "cannot build the compiled source map");
    }
    qsort(offsets.data, offsets.count, sizeof *offsets.data, compare_offset);
    size_t unique = 0;
    for (size_t i = 0; i < offsets.count; ++i) {
        if (!unique || offsets.data[i] != offsets.data[unique - 1]) {
            offsets.data[unique++] = offsets.data[i];
        }
    }
    count(codec, unique, TABLE_LIMIT);
    size_t cursor = 0;
    SourcePosition position = {1, 1, 1};
    for (size_t i = 0; !codec->error && i < unique; ++i) {
        size_t offset = offsets.data[i];
        if (offset > source->length) {
            fail(codec, "invalid offset in source map");
            break;
        }
        position = source->data ? source_scan_to(source, &cursor, offset, position) : source_position(source, offset);
        word(codec, 8, offset);
        word(codec, 8, position.line);
        word(codec, 8, position.column);
        word(codec, 8, position.utf16_column);
    }
    free(offsets.data);
    return !codec->error;
}

static bool read_positions(ImageCodec *codec, Source *source)
{
    size_t entries = count(codec, 0, TABLE_LIMIT);
    SourcePoint *points = allocate(codec, &codec->program->arena, entries, sizeof *points, 32);
    if (!entries || !points) {
        return fail(codec, "compiled source map is missing");
    }
    for (size_t i = 0; i < entries && !codec->error; ++i) {
        uint64_t offset = word(codec, 8, 0);
        uint64_t line = word(codec, 8, 0);
        uint64_t column = word(codec, 8, 0);
        uint64_t utf16 = word(codec, 8, 0);
        if (offset > source->length || (i ? offset <= points[i - 1].offset : offset != 0) ||
            !line || !column || !utf16 || line > offset + 1 || column > offset + 1 || utf16 > offset + 1 ||
            (i && (line < points[i - 1].position.line ||
                   (line == points[i - 1].position.line &&
                    (column < points[i - 1].position.column || utf16 < points[i - 1].position.utf16_column))))) {
            return fail(codec, "invalid coordinates in compiled source map");
        }
        points[i] = (SourcePoint){(size_t)offset, {(size_t)line, (size_t)column, (size_t)utf16}};
    }
    if (codec->error || points[entries - 1].offset != source->length) {
        return fail(codec, "compiled source map ends before the source boundary");
    }
    source->positions = points;
    source->position_count = entries;
    return true;
}

static bool module_image(ImageCodec *codec, Module *module, size_t index)
{
    Program *program = codec->program;
    Text logical = {0};
    if (!codec->input) {
        if (!path_contains(program->root, module->source.path)) {
            return fail(codec, "cannot compile a source outside the project root");
        }
        const char *suffix = module->source.path + strlen(program->root);
        logical = text_from_cstr(*suffix == '/' ? suffix + 1 : suffix);
    }
    logical = name_text(codec, logical, &program->arena);
    if (!archive_path_valid(logical) || logical.length < 4 ||
        memcmp(logical.data + logical.length - 3, ".bl", 3) != 0) {
        return fail(codec, "compiled module must have a project-relative .bl path");
    }
    if (codec->input) {
        char *path = NULL;
        const char *error = path_project(program->root, logical, &path);
        if (error) {
            return fail(codec, error);
        }
        module->source.path = path;
        module->image_path = logical;
    }
    uint64_t size = word(codec, 8, module->source.length);
    if (size > BLIT_IMAGE_LIMIT) {
        return fail(codec, "compiled source exceeds its size limit");
    }
    module->source.length = (size_t)size;
    bool ok = codec->input ? read_positions(codec, &module->source) : write_positions(codec, module);
    if (!ok) {
        return false;
    }
    module->initializer = u32(codec, module->initializer);
    module->global_first = u32(codec, module->global_first);
    module->global_count = u32(codec, module->global_count);
    size_t imports = 0;
    if (!codec->input) {
        for (const Import *import = module->imports; import; import = import->next) {
            ++imports;
        }
    }
    imports = count(codec, imports, MODULE_LIMIT);
    Import *iterator = module->imports;
    Import **tail = &module->imports;
    for (size_t i = 0; i < imports && !codec->error; ++i) {
        Import imported = codec->input ? (Import){0} : *iterator;
        imported.alias = name_text(codec, imported.alias, &program->arena);
        uint32_t dependency = u32(codec, imported.module ? (uint32_t)imported.module->order_index : NO_INDEX);
        Text library = name_text(codec, imported.library ? imported.library->name : (Text){0}, &program->arena);
        if (!imported.alias.length || (dependency != NO_INDEX && (dependency >= index || library.length)) ||
            (dependency == NO_INDEX && !library.length)) {
            return fail(codec, "invalid compiled import or dependency order");
        }
        if (codec->input) {
            if (dependency != NO_INDEX) {
                imported.module = program->order.data[dependency];
            } else {
                imported.library = native_library(library);
                if (!imported.library) {
                    return fail(codec, "game requires a native library missing from this player");
                }
            }
            Import *cell = arena_alloc(&program->arena, sizeof *cell);
            if (!cell) {
                return fail(codec, "cannot allocate compiled import");
            }
            *cell = imported;
            *tail = cell;
            tail = &cell->next;
        } else {
            iterator = iterator->next;
        }
    }
    return !codec->error;
}

static bool type_image(ImageCodec *codec, CompoundType *type)
{
    Arena *arena = &codec->program->types.arena;
    type->kind = u32(codec, type->kind);
    if (type->kind == codec->type_count) {
        type->kind = TYPE_REFERENCE;
    }
    Text name = name_text(codec, type->name ? text_from_cstr(type->name) : (Text){0}, arena);
    type->name = name.data;
    type->key = type_id(codec, type->key);
    type->element = type_id(codec, type->element);
    bool shaped = flag(codec, type->shape != NULL);
    if (!name.length || (type->kind != TYPE_ARRAY && type->kind != TYPE_DICT &&
                         type->kind != TYPE_ENUM && type->kind != TYPE_REFERENCE) ||
        (shaped && type->kind != TYPE_DICT)) {
        return fail(codec, "invalid compiled type definition");
    }
    if (type->kind == TYPE_REFERENCE) {
        type->reference.qualifier = name_text(codec, type->reference.qualifier, arena);
        type->reference.name = name_text(codec, type->reference.name, arena);
        type->reference.span = span(codec, type->reference.span, BLIT_IMAGE_LIMIT);
    }
    if (shaped || type->kind == TYPE_ENUM) {
        uint32_t module = u32(codec, type->module ? (uint32_t)type->module->order_index : NO_INDEX);
        if (module >= codec->program->order.count) {
            return fail(codec, "compiled nominal type has an invalid module");
        }
        type->module = codec->program->order.data[module];
    }
    if (type->kind == TYPE_ENUM) {
        type->member_count = count(codec, type->member_count, TABLE_LIMIT);
        if (codec->input) {
            type->members = allocate(codec, arena, type->member_count, sizeof *type->members, 12);
        }
        for (size_t i = 0; i < type->member_count && !codec->error; ++i) {
            EnumMember *member = &type->members[i];
            member->name = name_text(codec, member->name, arena);
            member->value = integer(codec, member->value);
            if (!member->name.length) {
                return fail(codec, "compiled enum member is unnamed");
            }
        }
    }
    if (shaped) {
        size_t fields = count(codec, type->shape ? type->shape->count : 0, TABLE_LIMIT);
        if (codec->input) {
            type->shape = arena_alloc(arena, sizeof *type->shape);
            if (!type->shape) {
                return fail(codec, "cannot allocate compiled record layout");
            }
            type->shape->fields = allocate(codec, arena, fields, sizeof *type->shape->fields, 8);
            type->shape->count = fields;
        }
        for (size_t i = 0; i < fields && !codec->error; ++i) {
            RecordField *field = &type->shape->fields[i];
            field->name = name_text(codec, field->name, arena);
            field->type = type_id(codec, field->type);
            if (!field->name.length) {
                return fail(codec, "compiled record field is unnamed");
            }
        }
        if (codec->receiver_methods) {
            RecordShape *shape = type->shape;
            shape->method_count = count(codec, shape->method_count, TABLE_LIMIT);
            if (codec->input) {
                shape->methods = allocate(codec, arena, shape->method_count, sizeof *shape->methods, 9);
            }
            for (size_t i = 0; i < shape->method_count && !codec->error; ++i) {
                RecordMethod *method = &shape->methods[i];
                method->name = name_text(codec, method->name, arena);
                method->function = u32(codec, method->function);
                method->exported = flag(codec, method->exported);
                if (!method->name.length ||
                    (i && record_method_name_order(shape->methods[i - 1].name, method->name) >= 0)) {
                    return fail(codec, "invalid compiled receiver method name or order");
                }
            }
        }
    }
    return !codec->error;
}

static bool constant_image(ImageCodec *codec, Value *value)
{
    value->kind = (ValueKind)u32(codec, (uint32_t)value->kind);
    switch (value->kind) {
    case VALUE_NIL:
        break;
    case VALUE_BOOL:
        value->as.boolean = flag(codec, value->as.boolean);
        break;
    case VALUE_STRING:
        value->as.string = text(codec, value->as.string, TEXT_LIMIT, &codec->program->arena);
        break;
    case VALUE_BYTE:
        value->as.byte = (uint8_t)word(codec, 1, value->as.byte);
        break;
    case VALUE_SHORT:
        value->as.short_int = (uint16_t)word(codec, 2, value->as.short_int);
        break;
    case VALUE_INT:
        value->as.integer = integer(codec, value->as.integer);
        break;
    case VALUE_FLOAT:
        value->as.decimal = real(codec, value->as.decimal);
        break;
    case VALUE_ENUM:
        value->as.enumeration.type = type_id(codec, value->as.enumeration.type);
        value->as.enumeration.integer = integer(codec, value->as.enumeration.integer);
        break;
    case VALUE_COLOR:
        value->as.color = u32(codec, value->as.color);
        break;
    case VALUE_VEC2:
        value->as.vec2.x = real(codec, value->as.vec2.x);
        value->as.vec2.y = real(codec, value->as.vec2.y);
        break;
    case VALUE_RECT:
        value->as.rect.x = real(codec, value->as.rect.x);
        value->as.rect.y = real(codec, value->as.rect.y);
        value->as.rect.width = real(codec, value->as.rect.width);
        value->as.rect.height = real(codec, value->as.rect.height);
        break;
    case VALUE_NINEPATCH: {
        if (codec->type_count <= TYPE_NINEPATCH) {
            return fail(codec, "ninepatch constant is unavailable in this compiled image version");
        }
        NinepatchValue *patch = &value->as.ninepatch;
        for (size_t i = 0; i < 4; ++i) {
            patch->source[i] = (uint16_t)word(codec, 2, patch->source[i]);
            patch->borders[i] = (uint16_t)word(codec, 2, patch->borders[i]);
        }
        patch->mode = (uint8_t)word(codec, 1, patch->mode);
        patch->edges = (uint8_t)word(codec, 1, patch->edges);
        patch->center = (uint8_t)word(codec, 1, patch->center);
        if (value_ninepatch(ninepatch_geometry(*patch), value)) {
            return fail(codec, "invalid ninepatch constant");
        }
        break;
    }
    default:
        return fail(codec, "constant cannot be stored in a portable compiled image");
    }
    return !codec->error;
}

static bool symbol_image(ImageCodec *codec, Symbol *symbol, size_t index)
{
    Program *program = codec->program;
    uint32_t module = u32(codec, symbol->module ? (uint32_t)symbol->module->order_index : NO_INDEX);
    if (module >= program->order.count) {
        return fail(codec, "compiled global has an invalid module");
    }
    Module *owner = program->order.data[module];
    if (index < owner->global_first || index - owner->global_first >= owner->global_count) {
        return fail(codec, "compiled global lies outside its module's slots");
    }
    symbol->module = owner;
    symbol->global = (uint32_t)index;
    symbol->name = name_text(codec, symbol->name, &program->arena);
    symbol->span = span(codec, symbol->span, owner->source.length);
    symbol->type = type_id(codec, symbol->type);
    symbol->constant = flag(codec, symbol->constant);
    symbol->exported = flag(codec, symbol->exported);
    symbol->function = u32(codec, symbol->function);
    if (codec->input) {
        if (!symbol->name.length || module_symbol(owner, symbol->name)) {
            return fail(codec, "compiled module contains an unnamed or duplicate global");
        }
        symbol->next = owner->symbols;
        owner->symbols = symbol;
    }
    return !codec->error;
}

static bool vector(ImageCodec *codec, void *field, size_t *length, size_t *capacity,
                   size_t width, size_t minimum)
{
    size_t entries = count(codec, *length, TABLE_LIMIT);
    if (codec->input) {
        void *data = allocate(codec, NULL, entries, width, minimum);
        memcpy(field, &data, sizeof data);
        *length = entries;
        *capacity = entries;
    }
    return !codec->error;
}

#define IMAGE_VECTOR(codec, values, minimum) \
    vector((codec), &(values).data, &(values).count, &(values).capacity, sizeof *(values).data, (minimum))

static bool parameters(ImageCodec *codec, ParameterInfo *parameters, size_t entries, size_t length)
{
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < entries && !codec->error; ++i) {
        ParameterInfo *parameter = &parameters[i];
        parameter->name = name_text(codec, parameter->name, arena);
        parameter->type = type_id(codec, parameter->type);
        parameter->span = span(codec, parameter->span, length);
        if (!parameter->name.length) {
            return fail(codec, "compiled parameter is unnamed");
        }
    }
    return !codec->error;
}

static bool changed_render_signature(NativeId id)
{
    switch (id) {
    case NATIVE_CANVAS_CREATE:
    case NATIVE_CANVAS_SET_FILTER:
    case NATIVE_DRAW_BLIT:
    case NATIVE_BLIT_PUSH_MASK:
    case NATIVE_BLIT_REPEAT:
    case NATIVE_BLIT_PATCH:
    case NATIVE_BLIT_NINEPATCH:
    case NATIVE_BLIT_WAVE:
    case NATIVE_BLIT_DISTORT:
    case NATIVE_BLIT_DISPLACE:
    case NATIVE_BLIT_MODE7:
    case NATIVE_BLIT_QUAD:
    case NATIVE_BLIT_PERSPECTIVE:
    case NATIVE_BLIT_MESH:
    case NATIVE_BLIT_PIXELATE:
        return true;
    default:
        return false;
    }
}

static bool instruction_image(ImageCodec *codec, Function *fn, size_t length)
{
    if (!IMAGE_VECTOR(codec, fn->instructions, 30)) {
        return false;
    }
    if (codec->input) {
        fn->spans.data = allocate(codec, NULL, fn->instructions.count, sizeof *fn->spans.data, 30);
        fn->spans.count = fn->spans.capacity = fn->instructions.count;
    }
    for (size_t i = 0; i < fn->instructions.count && !codec->error; ++i) {
        Instruction *instruction = &fn->instructions.data[i];
        // The extra identifier is only a format boundary. Execute the
        // ordinary indexed guard and preserve the marker on re-encoding.
        uint8_t op = (uint8_t)word(codec, 1, instruction->scene_input ? OP_GUARD_SCENE_INPUT : instruction->op);
        if (codec->input) {
            instruction->scene_input = op == OP_GUARD_SCENE_INPUT;
            instruction->op = instruction->scene_input ? OP_GUARD_INPUT : op;
        }
        instruction->operation = (uint8_t)word(codec, 1, instruction->operation);
        instruction->a = u32(codec, instruction->a);
        instruction->b = instruction->op == OP_ENUM_METHOD ? type_id(codec, instruction->b) : u32(codec, instruction->b);
        instruction->c = instruction->op == OP_BIND ? type_id(codec, instruction->c) : u32(codec, instruction->c);
        fn->spans.data[i] = span(codec, fn->spans.data[i], length);
        if (codec->input && (op >= codec->opcode_count ||
            (instruction->op == OP_NATIVE && instruction->b >= codec->native_count) ||
            (instruction->op == OP_ENUM_METHOD && instruction->c >= codec->native_count))) {
            return fail(codec, "instruction or native identifier is unavailable in this compiled image version");
        }
        if (codec->input && codec->type_count <= TYPE_CANVAS_RESOLUTION &&
            instruction->op == OP_NATIVE && changed_render_signature((NativeId)instruction->b)) {
            return fail(codec, "compiled image uses earlier rendering signatures; rebuild with this SDK");
        }
        if (codec->version_3 && instruction->op == OP_NATIVE) {
            static const struct { uint32_t previous, current; } native_aliases[] = {
                {NATIVE_WINDOW_CREATE, NATIVE_V3_WINDOW_CREATE},
                {NATIVE_WINDOW_SET_VIEWPORT, NATIVE_V3_WINDOW_SET_VIEWPORT},
            };
            for (size_t alias = 0; alias < sizeof native_aliases / sizeof *native_aliases; ++alias) {
                if (instruction->b == native_aliases[alias].previous) {
                    instruction->b = native_aliases[alias].current;
                    break;
                }
            }
        }
    }
    return !codec->error;
}

static bool call_image(ImageCodec *codec, Function *fn, size_t length)
{
    if (!IMAGE_VECTOR(codec, fn->calls, 4)) {
        return false;
    }
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < fn->calls.count && !codec->error; ++i) {
        CallSite *call = &fn->calls.data[i];
        call->count = (uint32_t)count(codec, call->count, TABLE_LIMIT);
        if (codec->input) {
            call->arguments = allocate(codec, arena, call->count, sizeof *call->arguments, 24);
        }
        for (uint32_t j = 0; j < call->count && !codec->error; ++j) {
            CallArgument *argument = &call->arguments[j];
            argument->name = name_text(codec, argument->name, arena);
            argument->span = span(codec, argument->span, length);
            argument->reg = u32(codec, argument->reg);
        }
    }
    return !codec->error;
}

static bool collection_image(ImageCodec *codec, Function *fn)
{
    if (!IMAGE_VECTOR(codec, fn->ranges, 17)) {
        return false;
    }
    for (size_t i = 0; i < fn->ranges.count && !codec->error; ++i) {
        RangeSite *range = &fn->ranges.data[i];
        range->index = u32(codec, range->index);
        range->first = u32(codec, range->first);
        range->stop = u32(codec, range->stop);
        range->step = u32(codec, range->step);
        range->reverse = flag(codec, range->reverse);
    }
    if (!IMAGE_VECTOR(codec, fn->arrays, 8)) {
        return false;
    }
    for (size_t i = 0; i < fn->arrays.count && !codec->error; ++i) {
        ArraySite *array = &fn->arrays.data[i];
        array->element = type_id(codec, array->element);
        array->count = u32(codec, array->count);
    }
    if (!IMAGE_VECTOR(codec, fn->dictionaries, 8)) {
        return false;
    }
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < fn->dictionaries.count && !codec->error; ++i) {
        DictSite *dict = &fn->dictionaries.data[i];
        dict->type = type_id(codec, dict->type);
        dict->count = (uint32_t)count(codec, dict->count, TABLE_LIMIT);
        if (codec->input) {
            dict->fields = allocate(codec, arena, dict->count, sizeof *dict->fields, 8);
        }
        for (uint32_t j = 0; j < dict->count && !codec->error; ++j) {
            DictFieldInfo *field = &dict->fields[j];
            field->name = name_text(codec, field->name, arena);
            field->type = type_id(codec, field->type);
        }
    }
    if (!IMAGE_VECTOR(codec, fn->iterations, 12)) {
        return false;
    }
    for (size_t i = 0; i < fn->iterations.count && !codec->error; ++i) {
        IterationSite *site = &fn->iterations.data[i];
        site->collection = u32(codec, site->collection);
        site->index = u32(codec, site->index);
        site->value = u32(codec, site->value);
    }
    return !codec->error;
}

static bool capture_image(ImageCodec *codec, Function *fn, size_t length)
{
    if (!IMAGE_VECTOR(codec, fn->captures, 30)) {
        return false;
    }
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < fn->captures.count && !codec->error; ++i) {
        CaptureInfo *capture = &fn->captures.data[i];
        capture->name = name_text(codec, capture->name, arena);
        capture->type = type_id(codec, capture->type);
        capture->index = u32(codec, capture->index);
        capture->enclosing_capture = flag(codec, capture->enclosing_capture);
        capture->constant = flag(codec, capture->constant);
        capture->declaration = span(codec, capture->declaration, length);
    }
    return !codec->error;
}

static bool signal_image(ImageCodec *codec, Function *fn, size_t length)
{
    if (!IMAGE_VECTOR(codec, fn->signals, 8)) {
        return false;
    }
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < fn->signals.count && !codec->error; ++i) {
        SignalInfo *signal = &fn->signals.data[i];
        signal->name = name_text(codec, signal->name, arena);
        signal->count = (uint32_t)count(codec, signal->count, TABLE_LIMIT);
        ParameterInfo *values = codec->input ? allocate(codec, arena, signal->count, sizeof *values, 24) :
                                (ParameterInfo *)signal->parameters;
        if (codec->input) {
            signal->parameters = values;
        }
        parameters(codec, values, signal->count, length);
    }
    return !codec->error;
}

static bool assignment_image(ImageCodec *codec, Function *fn)
{
    if (!IMAGE_VECTOR(codec, fn->writes, 13)) {
        return false;
    }
    Arena *arena = &codec->program->arena;
    for (size_t i = 0; i < fn->writes.count && !codec->error; ++i) {
        WritePath *write = &fn->writes.data[i];
        write->count = (uint32_t)count(codec, write->count, TABLE_LIMIT);
        write->slot = u32(codec, write->slot);
        write->target = (WriteTarget)u32(codec, (uint32_t)write->target);
        write->constant = flag(codec, write->constant);
        if (codec->input) {
            write->steps = allocate(codec, arena, write->count, sizeof *write->steps, 9);
        }
        for (uint32_t j = 0; j < write->count && !codec->error; ++j) {
            WriteStep *step = &write->steps[j];
            step->receiver = u32(codec, step->receiver);
            step->key = u32(codec, step->key);
            step->offset = flag(codec, step->offset);
        }
    }
    return !codec->error;
}

static bool debug_image(ImageCodec *codec, Function *fn, size_t length)
{
    if (!codec->program->debug_info) {
        return true;
    }
    if (!IMAGE_VECTOR(codec, fn->debug_locals, 36)) {
        return false;
    }
    for (size_t i = 0; i < fn->debug_locals.count && !codec->error; ++i) {
        DebugLocal *local = &fn->debug_locals.data[i];
        local->name = name_text(codec, local->name, &codec->program->arena);
        local->declaration = span(codec, local->declaration, length);
        local->type = type_id(codec, local->type);
        local->slot = u32(codec, local->slot);
        local->first = u32(codec, local->first);
        local->past_last = u32(codec, local->past_last);
    }
    return !codec->error;
}

static bool function_image(ImageCodec *codec, Function *fn, size_t index)
{
    Program *program = codec->program;
    uint32_t module = u32(codec, fn->module ? (uint32_t)fn->module->order_index : NO_INDEX);
    uint32_t parent = u32(codec, fn->lexical_parent ? fn->lexical_parent->index : NO_INDEX);
    if (module >= program->order.count || (parent != NO_INDEX && parent >= index)) {
        return fail(codec, "compiled function has an invalid enclosing module or function");
    }
    fn->module = program->order.data[module];
    fn->lexical_parent = parent == NO_INDEX ? NULL : program->functions.data[parent];
    fn->name = name_text(codec, fn->name, &program->arena);
    size_t length = fn->module->source.length;
    fn->span = span(codec, fn->span, length);
    fn->index = (uint32_t)index;
    fn->register_count = u32(codec, fn->register_count);
    fn->scope_depth = u32(codec, fn->scope_depth);
    fn->result = type_id(codec, fn->result);
    fn->implicit_result = flag(codec, fn->implicit_result);
    fn->local_name = flag(codec, fn->local_name);
    fn->may_await = flag(codec, fn->may_await);
    fn->parameter_count = (uint32_t)count(codec, fn->parameter_count, TABLE_LIMIT);
    if (codec->parameter_defaults) {
        fn->default_count = (uint32_t)count(codec, fn->default_count, fn->parameter_count);
    }
    if (codec->input) {
        fn->parameters = allocate(codec, &program->arena, fn->parameter_count, sizeof *fn->parameters, 24);
        fn->compiled = true;
    }
    return parameters(codec, fn->parameters, fn->parameter_count, length) &&
           instruction_image(codec, fn, length) && call_image(codec, fn, length) &&
           collection_image(codec, fn) && capture_image(codec, fn, length) &&
           signal_image(codec, fn, length) && assignment_image(codec, fn) && debug_image(codec, fn, length);
}

static bool validate_types(ImageCodec *codec)
{
    Types *types = &codec->program->types;
    Types prior = {.data = types->data};
    for (size_t i = 0; i < types->count; ++i) {
        CompoundType *type = &types->data[i];
        if (type->kind == TYPE_REFERENCE) {
            type->unresolved = true;
        } else if (!type->shape && (type->kind == TYPE_ARRAY || type->kind == TYPE_DICT)) {
            // Structural types are interned after their arguments. This also excludes cycles.
            if (!types_known(&prior, type->key) || !types_known(&prior, type->element) ||
                type->key == TYPE_VOID || type->element == TYPE_VOID) {
                return fail(codec, "compiled collection type refers to an invalid type");
            }
            type->unresolved = !types_valid(&prior, type->key) || !types_valid(&prior, type->element);
        }
        ++prior.count;
    }
    for (size_t i = 0; i < types->count; ++i) {
        const CompoundType *type = &types->data[i];
        const RecordShape *shape = type->shape;
        for (size_t j = 0; shape && j < shape->count; ++j) {
            Type field = shape->fields[j].type;
            if (!types_valid(types, field) || field == TYPE_VOID) {
                return fail(codec, "compiled record field refers to an invalid type");
            }
            if (record_method(shape, shape->fields[j].name)) {
                return fail(codec, "compiled receiver method conflicts with a record field");
            }
        }
        for (size_t j = 0; shape && j < shape->method_count; ++j) {
            const RecordMethod *method = &shape->methods[j];
            const Functions *functions = &codec->program->functions;
            const Function *fn = method->function < functions->count ? functions->data[method->function] : NULL;
            if (!fn || fn->module != type->module || fn->parameter_count <= fn->default_count || fn->lexical_parent ||
                fn->captures.count || types_shape(types, fn->parameters[0].type) != shape) {
                return fail(codec, "compiled receiver method refers to an invalid function");
            }
        }
    }
    types_finalize_records(types, 0);
    return true;
}

static bool validate_program(ImageCodec *codec, bool xpack, Diagnostic *diag)
{
    Program *program = codec->program;
    if (!validate_types(codec)) {
        return false;
    }
    size_t next_global = 0;
    for (size_t i = 0; i < program->order.count; ++i) {
        const Module *module = program->order.data[i];
        if (module->initializer >= program->functions.count ||
            module->global_first != next_global || module->global_count > program->globals.count - next_global) {
            return fail(codec, "invalid compiled module initializer or global slots");
        }
        const Function *initializer = program->functions.data[module->initializer];
        if (initializer->module != module || initializer->parameter_count || initializer->lexical_parent ||
            initializer->captures.count || initializer->result != TYPE_VOID) {
            return fail(codec, "invalid compiled module initializer signature");
        }
        next_global += module->global_count;
    }
    if (next_global != program->globals.count) {
        return fail(codec, "compiled global slots do not cover the declared globals");
    }
    for (size_t i = 0; i < program->globals.count; ++i) {
        const Symbol *symbol = program->globals.data[i];
        if (symbol->type == TYPE_VOID || !types_valid(&program->types, symbol->type) ||
            (symbol->function != NO_INDEX &&
             (symbol->type != TYPE_FN || symbol->function >= program->functions.count ||
              program->functions.data[symbol->function]->module != symbol->module ||
              program->functions.data[symbol->function]->captures.count))) {
            return fail(codec, "compiled global refers to an invalid type or function");
        }
    }
    for (size_t i = 0; i < program->constants.count; ++i) {
        Value value = program->constants.data[i];
        if (value.kind == VALUE_ENUM) {
            Type type = value.as.enumeration.type;
            int64_t number = value.as.enumeration.integer;
            const NativeEnum *native = native_enum(type);
            if (native ? number < 0 || (uint64_t)number >= native->count || !native->names[number].length :
                         !types_enum_member_name(&program->types, type, number).length) {
                return fail(codec, "compiled enum constant has an invalid type or member");
            }
        }
    }
    for (size_t i = 0; i < program->functions.count; ++i) {
        Function *fn = program->functions.data[i];
        size_t registers = (size_t)fn->register_count;
        size_t words = registers ? (registers + 63) / 64 : 1;
        if (registers > 65536 || fn->scope_depth > 1024 || fn->result == TYPE_INFER ||
            !types_valid(&program->types, fn->result) ||
            fn->instructions.count > (BLIT_IMAGE_LIMIT / 2 / sizeof(uint64_t)) / words ||
            (fn->lexical_parent && fn->lexical_parent->module != fn->module)) {
            return fail(codec, "compiled function metadata exceeds runtime validation limits");
        }
        for (uint32_t j = 0; j < fn->parameter_count; ++j) {
            Type type = fn->parameters[j].type;
            if (type == TYPE_VOID || !types_valid(&program->types, type)) {
                return fail(codec, "compiled parameter has an invalid type");
            }
        }
        for (size_t j = 0; j < fn->captures.count; ++j) {
            const CaptureInfo *capture = &fn->captures.data[j];
            if (!fn->lexical_parent ||
                capture->index >= (capture->enclosing_capture ? fn->lexical_parent->captures.count :
                                   fn->lexical_parent->register_count) ||
                capture->type == TYPE_VOID || !types_valid(&program->types, capture->type)) {
                return fail(codec, "compiled closure capture has an invalid type or register");
            }
        }
        for (size_t j = 0; j < fn->debug_locals.count; ++j) {
            const DebugLocal *local = &fn->debug_locals.data[j];
            if (local->slot >= fn->register_count || local->first >= fn->instructions.count ||
                local->past_last < local->first ||
                (local->past_last != NO_INDEX && local->past_last > fn->instructions.count) ||
                local->type == TYPE_VOID || !types_valid(&program->types, local->type)) {
                return fail(codec, "invalid compiled local variable map");
            }
        }
        BytecodeLimits limits = {
            .functions = (uint32_t)program->functions.count,
            .globals = (uint32_t)program->globals.count,
            .constants = (uint32_t)program->constants.count,
            .types = &program->types,
            .function_data = program->functions.data,
            .initializer = fn->module->initializer == i,
        };
        if (!bytecode_validate(fn, limits, diag)) {
            return false;
        }
    }
    return program_prepare_lifecycles(program, diag) && program_entry_callbacks(program, xpack, diag);
}

static bool prepare_modules(ImageCodec *codec)
{
    Program *program = codec->program;
    for (size_t i = 0; i < program->order.count; ++i) {
        Module *module = arena_alloc(&program->arena, sizeof *module);
        if (!module) {
            return fail(codec, "cannot allocate compiled module");
        }
        module->order_index = i;
        module->next = program->modules;
        program->modules = module;
        program->order.data[i] = module;
    }
    for (size_t i = 0; i < program->functions.count; ++i) {
        Function *fn = arena_alloc(&program->arena, sizeof *fn);
        if (!fn) {
            return fail(codec, "cannot allocate compiled function");
        }
        program->functions.data[i] = fn;
    }
    for (size_t i = 0; i < program->globals.count; ++i) {
        Symbol *symbol = arena_alloc(&program->arena, sizeof *symbol);
        if (!symbol) {
            return fail(codec, "cannot allocate compiled global");
        }
        program->globals.data[i] = symbol;
    }
    return true;
}

static uint32_t image_version(const Program *program)
{
    if (program->extended_scene_data) return SCENE_DATA_IMAGE_VERSION;
    for (size_t i = 0; i < program->functions.count; ++i) {
        if (program->functions.data[i]->default_count) return DEFAULT_IMAGE_VERSION;
    }
    for (size_t i = 0; i < program->types.count; ++i) {
        const RecordShape *shape = program->types.data[i].shape;
        if (shape && shape->method_count) return RECEIVER_IMAGE_VERSION;
    }
    return IMAGE_VERSION;
}

static uint32_t image_opcode_count(const Program *program, uint32_t version)
{
    // Keep the previous table size when the program needs no newer opcodes.
    uint32_t count = version >= DEFAULT_IMAGE_VERSION ? OP_ITER_BEGIN_REVERSE : OP_JUMP_BOUND;
    for (size_t i = 0; i < program->functions.count; ++i) {
        const Instructions *instructions = &program->functions.data[i]->instructions;
        for (size_t ip = 0; ip < instructions->count; ++ip) {
            Opcode op = (Opcode)instructions->data[ip].op;
            if (instructions->data[ip].scene_input) return OP_COUNT;
            if (op == OP_GUARD_INPUT || op == OP_RELEASE_INPUT) count = OP_GUARD_SCENE_INPUT;
            if (op == OP_GUARD_CHILDREN && count < OP_GUARD_INPUT) count = OP_GUARD_INPUT;
            if (op == OP_ITER_BEGIN_REVERSE && count < OP_GUARD_CHILDREN) count = OP_GUARD_CHILDREN;
        }
    }
    return count;
}

static bool image_body(ImageCodec *codec)
{
    Program *program = codec->program;
    uint32_t version = u32(codec, codec->input ? 0 : image_version(program));
    // Keep the previous native table for games that never reference the inspection functions.
    uint32_t native_count = u32(codec, program->scene_inspection ? NATIVE_COUNT : NATIVE_SCENE_COUNT);
    uint32_t opcode_count = u32(codec, codec->input ? 0 : image_opcode_count(program, version));
    uint32_t type_count = u32(codec, TYPE_BUILTIN_COUNT);
    uint32_t flags = u32(codec, (program->debug_info ? IMAGE_DEBUG : 0) |
                                (program->string_addition ? IMAGE_STRING_ADDITION : 0));
    bool version_3 = version == VERSION_3_IMAGE_VERSION;
    // Older v4 and v5 images record the sizes of the tables that wrote them.
    // The entries themselves still have to pass native, opcode and type validation.
    static const struct { uint32_t natives, types; } historical_tables[] = {
        {NATIVE_NINEPATCH, TYPE_NINEPATCH},
        {919, 107},
        {922, 109}, {932, 109}, {936, 109},
        {949, 111}, {950, 111}, {952, 111}, {957, 111}, {962, 111}, {964, 111},
        {969, 111}, {970, 111}, {973, 111}, {976, 111}, {978, 111}, {984, 111},
        {987, 111}, {989, 111},
        {992, 113}, {995, 113}, {999, 113}, {1003, 113}, {1004, 113}, {1006, 113},
        {1007, 113}, {1010, 113}, {NATIVE_FONT_CREATE, 113}, {1013, 113}, {1015, 113},
        {1016, 113}, {1017, 113}, {NATIVE_INPUT_MOUSE_CANCELED, 113},
        {NATIVE_SCENE_GET, 113}, {1021, 113}, {NATIVE_SYSTEM_START_INSTANCE, 113},
        {NATIVE_INPUT_DROPPED_FILES, 113}, {NATIVE_STATIC_VEC2_LENGTH, 113}, {1052, 113}, {1053, 113}, {1075, 113},
        {NATIVE_DRAW_TEXT, TYPE_BUILTIN_COUNT},
        {NATIVE_DRAW_ROUNDED_RECT, TYPE_BUILTIN_COUNT},
        {NATIVE_CAMERA_BOUNDS, TYPE_BUILTIN_COUNT},
        {NATIVE_TWEEN_VALUE, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_GLOW, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_LIGHTMAP, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_LIGHT, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_NORMAL, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_SUN, TYPE_BUILTIN_COUNT},
        {NATIVE_TILEMAP_SET_NORMALS, TYPE_BUILTIN_COUNT},
        {NATIVE_TILEMAP_FROM_GID, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_RIPPLE, TYPE_BUILTIN_COUNT},
        {NATIVE_NOISE_TEXTURE, TYPE_BUILTIN_COUNT},
        {NATIVE_PATHFINDING_NEXT_STEP, TYPE_BUILTIN_COUNT},
        {NATIVE_INPUT_CONSUME_PRESS, TYPE_BUILTIN_COUNT},
        {NATIVE_PHYSICS_OVERLAP_POINT, TYPE_BUILTIN_COUNT},
        {NATIVE_PATHFINDING_LINE_CLEAR, TYPE_BUILTIN_COUNT},
        {NATIVE_PATHFINDING_ROUTE, TYPE_BUILTIN_COUNT},
        {NATIVE_BLIT_GRADE, TYPE_BUILTIN_COUNT},
        {NATIVE_IMAGE_WITH_ALPHA, TYPE_BUILTIN_COUNT},
        {NATIVE_TILEMAP_COLLISION_SHAPES, TYPE_BUILTIN_COUNT},
        {NATIVE_TILEMAP_FRAME_TILE, TYPE_BUILTIN_COUNT},
        {NATIVE_NOISE_TEXTURE_WEIGHT, TYPE_BUILTIN_COUNT},
        {NATIVE_TILEMAP_LINE_CLEAR, TYPE_BUILTIN_COUNT},
        {NATIVE_SCENE_COUNT, TYPE_BUILTIN_COUNT},
    };
    bool valid_tables = version_3 ? native_count == VERSION_3_NATIVE_COUNT && type_count == VERSION_3_BUILTIN_TYPE_COUNT :
        native_count == NATIVE_COUNT && type_count == TYPE_BUILTIN_COUNT;
    if (!version_3 && !valid_tables) {
        for (size_t i = 0; i < sizeof historical_tables / sizeof *historical_tables; ++i) {
            if (historical_tables[i].natives == native_count && historical_tables[i].types == type_count) {
                valid_tables = true;
                break;
            }
        }
    }
    bool valid_opcodes = version_3 ? opcode_count == VERSION_3_OPCODE_COUNT :
        opcode_count == OP_COUNT || opcode_count == OP_GUARD_SCENE_INPUT || opcode_count == OP_GUARD_INPUT ||
        opcode_count == OP_GUARD_CHILDREN || (version >= DEFAULT_IMAGE_VERSION ?
        opcode_count == OP_ITER_BEGIN_REVERSE :
        opcode_count == VERSION_4_INITIAL_OPCODE_COUNT || opcode_count == OP_JUMP_BOUND);
    if ((!version_3 && version != IMAGE_VERSION && version != RECEIVER_IMAGE_VERSION &&
         version != DEFAULT_IMAGE_VERSION && version != SCENE_DATA_IMAGE_VERSION) ||
        !valid_tables || !valid_opcodes || flags > (version_3 ? IMAGE_DEBUG : (IMAGE_DEBUG | IMAGE_STRING_ADDITION))) {
        return fail(codec, "compiled image version or VM instruction set does not match this player");
    }
    codec->native_count = native_count;
    program->scene_inspection = native_count > NATIVE_SCENE_COUNT;
    codec->opcode_count = opcode_count;
    codec->type_count = type_count;
    codec->version_3 = version_3;
    codec->receiver_methods = version >= RECEIVER_IMAGE_VERSION;
    codec->parameter_defaults = version >= DEFAULT_IMAGE_VERSION;
    program->extended_scene_data = version == SCENE_DATA_IMAGE_VERSION;
    program->debug_info = (flags & IMAGE_DEBUG) != 0;
    program->string_addition = (flags & IMAGE_STRING_ADDITION) != 0;
    if (!IMAGE_VECTOR(codec, program->order, 60) || program->order.count > MODULE_LIMIT ||
        !IMAGE_VECTOR(codec, program->types, 17) || !IMAGE_VECTOR(codec, program->constants, 4) ||
        !IMAGE_VECTOR(codec, program->functions, 80) || !IMAGE_VECTOR(codec, program->globals, 34)) {
        return fail(codec, "cannot load compiled image table definitions");
    }
    size_t startup = count(codec, program->startup_count, MODULE_LIMIT);
    uint32_t entry = u32(codec, program->entry ? (uint32_t)program->entry->order_index : NO_INDEX);
    if (program->functions.count > 65536 || !startup || startup > program->order.count || entry != startup - 1) {
        return fail(codec, "compiled program has no valid entry point or exceeds its function limit");
    }
    if (codec->input) {
        if (!prepare_modules(codec)) {
            return false;
        }
        program->startup_count = startup;
        program->entry = program->order.data[entry];
        program->from_image = true;
    }
    for (size_t i = 0; i < program->order.count && !codec->error; ++i) {
        module_image(codec, program->order.data[i], i);
    }
    for (size_t i = 0; i < program->types.count && !codec->error; ++i) {
        type_image(codec, &program->types.data[i]);
    }
    for (size_t i = 0; i < program->constants.count && !codec->error; ++i) {
        constant_image(codec, &program->constants.data[i]);
    }
    for (size_t i = 0; i < program->globals.count && !codec->error; ++i) {
        symbol_image(codec, program->globals.data[i], i);
    }
    for (size_t i = 0; i < program->functions.count && !codec->error; ++i) {
        function_image(codec, program->functions.data[i], i);
    }
    return !codec->error;
}

bool program_image_write(Program *program, FileBytes *image, Diagnostic *diag)
{
    ImageCodec codec = {.program = program};
    put(&codec, image_magic, sizeof image_magic);
    if (image_body(&codec)) {
        u32(&codec, (uint32_t)crc32_z(0, codec.output.data, codec.output.count));
    }
    if (codec.error) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "%s", codec.error);
        free(codec.output.data);
        return false;
    }
    *image = codec.output;
    return true;
}

bool program_image_read(Program *program, const FileBytes *image, const char *root, bool xpack, Diagnostic *diag)
{
    if (!image->data || image->count < sizeof image_magic + 4 || image->count > BLIT_IMAGE_LIMIT ||
        memcmp(image->data, image_magic, sizeof image_magic) != 0) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "not a supported Blit compiled program image");
        return false;
    }
    size_t length = image->count - 4;
    uint32_t expected = (uint32_t)binary_load_word(image->data + length, 4, true);
    if ((uint32_t)crc32_z(0, image->data, length) != expected) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "compiled program checksum mismatch");
        return false;
    }
    program->root = path_real(root, true);
    if (!program->root) {
        diagnostic_set(diag, NULL, (Span){0}, "BL3001", "cannot resolve compiled program root");
        return false;
    }
    FileBytes payload = *image;
    payload.count = length;
    ImageCodec codec = {.program = program, .input = &payload, .cursor = sizeof image_magic};
    bool ok = image_body(&codec);
    if (ok && codec.cursor != length) {
        ok = fail(&codec, "trailing data in compiled program image");
    }
    if (ok) {
        ok = validate_program(&codec, xpack, diag);
    }
    if (!ok && codec.error) {
        diagnostic_set(diag, NULL, (Span){0}, "BL4002", "%s", codec.error);
    }
    return ok;
}

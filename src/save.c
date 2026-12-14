#include "save.h"
#include "binary.h"
#include "game_value.h"
#include "paths.h"
#include "platform.h"
#include "physics.h"
#include "string_value.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t magic[] = {'B', 'L', 'I', 'T', 'S', 'A', 'V', 'E'};
enum { SAVE_VERSION = 1, SAVE_TYPE_DEPTH = 64, SAVE_NODES = 262144,
       SAVE_ENTRIES = 1048576, SAVE_DICT_ENTRIES = 4096 };

typedef enum {
    FIELD_ANY = 1, FIELD_NIL, FIELD_BOOL, FIELD_STRING, FIELD_NUMBER, FIELD_BYTE, FIELD_SHORT,
    FIELD_INT, FIELD_FLOAT, FIELD_VEC2, FIELD_RECT, FIELD_COLOR, FIELD_ARRAY, FIELD_DICT,
    FIELD_TYPED_ARRAY, FIELD_TYPED_DICT, FIELD_RECORD, FIELD_ENUM, FIELD_FILE_MODE,
    FIELD_PLATFORM_ID, FIELD_ARCHITECTURE_ID, FIELD_PHYSICS_BODY_KIND, FIELD_PHYSICS_JOINT_KIND,
} FieldTag;

typedef enum {
    ITEM_NIL = 1, ITEM_FALSE, ITEM_TRUE, ITEM_STRING, ITEM_BYTE, ITEM_SHORT, ITEM_INT, ITEM_FLOAT,
    ITEM_VEC2, ITEM_RECT, ITEM_COLOR, ITEM_ENUM, ITEM_BORROW, ITEM_OWNED,
} ItemTag;

static const Type plain_types[] = {
    [FIELD_ANY] = TYPE_ANY, [FIELD_NIL] = TYPE_NIL, [FIELD_BOOL] = TYPE_BOOL,
    [FIELD_STRING] = TYPE_STRING, [FIELD_NUMBER] = TYPE_NUMBER, [FIELD_BYTE] = TYPE_BYTE,
    [FIELD_SHORT] = TYPE_SHORT, [FIELD_INT] = TYPE_INT, [FIELD_FLOAT] = TYPE_FLOAT,
    [FIELD_VEC2] = TYPE_VEC2, [FIELD_RECT] = TYPE_RECT, [FIELD_COLOR] = TYPE_COLOR,
    [FIELD_ARRAY] = TYPE_ARRAY, [FIELD_DICT] = TYPE_DICT, [FIELD_FILE_MODE] = TYPE_FILE_MODE,
    [FIELD_PLATFORM_ID] = TYPE_PLATFORM_ID, [FIELD_ARCHITECTURE_ID] = TYPE_ARCHITECTURE_ID,
    [FIELD_PHYSICS_BODY_KIND] = TYPE_PHYSICS_BODY_KIND,
    [FIELD_PHYSICS_JOINT_KIND] = TYPE_PHYSICS_JOINT_KIND,
};

typedef struct {
    Value value;
    size_t count;
    Type type;
} SavedNode;

typedef struct {
    SavedNode *data;
    size_t count;
    size_t capacity;
} SavedNodes;

typedef struct {
    ObjectHandle handle;
    uint32_t id;
} HandleId;

typedef struct {
    const Program *program;
    Heap *heap;
    FileBytes output;
    const char *error;
    SavedNodes nodes;
    HandleId *ids;
} SaveWriter;

typedef struct {
    Value value;
    Type type;
    size_t count;
    size_t start;
    size_t end;
    bool owned;
} LoadedNode;

typedef struct {
    const Program *program;
    Heap *heap;
    const uint8_t *source;
    size_t offset;
    size_t limit;
    const char *error;
    LoadedNode *nodes;
    uint32_t count;
    uint64_t frame;
    AllocationSite site;
} SaveReader;

static Text module_identifier(const Program *program, const Module *module)
{
    const char *path = module->source.path;
    if (!path_contains(program->root, path)) {
        return (Text){0};
    }
    path += strlen(program->root);
    return text_from_cstr(*path == '/' ? path + 1 : path);
}

static bool save_error(SaveWriter *writer, const char *message)
{
    writer->error = message;
    return false;
}

static bool write_bytes(SaveWriter *writer, const uint8_t *bytes, size_t size)
{
    FileBytes *output = &writer->output;
    if (size > SAVE_SIZE_LIMIT - output->count) {
        return save_error(writer, "native save size limit exceeded");
    }
    if (size) {
        if (!reserve(&output->data, &output->capacity, output->count + size, 1)) {
            return save_error(writer, "out of memory encoding native save");
        }
        memcpy(output->data + output->count, bytes, size);
        output->count += size;
    }
    return true;
}

static bool write_word(SaveWriter *writer, unsigned size, uint64_t word)
{
    uint8_t bytes[8];
    binary_store_word(bytes, size, true, word);
    return write_bytes(writer, bytes, size);
}

static bool write_text(SaveWriter *writer, Text text)
{
    if (text.length > SAVE_SIZE_LIMIT) {
        return save_error(writer, "native save string size limit exceeded");
    }
    return write_word(writer, 4, text.length) && write_bytes(writer, (const uint8_t *)text.data, text.length);
}

static bool write_double(SaveWriter *writer, double number)
{
    if (!isfinite(number)) {
        return save_error(writer, "cannot encode a nonfinite save number");
    }
    uint64_t bits;
    memcpy(&bits, &number, sizeof bits);
    return write_word(writer, 8, bits);
}

static bool write_nominal(SaveWriter *writer, Type type)
{
    for (const Module *module = writer->program->modules; module; module = module->next) {
        for (const Symbol *symbol = module->symbols; symbol; symbol = symbol->next) {
            if (symbol->global == NO_INDEX && symbol->type == type) {
                Text module_name = module_identifier(writer->program, module);
                return module_name.length ? write_text(writer, module_name) && write_text(writer, symbol->name) :
                                            save_error(writer, "save type is outside the project root");
            }
        }
    }
    return save_error(writer, "cannot identify the save type in this project");
}

static bool write_type(SaveWriter *writer, Type type, unsigned depth)
{
    if (depth == SAVE_TYPE_DEPTH) {
        return save_error(writer, "native save type nesting limit exceeded");
    }
    if (type == TYPE_INFER) {
        type = TYPE_ANY;
    }
    for (size_t i = 1; i < sizeof plain_types / sizeof *plain_types; ++i) {
        if (plain_types[i] == type) {
            return write_word(writer, 1, i);
        }
    }
    const Types *types = &writer->heap->types;
    Type base = type_base(type);
    if (base == TYPE_ENUM || types_shape(types, type)) {
        return write_word(writer, 1, base == TYPE_ENUM ? FIELD_ENUM : FIELD_RECORD) && write_nominal(writer, type);
    }
    if (base == TYPE_ARRAY || base == TYPE_DICT) {
        return write_word(writer, 1, base == TYPE_ARRAY ? FIELD_TYPED_ARRAY : FIELD_TYPED_DICT) &&
               (base == TYPE_ARRAY || write_type(writer, types_key(types, type), depth + 1)) &&
               write_type(writer, types_element(types, type), depth + 1);
    }
    return save_error(writer, "resource or function type cannot be encoded in a native save");
}

static int compare_handle(const void *left, const void *right)
{
    uint32_t a = ((const HandleId *)left)->handle.index;
    uint32_t b = ((const HandleId *)right)->handle.index;
    return (a > b) - (a < b);
}

static bool save_add_node(SaveWriter *writer, Value value, size_t *remaining)
{
    if (value.kind != VALUE_ARRAY && value.kind != VALUE_DICT) {
        return save_error(writer, "resource or function cannot be encoded in a native save");
    }
    if (writer->nodes.count == SAVE_NODES) {
        return save_error(writer, "native save collection limit exceeded");
    }
    SavedNode node = {.value = value};
    HeapStatus status = heap_value_type(writer->heap, value, &node.type);
    if (status == HEAP_OK) {
        status = heap_count(writer->heap, value, &node.count);
    }
    if (status != HEAP_OK) {
        return save_error(writer, heap_status_message(status));
    }
    if (node.count > *remaining || (value.kind == VALUE_DICT && node.count > SAVE_DICT_ENTRIES)) {
        return save_error(writer, "native save collection entry limit exceeded");
    }
    *remaining -= node.count;
    return VECTOR_PUSH(&writer->nodes, node) || save_error(writer, "out of memory recording save collections");
}

static bool index_save_graph(SaveWriter *writer, Value root)
{
    size_t remaining = SAVE_ENTRIES;
    if (!save_add_node(writer, root, &remaining)) {
        return false;
    }
    for (size_t i = 0; i < writer->nodes.count; ++i) {
        SavedNode node = writer->nodes.data[i];
        for (size_t j = 0; j < node.count; ++j) {
            HeapEntry entry;
            HeapStatus status = heap_entry(writer->heap, node.value, j, &entry);
            if (status != HEAP_OK) {
                return save_error(writer, heap_status_message(status));
            }
            if (entry.owned && !save_add_node(writer, entry.value, &remaining)) {
                return false;
            }
        }
    }
    writer->ids = malloc(writer->nodes.count * sizeof *writer->ids);
    if (!writer->ids) {
        return save_error(writer, "out of memory indexing save collections");
    }
    for (uint32_t i = 0; i < writer->nodes.count; ++i) {
        writer->ids[i] = (HandleId){writer->nodes.data[i].value.as.object.handle, i};
    }
    qsort(writer->ids, writer->nodes.count, sizeof *writer->ids, compare_handle);
    return true;
}

static bool write_reference(SaveWriter *writer, Value value, bool owned)
{
    HandleId lookup = {.handle = value.as.object.handle};
    const HandleId *found = writer->nodes.count ?
        bsearch(&lookup, writer->ids, writer->nodes.count, sizeof *writer->ids, compare_handle) : NULL;
    if (!found || !object_handle_equal(lookup.handle, found->handle)) {
        return save_error(writer, "cannot save a borrowed collection outside the saved ownership tree");
    }
    return write_word(writer, 1, owned ? ITEM_OWNED : ITEM_BORROW) && write_word(writer, 4, found->id);
}

static bool write_value(SaveWriter *writer, Value value, bool owned)
{
    switch (value.kind) {
    case VALUE_NIL: return write_word(writer, 1, ITEM_NIL);
    case VALUE_BOOL: return write_word(writer, 1, value.as.boolean ? ITEM_TRUE : ITEM_FALSE);
    case VALUE_STRING: case VALUE_DYNAMIC_STRING:
        return write_word(writer, 1, ITEM_STRING) && write_text(writer, value_string_text(value));
    case VALUE_BYTE: return write_word(writer, 1, ITEM_BYTE) && write_word(writer, 1, value.as.byte);
    case VALUE_SHORT: return write_word(writer, 1, ITEM_SHORT) && write_word(writer, 2, value.as.short_int);
    case VALUE_INT: return write_word(writer, 1, ITEM_INT) && write_word(writer, 8, (uint64_t)value.as.integer);
    case VALUE_FLOAT: return write_word(writer, 1, ITEM_FLOAT) && write_double(writer, value.as.decimal);
    case VALUE_VEC2:
        return write_word(writer, 1, ITEM_VEC2) && write_double(writer, value.as.vec2.x) &&
               write_double(writer, value.as.vec2.y);
    case VALUE_RECT:
        return write_word(writer, 1, ITEM_RECT) && write_double(writer, value.as.rect.x) &&
               write_double(writer, value.as.rect.y) && write_double(writer, value.as.rect.width) &&
               write_double(writer, value.as.rect.height);
    case VALUE_COLOR: return write_word(writer, 1, ITEM_COLOR) && write_word(writer, 4, value.as.color);
    case VALUE_ENUM:
        return write_word(writer, 1, ITEM_ENUM) && write_type(writer, value.as.enumeration.type, 0) &&
               write_word(writer, 8, (uint64_t)value.as.enumeration.integer);
    case VALUE_ARRAY: case VALUE_DICT: return write_reference(writer, value, owned);
    default: return save_error(writer, "resource or function cannot be encoded in a native save");
    }
}

static bool write_node(SaveWriter *writer, SavedNode node)
{
    size_t start = writer->output.count;
    if (!write_word(writer, 4, 0) || !write_type(writer, node.type, 0) || !write_word(writer, 4, node.count)) {
        return false;
    }
    for (size_t i = 0; i < node.count; ++i) {
        HeapEntry entry;
        HeapStatus status = heap_entry(writer->heap, node.value, i, &entry);
        if (status != HEAP_OK) {
            return save_error(writer, heap_status_message(status));
        }
        if (node.value.kind == VALUE_DICT &&
            (!write_value(writer, entry.key, false) || !write_type(writer, entry.field_type, 0))) {
            return false;
        }
        if (!write_value(writer, entry.value, entry.owned)) {
            return false;
        }
    }
    binary_store_word(writer->output.data + start, 4, true, writer->output.count - start - 4);
    return true;
}

const char *save_encode(const Program *program, Heap *heap, Value root, FileBytes *bytes)
{
    SaveWriter writer = {.program = program, .heap = heap};
    bool indexed = !value_is_managed(root) || index_save_graph(&writer, root);
    if (indexed && write_bytes(&writer, magic, sizeof magic) && write_word(&writer, 4, SAVE_VERSION) &&
        write_word(&writer, 4, writer.nodes.count)) {
        if (!writer.nodes.count) {
            write_value(&writer, root, false);
        }
        for (size_t i = 0; i < writer.nodes.count; ++i) {
            if (!write_node(&writer, writer.nodes.data[i])) {
                break;
            }
        }
    }
    free(writer.nodes.data);
    free(writer.ids);
    if (writer.error) {
        free(writer.output.data);
    } else {
        *bytes = writer.output;
    }
    return writer.error;
}

static bool load_error(SaveReader *reader, const char *message)
{
    reader->error = message;
    return false;
}

static bool load_bytes(SaveReader *reader, size_t size, const uint8_t **result)
{
    if (size > reader->limit - reader->offset) {
        return load_error(reader, "truncated native save");
    }
    *result = reader->source + reader->offset;
    reader->offset += size;
    return true;
}

static bool load_word(SaveReader *reader, unsigned size, uint64_t *result)
{
    const uint8_t *bytes;
    if (!load_bytes(reader, size, &bytes)) {
        return false;
    }
    *result = binary_load_word(bytes, size, true);
    return true;
}

static bool load_text(SaveReader *reader, Text *result)
{
    uint64_t length;
    const uint8_t *bytes;
    if (!load_word(reader, 4, &length) || !load_bytes(reader, (size_t)length, &bytes)) {
        return false;
    }
    const char *text = (const char *)bytes;
    for (size_t i = 0; i < (size_t)length;) {
        size_t width = utf8_width(text + i, (size_t)length - i);
        if (!width) {
            return load_error(reader, "invalid UTF-8 in native save");
        }
        i += width;
    }
    *result = (Text){text, (size_t)length};
    return true;
}

static int64_t decode_signed(uint64_t bits)
{
    return bits <= INT64_MAX ? (int64_t)bits : -1 - (int64_t)(UINT64_MAX - bits);
}

static bool load_double(SaveReader *reader, double *number)
{
    uint64_t bits;
    if (!load_word(reader, 8, &bits)) {
        return false;
    }
    if ((bits & UINT64_C(0x7ff0000000000000)) == UINT64_C(0x7ff0000000000000)) {
        return load_error(reader, "native save contains a nonfinite number");
    }
    memcpy(number, &bits, sizeof bits);
    return true;
}

static Type load_nominal(SaveReader *reader, FieldTag kind)
{
    Text module_name, symbol_name;
    if (!load_text(reader, &module_name) || !load_text(reader, &symbol_name)) {
        return TYPE_INFER;
    }
    for (const Module *module = reader->program->modules; module; module = module->next) {
        if (text_equal(module_identifier(reader->program, module), module_name)) {
            const Symbol *symbol = module_symbol(module, symbol_name);
            if (symbol && symbol->global == NO_INDEX &&
                (kind == FIELD_RECORD ? symbol->record != NULL : type_base(symbol->type) == TYPE_ENUM)) {
                return symbol->type;
            }
            break;
        }
    }
    load_error(reader, "native save refers to an unknown project type");
    return TYPE_INFER;
}

static bool key_type(Type type)
{
    return type == TYPE_ANY || type == TYPE_NIL || type == TYPE_BOOL || type == TYPE_STRING ||
           type_is_number(type) || type == TYPE_FILE_MODE || type == TYPE_PLATFORM_ID ||
           type == TYPE_ARCHITECTURE_ID || type == TYPE_PHYSICS_BODY_KIND || type == TYPE_PHYSICS_JOINT_KIND ||
           type_base(type) == TYPE_ENUM;
}

static Type load_type(SaveReader *reader, unsigned depth)
{
    if (depth == SAVE_TYPE_DEPTH) {
        load_error(reader, "native save type nesting limit exceeded");
        return TYPE_INFER;
    }
    uint64_t tag;
    if (!load_word(reader, 1, &tag)) {
        return TYPE_INFER;
    }
    if (tag < sizeof plain_types / sizeof *plain_types && plain_types[tag]) {
        return plain_types[tag];
    }
    if (tag == FIELD_RECORD || tag == FIELD_ENUM) {
        return load_nominal(reader, (FieldTag)tag);
    }
    if (tag != FIELD_TYPED_ARRAY && tag != FIELD_TYPED_DICT) {
        load_error(reader, "unknown type tag in native save");
        return TYPE_INFER;
    }
    Type key = tag == FIELD_TYPED_DICT ? load_type(reader, depth + 1) : TYPE_ANY;
    if (key == TYPE_INFER) {
        return TYPE_INFER;
    }
    if (!key_type(key)) {
        load_error(reader, "invalid dictionary key type in native save");
        return TYPE_INFER;
    }
    Type element = load_type(reader, depth + 1);
    if (element == TYPE_INFER) {
        return TYPE_INFER;
    }
    Types *types = &reader->heap->types;
    Type type = tag == FIELD_TYPED_ARRAY ? types_array(types, element) : types_dict(types, key, element);
    if (type == TYPE_INFER) {
        load_error(reader, "cannot register collection type from native save");
    }
    return type;
}

static bool enum_member_exists(const Program *program, Type type, int64_t number)
{
    if (type == TYPE_FILE_MODE) {
        return number >= 0 && number < FILE_MODE_COUNT;
    }
    if (type == TYPE_PHYSICS_BODY_KIND) {
        return number >= 0 && number < PHYSICS_BODY_KIND_COUNT;
    }
    if (type == TYPE_PHYSICS_JOINT_KIND) {
        return number >= 0 && number < PHYSICS_JOINT_KIND_COUNT;
    }
    if (type == TYPE_PLATFORM_ID || type == TYPE_ARCHITECTURE_ID) {
        int limit = type == TYPE_PLATFORM_ID ? (int)HOST_PLATFORM_COUNT : (int)HOST_ARCH_COUNT;
        return number >= 0 && number < limit;
    }
    if (type_base(type) != TYPE_ENUM) {
        return false;
    }
    for (const Module *module = program->modules; module; module = module->next) {
        for (const Symbol *symbol = module->symbols; symbol; symbol = symbol->next) {
            if (symbol->global == NO_INDEX && symbol->type == type) {
                for (const EnumMember *member = symbol->members; member; member = member->next) {
                    if (member->value == number) {
                        return true;
                    }
                }
                return false;
            }
        }
    }
    return false;
}

static bool load_reference(SaveReader *reader, uint32_t parent, bool owned, uint32_t *adoption, Value *result)
{
    uint64_t target;
    if (!load_word(reader, 4, &target)) {
        return false;
    }
    if (parent == NO_INDEX || target >= reader->count || (owned && (target <= parent || reader->nodes[target].owned))) {
        return load_error(reader, "invalid ownership or collection reference in native save");
    }
    *result = owned ? reader->nodes[target].value : heap_borrow(reader->nodes[target].value);
    if (owned) {
        *adoption = (uint32_t)target;
    }
    return true;
}

static bool load_value(SaveReader *reader, uint32_t parent, uint32_t *adoption, Value *result)
{
    uint64_t tag, bits;
    if (!load_word(reader, 1, &tag)) {
        return false;
    }
    *adoption = NO_INDEX;
    switch (tag) {
    case ITEM_NIL: *result = (Value){.kind = VALUE_NIL}; return true;
    case ITEM_FALSE: case ITEM_TRUE: *result = value_bool(tag == ITEM_TRUE); return true;
    case ITEM_STRING: {
        Text text;
        if (!load_text(reader, &text)) {
            return false;
        }
        StringBuilder string = {0};
        if (!string_builder_append(&string, text)) {
            return load_error(reader, "out of memory decoding native save string");
        }
        *result = string_builder_finish(&string);
        return true;
    }
    case ITEM_BYTE: case ITEM_SHORT: case ITEM_INT: case ITEM_COLOR: {
        unsigned width = tag == ITEM_BYTE ? 1 : tag == ITEM_SHORT ? 2 : tag == ITEM_COLOR ? 4 : 8;
        if (!load_word(reader, width, &bits)) {
            return false;
        }
        if (tag == ITEM_BYTE) {
            *result = (Value){VALUE_BYTE, {.byte = (uint8_t)bits}};
        } else if (tag == ITEM_SHORT) {
            *result = (Value){VALUE_SHORT, {.short_int = (uint16_t)bits}};
        } else if (tag == ITEM_COLOR) {
            *result = (Value){VALUE_COLOR, {.color = (uint32_t)bits}};
        } else {
            *result = (Value){VALUE_INT, {.integer = decode_signed(bits)}};
        }
        return true;
    }
    case ITEM_FLOAT: {
        double number;
        if (!load_double(reader, &number)) {
            return false;
        }
        *result = (Value){VALUE_FLOAT, {.decimal = number}};
        return true;
    }
    case ITEM_VEC2: case ITEM_RECT: {
        double x, y;
        if (!load_double(reader, &x) || !load_double(reader, &y)) {
            return false;
        }
        if (tag == ITEM_VEC2) {
            *result = value_vec2(x, y);
            return true;
        }
        double width, height;
        if (!load_double(reader, &width) || !load_double(reader, &height)) {
            return false;
        }
        if (width < 0.0 || height < 0.0) {
            return load_error(reader, "native save rectangle has a negative size");
        }
        *result = (Value){VALUE_RECT, {.rect = {x, y, width, height}}};
        return true;
    }
    case ITEM_ENUM: {
        Type type = load_type(reader, 0);
        if (type == TYPE_INFER || !load_word(reader, 8, &bits)) {
            return false;
        }
        int64_t number = decode_signed(bits);
        if (!enum_member_exists(reader->program, type, number)) {
            return load_error(reader, "unknown enum value in native save");
        }
        *result = (Value){VALUE_ENUM, {.enumeration = {type, number}}};
        return true;
    }
    case ITEM_BORROW: case ITEM_OWNED: return load_reference(reader, parent, tag == ITEM_OWNED, adoption, result);
    default: return load_error(reader, "unknown value tag in native save");
    }
}

static bool load_collection(SaveReader *reader, uint32_t id, size_t *remaining)
{
    uint64_t block;
    if (!load_word(reader, 4, &block)) {
        return false;
    }
    size_t outer_limit = reader->limit;
    if (block > outer_limit - reader->offset) {
        return load_error(reader, "invalid collection block length in native save");
    }
    reader->limit = reader->offset + (size_t)block;
    Type type = load_type(reader, 0);
    uint64_t count;
    if (type == TYPE_INFER || !load_word(reader, 4, &count)) {
        return false;
    }
    Type base = type_base(type);
    if (base != TYPE_ARRAY && base != TYPE_DICT) {
        return load_error(reader, "expected collection type in native save");
    }
    if (count > *remaining || (base == TYPE_DICT && count > SAVE_DICT_ENTRIES) ||
        count > (reader->limit - reader->offset) / (base == TYPE_DICT ? 3u : 1u)) {
        return load_error(reader, "invalid collection entry count in native save");
    }
    size_t length = (size_t)count;
    LoadedNode node = {.type = type, .count = length, .start = reader->offset, .end = reader->limit};
    const Types *types = &reader->heap->types;
    const RecordShape *shape = types_shape(types, type);
    HeapStatus status;
    if (base == TYPE_ARRAY) {
        Type element = types_element(types, type);
        if (element == TYPE_INFER) {
            return load_error(reader, "native save array lacks an element type");
        }
        status = heap_make_array(reader->heap, element, 0, reader->frame, reader->site, &node.value);
    } else if (shape) {
        status = heap_make_record_empty(reader->heap, type, length, reader->frame, reader->site, &node.value);
    } else {
        bool typed = type != TYPE_DICT;
        Type key = typed ? types_key(types, type) : TYPE_ANY;
        Type element = typed ? types_element(types, type) : TYPE_ANY;
        status = heap_make_dict(reader->heap, key, element, typed, reader->frame, reader->site, &node.value);
    }
    if (status != HEAP_OK) {
        return load_error(reader, heap_status_message(status));
    }
    reader->nodes[id] = node;
    *remaining -= length;
    reader->offset = node.end;
    reader->limit = outer_limit;
    return true;
}

static bool restore_entry(SaveReader *reader, uint32_t id, size_t index, const RecordShape *shape)
{
    LoadedNode *node = &reader->nodes[id];
    Value key = {0};
    Type field = TYPE_ANY;
    if (node->value.kind == VALUE_DICT) {
        uint32_t reference;
        if (!load_value(reader, NO_INDEX, &reference, &key)) {
            return false;
        }
        field = load_type(reader, 0);
        if (field == TYPE_INFER) {
            value_release(key);
            return false;
        }
        if (shape) {
            RecordField expected = shape->fields[index];
            Type type = expected.type == TYPE_INFER ? TYPE_ANY : expected.type;
            if (type != field || value_type(key) != TYPE_STRING ||
                !text_equal(value_string_text(key), expected.name)) {
                value_release(key);
                return load_error(reader, "named dictionary schema differs from native save");
            }
        }
    }
    Value value;
    uint32_t adopt;
    if (!load_value(reader, id, &adopt, &value)) {
        value_release(key);
        return false;
    }
    HeapStatus status;
    if (node->value.kind == VALUE_ARRAY) {
        status = heap_array_add(reader->heap, node->value, value, adopt != NO_INDEX);
    } else if (shape) {
        status = heap_record_restore(reader->heap, node->value, index, value, adopt != NO_INDEX);
    } else {
        status = heap_dict_insert(reader->heap, node->value, key, value, field, adopt != NO_INDEX);
    }
    value_release(value);
    value_release(key);
    if (status != HEAP_OK) {
        return load_error(reader, heap_status_message(status));
    }
    if (adopt != NO_INDEX) {
        reader->nodes[adopt].owned = true;
    }
    return true;
}

static bool restore_collection(SaveReader *reader, uint32_t id)
{
    const LoadedNode *node = &reader->nodes[id];
    reader->offset = node->start;
    reader->limit = node->end;
    const RecordShape *shape = types_shape(&reader->heap->types, node->type);
    for (size_t i = 0; i < node->count; ++i) {
        if (!restore_entry(reader, id, i, shape)) {
            return false;
        }
    }
    return reader->offset == reader->limit || load_error(reader, "unexpected data in native save collection");
}

const char *save_decode(const Program *program, Heap *heap, const uint8_t *data, size_t count,
                        uint64_t frame, AllocationSite site, Value *result, size_t *error_offset)
{
    *error_offset = 0;
    if (count > SAVE_SIZE_LIMIT) {
        return "native save size limit exceeded";
    }
    if (count < sizeof magic || memcmp(data, magic, sizeof magic) != 0) {
        return "invalid native save signature";
    }
    SaveReader reader = {.program = program, .heap = heap, .source = data, .offset = sizeof magic,
                         .limit = count, .frame = frame, .site = site};
    uint64_t version = 0, nodes = 0;
    if (load_word(&reader, 4, &version) && load_word(&reader, 4, &nodes)) {
        if (version != SAVE_VERSION) {
            load_error(&reader, "unsupported native save version");
        } else if (nodes > SAVE_NODES || nodes > (count - reader.offset) / 9) {
            load_error(&reader, "invalid collection count in native save");
        }
    }
    uint32_t allocated = 0;
    if (!reader.error && nodes == 0) {
        uint32_t reference;
        if (load_value(&reader, NO_INDEX, &reference, result) && reader.offset != count) {
            value_release(*result);
            load_error(&reader, "unexpected data after native save value");
        }
    } else if (!reader.error) {
        reader.count = (uint32_t)nodes;
        reader.nodes = calloc(reader.count, sizeof *reader.nodes);
        if (!reader.nodes) {
            load_error(&reader, "out of memory decoding native save");
        }
        size_t remaining = SAVE_ENTRIES;
        while (!reader.error && allocated < reader.count && load_collection(&reader, allocated, &remaining)) {
            ++allocated;
        }
        if (!reader.error && reader.offset != count) {
            load_error(&reader, "unexpected data after native save collections");
        }
        for (uint32_t i = allocated; !reader.error && i > 0; --i) {
            restore_collection(&reader, i - 1);
        }
        for (uint32_t i = 1; !reader.error && i < allocated; ++i) {
            if (!reader.nodes[i].owned) {
                load_error(&reader, "unowned collection in native save");
            }
        }
        if (reader.error) {
            for (uint32_t i = 0; i < allocated; ++i) {
                if (!reader.nodes[i].owned) {
                    heap_free(heap, reader.nodes[i].value);
                }
            }
        } else {
            *result = reader.nodes[0].value;
        }
    }
    free(reader.nodes);
    *error_offset = reader.offset;
    return reader.error;
}

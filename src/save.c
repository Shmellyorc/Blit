#include "save.h"
#include "binary.h"
#include "compression.h"
#include "game_value.h"
#include "paths.h"
#include "string_value.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t magic[] = {'B', 'L', 'I', 'T', 'S', 'A', 'V', 'E'};
enum { SAVE_LEGACY_VERSION = 1, SAVE_VERSION = 2, SAVE_ZSTD = 1, SAVE_HEADER = 13,
       SAVE_TYPE_DEPTH = 64, SAVE_NODES = 262144, SAVE_ENTRIES = 1048576, SAVE_DICT_ENTRIES = 4096 };

typedef enum {
    FIELD_ANY = 1, FIELD_NIL, FIELD_BOOL, FIELD_STRING, FIELD_NUMBER, FIELD_BYTE, FIELD_SHORT,
    FIELD_INT, FIELD_FLOAT, FIELD_VEC2, FIELD_RECT, FIELD_COLOR, FIELD_ARRAY, FIELD_DICT,
    FIELD_TYPED_ARRAY, FIELD_TYPED_DICT, FIELD_RECORD, FIELD_ENUM, FIELD_FILE_MODE,
    FIELD_PLATFORM_ID, FIELD_ARCHITECTURE_ID, FIELD_PHYSICS_BODY_KIND, FIELD_PHYSICS_JOINT_KIND, FIELD_NATIVE_ENUM,
    FIELD_NINEPATCH, FIELD_ANY_ENUM,
} FieldTag;

typedef enum {
    ITEM_NIL = 1, ITEM_FALSE, ITEM_TRUE, ITEM_STRING, ITEM_BYTE, ITEM_SHORT, ITEM_INT, ITEM_FLOAT,
    ITEM_VEC2, ITEM_RECT, ITEM_COLOR, ITEM_ENUM, ITEM_BORROW, ITEM_OWNED,
    ITEM_INT_U8, ITEM_INT_I8, ITEM_INT_U16, ITEM_INT_I16, ITEM_INT_U32, ITEM_INT_I32, ITEM_FLOAT32,
    ITEM_NINEPATCH,
} ItemTag;

typedef enum {
    SAVE_TAGGED, SAVE_U8, SAVE_I8, SAVE_U16, SAVE_I16, SAVE_U32, SAVE_I32, SAVE_I64,
    SAVE_F32, SAVE_F64, SAVE_BITS, SAVE_PACKING_COUNT,
} SavePacking;

static const unsigned packed_widths[SAVE_PACKING_COUNT] = {
    [SAVE_U8] = 1, [SAVE_I8] = 1, [SAVE_U16] = 2, [SAVE_I16] = 2, [SAVE_U32] = 4,
    [SAVE_I32] = 4, [SAVE_I64] = 8, [SAVE_F32] = 4, [SAVE_F64] = 8,
};

static const Type plain_types[] = {
    [FIELD_ANY] = TYPE_ANY, [FIELD_NIL] = TYPE_NIL, [FIELD_BOOL] = TYPE_BOOL,
    [FIELD_STRING] = TYPE_STRING, [FIELD_NUMBER] = TYPE_NUMBER, [FIELD_BYTE] = TYPE_BYTE,
    [FIELD_SHORT] = TYPE_SHORT, [FIELD_INT] = TYPE_INT, [FIELD_FLOAT] = TYPE_FLOAT,
    [FIELD_VEC2] = TYPE_VEC2, [FIELD_RECT] = TYPE_RECT, [FIELD_COLOR] = TYPE_COLOR,
    [FIELD_ARRAY] = TYPE_ARRAY, [FIELD_DICT] = TYPE_DICT, [FIELD_FILE_MODE] = TYPE_FILE_MODE,
    [FIELD_PLATFORM_ID] = TYPE_PLATFORM_ID, [FIELD_ARCHITECTURE_ID] = TYPE_ARCHITECTURE_ID,
    [FIELD_PHYSICS_BODY_KIND] = TYPE_PHYSICS_BODY_KIND,
    [FIELD_PHYSICS_JOINT_KIND] = TYPE_PHYSICS_JOINT_KIND,
    [FIELD_NINEPATCH] = TYPE_NINEPATCH, [FIELD_ANY_ENUM] = TYPE_ENUM,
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
    SavePacking packing;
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
    unsigned version;
    bool plain_dicts;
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

static bool write_size(SaveWriter *writer, uint32_t count)
{
    uint8_t bytes[5];
    size_t length = binary_store_var_u32(bytes, count);
    return write_bytes(writer, bytes, length);
}

static bool write_text(SaveWriter *writer, Text text)
{
    if (text.length > SAVE_SIZE_LIMIT) {
        return save_error(writer, "native save string size limit exceeded");
    }
    return write_size(writer, (uint32_t)text.length) && write_bytes(writer, (const uint8_t *)text.data, text.length);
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

static bool save_float32(double number)
{
    if (!(fabs(number) <= FLT_MAX)) {
        return false;
    }
    double round_trip = (double)(float)number;
    return number == round_trip && signbit(number) == signbit(round_trip);
}

static bool write_float32(SaveWriter *writer, double number)
{
    float small = (float)number;
    uint32_t bits;
    memcpy(&bits, &small, sizeof bits);
    return write_word(writer, sizeof bits, bits);
}

static SavePacking integer_packing(int64_t minimum, int64_t maximum)
{
    if (minimum >= 0) {
        return maximum <= UINT8_MAX ? SAVE_U8 : maximum <= UINT16_MAX ? SAVE_U16 :
               maximum <= UINT32_MAX ? SAVE_U32 : SAVE_I64;
    }
    return minimum >= INT8_MIN && maximum <= INT8_MAX ? SAVE_I8 :
           minimum >= INT16_MIN && maximum <= INT16_MAX ? SAVE_I16 :
           minimum >= INT32_MIN && maximum <= INT32_MAX ? SAVE_I32 : SAVE_I64;
}

static bool write_integer(SaveWriter *writer, int64_t value)
{
    SavePacking packing = integer_packing(value, value);
    unsigned packing_offset = (unsigned)(packing - SAVE_U8);
    unsigned tag = packing == SAVE_I64 ? ITEM_INT : ITEM_INT_U8 + packing_offset;
    return write_word(writer, 1, tag) && write_word(writer, packed_widths[packing], (uint64_t)value);
}

static Type primitive_array_element(const SaveWriter *writer, SavedNode node)
{
    if (node.value.kind != VALUE_ARRAY) {
        return TYPE_INFER;
    }
    Type element = types_element(&writer->heap->types, node.type);
    return element == TYPE_BOOL || (element >= TYPE_BYTE && element <= TYPE_FLOAT) ? element : TYPE_INFER;
}

static bool write_nominal(SaveWriter *writer, Type type)
{
    const Types *types = &writer->program->types;
    const Module *module = types_nominal_module(types, type);
    if (!module) {
        return save_error(writer, "cannot identify the save type in this project");
    }
    Text module_name = module_identifier(writer->program, module);
    if (!module_name.length) {
        return save_error(writer, "save type is outside the project root");
    }
    return write_text(writer, module_name) && write_text(writer, text_from_cstr(types_name(types, type)));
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
    const NativeEnum *enumeration = native_enum(type);
    const NativeLibrary *library = enumeration ? native_enum_library(enumeration) : NULL;
    if (library) {
        return write_word(writer, 1, FIELD_NATIVE_ENUM) && write_text(writer, library->name) &&
               write_text(writer, enumeration->group);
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
        if (primitive_array_element(writer, node) != TYPE_INFER) {
            continue;
        }
        for (size_t j = 0; j < node.count; ++j) {
            HeapEntry entry;
            HeapStatus status = heap_entry(writer->heap, node.value, j, &entry);
            if (status != HEAP_OK) {
                return save_error(writer, heap_status_message(status));
            }
            if ((entry.key_owned && !save_add_node(writer, entry.key, &remaining)) ||
                (entry.owned && !save_add_node(writer, entry.value, &remaining))) {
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
    return write_word(writer, 1, owned ? ITEM_OWNED : ITEM_BORROW) && write_size(writer, found->id);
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
    case VALUE_INT: return write_integer(writer, value.as.integer);
    case VALUE_FLOAT:
        return save_float32(value.as.decimal) ? write_word(writer, 1, ITEM_FLOAT32) && write_float32(writer, value.as.decimal) :
               write_word(writer, 1, ITEM_FLOAT) && write_double(writer, value.as.decimal);
    case VALUE_VEC2:
        return write_word(writer, 1, ITEM_VEC2) && write_double(writer, value.as.vec2.x) &&
               write_double(writer, value.as.vec2.y);
    case VALUE_RECT:
        return write_word(writer, 1, ITEM_RECT) && write_double(writer, value.as.rect.x) &&
               write_double(writer, value.as.rect.y) && write_double(writer, value.as.rect.width) &&
               write_double(writer, value.as.rect.height);
    case VALUE_NINEPATCH: {
        NinepatchValue patch = value.as.ninepatch;
        if (!write_word(writer, 1, ITEM_NINEPATCH)) return false;
        for (unsigned i = 0; i < 4; ++i)
            if (!write_word(writer, 2, patch.source[i])) return false;
        for (unsigned i = 0; i < 4; ++i)
            if (!write_word(writer, 2, patch.borders[i])) return false;
        return write_word(writer, 1, patch.mode) && write_word(writer, 1, patch.edges) &&
               write_word(writer, 1, patch.center);
    }
    case VALUE_COLOR: return write_word(writer, 1, ITEM_COLOR) && write_word(writer, 4, value.as.color);
    case VALUE_ENUM:
        return write_word(writer, 1, ITEM_ENUM) && write_type(writer, value.as.enumeration.type, 0) &&
               write_word(writer, 8, (uint64_t)value.as.enumeration.integer);
    case VALUE_ARRAY: case VALUE_DICT: return write_reference(writer, value, owned);
    default: return save_error(writer, "resource or function cannot be encoded in a native save");
    }
}

static bool save_array_value(SaveWriter *writer, Value array, size_t index, Value *result)
{
    HeapStatus status = heap_array_get(writer->heap, array, index, result);
    return status == HEAP_OK || save_error(writer, heap_status_message(status));
}

static SavePacking array_packing(SaveWriter *writer, SavedNode node)
{
    switch (primitive_array_element(writer, node)) {
    case TYPE_BOOL: return SAVE_BITS;
    case TYPE_BYTE: return SAVE_U8;
    case TYPE_SHORT: return SAVE_U16;
    case TYPE_INT: {
        int64_t minimum = 0, maximum = 0;
        for (size_t i = 0; i < node.count; ++i) {
            Value value;
            int64_t number;
            if (!save_array_value(writer, node.value, i, &value) || !value_as_integer(value, &number)) {
                save_error(writer, "native save integer array contains an invalid element");
                return SAVE_TAGGED;
            }
            if (number < minimum) {
                minimum = number;
            }
            if (number > maximum) {
                maximum = number;
            }
        }
        return integer_packing(minimum, maximum);
    }
    case TYPE_FLOAT: {
        size_t exact = 0;
        for (size_t i = 0; i < node.count; ++i) {
            Value value;
            if (!save_array_value(writer, node.value, i, &value)) {
                return SAVE_TAGGED;
            }
            exact += save_float32(value.as.decimal);
        }
        if (exact == node.count) {
            return SAVE_F32;
        }
        return exact * 4 <= node.count ? SAVE_F64 : SAVE_TAGGED;
    }
    default: return SAVE_TAGGED;
    }
}

static bool write_packed(SaveWriter *writer, SavedNode node, SavePacking packing)
{
    uint8_t flags = 0;
    for (size_t i = 0; i < node.count; ++i) {
        Value value;
        if (!save_array_value(writer, node.value, i, &value)) {
            return false;
        }
        if (packing == SAVE_BITS) {
            flags |= (uint8_t)((uint8_t)value.as.boolean << (i % 8));
            if (i % 8 == 7 || i + 1 == node.count) {
                if (!write_word(writer, 1, flags)) {
                    return false;
                }
                flags = 0;
            }
        } else if (packing == SAVE_F32 || packing == SAVE_F64) {
            if (!(packing == SAVE_F32 ? write_float32(writer, value.as.decimal) : write_double(writer, value.as.decimal))) {
                return false;
            }
        } else {
            int64_t number;
            if (!value_as_integer(value, &number)) {
                return save_error(writer, "native save integer array contains an invalid element");
            }
            if (!write_word(writer, packed_widths[packing], (uint64_t)number)) {
                return false;
            }
        }
    }
    return true;
}

static bool write_node(SaveWriter *writer, SavedNode node)
{
    size_t start = writer->output.count;
    SavePacking packing = array_packing(writer, node);
    if (writer->error || !write_word(writer, 4, 0) || !write_type(writer, node.type, 0) ||
        !write_size(writer, (uint32_t)node.count) || !write_word(writer, 1, packing)) {
        return false;
    }
    if (packing != SAVE_TAGGED && !write_packed(writer, node, packing)) {
        return false;
    }
    for (size_t i = 0; packing == SAVE_TAGGED && i < node.count; ++i) {
        HeapEntry entry;
        HeapStatus status = heap_entry(writer->heap, node.value, i, &entry);
        if (status != HEAP_OK) {
            return save_error(writer, heap_status_message(status));
        }
        if (node.value.kind == VALUE_DICT &&
            (!write_value(writer, entry.key, entry.key_owned) || !write_type(writer, entry.field_type, 0))) {
            return false;
        }
        if (!write_value(writer, entry.value, entry.owned)) {
            return false;
        }
    }
    binary_store_word(writer->output.data + start, 4, true, writer->output.count - start - 4);
    return true;
}

static void compress_save(SaveWriter *writer)
{
    FileBytes *output = &writer->output;
    size_t size = output->count - SAVE_HEADER;
    FileBytes packed = {0};
    const char *error = compression_encode(COMPRESSION_ZSTD, output->data + SAVE_HEADER, size, 0, true,
                                           COMPRESSION_LIMIT, &packed);
    if (error) {
        save_error(writer, error);
    } else if (packed.count + 4 < size) {
        output->data[SAVE_HEADER - 1] = SAVE_ZSTD;
        binary_store_word(output->data + SAVE_HEADER, 4, true, size);
        memcpy(output->data + SAVE_HEADER + 4, packed.data, packed.count);
        output->count = SAVE_HEADER + 4 + packed.count;
    }
    free(packed.data);
}

const char *save_encode(const Program *program, Heap *heap, Value root, bool compress, FileBytes *bytes)
{
    SaveWriter writer = {.program = program, .heap = heap};
    bool indexed = !value_is_managed(root) || index_save_graph(&writer, root);
    if (indexed && write_bytes(&writer, magic, sizeof magic) && write_word(&writer, 4, SAVE_VERSION) &&
        write_word(&writer, 1, 0) && write_size(&writer, (uint32_t)writer.nodes.count)) {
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
    if (!writer.error && compress) {
        compress_save(&writer);
    }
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

static bool load_size(SaveReader *reader, uint64_t *result)
{
    if (reader->version == SAVE_LEGACY_VERSION) {
        return load_word(reader, 4, result);
    }
    uint32_t count;
    if (!binary_load_var_u32(reader->source, reader->limit, &reader->offset, &count)) {
        return load_error(reader, "invalid compact count in native save");
    }
    *result = count;
    return true;
}

static bool load_text(SaveReader *reader, Text *result)
{
    uint64_t length;
    const uint8_t *bytes;
    if (!load_size(reader, &length) || !load_bytes(reader, (size_t)length, &bytes)) {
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
    return binary_signed_word(bits, 8);
}

static bool load_float32(SaveReader *reader, double *number)
{
    uint64_t word;
    if (!load_word(reader, 4, &word)) {
        return false;
    }
    uint32_t bits = (uint32_t)word;
    if ((bits & UINT32_C(0x7f800000)) == UINT32_C(0x7f800000)) {
        return load_error(reader, "native save contains a nonfinite number");
    }
    float value;
    memcpy(&value, &bits, sizeof value);
    *number = value;
    return true;
}

static bool load_packed_integer(SaveReader *reader, SavePacking packing, int64_t *result)
{
    uint64_t bits;
    unsigned width = packed_widths[packing];
    if (!load_word(reader, width, &bits)) {
        return false;
    }
    bool is_signed = packing == SAVE_I8 || packing == SAVE_I16 || packing == SAVE_I32 || packing == SAVE_I64;
    *result = is_signed ? binary_signed_word(bits, width) : (int64_t)bits;
    return true;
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
    // Map the declaration while reading types so nested containers agree
    // with their elements even when the original module no longer exists.
    if (kind == FIELD_RECORD && reader->plain_dicts) {
        if (!module_name.length || !symbol_name.length || memchr(module_name.data, 0, module_name.length) ||
            memchr(symbol_name.data, 0, symbol_name.length)) {
            load_error(reader, "invalid named dictionary identity in native save");
            return TYPE_INFER;
        }
        Type plain = types_dict(&reader->heap->types, TYPE_STRING, TYPE_ANY);
        if (plain == TYPE_INFER) {
            load_error(reader, "cannot register dictionary type from native save");
        }
        return plain;
    }
    const Types *types = &reader->program->types;
    for (size_t i = 0; i < reader->program->order.count; ++i) {
        const Module *module = reader->program->order.data[i];
        if (text_equal(module_identifier(reader->program, module), module_name)) {
            Type type = types_find_nominal(types, module, symbol_name);
            if (kind == FIELD_RECORD ? types_shape(types, type) != NULL : type_base(type) == TYPE_ENUM) {
                return type;
            }
        }
    }
    load_error(reader, kind == FIELD_RECORD ?
               "unknown named dictionary in native save, use plain_dicts = true to read its saved fields" :
               "native save refers to an unknown project enum");
    return TYPE_INFER;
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
    if (tag >= FIELD_NINEPATCH && reader->version == SAVE_LEGACY_VERSION) {
        load_error(reader, "unknown type tag in native save");
        return TYPE_INFER;
    }
    if (tag < sizeof plain_types / sizeof *plain_types && plain_types[tag]) {
        return plain_types[tag];
    }
    if (tag == FIELD_RECORD || tag == FIELD_ENUM) {
        return load_nominal(reader, (FieldTag)tag);
    }
    if (tag == FIELD_NATIVE_ENUM) {
        Text name, group;
        if (!load_text(reader, &name) || !load_text(reader, &group)) {
            return TYPE_INFER;
        }
        const NativeLibrary *library = native_library(name);
        const NativeEnum *enumeration = library ? native_enum_group(library, group) : NULL;
        if (!enumeration) {
            load_error(reader, "native save refers to an unknown standard library enum");
        }
        return enumeration ? enumeration->type : TYPE_INFER;
    }
    if (tag != FIELD_TYPED_ARRAY && tag != FIELD_TYPED_DICT) {
        load_error(reader, "unknown type tag in native save");
        return TYPE_INFER;
    }
    Type key = tag == FIELD_TYPED_DICT ? load_type(reader, depth + 1) : TYPE_ANY;
    if (key == TYPE_INFER) {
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
    const NativeEnum *native = native_enum(type);
    return native ? number >= 0 && (uint64_t)number < native->count && native->names[number].length :
                    types_enum_member_name(&program->types, type, number).length != 0;
}

static bool load_reference(SaveReader *reader, uint32_t parent, bool owned, uint32_t *adoption, Value *result)
{
    uint64_t target;
    if (!load_size(reader, &target)) {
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
    if (tag >= ITEM_INT_U8 && reader->version == SAVE_LEGACY_VERSION) {
        return load_error(reader, "unknown value tag in native save");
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
    case ITEM_INT_U8: case ITEM_INT_I8: case ITEM_INT_U16: case ITEM_INT_I16: case ITEM_INT_U32: case ITEM_INT_I32: {
        int64_t integer;
        if (!load_packed_integer(reader, (SavePacking)(SAVE_U8 + tag - ITEM_INT_U8), &integer)) {
            return false;
        }
        *result = (Value){VALUE_INT, {.integer = integer}};
        return true;
    }
    case ITEM_FLOAT: case ITEM_FLOAT32: {
        double number;
        if (!(tag == ITEM_FLOAT32 ? load_float32(reader, &number) : load_double(reader, &number))) {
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
    case ITEM_NINEPATCH: {
        uint64_t parts[11];
        for (unsigned i = 0; i < 11; ++i)
            if (!load_word(reader, i < 8 ? 2 : 1, &parts[i])) return false;
        Ninepatch patch = {
            .source = {(double)parts[0], (double)parts[1], (double)parts[2], (double)parts[3]},
            .borders = {(double)parts[4], (double)parts[5], (double)parts[6], (double)parts[7]},
            .mode = (PatchMode)parts[8], .edges = (PatchFill)parts[9], .center = (PatchFill)parts[10],
        };
        const char *error = value_ninepatch(patch, result);
        return !error || load_error(reader, error);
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

static bool valid_packing(Type element, SavePacking packing)
{
    if (packing == SAVE_TAGGED) {
        return true;
    }
    switch (element) {
    case TYPE_BOOL: return packing == SAVE_BITS;
    case TYPE_BYTE: return packing == SAVE_U8;
    case TYPE_SHORT: return packing == SAVE_U16;
    case TYPE_INT: return packing >= SAVE_U8 && packing <= SAVE_I64;
    case TYPE_FLOAT: return packing == SAVE_F32 || packing == SAVE_F64;
    default: return false;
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
    if (type == TYPE_INFER || !load_size(reader, &count)) {
        return false;
    }
    Type base = type_base(type);
    if (base != TYPE_ARRAY && base != TYPE_DICT) {
        return load_error(reader, "expected collection type in native save");
    }
    uint64_t mode = SAVE_TAGGED;
    if (reader->version != SAVE_LEGACY_VERSION && !load_word(reader, 1, &mode)) {
        return false;
    }
    const Types *types = &reader->heap->types;
    Type element = base == TYPE_ARRAY ? types_element(types, type) : TYPE_INFER;
    if (mode >= SAVE_PACKING_COUNT || !valid_packing(element, (SavePacking)mode)) {
        return load_error(reader, "invalid array packing in native save");
    }
    if (count > *remaining || (base == TYPE_DICT && count > SAVE_DICT_ENTRIES)) {
        return load_error(reader, "invalid collection entry count in native save");
    }
    size_t length = (size_t)count;
    size_t stored = reader->limit - reader->offset;
    if (mode == SAVE_TAGGED) {
        if (length > stored / (base == TYPE_DICT ? 3u : 1u)) {
            return load_error(reader, "invalid collection entry count in native save");
        }
    } else if (stored != (mode == SAVE_BITS ? (length + 7) / 8 : length * packed_widths[mode])) {
        return load_error(reader, "invalid packed array length in native save");
    }
    LoadedNode node = {.type = type, .count = length, .start = reader->offset, .end = reader->limit,
                       .packing = (SavePacking)mode};
    const RecordShape *shape = types_shape(types, type);
    HeapStatus status;
    if (base == TYPE_ARRAY) {
        if (element == TYPE_INFER) {
            return load_error(reader, "native save array lacks an element type");
        }
        status = heap_make_array(reader->heap, element, 0, reader->frame, reader->site, &node.value);
    } else if (shape) {
        if (shape->count != length) {
            return load_error(reader, "named dictionary schema differs from native save (field count changed), "
                                      "use plain_dicts = true to read saved fields");
        }
        status = heap_make_record_empty(reader->heap, type, length, reader->frame, reader->site, &node.value);
    } else {
        bool typed = type != TYPE_DICT;
        Type key = typed ? types_key(types, type) : TYPE_ANY;
        Type dict_element = typed ? types_element(types, type) : TYPE_ANY;
        status = heap_make_dict(reader->heap, key, dict_element, typed, reader->frame, reader->site, &node.value);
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
    uint32_t key_adoption = NO_INDEX;
    if (node->value.kind == VALUE_DICT) {
        if (!load_value(reader, id, &key_adoption, &key)) {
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
                return load_error(reader, "named dictionary schema differs from native save (name, order or type changed), "
                                          "use plain_dicts = true to read saved fields");
            }
        }
    }
    Value value;
    uint32_t adopt;
    if (!load_value(reader, id, &adopt, &value)) {
        value_release(key);
        return false;
    }
    if (adopt != NO_INDEX && adopt == key_adoption) {
        return load_error(reader, "collection has multiple owners in native save entry");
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
    if (key_adoption != NO_INDEX) {
        reader->nodes[key_adoption].owned = true;
    }
    if (adopt != NO_INDEX) {
        reader->nodes[adopt].owned = true;
    }
    return true;
}

static bool restore_packed(SaveReader *reader, const LoadedNode *node)
{
    HeapStatus status = heap_array_reserve(reader->heap, node->value, node->count);
    if (status != HEAP_OK) {
        return load_error(reader, heap_status_message(status));
    }
    uint64_t flags = 0;
    for (size_t i = 0; i < node->count; ++i) {
        Value value;
        if (node->packing == SAVE_BITS) {
            if (i % 8 == 0 && !load_word(reader, 1, &flags)) {
                return false;
            }
            value = value_bool((flags & 1) != 0);
            flags >>= 1;
        } else if (node->packing == SAVE_F32 || node->packing == SAVE_F64) {
            double number;
            if (!(node->packing == SAVE_F32 ? load_float32(reader, &number) : load_double(reader, &number))) {
                return false;
            }
            value = (Value){VALUE_FLOAT, {.decimal = number}};
        } else {
            int64_t integer;
            if (!load_packed_integer(reader, node->packing, &integer)) {
                return false;
            }
            value = value_integer(integer);
        }
        status = heap_array_add(reader->heap, node->value, value, false);
        if (status != HEAP_OK) {
            return load_error(reader, heap_status_message(status));
        }
    }
    return !flags || load_error(reader, "invalid padding bits in native save boolean array");
}

static bool restore_collection(SaveReader *reader, uint32_t id)
{
    const LoadedNode *node = &reader->nodes[id];
    reader->offset = node->start;
    reader->limit = node->end;
    if (node->packing != SAVE_TAGGED) {
        return restore_packed(reader, node);
    }
    const RecordShape *shape = types_shape(&reader->heap->types, node->type);
    for (size_t i = 0; i < node->count; ++i) {
        if (!restore_entry(reader, id, i, shape)) {
            return false;
        }
    }
    return reader->offset == reader->limit || load_error(reader, "unexpected data in native save collection");
}

static bool read_save_header(SaveReader *reader, FileBytes *decoded)
{
    uint64_t version;
    if (!load_word(reader, 4, &version)) {
        return false;
    }
    if (version != SAVE_LEGACY_VERSION && version != SAVE_VERSION) {
        return load_error(reader, "unsupported native save version");
    }
    reader->version = (unsigned)version;
    if (version == SAVE_LEGACY_VERSION) {
        return true;
    }
    uint64_t flags;
    if (!load_word(reader, 1, &flags)) {
        return false;
    }
    if (!flags) {
        return true;
    }
    if (flags != SAVE_ZSTD) {
        return load_error(reader, "invalid native save compression flags");
    }
    uint64_t original;
    if (!load_word(reader, 4, &original)) {
        return false;
    }
    size_t stored = reader->limit - reader->offset;
    if (original > SAVE_SIZE_LIMIT - SAVE_HEADER || stored + 4 >= original) {
        return load_error(reader, "invalid compressed native save length");
    }
    const char *error = compression_decode(COMPRESSION_ZSTD, reader->source + reader->offset, stored,
                                           (size_t)original, decoded);
    if (error || decoded->count != original) {
        return load_error(reader, error ? error : "incorrect decoded native save length");
    }
    reader->source = decoded->data;
    reader->offset = 0;
    reader->limit = decoded->count;
    return true;
}

const char *save_decode(const Program *program, Heap *heap, const uint8_t *data, size_t count,
                        bool plain_dicts, uint64_t frame, AllocationSite site, Value *result, size_t *error_offset)
{
    *error_offset = 0;
    if (count > SAVE_SIZE_LIMIT) {
        return "native save size limit exceeded";
    }
    if (count < sizeof magic || memcmp(data, magic, sizeof magic) != 0) {
        return "invalid native save signature";
    }
    SaveReader reader = {.program = program, .heap = heap, .source = data, .offset = sizeof magic,
                         .limit = count, .plain_dicts = plain_dicts, .frame = frame, .site = site};
    FileBytes decoded = {0};
    uint64_t nodes = 0;
    if (read_save_header(&reader, &decoded) && load_size(&reader, &nodes)) {
        unsigned minimum_node = reader.version == SAVE_LEGACY_VERSION ? 9u : 7u;
        if (nodes > SAVE_NODES || nodes > (reader.limit - reader.offset) / minimum_node) {
            load_error(&reader, "invalid collection count in native save");
        }
    }
    size_t end = reader.limit;
    uint32_t allocated = 0;
    if (!reader.error && nodes == 0) {
        uint32_t reference;
        if (load_value(&reader, NO_INDEX, &reference, result) && reader.offset != end) {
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
        if (!reader.error && reader.offset != end) {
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
    *error_offset = reader.offset + (reader.source == decoded.data ? SAVE_HEADER + 4 : 0);
    free(decoded.data);
    return reader.error;
}

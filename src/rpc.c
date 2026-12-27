#include "network_rpc.h"
#include "binary.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { RPC_VERSION = 1, RPC_HEADER = 8, RPC_HANDLER_LIMIT = 128 };

typedef enum {
    RPC_NIL = 0, RPC_FALSE, RPC_TRUE, RPC_INTEGER, RPC_FLOAT,
    RPC_STRING, RPC_BYTES, RPC_VECTOR, RPC_RECTANGLE, RPC_COLOR,
} RpcTag;

struct RpcBinding {
    char name[RPC_NAME_LIMIT];
    size_t length;
    Value handler;
};

bool rpc_name_valid(Text name)
{
    if (!name.length || name.length > RPC_NAME_LIMIT) {
        return false;
    }
    for (size_t i = 0; i < name.length; ++i) {
        char code = name.data[i];
        if ((code < 'a' || code > 'z') && (code < 'A' || code > 'Z') &&
            (code < '0' || code > '9') && code != '_' && code != '-' && code != '.') {
            return false;
        }
    }
    return true;
}

static size_t binding_index(const RpcRegistry *registry, Text name)
{
    for (size_t i = 0; i < registry->count; ++i) {
        const RpcBinding *entry = &registry->data[i];
        if (text_equal((Text){entry->name, entry->length}, name)) {
            return i;
        }
    }
    return registry->count;
}

const char *rpc_register(RpcRegistry *registry, Text name, Value handler)
{
    if (!rpc_name_valid(name)) {
        return "RPC name must use up to 64 ASCII letters, digits, dots, hyphens or underscores";
    }
    if (handler.kind != VALUE_FN && handler.kind != VALUE_CLOSURE) {
        return "RPC registration requires a Blit function";
    }
    size_t index = binding_index(registry, name);
    bool replacing = index < registry->count;
    if (!replacing) {
        if (registry->count >= RPC_HANDLER_LIMIT) {
            return "RPC handler limit exceeded";
        }
        if (!reserve(&registry->data, &registry->capacity, registry->count + 1, sizeof *registry->data)) {
            return "out of memory registering RPC handler";
        }
        RpcBinding *entry = &registry->data[registry->count++];
        memcpy(entry->name, name.data, name.length);
        entry->length = name.length;
    }
    value_retain(handler);
    if (replacing) {
        value_release(registry->data[index].handler);
    }
    registry->data[index].handler = handler;
    return NULL;
}

bool rpc_lookup(const RpcRegistry *registry, Text name, Value *handler)
{
    size_t index = binding_index(registry, name);
    if (index == registry->count) {
        return false;
    }
    *handler = registry->data[index].handler;
    return true;
}

void rpc_registry_destroy(RpcRegistry *registry)
{
    for (size_t i = 0; i < registry->count; ++i) {
        value_release(registry->data[i].handler);
    }
    free(registry->data);
    *registry = (RpcRegistry){0};
}

static bool valid_header(const RpcMessage *message)
{
    switch (message->kind) {
    case RPC_REQUEST: case RPC_NOTICE:
        return (message->id != 0) == (message->kind == RPC_REQUEST) &&
               rpc_name_valid(message->name) && message->count <= RPC_ARGUMENT_LIMIT;
    case RPC_REPLY: case RPC_ERROR:
        return message->id && !message->name.length && message->count == 1;
    default: return false;
    }
}

static bool valid_error(const RpcMessage *message)
{
    if (message->kind != RPC_ERROR) {
        return true;
    }
    RpcField field = message->fields[0];
    return !field.bytes && value_type(field.value) == TYPE_STRING && value_string_text(field.value).length <= RPC_ERROR_LIMIT;
}

static bool valid_text(Text text)
{
    for (size_t i = 0; i < text.length;) {
        size_t width = utf8_width(text.data + i, text.length - i);
        if (!width) {
            return false;
        }
        i += width;
    }
    return true;
}

static bool append(FileBytes *bytes, const void *data, size_t length)
{
    if (!length) {
        return true;
    }
    if (length > RPC_MESSAGE_LIMIT - bytes->count ||
        !reserve(&bytes->data, &bytes->capacity, bytes->count + length, 1)) {
        return false;
    }
    memcpy(bytes->data + bytes->count, data, length);
    bytes->count += length;
    return true;
}

static bool write_word(FileBytes *bytes, unsigned width, uint64_t value)
{
    uint8_t word[8];
    binary_store_word(word, width, true, value);
    return append(bytes, word, width);
}

static bool write_float(FileBytes *bytes, double value)
{
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    return isfinite(value) && write_word(bytes, 8, bits);
}

static bool write_field(FileBytes *bytes, RpcField field)
{
    Value value = field.value;
    if (value_type(value) == TYPE_STRING) {
        Text text = value_string_text(value);
        if (text.length > RPC_MESSAGE_LIMIT || (!field.bytes && !valid_text(text))) {
            return false;
        }
        uint8_t count[5];
        size_t length = binary_store_var_u32(count, (uint32_t)text.length);
        return write_word(bytes, 1, field.bytes ? RPC_BYTES : RPC_STRING) &&
               append(bytes, count, length) && append(bytes, text.data, text.length);
    }
    int64_t number;
    switch (value.kind) {
    case VALUE_NIL: return write_word(bytes, 1, RPC_NIL);
    case VALUE_BOOL: return write_word(bytes, 1, value.as.boolean ? RPC_TRUE : RPC_FALSE);
    case VALUE_BYTE: case VALUE_SHORT: case VALUE_INT:
        return value_as_integer(value, &number) && write_word(bytes, 1, RPC_INTEGER) && write_word(bytes, 8, (uint64_t)number);
    case VALUE_FLOAT: return write_word(bytes, 1, RPC_FLOAT) && write_float(bytes, value.as.decimal);
    case VALUE_VEC2:
        return write_word(bytes, 1, RPC_VECTOR) && write_float(bytes, value.as.vec2.x) && write_float(bytes, value.as.vec2.y);
    case VALUE_RECT:
        return value.as.rect.width >= 0 && value.as.rect.height >= 0 && write_word(bytes, 1, RPC_RECTANGLE) &&
               write_float(bytes, value.as.rect.x) && write_float(bytes, value.as.rect.y) &&
               write_float(bytes, value.as.rect.width) && write_float(bytes, value.as.rect.height);
    case VALUE_COLOR: return write_word(bytes, 1, RPC_COLOR) && write_word(bytes, 4, value.as.color);
    default: return false;
    }
}

const char *rpc_encode(const RpcMessage *message, FileBytes *result)
{
    if (!valid_header(message) || !valid_error(message)) {
        return "invalid RPC message structure";
    }
    FileBytes bytes = {0};
    uint8_t header[RPC_HEADER] = {RPC_VERSION, (uint8_t)message->kind, 0, 0, 0, 0,
                                  (uint8_t)message->name.length, (uint8_t)message->count};
    binary_store_word(header + 2, 4, true, message->id);
    bool ok = append(&bytes, header, sizeof header) && append(&bytes, message->name.data, message->name.length);
    for (size_t i = 0; ok && i < message->count; ++i) {
        ok = write_field(&bytes, message->fields[i]);
    }
    if (!ok) {
        free(bytes.data);
        return "RPC value is unsupported or the message cannot be encoded within its size limit";
    }
    *result = bytes;
    return NULL;
}

typedef struct {
    const uint8_t *data;
    size_t limit;
    size_t offset;
} RpcReader;

static bool read_word(RpcReader *reader, unsigned width, uint64_t *value)
{
    if (width > reader->limit - reader->offset) {
        return false;
    }
    *value = binary_load_word(reader->data + reader->offset, width, true);
    reader->offset += width;
    return true;
}

static bool read_float(RpcReader *reader, double *value)
{
    uint64_t bits;
    if (!read_word(reader, 8, &bits)) {
        return false;
    }
    memcpy(value, &bits, sizeof bits);
    return isfinite(*value);
}

static bool read_field(RpcReader *reader, RpcField *field)
{
    uint64_t tag, word;
    if (!read_word(reader, 1, &tag)) {
        return false;
    }
    switch (tag) {
    case RPC_NIL: field->value = (Value){.kind = VALUE_NIL}; return true;
    case RPC_FALSE: case RPC_TRUE: field->value = value_bool(tag == RPC_TRUE); return true;
    case RPC_INTEGER:
        if (!read_word(reader, 8, &word)) {
            return false;
        }
        field->value = value_integer(binary_signed_word(word, 8));
        return true;
    case RPC_FLOAT:
        field->value.kind = VALUE_FLOAT;
        return read_float(reader, &field->value.as.decimal);
    case RPC_STRING: case RPC_BYTES: {
        uint32_t length;
        if (!binary_load_var_u32(reader->data, reader->limit, &reader->offset, &length) ||
            length > reader->limit - reader->offset) {
            return false;
        }
        Text text = {(const char *)reader->data + reader->offset, length};
        field->value = value_string(text);
        field->bytes = tag == RPC_BYTES;
        reader->offset += length;
        return field->bytes || valid_text(text);
    }
    case RPC_VECTOR:
        field->value.kind = VALUE_VEC2;
        return read_float(reader, &field->value.as.vec2.x) && read_float(reader, &field->value.as.vec2.y);
    case RPC_RECTANGLE: {
        field->value.kind = VALUE_RECT;
        Rect *box = &field->value.as.rect;
        return read_float(reader, &box->x) && read_float(reader, &box->y) &&
               read_float(reader, &box->width) && read_float(reader, &box->height) && box->width >= 0 && box->height >= 0;
    }
    case RPC_COLOR:
        if (!read_word(reader, 4, &word)) {
            return false;
        }
        field->value = (Value){VALUE_COLOR, {.color = (uint32_t)word}};
        return true;
    default: return false;
    }
}

const char *rpc_decode(const uint8_t *data, size_t size, RpcMessage *message)
{
    if (size < RPC_HEADER || size > RPC_MESSAGE_LIMIT || data[0] != RPC_VERSION || data[6] > size - RPC_HEADER) {
        return "invalid RPC header or unsupported RPC version";
    }
    RpcMessage parsed = {.kind = (RpcKind)data[1], .id = (uint32_t)binary_load_word(data + 2, 4, true),
                         .name = {(const char *)data + RPC_HEADER, data[6]}, .count = data[7]};
    if (!valid_header(&parsed)) {
        return "invalid RPC message structure";
    }
    RpcReader reader = {data, size, RPC_HEADER + parsed.name.length};
    for (size_t i = 0; i < parsed.count; ++i) {
        if (!read_field(&reader, &parsed.fields[i])) {
            return "invalid RPC field encoding";
        }
    }
    if (reader.offset != reader.limit || !valid_error(&parsed)) {
        return "invalid RPC message payload";
    }
    *message = parsed;
    return NULL;
}

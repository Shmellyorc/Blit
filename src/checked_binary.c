#include "checked_binary.h"
#include "compression.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
    FIELD_BIG = 0x80, FIELD_GAP = 0x40, FIELD_LENGTH = 4,
    CHECKED_VERSION = 1, CHECKED_ZSTD = 1, CHECKED_CRC = 2,
};

static const uint8_t checked_magic[] = {'B', 'L', 'I', 'T', 'C', 'B', 'U', 'F'};

struct CheckedBinary {
    uint8_t *data;
    size_t size;
    CheckedField *runs;
    size_t count;
    size_t capacity;
};

const char *checked_binary_create(size_t size, CheckedBinary **result)
{
    if (size > CHECKED_BINARY_LIMIT) {
        return "checked binary buffer exceeds the size limit";
    }
    CheckedBinary *buffer = calloc(1, sizeof *buffer);
    if (!buffer) {
        return "out of memory creating checked binary buffer";
    }
    buffer->size = size;
    if (size && !(buffer->data = calloc(size, 1))) {
        free(buffer);
        return "out of memory creating checked binary payload";
    }
    *result = buffer;
    return NULL;
}

void checked_binary_destroy(CheckedBinary *buffer)
{
    if (buffer) {
        free(buffer->data);
        free(buffer->runs);
        free(buffer);
    }
}

size_t checked_binary_size(const CheckedBinary *buffer)
{
    return buffer->size;
}

size_t checked_binary_storage_size(const CheckedBinary *buffer)
{
    return sizeof *buffer + buffer->size + buffer->capacity * sizeof *buffer->runs;
}

size_t checked_binary_runs(const CheckedBinary *buffer)
{
    return buffer->count;
}

const CheckedField *checked_binary_run(const CheckedBinary *buffer, size_t index)
{
    return index < buffer->count ? &buffer->runs[index] : NULL;
}

Text checked_binary_field_type(CheckedField field)
{
    static const char *const names[] = {
        [BINARY_U8] = "u8", [BINARY_U16] = "u16", [BINARY_U32] = "u32", [BINARY_U64] = "u64",
        [BINARY_I8] = "i8", [BINARY_I16] = "i16", [BINARY_I32] = "i32", [BINARY_I64] = "i64",
        [BINARY_F32] = "f32", [BINARY_F64] = "f64",
        [CHECKED_BINARY_BYTES] = "bytes", [CHECKED_BINARY_TEXT] = "text",
    };
    return text_from_cstr(names[field.tag & ~FIELD_BIG]);
}

BinaryEndian checked_binary_field_endian(CheckedField field)
{
    return field.tag & FIELD_BIG ? BINARY_BIG : BINARY_LITTLE;
}

static size_t run_end(CheckedField field)
{
    return field.offset + (size_t)field.size * field.count;
}

static size_t run_index(const CheckedBinary *buffer, size_t offset)
{
    size_t low = 0, high = buffer->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (run_end(buffer->runs[middle]) <= offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

bool checked_binary_field(const CheckedBinary *buffer, size_t offset, CheckedField *field)
{
    const CheckedField *run = checked_binary_run(buffer, run_index(buffer, offset));
    if (!run || run->offset > offset) {
        return false;
    }
    *field = *run;
    field->offset = (uint32_t)(offset - (offset - run->offset) % run->size);
    field->count = 1;
    return true;
}

static bool boundary(const CheckedBinary *buffer, size_t offset)
{
    CheckedField field;
    return !checked_binary_field(buffer, offset, &field) || field.offset == offset;
}

static bool span_fits(const CheckedBinary *buffer, size_t offset, size_t size)
{
    return offset <= buffer->size && size <= buffer->size - offset;
}

bool checked_binary_layout(const CheckedBinary *buffer, size_t offset, const CheckedBinary *other,
                           size_t other_offset, size_t size)
{
    if (!span_fits(buffer, offset, size) || !span_fits(other, other_offset, size) ||
        !boundary(buffer, offset) || !boundary(other, other_offset) ||
        !boundary(buffer, offset + size) || !boundary(other, other_offset + size)) {
        return false;
    }
    size_t first = run_index(buffer, offset), second = run_index(other, other_offset);
    for (size_t compared = 0; compared < size;) {
        const CheckedField *a = checked_binary_run(buffer, first), *b = checked_binary_run(other, second);
        bool a_field = a && a->offset <= offset, b_field = b && b->offset <= other_offset;
        if (a_field != b_field || (a_field && (a->tag != b->tag || a->size != b->size))) {
            return false;
        }
        size_t end_a = !a ? buffer->size : a_field ? run_end(*a) : a->offset;
        size_t end_b = !b ? other->size : b_field ? run_end(*b) : b->offset;
        size_t step = end_a - offset;
        if (step > end_b - other_offset) {
            step = end_b - other_offset;
        }
        if (step > size - compared) {
            step = size - compared;
        }
        offset += step;
        other_offset += step;
        compared += step;
        first += a_field && offset == end_a;
        second += b_field && other_offset == end_b;
    }
    return true;
}

static bool runs_join(CheckedField left, CheckedField right)
{
    return left.tag == right.tag && left.size == right.size && run_end(left) == right.offset;
}

static bool insert_run(CheckedBinary *buffer, size_t index, CheckedField run)
{
    CheckedField *next = index < buffer->count ? &buffer->runs[index] : NULL;
    CheckedField *previous = index ? &buffer->runs[index - 1] : NULL;
    bool join_next = next && runs_join(run, *next);
    if (previous && runs_join(*previous, run)) {
        previous->count += run.count;
        if (join_next) {
            previous->count += next->count;
            memmove(next, next + 1, (buffer->count - index - 1) * sizeof *next);
            --buffer->count;
        }
    } else if (join_next) {
        next->offset = run.offset;
        next->count += run.count;
    } else {
        if (buffer->count >= CHECKED_BINARY_LIMIT / sizeof run ||
            !reserve(&buffer->runs, &buffer->capacity, buffer->count + 1, sizeof run)) {
            return false;
        }
        next = &buffer->runs[index];
        memmove(next + 1, next, (buffer->count - index) * sizeof *next);
        *next = run;
        ++buffer->count;
    }
    return true;
}

static const char *write_field(CheckedBinary *buffer, size_t offset, size_t size, uint8_t tag)
{
    if (!span_fits(buffer, offset, size)) {
        return "checked binary write exceeds the buffer bounds";
    }
    size_t index = run_index(buffer, offset);
    const CheckedField *run = checked_binary_run(buffer, index);
    if (run && run->offset <= offset) {
        if ((offset - run->offset) % run->size) {
            return "checked binary write is inside a field";
        }
        return run->tag == tag && run->size == size ? NULL : "checked binary overwrite must match the existing field";
    }
    if (run && size > run->offset - offset) {
        return "checked binary write overlaps a field";
    }
    CheckedField field = {(uint32_t)offset, (uint32_t)size, 1, tag};
    return insert_run(buffer, index, field) ? NULL : "cannot allocate checked binary layout";
}

static const char *read_field(const CheckedBinary *buffer, size_t offset, uint8_t tag, CheckedField *field)
{
    if (offset >= buffer->size) {
        return "checked binary read exceeds the buffer bounds";
    }
    if (!checked_binary_field(buffer, offset, field)) {
        return "checked binary read requires a written field";
    }
    if (field->offset != offset) {
        return "checked binary read must start at a field boundary";
    }
    return field->tag == tag ? NULL : "checked binary read has the wrong field type or byte order";
}

const char *checked_binary_number(CheckedBinary *buffer, BinaryPrimitive primitive, size_t offset,
                                  bool little, Value *value, bool write)
{
    unsigned width = binary_primitive_width(primitive);
    if (!width) {
        return "invalid checked binary primitive";
    }
    uint8_t tag = (uint8_t)((unsigned)primitive | (!little && width > 1 ? FIELD_BIG : 0));
    NativeId operation = (NativeId)((write ? NATIVE_BINARY_WRITE_U8 : NATIVE_BINARY_READ_U8) + primitive);
    if (!write) {
        CheckedField field;
        const char *error = read_field(buffer, offset, tag, &field);
        return error ? error : binary_access(operation, buffer->data, buffer->size, (int64_t)offset,
                                             little, (Value){0}, value);
    }
    uint8_t encoded[8];
    const char *error = binary_access(operation, encoded, width, 0, little, *value, NULL);
    if (!error) {
        error = write_field(buffer, offset, width, tag);
    }
    if (!error) {
        memcpy(buffer->data + offset, encoded, width);
    }
    return error;
}

static bool valid_text(const uint8_t *data, size_t size)
{
    for (size_t offset = 0; offset < size;) {
        size_t width = utf8_width((const char *)data + offset, size - offset);
        if (!width) {
            return false;
        }
        offset += width;
    }
    return true;
}

const char *checked_binary_write_variable(CheckedBinary *buffer, CheckedVariable kind, size_t offset,
                                          const uint8_t *data, size_t size)
{
    if (size > CHECKED_BINARY_LIMIT - FIELD_LENGTH) {
        return "checked binary field exceeds the size limit";
    }
    if (kind == CHECKED_BINARY_TEXT && !valid_text(data, size)) {
        return "checked binary text must use valid UTF-8";
    }
    const char *error = write_field(buffer, offset, size + FIELD_LENGTH, (uint8_t)kind);
    if (!error) {
        binary_store_word(buffer->data + offset, FIELD_LENGTH, true, size);
        if (size) {
            memcpy(buffer->data + offset + FIELD_LENGTH, data, size);
        }
    }
    return error;
}

const char *checked_binary_read_variable(const CheckedBinary *buffer, CheckedVariable kind, size_t offset,
                                         const uint8_t **data, size_t *size)
{
    CheckedField field;
    const char *error = read_field(buffer, offset, (uint8_t)kind, &field);
    if (!error) {
        *data = buffer->data + offset + FIELD_LENGTH;
        *size = field.size - FIELD_LENGTH;
    }
    return error;
}

const char *checked_binary_raw(const CheckedBinary *buffer, FileBytes *bytes)
{
    uint8_t *data = buffer->size ? malloc(buffer->size) : NULL;
    if (buffer->size && !data) {
        return "out of memory copying checked binary payload";
    }
    if (buffer->size) {
        memcpy(data, buffer->data, buffer->size);
    }
    *bytes = (FileBytes){data, buffer->size, buffer->size};
    return NULL;
}

static size_t write_count(uint8_t *data, uint32_t count)
{
    size_t length = 0;
    while (count >= 128) {
        data[length++] = (uint8_t)((count & 127) | 128);
        count >>= 7;
    }
    data[length++] = (uint8_t)count;
    return length;
}

static bool read_count(const uint8_t *data, size_t limit, size_t *offset, uint32_t *result)
{
    uint32_t count = 0;
    for (unsigned shift = 0; shift <= 28 && *offset < limit; shift += 7) {
        uint8_t byte = data[(*offset)++];
        if (shift == 28 && byte > 15) {
            return false;
        }
        count |= (uint32_t)(byte & 127) << shift;
        if (!(byte & 128)) {
            *result = count;
            return byte != 0;
        }
    }
    return false;
}

static bool append_body(FileBytes *body, const uint8_t *data, size_t size)
{
    if (!size) {
        return true;
    }
    if (size > CHECKED_BINARY_LIMIT - body->count ||
        !reserve(&body->data, &body->capacity, body->count + size, 1)) {
        return false;
    }
    memcpy(body->data + body->count, data, size);
    body->count += size;
    return true;
}

static bool write_record(FileBytes *body, uint8_t tag, uint32_t count, uint32_t width)
{
    uint8_t record[11] = {tag};
    size_t length = 1 + write_count(record + 1, count);
    if (tag == CHECKED_BINARY_BYTES || tag == CHECKED_BINARY_TEXT) {
        length += write_count(record + length, width);
    }
    return append_body(body, record, length);
}

static bool encode_layout(const CheckedBinary *buffer, FileBytes *body)
{
    size_t offset = 0;
    for (size_t index = 0; index < buffer->count; ++index) {
        CheckedField run = buffer->runs[index];
        if ((run.offset != offset && !write_record(body, FIELD_GAP, (uint32_t)(run.offset - offset), 0)) ||
            !write_record(body, run.tag, run.count, run.size)) {
            return false;
        }
        offset = run_end(run);
    }
    return true;
}

static uint32_t checked_crc(const uint8_t *header, const uint8_t *body, size_t size)
{
    uLong crc = crc32(0, header, CHECKED_BINARY_HEADER_SIZE - 4);
    return size ? (uint32_t)crc32(crc, body, (uInt)size) : (uint32_t)crc;
}

const char *checked_binary_encode(const CheckedBinary *buffer, bool compress, bool integrity, FileBytes *file)
{
    FileBytes body = {0}, compressed = {0};
    const char *error = encode_layout(buffer, &body) ? NULL : "cannot encode checked binary layout";
    size_t layout_size = body.count;
    if (!error && !append_body(&body, buffer->data, buffer->size)) {
        error = "cannot encode checked binary payload within the size limit";
    }
    if (!error && compress && body.count) {
        error = compression_encode(COMPRESSION_ZSTD, body.data, body.count, 0, true, COMPRESSION_LIMIT, &compressed);
    }
    if (!error) {
        bool use_compression = compressed.count && compressed.count < body.count;
        FileBytes stored = use_compression ? compressed : body;
        size_t size = CHECKED_BINARY_HEADER_SIZE + stored.count;
        uint8_t *bytes = calloc(size, 1);
        if (!bytes) {
            error = "out of memory encoding checked binary file";
        } else {
            memcpy(bytes, checked_magic, sizeof checked_magic);
            bytes[8] = CHECKED_VERSION;
            bytes[9] = (uint8_t)((use_compression ? CHECKED_ZSTD : 0) | (integrity ? CHECKED_CRC : 0));
            binary_store_word(bytes + 12, 4, true, layout_size);
            binary_store_word(bytes + 16, 4, true, buffer->size);
            if (integrity) {
                binary_store_word(bytes + 20, 4, true, checked_crc(bytes, body.data, body.count));
            }
            if (stored.count) {
                memcpy(bytes + CHECKED_BINARY_HEADER_SIZE, stored.data, stored.count);
            }
            *file = (FileBytes){bytes, size, size};
        }
    }
    free(compressed.data);
    free(body.data);
    return error;
}

static bool valid_variable_run(CheckedField run, const uint8_t *payload)
{
    size_t size = run.size - FIELD_LENGTH;
    for (size_t current = run.offset; current < run_end(run); current += run.size) {
        if (binary_load_word(payload + current, FIELD_LENGTH, true) != size ||
            (run.tag == CHECKED_BINARY_TEXT && !valid_text(payload + current + FIELD_LENGTH, size))) {
            return false;
        }
    }
    return true;
}

static const char *decode_layout(CheckedBinary *buffer, const uint8_t *body, size_t layout_size)
{
    size_t offset = 0, position = 0;
    while (position < layout_size) {
        uint8_t tag = body[position++];
        uint32_t count;
        if (!read_count(body, layout_size, &position, &count)) {
            return "invalid checked binary run count";
        }
        if (tag == FIELD_GAP) {
            if (count > buffer->size - offset) {
                return "checked binary gap exceeds the payload";
            }
            offset += count;
            continue;
        }
        bool variable = tag == CHECKED_BINARY_BYTES || tag == CHECKED_BINARY_TEXT;
        uint32_t width;
        if (variable) {
            if (!read_count(body, layout_size, &position, &width) || width < FIELD_LENGTH) {
                return "invalid checked binary variable field width";
            }
        } else {
            width = binary_primitive_width((BinaryPrimitive)(tag & ~FIELD_BIG));
            if (!width || (width == 1 && (tag & FIELD_BIG))) {
                return "unknown checked binary field type";
            }
        }
        if (count > (buffer->size - offset) / width) {
            return "checked binary fields exceed the payload";
        }
        CheckedField run = {(uint32_t)offset, width, count, tag};
        if (variable && !valid_variable_run(run, body + layout_size)) {
            return "invalid checked binary variable field";
        }
        if (!insert_run(buffer, buffer->count, run)) {
            return "cannot allocate checked binary layout";
        }
        offset = run_end(run);
    }
    return NULL;
}

const char *checked_binary_decode(const FileBytes *file, CheckedBinary **result)
{
    const uint8_t *header = file->data;
    if (file->count < CHECKED_BINARY_HEADER_SIZE || file->count > CHECKED_BINARY_FILE_LIMIT ||
        memcmp(header, checked_magic, sizeof checked_magic)) {
        return "invalid checked binary file header";
    }
    if (header[8] != CHECKED_VERSION) {
        return "unsupported checked binary file version";
    }
    uint8_t flags = header[9];
    uint32_t checksum = (uint32_t)binary_load_word(header + 20, 4, true);
    if ((flags & ~(CHECKED_ZSTD | CHECKED_CRC)) || header[10] || header[11] ||
        (!(flags & CHECKED_CRC) && checksum)) {
        return "invalid checked binary file flags";
    }
    size_t layout_size = (size_t)binary_load_word(header + 12, 4, true);
    size_t payload_size = (size_t)binary_load_word(header + 16, 4, true);
    if (layout_size > CHECKED_BINARY_LIMIT || payload_size > CHECKED_BINARY_LIMIT - layout_size) {
        return "checked binary file exceeds the decoded size limit";
    }
    size_t size = layout_size + payload_size, stored_size = file->count - CHECKED_BINARY_HEADER_SIZE;
    if ((flags & CHECKED_ZSTD) ? stored_size >= size : stored_size != size) {
        return "invalid checked binary file size";
    }
    const uint8_t *body = header + CHECKED_BINARY_HEADER_SIZE;
    FileBytes unpacked = {0};
    const char *error = NULL;
    if (flags & CHECKED_ZSTD) {
        error = compression_decode(COMPRESSION_ZSTD, body, stored_size, size, &unpacked);
        if (!error && unpacked.count != size) {
            error = "invalid checked binary decoded size";
        }
        body = unpacked.data;
    }
    if (!error && (flags & CHECKED_CRC) && checksum != checked_crc(header, body, size)) {
        error = "checked binary checksum mismatch";
    }
    CheckedBinary *buffer = NULL;
    if (!error) {
        error = checked_binary_create(payload_size, &buffer);
    }
    if (!error) {
        error = decode_layout(buffer, body, layout_size);
    }
    if (error) {
        checked_binary_destroy(buffer);
    } else {
        if (payload_size) {
            memcpy(buffer->data, body + layout_size, payload_size);
        }
        *result = buffer;
    }
    free(unpacked.data);
    return error;
}

#ifndef BLIT_CHECKED_BINARY_H
#define BLIT_CHECKED_BINARY_H

#include "binary.h"
#include "file_system.h"

#define CHECKED_BINARY_LIMIT ((size_t)64 * 1024 * 1024)
enum { CHECKED_BINARY_HEADER_SIZE = 24 };
#define CHECKED_BINARY_FILE_LIMIT (CHECKED_BINARY_LIMIT + CHECKED_BINARY_HEADER_SIZE)

typedef struct CheckedBinary CheckedBinary;

typedef enum {
    CHECKED_BINARY_BYTES = BINARY_PRIMITIVE_COUNT, CHECKED_BINARY_TEXT,
} CheckedVariable;

typedef struct {
    uint32_t offset;
    uint32_t size;
    uint32_t count;
    uint8_t tag;
} CheckedField;

const char *checked_binary_create(size_t size, CheckedBinary **result);
void checked_binary_destroy(CheckedBinary *buffer);
size_t checked_binary_size(const CheckedBinary *buffer);
size_t checked_binary_storage_size(const CheckedBinary *buffer);
size_t checked_binary_runs(const CheckedBinary *buffer);
const CheckedField *checked_binary_run(const CheckedBinary *buffer, size_t index);
bool checked_binary_field(const CheckedBinary *buffer, size_t offset, CheckedField *field);
Text checked_binary_field_type(CheckedField field);
BinaryEndian checked_binary_field_endian(CheckedField field);
bool checked_binary_layout(const CheckedBinary *buffer, size_t offset, const CheckedBinary *other,
                           size_t other_offset, size_t size);
const char *checked_binary_number(CheckedBinary *buffer, BinaryPrimitive primitive, size_t offset,
                                  bool little, Value *value, bool write);
const char *checked_binary_write_variable(CheckedBinary *buffer, CheckedVariable kind, size_t offset,
                                          const uint8_t *data, size_t size);
const char *checked_binary_read_variable(const CheckedBinary *buffer, CheckedVariable kind, size_t offset,
                                         const uint8_t **data, size_t *size);
const char *checked_binary_raw(const CheckedBinary *buffer, FileBytes *bytes);
const char *checked_binary_encode(const CheckedBinary *buffer, bool compress, bool integrity, FileBytes *file);
const char *checked_binary_decode(const FileBytes *file, CheckedBinary **buffer);

#endif

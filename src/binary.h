#ifndef BLIT_BINARY_H
#define BLIT_BINARY_H

#include "bytecode.h"

typedef enum { BINARY_LITTLE, BINARY_BIG, BINARY_ENDIAN_COUNT } BinaryEndian;
typedef enum {
    BINARY_U8, BINARY_U16, BINARY_U32, BINARY_U64,
    BINARY_I8, BINARY_I16, BINARY_I32, BINARY_I64,
    BINARY_F32, BINARY_F64, BINARY_PRIMITIVE_COUNT,
} BinaryPrimitive;

uint64_t binary_load_word(const uint8_t *data, unsigned bytes, bool little);
void binary_store_word(uint8_t *data, unsigned bytes, bool little, uint64_t value);
unsigned binary_primitive_width(BinaryPrimitive primitive);
const char *binary_access(NativeId operation, uint8_t *data, size_t size, int64_t offset,
                          bool little, Value input, Value *result);

#endif

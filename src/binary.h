#ifndef BLIT_BINARY_H
#define BLIT_BINARY_H

#include "bytecode.h"

typedef enum { BINARY_LITTLE, BINARY_BIG, BINARY_ENDIAN_COUNT } BinaryEndian;

uint64_t binary_load_word(const uint8_t *data, unsigned bytes, bool little);
void binary_store_word(uint8_t *data, unsigned bytes, bool little, uint64_t value);
const char *binary_access(NativeId operation, uint8_t *data, size_t size, int64_t offset,
                          bool little, Value input, Value *result);

#endif

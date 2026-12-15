#ifndef BLIT_NATIVE_ABI_H
#define BLIT_NATIVE_ABI_H

#include <stddef.h>
#include <stdint.h>

enum { BLIT_NATIVE_ABI = 2, BLIT_NATIVE_DIGEST_SIZE = 32 };

typedef struct {
    int64_t value;
    const int64_t *elements;
    unsigned char *record;
    size_t count;
    double x, y;
} NativeArgument;

typedef struct {
    int64_t integer;
    double x, y;
} NativeResult;

typedef int64_t (*NativeCode)(const NativeArgument *arguments, NativeResult *result);

typedef struct {
    uint32_t abi;
    uint32_t function_count;
    uint8_t digest[BLIT_NATIVE_DIGEST_SIZE];
    const NativeCode *functions;
} NativeModule;

#endif

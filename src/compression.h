#ifndef BLIT_COMPRESSION_H
#define BLIT_COMPRESSION_H

#include "file_system.h"

typedef enum {
    COMPRESSION_AUTO, COMPRESSION_ZSTD, COMPRESSION_GZIP, COMPRESSION_ZIP, COMPRESSION_STORE,
    COMPRESSION_INVALID,
} CompressionFormat;

#define COMPRESSION_LIMIT ((size_t)256 * 1024 * 1024)

CompressionFormat compression_format(Text name);
const char *compression_level(CompressionFormat format, int64_t level, bool default_level, int *result);
const char *compression_encode(CompressionFormat format, const uint8_t *data, size_t size,
                               int64_t level, bool default_level, size_t limit, FileBytes *result);
const char *compression_decode(CompressionFormat format, const uint8_t *data, size_t size,
                               size_t limit, FileBytes *result);

#endif

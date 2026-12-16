#ifndef BLIT_JSON_H
#define BLIT_JSON_H

#include "heap.h"

enum { JSON_PROJECT_SKIP = -1, JSON_PROJECT_KEEP = -2 };
typedef int (*JsonProjection)(void *context, int parent, bool object, Text key, size_t index);

const char *json_parse(Heap *heap, Text input, uint64_t frame, AllocationSite site,
                       Value *result, size_t *error_position);
const char *json_read_projected(Heap *heap, FileStream *stream, uint64_t frame, AllocationSite site,
                                JsonProjection project, void *context, Value *result, size_t *error_position);
const char *json_encode(Heap *heap, Value input, Value *result);
const char *json_encode_limit(Heap *heap, Value input, size_t limit, Value *result);
const char *json_encode_pretty(Heap *heap, Value input, size_t limit, Value *result);

#endif

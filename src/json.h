#ifndef BLIT_JSON_H
#define BLIT_JSON_H

#include "heap.h"

const char *json_parse(Heap *heap, Text input, uint64_t frame, AllocationSite site,
                       Value *result, size_t *error_position);
const char *json_encode(Heap *heap, Value input, Value *result);
const char *json_encode_limit(Heap *heap, Value input, size_t limit, Value *result);

#endif

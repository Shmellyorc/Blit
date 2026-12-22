#ifndef BLIT_DEFS_H
#define BLIT_DEFS_H

#include "heap.h"

bool blit_defs_path(Text path);
const char *blit_defs_read(const char *root, Text path, Heap *heap, uint64_t frame, AllocationSite site, Value *result);
const char *blit_defs_resolve(const char *root, Text path, Text id, Heap *heap, Value *result, char **resolved, char *revision);
const char *blit_defs_encode(Heap *heap, Value definitions, Value *result);

#endif

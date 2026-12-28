#ifndef BLIT_SAVE_H
#define BLIT_SAVE_H

#include "heap.h"
#include "program.h"

#define SAVE_SIZE_LIMIT ((size_t)64 * 1024 * 1024)

const char *save_encode(const Program *program, Heap *heap, Value root, bool compress, FileBytes *bytes);
const char *save_decode(const Program *program, Heap *heap, const uint8_t *data, size_t count,
                        bool plain_dicts, uint64_t frame, AllocationSite site, Value *result, size_t *error_offset);

#endif

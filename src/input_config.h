#ifndef BLIT_INPUT_CONFIG_H
#define BLIT_INPUT_CONFIG_H

#include "heap.h"
#include "input.h"

enum { INPUT_CONFIG_LIMIT = 4 * 1024 * 1024 };

const char *input_config_encode(const Input *input, Heap *heap, uint64_t frame, AllocationSite site, Value *result);
const char *input_config_apply(Input *input, Heap *heap, Value document);

#endif

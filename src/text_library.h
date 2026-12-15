#ifndef BLIT_TEXT_LIBRARY_H
#define BLIT_TEXT_LIBRARY_H

#include "bytecode.h"
#include "heap.h"

const char *text_apply(Heap *heap, NativeId operation, const Value *arguments, uint64_t frame,
                       AllocationSite site, Value *result);

#endif

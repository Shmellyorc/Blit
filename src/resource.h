#ifndef BLIT_RESOURCE_H
#define BLIT_RESOURCE_H

#include "audio.h"
#include "heap.h"

typedef struct {
    const char *name;
    Value value;
} ResourceField;

typedef struct {
    ResourceField fields[10];
} ResourceInfo;

bool resource_valid(Heap *heap, Audio *audio, Value value);
bool resource_info(Heap *heap, Audio *audio, Value value, ResourceInfo *info);

#endif

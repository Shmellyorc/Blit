#ifndef BLIT_FEATURE_TAGS_H
#define BLIT_FEATURE_TAGS_H

#include "heap.h"
#include "platform.h"

typedef struct {
    const Text *data;
    size_t count;
} FeatureTags;

// Start with the platform tag and keep the first occurrence of each custom tag.
// Text entries borrow their storage from the JSON heap or static platform names.
const char *feature_tags_read(Heap *heap, Arena *arena, Value tags, HostPlatform platform,
                              bool packaged, FeatureTags *result);

#endif

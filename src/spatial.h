#ifndef BLIT_SPATIAL_H
#define BLIT_SPATIAL_H

#include "value.h"

typedef struct SpatialIndex SpatialIndex;

typedef struct {
    int64_t *data;
    size_t count;
    size_t capacity;
} SpatialMatches;

const char *spatial_create(SpatialIndex **result);
void spatial_destroy(SpatialIndex *index);
size_t spatial_count(const SpatialIndex *index);
size_t spatial_storage_size(const SpatialIndex *index);
const char *spatial_insert(SpatialIndex *index, int64_t id, Rect bounds, bool *inserted);
const char *spatial_update(SpatialIndex *index, int64_t id, Rect bounds, bool *updated);
bool spatial_remove(SpatialIndex *index, int64_t id);
const char *spatial_query(const SpatialIndex *index, Rect bounds, SpatialMatches *result);

#endif
